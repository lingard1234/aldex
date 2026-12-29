// Acceptance tests from the spec, section 6.1. Expected values come from prototype v6.
// They start DISABLED (red) and get enabled week by week as the features land.
#include <gtest/gtest.h>

#define ALDEX_TODO(week) GTEST_SKIP() << "not implemented yet (" week ")"

TEST(Acceptance, TC01_S1_Normal25Wafers_25Complete_NoFalseFdc) { ALDEX_TODO("W5"); }
TEST(Acceptance, TC02_S0_DeadlockDetectedAt241s) { ALDEX_TODO("W5"); }
TEST(Acceptance, TC03_StuckAld1_WarnThenAbortPartial1of40) { ALDEX_TODO("W4"); }
TEST(Acceptance, TC04_SlowPumpDuringProcess_HoldCompleteWithAlarm) { ALDEX_TODO("W2"); }
TEST(Acceptance, TC05_SlowPumpWhileIdle_GateInhibitDisable) { ALDEX_TODO("W3"); }
TEST(Acceptance, TC06_LeakCheckRor_FailThenPass) { ALDEX_TODO("W4"); }
TEST(Acceptance, TC07_MonitorWafer_PassThenApprove) { ALDEX_TODO("W4"); }
TEST(Acceptance, TC08_JobAbort_Partial2NotProcessed23AllHome) { ALDEX_TODO("W5"); }
TEST(Acceptance, TC09_StartRejectedWithActiveAlarm) { ALDEX_TODO("W5"); }
TEST(Acceptance, TC10_NoGateInterlockViolationWholeRun) { ALDEX_TODO("W3"); }
TEST(Acceptance, TC11_TwoPmDown_S1KeepsOneLlForUnload) { ALDEX_TODO("W5"); }
TEST(Acceptance, TC12_MfcDrift_FdcWarnInterlockSafeStopMesReport) { ALDEX_TODO("W8"); }
TEST(Acceptance, TC13_BlackBoxDumpOnAlarm_FirstOutCause) { ALDEX_TODO("W4"); }
TEST(Acceptance, TC14_ReplayDumpReproducesSameAlarm) { ALDEX_TODO("W8"); }
