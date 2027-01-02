#include "aldex/app/Options.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using aldex::app::Options;
using aldex::app::parseOptions;

namespace {

std::string errorOf(const std::vector<const char*>& args) {
  try {
    (void)parseOptions(args);
    return "";
  } catch (const std::runtime_error& e) {
    return e.what();
  }
}

}  // namespace

// PLT-06 [2]
TEST(Options, FileAndCommandLineFaultsAreCombined) {
  EXPECT_EQ(parseOptions({}).config, "config/aldex.yml");
  const std::vector<const char*> args{"my.yml",
                                      "--fault",
                                      "{kind: HEATER_OPEN, module: PM1, start_ms: 7}",
                                      "--scenario",
                                      ALDEX_FAULT_SCENARIO_YAML,
                                      "--fault",
                                      "{kind: SENSOR_OPEN, module: PM1}",
                                      "--labels",
                                      "labels.csv"};
  const Options options = parseOptions(args);
  EXPECT_EQ(options.config, "my.yml");
  EXPECT_EQ(options.labels, "labels.csv");
  EXPECT_TRUE(options.faults.random.has_value());
  ASSERT_EQ(options.faults.faults.size(), 4U);
  EXPECT_EQ(options.faults.faults[2].kind, aldex::plant::FaultKind::HeaterOpen);
  EXPECT_EQ(options.faults.faults[3].kind, aldex::plant::FaultKind::SensorOpen);
}

TEST(Options, MistakesAreRefused) {
  EXPECT_NE(errorOf({"--speed", "3"}).find("--speed"), std::string::npos);
  EXPECT_NE(errorOf({"a.yml", "b.yml"}).find("b.yml"), std::string::npos);
  EXPECT_NE(errorOf({"--labels"}).find("--labels needs a value"), std::string::npos);
  EXPECT_NE(errorOf({"--labels", "--fault"}).find("--labels needs a value"), std::string::npos);
  EXPECT_NE(errorOf({"--labels", "a", "--labels", "b"}).find("twice"), std::string::npos);
  EXPECT_NE(errorOf({"--fault", "{kind: FIRE, module: PM1}"}).find("--fault"), std::string::npos);
  // Faults without an answer key.
  EXPECT_NE(errorOf({"--fault", "{kind: SENSOR_OPEN, module: PM1}"}).find("--labels"),
            std::string::npos);
  EXPECT_NE(errorOf({"--scenario", ALDEX_FAULT_SCENARIO_YAML}).find("--labels"), std::string::npos);
  // A healthy run may have an empty one.
  EXPECT_EQ(errorOf({"--labels", "labels.csv"}), "");
}

TEST(Options, LabelsNeverOverwriteAnInput) {
  namespace fs = std::filesystem;
  const fs::path dir =
      fs::path(::testing::TempDir()) / ("aldex_options_" + std::to_string(::getpid()));
  fs::create_directory(dir);
  const std::vector<fs::path> inputs{dir / "config.yml", dir / "scenario.yaml"};
  for (const fs::path& input : inputs) std::ofstream(input) << "x";
  fs::create_symlink(inputs[1], dir / "symlink");
  fs::create_hard_link(inputs[1], dir / "hardlink");
  std::ofstream(dir / "old.csv") << "x";

  using aldex::app::requireNotAnInput;
  for (const char* name : {"config.yml", "scenario.yaml", "symlink", "hardlink"}) {
    EXPECT_THROW(requireNotAnInput(dir / name, inputs), std::runtime_error) << name;
  }
  EXPECT_NO_THROW(requireNotAnInput(dir / "new.csv", inputs));
  EXPECT_NO_THROW(requireNotAnInput(dir / "old.csv", inputs));
  fs::remove_all(dir);
}
