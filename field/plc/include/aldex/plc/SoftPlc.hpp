#pragma once
// Soft PLC. The skeleton has the scan order only: read inputs, run logic, write outputs.
// NO HARD INTERLOCK YET (PLC-03, W3), so no valve or gate output is connected to the plant.

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/VirtualPlant.hpp"

namespace aldex::plc {

class SoftPlc {
public:
  // Throws std::invalid_argument if the map lacks a tag the PLC uses. map must outlive the PLC.
  explicit SoftPlc(const common::IoMap& map);

  // One 1 ms scan.
  void scan(plant::VirtualPlant& plant);

  // What a PC sees through its driver.
  [[nodiscard]] common::PlcMemory& memory() noexcept { return memory_; }

private:
  common::PlcMemory memory_;
  const common::IoTag& heaterPv_;
  const common::IoTag& heaterSv_;
  const common::IoTag& pressure_;
  const common::IoTag& gateClosed_;
};

}  // namespace aldex::plc
