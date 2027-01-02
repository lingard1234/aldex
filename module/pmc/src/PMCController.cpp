#include "aldex/pmc/PMCController.hpp"

#include <stdexcept>
#include <utility>

namespace aldex::pmc {
namespace {

constexpr double kFullOpenPct = 100.0;
constexpr double kMaxN2Sccm = 200.0;  // spec 2.1

double throttlePct(TvMode mode, double processPct) noexcept {
  switch (mode) {
    case TvMode::Open: return kFullOpenPct;
    case TvMode::PressureControl:
    case TvMode::PositionHold: return processPct;
    case TvMode::Vent:  // the plant has no vent gas: the chamber stays under vacuum
    case TvMode::Isolated: return 0.0;
  }
  return kFullOpenPct;
}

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
      executor_(module_, tags_) {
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

bool PMCController::loadRecipe(const ConvertedRecipe& recipe) {
  if (machine_.state() != PMState::Idle && machine_.state() != PMState::Disabled) return false;
  if (recipe.table.stepCount < 1) return false;  // ALD would never end
  params_ = recipe.params;
  machine_.setParams(params_);
  executor_.load(recipe.table);
  return true;
}

CmdResult PMCController::handle(Cmd c) {
  const PMState before = machine_.state();
  const CmdResult result = machine_.onCommand(c, ctx_);
  // ABORT closes the ALD valves now, not at the next tick.
  if (machine_.state() != before) executor_.stop();
  return result;
}

void PMCController::tick(int dtMs) {
  ctx_.heaterC = tags_.value(heaterPv_);
  ctx_.chamberTorr = tags_.value(pressure_);
  ctx_.gateOpen = tags_.value(gateClosed_) == 0.0;
  // waferInside stays false until the TMC places wafers (W5), so RUN is rejected with NO_WAFER.
  // The FDC fields come from FdcMonitor (W4).
  ctx_.cyclesDone = executor_.cyclesDone();
  ctx_.pulsesStopped = executor_.failed();
  const PMState before = machine_.state();

  // The returned alarm goes to AlarmManager (W4).
  machine_.onTickMs(dtMs, ctx_);
  runPulses(before);
  writeSetpoints();
}

// Rewritten every tick, so a lost write is repaired 10 ms later.
void PMCController::writeSetpoints() {
  const Outputs out = machine_.outputs();
  (void)tags_.write(heaterSv_, ctx_.heaterSetC);
  (void)tags_.write(mfcA_, out.n2Sccm);
  (void)tags_.write(mfcB_, out.n2Sccm);
  (void)tags_.write(throttle_, throttlePct(out.tv, params_.processThrottlePct));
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
