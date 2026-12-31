// TMC: robot pick and place (TMC-02), load lock (TMC-03).
#include "aldex/tmc/LoadLock.hpp"
#include "aldex/tmc/WaferRobot.hpp"

#include <gtest/gtest.h>

#include <limits>
#include <vector>

using namespace aldex::tmc;

namespace {

constexpr int kTickMs = 10;
constexpr Station kPm1{StationType::ProcessModule, 1};
constexpr Station kAligner{StationType::Aligner, 0};
constexpr RobotInputs kPickReady{.gateOpen = true, .stationHasWafer = true};
constexpr RobotInputs kPlaceReady{.gateOpen = true, .armHasWafer = true};

// Reports the current sub-motion as finished.
RobotEvent finishStep(WaferRobot& robot, RobotInputs& in) {
  in.reached = robot.step();
  return robot.onTickMs(kTickMs, in);
}

void expectRefused(const RobotResult& result, RobotReason reason, const WaferRobot& robot) {
  EXPECT_FALSE(result.accepted);
  EXPECT_EQ(result.reason, reason);
  EXPECT_EQ(robot.step(), RobotStep::Idle);
}

void expectHeld(WaferRobot& robot, const RobotEvent& event, RobotAlarm alarm) {
  EXPECT_EQ(event.alarm, alarm);
  EXPECT_FALSE(event.completed);
  EXPECT_FALSE(event.closeGate);  // the arm may be in the gate
  EXPECT_EQ(robot.step(), RobotStep::Hold);
}

constexpr LoadLockInputs kDoorsClosed{
    .pressureTorr = 760.0, .atmDoorClosed = true, .vacuumGateClosed = true};

// Ticks for ms and returns the last event. Nothing may happen before the last tick.
LoadLockEvent runMs(LoadLock& ll, int ms, const LoadLockInputs& in) {
  LoadLockEvent event;
  for (int t = 0; t < ms; t += kTickMs) {
    EXPECT_FALSE(event.completed) << t;
    EXPECT_EQ(event.alarm, LoadLockAlarm::None) << t;
    event = ll.onTickMs(kTickMs, in);
  }
  return event;
}

LoadLock pumpedDown() {
  LoadLock ll;
  LoadLockInputs in = kDoorsClosed;
  EXPECT_TRUE(ll.pump(in).accepted);
  in.pressureTorr = 0.05;
  EXPECT_TRUE(runMs(ll, 2'000, in).completed);
  EXPECT_EQ(ll.state(), LoadLockState::Vacuum);
  return ll;
}

}  // namespace

// TMC-02 pick and place
TEST(TMC02, PickNeedsAnOpenGateAndAWafer) {
  WaferRobot robot;
  RobotInputs in = kPickReady;
  in.gateOpen = false;
  expectRefused(robot.pick(kPm1, in), RobotReason::GateClosed, robot);
  in = kPickReady;
  in.stationHasWafer = false;
  expectRefused(robot.pick(kPm1, in), RobotReason::StationEmpty, robot);
  in = kPickReady;
  in.armHasWafer = true;
  expectRefused(robot.pick(kPm1, in), RobotReason::ArmOccupied, robot);

  EXPECT_TRUE(robot.pick(kPm1, kPickReady).accepted);
  EXPECT_EQ(robot.step(), RobotStep::Approach);
}

TEST(TMC02, PlaceNeedsAnEmptyStation) {
  WaferRobot robot;
  RobotInputs in = kPlaceReady;
  in.stationHasWafer = true;
  expectRefused(robot.place(kPm1, in), RobotReason::StationOccupied, robot);
  in = kPlaceReady;
  in.gateOpen = false;
  expectRefused(robot.place(kPm1, in), RobotReason::GateClosed, robot);
  in = kPlaceReady;
  in.armHasWafer = false;
  expectRefused(robot.place(kPm1, in), RobotReason::ArmEmpty, robot);

  EXPECT_TRUE(robot.place(kPm1, kPlaceReady).accepted);
  EXPECT_EQ(robot.step(), RobotStep::Approach);
}

TEST(TMC02, PickRunsTheStepsInOrder) {
  WaferRobot robot;
  RobotInputs in = kPickReady;
  ASSERT_TRUE(robot.pick(kPm1, in).accepted);
  for (const RobotStep step : {RobotStep::Approach, RobotStep::LowerZ, RobotStep::Extend}) {
    EXPECT_EQ(robot.step(), step);
    const RobotEvent event = finishStep(robot, in);
    EXPECT_EQ(event.wafer, WaferMove::None);
    EXPECT_FALSE(event.completed);
  }
  EXPECT_EQ(robot.step(), RobotStep::RaiseZ);
  in.armHasWafer = true;
  in.stationHasWafer = false;
  EXPECT_EQ(finishStep(robot, in).wafer, WaferMove::StationToArm);

  EXPECT_EQ(robot.step(), RobotStep::Retract);
  const RobotEvent last = finishStep(robot, in);
  EXPECT_TRUE(last.completed);
  EXPECT_TRUE(last.closeGate);
  EXPECT_EQ(last.alarm, RobotAlarm::None);
  EXPECT_EQ(robot.step(), RobotStep::Idle);
}

TEST(TMC02, PlaceRunsTheStepsInOrder) {
  WaferRobot robot;
  RobotInputs in = kPlaceReady;
  ASSERT_TRUE(robot.place(kPm1, in).accepted);
  for (const RobotStep step : {RobotStep::Approach, RobotStep::RaiseZ, RobotStep::Extend}) {
    EXPECT_EQ(robot.step(), step);
    const RobotEvent event = finishStep(robot, in);
    EXPECT_EQ(event.wafer, WaferMove::None);
    EXPECT_FALSE(event.completed);
  }
  EXPECT_EQ(robot.step(), RobotStep::LowerZ);
  in.armHasWafer = false;
  in.stationHasWafer = true;
  EXPECT_EQ(finishStep(robot, in).wafer, WaferMove::ArmToStation);

  EXPECT_EQ(robot.step(), RobotStep::Retract);
  const RobotEvent last = finishStep(robot, in);
  EXPECT_TRUE(last.completed);
  EXPECT_TRUE(last.closeGate);
  EXPECT_EQ(robot.step(), RobotStep::Idle);
}

TEST(TMC02, AlignerHasNoGate) {
  WaferRobot robot;
  RobotInputs in = kPickReady;
  in.gateOpen = false;
  ASSERT_TRUE(robot.pick(kAligner, in).accepted);
  for (int i = 0; i < 3; ++i) (void)finishStep(robot, in);
  in.armHasWafer = true;
  (void)finishStep(robot, in);
  const RobotEvent last = finishStep(robot, in);
  EXPECT_TRUE(last.completed);
  EXPECT_FALSE(last.closeGate);
}

TEST(TMC02, WaitsUntilTheMotionReachesTheStep) {
  WaferRobot robot;
  RobotInputs in = kPickReady;
  in.reached = RobotStep::Retract;  // left over from the previous transfer
  ASSERT_TRUE(robot.pick(kPm1, in).accepted);
  for (int i = 0; i < 100; ++i) (void)robot.onTickMs(kTickMs, in);
  EXPECT_EQ(robot.step(), RobotStep::Approach);
  (void)finishStep(robot, in);
  (void)robot.onTickMs(kTickMs, in);  // still reports Approach
  EXPECT_EQ(robot.step(), RobotStep::LowerZ);
}

TEST(TMC02, BusyRobotRefusesCommands) {
  WaferRobot robot;
  ASSERT_TRUE(robot.pick(kPm1, kPickReady).accepted);
  EXPECT_EQ(robot.pick(kPm1, kPickReady).reason, RobotReason::Busy);
  EXPECT_EQ(robot.place(kAligner, kPlaceReady).reason, RobotReason::Busy);
  EXPECT_EQ(robot.step(), RobotStep::Approach);
  EXPECT_EQ(robot.station().type, StationType::ProcessModule);
}

TEST(TMC02, WaferSensorMismatchHoldsTheRobot) {
  // Pick: the sensor stays OFF after the arm lifted.
  WaferRobot robot;
  RobotInputs in = kPickReady;
  ASSERT_TRUE(robot.pick(kPm1, in).accepted);
  for (int i = 0; i < 3; ++i) (void)finishStep(robot, in);
  const RobotEvent event = finishStep(robot, in);
  expectHeld(robot, event, RobotAlarm::WaferPresenceMismatch);
  EXPECT_EQ(event.wafer, WaferMove::None);
  EXPECT_EQ(toString(event.alarm), "Wafer Presence Mismatch");

  // No automatic retry, one alarm only, and no command is accepted.
  in.armHasWafer = true;
  for (int i = 0; i < 100; ++i) {
    in.reached = RobotStep::RaiseZ;
    EXPECT_EQ(robot.onTickMs(kTickMs, in).alarm, RobotAlarm::None);
  }
  EXPECT_EQ(robot.step(), RobotStep::Hold);
  EXPECT_EQ(robot.pick(kPm1, kPickReady).reason, RobotReason::RobotHold);
  EXPECT_EQ(robot.place(kPm1, kPlaceReady).reason, RobotReason::RobotHold);
}

TEST(TMC02, PlaceHoldsWhenTheWaferStaysOnTheArm) {
  WaferRobot robot;
  RobotInputs in = kPlaceReady;
  ASSERT_TRUE(robot.place(kPm1, in).accepted);
  for (int i = 0; i < 3; ++i) (void)finishStep(robot, in);
  expectHeld(robot, finishStep(robot, in), RobotAlarm::WaferPresenceMismatch);
}

TEST(TMC02, LosingTheWaferWhileRetractingHoldsTheRobot) {
  WaferRobot robot;
  RobotInputs in = kPickReady;
  ASSERT_TRUE(robot.pick(kPm1, in).accepted);
  for (int i = 0; i < 3; ++i) (void)finishStep(robot, in);
  in.armHasWafer = true;
  (void)finishStep(robot, in);
  in.armHasWafer = false;
  expectHeld(robot, finishStep(robot, in), RobotAlarm::WaferPresenceMismatch);
}

TEST(TMC02, StationChangingBeforeTheTransferHoldsTheRobot) {
  WaferRobot picker;
  RobotInputs in = kPickReady;
  ASSERT_TRUE(picker.pick(kPm1, in).accepted);
  in.stationHasWafer = false;
  expectHeld(picker, finishStep(picker, in), RobotAlarm::WaferPresenceMismatch);

  WaferRobot placer;
  in = kPlaceReady;
  ASSERT_TRUE(placer.place(kPm1, in).accepted);
  in.stationHasWafer = true;
  expectHeld(placer, finishStep(placer, in), RobotAlarm::WaferPresenceMismatch);
}

TEST(TMC02, GateClosingStopsTheRobotAtOnce) {
  for (int done = 0; done < 5; ++done) {
    WaferRobot robot;
    RobotInputs in = kPickReady;
    ASSERT_TRUE(robot.pick(kPm1, in).accepted);
    for (int i = 0; i < done; ++i) {
      if (robot.step() == RobotStep::RaiseZ) in.armHasWafer = true;
      (void)finishStep(robot, in);
    }
    in.gateOpen = false;
    expectHeld(robot, robot.onTickMs(kTickMs, in), RobotAlarm::GateClosedDuringTransfer);
  }
}

TEST(TMC02, RecordsTheTimeOfEachStep) {
  WaferRobot robot;
  RobotInputs in = kPickReady;
  ASSERT_TRUE(robot.pick(kPm1, in).accepted);
  std::vector<int> expected;
  int total = 0;
  for (int i = 0; i < 5; ++i) {
    for (int wait = 0; wait < i; ++wait) (void)robot.onTickMs(kTickMs, in);
    if (robot.step() == RobotStep::RaiseZ) in.armHasWafer = true;
    (void)finishStep(robot, in);
    expected.push_back((i + 1) * kTickMs);
    total += (i + 1) * kTickMs;
  }
  EXPECT_EQ(std::vector<int>(robot.stepMs().begin(), robot.stepMs().end()), expected);
  EXPECT_EQ(robot.totalMs(), total);

  // The next transfer starts from zero.
  ASSERT_TRUE(robot.place(kPm1, kPlaceReady).accepted);
  EXPECT_EQ(robot.totalMs(), 0);
}

TEST(TMC02, StuckMotionTimeDoesNotOverflow) {
  WaferRobot robot;
  RobotInputs in = kPickReady;
  ASSERT_TRUE(robot.pick(kPm1, in).accepted);
  constexpr int kMax = std::numeric_limits<int>::max();
  (void)robot.onTickMs(kMax, in);
  (void)finishStep(robot, in);
  (void)finishStep(robot, in);
  EXPECT_EQ(robot.stepMs()[0], kMax);
  EXPECT_EQ(robot.totalMs(), kMax);
}

// TMC-03 load lock
TEST(TMC03, PumpNeedsTheAtmosphereDoorClosed) {
  LoadLock ll;
  LoadLockInputs in = kDoorsClosed;
  in.atmDoorClosed = false;
  const LoadLockResult refused = ll.pump(in);
  EXPECT_FALSE(refused.accepted);
  EXPECT_EQ(refused.reason, LoadLockReason::AtmDoorOpen);
  EXPECT_EQ(ll.state(), LoadLockState::Atm);
  EXPECT_FALSE(ll.outputs().roughValve);

  EXPECT_TRUE(ll.pump(kDoorsClosed).accepted);
  EXPECT_EQ(ll.state(), LoadLockState::Pumping);
  EXPECT_TRUE(ll.outputs().roughValve);
  EXPECT_FALSE(ll.outputs().ventValve);
}

TEST(TMC03, VentNeedsTheVacuumGateClosed) {
  LoadLock ll = pumpedDown();
  LoadLockInputs in = kDoorsClosed;
  in.pressureTorr = 0.05;
  in.vacuumGateClosed = false;
  const LoadLockResult refused = ll.vent(in);
  EXPECT_FALSE(refused.accepted);
  EXPECT_EQ(refused.reason, LoadLockReason::VacuumGateOpen);
  EXPECT_EQ(ll.state(), LoadLockState::Vacuum);
  EXPECT_FALSE(ll.outputs().ventValve);

  in.vacuumGateClosed = true;
  EXPECT_TRUE(ll.vent(in).accepted);
  EXPECT_EQ(ll.state(), LoadLockState::Venting);
  EXPECT_TRUE(ll.outputs().ventValve);
  EXPECT_FALSE(ll.outputs().roughValve);
}

TEST(TMC03, PumpDownTimesOutAfter120s) {
  LoadLock ll;
  LoadLockInputs in = kDoorsClosed;
  ASSERT_TRUE(ll.pump(in).accepted);
  in.pressureTorr = 0.1;  // the target is below 0.1 Torr
  EXPECT_EQ(runMs(ll, 119'990, in).alarm, LoadLockAlarm::None);
  EXPECT_EQ(ll.state(), LoadLockState::Pumping);
  const LoadLockEvent event = ll.onTickMs(kTickMs, in);
  EXPECT_EQ(event.alarm, LoadLockAlarm::PumpdownTimeout);
  EXPECT_EQ(toString(event.alarm), "Pumpdown Timeout");
  EXPECT_FALSE(event.completed);

  // Neither vacuum nor atmosphere, valves closed, one alarm only.
  EXPECT_EQ(ll.state(), LoadLockState::Hold);
  EXPECT_FALSE(ll.outputs().roughValve);
  EXPECT_EQ(ll.onTickMs(kTickMs, in).alarm, LoadLockAlarm::None);
  EXPECT_TRUE(ll.vent(in).accepted);
}

TEST(TMC03, PumpDownCompletesAfterTwoStableSeconds) {
  LoadLock ll;
  LoadLockInputs in = kDoorsClosed;
  ASSERT_TRUE(ll.pump(in).accepted);
  (void)runMs(ll, 10'000, in);
  in.pressureTorr = 0.099;
  EXPECT_FALSE(runMs(ll, 1'990, in).completed);
  EXPECT_EQ(ll.state(), LoadLockState::Pumping);
  EXPECT_TRUE(ll.onTickMs(kTickMs, in).completed);
  EXPECT_EQ(ll.state(), LoadLockState::Vacuum);
  EXPECT_FALSE(ll.outputs().roughValve);
  EXPECT_EQ(ll.elapsedMs(), 12'000);
}

TEST(TMC03, StableTimeRestartsWhenThePressureRises) {
  LoadLock ll;
  LoadLockInputs in = kDoorsClosed;
  ASSERT_TRUE(ll.pump(in).accepted);
  in.pressureTorr = 0.05;
  (void)runMs(ll, 1'990, in);
  in.pressureTorr = 0.2;
  EXPECT_FALSE(ll.onTickMs(kTickMs, in).completed);
  in.pressureTorr = 0.05;
  EXPECT_FALSE(runMs(ll, 1'990, in).completed);
  EXPECT_TRUE(ll.onTickMs(kTickMs, in).completed);
}

TEST(TMC03, ReachingTheTargetJustBefore120sStillCompletes) {
  LoadLock ll;
  LoadLockInputs in = kDoorsClosed;
  ASSERT_TRUE(ll.pump(in).accepted);
  (void)runMs(ll, 119'990, in);
  in.pressureTorr = 0.05;
  EXPECT_TRUE(runMs(ll, 2'000, in).completed);
  EXPECT_EQ(ll.state(), LoadLockState::Vacuum);
}

TEST(TMC03, BrokenPressureReadingNeverCountsAsDone) {
  LoadLock ll;
  LoadLockInputs in = kDoorsClosed;
  ASSERT_TRUE(ll.pump(in).accepted);
  in.pressureTorr = std::numeric_limits<double>::quiet_NaN();
  EXPECT_EQ(runMs(ll, 120'000, in).alarm, LoadLockAlarm::PumpdownTimeout);
  ASSERT_TRUE(ll.vent(in).accepted);
  EXPECT_FALSE(runMs(ll, 10'000, in).completed);
}

TEST(TMC03, VentCompletesAtAtmosphere) {
  LoadLock ll = pumpedDown();
  LoadLockInputs in = kDoorsClosed;
  in.pressureTorr = 0.05;
  ASSERT_TRUE(ll.vent(in).accepted);
  in.pressureTorr = 754.9;
  EXPECT_FALSE(runMs(ll, 5'000, in).completed);
  in.pressureTorr = 755.0;
  EXPECT_TRUE(ll.onTickMs(kTickMs, in).completed);
  EXPECT_EQ(ll.state(), LoadLockState::Atm);
  EXPECT_FALSE(ll.outputs().ventValve);
  EXPECT_EQ(ll.elapsedMs(), 5'010);
}

TEST(TMC03, DoorOpeningClosesTheValves) {
  LoadLock pumping;
  LoadLockInputs in = kDoorsClosed;
  ASSERT_TRUE(pumping.pump(in).accepted);
  in.atmDoorClosed = false;
  EXPECT_EQ(pumping.onTickMs(kTickMs, in).alarm, LoadLockAlarm::DoorOpened);
  EXPECT_EQ(pumping.state(), LoadLockState::Hold);
  EXPECT_FALSE(pumping.outputs().roughValve);

  LoadLock venting = pumpedDown();
  in = kDoorsClosed;
  in.pressureTorr = 0.05;
  ASSERT_TRUE(venting.vent(in).accepted);
  in.vacuumGateClosed = false;
  EXPECT_EQ(venting.onTickMs(kTickMs, in).alarm, LoadLockAlarm::DoorOpened);
  EXPECT_EQ(venting.state(), LoadLockState::Hold);
  EXPECT_FALSE(venting.outputs().ventValve);
}

TEST(TMC03, RefusesCommandsWhilePumpingOrVenting) {
  LoadLock ll;
  ASSERT_TRUE(ll.pump(kDoorsClosed).accepted);
  EXPECT_EQ(ll.pump(kDoorsClosed).reason, LoadLockReason::Busy);
  EXPECT_EQ(ll.vent(kDoorsClosed).reason, LoadLockReason::Busy);
  EXPECT_EQ(ll.state(), LoadLockState::Pumping);

  LoadLock venting = pumpedDown();
  LoadLockInputs in = kDoorsClosed;
  in.pressureTorr = 0.05;
  ASSERT_TRUE(venting.vent(in).accepted);
  EXPECT_EQ(venting.pump(in).reason, LoadLockReason::Busy);
  EXPECT_EQ(venting.vent(in).reason, LoadLockReason::Busy);
  EXPECT_EQ(venting.state(), LoadLockState::Venting);
}

TEST(TMC03, SoftPumpSwitchesToTheRoughValveOnce) {
  LoadLock ll(LoadLockParams{.softPump = true, .softPumpEndTorr = 100.0});
  LoadLockInputs in = kDoorsClosed;
  ASSERT_TRUE(ll.pump(in).accepted);
  EXPECT_TRUE(ll.outputs().softPumpValve);
  EXPECT_FALSE(ll.outputs().roughValve);
  in.pressureTorr = 100.1;
  (void)ll.onTickMs(kTickMs, in);
  EXPECT_TRUE(ll.outputs().softPumpValve);
  in.pressureTorr = 100.0;
  (void)ll.onTickMs(kTickMs, in);
  EXPECT_FALSE(ll.outputs().softPumpValve);
  EXPECT_TRUE(ll.outputs().roughValve);
  in.pressureTorr = 100.1;  // sensor noise must not make the valves chatter
  (void)ll.onTickMs(kTickMs, in);
  EXPECT_TRUE(ll.outputs().roughValve);
}

TEST(TMC03, SoftPumpStartsSlowlyWhenThePressureIsUnknown) {
  LoadLock ll(LoadLockParams{.softPump = true, .softPumpEndTorr = 100.0});
  LoadLockInputs in = kDoorsClosed;
  in.pressureTorr = std::numeric_limits<double>::quiet_NaN();
  ASSERT_TRUE(ll.pump(in).accepted);
  EXPECT_TRUE(ll.outputs().softPumpValve);
  EXPECT_FALSE(ll.outputs().roughValve);
}
