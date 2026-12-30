// Virtual Plant: physics models, time modes, fault injection (W2).
#include <array>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>

#include "aldex/plant/HeaterModel.hpp"
#include "aldex/testing/Planned.hpp"

// PLT-01 heater
namespace {

using aldex::plant::HeaterFaults;
using aldex::plant::HeaterInputs;
using aldex::plant::HeaterModel;
using aldex::plant::HeaterParams;
using aldex::plant::loadHeaterParams;

constexpr int kStepsPerSecond = 1000 * HeaterModel::kStepsPerMs;

HeaterParams quietPm1() {  // the real PM1 without sensor errors
  HeaterParams params = loadHeaterParams(ALDEX_PM_PARAMS_YAML)[0];
  EXPECT_GT(params.powerW, 0.0) << "parameters were not loaded";
  params.noiseSigmaC = 0.0;
  params.driftCPerHour = 0.0;
  return params;
}

// Same final temperature, ten times faster, so a test that waits for it stays short.
HeaterParams fastPm1() {
  HeaterParams params = quietPm1();
  params.heatCapacityJPerK /= 10.0;
  return params;
}

double tauS(const HeaterParams& p) { return p.resistanceKPerW * p.heatCapacityJPerK; }

void run(HeaterModel& heater, double seconds, const HeaterInputs& in,
         const HeaterFaults& faults = {}) {
  const auto steps = static_cast<int>(seconds * kStepsPerSecond);
  for (int i = 0; i < steps; ++i) heater.step(in, faults);
}

// Writes a parameter file with one text replaced and returns the load error, "" if it loads.
std::string loadErrorAfter(const std::string& from, const std::string& to) {
  std::ifstream original(ALDEX_PM_PARAMS_YAML);
  std::string text((std::istreambuf_iterator<char>(original)), std::istreambuf_iterator<char>());
  const std::size_t at = text.find(from);
  if (at == std::string::npos) {
    ADD_FAILURE() << "pm_v1.yaml no longer contains: " << from;
    return "";
  }
  text.replace(at, from.size(), to);
  const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
  const std::string file = ::testing::TempDir() + "aldex_" + info->name() + ".yaml";
  std::ofstream(file) << text;
  try {
    (void)loadHeaterParams(file);
    return "";
  } catch (const std::runtime_error& e) {
    return e.what();
  }
}

}  // namespace

TEST(PLT01, SettlesAtAnalyticTemperature) {
  const HeaterParams p = fastPm1();
  HeaterModel heater(p, 1);
  const double u = 0.6;
  const double rise = p.resistanceKPerW * p.powerW * u;
  const double theta = p.deadTimeMs / 1000.0;
  // One time constant after the dead time, a first-order system is at 63 % of its rise.
  run(heater, theta + tauS(p), {.output = u});
  EXPECT_NEAR(heater.actualC(), p.ambientC + rise * (1.0 - std::exp(-1.0)), 0.01);
  run(heater, 11.0 * tauS(p), {.output = u});
  EXPECT_NEAR(heater.actualC(), p.ambientC + rise, 0.01);
}

TEST(PLT01, RespondsOnlyAfterTwoSecondDeadTime) {
  const HeaterParams p = quietPm1();
  HeaterModel heater(p, 1);
  run(heater, 2.0, {.output = 1.0});
  EXPECT_DOUBLE_EQ(heater.actualC(), p.ambientC);
  heater.step({.output = 1.0}, {});
  EXPECT_GT(heater.actualC(), p.ambientC);
}

TEST(PLT01, ChambersDifferByAtMostFivePercent) {
  const auto chambers = loadHeaterParams(ALDEX_PM_PARAMS_YAML);
  std::set<double> temperatures;
  for (const HeaterParams& p : chambers) {
    EXPECT_LE(std::abs(p.powerW / 2000.0 - 1.0), 0.05 + 1e-9);
    EXPECT_LE(std::abs(p.heatCapacityJPerK / 600.0 - 1.0), 0.05 + 1e-9);
    EXPECT_LE(std::abs(p.resistanceKPerW / 0.2 - 1.0), 0.05 + 1e-9);
    HeaterModel heater(p, 1);
    run(heater, 30.0, {.output = 0.7});
    temperatures.insert(heater.actualC());
  }
  ASSERT_EQ(temperatures.size(), 3U);
  EXPECT_GT(*temperatures.rbegin() - *temperatures.begin(), 1.0);
  EXPECT_NE(loadErrorAfter("power: 0.97", "power: 0.94"), "");
  EXPECT_EQ(loadErrorAfter("power: 0.97", "power: 0.95"), "");
}

TEST(PLT01, BrokenHeaterCoolsToAmbient) {
  const HeaterParams p = fastPm1();
  HeaterModel heater(p, 1);
  run(heater, 10.0, {.output = 1.0});
  ASSERT_GT(heater.actualC(), 100.0);
  run(heater, 12.0 * tauS(p), {.output = 1.0}, {.heaterOpen = true});
  EXPECT_NEAR(heater.actualC(), p.ambientC, 0.01);
}

TEST(PLT01, WornHeaterLosesThirtyPercentOfItsPower) {
  const HeaterParams p = fastPm1();
  HeaterModel heater(p, 1);
  run(heater, 12.0 * tauS(p), {.output = 0.5}, {.powerLoss = 0.3});
  EXPECT_NEAR(heater.actualC(), p.ambientC + p.resistanceKPerW * p.powerW * 0.5 * 0.7, 0.01);
}

