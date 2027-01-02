#include "aldex/app/Config.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/pmc/Recipe.hpp"

using aldex::app::Config;
using aldex::app::loadConfig;

namespace {

Config parse(const std::string& yaml) {
  const std::filesystem::path file = std::filesystem::path(::testing::TempDir()) /
                                     ("aldex_config_" + std::to_string(::getpid()) + ".yml");
  std::ofstream(file) << yaml;
  try {
    Config config = loadConfig(file);
    std::filesystem::remove(file);
    return config;
  } catch (...) {
    std::filesystem::remove(file);
    throw;
  }
}

// The message of the exception, or an empty string if the file was accepted.
std::string errorOf(const std::string& yaml) {
  try {
    (void)parse(yaml);
    return "";
  } catch (const std::runtime_error& e) {
    return e.what();
  }
}

}  // namespace

// The file the programs really use.
TEST(Config, RepositoryConfigIsValid) {
  const Config config = loadConfig(ALDEX_CONFIG_YML);
  EXPECT_TRUE(std::filesystem::exists(config.ioMap)) << config.ioMap;
  EXPECT_TRUE(
      aldex::pmc::convertRecipe(aldex::pmc::loadProcessRecipe(config.timingProfile, config.recipe))
          .ok());
  EXPECT_NO_THROW((void)aldex::plant::loadPlantParams(config.plantParams, config.timingProfile));
  EXPECT_TRUE(std::filesystem::exists(config.interlocks)) << config.interlocks;
  EXPECT_TRUE(std::filesystem::exists(config.robotParams)) << config.robotParams;
  EXPECT_NE(config.commandPort, config.statePort);
}

TEST(Config, ErrorNamesTheKey) {
  const std::string good =
      "module: {io_map: a.csv, timing_profile: t.yaml, plant_params: p.yaml, recipe: r, "
      "interlocks: b.yaml, robot_params: q.yaml, blackbox_dir: d, "
      "command_port: 1, state_port: 2, state_period_ms: 100, "
      "time_mode: virtual, speed: 10, seed: 42}";
  EXPECT_EQ(errorOf(good), "");
  const auto replaced = [&](const std::string& from, const std::string& to) {
    std::string yaml = good;
    return errorOf(yaml.replace(yaml.find(from), from.size(), to));
  };
  EXPECT_NE(replaced("state_port: 2", "x: 2").find("module.state_port is missing"),
            std::string::npos);
  EXPECT_NE(replaced("interlocks: b.yaml", "x: 1").find("module.interlocks is missing"),
            std::string::npos);
  EXPECT_NE(replaced("robot_params: q.yaml", "x: 1").find("module.robot_params is missing"),
            std::string::npos);
  EXPECT_NE(replaced("blackbox_dir: d", "x: 1").find("module.blackbox_dir is missing"),
            std::string::npos);
  EXPECT_NE(replaced("command_port: 1", "command_port: 70000").find("module.command_port"),
            std::string::npos);
  EXPECT_NE(replaced("command_port: 1", "command_port: abc").find("module.command_port"),
            std::string::npos);
  for (const char* bad : {"0", "65536"}) {
    EXPECT_NE(replaced("command_port: 1", std::string("command_port: ") + bad), "") << bad;
  }
  EXPECT_EQ(replaced("command_port: 1", "command_port: 65535"), "");
  for (const char* bad : {"0", "9", "11"}) {
    EXPECT_NE(replaced("100", bad).find("module.state_period_ms"), std::string::npos) << bad;
  }
  EXPECT_EQ(replaced("100", "10"), "");
  EXPECT_NE(errorOf("ctc: {}").find("section module"), std::string::npos);
}

// PLT-04. A refused speed is a warning, a value that means nothing stops the start.
TEST(Config, TimeSettings) {
  const std::string head =
      "module: {io_map: a.csv, timing_profile: t.yaml, plant_params: p.yaml, recipe: r, "
      "interlocks: b.yaml, robot_params: q.yaml, blackbox_dir: d, "
      "command_port: 1, state_port: 2, state_period_ms: 100, ";
  const Config fast = parse(head + "time_mode: virtual, speed: 100, seed: 18446744073709551615}");
  EXPECT_EQ(fast.time.settings.mode, aldex::plant::TimeMode::Virtual);
  EXPECT_EQ(fast.time.settings.speed, 100);
  EXPECT_EQ(fast.time.settings.seed, 18'446'744'073'709'551'615U);
  EXPECT_EQ(fast.time.warning, "");

  const Config refused = parse(head + "time_mode: realtime, speed: 10, seed: 42}");
  EXPECT_EQ(refused.time.settings.mode, aldex::plant::TimeMode::Realtime);
  EXPECT_EQ(refused.time.settings.speed, 1);
  EXPECT_NE(refused.time.warning, "");

  const auto names = [&](const std::string& time, const std::string& key) {
    EXPECT_NE(errorOf(head + time + "}").find(key), std::string::npos) << time;
  };
  names("time_mode: fast, speed: 1, seed: 42", "module.time_mode");
  names("speed: 1, seed: 42", "module.time_mode is missing");
  names("time_mode: virtual, seed: 42", "module.speed is missing");
  names("time_mode: virtual, speed: 7, seed: 42", "module.speed");
  names("time_mode: virtual, speed: 1", "module.seed is missing");
  names("time_mode: virtual, speed: 1, seed: -1", "module.seed");
}

TEST(Config, MissingFileThrows) {
  EXPECT_THROW((void)loadConfig("no-such-file.yml"), std::runtime_error);
}
