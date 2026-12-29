#include "aldex/plc/SoftPlc.hpp"

namespace aldex::plc {

SoftPlc::SoftPlc(const common::IoMap& map)
    : heaterPv_(map.at("PM1.Heater.TempPV")),
      heaterSv_(map.at("PM1.Heater.TempSV")),
      pressure_(map.at("PM1.Chamber.Pressure")),
      gateClosed_(map.at("PM1.Gate.Closed")) {}

void SoftPlc::scan(plant::VirtualPlant& plant) {
  // 1. Input scan. An unrepresentable value keeps the previous one; PLC-01 adds a sensor fault.
  const plant::PlantOutputs& in = plant.read();
  (void)common::storeTag(memory_, heaterPv_, in.heaterC);
  (void)common::storeTag(memory_, pressure_, in.chamberTorr);
  (void)common::storeTag(memory_, gateClosed_, in.gateClosed ? 1.0 : 0.0);

  // 2. Logic: pulse table (PLC-04) and PID (PLC-05) go here.
  // 3. Output scan. Hard interlocks (PLC-03) mask the outputs right before this write.
  plant.write({.heaterSetC = common::loadTag(memory_, heaterSv_)});
}

}  // namespace aldex::plc
