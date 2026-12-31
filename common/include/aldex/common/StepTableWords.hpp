#pragma once
// How a StepTable lies in the PLC's D registers. The PC writes it from the address of the tag
// PMn.Pulse.Table on; the PLC reads it back when the run starts.
//   word 0-1  stepCount       word 4 + 3i      valves of step i
//   word 2-3  cycles          word 5 + 3i, +1  durationMs of step i
//   last two  checksum
// 32-bit values are low word first, as for REAL32 tags.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "aldex/common/StepTable.hpp"

namespace aldex::common {

inline constexpr std::size_t kStepTableWords = 4 + (3 * StepTable::kMaxSteps) + 2;

[[nodiscard]] std::array<std::uint16_t, kStepTableWords> toWords(const StepTable& table) noexcept;
// Any words give a table. Whether it makes sense is for the checksum and the PLC to decide.
[[nodiscard]] StepTable fromWords(std::span<const std::uint16_t, kStepTableWords> words) noexcept;

}  // namespace aldex::common
