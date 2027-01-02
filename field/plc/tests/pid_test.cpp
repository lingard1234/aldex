// PID function block and the heater loop on it (PLC-05).
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/HeaterModel.hpp"
#include "aldex/plc/HeaterControl.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/Pid.hpp"
#include "aldex/plc/SoftPlc.hpp"

using aldex::plant::HeaterModel;
using aldex::plant::HeaterParams;
using aldex::plc::HeaterControl;
using aldex::plc::Pid;
using aldex::plc::PidGainPoint;
using aldex::plc::PidGains;
using aldex::plc::PidOut;
using aldex::plc::PidParams;

namespace {

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

PidParams fixedGains(const PidGains& gains) {
  return {.gains = {{.pv = 0.0, .gains = gains}}, .periodS = 0.1};
}

}  // namespace

// Against the textbook sum, written out by hand.
TEST(PLC05, AddsUpTheThreeTerms) {
  Pid pid(fixedGains({.kp = 0.02, .ki = 0.1, .kd = 0.01}));
  EXPECT_NEAR(pid.execute({.setpoint = 10.0, .pv = 0.0}).out, 0.2 + 0.1, 1e-12);
  // error 9: P 0.18, I 0.1 x 0.1 x (10 + 9) = 0.19, D -0.01 x 10 per second = -0.1
  const PidOut out = pid.execute({.setpoint = 10.0, .pv = 1.0});
  EXPECT_NEAR(out.out, 0.18 + 0.19 - 0.1, 1e-12);
  EXPECT_DOUBLE_EQ(out.error, 9.0);
  EXPECT_NEAR(out.integral, 0.19, 1e-12);
}

TEST(PLC05, SwitchingBetweenManualAndAutoDoesNotBump) {
  Pid pid(fixedGains({.kp = 0.05, .ki = 0.01, .kd = 0.02}));
  for (int i = 0; i < 50; ++i) {
    EXPECT_DOUBLE_EQ(
        pid.execute({.setpoint = 300.0, .pv = 290.0, .manual = true, .manualOut = 0.4}).out, 0.4);
  }
  // Only one step of the integral: 0.01 x 0.1 s x 10
  const PidOut first = pid.execute({.setpoint = 300.0, .pv = 290.0});
  EXPECT_NEAR(first.out, 0.41, 1e-12);
  const PidOut back =
      pid.execute({.setpoint = 300.0, .pv = 290.0, .manual = true, .manualOut = first.out});
  EXPECT_DOUBLE_EQ(back.out, first.out);
}

TEST(PLC05, ManualOutputStaysInsideTheLimits) {
  Pid pid(fixedGains({.kp = 0.05}));
  EXPECT_DOUBLE_EQ(pid.execute({.manual = true, .manualOut = 1.5}).out, 1.0);
  EXPECT_DOUBLE_EQ(pid.execute({.manual = true, .manualOut = -0.5}).out, 0.0);
}

TEST(PLC05, DerivativeIgnoresASetpointStep) {
  Pid pid(fixedGains({.kd = 1.0}));
  (void)pid.execute({.setpoint = 0.0, .pv = 50.0, .manual = true, .manualOut = 0.5});
  EXPECT_DOUBLE_EQ(pid.execute({.setpoint = 100.0, .pv = 50.0}).out, 0.5);
  EXPECT_NEAR(pid.execute({.setpoint = 100.0, .pv = 50.01}).out, 0.4, 1e-9);  // 0.1 per second
}

TEST(PLC05, FilterSpreadsTheDerivativeOfOneNoisyReading) {
  PidParams params = fixedGains({.kd = 0.1});
  params.filterS = 0.9;  // 0.1 s / (0.9 s + 0.1 s): a tenth gets through at once
  Pid pid(params);
  (void)pid.execute({.pv = 0.0, .manual = true, .manualOut = 0.5});
  EXPECT_NEAR(pid.execute({.pv = -1.0}).out, 0.5 + 0.1, 1e-12);  // without a filter 1.5
}

TEST(PLC05, IntegralStopsWhileTheOutputIsAtItsLimit) {
  Pid pid(fixedGains({.kp = 0.1, .ki = 0.1}));
  for (int i = 0; i < 1000; ++i) {
    const PidOut out = pid.execute({.setpoint = 100.0, .pv = 0.0});
    ASSERT_DOUBLE_EQ(out.out, 1.0);
    ASSERT_DOUBLE_EQ(out.integral, 0.0);
  }
  // Nothing was stored, so 1 below the setpoint the output is back to what P asks for.
  EXPECT_NEAR(pid.execute({.setpoint = 100.0, .pv = 99.0}).out, 0.1 + 0.01, 1e-9);
  for (int i = 0; i < 1000; ++i) (void)pid.execute({.setpoint = 0.0, .pv = 100.0});
  EXPECT_NEAR(pid.execute({.setpoint = 0.0, .pv = -1.0}).out, 0.1 + 0.01 + 0.01, 1e-9);
}

