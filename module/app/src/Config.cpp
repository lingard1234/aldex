#include "aldex/app/Config.hpp"

#include <yaml-cpp/yaml.h>

#include <stdexcept>
#include <string>

#include "aldex/app/ModuleApp.hpp"

namespace aldex::app {
namespace {

template <typename T>
T read(const YAML::Node& section, const std::string& key) {
  const YAML::Node value = section[key];
  if (!value) throw std::runtime_error("module." + key + " is missing");
  try {
    return value.as<T>();
  } catch (const YAML::Exception&) {
    throw std::runtime_error("module." + key + " has an invalid value");
  }
}

// Read as int: a port above 65535 must be an error, not wrap around.
std::uint16_t readPort(const YAML::Node& section, const std::string& key) {
  const int port = read<int>(section, key);
  if (port < 1 || port > 65'535) throw std::runtime_error("module." + key + " is not a port");
  return static_cast<std::uint16_t>(port);
}

plant::TimeSetup readTime(const YAML::Node& section) {
  const auto mode = read<std::string>(section, "time_mode");
  if (mode != "virtual" && mode != "realtime") {
    throw std::runtime_error("module.time_mode must be virtual or realtime");
  }
  const plant::TimeSettings requested{
      .mode = mode == "virtual" ? plant::TimeMode::Virtual : plant::TimeMode::Realtime,
      .speed = read<int>(section, "speed"),
      .seed = read<std::uint64_t>(section, "seed")};
  try {
    return plant::setUpTime(requested);
  } catch (const std::invalid_argument& e) {
    throw std::runtime_error(std::string("module.speed: ") + e.what());
  }
}

}  // namespace

Config loadConfig(const std::filesystem::path& file) {
  try {
    const YAML::Node module = YAML::LoadFile(file.string())["module"];
    if (!module || !module.IsMap()) throw std::runtime_error("section module is missing");
    Config config{.ioMap = file.parent_path() / read<std::string>(module, "io_map"),
                  .timingProfile = file.parent_path() / read<std::string>(module, "timing_profile"),
                  .plantParams = file.parent_path() / read<std::string>(module, "plant_params"),
                  .recipe = read<std::string>(module, "recipe"),
                  .interlocks = file.parent_path() / read<std::string>(module, "interlocks"),
                  .robotParams = file.parent_path() / read<std::string>(module, "robot_params"),
                  .blackboxDir = file.parent_path() / read<std::string>(module, "blackbox_dir"),
                  .commandPort = readPort(module, "command_port"),
                  .statePort = readPort(module, "state_port"),
                  .statePeriodMs = read<int>(module, "state_period_ms"),
                  .time = readTime(module)};
    if (config.statePeriodMs < ModuleApp::kTickMs ||
        config.statePeriodMs % ModuleApp::kTickMs != 0) {
      throw std::runtime_error("module.state_period_ms must be a multiple of " +
                               std::to_string(ModuleApp::kTickMs));
    }
    return config;
  } catch (const std::exception& e) {
    throw std::runtime_error(file.string() + ": " + e.what());
  }
}

}  // namespace aldex::app
