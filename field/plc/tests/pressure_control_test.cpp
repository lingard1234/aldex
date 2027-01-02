// Chamber pressure loop on the throttle valve (PMC-04, the PLC side).
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "aldex/plant/ChamberModel.hpp"
#include "aldex/plc/PressureControl.hpp"

using aldex::plant::ChamberModel;
using aldex::plant::ChamberParams;
using aldex::plant::ThrottleDrive;
using aldex::plc::PidGainPoint;
using aldex::plc::PressureControl;

namespace {

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

// The table the PMC sends.
constexpr std::array<PidGainPoint, 3> kGains{{{.pv = 0.3, .gains = {.kp = 5.0, .ki = 230.0}},
                                              {.pv = 1.0, .gains = {.kp = 25.0, .ki = 350.0}},
                                              {.pv = 3.0, .gains = {.kp = 23.0, .ki = 21.0}}}};

ChamberParams chamberParams() {
  return aldex::plant::loadChamberParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML);
}

struct Loop {
  explicit Loop(const ChamberParams& params)
      : chamber(params, 42), valve(params.throttleStrokeMs) {}

  // Largest |P - set| from settleMs on, until ms.
  double run(double setTorr, int ms, int settleMs, double sccm = 200.0) {
    double worst = 0.0;
    for (int t = 0; t < ms; ++t) {
      const double command = control.execute({.setTorr = setTorr,
                                              .pressureTorr = chamber.pressureTorr(),
                                              .positionPct = 100.0,
                                              .gains = kGains});
      for (int step = 0; step < ChamberModel::kStepsPerMs; ++step) {
        chamber.step({.mfcSetSccm = {sccm, sccm},
                      .purgeOpen = {true, true},
                      .throttlePct = valve.positionPct(),
                      .pumpOn = true});
        valve.step(command);
      }
      if (t >= settleMs) worst = std::max(worst, std::abs(chamber.pressureTorr() - setTorr));
    }
    return worst;
  }

  ChamberModel chamber;
  ThrottleDrive valve;
  PressureControl control;
};

}  // namespace

TEST(ThrottleDrive, NeedsItsStrokeTimeToOpen) {
  ThrottleDrive valve(500.0);
  for (int step = 0; step < 2500; ++step) valve.step(100.0);
  EXPECT_NEAR(valve.positionPct(), 50.0, 1e-6);
  for (int step = 0; step < 2501; ++step) valve.step(150.0);
  EXPECT_DOUBLE_EQ(valve.positionPct(), 100.0);
  for (int step = 0; step < 5001; ++step) valve.step(kNan);
  EXPECT_DOUBLE_EQ(valve.positionPct(), 0.0);
}

TEST(PMC04, WithoutASetpointTheValveFollowsThePosition) {
  PressureControl control;
  for (const double pct : {100.0, 38.0, 0.0}) {
    EXPECT_DOUBLE_EQ(control.execute({.pressureTorr = 1.0, .positionPct = pct, .gains = kGains}),
                     pct);
  }
}

TEST(PMC04, TakesOverFromThePositionWithoutAJump) {
  PressureControl control;
  for (int scan = 0; scan < 100; ++scan) {
    (void)control.execute({.pressureTorr = 1.01, .positionPct = 38.0, .gains = kGains});
  }
  const double first =
      control.execute({.setTorr = 1.0, .pressureTorr = 1.01, .positionPct = 38.0, .gains = kGains});
  EXPECT_NEAR(first, 38.0, 0.3);
  EXPECT_GE(first, 38.0);  // above the setpoint the valve may only open
}

// 0 % would shut the pump off while gas flows in.
TEST(PMC04, WithoutAPressureReadingOrGainsTheValveGoesToThePosition) {
  std::array<PidGainPoint, 3> unordered = kGains;
  std::swap(unordered[0], unordered[2]);
  std::array<PidGainPoint, 3> broken = kGains;
  broken[1].gains.ki = kNan;
  for (const auto& gains : {std::array<PidGainPoint, 3>{}, unordered, broken}) {
    PressureControl control;
    for (int scan = 0; scan < 50; ++scan) {
      EXPECT_DOUBLE_EQ(
          control.execute(
              {.setTorr = 1.0, .pressureTorr = 0.5, .positionPct = 38.0, .gains = gains}),
          38.0);
    }
  }
  PressureControl control;
  for (int scan = 0; scan < 50; ++scan) {
    EXPECT_DOUBLE_EQ(
        control.execute(
            {.setTorr = 1.0, .pressureTorr = kNan, .positionPct = 38.0, .gains = kGains}),
        38.0);
  }
}

// From an open valve, then from one pressure to the next. 2 % is the settling band of the design.
TEST(PMC04, HoldsLowMiddleAndHighPressure) {
  Loop loop(chamberParams());
  for (const double torr : {1.0, 0.3, 1.0, 3.0, 1.0}) {
    EXPECT_LT(loop.run(torr, 5'000, 1'000), 0.02 * torr) << torr;
  }
}

// The gains were found on one chamber. They must not depend on it exactly.
TEST(PMC04, StaysStableInChambersThatDiffer) {
  for (const double volume : {0.7, 1.0, 1.3}) {
    for (const double conductance : {0.8, 1.0, 1.2}) {
      ChamberParams params = chamberParams();
      params.volumeL *= volume;
      for (auto& point : params.conductance) point.litersPerS *= conductance;
      Loop loop(params);
      for (const double torr : {1.0, 0.4, 1.0, 3.0, 1.0}) {
        EXPECT_LT(loop.run(torr, 5'000, 2'000), 0.02 * torr)
            << torr << " Torr, V x" << volume << ", C x" << conductance;
      }
    }
  }
}
