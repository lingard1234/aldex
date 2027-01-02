#include "aldex/pmc/Recipe.hpp"

#include <yaml-cpp/yaml.h>

#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>

namespace aldex::pmc {
namespace {

constexpr int kMaxMs = std::numeric_limits<int>::max();
// The PLC counts cycles in a signed 16-bit register (PLC-04).
constexpr int kMaxCycles = std::numeric_limits<std::int16_t>::max();

// Whole milliseconds, or empty if the PLC and the 10 ms tick cannot run the time. Adds the rounding
// error to errorMs.
std::optional<int> roundMs(double ms, double& errorMs) {
  const double rounded = std::round(ms);
  if (!(rounded >= 1.0 && rounded <= kMaxMs)) return std::nullopt;  // also true for NaN
  errorMs += std::abs(rounded - ms);
  return static_cast<int>(rounded);
}

// FNV-1a, 64 bits: the 32-bit table checksum is too short to identify a recipe.
std::uint64_t recipeHash(const ConvertedRecipe& r) {
  std::uint64_t hash = 14'695'981'039'346'656'037ULL;
  const auto add = [&hash](int value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
      hash ^= (static_cast<std::uint32_t>(value) >> shift) & 0xFFU;
      hash *= 1'099'511'628'211ULL;
    }
  };
  for (const int ms : {r.params.heatMinMs, r.params.heatMaxMs, r.params.stabMs, r.params.postMs,
                       r.params.pumpMinMs, r.params.pumpMaxMs}) {
    add(ms);
  }
  add(r.table.cycles);
  add(r.table.stepCount);
  for (std::size_t i = 0; i < static_cast<std::size_t>(r.table.stepCount); ++i) {
    add(r.table.steps.at(i).valves);
    add(r.table.steps.at(i).durationMs);
  }
  return hash;
}

RecipeError convertSlowSteps(const ProcessRecipe& recipe, ConvertedRecipe& out) {
  struct Time {
    double fromMs;
    int PmParams::*to;
  };
  for (const Time& time :
       {Time{recipe.heatMinMs, &PmParams::heatMinMs}, Time{recipe.heatMaxMs, &PmParams::heatMaxMs},
        Time{recipe.stabMs, &PmParams::stabMs}, Time{recipe.postMs, &PmParams::postMs},
        Time{recipe.pumpMinMs, &PmParams::pumpMinMs},
        Time{recipe.pumpMaxMs, &PmParams::pumpMaxMs}}) {
    const std::optional<int> ms = roundMs(time.fromMs, out.roundingErrorMs);
    if (!ms) return RecipeError::BadTime;
    out.params.*time.to = *ms;
  }
  const bool ordered =
      out.params.heatMinMs <= out.params.heatMaxMs && out.params.pumpMinMs <= out.params.pumpMaxMs;
  return ordered ? RecipeError::None : RecipeError::BadTime;
}

RecipeError convertAldSteps(const ProcessRecipe& recipe, ConvertedRecipe& out) {
  if (recipe.aldSteps.empty()) return RecipeError::NoSteps;
  if (recipe.aldSteps.size() > common::StepTable::kMaxSteps) return RecipeError::TooManySteps;
  if (recipe.cycles < 1 || recipe.cycles > kMaxCycles) return RecipeError::BadCycles;

  std::int64_t cycleMs = 0;
  for (std::size_t i = 0; i < recipe.aldSteps.size(); ++i) {
    const AldStep& step = recipe.aldSteps[i];
    // The two gases react in the pipe and make powder. The PLC blocks it again (PLC-IL-07).
    constexpr std::uint16_t kBoth = common::kValveAld1 | common::kValveAld2;
    if ((step.valves & kBoth) == kBoth) return RecipeError::ForbiddenValves;
    const std::optional<int> ms = roundMs(step.timeMs, out.roundingErrorMs);
    if (!ms) return RecipeError::BadTime;
    out.table.steps.at(i) = {.valves = step.valves, .durationMs = *ms};
    cycleMs += *ms;
  }
  // Times are counted in int milliseconds everywhere, so the whole ALD must fit.
  if (cycleMs > kMaxMs / recipe.cycles) return RecipeError::BadTime;

  out.table.stepCount = static_cast<std::int32_t>(recipe.aldSteps.size());
  out.table.cycles = recipe.cycles;
  out.table.checksum = common::stepTableChecksum(out.table);
  out.params.aldCycles = recipe.cycles;
  return RecipeError::None;
}

template <typename T>
T read(const YAML::Node& recipe, const std::string& key, const std::string& name) {
  const YAML::Node value = recipe[key];
  if (!value) throw std::runtime_error(name + "." + key + " is missing");
  try {
    return value.as<T>();
  } catch (const YAML::Exception&) {
    throw std::runtime_error(name + "." + key + " has an invalid value");
  }
}

}  // namespace

