#pragma once
// The command line of aldex_module.

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

#include "aldex/plant/FaultScenario.hpp"

namespace aldex::app {

inline constexpr std::string_view kUsage =
    "usage: aldex_module [config file] [--scenario FILE] [--fault '{kind: ..., module: ...}']... "
    "[--labels FILE]";

struct Options {
  std::filesystem::path config = "config/aldex.yml";
  std::optional<std::filesystem::path> scenario;
  plant::FaultScenario faults;  // the file and every --fault together
  std::optional<std::filesystem::path> labels;
};

// args without the program name. Throws std::runtime_error on a mistake. Faults need --labels: a
// run with faults nobody recorded cannot be graded (PLT-06 [3]).
[[nodiscard]] Options parseOptions(std::span<const char* const> args);

// Opening the label file empties it. Throws std::runtime_error if it is one of the inputs, also
// through a link.
void requireNotAnInput(const std::filesystem::path& labels,
                       std::span<const std::filesystem::path> inputs);

}  // namespace aldex::app
