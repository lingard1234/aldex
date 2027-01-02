#pragma once
// Soft PLC, one 1 ms scan at a time (PLC-01): copy all inputs, run the logic, write all outputs.
// PM1, the robots and the load locks are wired. The interlocks already know the whole tool.

#include <array>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/HeaterControl.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/PressureControl.hpp"
#include "aldex/plc/PulseSequencer.hpp"
#include "aldex/plc/TransferIo.hpp"

namespace aldex::plc {

class SoftPlc {
public:
  // Throws std::invalid_argument if the map lacks a tag the PLC uses or the pulse table does not
  // fit behind its tag. map must outlive the PLC. A bad interlock table does not throw: the PLC
  // runs with its dangerous outputs off.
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
  // The pulse log. Not in the PC's registers yet.
  [[nodiscard]] const PulseSequencer& pulses() const noexcept { return sequencer_; }

private:
  [[nodiscard]] PulseSequencer::In pulseInputs() const;
  [[nodiscard]] PressureControl::In pressureInputs() const;

  // The registers of one point of the gain table.
  struct GainTags {
    const common::IoTag& torr;
    const common::IoTag& kp;
    const common::IoTag& ki;
  };

  common::PlcMemory memory_;
  const common::IoTag& heaterPv_;
  const common::IoTag& heaterSv_;
  const common::IoTag& pressure_;
  const common::IoTag& gateClosed_;
  const common::IoTag& gateOpen_;
  const common::IoTag& ald1Open_;
  const common::IoTag& ald2Open_;
  const common::IoTag& blockedId_;
  const common::IoTag& pulseTable_;
  const common::IoTag& pulseStart_;
  const common::IoTag& pulseAbort_;
  const common::IoTag& pulseDone_;
  const common::IoTag& pulseState_;
  const common::IoTag& pulseAlarm_;
  const common::IoTag& pulseCycle_;
  const common::IoTag& pulseStep_;
  const common::IoTag& ald1OpenLead_;
  const common::IoTag& ald1CloseLead_;
  const common::IoTag& ald2OpenLead_;
  const common::IoTag& ald2CloseLead_;
  const common::IoTag& mfcAFlow_;
  const common::IoTag& mfcBFlow_;
  const common::IoTag& throttle_;
  const common::IoTag& throttlePv_;
  const common::IoTag& pressureSv_;
  std::array<GainTags, PressureControl::kGainPoints> pressureGains_;

  TransferIo transfer_;
  InterlockInputs in_;
  PulseSequencer sequencer_;
  HeaterControl heater_;
  PressureControl pressureLoop_;
  Interlocks interlocks_;
  plant::PlantInputs out_;
};

}  // namespace aldex::plc
