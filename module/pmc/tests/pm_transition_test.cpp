// Spec 2.1: minimum times, timeouts and alarm transitions, driven by a 10 ms tick.
#include <gtest/gtest.h>

#include <vector>

#include "aldex/pmc/PMStateMachine.hpp"

using namespace aldex::pmc;

namespace {

constexpr int kTickMs = 10;

class Transition : public ::testing::Test {
protected:
  // Ticks for `ms` and collects every alarm raised on the way.
  void run(int ms) {
    for (int t = 0; t < ms; t += kTickMs) {
      if (const Alarm a = sm.onTickMs(kTickMs, ctx); a != Alarm::None) alarms.push_back(a);
    }
  }
  void startWafer() {
    ctx.waferInside = true;
    ASSERT_TRUE(sm.onCommand(Cmd::Run, ctx).accepted);
  }

  PMStateMachine sm;
  Context ctx;
  std::vector<Alarm> alarms;
};

using Alarms = std::vector<Alarm>;

TEST_F(Transition, NormalWaferRunsThroughAllStepsAtSpecTimes) {
  startWafer();
  run(19'990);
  EXPECT_EQ(sm.state(), PMState::Heat);
  run(10);
  EXPECT_EQ(sm.state(), PMState::Stab);
  run(9'990);
  EXPECT_EQ(sm.state(), PMState::Stab);
  run(10);
  EXPECT_EQ(sm.state(), PMState::Ald);
  ctx.cyclesDone = 39;
  run(1'000);
  EXPECT_EQ(sm.state(), PMState::Ald);
  ctx.cyclesDone = 40;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Post);
  run(8'000);
  EXPECT_EQ(sm.state(), PMState::Pump);
  EXPECT_EQ(sm.waferResult(), WaferResult::None);
  run(6'000);
  EXPECT_EQ(sm.state(), PMState::Done);
  EXPECT_EQ(sm.waferResult(), WaferResult::Complete);
  EXPECT_EQ(sm.waferCycles(), 40);
  ctx.waferInside = false;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Idle);
  EXPECT_EQ(alarms, Alarms{});
}

TEST_F(Transition, HeatWaitsForTemperatureThenTimesOut) {
  startWafer();
  ctx.heaterC = 299.0;  // |dT| must be below 1 C, not equal
  run(60'000);
  EXPECT_EQ(sm.state(), PMState::Heat);
  run(10);
  EXPECT_EQ(sm.state(), PMState::Post);
  EXPECT_EQ(sm.waferResult(), WaferResult::NotProcessed);
  EXPECT_EQ(alarms, Alarms{Alarm::PreHeatTimeout});
}

TEST_F(Transition, HeatFinishesLateWhenTemperatureRecovers) {
  startWafer();
  ctx.heaterC = 294.0;
  run(30'000);
  EXPECT_EQ(sm.state(), PMState::Heat);
  ctx.heaterC = 299.5;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Stab);
}

TEST_F(Transition, AbortCommandSetsResultByStep) {
  for (auto s : {PMState::Heat, PMState::Stab}) {
    sm.forceState(s);
    EXPECT_TRUE(sm.onCommand(Cmd::Abort, ctx).accepted);
    EXPECT_EQ(sm.waferResult(), WaferResult::NotProcessed);
  }
  sm.forceState(PMState::Ald);
  ctx.cyclesDone = 12;
  EXPECT_TRUE(sm.onCommand(Cmd::Abort, ctx).accepted);
  EXPECT_EQ(sm.waferResult(), WaferResult::Partial);
  EXPECT_EQ(sm.waferCycles(), 12);
}

TEST_F(Transition, TwoMissedPulsesAbortAsPartialThenDisable) {
  startWafer();
  sm.forceState(PMState::Ald);
  ctx.cyclesDone = 1;
  ctx.consecutiveMissedPulses = 1;
  run(100);
  EXPECT_EQ(sm.state(), PMState::Ald);
  ctx.consecutiveMissedPulses = 2;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Post);
  EXPECT_EQ(sm.waferResult(), WaferResult::Partial);
  EXPECT_EQ(sm.waferCycles(), 1);
  EXPECT_EQ(alarms, Alarms{Alarm::MissingPulse});
  run(14'000);
  EXPECT_EQ(sm.state(), PMState::Done);
  EXPECT_EQ(sm.waferResult(), WaferResult::Partial);
  ctx.waferInside = false;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Disabled);
}

TEST_F(Transition, HeaterFaultAbortsOnceBelow295AndDisablesAfterUnload) {
  startWafer();
  sm.forceState(PMState::Stab);
  ctx.heaterFault = ctx.faultActive = true;
  run(1'000);  // still hot: no alarm yet
  EXPECT_EQ(sm.state(), PMState::Stab);
  ctx.heaterC = 294.9;
  run(14'010);
  EXPECT_EQ(sm.state(), PMState::Done);
  EXPECT_EQ(sm.waferResult(), WaferResult::NotProcessed);
  EXPECT_EQ(alarms, Alarms{Alarm::HeaterDeviation});
  ctx.waferInside = false;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Disabled);
}

TEST_F(Transition, HeaterFaultInIdleDisables) {
  ctx.heaterFault = ctx.faultActive = true;
  ctx.heaterC = 290.0;
  run(100);
  EXPECT_EQ(sm.state(), PMState::Disabled);
  EXPECT_EQ(alarms, Alarms{Alarm::HeaterDeviation});
}

TEST_F(Transition, PumpTimeoutHoldsAndResumesWhenLeakIsFixed) {
  startWafer();
  sm.forceState(PMState::Pump);
  ctx.leakPresent = true;
  ctx.chamberTorr = 0.12;
  run(20'000);
  EXPECT_EQ(sm.state(), PMState::Pump);
  run(10);
  EXPECT_EQ(sm.state(), PMState::Hold);
  EXPECT_TRUE(sm.outputs().gateInhibit);
  EXPECT_EQ(alarms, Alarms{Alarm::PumpDownTimeout});
  run(60'000);
  EXPECT_EQ(sm.state(), PMState::Hold);
  ctx.leakPresent = false;
  ctx.chamberTorr = 0.05;  // limit is inclusive
  run(10);
  EXPECT_EQ(sm.state(), PMState::Pump);
  run(6'000);
  EXPECT_EQ(sm.state(), PMState::Done);
  EXPECT_EQ(sm.waferResult(), WaferResult::CompleteWithAlarm);
}

TEST_F(Transition, PumpTimeoutKeepsPartialResult) {
  sm.forceState(PMState::Ald);
  ctx.cyclesDone = 5;
  ASSERT_TRUE(sm.onCommand(Cmd::Abort, ctx).accepted);
  ctx.leakPresent = true;
  ctx.chamberTorr = 0.12;
  run(8'000 + 20'010);
  EXPECT_EQ(sm.state(), PMState::Hold);
  EXPECT_EQ(sm.waferResult(), WaferResult::Partial);
}

TEST_F(Transition, UnloadWaitIsReportedOncePerWafer) {
  ctx.waferInside = true;
  sm.forceState(PMState::Done);
  run(20'000);
  EXPECT_EQ(alarms, Alarms{});
  run(30'000);
  EXPECT_EQ(alarms, Alarms{Alarm::UnloadWaitTooLong});
  EXPECT_EQ(sm.state(), PMState::Done);
}

TEST_F(Transition, CleanRequiredDisablesAfterUnload) {
  ctx.waferInside = true;
  ctx.cleanRequired = true;
  sm.forceState(PMState::Done);
  run(100);
  EXPECT_EQ(sm.state(), PMState::Done);
  ctx.waferInside = false;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Disabled);
  EXPECT_EQ(alarms, Alarms{Alarm::CleanRequired});
}

TEST_F(Transition, IdleOverPressureMustBeContinuousFor15s) {
  ctx.chamberTorr = 0.12;
  run(14'990);
  ctx.chamberTorr = 0.02;
  run(10);
  ctx.chamberTorr = 0.12;
  run(14'990);
  EXPECT_EQ(sm.state(), PMState::Idle);
  run(10);
  EXPECT_EQ(sm.state(), PMState::Disabled);
  EXPECT_EQ(alarms, Alarms{Alarm::GateInhibit});
}

TEST_F(Transition, MaintenancePassesThroughLeakRepairToApproval) {
  sm.forceState(PMState::Disabled);
  ctx.cleanRequired = true;
  ctx.leakPresent = true;
  ctx.rorMTorrPerMin = 239.8;
  ASSERT_TRUE(sm.onCommand(Cmd::StartPm, ctx).accepted);
  EXPECT_EQ(sm.outputs().tv, TvMode::Vent);
  run(25'990);
  EXPECT_EQ(sm.state(), PMState::Clean);
  EXPECT_EQ(sm.outputs().tv, TvMode::Isolated);
  run(10);
  EXPECT_EQ(sm.state(), PMState::LkHold);
  EXPECT_EQ(alarms, Alarms{Alarm::LeakCheckFail});

  ctx.leakPresent = false;
  ctx.rorMTorrPerMin = 1.2;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Clean);
  EXPECT_EQ(sm.outputs().tv, TvMode::Open);  // back at PUMP DOWN, not VENT
  run(11'000);
  EXPECT_EQ(sm.state(), PMState::Season);

  ctx.cyclesDone = 20;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Monitor);
  ctx.cyclesDone = 40;
  run(1'000);
  EXPECT_EQ(sm.state(), PMState::Monitor);  // waits for metrology
  ctx.monitorMeasured = true;
  ctx.monitorThkDevPct = 0.5;
  ctx.monitorParticles = 11;
  run(10);
  EXPECT_EQ(sm.state(), PMState::MonWait);

  ctx.cleanRequired = false;
  EXPECT_TRUE(sm.onCommand(Cmd::Approve, ctx).accepted);
  EXPECT_EQ(sm.state(), PMState::Idle);
}

TEST_F(Transition, FailedMonitorWaferBlocksEnableUntilRequalified) {
  sm.forceState(PMState::Disabled);
  ASSERT_TRUE(sm.onCommand(Cmd::StartPm, ctx).accepted);
  sm.forceState(PMState::Monitor);
  ctx.cyclesDone = 40;
  ctx.monitorMeasured = true;
  ctx.monitorParticles = 21;
  run(10);
  EXPECT_EQ(sm.state(), PMState::Disabled);
  EXPECT_EQ(alarms, Alarms{Alarm::MonitorWaferFail});
  EXPECT_EQ(sm.onCommand(Cmd::Enable, ctx).reason, Reason::CleanRequired);
  EXPECT_TRUE(sm.onCommand(Cmd::StartPm, ctx).accepted);
}

TEST_F(Transition, OutputsFollowSpecTable) {
  sm.forceState(PMState::Idle);
  EXPECT_EQ(sm.outputs().n2Sccm, 50);
  EXPECT_EQ(sm.outputs().tv, TvMode::Open);
  sm.forceState(PMState::Heat);
  EXPECT_EQ(sm.outputs().n2Sccm, 200);
  EXPECT_EQ(sm.outputs().tv, TvMode::PressureControl);
  sm.forceState(PMState::Ald);
  EXPECT_EQ(sm.outputs().tv, TvMode::PositionHold);
  EXPECT_TRUE(sm.outputs().runAldCycles);
  EXPECT_TRUE(sm.outputs().pressureAlarmMasked);
  sm.forceState(PMState::Pump);
  EXPECT_EQ(sm.outputs().n2Sccm, 0);
  EXPECT_EQ(sm.outputs().tv, TvMode::Open);
  EXPECT_FALSE(sm.outputs().runAldCycles);
}

TEST(TransitionTimer, DoesNotOverflowInALongIdle) {
  PMStateMachine sm;
  sm.forceState(PMState::Disabled);
  const Context ctx;
  for (int i = 0; i < 4; ++i) (void)sm.onTickMs(1'000'000'000, ctx);
  EXPECT_EQ(sm.state(), PMState::Disabled);
}

}  // namespace

// Not in the spec yet, see docs/test-plan.md: an interlock or a refused table ended the pulses.
TEST_F(Transition, PulsesStoppedByThePlcDisableThePm) {
  for (const PMState state : {PMState::Ald, PMState::Season, PMState::Monitor}) {
    PMStateMachine machine;
    machine.forceState(state);
    Context c{.waferInside = true, .cyclesDone = 7};
    EXPECT_EQ(machine.onTickMs(10, c), Alarm::None);
    c.pulsesStopped = true;
    EXPECT_EQ(machine.onTickMs(10, c), Alarm::PulsesStopped);
    if (state == PMState::Ald) {
      EXPECT_EQ(machine.state(), PMState::Post);
      EXPECT_EQ(machine.waferResult(), WaferResult::Partial);
      EXPECT_EQ(machine.waferCycles(), 7);
      EXPECT_TRUE(machine.disablePending());
    } else {
      EXPECT_EQ(machine.state(), PMState::Disabled);
    }
    EXPECT_EQ(machine.onTickMs(10, c), Alarm::None);  // once per stop
  }
  EXPECT_EQ(toString(Alarm::PulsesStopped), "PM-PLS-01");
}
