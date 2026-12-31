#pragma once
// The "module" section of config/aldex.yml.

#include <cstdint>
#include <filesystem>
#include <string>

namespace aldex::app {

struct Config {
  std::filesystem::path ioMap;
  std::filesystem::path timingProfile;
  std::string recipe;  // name under "recipes" in timingProfile
  std::filesystem::path interlocks;
  std::uint16_t commandPort = 0;
  std::uint16_t statePort = 0;
  int statePeriodMs = 0;
};

// No defaults: a missing key, an unusable value or a missing file throws std::runtime_error naming
// it, so the program does not start with a setting nobody chose.
[[nodiscard]] Config loadConfig(const std::filesystem::path& file);

}  // namespace aldex::app
