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
constexpr int kDeadTimeMs = 2000;  // pm_v1.yaml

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
    (void)makeFaults(parse(yaml), 1, kDeadTimeMs);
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

VirtualPlant plantWith(FaultInjector faults) {
  return {loadPlantParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML), 42, std::move(faults)};
}

VirtualPlant plantWith(const FaultRequest& request) {
  FaultInjector faults;
  EXPECT_EQ(faults.inject(request, 0), FaultError::None);
  return plantWith(std::move(faults));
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
  const FaultInjector faults = makeFaults(scenario, 1, kDeadTimeMs);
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
  EXPECT_GE(makeFaults(scenario, 42, kDeadTimeMs).labels().size(), 2U);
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
       {"kind: VALVE_STUCK_OPEN, module: PM1, part: PURGE_A",
        "kind: VALVE_SLOW, module: PM1, part: PURGE_B, strength: 5",
        "kind: SENSOR_OPEN, module: PM2", "kind: LEAK, module: PM3, strength: 5"}) {
    EXPECT_NE(errorOf("{faults: [{" + std::string(fault) + "}]}").find("is not simulated"),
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

// Whether the second fault is refused because the first one hides it, whichever is written first.
bool hidden(const std::string& hider, const std::string& fault) {
  const std::string a = "{module: PM1, " + hider + "}";
  const std::string b = "{module: PM1, " + fault + "}";
  const std::string error = errorOf("{faults: [" + a + ", " + b + "]}");
  EXPECT_EQ(error, errorOf("{faults: [" + b + ", " + a + "]}"));
  EXPECT_TRUE(error.empty() || error.find("is hidden by") != std::string::npos) << error;
  return !error.empty();
}

// A broken sensor keeps its last reading, so an offset that it covers never shows up.
TEST(PLT06, OffsetHiddenByABrokenSensorIsRefused) {
  const std::string offset = "kind: SENSOR_OFFSET, strength: 3, ";
  const std::string broken = "kind: SENSOR_OPEN, start_ms: 10, duration_ms: 10";
  EXPECT_TRUE(hidden(broken, offset + "start_ms: 10, duration_ms: 10"));
  EXPECT_FALSE(hidden(broken, offset + "start_ms: 9, duration_ms: 11"));
  EXPECT_FALSE(hidden(broken, offset + "start_ms: 10, duration_ms: 11"));
  EXPECT_TRUE(hidden("kind: SENSOR_OPEN, start_ms: 10", offset + "start_ms: 10"));
  EXPECT_FALSE(hidden("kind: SENSOR_OPEN, start_ms: 10", offset + "start_ms: 9"));
  // Two breaks in a row hide as much as one.
  EXPECT_NE(errorOf("{faults: [{kind: SENSOR_OPEN, module: PM1, duration_ms: 10}, "
                    "{kind: SENSOR_OPEN, module: PM1, start_ms: 10, duration_ms: 10}, "
                    "{kind: SENSOR_OFFSET, module: PM1, start_ms: 5, duration_ms: 10, "
                    "strength: 3}]}")
                .find("hidden"),
            std::string::npos);
}

// A worn heater loses power at once, so the temperature falls until the sensor breaks.
TEST(PLT06, WornHeaterHiddenByABrokenSensorIsRefused) {
  const std::string worn = "kind: HEATER_WORN, strength: 0.3, ";
  const std::string broken = "kind: SENSOR_OPEN, start_ms: 5000";
  EXPECT_TRUE(hidden(broken, worn + "start_ms: 5000"));
  EXPECT_FALSE(hidden(broken, worn + "start_ms: 4999"));
  // Once the sensor is back, the reading shows the heat that was lost in the meantime.
  const std::string repaired = broken + ", duration_ms: 1000";
  EXPECT_FALSE(hidden(repaired, worn + "start_ms: 5000, duration_ms: 1000"));
  // The interlock turned the heater off from 5 s to 6 s: one dead time later no power arrives.
  EXPECT_TRUE(hidden(repaired, worn + "start_ms: 7000, duration_ms: 1000"));
  EXPECT_FALSE(hidden(repaired, worn + "start_ms: 6999, duration_ms: 1000"));
  EXPECT_FALSE(hidden(repaired, worn + "start_ms: 7000, duration_ms: 1001"));
}

// The heater wire has a signal of its own (HTR_OK), so neither the sensor nor a cold heater hides
// it.
TEST(PLT06, BrokenHeaterWireAlwaysShows) {
  const std::string open = "kind: HEATER_OPEN, start_ms: 5000";
  EXPECT_FALSE(hidden("kind: SENSOR_OPEN, start_ms: 5000", open));
  EXPECT_FALSE(
      hidden("kind: SENSOR_OPEN, start_ms: 3000, duration_ms: 1000", open + ", duration_ms: 1000"));
  EXPECT_EQ(errorOf("{faults: [{kind: HEATER_OPEN, module: PM1, duration_ms: 1}]}"), "");
}

// The interlock turns the heater off while the wire is broken. That reaches the heater one dead
// time (2 s) later, so there is no power to lose from 5 s to 6 s and from 7 s to 8 s.
TEST(PLT06, WornHeaterHiddenByABrokenWireIsRefused) {
  const std::string open = "kind: HEATER_OPEN, start_ms: 5000, duration_ms: 1000";
  const std::string worn = "kind: HEATER_WORN, strength: 0.3, ";
  EXPECT_TRUE(hidden(open, worn + "start_ms: 5000, duration_ms: 1000"));
  EXPECT_TRUE(hidden(open, worn + "start_ms: 7000, duration_ms: 1000"));
  EXPECT_FALSE(hidden(open, worn + "start_ms: 5000, duration_ms: 1001"));
  EXPECT_FALSE(hidden(open, worn + "start_ms: 6999, duration_ms: 1000"));
  EXPECT_FALSE(hidden(open, worn + "start_ms: 7000, duration_ms: 1001"));
  // Broken for longer than the dead time, the two meet.
  const std::string longer = "kind: HEATER_OPEN, start_ms: 5000, duration_ms: 3000";
  EXPECT_TRUE(hidden(longer, worn + "start_ms: 5000, duration_ms: 5000"));
  EXPECT_FALSE(hidden(longer, worn + "start_ms: 5000, duration_ms: 5001"));
}

// No power has reached the heater by then, so there is none to lose.
TEST(PLT06, WornHeaterOverBeforeTheFirstPowerIsRefused) {
  const auto refused = [](const std::string& fault) {
    return errorOf("{faults: [{module: PM1, " + fault + "}]}").find("before the heater gets") !=
           std::string::npos;
  };
  EXPECT_TRUE(refused("kind: HEATER_WORN, strength: 0.3, duration_ms: 2000"));
  EXPECT_FALSE(refused("kind: HEATER_WORN, strength: 0.3, duration_ms: 2001"));
  EXPECT_TRUE(refused("kind: HEATER_WORN, strength: 0.3, start_ms: 100, duration_ms: 1000"));
  EXPECT_FALSE(refused("kind: HEATER_WORN, strength: 0.3"));
  EXPECT_FALSE(refused("kind: SENSOR_OFFSET, strength: 3, duration_ms: 10"));
}

TEST(PLT06, FaultHiddenByAStrongerOneIsRefused) {
  const std::string worn = "kind: HEATER_WORN, strength: 0.3, start_ms: 5000";
  EXPECT_TRUE(hidden("kind: HEATER_OPEN, start_ms: 5000", worn));
  EXPECT_FALSE(hidden("kind: HEATER_OPEN, start_ms: 5001", worn));
  const std::string slow = "kind: VALVE_SLOW, part: ALD1, strength: 5, start_ms: 10";
  EXPECT_TRUE(hidden("kind: VALVE_STUCK_CLOSED, part: ALD1", slow));
  EXPECT_FALSE(hidden("kind: VALVE_STUCK_CLOSED, part: ALD2", slow));
  // The valves have switches of their own.
  EXPECT_FALSE(hidden("kind: SENSOR_OPEN", "kind: VALVE_STUCK_OPEN, part: ALD1, start_ms: 5"));
}

TEST(PLT06, RandomFaultsNeverHideEachOther) {
  int heaterBeforeSensor = 0;
  for (std::uint64_t seed = 0; seed < 2000; ++seed) {
    const FaultInjector faults =
        makeFaults({.faults = {}, .random = RandomFaults{.windowMs = 10'000}}, seed, kDeadTimeMs);
    for (const FaultLabel& broken : faults.labels()) {
      if (broken.kind != FaultKind::SensorOpen) continue;
      for (const FaultLabel& other : faults.labels()) {
        if (other.kind == FaultKind::SensorOffset) {
          EXPECT_LT(other.startNs, broken.startNs) << seed;
        }
        if (other.kind == FaultKind::HeaterWorn) {
          EXPECT_LT(other.startNs, broken.startNs) << seed;
          ++heaterBeforeSensor;
        }
      }
    }
  }
  EXPECT_GT(heaterBeforeSensor, 0);
}

// Whether these two show depends on the recipe, so a written pair is taken and a random one is not.
TEST(PLT06, RandomFaultsAvoidPairsThatMayNotShow) {
  const std::string slow = "kind: VALVE_SLOW, part: ALD1, strength: 5, start_ms: 10";
  const std::string leak = "kind: LEAK, strength: 500, start_ms: 10";
  EXPECT_FALSE(hidden("kind: VALVE_STUCK_OPEN, part: ALD1", slow));
  EXPECT_FALSE(hidden("kind: PUMP_STOP", leak));

  int leakFirst = 0;
  int slowFirst = 0;
  for (std::uint64_t seed = 0; seed < 4000; ++seed) {
    const FaultInjector faults =
        makeFaults({.faults = {}, .random = RandomFaults{.windowMs = 10'000}}, seed, kDeadTimeMs);
    for (const FaultLabel& first : faults.labels()) {
      for (const FaultLabel& other : faults.labels()) {
        if (first.kind == FaultKind::PumpStop && other.kind == FaultKind::Leak) {
          EXPECT_LT(other.startNs, first.startNs) << seed;
          ++leakFirst;
        }
        if (first.kind == FaultKind::ValveStuckOpen && other.kind == FaultKind::ValveSlow &&
            first.part == other.part) {
          EXPECT_LT(other.startNs, first.startNs) << seed;
          ++slowFirst;
        }
      }
    }
  }
  EXPECT_GT(leakFirst, 0);
  EXPECT_GT(slowFirst, 0);
}

TEST(PLT06, UnusableRandomWindowIsRefused) {
  for (const std::int64_t windowMs : {std::int64_t{0}, std::int64_t{-1}, INT64_MAX}) {
    EXPECT_THROW((void)makeFaults({.faults = {}, .random = RandomFaults{.windowMs = windowMs}}, 42,
                                  kDeadTimeMs),
                 std::runtime_error);
  }
}

TEST(PLT06, SameSeedGivesTheSameRandomFaults) {
  const FaultScenario scenario{.faults = {}, .random = RandomFaults{.windowMs = 1000}};
  std::array<int, 4> runsWith{};
  std::set<std::pair<FaultKind, Part>> seen;
  std::set<std::string> logs;
  for (std::uint64_t seed = 0; seed < 400; ++seed) {
    const FaultInjector faults = makeFaults(scenario, seed, kDeadTimeMs);
    EXPECT_EQ(labelsOf(faults), labelsOf(makeFaults(scenario, seed, kDeadTimeMs))) << seed;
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
    const FaultInjector faults = makeFaults(scenario, seed, kDeadTimeMs);
    ASSERT_GE(faults.labels().size(), 2U);
    EXPECT_EQ(faults.labels()[1].strength, 3.0);
    EXPECT_FALSE(faults.at(Module::Pm1, 2000 * kMs).chamber.ald[0].stuckClosed);
    most = std::max(most, faults.labels().size());
  }
  EXPECT_EQ(most, 5U);  // a collision is replaced, not lost
}

// The same plant with and without the fault, same seed: noise and delays are equal, so any
// difference is the fault.
TEST(PLT06, EveryVisibleFaultChangesASignal) {
  for (const FaultTarget& target : VirtualPlant::kVisibleFaults) {
    FaultRequest request{.kind = target.kind, .part = target.part};
    if (target.kind == FaultKind::HeaterWorn) request.strength = kWornHeaterLoss;
    if (target.kind == FaultKind::SensorOffset) request.strength = 0.1;
    if (target.kind == FaultKind::ValveSlow) request.strength = 1.0;
    if (target.kind == FaultKind::MfcBlocked) request.strength = 0.1;
    if (target.kind == FaultKind::Leak) request.strength = 100.0;
    VirtualPlant broken = plantWith(request);
    VirtualPlant healthy = plantWith(FaultInjector{});
    bool differs = false;
    for (int ms = 0; ms < 2'500 && !differs; ++ms) {
      const int inCycle = ms % 200;
      const PlantInputs in{.heaterDuty = 1.0,
                           .heaterOn = true,
                           .aldOpen = {inCycle < 50, inCycle >= 100 && inCycle < 150},
                           .purgeOpen = {true, true},
                           .mfcSetSccm = {200.0, 200.0},
                           .throttlePct = 38.0};
      broken.write(in);
      healthy.write(in);
      run(broken, 1);
      run(healthy, 1);
      const PlantOutputs& a = broken.read();
      const PlantOutputs& b = healthy.read();
      differs = a.heaterC != b.heaterC || a.heaterSensorBreak != b.heaterSensorBreak ||
                a.heaterOk != b.heaterOk || a.chamberTorr != b.chamberTorr ||
                a.aldClosed != b.aldClosed;
    }
    EXPECT_TRUE(differs) << toString(target.kind) << ' ' << toString(target.part);
  }
}

TEST(PLT06, PlantShowsSensorFaultsAtOnce) {
  VirtualPlant offset =
      plantWith({.kind = FaultKind::SensorOffset, .startNs = 2 * kMs, .strength = 8.0});
  run(offset, 2);
  EXPECT_NEAR(offset.read().heaterC, 25.0, 1.0);
  offset.step();  // the first step of the fault
  EXPECT_NEAR(offset.read().heaterC, 33.0, 1.0);

  VirtualPlant open =
      plantWith({.kind = FaultKind::SensorOpen, .startNs = 2 * kMs, .durationNs = kMs});
  run(open, 2);
  EXPECT_FALSE(open.read().heaterSensorBreak);
  const double last = open.read().heaterC;
  run(open, 1);
  EXPECT_TRUE(open.read().heaterSensorBreak);
  EXPECT_EQ(open.read().heaterC, last);  // stays at the last value
  open.step();                           // repaired
  EXPECT_FALSE(open.read().heaterSensorBreak);
  EXPECT_NE(open.read().heaterC, last);
}

TEST(PLT06, PlantShowsStuckAldValves) {
  const PlantInputs pulse{.aldOpen = {true, true}};
  VirtualPlant closed = plantWith({.kind = FaultKind::ValveStuckClosed, .part = Part::Ald1});
  closed.write(pulse);
  run(closed, 5);
  EXPECT_EQ(closed.read().aldClosed, (std::array{true, false}));

  VirtualPlant open = plantWith({.kind = FaultKind::ValveStuckOpen, .part = Part::Ald2});
  run(open, 5);
  EXPECT_EQ(open.read().aldClosed, (std::array{true, true}));  // does not open by itself
  open.write(pulse);
  run(open, 5);
  open.write({});
  run(open, 5);
  EXPECT_EQ(open.read().aldClosed, (std::array{true, false}));
}
