#include "aldex/common/IoMap.hpp"

namespace aldex::common {
const IoTag* IoMap::find(std::string_view) const { return nullptr; }
IoMapResult loadIoMap(std::istream&, std::span<const std::string_view>) { return {}; }
std::optional<std::int16_t> toInt16(const IoTag&, double) { return 0; }
}  // namespace aldex::common
