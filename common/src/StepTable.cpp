#include "aldex/common/StepTable.hpp"

#include <algorithm>
#include <cstddef>
#include <span>

namespace aldex::common {

std::uint32_t stepTableChecksum(const StepTable& table) noexcept {
  std::uint32_t hash = 2'166'136'261U;
  const auto add = [&hash](std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
      hash ^= (value >> shift) & 0xFFU;
      hash *= 16'777'619U;
    }
  };
  add(static_cast<std::uint32_t>(table.stepCount));
  add(static_cast<std::uint32_t>(table.cycles));
  // A damaged stepCount must not lead past the end of the array.
  const std::size_t used = table.stepCount < 0 ? 0
                                               : std::min(static_cast<std::size_t>(table.stepCount),
                                                          StepTable::kMaxSteps);
  for (const StepRow& row : std::span(table.steps).first(used)) {
    add(row.valves);
    add(static_cast<std::uint32_t>(row.durationMs));
  }
  return hash;
}

}  // namespace aldex::common