TEST(PLT01, DisturbanceCoolsTheSusceptorAtOnce) {
  const HeaterParams p = quietPm1();
  HeaterModel heater(p, 1);
  heater.step({.disturbanceW = -100.0}, {});
  EXPECT_LT(heater.actualC(), p.ambientC);
}

TEST(PLT01, DivergenceBecomesSensorBreakFault) {
  const HeaterParams p = quietPm1();
  const std::array<double, 3> disturbancesW = {std::numeric_limits<double>::quiet_NaN(), 1e12,
                                               -1e12};
  for (const double disturbanceW : disturbancesW) {
    HeaterModel heater(p, 1);
    run(heater, 5.0, {.output = 0.5});
    const double before = heater.actualC();
    ASSERT_FALSE(heater.sensorBreak());
    heater.step({.output = 0.5, .disturbanceW = disturbanceW}, {});
    EXPECT_TRUE(heater.faulted());
    EXPECT_TRUE(heater.sensorBreak());
    EXPECT_DOUBLE_EQ(heater.actualC(), before);
    run(heater, 5.0, {.output = 1.0});  // good inputs do not bring it back
    EXPECT_TRUE(heater.sensorBreak());
    EXPECT_DOUBLE_EQ(heater.actualC(), before);
    EXPECT_DOUBLE_EQ(heater.sensorC(), before);
  }
}

TEST(PLT01, NanOutputBecomesSensorBreakFault) {
  HeaterModel heater(quietPm1(), 1);
  run(heater, 3.0, {.output = std::numeric_limits<double>::quiet_NaN()});
  EXPECT_TRUE(heater.faulted());
  EXPECT_TRUE(std::isfinite(heater.actualC()));
}

TEST(PLT01, SensorAddsNoiseToTheTrueTemperature) {
  HeaterParams p = quietPm1();
  p.noiseSigmaC = 0.1;
  HeaterModel heater(p, 7);
  HeaterModel same(p, 7);
  double sum = 0.0;
  double squares = 0.0;
  constexpr int kSamples = 20'000;
  for (int i = 0; i < kSamples; ++i) {
    heater.step({.output = 0.5}, {});
    same.step({.output = 0.5}, {});
    ASSERT_EQ(heater.sensorC(), same.sensorC());  // the seed decides the noise
    const double error = heater.sensorC() - heater.actualC();
    sum += error;
    squares += error * error;
  }
  EXPECT_NEAR(sum / kSamples, 0.0, 0.005);
  EXPECT_NEAR(std::sqrt(squares / kSamples), 0.1, 0.005);
}

TEST(PLT01, SensorDriftGrowsWithTime) {
  HeaterParams p = quietPm1();
  p.driftCPerHour = 36.0;  // 0.01 C per second
  HeaterModel heater(p, 1);
  run(heater, 10.0, {});
  EXPECT_NEAR(heater.sensorC() - heater.actualC(), 0.1, 1e-6);
  run(heater, 10.0, {});
  EXPECT_NEAR(heater.sensorC() - heater.actualC(), 0.2, 1e-6);
}

TEST(PLT01, SensorFaultsChangeOnlyTheReading) {
  HeaterModel heater(quietPm1(), 1);
  run(heater, 5.0, {.output = 1.0}, {.sensorOffsetC = 5.0});
  EXPECT_NEAR(heater.sensorC(), heater.actualC() + 5.0, 1e-9);
  EXPECT_FALSE(heater.sensorBreak());

  const double held = heater.sensorC();
  const double before = heater.actualC();
  run(heater, 5.0, {.output = 1.0}, {.sensorOpen = true});
  EXPECT_DOUBLE_EQ(heater.sensorC(), held);
  EXPECT_TRUE(heater.sensorBreak());
  EXPECT_GT(heater.actualC(), before);

  heater.step({.output = 1.0}, {});  // repaired
  EXPECT_FALSE(heater.sensorBreak());
  EXPECT_DOUBLE_EQ(heater.sensorC(), heater.actualC());
}

TEST(PLT01, UnusableParameterFileIsRejectedByName) {
  EXPECT_THROW((void)loadHeaterParams("no_such_file.yaml"), std::runtime_error);
  EXPECT_NE(loadErrorAfter("  power_w: 2000\n", "").find("power_w"), std::string::npos);
  EXPECT_NE(loadErrorAfter("power_w: 2000", "power_w: hot").find("power_w"), std::string::npos);
  EXPECT_NE(loadErrorAfter("resistance_k_per_w: 0.2", "resistance_k_per_w: 0").find("resistance"),
            std::string::npos);
  EXPECT_NE(loadErrorAfter("noise_sigma_c: 0.1", "noise_sigma_c: .nan").find("noise_sigma_c"),
            std::string::npos);
  EXPECT_NE(loadErrorAfter("dead_time_ms: 2000", "dead_time_ms: -1").find("dead_time_ms"),
            std::string::npos);
  EXPECT_NE(loadErrorAfter("max_c: 600", "max_c: 20").find("max_c"), std::string::npos);
  EXPECT_NE(loadErrorAfter("PM3", "PM4").find("PM3"), std::string::npos);
  // In range on its own, but the chamber ratio pushes it past the largest double.
  EXPECT_NE(loadErrorAfter("power_w: 2000", "power_w: 1.79e308").find("power_w"),
            std::string::npos);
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
