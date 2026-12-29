#pragma once

#include "aldex/pmc/PMState.hpp"

namespace aldex::pmc {

// Facts the state machine needs from outside to decide on a command.
// Filled by PMCController from the PLC image and the CTC.
struct Context {
  bool waferInside = false;
  bool gateOpen = false;
  bool faultActive = false;     // heater break, leak, stuck valve ...
  bool cleanRequired = false;
  double chamberTorr = 0.02;
  double tmTorr = 0.10;
  bool aldValveOpen = false;    // ALD1 or ALD2
  bool otherTmGateOpen = false; // PLC-IL-09
};

class PMStateMachine {
public:
  // Spec 2.3: command x state table. Accepting a command may change the state.
  CmdResult onCommand(Cmd c, const Context& ctx);

  // W2+: step timers, timeouts, FDC hooks. Not implemented yet (TC-01.. are red).
  void onTickMs(int dtMs, const Context& ctx);

  [[nodiscard]] PMState state() const noexcept { return s_; }
  [[nodiscard]] bool disablePending() const noexcept { return disablePending_; }

  // Test / recovery hook: force a state (used by acceptance tests until onTick exists).
  void forceState(PMState s) noexcept { enter(s); }

private:
  void enter(PMState s) noexcept;

  PMState s_ = PMState::Idle;
  bool disablePending_ = false; // DISABLE during processing: apply after wafer out
  int stateMs_ = 0;             // time in current state (timeouts)
};

}  // namespace aldex::pmc
