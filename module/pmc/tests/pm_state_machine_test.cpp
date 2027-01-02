// Spec 2.3: command x state table.
#include "aldex/pmc/PMStateMachine.hpp"

#include <gtest/gtest.h>

using namespace aldex::pmc;

TEST(CommandTable, RunNeedsIdleWaferAndClosedGate) {
  PMStateMachine sm;
  Context ctx;
  EXPECT_EQ(sm.onCommand(Cmd::Run, ctx).reason, Reason::NoWafer);
  ctx.waferInside = true;
  ctx.gateOpen = true;
  EXPECT_EQ(sm.onCommand(Cmd::Run, ctx).reason, Reason::GateOpen);
  ctx.gateOpen = false;
  EXPECT_TRUE(sm.onCommand(Cmd::Run, ctx).accepted);
  EXPECT_EQ(sm.state(), PMState::Heat);
  EXPECT_EQ(sm.onCommand(Cmd::Run, ctx).reason, Reason::NotIdle);
}

TEST(CommandTable, AbortOnlyBeforePost) {
  PMStateMachine sm;
  Context ctx;
  for (auto s : {PMState::Heat, PMState::Stab, PMState::Ald}) {
    sm.forceState(s);
    EXPECT_TRUE(sm.onCommand(Cmd::Abort, ctx).accepted);
    EXPECT_EQ(sm.state(), PMState::Post);
  }
  for (auto s : {PMState::Post, PMState::Pump, PMState::Idle}) {
    sm.forceState(s);
    EXPECT_EQ(sm.onCommand(Cmd::Abort, ctx).reason, Reason::NotAbortable);
  }
}

TEST(CommandTable, EnableRejectedWhileFaultOrCleanRequired) {
  PMStateMachine sm;
  sm.forceState(PMState::Disabled);
  Context ctx;
  ctx.faultActive = true;
  EXPECT_EQ(sm.onCommand(Cmd::Enable, ctx).reason, Reason::FaultActive);
  ctx.faultActive = false;
  ctx.cleanRequired = true;
  EXPECT_EQ(sm.onCommand(Cmd::Enable, ctx).reason, Reason::CleanRequired);
  ctx.cleanRequired = false;
  EXPECT_TRUE(sm.onCommand(Cmd::Enable, ctx).accepted);
  EXPECT_EQ(sm.state(), PMState::Idle);
}

TEST(CommandTable, EnableRejectedWithWaferInside) {
  PMStateMachine sm;
  sm.forceState(PMState::Disabled);
  Context ctx;
  ctx.waferInside = true;
  EXPECT_EQ(sm.onCommand(Cmd::Enable, ctx).reason, Reason::WaferInside);
  EXPECT_EQ(sm.state(), PMState::Disabled);
  ctx.waferInside = false;
  EXPECT_TRUE(sm.onCommand(Cmd::Enable, ctx).accepted);
}

TEST(CommandTable, EnableRejectedWhileLeaking) {
  PMStateMachine sm;
  sm.forceState(PMState::Disabled);
  Context ctx;
  ctx.leakPresent = true;
  EXPECT_EQ(sm.onCommand(Cmd::Enable, ctx).reason, Reason::FaultActive);
  EXPECT_TRUE(sm.onCommand(Cmd::StartPm, ctx).accepted);  // TC-06 starts a PM on a leaking module
}

TEST(CommandTable, EnableWhileWaitingForApproval) {
  PMStateMachine sm;
  sm.forceState(PMState::MonWait);
  EXPECT_EQ(sm.onCommand(Cmd::Enable, Context{}).reason, Reason::WaitApproval);
  EXPECT_EQ(sm.state(), PMState::MonWait);
}

TEST(CommandTable, DisableDuringProcessIsDeferredUntilIdle) {
  PMStateMachine sm;
  sm.forceState(PMState::Ald);
  Context ctx;
  EXPECT_TRUE(sm.onCommand(Cmd::Disable, ctx).accepted);
  EXPECT_EQ(sm.state(), PMState::Ald);
  EXPECT_TRUE(sm.disablePending());
  sm.forceState(PMState::Idle);  // wafer unloaded
  EXPECT_EQ(sm.state(), PMState::Disabled);
}

TEST(CommandTable, StartPmNeedsEmptyHealthyDisabledModule) {
  PMStateMachine sm;
  sm.forceState(PMState::Disabled);
  Context ctx;
  ctx.waferInside = true;
  EXPECT_EQ(sm.onCommand(Cmd::StartPm, ctx).reason, Reason::WaferInside);
  ctx.waferInside = false;
  EXPECT_TRUE(sm.onCommand(Cmd::StartPm, ctx).accepted);
  EXPECT_EQ(sm.state(), PMState::Clean);
}

TEST(CommandTable, ApproveOnlyInMonWait) {
  PMStateMachine sm;
  Context ctx;
  EXPECT_EQ(sm.onCommand(Cmd::Approve, ctx).reason, Reason::NotWaiting);
  sm.forceState(PMState::MonWait);
  EXPECT_TRUE(sm.onCommand(Cmd::Approve, ctx).accepted);
  EXPECT_EQ(sm.state(), PMState::Idle);
}

// A wafer that is still inside may leave. Nothing may come in.
TEST(CommandTable, GateRequestInDisabledIsForUnloadingOnly) {
  PMStateMachine sm;
  Context ctx;
  ctx.chamberTorr = 0.02;
  ASSERT_TRUE(sm.onCommand(Cmd::Disable, ctx).accepted);
  EXPECT_EQ(sm.onCommand(Cmd::GateReq, ctx).reason, Reason::NotIdle);
  ctx.waferInside = true;
  EXPECT_TRUE(sm.onCommand(Cmd::GateReq, ctx).accepted);
  EXPECT_EQ(sm.state(), PMState::Disabled);
  ctx.chamberTorr = 1.0;
  EXPECT_EQ(sm.onCommand(Cmd::GateReq, ctx).reason, Reason::Il05Pressure);
  ctx.aldValveOpen = true;
  EXPECT_EQ(sm.onCommand(Cmd::GateReq, ctx).reason, Reason::Il05Valve);
  ctx.otherTmGateOpen = true;
  EXPECT_EQ(sm.onCommand(Cmd::GateReq, ctx).reason, Reason::Il09OtherGate);
}

TEST(CommandTable, GateRequestChecksIl09ThenIl05) {
  PMStateMachine sm;
  Context ctx;
  ctx.otherTmGateOpen = true;
  ctx.chamberTorr = 1.0;
  EXPECT_EQ(sm.onCommand(Cmd::GateReq, ctx).reason, Reason::Il09OtherGate);
  ctx.otherTmGateOpen = false;
  ctx.aldValveOpen = true;
  EXPECT_EQ(sm.onCommand(Cmd::GateReq, ctx).reason, Reason::Il05Valve);
  ctx.aldValveOpen = false;
  EXPECT_EQ(sm.onCommand(Cmd::GateReq, ctx).reason, Reason::Il05Pressure);
  ctx.chamberTorr = 0.02;
  EXPECT_TRUE(sm.onCommand(Cmd::GateReq, ctx).accepted);
}
