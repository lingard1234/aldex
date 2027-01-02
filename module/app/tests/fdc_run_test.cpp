// Pulse detection with real pressure curves: PMC, driver and Soft PLC around ChamberModel, graded
// with the labels of the fault injector. VirtualPlant still has a fixed pressure; once it contains
// ChamberModel this file can use VirtualField.
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/plant/ChamberModel.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/SoftPlc.hpp"
#include "aldex/pmc/PMCController.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/TagService.hpp"

using namespace aldex;
using plant::FaultKind;
using plant::Part;
using pmc::Alarm;
using pmc::PMState;

namespace {

constexpr std::int64_t kMsNs = 1'000'000;

class Chamber {
public:
  Chamber(const common::IoMap& map, std::uint64_t seed, const pmc::FdcParams& fdc)
      : model_(plant::loadChamberParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML), seed),
        plc_(map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML)),
        driver_(plc_.memory()),
        tags_(map, driver_),
        pm("PM1", tags_) {
    EXPECT_TRUE(pm.loadRecipe(pmc::convertRecipe({}).recipe, fdc));
    EXPECT_EQ(driver_.connect(), common::PlcStatus::Ok);
  }

  // The flows and the throttle position the prototype uses in each state (spec 2.1).
  [[nodiscard]] plant::ChamberInputs inputs() const {
    const PMState s = pm.snapshot().state;
    const bool process =
        s == PMState::Heat || s == PMState::Stab || s == PMState::Ald || s == PMState::Post;
    const double sccm = process ? 200.0 : (s == PMState::Pump ? 0.0 : 25.0);
    return {.mfcSetSccm = {sccm, sccm},
            .purgeOpen = {true, true},
            .aldOpen = plc_.outputs().aldOpen,
            .throttlePct = process ? 38.0 : 100.0,
            .pumpOn = true};
  }

  void tick() {
    for (int scan = 0; scan < 10; ++scan) {
      for (int step = 0; step < 10; ++step, timeNs += kMsNs / 10) {
        model_.step(inputs(), faults.at(plant::Module::Pm1, timeNs).chamber);
      }
      plc_.readInputs({.heaterC = 300.0,
                       .chamberTorr = model_.pressureTorr(),
                       .aldClosed = {!model_.aldValve(0).isOpen(), !model_.aldValve(1).isOpen()}});
      plc_.execute();
    }
    EXPECT_EQ(tags_.poll(), common::PlcStatus::Ok);
    pm.tick(10);
  }

  bool runUntil(PMState state, int maxMs = 200'000) {
    for (int ms = 0; ms <= maxMs; ms += 10) {
      if (pm.snapshot().state == state) return true;
      tick();
    }
    return false;
  }
  // From RUN to the first tick in ALD.
  bool runToAld() {
    pm.setWaferInside(true);
    tick();
    return pm.handle(pmc::Cmd::Run).accepted && runUntil(PMState::Ald);
  }

  std::int64_t timeNs = 0;
  plant::FaultInjector faults;

private:
  plant::ChamberModel model_;
  plc::SoftPlc plc_;
  common::SimDriver driver_;
  pmc::TagService tags_;

public:
  pmc::PMCController pm;  // last: it uses the tags
};

class FdcRun : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok());
  }
  // The golden is what a good wafer of the same chamber shows (spec 8).
  [[nodiscard]] pmc::FdcParams golden(std::uint64_t seed) const {
    const auto good = std::make_unique<Chamber>(io_.map, seed, pmc::FdcParams{});
    EXPECT_TRUE(good->runToAld());
    EXPECT_TRUE(good->runUntil(PMState::Done));
    const pmc::WaferFdc& wafer = good->pm.waferFdc();
    return {.goldenTorr = {wafer.dp[0].meanTorr, wafer.dp[1].meanTorr}};
  }
  common::IoMapResult io_;
};

}  // namespace

