#include "aldex/app/Config.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "aldex/pmc/Recipe.hpp"

using aldex::app::Config;
using aldex::app::loadConfig;

namespace {

// The message of the exception, or an empty string if the file was accepted.
std::string errorOf(const std::string& yaml) {
  const std::filesystem::path file = std::filesystem::path(::testing::TempDir()) /
                                     ("aldex_config_" + std::to_string(::getpid()) + ".yml");
  std::ofstream(file) << yaml;
  std::string error;
  try {
    (void)loadConfig(file);
  } catch (const std::runtime_error& e) {
    error = e.what();
  }
  std::filesystem::remove(file);
  return error;
}

}  // namespace

// The file the programs really use.
TEST(Config, RepositoryConfigIsValid) {
  const Config config = loadConfig(ALDEX_CONFIG_YML);
  EXPECT_TRUE(std::filesystem::exists(config.ioMap)) << config.ioMap;
  EXPECT_TRUE(
      aldex::pmc::convertRecipe(aldex::pmc::loadProcessRecipe(config.timingProfile, config.recipe))
          .ok());
  EXPECT_TRUE(std::filesystem::exists(config.interlocks)) << config.interlocks;
  EXPECT_NE(config.commandPort, config.statePort);
}

TEST(Config, ErrorNamesTheKey) {
  const std::string good =
      "module: {io_map: a.csv, timing_profile: t.yaml, recipe: r, interlocks: b.yaml, "
      "command_port: 1, state_port: 2, state_period_ms: 100}";
  EXPECT_EQ(errorOf(good), "");
  const auto replaced = [&](const std::string& from, const std::string& to) {
    std::string yaml = good;
    return errorOf(yaml.replace(yaml.find(from), from.size(), to));
  };
  EXPECT_NE(replaced("state_port: 2", "x: 2").find("module.state_port is missing"),
            std::string::npos);
  EXPECT_NE(replaced("interlocks: b.yaml", "x: 1").find("module.interlocks is missing"),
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

TEST(Config, MissingFileThrows) {
  EXPECT_THROW((void)loadConfig("no-such-file.yml"), std::runtime_error);
}
