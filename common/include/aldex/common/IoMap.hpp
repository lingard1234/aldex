#pragma once
// PIF-01: IO map. Code refers to PLC data by tag name; areas and addresses live only in io_map.csv.
// Loaded once at start, so allocation is fine here. Lookups afterwards do not allocate.

#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aldex::common {

enum class IoArea { D, M, X, Y };  // MELSEC names. D holds 16-bit words, the others hold bits.
enum class IoType { Bit, Int16, Real32 };
enum class IoDir { Read, Write };  // seen from the PC

struct IoTag {
  IoArea area = IoArea::D;
  int addr = 0;
  IoType type = IoType::Int16;
  double scale = 1.0;  // engineering value = raw * scale
  std::string unit;    // empty if the CSV has "-"
  IoDir dir = IoDir::Read;
  std::string description;

  // Consecutive addresses used: words in D, bits elsewhere.
  [[nodiscard]] int length() const noexcept { return type == IoType::Real32 ? 2 : 1; }
};

// One read request: addresses [start, start + count) of one area.
struct PollBlock {
  IoArea area = IoArea::D;
  int start = 0;
  int count = 0;
  bool operator==(const PollBlock&) const = default;
};

struct IoMap {
  std::map<std::string, IoTag, std::less<>> tags;
  std::vector<PollBlock> pollBlocks;

  [[nodiscard]] const IoTag* find(std::string_view tag) const;
  // For a tag the program cannot run without. Throws std::invalid_argument naming it.
  [[nodiscard]] const IoTag& at(std::string_view tag) const;
};

// A map with any error must not be used: the program refuses to start.
struct IoMapResult {
  IoMap map;
  std::vector<std::string> errors;  // every problem found, not only the first
  [[nodiscard]] bool ok() const noexcept { return errors.empty(); }
};

// requiredTags: the tags the program uses. One missing from the CSV is an error here, at start,
// instead of at its first use.
[[nodiscard]] IoMapResult loadIoMap(std::istream& csv,
                                    std::span<const std::string_view> requiredTags = {});

// Engineering value to an INT16 register. Rounds to the nearest
// integer first; empty if that does not fit.
[[nodiscard]] std::optional<std::int16_t> toInt16(const IoTag& tag, double value);

}  // namespace aldex::common
