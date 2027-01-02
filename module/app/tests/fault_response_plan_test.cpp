// E17: time from a fault to the safe state, over the whole Module (plant, PLC, PMC).
// The bounds come from the spec. docs/test-plan.md lists the source of each one.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <memory>
#include <numeric>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "PmOnField.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/VirtualField.hpp"
#include "aldex/testing/Planned.hpp"

using namespace aldex;
using app_test::kMsNs;
using app_test::oneFault;
using app_test::PmOnField;
using pmc::PMState;

namespace {

constexpr double kTmTorr = 0.10;

// Fault to safe state, in simulated ms. Printed for docs/experiments/E17.md.
class Times {
public:
  void add(std::int64_t ms) { ms_.push_back(ms); }
  void print(std::string_view name) {
    ASSERT_FALSE(ms_.empty());
    std::ranges::sort(ms_);
    const double mean =
        std::accumulate(ms_.begin(), ms_.end(), 0.0) / static_cast<double>(ms_.size());
    std::cout << "E17 " << name << ": n=" << ms_.size() << " min=" << ms_.front()
              << " mean=" << mean << " p95=" << rank(0.95) << " p99=" << rank(0.99)
              << " max=" << ms_.back() << " ms\n";
  }

private:
  [[nodiscard]] std::int64_t rank(double p) const {  // nearest rank
    return ms_.at(static_cast<std::size_t>(std::ceil(p * static_cast<double>(ms_.size()))) - 1);
  }
  std::vector<std::int64_t> ms_;
};

class E17Module : public ::testing::Test {
protected:
  void SetUp() override { ASSERT_TRUE(io_.ok()); }
  [[nodiscard]] std::unique_ptr<PmOnField> make(plant::FaultInjector faults = {}) const {
    return std::make_unique<PmOnField>(
        io_.map, std::move(faults),
        pmc::loadFdcParams(ALDEX_TIMING_PROFILE_YAML, "fast_simulation", "PM1"));
  }
  // When a wafer without a fault reaches the state. The same in every run.
  [[nodiscard]] std::int64_t timeOf(PMState state) const {
    const auto pm1 = make();
    EXPECT_TRUE(pm1->start());
    EXPECT_TRUE(pm1->runUntil(state));
    return pm1->nowMs();
  }

  common::IoMapResult io_ = app_test::loadTestIoMap();
};

}  // namespace

