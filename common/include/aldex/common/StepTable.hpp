#pragma once
// The ALD cycle as the PC hands it to the PLC (PMC-01 writes it, PLC-04 runs it). The PC only says
// what to open for how long; the PLC keeps the time.

#include <array>
#include <cstddef>
#include <cstdint>

namespace aldex::common {

// Bits of StepRow::valves.
inline constexpr std::uint16_t kValveAld1 = 1;  // TMA
inline constexpr std::uint16_t kValveAld2 = 2;  // H2O
inline constexpr std::uint16_t kValvePurgeA = 4;
inline constexpr std::uint16_t kValvePurgeB = 8;

struct StepRow {
  std::uint16_t valves = 0;  // open during the step, all others are closed
  std::int32_t durationMs = 0;
  bool operator==(const StepRow&) const = default;
};

// Fixed size, so it can be copied inside a scan or a tick without allocating.
struct StepTable {
  static constexpr std::size_t kMaxSteps = 64;

  std::array<StepRow, kMaxSteps> steps{};
  std::int32_t stepCount = 0;
  std::int32_t cycles = 0;
  std::uint32_t checksum = 0;  // stepTableChecksum() of the rest
};

// FNV-1a over stepCount, cycles and the used rows. Each value goes in as 4 bytes, low byte first,
// so both sides get the same number whatever the memory layout.
[[nodiscard]] std::uint32_t stepTableChecksum(const StepTable& table) noexcept;

}  // namespace aldex::common
