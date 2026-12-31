#include "aldex/pmc/TagService.hpp"

#include <cstddef>

namespace aldex::pmc {

using common::IoArea;
using common::PlcStatus;

PlcStatus TagService::poll() {
  for (const common::PollBlock& block : map_.pollBlocks) {
    const auto start = static_cast<std::size_t>(block.start);
    const auto count = static_cast<std::size_t>(block.count);
    const PlcStatus status =
        block.area == IoArea::D
            ? driver_.readWords(block.area, block.start, image_.words().subspan(start, count))
            : driver_.readBits(block.area, block.start,
                               image_.bits(block.area).subspan(start, count));
    if (status != PlcStatus::Ok) return status;
  }
  return PlcStatus::Ok;
}

double TagService::value(std::string_view tag) const {
  return common::loadTag(image_, map_.at(tag));
}

bool TagService::fits(std::string_view name, double value) const {
  const common::IoTag& tag = map_.at(name);
  return tag.type != common::IoType::Int16 || common::toInt16(tag, value).has_value();
}

bool TagService::write(std::string_view name, double value) {
  const common::IoTag& tag = map_.at(name);
  const double before = common::loadTag(image_, tag);
  if (!common::storeTag(image_, tag, value)) return false;
  const auto start = static_cast<std::size_t>(tag.addr);
  const auto count = static_cast<std::size_t>(tag.length());
  const PlcStatus status =
      tag.area == IoArea::D
          ? driver_.writeWords(tag.area, tag.addr, image_.words().subspan(start, count))
          : driver_.writeBits(tag.area, tag.addr, image_.bits(tag.area).subspan(start, count));
  if (status == PlcStatus::Ok) return true;
  (void)common::storeTag(image_, tag, before);  // fits: it was read from the image
  return false;
}

bool TagService::writeWords(std::string_view name, std::span<const std::uint16_t> words) {
  const common::IoTag& tag = map_.at(name);
  return driver_.writeWords(tag.area, tag.addr, words) == PlcStatus::Ok;
}

void TagService::forget(std::string_view name) {
  (void)common::storeTag(image_, map_.at(name), 0.0);  // 0 fits every type
}

}  // namespace aldex::pmc
