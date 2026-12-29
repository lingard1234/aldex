#pragma once
// Tag names above, driver below. Logic reads the IO image, never the PLC directly.
// PIF-03 (W3) adds the polling groups, the write queue and the Stale flag here.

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

  // All three throw std::invalid_argument for a tag that is not in the map.
  [[nodiscard]] double value(std::string_view tag) const;
  // Whether the tag can hold the value at all, to check setpoints at start.
  [[nodiscard]] bool fits(std::string_view tag, double value) const;
  // False if the value does not fit the tag or the PLC did not take it. The image then keeps the
  // old value, so it never shows something the PLC does not have.
  [[nodiscard]] bool write(std::string_view tag, double value);

private:
  const common::IoMap& map_;
  common::IPlcDriver& driver_;
  common::PlcMemory image_;
};

}  // namespace aldex::pmc
