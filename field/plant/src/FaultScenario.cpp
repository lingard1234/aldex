#include "aldex/plant/FaultScenario.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "ParamFile.hpp"
#include "aldex/plant/VirtualPlant.hpp"

namespace aldex::plant {
namespace {

constexpr std::int64_t kNsPerMs = 1'000'000;
constexpr std::int64_t kMaxMs = std::numeric_limits<std::int64_t>::max() / kNsPerMs;
constexpr std::uint64_t kMaxRandomFaults = 3;

constexpr std::array kKinds{
    FaultKind::HeaterOpen,   FaultKind::HeaterWorn,     FaultKind::SensorOpen,
    FaultKind::SensorOffset, FaultKind::ValveStuckOpen, FaultKind::ValveStuckClosed,
    FaultKind::ValveSlow,    FaultKind::MfcBlocked,     FaultKind::Leak,
    FaultKind::RobotTimeout, FaultKind::PumpStop};
constexpr std::array kModules{Module::Pm1, Module::Pm2, Module::Pm3, Module::Efem, Module::Vtm};
constexpr std::array kParts{Part::Ald1,   Part::Ald2, Part::PurgeA,
                            Part::PurgeB, Part::MfcA, Part::MfcB};

// The names are the ones of the label file.
template <typename T, std::size_t N>
T readName(const YAML::Node& section, const std::string& key, const std::string& name,
           const std::array<T, N>& values) {
  const auto text = read<std::string>(section, key, name);
  const auto found =
      std::ranges::find_if(values, [&](const T value) { return toString(value) == text; });
  require(found != values.end(), name, "a known name, not " + text);
  return *found;
}

std::int64_t readMs(const YAML::Node& section, const std::string& key, const std::string& name) {
  const auto ms = read<std::int64_t>(section, key, name);
  require(ms >= 0 && ms <= kMaxMs, name, "between 0 and " + std::to_string(kMaxMs));
  return ms;
}

// A misspelled key would be ignored, and a short fault would last for the whole run.
void requireKeys(const YAML::Node& section, const std::string& name,
                 std::initializer_list<std::string_view> known) {
  require(section.IsMap(), name, "a map");
  std::set<std::string> seen;
  for (const auto& entry : section) {
    const auto key = entry.first.as<std::string>();
    const std::string path = std::string(name).append(".").append(key);
    if (std::ranges::find(known, key) == known.end()) {
      throw std::runtime_error(path + " is not a known key");
    }
    if (!seen.insert(key).second) throw std::runtime_error(path + " is there twice");
  }
}

FaultRequest readFault(const YAML::Node& node, const std::string& name) {
  requireKeys(node, name, {"kind", "module", "part", "start_ms", "duration_ms", "strength"});
  FaultRequest fault{.kind = readName(node, "kind", name + ".kind", kKinds),
                     .module = readName(node, "module", name + ".module", kModules)};
  if (node["part"]) fault.part = readName(node, "part", name + ".part", kParts);
  if (node["start_ms"]) fault.startNs = readMs(node, "start_ms", name + ".start_ms") * kNsPerMs;
  if (node["duration_ms"]) {
    fault.durationNs = readMs(node, "duration_ms", name + ".duration_ms") * kNsPerMs;
  }
  if (node["strength"]) fault.strength = readNumber(node, "strength", name + ".strength");
  return fault;
}

void requireWindow(const RandomFaults& random) {
  require(random.windowMs > 0 && random.windowMs <= kMaxMs, "random.window_ms",
          "between 1 and " + std::to_string(kMaxMs));
}

bool isPowerFault(FaultKind kind) noexcept {
  return kind == FaultKind::HeaterOpen || kind == FaultKind::HeaterWorn;
}

// While the hider lasts, the other fault changes no signal.
bool hides(const FaultLabel& hider, const FaultLabel& fault) noexcept {
  if (hider.module != fault.module) return false;
  switch (hider.kind) {
    // The reading stays at its last value, and the interlock turns the heater off.
    case FaultKind::SensorOpen:
      return isPowerFault(fault.kind) || fault.kind == FaultKind::SensorOffset;
    case FaultKind::HeaterOpen: return fault.kind == FaultKind::HeaterWorn;  // no power to lose
    case FaultKind::ValveStuckClosed:
      return fault.kind == FaultKind::ValveSlow && fault.part == hider.part;
    default: return false;
  }
}

// Whether the labels that match leave no gap from startNs to endNs.
template <typename Match>
bool covered(const std::vector<FaultLabel>& labels, std::int64_t startNs, std::int64_t endNs,
             Match match) {
  for (bool grew = true; grew && startNs < endNs;) {
    grew = false;
    for (const FaultLabel& label : labels) {
      if (match(label) && label.startNs <= startNs && startNs < label.endNs) {
        startNs = label.endNs;  // another one may follow at once
        grew = true;
      }
    }
  }
  return startNs >= endNs;
}

// What hides the fault from start to end, or nothing.
std::string_view hiderOf(const FaultLabel& fault, const std::vector<FaultLabel>& labels,
                         std::int64_t heaterDelayNs) {
  for (const FaultKind kind :
       {FaultKind::SensorOpen, FaultKind::HeaterOpen, FaultKind::ValveStuckClosed}) {
    const auto hidesIt = [&](const FaultLabel& other) {
      return other.kind == kind && hides(other, fault);
    };
    if (covered(labels, fault.startNs, fault.endNs, hidesIt)) return toString(kind);
  }
  const auto anyHides = [&](const FaultLabel& other) { return hides(other, fault); };
  if (covered(labels, fault.startNs, fault.endNs, anyHides)) return "other faults";
  // Lost power reaches the reading one dead time later. Only the sensor matters by then.
  constexpr std::int64_t kEnd = std::numeric_limits<std::int64_t>::max();
  const auto later = [&](std::int64_t ns) {
    return ns > kEnd - heaterDelayNs ? kEnd : ns + heaterDelayNs;
  };
  const auto breaksSensor = [&](const FaultLabel& other) {
    return other.kind == FaultKind::SensorOpen && hides(other, fault);
  };
  if (isPowerFault(fault.kind) &&
      covered(labels, later(fault.startNs), later(fault.endNs), breaksSensor)) {
    return toString(FaultKind::SensorOpen);
  }
  return {};
}

bool anyHidden(const std::vector<FaultLabel>& labels, std::int64_t heaterDelayNs) {
  return std::ranges::any_of(labels, [&](const FaultLabel& label) {
    return !hiderOf(label, labels, heaterDelayNs).empty();
  });
}

std::string describe(FaultKind kind, Module module, Part part) {
  std::string name = std::string(toString(kind)) + " " + std::string(toString(module));
  if (part != Part::None) name += " " + std::string(toString(part));
  return name;
}

bool isVisible(const FaultRequest& fault) {
  return fault.module == Module::Pm1 &&
         std::ranges::any_of(VirtualPlant::kVisibleFaults, [&](const FaultTarget& target) {
           return target.kind == fault.kind && target.part == fault.part;
         });
}

// The std distributions may differ between standard libraries, the generator itself may not. The
// bias of the remainder is far below anything a few runs could show.
std::int64_t draw(std::mt19937_64& rng, std::int64_t count) {
  return static_cast<std::int64_t>(rng() % static_cast<std::uint64_t>(count));
}

// -10 to +10 C in steps of 0.1 C, which is what the register can show. Never 0.
double drawOffsetC(std::mt19937_64& rng) {
  const auto tenths = static_cast<double>(1 + draw(rng, 100));
  return (draw(rng, 2) == 0 ? tenths : -tenths) / 10.0;
}

// The spec gives the strength of a worn heater only. The other ranges are chosen so that the fault
// shows: a leak of 600 sccm is enough to lift an idle chamber above the transfer module.
double drawStrength(std::mt19937_64& rng, FaultKind kind) {
  switch (kind) {
    case FaultKind::HeaterWorn: return kWornHeaterLoss;
    case FaultKind::SensorOffset: return drawOffsetC(rng);
    case FaultKind::ValveSlow: return static_cast<double>(1 + draw(rng, 20));          // ms
    case FaultKind::MfcBlocked: return static_cast<double>(1 + draw(rng, 10)) / 10.0;  // share
    case FaultKind::Leak: return 100.0 * static_cast<double>(1 + draw(rng, 10));       // sccm
    default: return 0.0;
  }
}

void injectRandom(FaultInjector& faults, const RandomFaults& random, std::uint64_t seed,
                  std::int64_t heaterDelayNs) {
  std::mt19937_64 rng(seed);
  auto missing = draw(rng, kMaxRandomFaults + 1);
  // Every target at most once, in random order. One that collides with a written fault or with
  // one drawn before, or that would hide one or be hidden, is dropped: the next takes its place.
  auto targets = VirtualPlant::kVisibleFaults;
  for (std::size_t left = targets.size(); left > 0 && missing > 0; --left) {
    const auto pick = static_cast<std::size_t>(draw(rng, static_cast<std::int64_t>(left)));
    std::swap(targets.at(pick), targets.at(left - 1));
    const FaultTarget& target = targets.at(left - 1);
    const FaultRequest request{.kind = target.kind,
                               .part = target.part,
                               .startNs = draw(rng, random.windowMs) * kNsPerMs,
                               .strength = drawStrength(rng, target.kind)};
    FaultInjector with = faults;
    if (with.inject(request, 0) != FaultError::None || anyHidden(with.labels(), heaterDelayNs)) {
      continue;
    }
    faults = std::move(with);
    --missing;
  }
}

}  // namespace

FaultScenario loadFaultScenario(const std::filesystem::path& file) {
  try {
    const YAML::Node root = YAML::LoadFile(file.string());
    requireKeys(root, "scenario", {"faults", "random"});
    if (!root["faults"] && !root["random"]) {
      throw std::runtime_error("scenario needs faults or random");
    }
    FaultScenario scenario;
    if (const YAML::Node faults = root["faults"]) {
      require(faults.IsSequence(), "faults", "a list");
      for (std::size_t i = 0; i < faults.size(); ++i) {
        scenario.faults.push_back(readFault(faults[i], "faults[" + std::to_string(i) + "]"));
      }
    }
    if (const YAML::Node random = root["random"]) {
      requireKeys(random, "random", {"window_ms"});
      scenario.random = RandomFaults{.windowMs = readMs(random, "window_ms", "random.window_ms")};
      requireWindow(*scenario.random);
    }
    return scenario;
  } catch (const std::exception& e) {
    throw std::runtime_error(file.string() + ": " + e.what());
  }
}

FaultRequest parseFault(const std::string& yaml) {
  try {
    return readFault(YAML::Load(yaml), "fault");
  } catch (const YAML::Exception& e) {
    throw std::runtime_error(yaml + ": " + e.what());
  }
}

FaultInjector makeFaults(const FaultScenario& scenario, std::uint64_t seed, int heaterDeadTimeMs) {
  const std::int64_t heaterDelayNs = heaterDeadTimeMs * kNsPerMs;
  FaultInjector faults;
  for (const FaultRequest& request : scenario.faults) {
    const std::string name = describe(request.kind, request.module, request.part);
    const FaultError error = faults.inject(request, 0);
    if (error != FaultError::None) {
      throw std::runtime_error(name + ": " + std::string(toString(error)));
    }
    if (!isVisible(request)) throw std::runtime_error(name + " is not simulated");
  }
  for (const FaultLabel& label : faults.labels()) {
    const std::string_view hider = hiderOf(label, faults.labels(), heaterDelayNs);
    if (!hider.empty()) {
      throw std::runtime_error(describe(label.kind, label.module, label.part) + " is hidden by " +
                               std::string(hider) + " from start to end");
    }
  }
  if (scenario.random) {
    requireWindow(*scenario.random);
    injectRandom(faults, *scenario.random, seed, heaterDelayNs);
  }
  return faults;
}

}  // namespace aldex::plant
