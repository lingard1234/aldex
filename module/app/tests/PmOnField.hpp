#pragma once
// PM1 on the whole virtual field (plant, Soft PLC, driver, PMC) in virtual time. ModuleApp wires
// the same parts, but it cannot be told that a wafer is inside until the TMC exists (W5).

#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/VirtualField.hpp"
#include "aldex/pmc/PMCController.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/TagService.hpp"

namespace aldex::app_test {

inline constexpr std::int64_t kMsNs = 1'000'000;
// From room temperature to a steady 300 C. An idle PM keeps its heater there.
inline constexpr int kWarmUpMs = 200'000;

inline common::IoMapResult loadTestIoMap() {
  std::ifstream csv(ALDEX_IO_MAP_CSV);
  return common::loadIoMap(csv);
}

inline plant::FaultInjector oneFault(const plant::FaultRequest& request) {
  plant::FaultInjector faults;
  EXPECT_EQ(faults.inject(request, 0), plant::FaultError::None);
  return faults;
}

class PmOnField {
public:
  // map must outlive this object.
  explicit PmOnField(const common::IoMap& map, plant::FaultInjector faults = {},
                     const pmc::FdcParams& fdc = {}, std::uint64_t seed = 42,
                     std::string_view recipe = "fast_simulation")
      : field(map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
              plant::VirtualPlant(plant::loadPlantParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML),
                                  seed, std::move(faults))),
        driver_(field.plc().memory()),
        tags(map, driver_),
        pm("PM1", tags) {
    EXPECT_EQ(driver_.connect(), common::PlcStatus::Ok);
    const pmc::RecipeResult converted =
        pmc::convertRecipe(pmc::loadProcessRecipe(ALDEX_TIMING_PROFILE_YAML, std::string(recipe)));
    EXPECT_TRUE(converted.ok());
    EXPECT_TRUE(pm.loadRecipe(converted.recipe, fdc));
  }

  void tick() {
    for (int scan = 0; scan < 10; ++scan) field.scan();
    EXPECT_EQ(tags.poll(), common::PlcStatus::Ok);
    pm.tick(10);
  }
  void run(int ms) {
    for (int t = 0; t < ms; t += 10) tick();
  }
  bool runUntil(pmc::PMState state, int maxMs = 200'000) {
    for (int ms = 0; ms <= maxMs; ms += 10) {
      if (pm.snapshot().state == state) return true;
      tick();
    }
    return false;
  }
  // Warm up, then RUN with a wafer inside.
  bool start() {
    run(kWarmUpMs);
    return startNext();
  }
  bool startNext() {
    pm.setWaferInside(true);
    return pm.handle(pmc::Cmd::Run).accepted;
  }
  [[nodiscard]] std::int64_t nowMs() const { return field.nowNs() / kMsNs; }

  plc::VirtualField field;

private:
  common::SimDriver driver_;

public:
  pmc::TagService tags;
  pmc::PMCController pm;
};

}  // namespace aldex::app_test
