#include "aldex/plc/VirtualField.hpp"

#include <utility>

namespace aldex::plc {

VirtualField::VirtualField(const common::IoMap& map, InterlockTable interlocks,
                           plant::FaultInjector faults)
    : plant_(std::move(faults)), plc_(map, std::move(interlocks)) {}

void VirtualField::scan() {
  for (int step = 0; step < kStepsPerScan; ++step) plant_.step();
  plc_.scan(plant_);
}

}  // namespace aldex::plc
