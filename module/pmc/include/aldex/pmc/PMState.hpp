#pragma once
// Names follow the Notion spec "PMC 상태 머신 명세서" section 2.

#include <string_view>

namespace aldex::pmc {

enum class PMState {
  Idle,
  Heat,
  Stab,
  Ald,
  Post,
  Pump,
  Done,
  Hold,
  Disabled,
  Clean,
  LkHold,
  Season,
  Monitor,
  MonWait,
};

enum class Cmd { Run, Abort, Enable, Disable, StartPm, Approve, GateReq };

enum class WaferResult { None, Complete, CompleteWithAlarm, Partial, NotProcessed };

// Rejection reason codes shown on the MMI (spec 2.3).
enum class Reason {
  None,
  NotIdle,
  NoWafer,
  GateOpen,
  NotAbortable,
  FaultActive,
  CleanRequired,
  WaitApproval,
  WaferInside,
  NotWaiting,
  Il05Pressure,
  Il05Valve,
  Il09OtherGate,
};

// Alarm codes of a PM (spec 4.3). PMStateMachine raises those up to PulsesStopped, FdcMonitor the
// warnings after it. ACK and CLEAR belong to AlarmManager.
enum class Alarm {
  None,
  HeaterDeviation,    // PM-TC-02
  PreHeatTimeout,     // PM-HT-01
  MissingPulse,       // FDC-MP-01
  PumpDownTimeout,    // PM-PD-01
  GateInhibit,        // PM-GI-01
  LeakCheckFail,      // PM-LK-01
  MonitorWaferFail,   // PM-MON-02
  CleanRequired,      // PM-CLN-01 (warning)
  UnloadWaitTooLong,  // WT-01 (warning)
  PulsesStopped,      // PM-PLS-01, not in the spec yet (docs/test-plan.md)
  MissingPulseOnce,   // FDC-MP-00 (warning)
  PulseDeviation,     // FDC-PK-01 (warning)
  TvLockHigh,         // FDC-TV-01 (warning)
  TvLockTrend,        // FDC-TV-02 (warning)
};

// Throttle valve mode.
enum class TvMode { Open, PressureControl, PositionHold, Vent, Isolated };

// "Outputs while in state" column of spec 2.1. The Soft PLC re-checks hard interlocks (W3).
struct Outputs {
  TvMode tv = TvMode::Open;
  int n2Sccm = 0;                    // per carrier line
  bool runAldCycles = false;         // RecipeExecutor may pulse ALD1 / ALD2
  bool pressureAlarmMasked = false;  // 50 ms pulses are faster than the throttle valve
  bool gateInhibit = false;
};

struct CmdResult {
  bool accepted = false;
  Reason reason = Reason::None;
  static constexpr CmdResult ok() { return {true, Reason::None}; }
  static constexpr CmdResult no(Reason r) { return {false, r}; }
};

std::string_view toString(PMState s) noexcept;
std::string_view toString(Reason r) noexcept;
std::string_view toString(WaferResult r) noexcept;
std::string_view toString(Alarm a) noexcept;  // alarm code, e.g. "PM-HT-01"

}  // namespace aldex::pmc
