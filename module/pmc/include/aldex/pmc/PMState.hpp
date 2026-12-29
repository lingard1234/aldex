#pragma once
// Names follow the Notion spec "PMC 상태 머신 명세서" section 2.

#include <string_view>

namespace aldex::pmc {

enum class PMState {
  Idle, Heat, Stab, Ald, Post, Pump, Done,
  Hold, Disabled, Clean, LkHold, Season, Monitor, MonWait,
};

enum class Cmd { Run, Abort, Enable, Disable, StartPm, Approve, GateReq };

enum class WaferResult { None, Complete, CompleteWithAlarm, Partial, NotProcessed };

// Rejection reason codes shown on the MMI (spec 2.3).
enum class Reason {
  None,
  NotIdle, NoWafer, GateOpen,
  NotAbortable,
  FaultActive, CleanRequired, WaitApproval,
  WaferInside,
  NotWaiting,
  Il05Pressure, Il05Valve, Il09OtherGate,
};

struct CmdResult {
  bool accepted = false;
  Reason reason = Reason::None;
  static constexpr CmdResult ok() { return {true, Reason::None}; }
  static constexpr CmdResult no(Reason r) { return {false, r}; }
};

std::string_view toString(PMState s) noexcept;
std::string_view toString(Reason r) noexcept;

}  // namespace aldex::pmc
