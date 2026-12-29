#pragma once
// PLC device memory. The Soft PLC owns the real one; the PC keeps a copy of it as its IO image.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "aldex/common/IoMap.hpp"

namespace aldex::common {

class PlcMemory {
public:
  static constexpr std::size_t kSize = 65'536;  // addresses per area

  // D area.
  [[nodiscard]] std::span<std::uint16_t> words() noexcept { return d_; }
  [[nodiscard]] std::span<const std::uint16_t> words() const noexcept { return d_; }

  // M, X, Y areas. D has no bits: the span is empty.
  [[nodiscard]] std::span<bool> bits(IoArea area) noexcept;
  [[nodiscard]] std::span<const bool> bits(IoArea area) const noexcept;

private:
  std::array<std::uint16_t, kSize> d_{};
  std::array<bool, kSize> m_{};
  std::array<bool, kSize> x_{};
  std::array<bool, kSize> y_{};
};

// Engineering value <-> device memory. The PLC and the PC share these, so both sides agree on scale
// and word order (REAL32: low word first, as in MELSEC). A bit is 0.0 or 1.0.
[[nodiscard]] double loadTag(const PlcMemory& memory, const IoTag& tag);
// False if the value does not fit the type; memory is left unchanged.
[[nodiscard]] bool storeTag(PlcMemory& memory, const IoTag& tag, double value);

}  // namespace aldex::common
