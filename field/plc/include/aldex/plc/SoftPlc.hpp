#pragma once
// Soft PLC, one 1 ms scan at a time (PLC-01): copy all inputs, run the logic, write all outputs.
// Only PM1 is wired. The interlocks already know the whole tool.

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"

namespace aldex::plc {

class SoftPlc {
public:
  // Throws std::invalid_argument if the map lacks a tag the PLC uses. map must outlive the PLC.
  // A bad interlock table does not throw: the PLC runs with its dangerous outputs off.
  SoftPlc(const common::IoMap& map, InterlockTable interlocks);

  // One 1 ms scan: the three steps below, in order.
  void scan(plant::VirtualPlant& plant);

  // 1. Input scan. The logic sees this copy only, so an input cannot change halfway.
  void readInputs(const plant::PlantOutputs& in);
  // 2. Logic, then the hard interlocks as its last step.
  void execute();
  // 3. The output image that scan() hands to the plant in one write.
  [[nodiscard]] const plant::PlantInputs& outputs() const noexcept { return out_; }

  // What a PC sees through its driver.
  [[nodiscard]] common::PlcMemory& memory() noexcept { return memory_; }

private:
  common::PlcMemory memory_;
  const common::IoTag& heaterPv_;
  const common::IoTag& heaterSv_;
  const common::IoTag& pressure_;
  const common::IoTag& gateClosed_;
  const common::IoTag& gateOpen_;
  const common::IoTag& ald1Open_;
  const common::IoTag& ald2Open_;
  const common::IoTag& blockedId_;

  InterlockInputs in_;
  Interlocks interlocks_;
  plant::PlantInputs out_;
};

}  // namespace aldex::plc
