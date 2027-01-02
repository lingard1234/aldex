// Pulse detection over the whole Module with the golden of config/timing-profile.yaml, graded with
// the labels of the fault injector.
#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "PmOnField.hpp"

using namespace aldex;
using app_test::PmOnField;
using plant::FaultKind;
using plant::Part;
using pmc::Alarm;
using pmc::PMState;

namespace {

class FdcRun : public ::testing::Test {
protected:
  void SetUp() override { ASSERT_TRUE(io_.ok()); }

  [[nodiscard]] static pmc::FdcParams golden(const char* recipe = "fast_simulation") {
    return pmc::loadFdcParams(ALDEX_TIMING_PROFILE_YAML, recipe, "PM1");
  }
  [[nodiscard]] std::unique_ptr<PmOnField> make(plant::FaultInjector faults = {},
                                                std::uint64_t seed = 42,
                                                const char* recipe = "fast_simulation") const {
    return std::make_unique<PmOnField>(io_.map, std::move(faults), golden(recipe), seed, recipe);
  }

  common::IoMapResult io_ = app_test::loadTestIoMap();
};

}  // namespace

// Also shows that the golden in the file is still what this plant gives: a changed valve, flow or
// pulse time has to come with a new golden.
TEST_F(FdcRun, GoodWaferMatchesTheGoldenOfItsRecipe) {
  const pmc::FdcParams fdc = golden();
  const auto pm1 = make();
  ASSERT_TRUE(pm1->start());
  ASSERT_TRUE(pm1->runUntil(PMState::Done));
  EXPECT_TRUE(pm1->pm.alarms().records().empty());
  EXPECT_EQ(pm1->pm.snapshot().result, pmc::WaferResult::Complete);
  for (std::size_t valve = 0; valve < 2; ++valve) {
    const pmc::PulseStats& dp = pm1->pm.waferFdc().dp.at(valve);
    EXPECT_EQ(dp.count, 40);
    EXPECT_NEAR(dp.meanTorr, fdc.goldenTorr.at(valve), 0.01 * fdc.goldenTorr.at(valve)) << valve;
  }
}

// The seed changes the valve delays and the MFC errors, as another chamber of the same kind would.
TEST_F(FdcRun, GoodWaferGivesNoWarningForOtherSeeds) {
  for (const std::uint64_t seed : {1U, 2U, 3U}) {
    const auto pm1 = make({}, seed);
    ASSERT_TRUE(pm1->start());
    ASSERT_TRUE(pm1->runUntil(PMState::Done));
    EXPECT_TRUE(pm1->pm.alarms().records().empty()) << seed;
  }
}

// Its 45 s purges make a whole wafer an hour, so this looks at the first two cycles.
TEST_F(FdcRun, ReferenceRecipeHasItsOwnGolden) {
  EXPECT_NE(golden("reference_ald").goldenTorr, golden().goldenTorr);
  const auto pm1 = make({}, 42, "reference_ald");
  ASSERT_TRUE(pm1->start());
  ASSERT_TRUE(pm1->runUntil(PMState::Ald));
  pm1->run(2 * 90'090 + 1'000);
  EXPECT_TRUE(pm1->pm.alarms().records().empty());
}

// Every alarm must name the valve the label names, and nothing before the fault.
TEST_F(FdcRun, StuckValveIsFoundAndNamed) {
  const auto good = make();
  ASSERT_TRUE(good->start());
  ASSERT_TRUE(good->runUntil(PMState::Ald));
  const std::int64_t aldMs = good->nowMs();

  for (const auto& [part, source, periodAfterStartMs] :
       {std::tuple{Part::Ald1, pmc::AldSource::Ald1, 0},
        {Part::Ald2, pmc::AldSource::Ald2, 0},
        {Part::Ald1, pmc::AldSource::Ald1, 900},
        {Part::Ald2, pmc::AldSource::Ald2, 900}}) {
    // Between two pulses somewhere in the 11th cycle (1.7 s each).
    const std::int64_t faultMs = aldMs + 17'300 + periodAfterStartMs;
    const auto pm1 = make(app_test::oneFault(
        {.kind = FaultKind::ValveStuckClosed, .part = part, .startNs = faultMs * app_test::kMsNs}));
    ASSERT_TRUE(pm1->start());
    while (pm1->nowMs() < faultMs) pm1->tick();
    ASSERT_TRUE(pm1->pm.alarms().records().empty());

    ASSERT_TRUE(pm1->runUntil(PMState::Post));
    const std::vector<pmc::AlarmRecord>& records = pm1->pm.alarms().records();
    ASSERT_EQ(records.size(), 2U);
    EXPECT_EQ(records[0].code, Alarm::MissingPulseOnce);
    EXPECT_EQ(records[1].code, Alarm::MissingPulse);
    for (const pmc::AlarmRecord& r : records) EXPECT_EQ(r.detail.source, source);
    EXPECT_EQ(records[1].detail.cycle, records[0].detail.cycle + 1);
    EXPECT_EQ(pm1->pm.snapshot().result, pmc::WaferResult::Partial);
  }
}

// A slow valve still lets the gas in. It must not be taken for a stuck one.
TEST_F(FdcRun, SlowValveIsNotAMissingPulse) {
  const auto pm1 = make(
      app_test::oneFault({.kind = FaultKind::ValveSlow, .part = Part::Ald1, .strength = 40.0}));
  ASSERT_TRUE(pm1->start());
  ASSERT_TRUE(pm1->runUntil(PMState::Done));
  for (const pmc::AlarmRecord& r : pm1->pm.alarms().records()) {
    EXPECT_EQ(r.code, Alarm::PulseDeviation);
  }
  EXPECT_EQ(pm1->pm.snapshot().waferCycles, 40);
}

// The chamber comes from the leak check almost empty and fills up during the first SEASON cycle.
// That rise is no pulse: it must not warn, and it must not make a stuck valve look repaired.
TEST_F(FdcRun, FillingTheChamberInSeasonIsNotAPulse) {
  const auto seasonOf = [this](plant::FaultInjector faults) {
    auto pm1 = make(std::move(faults));
    pm1->run(app_test::kWarmUpMs);
    EXPECT_TRUE(pm1->pm.handle(pmc::Cmd::Disable).accepted);
    EXPECT_TRUE(pm1->pm.handle(pmc::Cmd::StartPm).accepted);
    EXPECT_TRUE(pm1->runUntil(PMState::Season));
    return pm1;
  };
  const auto good = seasonOf({});
  ASSERT_TRUE(good->runUntil(PMState::Monitor));
  EXPECT_TRUE(good->pm.alarms().records().empty());

  // The filling takes the whole first cycle (0.84 Torr at its H2O pulse, 1.00 Torr at its end), so
  // the pulses of the second and the third are the first two that can be seen missing.
  for (const Part part : {Part::Ald1, Part::Ald2}) {
    const auto stuck =
        seasonOf(app_test::oneFault({.kind = FaultKind::ValveStuckClosed, .part = part}));
    ASSERT_TRUE(stuck->runUntil(PMState::Disabled));
    const std::vector<pmc::AlarmRecord>& records = stuck->pm.alarms().records();
    ASSERT_EQ(records.size(), 2U);
    EXPECT_EQ(records[0].code, Alarm::MissingPulseOnce);
    EXPECT_EQ(records[0].detail.cycle, 2);
    EXPECT_EQ(records[1].code, Alarm::MissingPulse);
    EXPECT_EQ(records[1].detail.cycle, 3);
  }
}
