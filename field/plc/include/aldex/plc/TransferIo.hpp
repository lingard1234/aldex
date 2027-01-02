#pragma once
// Robots and load locks as the Soft PLC sees them. The PLC only passes them on: the sequence is the
// TMC's. Doors and gates go through the hard interlocks like every dangerous output.

#include <array>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/TransferModel.hpp"
#include "aldex/plc/Interlocks.hpp"

namespace aldex::plc {

class TransferIo {
public:
  // Throws std::invalid_argument if the map lacks a tag. map must outlive this.
  explicit TransferIo(const common::IoMap& map);

  // Input scan: sensors to the PC registers and to the interlocks.
  void read(const plant::TransferOutputs& in, common::PlcMemory& memory,
            InterlockInputs& interlocks) const;
  // Doors and gates the PC asks for.
  void request(const common::PlcMemory& memory, OutputBits& requested) const;
  // on: what the interlocks left of the request.
  [[nodiscard]] plant::TransferInputs outputs(const common::PlcMemory& memory,
                                              const OutputBits& on) const;

private:
  struct RobotTags {
    std::array<const common::IoTag*, plant::kAxes> target;
    std::array<const common::IoTag*, plant::kAxes> position;
    const common::IoTag* wafer;
    const common::IoTag* timeout;
  };
  struct LoadLockTags {
    const common::IoTag* pressure;
    const common::IoTag* doorClosed;
    const common::IoTag* gateClosed;
    const common::IoTag* wafer;
    const common::IoTag* doorOpen;
    const common::IoTag* gateOpen;
    const common::IoTag* rough;
    const common::IoTag* softPump;
    const common::IoTag* vent;
  };

  std::array<RobotTags, 2> robots_;
  std::array<LoadLockTags, 2> loadLocks_;
  std::array<const common::IoTag*, 2> slotMap_;
  const common::IoTag* pm1Wafer_;
};

}  // namespace aldex::plc
