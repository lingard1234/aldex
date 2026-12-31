#include "aldex/plc/VirtualField.hpp"

#include <utility>

namespace aldex::plc {

VirtualField::VirtualField(const common::IoMap& map, InterlockTable interlocks)
    : plc_(map, std::move(interlocks)) {}

void VirtualField::scan() {
  plant_.step();
  plc_.scan(plant_);
}

}  // namespace aldex::plc
