#pragma once
// PMC-01: a process recipe is split in two. The slow steps (heat, stabilize, purge, pump) are timed
// by PMStateMachine; the fast ALD cycle becomes a step table for the PLC.

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "aldex/common/StepTable.hpp"
#include "aldex/pmc/FdcMonitor.hpp"
#include "aldex/pmc/PMStateMachine.hpp"

namespace aldex::pmc {

struct AldStep {
  std::uint16_t valves = 0;  // common::kValve...
  double timeMs = 0.0;
};

// The defaults are the values of the PMC spec, section 2.2 (profile fast_simulation).
struct ProcessRecipe {
  double heatMinMs = 20'000.0;
  double heatMaxMs = 60'000.0;
  double stabMs = 10'000.0;
  double postMs = 8'000.0;
  double pumpMinMs = 6'000.0;
  double pumpMaxMs = 20'000.0;
  std::vector<AldStep> aldSteps = aldCycle(50.0, 600.0, 50.0, 1'000.0);
  int cycles = 40;

  // TMA, purge, H2O, purge. The N2 carrier flows through both lines all the time, as in the
  // prototype the golden pressure peaks come from.
  [[nodiscard]] static std::vector<AldStep> aldCycle(double tmaMs, double purge1Ms, double h2oMs,
                                                     double purge2Ms);
};

enum class RecipeError {
  None,
  NoSteps,
  TooManySteps,  // more than StepTable::kMaxSteps
  BadTime,       // rounds to 0, negative, not a number or too long; or a maximum below its minimum
  ForbiddenValves,  // TMA and H2O in one step
  BadCycles,        // below 1 or above 32767
};

struct ConvertedRecipe {
  common::StepTable table;  // for the PLC
  PmParams params;          // for the state machine: base with the recipe's slow steps and cycles
  // Every |rounded - requested| of the recipe added up, each time counted once. Above 0 is a
  // warning: the wafer does not get exactly the times that were written.
  double roundingErrorMs = 0.0;
  // Of everything above that the recipe decides. The same number means the same process.
  std::uint64_t hash = 0;
};

struct RecipeResult {
  RecipeError error = RecipeError::None;
  ConvertedRecipe recipe;  // usable only if ok()
  [[nodiscard]] bool ok() const noexcept { return error == RecipeError::None; }
};

// base gives the parameters a recipe does not decide, such as the leak check limit.
[[nodiscard]] RecipeResult convertRecipe(const ProcessRecipe& recipe, const PmParams& base = {});

// One entry of "recipes" in config/timing-profile.yaml. It has the ALD times and the cycle count;
// the slow steps keep their defaults. A missing file, recipe or key and a value that is not a
// number throw std::runtime_error naming it.
[[nodiscard]] ProcessRecipe loadProcessRecipe(const std::filesystem::path& file,
                                              const std::string& name);

// The golden dP this PM has with the recipe of that name, from golden_dp_torr of the same entry.
// Without one no pulse is judged. A golden that is there but unusable throws like above.
[[nodiscard]] FdcParams loadFdcParams(const std::filesystem::path& file, const std::string& name,
                                      const std::string& module);

std::string_view toString(RecipeError e) noexcept;

}  // namespace aldex::pmc
