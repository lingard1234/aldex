#include "aldex/pmc/PMCController.hpp"

#include <optional>
#include <stdexcept>
#include <utility>

#include "aldex/pmc/PressureGains.hpp"

namespace aldex::pmc {
namespace {

constexpr double kFullOpenPct = 100.0;
constexpr double kMaxN2Sccm = 200.0;  // spec 2.1

}  // namespace

PMCController::PMCController(std::string module, TagService& tags)
    : module_(std::move(module)),
      tags_(tags),
      heaterPv_(module_ + ".Heater.TempPV"),
      heaterSv_(module_ + ".Heater.TempSV"),
      pressure_(module_ + ".Chamber.Pressure"),
      gateClosed_(module_ + ".Gate.Closed"),
      mfcA_(module_ + ".MFC.A.FlowSV"),
      mfcB_(module_ + ".MFC.B.FlowSV"),
      throttle_(module_ + ".Throttle.PositionSV"),
      throttlePv_(module_ + ".Throttle.PositionPV"),
      pressureSv_(module_ + ".Chamber.PressureSV"),
      executor_(module_, tags_),
      alarms_([this](const AlarmRecord&) { return causeGone(); }) {
  // Retrying every tick would never help, so refuse to start.
  const auto require = [this](const std::string& tag, double value) {
    if (!tags_.fits(tag, value)) {
      throw std::invalid_argument(tag + " cannot hold the setpoint: check its scale");
    }
  };
  require(heaterSv_, ctx_.heaterSetC);
  require(mfcA_, kMaxN2Sccm);
  require(mfcB_, kMaxN2Sccm);
  require(throttle_, kFullOpenPct);
  executor_.load(convertRecipe({}).recipe.table);
}

bool PMCController::loadRecipe(const ConvertedRecipe& recipe, const FdcParams& fdc) {
  if (machine_.state() != PMState::Idle && machine_.state() != PMState::Disabled) return false;
  if (recipe.table.stepCount < 1) return false;  // ALD would never end
  params_ = recipe.params;
  machine_.setParams(params_);
  executor_.load(recipe.table);
  fdc_.setParams(fdc);
  return true;
}

CmdResult PMCController::handle(Cmd c) {
  const PMState before = machine_.state();
  const CmdResult result = machine_.onCommand(c, ctx_);
  if (machine_.state() != before) {
    executor_.stop();  // ABORT closes the ALD valves now, not at the next tick
    onStateChange(before);
  }
  return result;
}

void PMCController::tick(int dtMs) {
  nowMs_ += dtMs;
  ctx_.heaterC = tags_.value(heaterPv_);
  ctx_.chamberTorr = tags_.value(pressure_);
  ctx_.gateOpen = tags_.value(gateClosed_) == 0.0;
  // waferInside stays false until the TMC places wafers (W5), so RUN is rejected with NO_WAFER.
  ctx_.cyclesDone = executor_.cyclesDone();
  ctx_.pulsesStopped = executor_.failed();
  ctx_.leakPresent = leaking();
  samplePulses();
  const PMState before = machine_.state();

  const Alarm alarm = machine_.onTickMs(dtMs, ctx_);
  if (alarm == Alarm::MissingPulse) ctx_.valveBroken = true;
  if (alarm != Alarm::None) raise(alarm, detailOf(alarm));
  if (machine_.state() != before) onStateChange(before);
  runPulses(before);
  writeSetpoints();
}

// Rewritten every tick, so a lost write is repaired 10 ms later.
void PMCController::writeSetpoints() {
  const Outputs out = machine_.outputs();
  (void)tags_.write(heaterSv_, ctx_.heaterSetC);
  (void)tags_.write(mfcA_, out.n2Sccm);
  (void)tags_.write(mfcB_, out.n2Sccm);
  if (!gainsSent_) writePressureGains();
  double positionPct = kFullOpenPct;
  double pressureTorr = 0.0;  // 0: the valve goes to the position
  switch (out.tv) {
    case TvMode::Open: break;
    case TvMode::PressureControl:
      positionPct = lockPct_;  // if the PLC cannot control the pressure
      pressureTorr = params_.processTorr;
      break;
    case TvMode::PositionHold: positionPct = lockPct_; break;
    case TvMode::Vent:  // the plant has no vent gas: the chamber stays under vacuum
    case TvMode::Isolated: positionPct = 0.0; break;
  }
  (void)tags_.write(throttle_, positionPct);
  (void)tags_.write(pressureSv_, pressureTorr);
}

void PMCController::writePressureGains() {
  gainsSent_ = true;
  for (std::size_t i = 0; i < kPressureGains.size(); ++i) {
    const std::string point = module_ + ".Pressure.Gain" + std::to_string(i + 1);
    const PressureGain& gain = kPressureGains.at(i);
    for (const auto& [name, value] :
         {std::pair{".Torr", gain.torr}, {".Kp", gain.kp}, {".Ki", gain.ki}}) {
      gainsSent_ = tags_.write(point + name, value) && gainsSent_;
    }
  }
}

void PMCController::samplePulses() {
  if (executor_.failed()) fdc_.discardPulse();  // cut off by the PLC
  const FdcWarning w = fdc_.sample({.torr = ctx_.chamberTorr,
                                    .running = executor_.running(),
                                    .valves = executor_.valves(),
                                    .cyclesDone = ctx_.cyclesDone});
  const int missedBefore = ctx_.consecutiveMissedPulses;
  ctx_.consecutiveMissedPulses = fdc_.consecutiveMissed();
  if (!fdc_.valveSuspect()) ctx_.valveBroken = false;
  if (w.code != Alarm::None) raise(w.code, w.detail);

  // In ALD the state machine raises MP-01 and aborts. Spec 2.1 lets SEASON and MONITOR go on.
  if (machine_.state() != PMState::Ald && missedBefore < params_.missingPulseLimit &&
      ctx_.consecutiveMissedPulses >= params_.missingPulseLimit) {
    ctx_.valveBroken = true;
    raise(Alarm::MissingPulse, fdc_.lastMissed());
  }
}

void PMCController::onStateChange(PMState before) {
  const PMState state = machine_.state();
  // HEAT too: a wafer aborted before its ALD must not show the pulses of the last one.
  if (machine_.outputs().runAldCycles || state == PMState::Heat) {
    fdc_.startRun();
  } else {
    fdc_.discardPulse();
  }
  if (state == PMState::Heat) {
    waferLockPct_.reset();
    gainsSent_ = false;  // again for every wafer, in case the PLC lost them
  }
  if (before == PMState::Stab && state == PMState::Ald) {
    lockPct_ = tags_.value(throttlePv_);
    waferLockPct_ = lockPct_;
  }
  if (before == PMState::Pump && state == PMState::Done) {
    waferFdc_ = fdc_.closeWafer(waferLockPct_);
    for (const FdcWarning& w : {waferFdc_.tvHigh, waferFdc_.tvTrend}) {
      if (w.code != Alarm::None) raise(w.code, w.detail);
    }
  }
  if (before == PMState::MonWait && state == PMState::Idle) fdc_.resetBaseline();  // approved
}

void PMCController::raise(Alarm code, const AlarmDetail& detail) {
  // Spec 4.3: waiting for unload is not a fault of the PM.
  std::string_view module = module_;
  if (code == Alarm::UnloadWaitTooLong) module = "SYSTEM";
  (void)alarms_.raise(code, module, nowMs_, detail);
}

// What the state machine compared when it raised the alarm.
AlarmDetail PMCController::detailOf(Alarm code) const {
  switch (code) {
    case Alarm::MissingPulse: return fdc_.lastMissed();
    case Alarm::HeaterDeviation: return {.value = ctx_.heaterC, .limit = params_.heaterAlarmBelowC};
    case Alarm::PreHeatTimeout:
      return {.value = ctx_.heaterC - ctx_.heaterSetC, .limit = params_.heatBandC};
    case Alarm::PumpDownTimeout:
      return {.value = ctx_.chamberTorr, .limit = params_.basePressureTorr};
    case Alarm::GateInhibit: return {.value = ctx_.chamberTorr, .limit = ctx_.tmTorr};
    case Alarm::LeakCheckFail:
      return {.value = ctx_.rorMTorrPerMin, .limit = params_.rorLimitMTorrPerMin};
    case Alarm::MonitorWaferFail:
      return {.value = ctx_.monitorThkDevPct, .limit = params_.monitorThkLimitPct};
    case Alarm::PulsesStopped: return {.cycle = ctx_.cyclesDone};
    default: return {};
  }
}

// There is no leak sensor. A leak, like a weak pump, shows as a pressure that does not fall while
// the chamber is pumped.
bool PMCController::leaking() const noexcept {
  switch (machine_.state()) {
    case PMState::Hold:
    case PMState::LkHold: return ctx_.chamberTorr > params_.basePressureTorr;
    case PMState::Disabled: return ctx_.chamberTorr > ctx_.tmTorr;
    default: return false;
  }
}

// Spec 4.2: fault, leak, stuck valve, HOLD and LKHOLD are all gone.
bool PMCController::causeGone() const noexcept {
  const PMState state = machine_.state();
  return !ctx_.faultActive && !ctx_.heaterFault && !leaking() && !ctx_.valveBroken &&
         state != PMState::Hold && state != PMState::LkHold;
}

void PMCController::runPulses(PMState before) {
  const PMState state = machine_.state();
  // Every change stops first, also SEASON to MONITOR: the PLC has to see Start low for a scan.
  if (state != before || !machine_.outputs().runAldCycles) {
    executor_.stop();
  } else if (!executor_.started()) {
    if (executor_.stopped()) {
      executor_.start(state == PMState::Season ? params_.seasonCycles : params_.aldCycles);
    } else {
      executor_.stop();  // the last one was lost: repeat it and start at the next tick
    }
  }
}

PmSnapshot PMCController::snapshot() const {
  return {.module = module_,
          .state = machine_.state(),
          .heaterC = ctx_.heaterC,
          .chamberTorr = ctx_.chamberTorr,
          .result = machine_.waferResult(),
          .waferCycles = machine_.waferCycles()};
}

}  // namespace aldex::pmc