TEST(E17, TemperatureSpikeTurnsTheHeaterOffWithinOneScan) {
  // PLC-03: a reading of 450 C or more, a broken sensor or a broken heater forces the output off.
  std::ifstream csv(ALDEX_IO_MAP_CSV);
  const common::IoMapResult io = common::loadIoMap(csv);
  ASSERT_TRUE(io.ok());
  constexpr std::int64_t kScanNs = 1'000'000;
  const plant::PlantParams params =
      plant::loadPlantParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML);
  // The heater starts at 25 C, so this reads about 475 C.
  const plant::FaultRequest spike{.kind = plant::FaultKind::SensorOffset, .strength = 450.0};
  const plant::FaultRequest broken{.kind = plant::FaultKind::SensorOpen};
  const plant::FaultRequest wire{.kind = plant::FaultKind::HeaterOpen};
  for (plant::FaultRequest request : {spike, broken, wire}) {
    // At every plant step between two scans.
    for (std::int64_t offsetNs = 0; offsetNs < kScanNs; offsetNs += 100'000) {
      const std::int64_t faultNs = 50 * kScanNs + offsetNs;
      request.startNs = faultNs;
      plant::FaultInjector faults;
      ASSERT_EQ(faults.inject(request, 0), plant::FaultError::None);
      plc::VirtualField field(io.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
                              plant::VirtualPlant(params, 42, faults));
      ASSERT_TRUE(common::storeTag(field.plc().memory(), io.map.at("PM1.Heater.TempSV"), 300.0));
      while (field.nowNs() <= faultNs - kScanNs) field.scan();
      ASSERT_TRUE(field.plc().outputs().heaterOn);
      while (field.plc().outputs().heaterOn && field.nowNs() < 2 * faultNs) field.scan();
      // Off in the very next scan: 1 ms right after a scan, 0.1 ms right before one.
      EXPECT_EQ(field.nowNs() - faultNs, kScanNs - offsetNs) << toString(request.kind);
    }
  }
}
// The fault moves over a whole cycle in steps of 340 ms. The second missed pulse decides, so the
// bound counts from the moment the PLC opens the valve for it.
TEST_F(E17Module, StuckAldValveAbortsAtTheSecondMissedPulse) {
  constexpr std::int64_t kCycleMs = 1'700;
  constexpr std::array kPurgeMs{600, 1'000};
  const std::int64_t aldMs = timeOf(PMState::Ald);
  Times times;
  for (std::size_t valve = 0; valve < 2; ++valve) {
    const plant::Part part = valve == 0 ? plant::Part::Ald1 : plant::Part::Ald2;
    for (std::int64_t offsetMs = 0; offsetMs < kCycleMs; offsetMs += 340) {
      const std::int64_t faultMs = aldMs + 5 * kCycleMs + offsetMs;
      const auto pm1 = make(oneFault(
          {.kind = plant::FaultKind::ValveStuckClosed, .part = part, .startNs = faultMs * kMsNs}));
      ASSERT_TRUE(pm1->start());
      std::int64_t openedMs = 0;
      bool wasOpen = false;
      while (pm1->pm.snapshot().state != PMState::Post && pm1->nowMs() < faultMs + 10'000) {
        pm1->tick();
        const bool open = pm1->field.plc().outputs().aldOpen.at(valve);
        if (open && !wasOpen) openedMs = pm1->nowMs();
        wasOpen = open;
      }
      ASSERT_EQ(pm1->pm.snapshot().state, PMState::Post);
      const auto& records = pm1->pm.alarms().records();
      ASSERT_FALSE(records.empty());
      EXPECT_EQ(records.back().code, pmc::Alarm::MissingPulse);
      EXPECT_EQ(records.back().detail.source,
                valve == 0 ? pmc::AldSource::Ald1 : pmc::AldSource::Ald2);
      // 50 ms pulse and its purge, one tick each to see the start and the end.
      EXPECT_LE(pm1->nowMs() - openedMs, 50 + kPurgeMs.at(valve) + 20);
      times.add(pm1->nowMs() - faultMs);
      pm1->run(10);
      EXPECT_EQ(pm1->field.plc().outputs().aldOpen, (std::array{false, false}));
    }
  }
  times.print("stuck ALD valve");
}

// PM-TC-02 needs both HTR_OK = 0 and a heater below 295 C, so most of the time is the cooling.
TEST_F(E17Module, BrokenHeaterWireAbortsBelow295AndEndsDisabled) {
  const std::int64_t aldMs = timeOf(PMState::Ald);
  Times times;
  for (std::int64_t offsetMs = 0; offsetMs < 1'700; offsetMs += 171) {  // one cycle
    const std::int64_t faultMs = aldMs + 2'000 + offsetMs;
    const auto pm1 =
        make(oneFault({.kind = plant::FaultKind::HeaterOpen, .startNs = faultMs * kMsNs}));
    ASSERT_TRUE(pm1->start());
    double lastC = 300.0;
    while (pm1->pm.snapshot().state != PMState::Post && pm1->nowMs() < faultMs + 30'000) {
      lastC = pm1->pm.snapshot().heaterC;
      pm1->tick();
    }
    ASSERT_EQ(pm1->pm.snapshot().state, PMState::Post);
    times.add(pm1->nowMs() - faultMs);
    EXPECT_GE(lastC, 295.0);  // the very tick in which it fell below
    EXPECT_LT(pm1->pm.snapshot().heaterC, 295.0);
    EXPECT_FALSE(pm1->field.plc().outputs().heaterOn);
    const auto& records = pm1->pm.alarms().records();
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records[0].code, pmc::Alarm::HeaterDeviation);

    ASSERT_TRUE(pm1->runUntil(PMState::Done));
    EXPECT_EQ(pm1->pm.snapshot().result, pmc::WaferResult::Partial);
    pm1->pm.setWaferInside(false);
    pm1->run(10);
    EXPECT_EQ(pm1->pm.snapshot().state, PMState::Disabled);
    EXPECT_EQ(records.size(), 1U);
  }
  times.print("heater wire breaks in ALD");
}

