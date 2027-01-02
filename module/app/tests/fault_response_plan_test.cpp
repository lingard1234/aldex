// E17: time from a fault to the safe state, over the whole Module (plant, PLC, PMC).
// The bounds come from the spec. docs/test-plan.md lists the source of each one.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <fstream>

#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/VirtualField.hpp"
#include "aldex/testing/Planned.hpp"

using namespace aldex;

TEST(E17, TemperatureSpikeTurnsTheHeaterOffWithinOneScan) {
  // PLC-03: a reading of 450 C or more, or a broken sensor, forces the heater output off.
  std::ifstream csv(ALDEX_IO_MAP_CSV);
  const common::IoMapResult io = common::loadIoMap(csv);
  ASSERT_TRUE(io.ok());
  constexpr std::int64_t kScanNs = 1'000'000;
  const plant::FaultRequest spike{.kind = plant::FaultKind::SensorOffset, .strength = 200.0};
  const plant::FaultRequest broken{.kind = plant::FaultKind::SensorOpen};
  for (plant::FaultRequest request : {spike, broken}) {
    std::int64_t slowestNs = 0;
    std::int64_t fastestNs = 2 * kScanNs;
    // At every plant step between two scans.
    for (std::int64_t offsetNs = 0; offsetNs < kScanNs; offsetNs += 100'000) {
      const std::int64_t faultNs = 50 * kScanNs + offsetNs;
      request.startNs = faultNs;
      plant::FaultInjector faults;
      ASSERT_EQ(faults.inject(request, 0), plant::FaultError::None);
      plc::VirtualField field(io.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML), faults);
      ASSERT_TRUE(common::storeTag(field.plc().memory(), io.map.at("PM1.Heater.TempSV"), 300.0));
      while (field.nowNs() <= faultNs - kScanNs) field.scan();
      ASSERT_TRUE(field.plc().outputs().heaterOn);
      while (field.plc().outputs().heaterOn && field.nowNs() < 2 * faultNs) field.scan();
      slowestNs = std::max(slowestNs, field.nowNs() - faultNs);
      fastestNs = std::min(fastestNs, field.nowNs() - faultNs);
    }
    EXPECT_EQ(slowestNs, kScanNs) << toString(request.kind);
    EXPECT_EQ(fastestNs, 100'000) << toString(request.kind);
  }
}
TEST(E17, StuckAldValveAbortsAtTheSecondMissedPulse) {
  ALDEX_PLANNED("W4", "PMC 4.3: FDC-MP-01 on the second cycle, ALD valves closed, state POST");
}
TEST(E17, SlowPumpHoldsAfterTwentySeconds) {
  ALDEX_PLANNED("W4", "PMC 2.1: PM-PD-01, HOLD with the gate blocked");
}
TEST(E17, PressureAboveTmDisablesAnIdlePmAfterFifteenSeconds) {
  ALDEX_PLANNED("W4", "PMC 2.1: PM-GI-01, DISABLED");
}
TEST(E17, OutOfOrderCommandChangesNoOutput) {
  ALDEX_PLANNED("W4", "PMC 2.3: refused with its reason, state and PLC outputs unchanged");
}
TEST(E17, LostCtcFinishesTheWaferAndStartsNoNewOne) {
  ALDEX_PLANNED("W5", "proposed, not in the spec: no RUN is accepted until the CTC is back");
}
