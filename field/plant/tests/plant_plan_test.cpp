// Virtual Plant: physics models, time modes, fault injection (W2).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string>

#include "aldex/plant/ChamberModel.hpp"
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
std::string loadErrorAfter(
    const std::string& from, const std::string& to,
    const std::function<void(const std::string&)>& load = [](const std::string& file) {
      (void)loadHeaterParams(file);
    }) {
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
    load(file);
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
namespace {

using aldex::plant::ChamberInputs;
using aldex::plant::ChamberModel;
using aldex::plant::ChamberParams;
using aldex::plant::loadChamberParams;
using aldex::plant::Mfc;
using aldex::plant::MfcParams;
using aldex::plant::Valve;
using aldex::plant::ValveParams;

constexpr double kTorrLPerSPerSccm = 760.0 / 60'000.0;  // 1 sccm at 0 C and 760 Torr
constexpr std::array<double, 2> kBothLines = {200.0, 200.0};
constexpr std::array<bool, 2> kBothOpen = {true, true};

// The real chamber with MFCs that hit their setpoint exactly.
ChamberParams exactChamber() {
  ChamberParams params = loadChamberParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML);
  EXPECT_GT(params.volumeL, 0.0) << "parameters were not loaded";
  params.mfc.accuracySccm = 0.0;
  return params;
}

ChamberInputs processGas(double throttlePct) {
  return {
      .mfcSetSccm = kBothLines, .purgeOpen = kBothOpen, .throttlePct = throttlePct, .pumpOn = true};
}

void run(ChamberModel& chamber, double ms, const ChamberInputs& in) {
  const auto steps = std::lround(ms * ChamberModel::kStepsPerMs);
  for (long i = 0; i < steps; ++i) chamber.step(in);
}

// Steps until the valve reaches the commanded position, or 1000 if it never does.
int stepsUntil(Valve& valve, bool open) {
  int steps = 0;
  while (valve.isOpen() != open && steps < 1000) {
    valve.step(open);
    ++steps;
  }
  return steps;
}

std::string chamberErrorAfter(const std::string& from, const std::string& to) {
  return loadErrorAfter(from, to, [](const std::string& pmFile) {
    (void)loadChamberParams(pmFile, ALDEX_TIMING_PROFILE_YAML);
  });
}

}  // namespace

TEST(PLT02, PressureSettlesAtInflowOverConductance) {
  const ChamberParams p = exactChamber();
  const double inflow = 400.0 * kTorrLPerSPerSccm;
  ChamberModel chamber(p, 1);
  run(chamber, 6000.0, processGas(38.0));  // a table point
  EXPECT_NEAR(chamber.pressureTorr(), inflow / 5.07, 1e-6);
  EXPECT_NEAR(chamber.pressureTorr(), 1.0, 0.01);  // PMC spec 2.1: process pressure 1.00 T
  run(chamber, 6000.0, processGas(49.0));          // halfway between 38 % and 60 %
  EXPECT_NEAR(chamber.pressureTorr(), inflow / ((5.07 + 15.0) / 2.0), 1e-6);
  run(chamber, 6000.0, processGas(150.0));  // more than fully open is fully open
  EXPECT_NEAR(chamber.pressureTorr(), inflow / 60.0, 1e-6);
}

TEST(PLT02, PumpDownFollowsTheTimeConstant) {
  const ChamberParams p = exactChamber();
  ChamberModel chamber(p, 1);
  run(chamber, 6000.0, processGas(38.0));
  ChamberInputs in = processGas(38.0);
  in.purgeOpen = {false, false};
  while (chamber.purgeValve(0).isOpen() || chamber.purgeValve(1).isOpen()) chamber.step(in);
  const double start = chamber.pressureTorr();
  const double tauMs = 1000.0 * p.volumeL / 5.07;
  run(chamber, tauMs, in);
  EXPECT_NEAR(chamber.pressureTorr(), start * std::exp(-1.0), 0.001);
}

TEST(PLT02, AldPulseRaisesPressure) {
  const ChamberParams p = exactChamber();
  std::array<double, 2> peaks{};
  for (std::size_t source = 0; source < peaks.size(); ++source) {
    ChamberModel chamber(p, 1);
    const ChamberInputs gas = processGas(38.0);
    run(chamber, 6000.0, gas);
    const double base = chamber.pressureTorr();
    ChamberInputs pulse = gas;
    pulse.aldOpen.at(source) = true;
    run(chamber, 50.0, pulse);
    double peak = 0.0;
    for (int i = 0; i < 600 * ChamberModel::kStepsPerMs; ++i) {
      chamber.step(gas);
      peak = std::max(peak, chamber.pressureTorr());
    }
    peaks.at(source) = peak - base;
    EXPECT_NEAR(chamber.pressureTorr(), base, 0.001);  // gone after the 0.6 s purge
  }
  // Golden peaks of the verified prototype: 0.314 and 0.261 Torr. The valve spread moves them.
  EXPECT_NEAR(peaks[0], 0.314, 0.314 * 0.05);
  EXPECT_NEAR(peaks[1], 0.261, 0.261 * 0.05);
}

