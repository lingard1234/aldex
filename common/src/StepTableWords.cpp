#include "aldex/common/StepTableWords.hpp"

namespace aldex::common {
namespace {

constexpr std::size_t kFirstRow = 4;
constexpr std::size_t kRowWords = 3;
constexpr std::size_t kChecksum = kStepTableWords - 2;

void put(std::span<std::uint16_t> words, std::size_t at, std::uint32_t value) noexcept {
  words[at] = static_cast<std::uint16_t>(value & 0xFFFFU);
  words[at + 1] = static_cast<std::uint16_t>(value >> 16U);
}

std::uint32_t get(std::span<const std::uint16_t> words, std::size_t at) noexcept {
  return words[at] | (static_cast<std::uint32_t>(words[at + 1]) << 16U);
}

}  // namespace

std::array<std::uint16_t, kStepTableWords> toWords(const StepTable& table) noexcept {
  std::array<std::uint16_t, kStepTableWords> words{};
  put(words, 0, static_cast<std::uint32_t>(table.stepCount));
  put(words, 2, static_cast<std::uint32_t>(table.cycles));
  std::size_t at = kFirstRow;
  for (const StepRow& row : table.steps) {
    words[at] = row.valves;
    put(words, at + 1, static_cast<std::uint32_t>(row.durationMs));
    at += kRowWords;
  }
  put(words, kChecksum, table.checksum);
  return words;
}

StepTable fromWords(std::span<const std::uint16_t, kStepTableWords> words) noexcept {
  StepTable table;
  table.stepCount = static_cast<std::int32_t>(get(words, 0));
  table.cycles = static_cast<std::int32_t>(get(words, 2));
  std::size_t at = kFirstRow;
  for (StepRow& row : table.steps) {
    row.valves = words[at];
    row.durationMs = static_cast<std::int32_t>(get(words, at + 1));
    at += kRowWords;
  }
  table.checksum = get(words, kChecksum);
  return table;
}

}  // namespace aldex::common
