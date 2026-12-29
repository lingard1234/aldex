#include "aldex/pmc/PMStateMachine.hpp"

namespace aldex::pmc {

namespace {
constexpr bool processing(PMState s) {
  return s == PMState::Heat || s == PMState::Stab || s == PMState::Ald ||
         s == PMState::Post || s == PMState::Pump;
}
}  // namespace

CmdResult PMStateMachine::onCommand(Cmd c, const Context& ctx) {
  switch (c) {
    case Cmd::Run:
      if (s_ != PMState::Idle) return CmdResult::no(Reason::NotIdle);
      if (!ctx.waferInside) return CmdResult::no(Reason::NoWafer);
      if (ctx.gateOpen) return CmdResult::no(Reason::GateOpen);
      enter(PMState::Heat);
      return CmdResult::ok();

    case Cmd::Abort:
      // POST / PUMP are already the safe sequence; aborting them changes nothing.
      if (s_ != PMState::Heat && s_ != PMState::Stab && s_ != PMState::Ald)
        return CmdResult::no(Reason::NotAbortable);
      enter(PMState::Post);
      return CmdResult::ok();

    case Cmd::Enable:
      if (s_ != PMState::Disabled) return CmdResult::no(Reason::NotIdle);
      if (ctx.faultActive) return CmdResult::no(Reason::FaultActive);
      if (ctx.cleanRequired) return CmdResult::no(Reason::CleanRequired);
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
      enter(PMState::Clean);
      return CmdResult::ok();

    case Cmd::Approve:
      if (s_ != PMState::MonWait) return CmdResult::no(Reason::NotWaiting);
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

void PMStateMachine::onTickMs(int dtMs, const Context& /*ctx*/) {
  stateMs_ += dtMs;
  // TODO(W2): HEAT >= 20 s & |dT| < 1 C -> STAB, 60 s -> timeout, ... (spec 2.1)
}

void PMStateMachine::enter(PMState s) noexcept {
  s_ = s;
  stateMs_ = 0;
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

}  // namespace aldex::pmc
