// Fault scenarios (PLT-06 [2], [4]) and the faults the plant of the Module can show.
#include "aldex/plant/FaultScenario.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "aldex/plant/VirtualPlant.hpp"

namespace {

using namespace aldex::plant;

constexpr std::int64_t kMs = 1'000'000;

FaultScenario parse(const std::string& yaml) {
  const std::filesystem::path file = std::filesystem::path(::testing::TempDir()) /
                                     ("aldex_scenario_" + std::to_string(::getpid()) + ".yaml");
  std::ofstream(file) << yaml;
  try {
    FaultScenario scenario = loadFaultScenario(file);
    std::filesystem::remove(file);
    return scenario;
  } catch (...) {
    std::filesystem::remove(file);
    throw;
  }
}

// Why the scenario was refused, or an empty string if a run could start with it.
std::string errorOf(const std::string& yaml) {
  try {
    (void)makeFaults(parse(yaml), 1);
    return "";
  } catch (const std::runtime_error& e) {
    return e.what();
  }
}

std::string labelsOf(const FaultInjector& faults) {
  std::ostringstream out;
  faults.writeLabels(out, {}, 1'000'000 * kMs);
  return out.str();
}

VirtualPlant plantWith(const FaultRequest& request) {
  FaultInjector faults;
  EXPECT_EQ(faults.inject(request, 0), FaultError::None);
  return VirtualPlant(std::move(faults));
}

void run(VirtualPlant& plant, int ms) {
  for (int i = 0; i < ms * 10; ++i) plant.step();
}

}  // namespace

TEST(PLT06, ScenarioFileListsTheFaults) {
  const FaultScenario scenario = parse(
      "faults:\n"
      "  - {kind: SENSOR_OFFSET, module: PM1, start_ms: 5, duration_ms: 10, strength: -2.5}\n"
      "  - {kind: VALVE_STUCK_CLOSED, module: PM1, part: ALD2}\n");
  EXPECT_FALSE(scenario.random.has_value());
  const FaultInjector faults = makeFaults(scenario, 1);
  ASSERT_EQ(faults.labels().size(), 2U);
  EXPECT_EQ(labelsOf(faults),
            "time_mode=virtual speed=1x seed=0\n"
            "kind,module,part,start_ns,end_ns,strength\n"
            "SENSOR_OFFSET,PM1,,5000000,15000000,-2.5\n"
            "VALVE_STUCK_CLOSED,PM1,ALD2,0,1000000000000,0\n");

  // The same words on the command line.
  const FaultRequest one = parseFault("{kind: VALVE_STUCK_OPEN, module: PM1, part: ALD1}");
  EXPECT_EQ(one.kind, FaultKind::ValveStuckOpen);
  EXPECT_EQ(one.part, Part::Ald1);
  EXPECT_FALSE(one.startNs.has_value());
}

TEST(PLT06, ExampleScenarioIsValid) {
  const FaultScenario scenario = loadFaultScenario(ALDEX_FAULT_SCENARIO_YAML);
  EXPECT_EQ(scenario.faults.size(), 2U);
  EXPECT_TRUE(scenario.random.has_value());
  EXPECT_GE(makeFaults(scenario, 42).labels().size(), 2U);
}

TEST(PLT06, BadScenarioIsRefusedWithItsReason) {
  const std::array<std::pair<const char*, const char*>, 18> cases{{
      {"", "must be a map"},
      {"{}", "faults or random"},
      {"{fault: []}", "fault is not a known key"},
      {"{faults: 3}", "faults must be a list"},
      {"{faults: [3]}", "faults[0] must be a map"},
      {"{faults: [{module: PM1}]}", "faults[0].kind is missing"},
      {"{faults: [{kind: FIRE, module: PM1}]}", "faults[0].kind"},
      {"{faults: [{kind: SENSOR_OPEN}]}", "faults[0].module is missing"},
      {"{faults: [{kind: SENSOR_OPEN, module: PM9}]}", "faults[0].module"},
      {"{faults: [{kind: VALVE_STUCK_OPEN, module: PM1, part: DOOR}]}", "faults[0].part"},
      // A typo must not turn a short fault into an endless one.
      {"{faults: [{kind: SENSOR_OPEN, module: PM1, duration: 5}]}",
       "faults[0].duration is not a known key"},
      {"{faults: [{kind: SENSOR_OPEN, module: PM1, start_ms: 1, start_ms: 2}]}",
       "faults[0].start_ms is there twice"},
      {"{faults: [{kind: SENSOR_OPEN, module: PM1, start_ms: soon}]}", "faults[0].start_ms"},
      {"{faults: [{kind: SENSOR_OPEN, module: PM1, start_ms: 9223372036855}]}",
       "faults[0].start_ms"},
      {"{faults: [{kind: SENSOR_OFFSET, module: PM1, strength: .nan}]}", "faults[0].strength"},
      {"{faults: [{kind: SENSOR_OFFSET, module: PM1}]}", "SENSOR_OFFSET PM1: BAD_STRENGTH"},
      {"{faults: [{kind: VALVE_STUCK_OPEN, module: PM1, part: ALD1}, "
       "{kind: VALVE_STUCK_CLOSED, module: PM1, part: ALD1}]}",
       "VALVE_STUCK_CLOSED PM1 ALD1: CONFLICT"},
      {"{random: {window_ms: 0}}", "random.window_ms"},
  }};
  for (const auto& [yaml, reason] : cases) {
    EXPECT_NE(errorOf(yaml).find(reason), std::string::npos) << yaml << " -> " << errorOf(yaml);
  }
  EXPECT_THROW((void)loadFaultScenario("no-such-file.yaml"), std::runtime_error);
  EXPECT_THROW((void)parseFault("{kind: "), std::runtime_error);
}

