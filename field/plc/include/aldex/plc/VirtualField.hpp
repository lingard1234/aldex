#pragma once
// Plant and Soft PLC in virtual time (PLT-04): one thread, a fixed order and no clock, so the same
// inputs always give the same bits.

#include <cstdint>

#include "aldex/common/IoMap.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/SoftPlc.hpp"

namespace aldex::plc {

class VirtualField {
public:
  static constexpr int kStepsPerScan = 10;  // 0.1 ms plant step, 1 ms scan

  // Throws like SoftPlc. map must outlive the field. faults happen in the plant.
  VirtualField(const common::IoMap& map, InterlockTable interlocks,
               plant::FaultInjector faults = {},
               const plant::TransferModel& transfer = plant::TransferModel());

  // 1 ms: 10 plant steps, then one PLC scan.
  void scan();

  // Simulation time since the start.
  [[nodiscard]] std::int64_t nowNs() const noexcept { return plant_.timeNs(); }
  [[nodiscard]] const plant::VirtualPlant& plant() const noexcept { return plant_; }
  // For RealtimeLoop, which steps the plant itself.
  [[nodiscard]] plant::VirtualPlant& plant() noexcept { return plant_; }
  [[nodiscard]] SoftPlc& plc() noexcept { return plc_; }

private:
  plant::VirtualPlant plant_;
  SoftPlc plc_;
};

}  // namespace aldex::plc