// A step that would cross a limit only fills what is left, so the output leaves the limit in the
// first step after the error turns round.
TEST(PLC05, IntegralStepThatCrossesALimitIsCutThere) {
  PidParams params = fixedGains({.ki = 1.0});
  params.periodS = 1.0;
  Pid pid(params);
  PidOut out = pid.execute({.setpoint = 2.0});
  EXPECT_DOUBLE_EQ(out.out, 1.0);
  EXPECT_DOUBLE_EQ(out.integral, 1.0);
  EXPECT_NEAR(pid.execute({.setpoint = -0.1}).out, 0.9, 1e-12);

  out = pid.execute({.setpoint = -2.0});
  EXPECT_DOUBLE_EQ(out.out, 0.0);
  EXPECT_NEAR(out.integral, 0.0, 1e-12);
  EXPECT_NEAR(pid.execute({.setpoint = 0.1}).out, 0.1, 1e-12);
}

TEST(PLC05, FeedforwardIsAddedToTheOutput) {
  Pid pid(fixedGains({.kp = 0.1}));
  EXPECT_NEAR(pid.execute({.setpoint = 1.0, .pv = 0.0, .feedforward = 0.3}).out, 0.4, 1e-12);
  EXPECT_NEAR(pid.execute({.setpoint = 1.0, .pv = 0.0, .feedforward = 0.5}).out, 0.6, 1e-12);
  EXPECT_DOUBLE_EQ(pid.execute({.setpoint = 1.0, .pv = 0.0, .feedforward = 2.0}).out, 1.0);
  EXPECT_NEAR(pid.execute({.setpoint = 1.0, .pv = 0.0}).out, 0.1, 1e-12);
}

TEST(PLC05, GainsAreInterpolatedByThePv) {
  PidParams params{.gains = {{.pv = 1.0, .gains = {.ki = 0.1}}, {.pv = 3.0, .gains = {.ki = 0.3}}},
                   .periodS = 1.0};
  // A fresh PID with an error of 1 gives the ki it used.
  for (const auto& [pv, ki] :
       {std::pair{0.0, 0.1}, {1.0, 0.1}, {2.0, 0.2}, {3.0, 0.3}, {9.0, 0.3}}) {
    EXPECT_NEAR(Pid(params).execute({.setpoint = pv + 1.0, .pv = pv}).out, ki, 1e-12) << pv;
  }
}

TEST(PLC05, NewGainsDoNotBumpTheOutput) {
  Pid pid(fixedGains({.kp = 0.1}));
  const PidOut before = pid.execute({.setpoint = 5.0, .pv = 0.0});
  ASSERT_TRUE(pid.setGains(std::array{PidGainPoint{.pv = 0.0, .gains = {.kp = 0.02}}}));
  EXPECT_DOUBLE_EQ(pid.execute({.setpoint = 5.0, .pv = 0.0}).out, before.out);
  EXPECT_NEAR(pid.execute({.setpoint = 5.0, .pv = 1.0}).out, before.out - 0.02, 1e-12);
  EXPECT_FALSE(pid.setGains({}));
  EXPECT_FALSE(pid.setGains(std::array{PidGainPoint{.pv = 0.0, .gains = {.kp = kNan}}}));
  EXPECT_NEAR(pid.execute({.setpoint = 5.0, .pv = 2.0}).out, before.out - 0.04, 1e-12);
}

TEST(PLC05, BrokenSensorGivesZeroAndAFault) {
  Pid pid(fixedGains({.kp = 0.1, .ki = 0.1}));
  for (int i = 0; i < 20; ++i) (void)pid.execute({.setpoint = 5.0, .pv = 0.0});
  for (const double bad : {kNan, std::numeric_limits<double>::infinity()}) {
    const PidOut out = pid.execute({.setpoint = 5.0, .pv = bad});
    EXPECT_DOUBLE_EQ(out.out, 0.0);
    EXPECT_TRUE(out.fault);
  }
  // Repaired: like after power on, without what it had summed up before.
  const PidOut out = pid.execute({.setpoint = 5.0, .pv = 0.0});
  EXPECT_FALSE(out.fault);
  EXPECT_NEAR(out.out, 0.55, 1e-12);
}

