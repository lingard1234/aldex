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

constexpr std::int64_t kEndOfRun = std::numeric_limits<std::int64_t>::max();

struct Span {
  std::int64_t startNs = 0;
  std::int64_t endNs = 0;
};

std::int64_t later(std::int64_t ns, std::int64_t delayNs) noexcept {
  return ns > kEndOfRun - delayNs ? kEndOfRun : ns + delayNs;
}

// The times in which the hider keeps the other fault from changing any signal. Unused ones are
// empty. HeaterOpen is never hidden: the heater wire has a signal of its own (HTR_OK).
std::array<Span, 2> hiddenSpans(const FaultLabel& hider, const FaultLabel& fault,
                                std::int64_t heaterDelayNs) noexcept {
  if (hider.module != fault.module) return {};
  const Span whole{.startNs = hider.startNs, .endNs = hider.endNs};
  // The interlock turns the heater off while the sensor or the wire is broken. That reaches the
  // heater one dead time later, and then there is no power to lose.
  const Span cutOff{.startNs = later(hider.startNs, heaterDelayNs),
                    .endNs = later(hider.endNs, heaterDelayNs)};
  switch (hider.kind) {
    case FaultKind::SensorOpen:  // the reading stays at its last value
      if (fault.kind == FaultKind::SensorOffset) return {whole};
      if (fault.kind != FaultKind::HeaterWorn) return {};
      // A worn heater loses power at once, and a repaired sensor shows the lost heat.
      return {hider.endNs == kEndOfRun ? whole : cutOff};
    case FaultKind::HeaterOpen:  // gives no power itself
      if (fault.kind != FaultKind::HeaterWorn) return {};
      return {whole, cutOff};
    case FaultKind::ValveStuckClosed:
      if (fault.kind != FaultKind::ValveSlow || fault.part != hider.part) return {};
      return {whole};
    default: return {};
  }
}

// Whether the spans leave no gap in the fault.
bool covered(const FaultLabel& fault, const std::vector<Span>& spans) {
  std::int64_t startNs = fault.startNs;
  for (bool grew = true; grew && startNs < fault.endNs;) {
    grew = false;
    for (const Span& span : spans) {
      if (span.startNs <= startNs && startNs < span.endNs) {
        startNs = span.endNs;  // another one may follow at once
        grew = true;
      }
    }
  }
  return startNs >= fault.endNs;
}

// Why the fault never changes a signal, or nothing if it does.
std::string whyHidden(const FaultLabel& fault, const std::vector<FaultLabel>& labels,
                      std::int64_t heaterDelayNs) {
  std::vector<Span> all;
  if (fault.kind == FaultKind::HeaterWorn) {
    // The first power comes one dead time after the start.
    all.push_back({.startNs = 0, .endNs = heaterDelayNs});
    if (covered(fault, all)) return "ends before the heater gets its first power";
  }
  for (const FaultKind kind :
       {FaultKind::SensorOpen, FaultKind::HeaterOpen, FaultKind::ValveStuckClosed}) {
    std::vector<Span> spans;
    for (const FaultLabel& other : labels) {
      if (other.kind != kind) continue;
      for (const Span& span : hiddenSpans(other, fault, heaterDelayNs)) spans.push_back(span);
    }
    if (covered(fault, spans)) {
      return "is hidden by " + std::string(toString(kind)) + " from start to end";
    }
    all.insert(all.end(), spans.begin(), spans.end());
  }
  return covered(fault, all) ? "is hidden by other faults from start to end" : "";
}

bool anyHidden(const std::vector<FaultLabel>& labels, std::int64_t heaterDelayNs) {
  return std::ranges::any_of(labels, [&](const FaultLabel& label) {
    return !whyHidden(label, labels, heaterDelayNs).empty();
  });
}

// Whether the later fault shows depends on the recipe: a valve that is stuck open only once it has
// opened, and a chamber without its pump that is at atmosphere after enough gas.
bool mayHide(const FaultLabel& hider, const FaultLabel& fault) noexcept {
  if (hider.module != fault.module || fault.startNs < hider.startNs) return false;
  return (hider.kind == FaultKind::PumpStop && fault.kind == FaultKind::Leak) ||
         (hider.kind == FaultKind::ValveStuckOpen && fault.kind == FaultKind::ValveSlow &&
          fault.part == hider.part);
}

std::string describe(FaultKind kind, Module module, Part part) {
  std::string name = std::string(toString(kind)) + " " + std::string(toString(module));
  if (part != Part::None) name += " " + std::string(toString(part));
  return name;
}

bool isVisible(const FaultRequest& fault) {
  // Not in kVisibleFaults, which the random faults are drawn from: a robot that stands still anyway
  // would not show it. Here somebody has chosen the time.
  if (fault.kind == FaultKind::RobotTimeout) return true;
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
    const FaultLabel& added = with.labels().back();
    if (std::ranges::any_of(faults.labels(), [&](const FaultLabel& other) {
          return mayHide(other, added) || mayHide(added, other);
        })) {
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
    const std::string why = whyHidden(label, faults.labels(), heaterDelayNs);
    if (!why.empty()) {
      throw std::runtime_error(describe(label.kind, label.module, label.part) + " " + why);
    }
  }
  if (scenario.random) {
    requireWindow(*scenario.random);
    injectRandom(faults, *scenario.random, seed, heaterDelayNs);
  }
  return faults;
}

}  // namespace aldex::plant
