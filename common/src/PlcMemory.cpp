#include "aldex/common/PlcMemory.hpp"

#include <bit>
#include <cmath>

namespace aldex::common {

std::span<bool> PlcMemory::bits(IoArea area) noexcept {
  switch (area) {
    case IoArea::M: return m_;
    case IoArea::X: return x_;
    case IoArea::Y: return y_;
    case IoArea::D: break;
  }
  return {};
}

std::span<const bool> PlcMemory::bits(IoArea area) const noexcept {
  switch (area) {
    case IoArea::M: return m_;
    case IoArea::X: return x_;
    case IoArea::Y: return y_;
    case IoArea::D: break;
  }
  return {};
}

// The loader has already checked the address and that the type fits the area.
double loadTag(const PlcMemory& memory, const IoTag& tag) {
  const auto addr = static_cast<std::size_t>(tag.addr);
  switch (tag.type) {
    case IoType::Bit: return memory.bits(tag.area)[addr] ? 1.0 : 0.0;
    case IoType::Int16: return static_cast<std::int16_t>(memory.words()[addr]) * tag.scale;
    case IoType::Real32: {
      const std::uint32_t low = memory.words()[addr];
      const std::uint32_t high = memory.words()[addr + 1];
      return static_cast<double>(std::bit_cast<float>(low | (high << 16U))) * tag.scale;
    }
  }
  return 0.0;
}

bool storeTag(PlcMemory& memory, const IoTag& tag, double value) {
  const auto addr = static_cast<std::size_t>(tag.addr);
  switch (tag.type) {
    case IoType::Bit: memory.bits(tag.area)[addr] = value != 0.0; return true;
    case IoType::Int16: {
      const auto raw = toInt16(tag, value);
      if (!raw) return false;
      memory.words()[addr] = static_cast<std::uint16_t>(*raw);
      return true;
    }
    case IoType::Real32: {
      const auto raw = static_cast<float>(value / tag.scale);
      if (!std::isfinite(raw)) return false;
      const auto packed = std::bit_cast<std::uint32_t>(raw);
      memory.words()[addr] = static_cast<std::uint16_t>(packed & 0xFFFFU);
      memory.words()[addr + 1] = static_cast<std::uint16_t>(packed >> 16U);
      return true;
    }
  }
  return false;
}

}  // namespace aldex::common
