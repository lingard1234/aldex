// E17: time from a fault to the safe state, over the whole Module (plant, PLC, PMC).
// The bounds come from the spec. docs/test-plan.md lists the source of each one.
#include "aldex/testing/Planned.hpp"

TEST(E17, TemperatureSpikeTurnsTheHeaterOffWithinOneScan) {
  ALDEX_PLANNED("W3",
                "PLC-03: reading above 450 C or a broken sensor forces the heater output off");
}
TEST(E17, StuckAldValveAbortsAtTheSecondMissedPulse) {
  ALDEX_PLANNED("W4", "PMC 4.3: FDC-MP-01 on the second cycle, ALD valves closed, state POST");
}
TEST(E17, SlowPumpHoldsAfterTwentySeconds) {
  ALDEX_PLANNED("W4", "PMC 2.1: PM-PD-01, HOLD with the gate blocked");
}
TEST(E17, PressureAboveTmDisablesAnIdlePmAfterFifteenSeconds) {
  ALDEX_PLANNED("W4", "PMC 2.1: PM-GI-01, DISABLED");
}
TEST(E17, OutOfOrderCommandChangesNoOutput) {
  ALDEX_PLANNED("W4", "PMC 2.3: refused with its reason, state and PLC outputs unchanged");
}
TEST(E17, LostCtcFinishesTheWaferAndStartsNoNewOne) {
  ALDEX_PLANNED("W5", "proposed, not in the spec: no RUN is accepted until the CTC is back");
}
