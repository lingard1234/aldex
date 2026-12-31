#pragma once
// Where the running ALD cycle is (spec 7). Follows the step table by elapsed time in 10 ms ticks.
// It does not drive valves: the PLC times the pulses (PLC-04). Until the PLC reports its own cycle
// counter, this count is what ends ALD, SEASON and MONITOR.

#include <cstdint>

#include "aldex/common/StepTable.hpp"

namespace aldex::pmc {

struct StepPosition {
  int cyclesDone = 0;
  int step = 0;  // index in the table
  std::uint16_t valves = 0;
};

class RecipeExecutor {
public:
  // table must come from convertRecipe(). Goes back to the start of the first cycle.
  void load(const common::StepTable& table) noexcept;
  void restart() noexcept { elapsedMs_ = 0; }
  void tick(int dtMs) noexcept { elapsedMs_ += dtMs; }

  // elapsedMs counts from the start of the first cycle. A step ends exactly at its duration.
  // Repeats for ever: the state machine decides how many cycles are enough.
  [[nodiscard]] StepPosition stepAt(std::int64_t elapsedMs) const noexcept;
  [[nodiscard]] StepPosition position() const noexcept { return stepAt(elapsedMs_); }

private:
  common::StepTable table_;
  std::int64_t cycleMs_ = 0;
  std::int64_t elapsedMs_ = 0;
};

}  // namespace aldex::pmc