// The label would say that something broke while no signal can show it.
TEST(PLT06, FaultThePlantCannotShowIsRefused) {
  for (const char* fault :
       {"kind: HEATER_WORN, module: PM1, strength: 0.3", "kind: LEAK, module: PM1, strength: 5",
        "kind: VALVE_SLOW, module: PM1, part: ALD1, strength: 5",
        "kind: VALVE_STUCK_OPEN, module: PM1, part: PURGE_A",
        "kind: MFC_BLOCKED, module: PM1, part: MFC_A, strength: 1", "kind: PUMP_STOP, module: PM1",
        "kind: SENSOR_OPEN, module: PM2"}) {
    EXPECT_NE(errorOf("{faults: [{" + std::string(fault) + "}]}").find("not simulated yet"),
              std::string::npos)
        << fault;
  }
}

TEST(PLT06, RobotTimeoutIsAcceptedForBothRobots) {
  for (const char* module : {"EFEM", "VTM"}) {
    EXPECT_EQ(errorOf("{faults: [{kind: ROBOT_TIMEOUT, module: " + std::string(module) + "}]}"),
              "");
  }
}

// A broken sensor keeps its last reading, so nothing that only moves the reading shows up.
TEST(PLT06, FaultHiddenByABrokenSensorIsRefused) {
  const auto refused = [](const std::string& broken, const std::string& other) {
    const std::string first = "{kind: SENSOR_OPEN, module: PM1, " + broken + "}";
    const std::string error = errorOf("{faults: [" + first + ", {module: PM1, " + other + "}]}");
    EXPECT_EQ(error, errorOf("{faults: [{module: PM1, " + other + "}, " + first + "]}"));
    EXPECT_TRUE(error.empty() || error.find("hidden by SENSOR_OPEN") != std::string::npos) << error;
    return !error.empty();
  };
  const std::string tenToTwenty = "start_ms: 10, duration_ms: 10";
  for (const std::string kind : {"kind: HEATER_OPEN, ", "kind: SENSOR_OFFSET, strength: 3, "}) {
    EXPECT_TRUE(refused(tenToTwenty, kind + tenToTwenty));
    EXPECT_FALSE(refused(tenToTwenty, kind + "start_ms: 9, duration_ms: 11"));
    EXPECT_FALSE(refused(tenToTwenty, kind + "start_ms: 10, duration_ms: 11"));
    EXPECT_TRUE(refused("start_ms: 10", kind + "start_ms: 10"));
    EXPECT_FALSE(refused("start_ms: 10", kind + "start_ms: 9"));
  }
  // Two breaks in a row hide as much as one.
  EXPECT_NE(errorOf("{faults: [{kind: SENSOR_OPEN, module: PM1, duration_ms: 10}, "
                    "{kind: SENSOR_OPEN, module: PM1, start_ms: 10, duration_ms: 10}, "
                    "{kind: HEATER_OPEN, module: PM1, start_ms: 5, duration_ms: 10}]}")
                .find("hidden"),
            std::string::npos);
  // The valves have switches of their own.
  EXPECT_FALSE(refused("start_ms: 0", "kind: VALVE_STUCK_OPEN, part: ALD1, start_ms: 5"));
}

TEST(PLT06, RandomFaultsNeverHideEachOther) {
  for (std::uint64_t seed = 0; seed < 400; ++seed) {
    const FaultInjector faults =
        makeFaults({.faults = {}, .random = RandomFaults{.windowMs = 1000}}, seed);
    for (const FaultLabel& broken : faults.labels()) {
      if (broken.kind != FaultKind::SensorOpen) continue;
      for (const FaultLabel& other : faults.labels()) {
        if (other.kind != FaultKind::HeaterOpen && other.kind != FaultKind::SensorOffset) continue;
        EXPECT_LT(other.startNs, broken.startNs) << seed;
      }
    }
  }
}