TEST_F(FdcRun, GoodWaferGivesNoWarning) {
  const pmc::FdcParams fdc = golden(1);
  // The prototype's peaks, which the flows of pm_v1.yaml were calculated from.
  EXPECT_NEAR(fdc.goldenTorr[0], 0.314, 0.314 * 0.15);
  EXPECT_NEAR(fdc.goldenTorr[1], 0.261, 0.261 * 0.15);
  const auto chamber = std::make_unique<Chamber>(io_.map, 1, fdc);
  ASSERT_TRUE(chamber->runToAld());
  ASSERT_TRUE(chamber->runUntil(PMState::Done));
  EXPECT_TRUE(chamber->pm.alarms().records().empty());
  EXPECT_EQ(chamber->pm.snapshot().result, pmc::WaferResult::Complete);
  EXPECT_EQ(chamber->pm.waferFdc().dp[0].count, 40);
  EXPECT_EQ(chamber->pm.waferFdc().dp[1].count, 40);
}

// Every alarm must name the valve the label names, and nothing before the fault.
TEST_F(FdcRun, StuckValveIsFoundAndNamed) {
  const pmc::FdcParams fdc = golden(1);
  for (const auto& [part, source, periodAfterStartMs] :
       {std::tuple{Part::Ald1, pmc::AldSource::Ald1, 0},
        {Part::Ald2, pmc::AldSource::Ald2, 0},
        {Part::Ald1, pmc::AldSource::Ald1, 900},
        {Part::Ald2, pmc::AldSource::Ald2, 900}}) {
    const auto chamber = std::make_unique<Chamber>(io_.map, 1, fdc);
    ASSERT_TRUE(chamber->runToAld());
    // Between two pulses somewhere in the 11th cycle.
    for (int ms = 0; ms < 10 * 1700 + 300 + periodAfterStartMs; ms += 10) chamber->tick();
    ASSERT_TRUE(chamber->pm.alarms().records().empty());
    ASSERT_EQ(chamber->faults.inject({.kind = FaultKind::ValveStuckClosed, .part = part},
                                     chamber->timeNs),
              plant::FaultError::None);
    const plant::FaultLabel label = chamber->faults.labels().front();

    ASSERT_TRUE(chamber->runUntil(PMState::Post));
    const std::vector<pmc::AlarmRecord>& records = chamber->pm.alarms().records();
    ASSERT_EQ(records.size(), 2U);
    EXPECT_EQ(records[0].code, Alarm::MissingPulseOnce);
    EXPECT_EQ(records[1].code, Alarm::MissingPulse);
    for (const pmc::AlarmRecord& r : records) EXPECT_EQ(r.detail.source, source);
    EXPECT_EQ(records[1].detail.cycle, records[0].detail.cycle + 1);
    EXPECT_EQ(chamber->pm.snapshot().result, pmc::WaferResult::Partial);
    // Two cycles until the valve has failed twice, then the purge after the second time.
    const std::int64_t detectedMs = records[1].raisedAtMs - label.startNs / kMsNs;
    EXPECT_GT(detectedMs, 1'700);
    EXPECT_LE(detectedMs, 2 * 1'700 + 1'050 + 20);
    RecordProperty("detected_ms_" + std::to_string(static_cast<int>(part)) + "_" +
                       std::to_string(periodAfterStartMs),
                   static_cast<int>(detectedMs));
  }
}

// A slow valve still lets the gas in. It must not be taken for a stuck one.
TEST_F(FdcRun, SlowValveIsNotAMissingPulse) {
  const pmc::FdcParams fdc = golden(1);
  const auto chamber = std::make_unique<Chamber>(io_.map, 1, fdc);
  ASSERT_EQ(chamber->faults.inject(
                {.kind = FaultKind::ValveSlow, .part = Part::Ald1, .strength = 40.0}, 0),
            plant::FaultError::None);
  ASSERT_TRUE(chamber->runToAld());
  ASSERT_TRUE(chamber->runUntil(PMState::Done));
  for (const pmc::AlarmRecord& r : chamber->pm.alarms().records()) {
    EXPECT_EQ(r.code, Alarm::PulseDeviation);
  }
  EXPECT_EQ(chamber->pm.snapshot().waferCycles, 40);
}
