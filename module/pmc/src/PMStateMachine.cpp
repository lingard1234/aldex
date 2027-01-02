#include "aldex/pmc/PMStateMachine.hpp"

#include <cmath>
#include <limits>

namespace aldex::pmc {

namespace {
constexpr bool processing(PMState s) {
  return s == PMState::Heat || s == PMState::Stab || s == PMState::Ald || s == PMState::Post ||
         s == PMState::Pump;
}

// IDLE and DISABLED can last for weeks; int milliseconds would overflow after 24 days.
constexpr int addSaturated(int a, int b) {
  return a > std::numeric_limits<int>::max() - b ? std::numeric_limits<int>::max() : a + b;
}
}  // namespace

CmdResult PMStateMachine::onCommand(Cmd c, const Context& ctx) {
  switch (c) {
    case Cmd::Run:
      if (s_ != PMState::Idle) return CmdResult::no(Reason::NotIdle);
      if (!ctx.waferInside) return CmdResult::no(Reason::NoWafer);
      if (ctx.gateOpen) return CmdResult::no(Reason::GateOpen);
      result_ = WaferResult::None;
      waferCycles_ = 0;
      enter(PMState::Heat);
      return CmdResult::ok();

    case Cmd::Abort:
      // POST / PUMP are already the safe sequence; aborting them changes nothing.
      if (s_ != PMState::Heat && s_ != PMState::Stab && s_ != PMState::Ald)
        return CmdResult::no(Reason::NotAbortable);
      abortWafer(ctx);
      return CmdResult::ok();

    case Cmd::Enable:
      if (s_ == PMState::MonWait) return CmdResult::no(Reason::WaitApproval);
      if (s_ != PMState::Disabled) return CmdResult::no(Reason::NotIdle);
      if (ctx.waferInside) return CmdResult::no(Reason::WaferInside);
      if (ctx.faultActive || ctx.leakPresent || ctx.valveBroken) {
        return CmdResult::no(Reason::FaultActive);
      }
      if (ctx.cleanRequired || requalRequired_) return CmdResult::no(Reason::CleanRequired);
      enter(PMState::Idle);
      return CmdResult::ok();

    case Cmd::Disable:
      if (s_ == PMState::Idle) {
        enter(PMState::Disabled);
        return CmdResult::ok();
      }
      if (processing(s_) || s_ == PMState::Done) {
        disablePending_ = true;  // current wafer finishes first
        return CmdResult::ok();
      }
      return CmdResult::no(Reason::NotIdle);

    case Cmd::StartPm:
      if (s_ != PMState::Disabled) return CmdResult::no(Reason::NotIdle);
      if (ctx.waferInside) return CmdResult::no(Reason::WaferInside);
      if (ctx.faultActive) return CmdResult::no(Reason::FaultActive);
      requalRequired_ = true;
      enter(PMState::Clean);
      return CmdResult::ok();

    case Cmd::Approve:
      if (s_ != PMState::MonWait) return CmdResult::no(Reason::NotWaiting);
      requalRequired_ = false;
      enter(PMState::Idle);
      return CmdResult::ok();

    case Cmd::GateReq:
      if (s_ != PMState::Idle && s_ != PMState::Done) return CmdResult::no(Reason::NotIdle);
      if (ctx.otherTmGateOpen) return CmdResult::no(Reason::Il09OtherGate);
      if (ctx.aldValveOpen) return CmdResult::no(Reason::Il05Valve);
      if (ctx.chamberTorr > ctx.tmTorr) return CmdResult::no(Reason::Il05Pressure);
      return CmdResult::ok();  // the gate itself is driven by the Soft PLC (W3)
  }
  return CmdResult::no(Reason::NotIdle);
}

Alarm PMStateMachine::onTickMs(int dtMs, const Context& ctx) {
  stateMs_ = addSaturated(stateMs_, dtMs);

  if (const Alarm a = checkHeater(ctx); a != Alarm::None) return a;
  if (const Alarm a = checkPulses(ctx); a != Alarm::None) return a;

  switch (s_) {
    case PMState::Idle: return tickIdle(dtMs, ctx);

    case PMState::Heat:
      if (stateMs_ >= p_.heatMinMs && std::abs(ctx.heaterC - ctx.heaterSetC) < p_.heatBandC) {
        enter(PMState::Stab);
      } else if (stateMs_ > p_.heatMaxMs) {
        abortWafer(ctx);
        return Alarm::PreHeatTimeout;
      }
      return Alarm::None;

    case PMState::Stab:
      if (stateMs_ >= p_.stabMs) enter(PMState::Ald);
      return Alarm::None;

    case PMState::Ald:
      if (ctx.consecutiveMissedPulses >= p_.missingPulseLimit) {
        abortWafer(ctx);
        disablePending_ = true;
        return Alarm::MissingPulse;
      }
      if (ctx.cyclesDone >= p_.aldCycles) {
        waferCycles_ = p_.aldCycles;  // one tick can step over the target
        enter(PMState::Post);
      }
      return Alarm::None;

    case PMState::Post:
      if (stateMs_ >= p_.postMs) enter(PMState::Pump);
      return Alarm::None;

    case PMState::Pump:
      if (stateMs_ >= p_.pumpMinMs && ctx.chamberTorr <= p_.basePressureTorr) {
        if (result_ == WaferResult::None) result_ = WaferResult::Complete;
        enter(PMState::Done);
      } else if (stateMs_ > p_.pumpMaxMs) {
        // An aborted wafer keeps PARTIAL / NOT PROCESSED.
        if (result_ == WaferResult::None) result_ = WaferResult::CompleteWithAlarm;
        enter(PMState::Hold);
        return Alarm::PumpDownTimeout;
      }
      return Alarm::None;

    case PMState::Done: return tickDone(ctx);

    case PMState::Hold:
      if (!ctx.leakPresent) enter(PMState::Pump);
      return Alarm::None;

    case PMState::Clean: return tickClean(ctx);

    case PMState::LkHold:
      if (!ctx.leakPresent) {
        enter(PMState::Clean);
        stateMs_ = p_.cleanVentMs + p_.cleanSwapMs;  // resume from PUMP DOWN
      }
      return Alarm::None;

    case PMState::Season:
      if (ctx.cyclesDone >= p_.seasonCycles) enter(PMState::Monitor);
      return Alarm::None;

    case PMState::Monitor: return tickMonitor(ctx);

    case PMState::Disabled:
    case PMState::MonWait: return Alarm::None;  // left by command only
  }
  return Alarm::None;
}

Alarm PMStateMachine::checkHeater(const Context& ctx) noexcept {
  if (!ctx.heaterFault) {
    heaterAlarmRaised_ = false;
    return Alarm::None;
  }
  if (ctx.heaterC >= p_.heaterAlarmBelowC) return Alarm::None;

  // Not latched: a module approved back to IDLE with a dead heater must not take a wafer.
  if (s_ == PMState::Idle) enter(PMState::Disabled);
  if (heaterAlarmRaised_) return Alarm::None;
  heaterAlarmRaised_ = true;

  if (processing(s_) || s_ == PMState::Done || s_ == PMState::Hold) disablePending_ = true;
  if (s_ == PMState::Heat || s_ == PMState::Stab || s_ == PMState::Ald) abortWafer(ctx);
  return Alarm::HeaterDeviation;
}

Alarm PMStateMachine::checkPulses(const Context& ctx) noexcept {
  if (!outputs().runAldCycles) return Alarm::None;
  // Spec 4.3, DISABLE. Without a product wafer there is nothing to abort. ALD: see onTickMs.
  if (s_ != PMState::Ald && ctx.consecutiveMissedPulses >= p_.missingPulseLimit) {
    enter(PMState::Disabled);
    return Alarm::MissingPulse;
  }
  if (!ctx.pulsesStopped) return Alarm::None;
  if (s_ == PMState::Ald) {
    abortWafer(ctx);
    disablePending_ = true;
  } else {
    enter(PMState::Disabled);  // SEASON, MONITOR: only another PM brings it back
  }
  return Alarm::PulsesStopped;
}

Alarm PMStateMachine::tickIdle(int dtMs, const Context& ctx) noexcept {
  if (ctx.chamberTorr <= ctx.tmTorr) {
    overPressureMs_ = 0;
    return Alarm::None;
  }
  overPressureMs_ = addSaturated(overPressureMs_, dtMs);
  if (overPressureMs_ < p_.gateInhibitMs) return Alarm::None;
  enter(PMState::Disabled);
  return Alarm::GateInhibit;
}

Alarm PMStateMachine::tickDone(const Context& ctx) noexcept {
  if (!ctx.waferInside) {
    if (ctx.cleanRequired) {
      disablePending_ = false;
      enter(PMState::Disabled);
      return Alarm::CleanRequired;
    }
    enter(PMState::Idle);  // becomes DISABLED when a disable is pending
    return Alarm::None;
  }
  if (stateMs_ > p_.unloadWaitMs && !unloadWaitRaised_) {
    unloadWaitRaised_ = true;
    return Alarm::UnloadWaitTooLong;
  }
  return Alarm::None;
}

Alarm PMStateMachine::tickClean(const Context& ctx) noexcept {
  // VENT -> SHIELD/LINER SWAP -> PUMP -> LEAK CHECK
  if (stateMs_ < p_.cleanVentMs + p_.cleanSwapMs + p_.cleanPumpMs + p_.leakCheckMs)
    return Alarm::None;
  if (ctx.rorMTorrPerMin > p_.rorLimitMTorrPerMin) {
    enter(PMState::LkHold);
    return Alarm::LeakCheckFail;
  }
  enter(PMState::Season);
  return Alarm::None;
}

Alarm PMStateMachine::tickMonitor(const Context& ctx) noexcept {
  if (ctx.cyclesDone < p_.aldCycles || !ctx.monitorMeasured) return Alarm::None;
  if (std::abs(ctx.monitorThkDevPct) <= p_.monitorThkLimitPct &&
      ctx.monitorParticles <= p_.monitorParticleLimit) {
    enter(PMState::MonWait);
    return Alarm::None;
  }
  enter(PMState::Disabled);  // requalRequired_ stays set: only another PM brings it back
  return Alarm::MonitorWaferFail;
}

void PMStateMachine::abortWafer(const Context& ctx) noexcept {
  if (s_ == PMState::Ald) {
    result_ = WaferResult::Partial;
    waferCycles_ = ctx.cyclesDone;
  } else {
    result_ = WaferResult::NotProcessed;
  }
  enter(PMState::Post);
}

Outputs PMStateMachine::outputs() const noexcept {
  constexpr int kIdlePurge = 50;
  constexpr int kProcessFlow = 200;
  Outputs o;
  switch (s_) {
    case PMState::Idle:
    case PMState::Done:
    case PMState::Disabled:
    case PMState::MonWait: o.n2Sccm = kIdlePurge; break;
    case PMState::Heat:
    case PMState::Stab:
    case PMState::Post:
      o.tv = TvMode::PressureControl;
      o.n2Sccm = kProcessFlow;
      break;
    case PMState::Ald:
    case PMState::Season:
    case PMState::Monitor:
      o.tv = TvMode::PositionHold;
      o.n2Sccm = kProcessFlow;
      o.runAldCycles = true;
      o.pressureAlarmMasked = true;
      break;
    case PMState::Hold: o.gateInhibit = true; break;
    case PMState::Clean: {
      const int pumpStart = p_.cleanVentMs + p_.cleanSwapMs;
      if (stateMs_ < pumpStart) {
        o.tv = TvMode::Vent;
      } else if (stateMs_ >= pumpStart + p_.cleanPumpMs) {
        o.tv = TvMode::Isolated;  // rate-of-rise leak check
      }
      break;
    }
    case PMState::Pump:
    case PMState::LkHold: break;  // gas off, TV full open
  }
  return o;
}

void PMStateMachine::enter(PMState s) noexcept {
  s_ = s;
  stateMs_ = 0;
  overPressureMs_ = 0;
  unloadWaitRaised_ = false;
  if (s == PMState::Idle && disablePending_) {
    disablePending_ = false;
    s_ = PMState::Disabled;
  }
}

std::string_view toString(PMState s) noexcept {
  switch (s) {
    case PMState::Idle: return "IDLE";
    case PMState::Heat: return "HEAT";
    case PMState::Stab: return "STAB";
    case PMState::Ald: return "ALD";
    case PMState::Post: return "POST";
    case PMState::Pump: return "PUMP";
    case PMState::Done: return "DONE";
    case PMState::Hold: return "HOLD";
    case PMState::Disabled: return "DISABLED";
    case PMState::Clean: return "CLEAN";
    case PMState::LkHold: return "LKHOLD";
    case PMState::Season: return "SEASON";
    case PMState::Monitor: return "MONITOR";
    case PMState::MonWait: return "MONWAIT";
  }
  return "?";
}

std::string_view toString(Reason r) noexcept {
  switch (r) {
    case Reason::None: return "NONE";
    case Reason::NotIdle: return "NOT_IDLE";
    case Reason::NoWafer: return "NO_WAFER";
    case Reason::GateOpen: return "GATE_OPEN";
    case Reason::NotAbortable: return "NOT_ABORTABLE";
    case Reason::FaultActive: return "FAULT_ACTIVE";
    case Reason::CleanRequired: return "CLEAN_REQUIRED";
    case Reason::WaitApproval: return "WAIT_APPROVAL";
    case Reason::WaferInside: return "WAFER_INSIDE";
    case Reason::NotWaiting: return "NOT_WAITING";
    case Reason::Il05Pressure: return "IL05_PRESSURE";
    case Reason::Il05Valve: return "IL05_VALVE";
    case Reason::Il09OtherGate: return "IL09_OTHER_GATE";
  }
  return "?";
}

std::string_view toString(WaferResult r) noexcept {
  switch (r) {
    case WaferResult::None: return "NONE";
    case WaferResult::Complete: return "COMPLETE";
    case WaferResult::CompleteWithAlarm: return "COMPLETE W/ ALARM";
    case WaferResult::Partial: return "PARTIAL";
    case WaferResult::NotProcessed: return "NOT PROCESSED";
  }
  return "?";
}

std::string_view toString(Alarm a) noexcept {
  switch (a) {
    case Alarm::None: return "NONE";
    case Alarm::HeaterDeviation: return "PM-TC-02";
    case Alarm::PreHeatTimeout: return "PM-HT-01";
    case Alarm::MissingPulse: return "FDC-MP-01";
    case Alarm::PumpDownTimeout: return "PM-PD-01";
    case Alarm::GateInhibit: return "PM-GI-01";
    case Alarm::LeakCheckFail: return "PM-LK-01";
    case Alarm::MonitorWaferFail: return "PM-MON-02";
    case Alarm::CleanRequired: return "PM-CLN-01";
    case Alarm::UnloadWaitTooLong: return "WT-01";
    case Alarm::PulsesStopped: return "PM-PLS-01";
    case Alarm::MissingPulseOnce: return "FDC-MP-00";
    case Alarm::PulseDeviation: return "FDC-PK-01";
    case Alarm::TvLockHigh: return "FDC-TV-01";
    case Alarm::TvLockTrend: return "FDC-TV-02";
  }
  return "?";
}

}  // namespace aldex::pmc