TEST(PLT02, MfcReaches63PercentAfter300ms) {
  const MfcParams p = exactChamber().mfc;
  std::mt19937_64 rng(1);
  Mfc mfc(p, rng);
  for (int i = 0; i < 300 * ChamberModel::kStepsPerMs; ++i) mfc.step(200.0);
  EXPECT_NEAR(mfc.flowSccm(), 200.0 * (1.0 - std::exp(-1.0)), 0.1);
  for (int i = 0; i < 6000 * ChamberModel::kStepsPerMs; ++i) mfc.step(200.0);
  EXPECT_NEAR(mfc.flowSccm(), 200.0, 1e-6);
}

TEST(PLT02, MfcIgnoresChangesInsideTheDeadband) {
  const MfcParams p = exactChamber().mfc;
  std::mt19937_64 rng(1);
  Mfc mfc(p, rng);
  const auto settle = [&](double setSccm) {
    for (int i = 0; i < 9000 * ChamberModel::kStepsPerMs; ++i) mfc.step(setSccm);
    return mfc.flowSccm();
  };
  EXPECT_NEAR(settle(200.0), 200.0, 1e-6);
  EXPECT_NEAR(settle(200.0 + p.deadbandSccm), 200.0, 1e-6);
  EXPECT_NEAR(settle(200.1 + p.deadbandSccm), 200.1 + p.deadbandSccm, 1e-6);
  EXPECT_NEAR(settle(1e9), p.fullScaleSccm, 1e-6);
  EXPECT_NEAR(settle(2.0 * p.deadbandSccm), 2.0 * p.deadbandSccm, 1e-6);
  EXPECT_NEAR(settle(1.5 * p.deadbandSccm), 2.0 * p.deadbandSccm, 1e-6);
  EXPECT_NEAR(settle(0.0), 0.0, 1e-6);
  EXPECT_NEAR(settle(200.0), 200.0, 1e-6);
  EXPECT_NEAR(settle(std::numeric_limits<double>::quiet_NaN()), 0.0, 1e-6);
}

TEST(PLT02, MfcErrorStaysWithinOnePercentOfFullScale) {
  const MfcParams p = loadChamberParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML).mfc;
  EXPECT_DOUBLE_EQ(p.accuracySccm, 0.01 * p.fullScaleSccm);
  std::mt19937_64 rng(1);
  std::set<double> flows;
  for (int unit = 0; unit < 20; ++unit) {
    Mfc mfc(p, rng);
    for (int i = 0; i < 6000 * ChamberModel::kStepsPerMs; ++i) mfc.step(200.0);
    EXPECT_NEAR(mfc.flowSccm(), 200.0, p.accuracySccm + 1e-6);
    flows.insert(mfc.flowSccm());
    for (int i = 0; i < 9000 * ChamberModel::kStepsPerMs; ++i) mfc.step(0.0);
    EXPECT_NEAR(mfc.flowSccm(), 0.0, 1e-6);  // the error does not leak through a closed MFC
  }
  EXPECT_EQ(flows.size(), 20U);
}

TEST(PLT02, ValveOpensAfter3msAndClosesAfter4ms) {
  const ValveParams p = exactChamber().valve;
  std::mt19937_64 rng(1);
  std::set<int> openSteps;
  for (int unit = 0; unit < 200; ++unit) {
    Valve valve(p, rng);
    const int opening = stepsUntil(valve, true);
    const int closing = stepsUntil(valve, false);
    EXPECT_GE(opening, 25);
    EXPECT_LE(opening, 35);
    EXPECT_GE(closing, 35);
    EXPECT_LE(closing, 45);
    openSteps.insert(opening);
    EXPECT_EQ(stepsUntil(valve, true), opening);  // the delay belongs to the valve
    EXPECT_EQ(stepsUntil(valve, false), closing);
  }
  EXPECT_GT(openSteps.size(), 5U);
}

TEST(PLT02, CommandShorterThanTheDelayDoesNotMoveTheValve) {
  std::mt19937_64 rng(1);
  Valve valve({.openMs = 3.0, .closeMs = 4.0}, rng);
  for (int attempt = 0; attempt < 3; ++attempt) {
    for (int i = 0; i < 29; ++i) valve.step(true);
    EXPECT_FALSE(valve.isOpen());
    valve.step(false);  // the wait starts over
  }
  EXPECT_EQ(valve.cycles(), 0);
  EXPECT_EQ(stepsUntil(valve, true), 30);
}

