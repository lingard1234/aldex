// One wafer through PMC, driver, Soft PLC and plant (PMC-01). The robot does not exist yet (W5), so
// the test says that a wafer is inside.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <fstream>
#include <memory>
#include <vector>

#include "aldex/common/SimDriver.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/SoftPlc.hpp"
#include "aldex/pmc/PMCController.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/TagService.hpp"

using namespace aldex;
using pmc::PMState;

namespace {

struct Pm {
  explicit Pm(const common::IoMap& map)
      : plc(map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML)),
        driver(plc.memory()),
        tags(map, driver) {
    EXPECT_EQ(driver.connect(), common::PlcStatus::Ok);
  }

  // What a dropped connection costs this tick. It is back before the next one.
  enum class Lost { None, Poll, Writes };

  void tick(Lost lost = Lost::None) {
    for (int scan = 0; scan < 10; ++scan) {
      for (int step = 0; step < 10; ++step) plant.step();
      plc.scan(plant);
      watchValves();
    }
    if (lost == Lost::Poll) driver.setReachable(false);
    EXPECT_EQ(tags.poll() == common::PlcStatus::Ok, lost != Lost::Poll);
    if (lost == Lost::Poll) reconnect();
    if (lost == Lost::Writes) driver.setReachable(false);
    pm.tick(10);
    if (lost == Lost::Writes) reconnect();
  }

  void reconnect() {
    driver.setReachable(true);
    EXPECT_EQ(driver.connect(), common::PlcStatus::Ok);
  }

  // Ticks until the state is reached. Returns the simulated time, or -1 after maxMs.
  int runUntil(PMState state, int maxMs) {
    for (int ms = 0; ms <= maxMs; ms += 10) {
      if (pm.snapshot().state == state) return ms;
      tick();
    }
    return -1;
  }

  void watchValves() {
    for (std::size_t v = 0; v < 2; ++v) {
      const bool open = plc.outputs().aldOpen.at(v);
      if (open && openMs.at(v) == 0) ++pulses.at(v);
      if (!open && openMs.at(v) != 0) widthMs.at(v) = openMs.at(v);
      openMs.at(v) = open ? openMs.at(v) + 1 : 0;
    }
  }

  // Of ALD1 (TMA) and ALD2 (H2O)
  std::array<int, 2> pulses{};
  std::array<int, 2> openMs{};   // of the pulse going on
  std::array<int, 2> widthMs{};  // of the last pulse
  plant::VirtualPlant plant{plant::loadPlantParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML), 42};
  plc::SoftPlc plc;
  common::SimDriver driver;
  pmc::TagService tags;
  pmc::PMCController pm{"PM1", tags};
};

// The start goes out one tick after ALD begins and the PLC counts from its first scan, so the end
// is seen two ticks late.
constexpr int kHandoverMs = 20;

// From room temperature to a steady 300 C. An idle PM keeps its heater there.
constexpr int kWarmUpMs = 200'000;

class RecipeRun : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok());
    pm_ = std::make_unique<Pm>(io_.map);
    for (int ms = 0; ms < kWarmUpMs; ms += 10) pm_->tick();
  }

  common::IoMapResult io_;
  std::unique_ptr<Pm> pm_;
};

}  // namespace

TEST_F(RecipeRun, OneWaferRunsOnTheVirtualPlant) {
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);

  std::vector<PMState> seen{pm.snapshot().state};
  int ms = 0;
  while (pm.snapshot().state != PMState::Done && ms < 200'000) {
    pm_->tick();
    ms += 10;
    if (pm.snapshot().state != seen.back()) seen.push_back(pm.snapshot().state);
  }
  const std::vector<PMState> expected{PMState::Heat, PMState::Stab, PMState::Ald,
                                      PMState::Post, PMState::Pump, PMState::Done};
  EXPECT_EQ(seen, expected);
  EXPECT_EQ(pm.snapshot().result, pmc::WaferResult::Complete);
  EXPECT_EQ(pm.snapshot().waferCycles, 40);
  EXPECT_EQ(pm_->pulses, (std::array{40, 40}));
  EXPECT_EQ(pm_->widthMs, (std::array{50, 50}));
  // Spec 2.2: 20 + 10 + 40 x 1.7 + 8 + 6 s
  EXPECT_EQ(ms, 112'000 + kHandoverMs);

  pm.setWaferInside(false);
  pm_->tick();
  EXPECT_EQ(pm.snapshot().state, PMState::Idle);
}

