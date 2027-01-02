#pragma once
// The "module" section of config/aldex.yml.

#include <cstdint>
#include <filesystem>
#include <string>

#include "aldex/plant/TimeMode.hpp"

namespace aldex::app {

struct Config {
  std::filesystem::path ioMap;
  std::filesystem::path timingProfile;
  std::filesystem::path plantParams;
  std::string recipe;  // name under "recipes" in timingProfile
  std::filesystem::path interlocks;
  std::filesystem::path robotParams;
  std::filesystem::path blackboxDir;  // created with the first dump
  std::uint16_t commandPort = 0;
  std::uint16_t statePort = 0;
  int statePeriodMs = 0;  // simulation time
  plant::TimeSetup time;  // settings after a refused speed, and the warning to log
};

// No defaults: a missing key, an unusable value or a missing file throws std::runtime_error naming
// it, so the program does not start with a setting nobody chose.
[[nodiscard]] Config loadConfig(const std::filesystem::path& file);

}  // namespace aldex::app
