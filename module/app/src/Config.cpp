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

}  // namespace

Config loadConfig(const std::filesystem::path& file) {
  try {
    const YAML::Node module = YAML::LoadFile(file.string())["module"];
    if (!module || !module.IsMap()) throw std::runtime_error("section module is missing");
    Config config{.ioMap = file.parent_path() / read<std::string>(module, "io_map"),
                  .timingProfile = file.parent_path() / read<std::string>(module, "timing_profile"),
                  .recipe = read<std::string>(module, "recipe"),
                  .interlocks = file.parent_path() / read<std::string>(module, "interlocks"),
                  .commandPort = readPort(module, "command_port"),
                  .statePort = readPort(module, "state_port"),
                  .statePeriodMs = read<int>(module, "state_period_ms")};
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