// Spec 2.1: 1.00 Torr while gas flows, 0.05 Torr or less before the gate. 2.2: every pulse shows.
TEST_F(RecipeRun, ChamberPressureFollowsTheRecipe) {
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
  const double base = pm.snapshot().chamberTorr;
  EXPECT_NEAR(base, 1.0, 0.01);
  for (int cycle = 0; cycle < 3; ++cycle) {
    double peak = 0.0;
    for (int ms = 0; ms < 1700; ms += 10) {
      pm_->tick();
      peak = std::max(peak, pm.snapshot().chamberTorr);
    }
    EXPECT_GT(peak - base, 0.2) << cycle;
    EXPECT_NEAR(pm.snapshot().chamberTorr, base, 0.02) << cycle;  // purged again
  }
  ASSERT_NE(pm_->runUntil(PMState::Done, 200'000), -1);
  EXPECT_LE(pm.snapshot().chamberTorr, 0.05);
}

// Spec 2.1: STAB learns the position of the throttle valve, ALD keeps it, POST controls again.
TEST_F(RecipeRun, ThrottleValveIsLockedOnlyDuringAld) {
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
  pm_->tick();  // the lock reaches the PLC
  const double lockPct = pm_->plc.outputs().throttlePct;
  EXPECT_NEAR(lockPct, 38.0, 2.0);  // where pm_v1.yaml gives 1.00 Torr with exact MFCs
  while (pm.snapshot().state == PMState::Ald) {
    ASSERT_DOUBLE_EQ(pm_->plc.outputs().throttlePct, lockPct);
    pm_->tick();
  }
  ASSERT_EQ(pm.snapshot().state, PMState::Post);
  for (int ms = 0; ms < 2'000; ms += 10) pm_->tick();
  EXPECT_NEAR(pm.snapshot().chamberTorr, 1.0, 0.01);
  ASSERT_NE(pm_->runUntil(PMState::Done, 60'000), -1);
  ASSERT_TRUE(pm.waferFdc().tvLockPct.has_value());
  EXPECT_NEAR(pm.waferFdc().tvLockPct.value_or(0.0), lockPct, 0.05);
}

// A fixed position would leave the pressure 15 % low here.
TEST_F(RecipeRun, PressureIsRightAlthoughAnMfcIsPartlyBlocked) {
  plant::FaultInjector faults;
  ASSERT_EQ(
      faults.inject(
          {.kind = plant::FaultKind::MfcBlocked, .part = plant::Part::MfcA, .strength = 0.3}, 0),
      plant::FaultError::None);
  pm_->plant = plant::VirtualPlant(plant::loadPlantParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML),
                                   42, faults);
  for (int ms = 0; ms < kWarmUpMs; ms += 10) pm_->tick();
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
  EXPECT_NEAR(pm.snapshot().chamberTorr, 1.0, 0.01);
  EXPECT_LT(pm_->plc.outputs().throttlePct, 37.0);
  for (int ms = 0; ms < 2 * 1700; ms += 10) pm_->tick();
  EXPECT_NEAR(pm.snapshot().chamberTorr, 1.0, 0.02);  // ALD keeps the learned position
}

// A PLC that restarted has empty registers. The next wafer sends the gains again.
TEST_F(RecipeRun, LostPressureGainsAreSentAgainForTheNextWafer) {
  pmc::PMCController& pm = pm_->pm;
  const common::IoTag& ki = io_.map.at("PM1.Pressure.Gain2.Ki");
  ASSERT_GT(common::loadTag(pm_->plc.memory(), ki), 0.0);
  ASSERT_TRUE(common::storeTag(pm_->plc.memory(), ki, 0.0));
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  pm_->tick(Pm::Lost::Writes);
  EXPECT_DOUBLE_EQ(common::loadTag(pm_->plc.memory(), ki), 0.0);
  pm_->tick();
  EXPECT_GT(common::loadTag(pm_->plc.memory(), ki), 0.0);
}

// The count of the first wafer must not end the second one early.
TEST_F(RecipeRun, SecondWaferStartsFromCycleZero) {
  pmc::PMCController& pm = pm_->pm;
  for (int wafer = 0; wafer < 2; ++wafer) {
    pm.setWaferInside(true);
    ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
    ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
    EXPECT_EQ(pm_->runUntil(PMState::Post, 200'000), 68'000 + kHandoverMs) << wafer;
    ASSERT_NE(pm_->runUntil(PMState::Done, 60'000), -1);
    pm.setWaferInside(false);
    pm_->tick();
  }
}

TEST_F(RecipeRun, AbortDuringAldKeepsTheCycleCount) {
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
  for (int ms = 0; ms < 3 * 1700 + 500; ms += 10) pm_->tick();
  pm_->tick();
  ASSERT_EQ(pm_->plc.outputs().aldOpen, (std::array{false, false}));
  // Stop in the middle of the next pulse, which is less than a cycle away.
  for (int ms = 0; ms < 1700 && !pm_->plc.outputs().aldOpen[0]; ms += 10) pm_->tick();
  ASSERT_TRUE(pm_->plc.outputs().aldOpen[0]);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Abort).accepted);
  pm_->plc.scan(pm_->plant);
  EXPECT_FALSE(pm_->plc.outputs().aldOpen[0]);  // within one scan
  EXPECT_EQ(pm.snapshot().result, pmc::WaferResult::Partial);
  EXPECT_EQ(pm.snapshot().waferCycles, 4);
}

// An interlock or a refused table ends the pulses inside the PLC. The PMC must not wait for ever.
TEST_F(RecipeRun, PulsesStoppedByThePlcEndTheWafer) {
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
  for (int ms = 0; ms < 2 * 1700 + 100; ms += 10) pm_->tick();
  ASSERT_TRUE(common::storeTag(pm_->plc.memory(), io_.map.at("PM1.Pulse.Abort"), 1.0));
  pm_->tick();
  EXPECT_EQ(pm.snapshot().state, PMState::Post);
  EXPECT_EQ(pm.snapshot().result, pmc::WaferResult::Partial);
  EXPECT_EQ(pm.snapshot().waferCycles, 2);

  // The cause is unknown, so no new wafer until somebody has looked.
  ASSERT_NE(pm_->runUntil(PMState::Done, 60'000), -1);
  pm.setWaferInside(false);
  pm_->tick();
  EXPECT_EQ(pm.snapshot().state, PMState::Disabled);
}

TEST_F(RecipeRun, LoadedRecipeDecidesTimesAndCycles) {
  pmc::PMCController& pm = pm_->pm;
  pmc::ProcessRecipe recipe;
  recipe.aldSteps = pmc::ProcessRecipe::aldCycle(10.0, 20.0, 30.0, 40.0);
  recipe.cycles = 5;
  recipe.postMs = 1'000.0;
  ASSERT_TRUE(pm.loadRecipe(pmc::convertRecipe(recipe).recipe));
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
  EXPECT_EQ(pm_->runUntil(PMState::Post, 10'000), 500 + kHandoverMs);
  EXPECT_EQ(pm_->runUntil(PMState::Pump, 10'000), 1'000);
  EXPECT_EQ(pm.snapshot().waferCycles, 5);
}

// 4 ms cycles: ticks see 2, 5, 7 cycles, but the wafer gets the 6 that were asked for.
TEST_F(RecipeRun, CycleShorterThanATickIsNotOvercounted) {
  pmc::PMCController& pm = pm_->pm;
  pmc::ProcessRecipe recipe;
  recipe.aldSteps = pmc::ProcessRecipe::aldCycle(1.0, 1.0, 1.0, 1.0);
  recipe.cycles = 6;
  ASSERT_TRUE(pm.loadRecipe(pmc::convertRecipe(recipe).recipe));
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Post, 60'000), -1);
  EXPECT_EQ(pm.snapshot().waferCycles, 6);
}

// RCP-01: a recipe that is running does not change.
TEST_F(RecipeRun, RecipeIsNotReplacedWhileAWaferRuns) {
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  pmc::ProcessRecipe shorter;
  shorter.cycles = 1;
  const pmc::ConvertedRecipe converted = pmc::convertRecipe(shorter).recipe;
  EXPECT_FALSE(pm.loadRecipe(converted));
  ASSERT_NE(pm_->runUntil(PMState::Done, 200'000), -1);
  EXPECT_EQ(pm.snapshot().waferCycles, 40);
  EXPECT_FALSE(pm.loadRecipe(converted));  // the wafer is still inside
  pm.setWaferInside(false);
  pm_->tick();
  EXPECT_TRUE(pm.loadRecipe(converted));
}

TEST_F(RecipeRun, RejectedRecipeIsNotLoaded) {
  pmc::ProcessRecipe bad;
  bad.aldSteps[0].valves = common::kValveAld1 | common::kValveAld2;
  EXPECT_FALSE(pm_->pm.loadRecipe(pmc::convertRecipe(bad).recipe));
}

// Spec 2.2: SEASON is 34 s. It uses the same cycle on an empty chamber, 20 times.
TEST_F(RecipeRun, SeasonRuns20CyclesAfterClean) {
  pmc::PMCController& pm = pm_->pm;
  ASSERT_TRUE(pm.handle(pmc::Cmd::Disable).accepted);
  ASSERT_TRUE(pm.handle(pmc::Cmd::StartPm).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Season, 60'000), -1);
  EXPECT_EQ(pm_->runUntil(PMState::Monitor, 60'000), 34'000 + kHandoverMs);
  EXPECT_EQ(pm_->pulses, (std::array{20, 20}));
  for (int ms = 0; ms < 70'000; ms += 10) pm_->tick();
  EXPECT_EQ(pm_->pulses, (std::array{60, 60}));  // MONITOR ran its own 40
}

// The PLC starts on a rising edge. If it never saw Start low, MONITOR would wait for ever.
TEST_F(RecipeRun, LostStopIsRepeatedBeforeTheNextStart) {
  pmc::PMCController& pm = pm_->pm;
  ASSERT_TRUE(pm.handle(pmc::Cmd::Disable).accepted);
  ASSERT_TRUE(pm.handle(pmc::Cmd::StartPm).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Season, 60'000), -1);
  for (int ms = 0; ms < 34'000 + kHandoverMs - 10; ms += 10) pm_->tick();
  ASSERT_EQ(pm.snapshot().state, PMState::Season);
  pm_->tick(Pm::Lost::Writes);  // loses the stop between the two runs
  ASSERT_EQ(pm.snapshot().state, PMState::Monitor);
  for (int ms = 0; ms < 70'000; ms += 10) pm_->tick();
  EXPECT_EQ(pm_->pulses, (std::array{60, 60}));
}

// Until the first poll after the start, the tags still hold the 40 cycles of the wafer before.
TEST_F(RecipeRun, LostPollAfterTheStartDoesNotEndTheWafer) {
  pmc::PMCController& pm = pm_->pm;
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Done, 200'000), -1);
  pm.setWaferInside(false);
  pm_->tick();
  pm.setWaferInside(true);
  ASSERT_TRUE(pm.handle(pmc::Cmd::Run).accepted);
  ASSERT_NE(pm_->runUntil(PMState::Ald, 60'000), -1);
  pm_->tick();  // starts the pulses
  pm_->tick(Pm::Lost::Poll);
  EXPECT_EQ(pm.snapshot().state, PMState::Ald);
  ASSERT_NE(pm_->runUntil(PMState::Post, 200'000), -1);
  EXPECT_EQ(pm_->pulses, (std::array{80, 80}));
}
