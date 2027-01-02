// PLT-03: robots, load locks and where the wafers are.
#include "aldex/plant/TransferModel.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>

using namespace aldex::plant;

namespace {

constexpr int kStepsPerMs = 10;
constexpr std::array<double, kAxes> kFar{700.0, 90.0, 100.0};

TransferParams params() { return loadTransferParams(ALDEX_ROBOT_PARAMS_YAML); }

RobotModel makeRobot(std::uint64_t seed = 1) { return {params().robot, seed}; }

void run(RobotModel& robot, int ms, const std::array<double, kAxes>& target, bool blocked = false) {
  for (int i = 0; i < ms * kStepsPerMs; ++i) robot.step(target, blocked);
}

std::string errorAfter(const std::string& from, const std::string& to) {
  std::ifstream original(ALDEX_ROBOT_PARAMS_YAML);
  std::string text((std::istreambuf_iterator<char>(original)), std::istreambuf_iterator<char>());
  const std::size_t at = text.find(from);
  if (at == std::string::npos) {
    ADD_FAILURE() << "robot_v1.yaml no longer contains: " << from;
    return "";
  }
  text.replace(at, from.size(), to);
  const std::string file = ::testing::TempDir() + "aldex_robot_params.yaml";
  std::ofstream(file) << text;
  std::string error;
  try {
    (void)loadTransferParams(file);
  } catch (const std::runtime_error& e) {
    error = e.what();
  }
  std::filesystem::remove(file);
  return error;
}

// Drives the whole model the way the PLC does, one robot at a time.
class Handling {
public:
  explicit Handling(const TransferParams& p) : p_(p), model_(p, 1) {}

  void moveTo(std::size_t robot, double r, double theta, double z) {
    in_.target.at(robot) = {r, theta, z};
    for (int i = 0; i < 3000 * kStepsPerMs; ++i) model_.step(in_, {});
    EXPECT_FALSE(model_.read().robots.at(robot).motionTimeout);
  }
  void pick(std::size_t robot, const StationParams& s, double offsetMm = 0.0) {
    transfer(robot, s, s.lowZMm + offsetMm, s.lowZMm + s.liftMm + offsetMm);
  }
  void place(std::size_t robot, const StationParams& s, double offsetMm = 0.0) {
    transfer(robot, s, s.lowZMm + s.liftMm + offsetMm, s.lowZMm + offsetMm);
  }
  [[nodiscard]] const TransferOutputs& out() const { return model_.read(); }
  [[nodiscard]] int wafers() const {
    int count = static_cast<int>(std::ranges::count(out().slots, true));
    for (const RobotOutputs& robot : out().robots) count += robot.wafer ? 1 : 0;
    for (const LoadLockOutputs& lock : out().loadLocks) count += lock.wafer ? 1 : 0;
    return count + (out().pm1Wafer ? 1 : 0);
  }

private:
  void transfer(std::size_t robot, const StationParams& s, double from, double to) {
    moveTo(robot, 0.0, s.thetaDeg, from);
    moveTo(robot, s.extendMm, s.thetaDeg, from);
    moveTo(robot, s.extendMm, s.thetaDeg, to);
    moveTo(robot, 0.0, s.thetaDeg, to);
  }

  TransferParams p_;
  TransferInputs in_;
  TransferModel model_;
};

}  // namespace

// [1]
TEST(PLT03, AxesReachTheTargetWithinTheirLimitsAndWithoutOvershoot) {
  const TransferParams p = params();
  RobotModel robot = makeRobot();
  std::array<double, kAxes> top{};
  for (int i = 0; i < 2900 * kStepsPerMs; ++i) {
    robot.step(kFar, false);
    for (std::size_t a = 0; a < kAxes; ++a) {
      const AxisParams& limit = p.robot.axes.at(a);
      const RobotAxis& axis = robot.axis(a);
      ASSERT_LE(axis.position(), kFar.at(a) + limit.resolution);
      ASSERT_LE(std::abs(axis.speed()), limit.maxSpeed);
      ASSERT_LE(std::abs(axis.accel()), limit.maxAccel);
      top.at(a) = std::max(top.at(a), axis.speed());
    }
  }
  for (std::size_t a = 0; a < kAxes; ++a) {
    EXPECT_NEAR(robot.axis(a).position(), kFar.at(a), p.robot.axes.at(a).resolution);
    EXPECT_GT(top.at(a), 0.7 * p.robot.axes.at(a).maxSpeed);
  }
  EXPECT_FALSE(robot.motionTimeout());
}

// [1]
TEST(PLT03, EncoderCountsInHundredthsOfAMillimetre) {
  RobotModel robot = makeRobot();
  run(robot, 3000, {1.0 / 3.0, 0.0, 0.0});
  EXPECT_NEAR(robot.axis(0).position(), 1.0 / 3.0, 1e-5);
  EXPECT_NEAR(robot.axis(0).encoder(), 0.33, 1e-9);
}