TEST(PLT02, ValveDelayIsFixedBySeed) {
  const ChamberParams p = exactChamber();
  // Steps until each of the four valves is open.
  const auto delays = [&](std::uint64_t seed) {
    ChamberModel chamber(p, seed);
    const std::array<const Valve*, 4> valves = {&chamber.purgeValve(0), &chamber.purgeValve(1),
                                                &chamber.aldValve(0), &chamber.aldValve(1)};
    std::array<int, 4> result{};
    for (int step = 1; step <= 100; ++step) {
      chamber.step({.purgeOpen = kBothOpen, .aldOpen = kBothOpen});
      for (std::size_t i = 0; i < valves.size(); ++i) {
        if (result.at(i) == 0 && valves.at(i)->isOpen()) result.at(i) = step;
      }
    }
    return result;
  };
  const std::array<int, 4> first = delays(42);
  for (const int delay : first) EXPECT_GT(delay, 0);
  EXPECT_EQ(delays(42), first);
  EXPECT_NE(delays(43), first);
}

TEST(PLT02, ValveCounterCountsEachCycle) {
  std::mt19937_64 rng(1);
  Valve valve(exactChamber().valve, rng);
  for (int cycle = 0; cycle < 40; ++cycle) {
    EXPECT_EQ(valve.cycles(), cycle);
    (void)stepsUntil(valve, true);
    EXPECT_EQ(valve.cycles(), cycle);  // counted when it closes again
    (void)stepsUntil(valve, false);
  }
  EXPECT_EQ(valve.cycles(), 40);
}

TEST(PLT02, GasWithoutPumpRaisesOverPressure) {
  const ChamberParams p = exactChamber();
  ChamberModel chamber(p, 1);
  ChamberInputs in = processGas(100.0);
  run(chamber, 6000.0, in);
  EXPECT_FALSE(chamber.overPressure());
  in.pumpOn = false;
  while (!chamber.overPressure() && chamber.pressureTorr() < 2.0 * p.overPressureTorr) {
    EXPECT_LE(chamber.pressureTorr(), p.overPressureTorr);
    const double before = chamber.pressureTorr();
    chamber.step(in);
    ASSERT_GT(chamber.pressureTorr(), before);  // nothing leaves the chamber
  }
  EXPECT_TRUE(chamber.overPressure());
  EXPECT_LT(chamber.pressureTorr(), p.overPressureTorr + 0.01);
  in.mfcSetSccm = {};
  in.purgeOpen = {};
  run(chamber, 1000.0, in);
  EXPECT_TRUE(chamber.overPressure());  // the gas is still in there
  in.pumpOn = true;
  run(chamber, 1000.0, in);
  EXPECT_FALSE(chamber.overPressure());
}

TEST(PLT02, NanThrottleCountsAsClosed) {
  const ChamberParams p = exactChamber();
  ChamberModel closed(p, 1);
  ChamberModel broken(p, 1);
  ChamberInputs in = processGas(38.0);
  run(closed, 6000.0, in);
  run(broken, 6000.0, in);
  in.throttlePct = 0.0;
  run(closed, 10.0, in);
  in.throttlePct = std::numeric_limits<double>::quiet_NaN();
  run(broken, 10.0, in);
  EXPECT_EQ(broken.pressureTorr(), closed.pressureTorr());
}

TEST(PLT02, PressureNeverGoesBelowZero) {
  // The pump takes almost all gas in one step, so rounding alone could leave less than nothing.
  ChamberParams p = exactChamber();
  p.volumeL = 0.16703943814807903;
  p.conductance = {{.openingPct = 0.0, .litersPerS = 0.0},
                   {.openingPct = 100.0, .litersPerS = 1670.3943814807901}};
  p.pulseSccm = {16571.137241496064, 0.0};
  p.valve = {.openMs = 0.1, .closeMs = 0.1, .spreadMs = 0.0};
  ChamberModel chamber(p, 1);
  run(chamber, 1.5, {.aldOpen = {true, false}});
  run(chamber, 0.1, {});
  EXPECT_GT(chamber.pressureTorr(), 1.0);
  run(chamber, 0.1, {.throttlePct = 100.0, .pumpOn = true});
  EXPECT_GE(chamber.pressureTorr(), 0.0);
  EXPECT_LT(chamber.pressureTorr(), 1e-9);
}