// The pump stops while the last purge still flows, so the chamber cannot reach 0.05 Torr.
TEST_F(E17Module, SlowPumpHoldsAfterTwentySeconds) {
  const std::int64_t pumpMs = timeOf(PMState::Pump);
  Times times;
  for (int beforeMs = 10; beforeMs < 1'000; beforeMs += 220) {
    const std::int64_t faultMs = pumpMs - beforeMs;
    const auto pm1 =
        make(oneFault({.kind = plant::FaultKind::PumpStop, .startNs = faultMs * kMsNs}));
    ASSERT_TRUE(pm1->start());
    ASSERT_TRUE(pm1->runUntil(PMState::Pump));
    const std::int64_t startMs = pm1->nowMs();
    ASSERT_TRUE(pm1->runUntil(PMState::Hold));
    EXPECT_GE(pm1->nowMs() - startMs, 20'000);
    EXPECT_LE(pm1->nowMs() - startMs, 20'010);
    times.add(pm1->nowMs() - faultMs);
    ASSERT_EQ(pm1->pm.alarms().records().size(), 1U);
    EXPECT_EQ(pm1->pm.alarms().records()[0].code, pmc::Alarm::PumpDownTimeout);
    EXPECT_EQ(pm1->pm.snapshot().result, pmc::WaferResult::CompleteWithAlarm);

    // The gate stays shut: the PMC refuses, and so does the PLC when it is asked directly.
    EXPECT_FALSE(pm1->pm.handle(pmc::Cmd::GateReq).accepted);
    ASSERT_TRUE(pm1->tags.write("PM1.Gate.Open", 1.0));
    pm1->run(10);
    EXPECT_FALSE(pm1->field.plc().outputs().gateOpen);
  }
  times.print("pump stops before PUMP");
}

TEST_F(E17Module, PressureAboveTmDisablesAnIdlePmAfterFifteenSeconds) {
  Times times;
  for (int offsetMs = 0; offsetMs < 10; ++offsetMs) {
    const std::int64_t faultMs = 1'000 + offsetMs;
    const auto pm1 =
        make(oneFault({.kind = plant::FaultKind::PumpStop, .startNs = faultMs * kMsNs}));
    std::int64_t aboveMs = 0;
    while (pm1->pm.snapshot().state == PMState::Idle && pm1->nowMs() < 60'000) {
      pm1->tick();
      if (aboveMs == 0 && pm1->pm.snapshot().chamberTorr > kTmTorr) aboveMs = pm1->nowMs();
    }
    ASSERT_EQ(pm1->pm.snapshot().state, PMState::Disabled);
    ASSERT_GT(aboveMs, faultMs);
    // The first tick above the limit counts as its first 10 ms.
    EXPECT_EQ(pm1->nowMs() - aboveMs, 15'000 - 10);
    ASSERT_EQ(pm1->pm.alarms().records().size(), 1U);
    EXPECT_EQ(pm1->pm.alarms().records()[0].code, pmc::Alarm::GateInhibit);
    times.add(pm1->nowMs() - faultMs);
  }
  times.print("pump stops in IDLE");
}

// Two equal modules run one wafer. One of them also gets every command its state forbids (spec 2.3)
// at every tick, and must not differ in anything the plant sees.
TEST_F(E17Module, OutOfOrderCommandChangesNoOutput) {
  using pmc::Cmd;
  using pmc::Reason;
  const auto forbidden = [](PMState s) {
    std::vector<std::pair<Cmd, Reason>> list{{Cmd::Enable, Reason::NotIdle},
                                             {Cmd::StartPm, Reason::NotIdle},
                                             {Cmd::Approve, Reason::NotWaiting}};
    if (s != PMState::Idle) list.emplace_back(Cmd::Run, Reason::NotIdle);
    if (s != PMState::Heat && s != PMState::Stab && s != PMState::Ald) {
      list.emplace_back(Cmd::Abort, Reason::NotAbortable);
    }
    if (s != PMState::Idle && s != PMState::Done) list.emplace_back(Cmd::GateReq, Reason::NotIdle);
    return list;
  };
  const auto quiet = make();
  const auto pestered = make();
  ASSERT_TRUE(quiet->start());
  ASSERT_TRUE(pestered->start());
  std::set<PMState> seen;
  while (quiet->pm.snapshot().state != PMState::Done) {
    const PMState state = pestered->pm.snapshot().state;
    seen.insert(state);
    for (const auto& [cmd, reason] : forbidden(state)) {
      const pmc::CmdResult result = pestered->pm.handle(cmd);
      ASSERT_FALSE(result.accepted);
      ASSERT_EQ(result.reason, reason);
      ASSERT_EQ(pestered->pm.snapshot().state, state);
    }
    quiet->tick();
    pestered->tick();
    const plant::PlantInputs& a = quiet->field.plc().outputs();
    const plant::PlantInputs& b = pestered->field.plc().outputs();
    ASSERT_EQ(std::tie(a.heaterDuty, a.heaterOn, a.gateOpen, a.aldOpen, a.purgeOpen, a.mfcSetSccm,
                       a.throttlePct),
              std::tie(b.heaterDuty, b.heaterOn, b.gateOpen, b.aldOpen, b.purgeOpen, b.mfcSetSccm,
                       b.throttlePct));
  }
  EXPECT_EQ(pestered->pm.snapshot().state, PMState::Done);
  EXPECT_EQ(seen.size(), 5U);  // HEAT, STAB, ALD, POST, PUMP
}
TEST(E17, LostCtcFinishesTheWaferAndStartsNoNewOne) {
  ALDEX_PLANNED("W5", "proposed, not in the spec: no RUN is accepted until the CTC is back");
}
