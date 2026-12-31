#pragma once
// Tag names above, driver below. Logic reads the IO image, never the PLC directly.
// PIF-03 (W3) adds the polling groups, the write queue and the Stale flag here.

#include <cstdint>
#include <span>
#include <string_view>

#include "aldex/common/IPlcDriver.hpp"
#include "aldex/common/PlcMemory.hpp"

namespace aldex::pmc {

class TagService {
public:
  // map and driver must outlive the service.
  TagService(const common::IoMap& map, common::IPlcDriver& driver) : map_(map), driver_(driver) {}

  // Refreshes the image, one request per block. On failure the old values stay.
  [[nodiscard]] common::PlcStatus poll();

  // All throw std::invalid_argument for a tag that is not in the map.
  [[nodiscard]] double value(std::string_view tag) const;
  // Whether the tag can hold the value at all, to check setpoints at start.
  [[nodiscard]] bool fits(std::string_view tag, double value) const;
  // False if the value does not fit the tag or the PLC did not take it. The image then keeps the
  // old value, so it never shows something the PLC does not have.
  [[nodiscard]] bool write(std::string_view tag, double value);
  // A block of D registers from the address of the tag on, in one request. The image is not
  // changed: the PC only writes such blocks and never reads them back.
  [[nodiscard]] bool writeWords(std::string_view tag, std::span<const std::uint16_t> words);
  // The image reads 0 until the next successful poll. For values that belong to something that is
  // over. The PLC is not written.
  void forget(std::string_view tag);

private:
  const common::IoMap& map_;
  common::IPlcDriver& driver_;
  common::PlcMemory image_;
};

}  // namespace aldex::pmc