TEST(PLT02, ValveProfileIsChosenInTheParameterFile) {
  const ValveParams p = exactChamber().valve;
  EXPECT_DOUBLE_EQ(p.openMs, 3.0);
  EXPECT_DOUBLE_EQ(p.closeMs, 4.0);
  EXPECT_DOUBLE_EQ(p.spreadMs, 0.5);
  ValveParams kitz;
  EXPECT_EQ(loadErrorAfter("valve_profile: default", "valve_profile: kitz_sct_tdf",
                           [&](const std::string& pmFile) {
                             kitz = loadChamberParams(pmFile, ALDEX_TIMING_PROFILE_YAML).valve;
                           }),
            "");
  EXPECT_DOUBLE_EQ(kitz.openMs, 18.0);  // one response time for both directions
  EXPECT_DOUBLE_EQ(kitz.closeMs, 18.0);
  EXPECT_DOUBLE_EQ(kitz.spreadMs, 2.0);
  EXPECT_EQ(chamberErrorAfter("valve_profile: default", "valve_profile: swagelok_ald7a"), "");
  // A pilot valve has no gas valve response time, so it cannot stand in for one.
  EXPECT_NE(chamberErrorAfter("valve_profile: default", "valve_profile: tlx_pilot")
                .find("tlx_pilot.response_ms"),
            std::string::npos);
  EXPECT_NE(chamberErrorAfter("valve_profile: default", "valve_profile: none").find("valves.none"),
            std::string::npos);
}

TEST(PLT02, UnusableChamberParametersAreRejectedByName) {
  const auto names = [](const std::string& from, const std::string& to, const std::string& key) {
    const std::string error = chamberErrorAfter(from, to);
    EXPECT_NE(error.find(key), std::string::npos) << to << " gave: " << error;
  };
  EXPECT_THROW((void)loadChamberParams("no_such_file.yaml", ALDEX_TIMING_PROFILE_YAML),
               std::runtime_error);
  EXPECT_THROW((void)loadChamberParams(ALDEX_PM_PARAMS_YAML, "no_such_file.yaml"),
               std::runtime_error);
  names("volume_l: 0.3", "volume_l: 0", "volume_l");
  names("over_pressure_torr: 10", "over_pressure_torr: 0", "over_pressure_torr");
  names("ALD1: 216", "ALD1: -1", "pulse_sccm.ALD1");
  names("full_scale_sccm: 500", "full_scale_sccm: 0", "full_scale_sccm");
  names("tau_ms: 300", "tau_ms: 0", "tau_ms");
  names("deadband_fs: 0.005", "deadband_fs: 1", "deadband_fs");
  names("accuracy_fs: 0.01", "accuracy_fs: -0.01", "accuracy_fs");
  names("[0, 0], ", "", "conductance");            // does not start closed
  names(", [100, 60]", "", "conductance");         // does not reach fully open
  names("[20, 1.7]", "[10, 1.7]", "conductance");  // two values for one opening
  names("[20, 1.7]", "[20, 0.5]", "conductance");  // opens more, pumps less
  names("[20, 1.7]", "[20, 1.7, 3]", "conductance");
  names("[20, 1.7]", "[20, .nan]", "conductance");
  names("volume_l: 0.3", "volume_l: 0.001", "volume_l");  // empties in less than one step
  // Finite, but the pressure would overflow to NaN and never count as over-pressure.
  names("ALD1: 216", "ALD1: 1e308", "pulse_sccm.ALD1");
  names("full_scale_sccm: 500", "full_scale_sccm: 1e308", "full_scale_sccm");
  names("volume_l: 0.3", "volume_l: 1e-300", "volume_l");
  names("[[0, 0], [10, 0.6], [20, 1.7], [38, 5.07], [60, 15], [80, 33], [100, 60]]",
        "[[0, 0], [100, 0]]", "conductance");  // the pump could never remove gas
}

TEST(PLT02, UnusableValveProfilesAreRejectedByName) {
  const std::string file = ::testing::TempDir() + "aldex_valve_profile.yaml";
  const auto load = [&](const std::string& profile) -> std::string {
    std::ofstream(file) << "valves:\n  default: " << profile << "\n";
    try {
      (void)loadChamberParams(ALDEX_PM_PARAMS_YAML, file);
      return "";
    } catch (const std::runtime_error& e) {
      return e.what();
    }
  };
  const auto names = [&](const std::string& profile, const std::string& key) {
    const std::string error = load(profile);
    EXPECT_NE(error.find(key), std::string::npos) << profile << " gave: " << error;
  };
  EXPECT_EQ(load("{ open_ms: 3, close_ms: 4 }"), "");
  EXPECT_EQ(load("{ response_ms: 5 }"), "");
  names("{ open_ms: 3 }", "valves.default.close_ms");
  names("{ close_ms: 4 }", "valves.default.open_ms");
  // Both forms at once: one of them would be ignored without a word.
  names("{ close_ms: 4, response_ms: 3 }", "valves.default");
  names("{ open_ms: 3, close_ms: 4, response_ms: 9 }", "valves.default");
  names("5", "valves.default");
  names("{ response_ms: 0.01 }", "valves.default");  // shorter than one step
  names("{ response_ms: 2000 }", "valves.default");
  names("{ response_ms: 5, spread_ms: 5 }", "valves.default.spread_ms");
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
