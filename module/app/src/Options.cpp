#include "aldex/app/Options.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace aldex::app {

Options parseOptions(std::span<const char* const> args) {
  const auto fail = [](const std::string& why) {
    throw std::runtime_error(why + "\n" + std::string(kUsage));
  };
  std::optional<std::filesystem::path> config;
  std::optional<std::filesystem::path> scenario;
  Options options;
  std::vector<plant::FaultRequest> written;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string arg = args[i];
    if (!arg.starts_with("--")) {
      if (config) fail("unexpected argument " + arg);
      config = arg;
      continue;
    }
    if (arg != "--scenario" && arg != "--fault" && arg != "--labels") {
      fail("unknown option " + arg);
    }
    if (i + 1 == args.size() || std::string_view(args[i + 1]).starts_with("--")) {
      fail(arg + " needs a value");
    }
    const std::string value = args[++i];
    if (arg == "--fault") {
      try {
        written.push_back(plant::parseFault(value));
      } catch (const std::runtime_error& e) {
        fail("--fault: " + std::string(e.what()));
      }
      continue;
    }
    std::optional<std::filesystem::path>& file = arg == "--scenario" ? scenario : options.labels;
    if (file) fail(arg + " is there twice");
    file = value;
  }
  if (config) options.config = *config;
  if ((scenario || !written.empty()) && !options.labels) fail("faults need --labels FILE");
  if (scenario) options.faults = plant::loadFaultScenario(*scenario);
  options.faults.faults.insert(options.faults.faults.end(), written.begin(), written.end());
  return options;
}

}  // namespace aldex::app
