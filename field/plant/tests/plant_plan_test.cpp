// Virtual Plant: physics models, time modes, fault injection (W2).
#include "aldex/testing/Planned.hpp"

// PLT-01 heater
TEST(PLT01, SettlesAtAnalyticTemperature) {
  ALDEX_PLANNED("W2", "constant output u ends at Tamb + R * P * u");
}
TEST(PLT01, RespondsOnlyAfterTwoSecondDeadTime) {
  ALDEX_PLANNED("W2", "no temperature change before theta = 2 s");
}
TEST(PLT01, ChambersDifferByAtMostFivePercent) {
  ALDEX_PLANNED("W2", "three chambers respond differently, parameters within 5 %");
}
TEST(PLT01, BrokenHeaterCoolsToAmbient) {
  ALDEX_PLANNED("W2", "with the heater broken, output has no effect");
}
TEST(PLT01, DivergenceBecomesSensorBreakFault) {
  ALDEX_PLANNED("W2", "NaN or out of range freezes the plant and reports a sensor break");
}

// PLT-02 pressure, flow, valves
TEST(PLT02, PressureSettlesAtInflowOverConductance) {
  ALDEX_PLANNED("W2", "P ends at Qin / C(phi)");
}
TEST(PLT02, AldPulseRaisesPressure) {
  ALDEX_PLANNED("W2", "an open ALD valve adds inflow and produces a pressure peak");
}
TEST(PLT02, MfcReaches63PercentAfter300ms) { ALDEX_PLANNED("W2", "first-order lag, tau = 300 ms"); }
TEST(PLT02, ValveOpensAfter3msAndClosesAfter4ms) {
  ALDEX_PLANNED("W2", "delays stay within 0.5 ms of nominal");
}
TEST(PLT02, ValveDelayIsFixedBySeed) {
  ALDEX_PLANNED("W2", "the same seed gives every valve the same delay again");
}
TEST(PLT02, ValveCounterCountsEachCycle) {
  ALDEX_PLANNED("W2", "one open + close adds one to the lifetime counter");
}
TEST(PLT02, GasWithoutPumpRaisesOverPressure) {
  ALDEX_PLANNED("W2", "over-pressure signal when gas flows and the pump is off");
}

// PLT-04 time modes
TEST(PLT04, SameSeedGivesBitIdenticalRun) {
  ALDEX_PLANNED("W2", "two virtual-time runs with one seed match bit for bit");
}
TEST(PLT04, TenPlantStepsPerPlcScan) { ALDEX_PLANNED("W2", "0.1 ms plant step, 1 ms PLC scan"); }
TEST(PLT04, SpeedUpIsRejectedInRealtimeMode) {
  ALDEX_PLANNED("W2", "request refused and a warning logged");
}

// PLT-05 sensor noise, PLT-06 fault injection
TEST(PLT05, InvalidProfileFallsBackToRealistic) {
  ALDEX_PLANNED("W2", "starts with the realistic profile and logs a warning");
}
TEST(PLT06, ConflictingFaultsAreRejected) {
  ALDEX_PLANNED("W2", "stuck-open and stuck-closed on one valve cannot be combined");
}
TEST(PLT06, EachInjectionIsLabelled) {
  ALDEX_PLANNED("W2", "fault type, target and time are stored as the ground-truth label");
}
