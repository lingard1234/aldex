// PLT-04: virtual time, speed and the log header.
#include "aldex/plant/TimeMode.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/common/StepTable.hpp"
#include "aldex/common/StepTableWords.hpp"
#include "aldex/plant/ChamberModel.hpp"
#include "aldex/plant/HeaterModel.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/VirtualField.hpp"

using namespace aldex;
using plant::logHeader;
using plant::setUpTime;
using plant::TimeMode;
using plant::TimeSettings;

namespace {

constexpr std::int64_t kNsPerMs = 1'000'000;

class PLT04 : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok()) << io_.errors.front();
  }

  // A field that starts two cycles of a 50 ms pulse on each valve with its first scan.
  [[nodiscard]] std::unique_ptr<plc::VirtualField> makeField() const {
    common::StepTable table;
    table.steps[0] = {.valves = common::kValveAld1, .durationMs = 50};
    table.steps[1] = {.valves = common::kValvePurgeA, .durationMs = 100};
    table.steps[2] = {.valves = common::kValveAld2, .durationMs = 50};
    table.steps[3] = {.valves = common::kValvePurgeB, .durationMs = 100};
    table.stepCount = 4;
    table.cycles = 2;
    table.checksum = stepTableChecksum(table);

    auto field =
        std::make_unique<plc::VirtualField>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML));
    common::PlcMemory& memory = field->plc().memory();
    const auto start = static_cast<std::size_t>(io_.map.at("PM1.Pulse.Table").addr);
    std::ranges::copy(toWords(table), memory.words().subspan(start).begin());
    EXPECT_TRUE(common::storeTag(memory, io_.map.at("PM1.Heater.TempSV"), 300.0));
    EXPECT_TRUE(common::storeTag(memory, io_.map.at("PM1.Pulse.Start"), 1.0));
    return field;
  }

  // Everything one run leaves behind, as raw bits: the valve outputs of every scan, the PLC
  // registers at the end, and the noisy models driven by the real PLC outputs. The models are
  // stepped here because VirtualPlant still uses placeholders without any randomness.
  [[nodiscard]] std::vector<std::uint64_t> record(std::uint64_t seed) const {
    const auto field = makeField();
    plant::HeaterModel heater(plant::loadHeaterParams(ALDEX_PM_PARAMS_YAML)[0], seed);
    plant::ChamberModel chamber(
        plant::loadChamberParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML), seed);
    std::vector<std::uint64_t> bits;
    for (int scan = 0; scan < 700; ++scan) {
      field->scan();
      const plant::PlantInputs& out = field->plc().outputs();
      const plant::ChamberInputs gas{.mfcSetSccm = {200.0, 200.0},
                                     .purgeOpen = out.purgeOpen,
                                     .aldOpen = out.aldOpen,
                                     .throttlePct = 38.0,
                                     .pumpOn = true};
      for (int i = 0; i < plc::VirtualField::kStepsPerScan; ++i) {
        heater.step({.output = out.heaterOn ? 0.5 : 0.0}, {});
        chamber.step(gas);
      }
      bits.push_back(std::bit_cast<std::uint64_t>(heater.sensorC()));
      bits.push_back(std::bit_cast<std::uint64_t>(chamber.pressureTorr()));
      for (const std::size_t v : {0U, 1U}) {
        bits.push_back((out.aldOpen[v] ? 1U : 0U) | (out.purgeOpen[v] ? 2U : 0U));
      }
    }
    std::ranges::copy(field->plc().memory().words(), std::back_inserter(bits));
    return bits;
  }

  common::IoMapResult io_;
};

}  // namespace

// [1]
TEST_F(PLT04, SameSeedGivesBitIdenticalRun) {
  const auto first = record(42);
  EXPECT_TRUE(first == record(42));
  EXPECT_FALSE(first == record(43));  // otherwise the comparison above proves nothing
}

// [1] The plant counts its own steps, the 50 ms pulse counts the scans.
TEST_F(PLT04, TenPlantStepsPerPlcScan) {
  const auto field = makeField();
  EXPECT_EQ(field->nowNs(), 0);
  field->scan();
  EXPECT_EQ(field->nowNs(), kNsPerMs);

  int openScans = 0;
  for (int scan = 1; scan < 300; ++scan) {
    openScans += field->plc().outputs().aldOpen[0] ? 1 : 0;
    field->scan();
  }
  EXPECT_EQ(openScans, 50);
  EXPECT_EQ(field->nowNs(), 300 * kNsPerMs);
}

TEST_F(PLT04, SimulationTimeStopsAtItsLimit) {
  using plant::VirtualPlant;
  constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
  EXPECT_EQ(VirtualPlant::nextTimeNs(kMax - VirtualPlant::kStepNs - 1), kMax - 1);
  EXPECT_EQ(VirtualPlant::nextTimeNs(kMax - VirtualPlant::kStepNs), kMax);
  EXPECT_EQ(VirtualPlant::nextTimeNs(kMax - VirtualPlant::kStepNs + 1), kMax);
  EXPECT_EQ(VirtualPlant::nextTimeNs(kMax), kMax);
}

// [3]
TEST_F(PLT04, SpeedUpIsRejectedInRealtimeMode) {
  for (const int speed : {10, 100}) {
    const auto setup = setUpTime({.mode = TimeMode::Realtime, .speed = speed, .seed = 42});
    EXPECT_EQ(setup.settings.speed, 1);
    EXPECT_EQ(setup.settings.mode, TimeMode::Realtime);
    EXPECT_NE(setup.warning.find(std::to_string(speed) + "x"), std::string::npos) << setup.warning;
  }
  EXPECT_EQ(setUpTime({.mode = TimeMode::Realtime, .speed = 1, .seed = 42}).warning, "");
}

// Input: speed 1x, 10x or 100x.
TEST_F(PLT04, VirtualModeTakesTheThreeSpeeds) {
  for (const int speed : {1, 10, 100}) {
    const auto setup = setUpTime({.mode = TimeMode::Virtual, .speed = speed, .seed = 42});
    EXPECT_EQ(setup.settings.speed, speed);
    EXPECT_EQ(setup.warning, "");
  }
  for (const int speed : {-1, 0, 2, 1000}) {
    EXPECT_THROW((void)setUpTime({.mode = TimeMode::Virtual, .speed = speed, .seed = 42}),
                 std::invalid_argument)
        << speed;
  }
}

// [4]
TEST_F(PLT04, LogHeaderNamesModeSpeedAndSeed) {
  EXPECT_EQ(logHeader({.mode = TimeMode::Virtual, .speed = 10, .seed = 42}),
            "time_mode=virtual speed=10x seed=42");
  EXPECT_EQ(logHeader({.mode = TimeMode::Realtime, .speed = 1, .seed = 7}),
            "time_mode=realtime speed=1x seed=7");
}