// The TMC judges by the encoder. If the robot arrived by its true position only, a robot that got
// stuck right there would never time out and the TMC would wait forever.
TEST(PLT03, RobotHasArrivedWhenItsEncoderSaysSo) {
  const std::array<double, kAxes> target{0.0, 90.0002, 0.0};
  const double tolerance = params().robot.axes[1].tolerance;
  RobotModel robot = makeRobot();
  while (std::abs(target[1] - robot.axis(1).position()) > tolerance) robot.step(target, false);
  ASSERT_GT(std::abs(target[1] - robot.axis(1).encoder()), tolerance);
  for (int i = 0; i < 4000 * kStepsPerMs; ++i) robot.step(target, true);
  EXPECT_TRUE(robot.motionTimeout());
}

// Exception: 3 s without reaching the target.
TEST(PLT03, BlockedRobotTimesOutAfterThreeSeconds) {
  RobotModel robot = makeRobot();
  for (int i = 0; i < 3000 * kStepsPerMs - 1; ++i) robot.step(kFar, true);
  EXPECT_FALSE(robot.motionTimeout());
  robot.step(kFar, true);
  EXPECT_TRUE(robot.motionTimeout());
  EXPECT_DOUBLE_EQ(robot.axis(0).position(), 0.0);
  run(robot, 2900, kFar);  // free again
  EXPECT_FALSE(robot.motionTimeout());
  EXPECT_NEAR(robot.axis(0).position(), 700.0, 0.01);
}

TEST(PLT03, NewTargetRestartsTheTimeout) {
  RobotModel robot = makeRobot();
  run(robot, 3000, kFar, true);
  ASSERT_TRUE(robot.motionTimeout());
  run(robot, 2999, {1.0, 0.0, 0.0}, true);
  EXPECT_FALSE(robot.motionTimeout());
  run(robot, 1, {1.0, 0.0, 0.0}, true);
  EXPECT_TRUE(robot.motionTimeout());
}