std::vector<AldStep> ProcessRecipe::aldCycle(double tmaMs, double purge1Ms, double h2oMs,
                                             double purge2Ms) {
  constexpr std::uint16_t kCarrier = common::kValvePurgeA | common::kValvePurgeB;
  return {{.valves = common::kValveAld1 | kCarrier, .timeMs = tmaMs},
          {.valves = kCarrier, .timeMs = purge1Ms},
          {.valves = common::kValveAld2 | kCarrier, .timeMs = h2oMs},
          {.valves = kCarrier, .timeMs = purge2Ms}};
}

RecipeResult convertRecipe(const ProcessRecipe& recipe, const PmParams& base) {
  RecipeResult result;
  result.recipe.params = base;
  result.error = convertSlowSteps(recipe, result.recipe);
  if (result.ok()) result.error = convertAldSteps(recipe, result.recipe);
  if (result.ok()) result.recipe.hash = recipeHash(result.recipe);
  return result;
}

ProcessRecipe loadProcessRecipe(const std::filesystem::path& file, const std::string& name) {
  try {
    const std::string path = "recipes." + name;
    const YAML::Node recipes = YAML::LoadFile(file.string())["recipes"];
    if (!recipes || !recipes.IsMap()) throw std::runtime_error("section recipes is missing");
    const YAML::Node node = recipes[name];
    if (!node || !node.IsMap()) throw std::runtime_error(path + " is missing");
    ProcessRecipe recipe;
    recipe.aldSteps = ProcessRecipe::aldCycle(
        read<double>(node, "tma_ms", path), read<double>(node, "purge1_ms", path),
        read<double>(node, "h2o_ms", path), read<double>(node, "purge2_ms", path));
    recipe.cycles = read<int>(node, "cycles", path);
    return recipe;
  } catch (const std::exception& e) {
    throw std::runtime_error(file.string() + ": " + e.what());
  }
}

FdcParams loadFdcParams(const std::filesystem::path& file, const std::string& name,
                        const std::string& module) {
  try {
    const std::string path = "recipes." + name + ".golden_dp_torr";
    const YAML::Node golden = YAML::LoadFile(file.string())["recipes"][name]["golden_dp_torr"];
    if (!golden) return {};
    if (!golden.IsMap()) throw std::runtime_error(path + " has an invalid value");
    const YAML::Node pm = golden[module];
    if (!pm) return {};
    const std::string pmPath = path + "." + module;
    if (!pm.IsMap()) throw std::runtime_error(pmPath + " has an invalid value");
    FdcParams fdc{
        .goldenTorr = {read<double>(pm, "ald1", pmPath), read<double>(pm, "ald2", pmPath)}};
    for (const double torr : fdc.goldenTorr) {
      // 0 would mean "unknown" and switch the detection off without a word.
      if (!(torr > 0.0 && std::isfinite(torr))) {
        throw std::runtime_error(pmPath + " must be above 0");
      }
    }
    return fdc;
  } catch (const std::exception& e) {
    throw std::runtime_error(file.string() + ": " + e.what());
  }
}

std::string_view toString(RecipeError e) noexcept {
  switch (e) {
    case RecipeError::None: return "NONE";
    case RecipeError::NoSteps: return "NO_STEPS";
    case RecipeError::TooManySteps: return "TOO_MANY_STEPS";
    case RecipeError::BadTime: return "BAD_TIME";
    case RecipeError::ForbiddenValves: return "FORBIDDEN_VALVES";
    case RecipeError::BadCycles: return "BAD_CYCLES";
  }
  return "?";
}

}  // namespace aldex::pmc
