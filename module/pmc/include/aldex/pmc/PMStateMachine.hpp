#pragma once

#include "aldex/pmc/PMState.hpp"

namespace aldex::pmc {

// Spec 2.2. Demo times; a real tool cleans and seasons for hours.
struct PmParams {
  int heatMinMs = 20'000;
  int heatMaxMs = 60'000;
  double heatBandC = 1.0;
  int stabMs = 10'000;
  int aldCycles = 40;
  int missingPulseLimit = 2;  // consecutive
  int postMs = 8'000;
  int pumpMinMs = 6'000;
  int pumpMaxMs = 20'000;
  double basePressureTorr = 0.05;
  double processTorr = 1.0;  // the PLC holds it with the throttle valve
  // About where the throttle valve gives 1.00 Torr at 200 sccm per line. Only for pulses before the
  // first wafer has shown the right position, such as SEASON.
  double processThrottlePct = 38.0;
  int unloadWaitMs = 20'000;
  int gateInhibitMs = 15'000;
  double heaterAlarmBelowC = 295.0;
  int cleanVentMs = 5'000;
  int cleanSwapMs = 10'000;
  int cleanPumpMs = 6'000;
  int leakCheckMs = 5'000;
  double rorLimitMTorrPerMin = 5.0;
  int seasonCycles = 20;
  double monitorThkLimitPct = 3.0;
  int monitorParticleLimit = 20;
};

// Facts the state machine needs from outside to decide on a command or a transition.
// Filled by PMCController from the PLC image, RecipeExecutor, FdcMonitor and the CTC.
struct Context {
  bool waferInside = false;
  bool gateOpen = false;
  bool faultActive = false;  // heater break ... (not leaks, not valves)
  bool heaterFault = false;  // HTR_OK = 0; also set faultActive
  // Separate from faultActive: a leaking module must still be able to START_PM, because the
  // leak check inside CLEAN is what finds the leak (TC-06).
  bool leakPresent = false;
  // FDC-MP-01 and no good pulse since. Separate for the same reason: only the pulses of SEASON can
  // show that the valve is repaired.
  bool valveBroken = false;
  bool cleanRequired = false;
  double chamberTorr = 0.02;
  double tmTorr = 0.10;
  double heaterC = 300.0;
  double heaterSetC = 300.0;
  bool aldValveOpen = false;     // ALD1 or ALD2
  bool otherTmGateOpen = false;  // PLC-IL-09

  int cyclesDone = 0;               // ALD / SEASON / MONITOR cycles since the state was entered
  bool pulsesStopped = false;       // the PLC refused the table or an interlock ended it
  int consecutiveMissedPulses = 0;  // from FdcMonitor
  double rorMTorrPerMin = 0.0;      // valid at the end of the leak check
  bool monitorMeasured = false;     // metrology result below is ready
  double monitorThkDevPct = 0.0;
  int monitorParticles = 0;
};

class PMStateMachine {
public:
  PMStateMachine() = default;
  explicit PMStateMachine(const PmParams& params) : p_(params) {}

  // Between wafers only: the times of the current state would change while it runs.
  void setParams(const PmParams& params) noexcept { p_ = params; }

  // Spec 2.3: command x state table. Accepting a command may change the state.
  CmdResult onCommand(Cmd c, const Context& ctx);

  // Spec 2.1: minimum times, timeouts and alarm transitions. Call every 10 ms.
  // At most one transition and one alarm per tick. Returns the alarm raised, if any.
  Alarm onTickMs(int dtMs, const Context& ctx);

  [[nodiscard]] PMState state() const noexcept { return s_; }
  [[nodiscard]] Outputs outputs() const noexcept;
  [[nodiscard]] bool disablePending() const noexcept { return disablePending_; }

  // Result of the current or last wafer. Reset by RUN.
  [[nodiscard]] WaferResult waferResult() const noexcept { return result_; }
  [[nodiscard]] int waferCycles() const noexcept { return waferCycles_; }  // n of PARTIAL n/40

  // Test / recovery hook: force a state.
  void forceState(PMState s) noexcept { enter(s); }

private:
  void enter(PMState s) noexcept;
  void abortWafer(const Context& ctx) noexcept;
  Alarm checkHeater(const Context& ctx) noexcept;
  Alarm checkPulses(const Context& ctx) noexcept;
  Alarm tickIdle(int dtMs, const Context& ctx) noexcept;
  Alarm tickDone(const Context& ctx) noexcept;
  Alarm tickClean(const Context& ctx) noexcept;
  Alarm tickMonitor(const Context& ctx) noexcept;

  PmParams p_{};
  PMState s_ = PMState::Idle;
  bool disablePending_ = false;     // go to DISABLED instead of IDLE after wafer out
  bool requalRequired_ = false;     // PM started but not approved yet: ENABLE is blocked
  bool heaterAlarmRaised_ = false;  // raise PM-TC-02 once per fault
  bool unloadWaitRaised_ = false;   // raise WT-01 once per wafer
  WaferResult result_ = WaferResult::None;
  int waferCycles_ = 0;
  int stateMs_ = 0;         // time in current state
  int overPressureMs_ = 0;  // IDLE: how long P has been above P_TM
};

}  // namespace aldex::pmc