TEST(PLC05, UnusableParametersAreRejected) {
  const PidParams good = fixedGains({.kp = 1.0});
  EXPECT_NO_THROW(Pid{good});
  PidParams bad = good;
  bad.gains.clear();
  EXPECT_THROW(Pid{bad}, std::invalid_argument);
  bad = good;
  bad.gains.push_back(bad.gains.front());  // the same PV twice
  EXPECT_THROW(Pid{bad}, std::invalid_argument);
  bad = good;
  bad.periodS = 0.0;
  EXPECT_THROW(Pid{bad}, std::invalid_argument);
  bad = good;
  bad.outMax = bad.outMin;
  EXPECT_THROW(Pid{bad}, std::invalid_argument);
  bad = good;
  bad.gains.front().gains.ki = kNan;
  EXPECT_THROW(Pid{bad}, std::invalid_argument);
}

// What it is for: E8 compares it with the simpler controllers.
TEST(PLC05, HeaterReachesAndHolds300CInEveryChamber) {
  for (HeaterParams params : aldex::plant::loadHeaterParams(ALDEX_PM_PARAMS_YAML)) {
    params.driftCPerHour = 0.0;  // no controller can see its own sensor drift
    HeaterModel heater(params, 42);
    HeaterControl control;
    double maxC = 0.0;
    double squares = 0.0;
    for (int ms = 0; ms < 400'000; ++ms) {
      const double duty = control.execute(300.0, heater.sensorC());
      for (int step = 0; step < 10; ++step) heater.step({.output = duty}, {});
      maxC = std::max(maxC, heater.actualC());
      if (ms >= 200'000) squares += std::pow(heater.actualC() - 300.0, 2);
    }
    EXPECT_LT((maxC - 300.0) / 275.0, 0.02);         // E8 goal: overshoot
    EXPECT_LT(std::sqrt(squares / 200'000.0), 0.1);  // E8 goal: 0.3 C
  }
}

// P alone stays 1.5 C low here, and HEAT needs the last degree.
TEST(PLC05, HeaterComesBackTo300CAfterLosingPower) {
  HeaterParams params = aldex::plant::loadHeaterParams(ALDEX_PM_PARAMS_YAML)[0];
  params.driftCPerHour = 0.0;
  HeaterModel heater(params, 42);
  HeaterControl control;
  for (int ms = 0; ms < 500'000; ++ms) {
    const double duty = control.execute(300.0, heater.sensorC());
    const double loss = ms < 200'000 ? 0.0 : 0.1;
    for (int step = 0; step < 10; ++step) heater.step({.output = duty}, {.powerLoss = loss});
  }
  EXPECT_NEAR(heater.actualC(), 300.0, 0.2);
}

// While the interlock holds the heater off, the error grows but the integral must not.
TEST(PLC05, HeaterStartsAnewAfterAnInterlock) {
  HeaterControl control;
  HeaterControl fresh;
  for (int scan = 0; scan < 5'000; ++scan) (void)control.execute(300.0, 295.0);
  for (int scan = 0; scan < 60'000; ++scan) {
    ASSERT_DOUBLE_EQ(control.execute(300.0, 295.0, true), 0.0);
  }
  EXPECT_DOUBLE_EQ(control.execute(300.0, 299.0), fresh.execute(300.0, 299.0));
}

// The same through the Soft PLC. The table of the tool only blocks where the PID asks for no power
// anyway, so this one blocks on the chamber pressure.
TEST(PLC05, InterlockedHeaterOutputDoesNotWindUp) {
  using namespace aldex;
  std::ifstream csv(ALDEX_IO_MAP_CSV);
  const common::IoMapResult io = common::loadIoMap(csv);
  ASSERT_TRUE(io.ok());
  plc::InterlockTable table;
  table.rules.push_back(
      {.id = 90,
       .output = plc::Output::Pm1Heater,
       .closed = {},
       .below = plc::InterlockRule::Below{.value = plc::Analog::Pm1Torr, .limit = 1.0},
       .notAbove = std::nullopt});
  const auto soft = std::make_unique<plc::SoftPlc>(io.map, table);
  ASSERT_TRUE(common::storeTag(soft->memory(), io.map.at("PM1.Heater.TempSV"), 300.0));
  const auto scans = [&](int count, double torr) {
    for (int i = 0; i < count; ++i) {
      soft->readInputs({.heaterC = 299.0, .chamberTorr = torr});
      soft->execute();
    }
    return soft->outputs().heaterDuty;
  };
  const double first = scans(1, 0.5);
  EXPECT_NEAR(first, 0.6875 + 0.1, 0.001);
  EXPECT_DOUBLE_EQ(scans(60'000, 2.0), 0.0);
  EXPECT_NEAR(scans(200, 0.5), first, 0.002);  // a minute of 1 C would have added 0.3
}
