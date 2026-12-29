#pragma once
// PIF-02: the only place that knows how to talk to a PLC. Everything above uses tag names.
// Failures come back as a status, never as an exception; reconnecting is the caller's decision.

#include <cstdint>
#include <span>

#include "aldex/common/IoMap.hpp"

namespace aldex::common {

enum class PlcStatus { Ok, NotConnected, BadAddress };

class IPlcDriver {
public:
  IPlcDriver() = default;
  IPlcDriver(const IPlcDriver&) = delete;
  IPlcDriver& operator=(const IPlcDriver&) = delete;
  IPlcDriver(IPlcDriver&&) = delete;
  IPlcDriver& operator=(IPlcDriver&&) = delete;
  virtual ~IPlcDriver() = default;

  [[nodiscard]] virtual PlcStatus connect() = 0;
  // The span length is the number of addresses.
  [[nodiscard]] virtual PlcStatus readWords(IoArea area, int start,
                                            std::span<std::uint16_t> out) = 0;
  [[nodiscard]] virtual PlcStatus writeWords(IoArea area, int start,
                                             std::span<const std::uint16_t> values) = 0;
  [[nodiscard]] virtual PlcStatus readBits(IoArea area, int start, std::span<bool> out) = 0;
  [[nodiscard]] virtual PlcStatus writeBits(IoArea area, int start,
                                            std::span<const bool> values) = 0;
};

}  // namespace aldex::common
