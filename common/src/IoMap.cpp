#include "aldex/common/IoMap.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <utility>

namespace aldex::common {
namespace {

constexpr int kMaxAddr = 65'535;
constexpr std::size_t kColumns = 7;

constexpr std::array<std::pair<std::string_view, IoArea>, 4> kAreas{
    {{"D", IoArea::D}, {"M", IoArea::M}, {"X", IoArea::X}, {"Y", IoArea::Y}}};
constexpr std::array<std::pair<std::string_view, IoType>, 3> kTypes{
    {{"BIT", IoType::Bit}, {"INT16", IoType::Int16}, {"REAL32", IoType::Real32}}};
constexpr std::array<std::pair<std::string_view, IoDir>, 2> kDirs{
    {{"R", IoDir::Read}, {"W", IoDir::Write}}};

template <typename T, std::size_t N>
std::optional<T> lookUp(const std::array<std::pair<std::string_view, T>, N>& names,
                        std::string_view text) {
  for (const auto& [name, value] : names) {
    if (name == text) return value;
  }
  return std::nullopt;
}

std::string_view trim(std::string_view s) {
  constexpr std::string_view kSpace = " \t\r";
  const std::size_t first = s.find_first_not_of(kSpace);
  if (first == std::string_view::npos) return {};
  return s.substr(first, s.find_last_not_of(kSpace) - first + 1);
}

// The description is the last column, so any comma after the sixth belongs to it.
std::vector<std::string_view> splitRow(std::string_view line) {
  std::vector<std::string_view> cells;
  while (cells.size() + 1 < kColumns) {
    const std::size_t comma = line.find(',');
    if (comma == std::string_view::npos) break;
    cells.push_back(trim(line.substr(0, comma)));
    line.remove_prefix(comma + 1);
  }
  cells.push_back(trim(line));
  return cells;
}

// "0.1 ℃" is scale 0.1, "Torr" is scale 1, "-" is scale 1 without a unit.
// Anything unclear is rejected: a misread scale gives values that look fine but are 10x off.
bool parseScale(std::string_view text, IoTag& tag) {
  if (text == "-") return true;
  if (text.empty() || text.find('"') != std::string_view::npos) return false;
  constexpr std::string_view kNumberChars = "0123456789.+-";
  // strtod because Apple's standard library has no std::from_chars for double.
  const std::string cell(text);
  char* end = nullptr;
  const double number = std::strtod(cell.c_str(), &end);
  const std::string_view rest = end;
  if (end == cell.c_str()) {  // no number: the whole cell is the unit
    tag.unit = cell;
    return rest.find_first_of(kNumberChars) == std::string_view::npos;
  }
  if (!rest.empty() && rest.front() != ' ') return false;
  tag.scale = number;
  tag.unit = trim(rest);
  return std::isfinite(number) && number > 0.0 &&
         (tag.unit.empty() || kNumberChars.find(tag.unit.front()) == std::string_view::npos);
}

// Fills tag from the cells. Returns what is wrong, or an empty string.
std::string parseTag(const std::vector<std::string_view>& cells, IoTag& tag) {
  if (cells.size() != kColumns) return "expected 7 columns";
  if (cells[0].empty()) return "empty tag name";
  const auto area = lookUp(kAreas, cells[1]);
  if (!area) return "unknown area " + std::string(cells[1]);
  const auto type = lookUp(kTypes, cells[3]);
  if (!type) return "unknown type " + std::string(cells[3]);
  const auto dir = lookUp(kDirs, cells[5]);
  if (!dir) return "unknown direction " + std::string(cells[5]);
  tag.area = *area;
  tag.type = *type;
  tag.dir = *dir;

  const std::string_view addr = cells[2];
  const char* end = addr.data() + addr.size();
  const auto [rest, ec] = std::from_chars(addr.data(), end, tag.addr);
  if (ec != std::errc{} || rest != end || tag.addr < 0 || tag.addr > kMaxAddr - tag.length() + 1) {
    return "invalid address " + std::string(addr);
  }
  if ((tag.type == IoType::Bit) == (tag.area == IoArea::D)) return "type does not fit the area";
  if (!parseScale(cells[4], tag)) return "invalid scale " + std::string(cells[4]);
  tag.description = cells[6];
  return {};
}

std::string addressName(IoArea area, int addr) {
  std::string name;
  for (const auto& [text, value] : kAreas) {
    if (value == area) name = text;
  }
  return name + std::to_string(addr);
}

// Walks the tags in address order: an address used twice is an error, neighbours share a block.
void buildPollBlocks(IoMapResult& result) {
  std::vector<const std::pair<const std::string, IoTag>*> sorted;
  sorted.reserve(result.map.tags.size());
  for (const auto& entry : result.map.tags) sorted.push_back(&entry);
  std::ranges::stable_sort(sorted, {},
                           [](const auto* e) { return std::pair{e->second.area, e->second.addr}; });

  std::vector<PollBlock>& blocks = result.map.pollBlocks;
  std::string_view lastTag;  // the tag that reaches the end of the last block
  for (const auto* entry : sorted) {
    const auto& [name, tag] = *entry;
    const int end = tag.addr + tag.length();
    if (blocks.empty() || blocks.back().area != tag.area ||
        blocks.back().start + blocks.back().count < tag.addr) {
      blocks.push_back({tag.area, tag.addr, tag.length()});
      lastTag = name;
      continue;
    }
    PollBlock& block = blocks.back();
    const int blockEnd = block.start + block.count;
    if (tag.addr < blockEnd) {
      result.errors.push_back(addressName(tag.area, tag.addr) + " is used by both " +
                              std::string(lastTag) + " and " + name);
    }
    if (end > blockEnd) {
      block.count = end - block.start;
      lastTag = name;
    }
  }
}

}  // namespace

const IoTag* IoMap::find(std::string_view tag) const {
  const auto it = tags.find(tag);
  return it == tags.end() ? nullptr : &it->second;
}

const IoTag& IoMap::at(std::string_view tag) const {
  const IoTag* found = find(tag);
  if (found == nullptr) throw std::invalid_argument("unknown tag " + std::string(tag));
  return *found;
}

IoMapResult loadIoMap(std::istream& csv, std::span<const std::string_view> requiredTags) {
  IoMapResult result;
  std::string line;
  if (!std::getline(csv, line)) {
    result.errors.emplace_back("the IO map is empty");
    return result;
  }
  // Without this check a file that lost its header would silently lose its first tag.
  constexpr std::string_view kBom = "\xEF\xBB\xBF";
  std::string_view header = line;
  if (header.starts_with(kBom)) header.remove_prefix(kBom.size());
  if (!header.starts_with("Tag,Area,Addr,Type,Scale,Dir,")) {
    result.errors.emplace_back("line 1: expected header Tag,Area,Addr,Type,Scale,Dir,...");
  }

  for (int lineNo = 2; std::getline(csv, line); ++lineNo) {
    if (trim(line).empty()) continue;
    const auto cells = splitRow(line);
    IoTag tag;
    std::string error = parseTag(cells, tag);
    if (error.empty() && !result.map.tags.emplace(cells[0], std::move(tag)).second) {
      error = "duplicate tag " + std::string(cells[0]);
    }
    if (!error.empty()) result.errors.push_back("line " + std::to_string(lineNo) + ": " + error);
  }

  // getline also stops on a read error, which would pass off half a file as the whole map.
  if (csv.bad() || !csv.eof()) result.errors.emplace_back("read error before the end of the file");

  buildPollBlocks(result);
  for (const std::string_view tag : requiredTags) {
    if (result.map.find(tag) == nullptr) {
      result.errors.push_back("unknown tag " + std::string(tag));
    }
  }
  return result;
}

std::optional<std::int16_t> toInt16(const IoTag& tag, double value) {
  using Limits = std::numeric_limits<std::int16_t>;
  const double raw = std::round(value / tag.scale);
  // Written so that NaN is rejected too.
  if (!(raw >= Limits::min() && raw <= Limits::max())) return std::nullopt;
  return static_cast<std::int16_t>(raw);
}

}  // namespace aldex::common