TEST(PLT03, UnusableTargetIsIgnored) {
  RobotModel robot = makeRobot();
  run(robot, 2900, {10.0, 0.0, 0.0});
  for (const double bad :
       {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
    run(robot, 100, {bad, 0.0, 0.0});
    EXPECT_NEAR(robot.axis(0).position(), 10.0, 0.01);
  }
}

// [2] The normal motion is below the limit, so it never loses a wafer.
TEST(PLT03, WaferStaysOnTheBladeBelowTheAccelerationLimit) {
  for (std::uint64_t seed = 0; seed < 10; ++seed) {
    RobotModel robot = makeRobot(seed);
    robot.setWafer(true);
    run(robot, 2900, {0.0, 120.0, 0.0});
    run(robot, 2900, {800.0, 120.0, 0.0});
    run(robot, 2900, {0.0, 120.0, 0.0});
    EXPECT_TRUE(robot.waferSensor()) << seed;
  }
}

// [2]
TEST(PLT03, HardAccelerationSlipsTheWaferMoreOften) {
  const auto slips = [](double accel) {
    RobotParams p = params().robot;
    p.axes[0].maxAccel = accel;
    int count = 0;
    for (std::uint64_t seed = 0; seed < 200; ++seed) {
      RobotModel robot(p, seed);
      robot.setWafer(true);
      run(robot, 500, {700.0, 0.0, 0.0});
      EXPECT_TRUE(robot.hasWafer());  // it is still there, only not where it belongs
      count += robot.waferSensor() ? 0 : 1;
    }
    return count;
  };
  EXPECT_EQ(slips(2000.0), 0);
  const int little = slips(3000.0);
  const int much = slips(5000.0);
  EXPECT_GT(little, 0);
  EXPECT_LT(little, 200);
  EXPECT_GT(much, little);
  EXPECT_EQ(slips(3000.0), little);  // the seeds decide it
}

// [3] P(t) = P0 e^(-t/tau)
TEST(PLT03, LoadLockPumpsDownExponentially) {
  const TransferParams p = params();
  EXPECT_NE(p.loadLocks[0].pumpTauMs, p.loadLocks[1].pumpTauMs);
  for (const LoadLockParams& lock : p.loadLocks) {
    LoadLockModel model(lock);
    const auto steps = static_cast<int>(lock.pumpTauMs) * kStepsPerMs;
    for (int i = 0; i < steps; ++i) model.step({.roughOpen = true});
    EXPECT_NEAR(model.pressureTorr(), 760.0 * std::exp(-1.0), 1e-6);
    for (int i = 0; i < 8 * steps; ++i) model.step({.roughOpen = true});
    EXPECT_LT(model.pressureTorr(), 0.1);
    const double left = model.pressureTorr();
    for (int i = 0; i < 1000; ++i) model.step({});
    EXPECT_DOUBLE_EQ(model.pressureTorr(), left);
  }
}

// [4] 760 +/- 5 Torr
TEST(PLT03, VentEndsAtAtmosphere) {
  const TransferParams p = params();
  LoadLockModel model(p.loadLocks[0]);
  for (int i = 0; i < 15'000 * kStepsPerMs; ++i) model.step({.roughOpen = true});
  ASSERT_LT(model.pressureTorr(), 0.1);
  int ms = 0;
  while (model.pressureTorr() < 755.0 && ms < 60'000) {
    for (int i = 0; i < kStepsPerMs; ++i) model.step({.ventOpen = true});
    ++ms;
  }
  EXPECT_NEAR(ms, p.loadLocks[0].ventTauMs * std::log(760.0 / 5.0), 2.0);
  for (int i = 0; i < 600'000; ++i) model.step({.ventOpen = true});
  EXPECT_LE(model.pressureTorr(), 760.0);
}

TEST(PLT03, SoftPumpIsSlowerAndAnOpenDoorLetsAirIn) {
  const LoadLockParams p = params().loadLocks[0];
  LoadLockModel rough(p);
  LoadLockModel soft(p);
  for (int i = 0; i < 1000; ++i) {
    rough.step({.roughOpen = true});
    soft.step({.softPumpOpen = true});
  }
  EXPECT_LT(rough.pressureTorr(), soft.pressureTorr());
  EXPECT_LT(soft.pressureTorr(), 760.0);
  soft.step({.doorOpen = true});
  EXPECT_DOUBLE_EQ(soft.pressureTorr(), 760.0);
}

TEST(PLT03, WaferTravelsFromTheLoadPortToTheChamberAndNoneIsLost) {
  const TransferParams p = params();
  Handling tool(p);
  ASSERT_EQ(tool.wafers(), 25);
  const double top = p.slotPitchMm * 24.0;
  tool.pick(0, p.atmStations[0], top);
  EXPECT_TRUE(tool.out().robots[0].wafer);
  EXPECT_FALSE(tool.out().slots[24]);
  EXPECT_TRUE(tool.out().slots[23]);
  tool.place(0, p.atmStations[2]);
  EXPECT_FALSE(tool.out().robots[0].wafer);
  EXPECT_TRUE(tool.out().loadLocks[1].wafer);
  EXPECT_FALSE(tool.out().loadLocks[0].wafer);
  tool.pick(1, p.vtmStations[1]);
  EXPECT_FALSE(tool.out().loadLocks[1].wafer);
  tool.place(1, p.vtmStations[2]);
  EXPECT_TRUE(tool.out().pm1Wafer);
  EXPECT_EQ(tool.wafers(), 25);
}

TEST(PLT03, EmptyStationGivesNoWaferAndAFullOneTakesNone) {
  const TransferParams p = params();
  Handling tool(p);
  tool.pick(0, p.atmStations[1]);
  EXPECT_FALSE(tool.out().robots[0].wafer);
  tool.pick(0, p.atmStations[0]);
  tool.place(0, p.atmStations[0], p.slotPitchMm);  // slot 2 is full
  EXPECT_TRUE(tool.out().robots[0].wafer);
  EXPECT_EQ(tool.wafers(), 25);
}

TEST(PLT03, UnusableParametersAreRejectedByName) {
  EXPECT_EQ(errorAfter("wafers: 25", "wafers: 0"), "");
  const auto names = [](const std::string& from, const std::string& to, const std::string& key) {
    const std::string error = errorAfter(from, to);
    EXPECT_NE(error.find(key), std::string::npos) << to << " gave: " << error;
  };
  names("max_speed: 1000", "max_speed: 0", "axes.r.max_speed");
  names("friction_per_s: 0.2", "friction_per_s: 30000", "axes.r.friction_per_s");
  names("resolution: 0.001", "resolution: 0.1", "axes.theta.tolerance");
  names("motion_timeout_ms: 3000", "", "motion_timeout_ms");
  names("rate_per_s: 10", "rate_per_s: -1", "slip.rate_per_s");
  names("    PM1:", "    PM9:", "stations.VTM.PM1");
  names("lift_mm: 6 }", "lift_mm: 10 }", "stations.ATM.LP.lift_mm");
  names("wafers: 25", "wafers: 26", "load_port.wafers");
  names("vent_tau_ms: 2000", "vent_tau_ms: .nan", "load_locks.LLA.vent_tau_ms");
  EXPECT_THROW((void)loadTransferParams("no_such_file.yaml"), std::runtime_error);
}