TEST(PLT06, UnusableRandomWindowIsRefused) {
  for (const std::int64_t windowMs : {std::int64_t{0}, std::int64_t{-1}, INT64_MAX}) {
    EXPECT_THROW((void)makeFaults({.faults = {}, .random = RandomFaults{.windowMs = windowMs}}, 42),
                 std::runtime_error);
  }
}

TEST(PLT06, SameSeedGivesTheSameRandomFaults) {
  const FaultScenario scenario{.faults = {}, .random = RandomFaults{.windowMs = 1000}};
  std::array<int, 4> runsWith{};
  std::set<std::pair<FaultKind, Part>> seen;
  std::set<std::string> logs;
  for (std::uint64_t seed = 0; seed < 400; ++seed) {
    const FaultInjector faults = makeFaults(scenario, seed);
    EXPECT_EQ(labelsOf(faults), labelsOf(makeFaults(scenario, seed))) << seed;
    logs.insert(labelsOf(faults));
    ASSERT_LE(faults.labels().size(), 3U);
    ++runsWith.at(faults.labels().size());
    for (const FaultLabel& label : faults.labels()) {
      EXPECT_GE(label.startNs, 0);
      EXPECT_LT(label.startNs, 1000 * kMs);
      seen.emplace(label.kind, label.part);
    }
  }
  // 100 runs of each count on average.
  EXPECT_GT(*std::ranges::min_element(runsWith), 50);
  EXPECT_EQ(seen.size(), VirtualPlant::kVisibleFaults.size());
  EXPECT_GT(logs.size(), 250U);
}

TEST(PLT06, RandomFaultsLeaveTheWrittenOnesAlone) {
  const FaultScenario scenario{.faults = {{.kind = FaultKind::ValveStuckOpen, .part = Part::Ald1},
                                          {.kind = FaultKind::SensorOffset, .strength = 3.0}},
                               .random = RandomFaults{.windowMs = 1000}};
  std::size_t most = 0;
  for (std::uint64_t seed = 0; seed < 200; ++seed) {
    const FaultInjector faults = makeFaults(scenario, seed);
    ASSERT_GE(faults.labels().size(), 2U);
    EXPECT_EQ(faults.labels()[1].strength, 3.0);
    EXPECT_FALSE(faults.at(Module::Pm1, 2000 * kMs).chamber.ald[0].stuckClosed);
    most = std::max(most, faults.labels().size());
  }
  EXPECT_EQ(most, 5U);  // a collision is replaced, not lost
}

TEST(PLT06, PlantShowsHeaterAndSensorFaults) {
  const PlantInputs hot{.heaterSetC = 300.0, .heaterOn = true};
  const auto at = [&](const FaultRequest& request) {
    VirtualPlant plant = plantWith(request);
    plant.write(hot);
    run(plant, 2);
    EXPECT_EQ(plant.read().heaterC, 300.0);
    EXPECT_FALSE(plant.read().heaterSensorBreak);
    plant.step();  // the first step of the fault
    return plant;
  };
  EXPECT_EQ(at({.kind = FaultKind::HeaterOpen, .startNs = 2 * kMs}).read().heaterC, 25.0);
  EXPECT_EQ(
      at({.kind = FaultKind::SensorOffset, .startNs = 2 * kMs, .strength = 8.0}).read().heaterC,
      308.0);

  VirtualPlant open = at({.kind = FaultKind::SensorOpen, .startNs = 2 * kMs, .durationNs = kMs});
  EXPECT_TRUE(open.read().heaterSensorBreak);
  open.write({});
  open.step();
  EXPECT_EQ(open.read().heaterC, 300.0);  // stays at the last value
  run(open, 1);                           // repaired
  EXPECT_FALSE(open.read().heaterSensorBreak);
  EXPECT_EQ(open.read().heaterC, 25.0);
}

TEST(PLT06, PlantShowsStuckAldValves) {
  const PlantInputs pulse{.aldOpen = {true, true}};
  VirtualPlant closed = plantWith({.kind = FaultKind::ValveStuckClosed, .part = Part::Ald1});
  closed.write(pulse);
  run(closed, 1);
  EXPECT_EQ(closed.read().aldClosed, (std::array{true, false}));

  VirtualPlant open = plantWith({.kind = FaultKind::ValveStuckOpen, .part = Part::Ald2});
  run(open, 1);
  EXPECT_EQ(open.read().aldClosed, (std::array{true, true}));  // does not open by itself
  open.write(pulse);
  run(open, 1);
  open.write({});
  run(open, 1);
  EXPECT_EQ(open.read().aldClosed, (std::array{true, false}));
}
