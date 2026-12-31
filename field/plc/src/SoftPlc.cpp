#include "aldex/plc/SoftPlc.hpp"

#include <limits>
#include <utility>

namespace aldex::plc {

SoftPlc::SoftPlc(const common::IoMap& map, InterlockTable interlocks)
    : heaterPv_(map.at("PM1.Heater.TempPV")),
      heaterSv_(map.at("PM1.Heater.TempSV")),
      pressure_(map.at("PM1.Chamber.Pressure")),
      gateClosed_(map.at("PM1.Gate.Closed")),
      gateOpen_(map.at("PM1.Gate.Open")),
      ald1Open_(map.at("PM1.Valve.ALD1.Open")),
      ald2Open_(map.at("PM1.Valve.ALD2.Open")),
      blockedId_(map.at("PLC.Interlock.LastId")),
      interlocks_(std::move(interlocks)) {
  // PM2, PM3 and the load locks do not exist yet and nothing can open them. Without this their
  // missing switches would keep the PM1 gate shut (IL-09). Remove each one when it is wired.
  in_.closed.fill(true);
}

void SoftPlc::scan(plant::VirtualPlant& plant) {
  readInputs(plant.read());
  execute();
  plant.write(out_);
}

void SoftPlc::readInputs(const plant::PlantOutputs& in) {
  in_.closed[at(Output::Pm1Gate)] = in.gateClosed;
  in_.closed[at(Output::Pm1Ald1)] = in.aldClosed[0];
  in_.closed[at(Output::Pm1Ald2)] = in.aldClosed[1];
  in_.analog[at(Analog::TmTorr)] = in.tmTorr;
  in_.analog[at(Analog::Pm1Torr)] = in.chamberTorr;
  in_.analog[at(Analog::Pm1HeaterC)] =
      in.heaterSensorBreak ? std::numeric_limits<double>::quiet_NaN() : in.heaterC;

  // For the PC. A value the register cannot hold leaves the old one, the interlocks use in_.
  (void)common::storeTag(memory_, heaterPv_, in.heaterC);
  (void)common::storeTag(memory_, pressure_, in.chamberTorr);
  (void)common::storeTag(memory_, gateClosed_, in.gateClosed ? 1.0 : 0.0);
}

void SoftPlc::execute() {
  // Pulse table (PLC-04) and PID (PLC-05) go here.
  OutputBits requested{};
  requested[at(Output::Pm1Gate)] = common::loadTag(memory_, gateOpen_) != 0.0;
  requested[at(Output::Pm1Ald1)] = common::loadTag(memory_, ald1Open_) != 0.0;
  requested[at(Output::Pm1Ald2)] = common::loadTag(memory_, ald2Open_) != 0.0;
  requested[at(Output::Pm1Heater)] = true;  // no heater switch: the setpoint is the command

  // Hard interlocks. Nothing may change an output after this.
  const OutputBits& on = interlocks_.apply(in_, requested);
  for (std::size_t o = 0; o < kOutputCount; ++o) {
    const int id = interlocks_.blockedBy(static_cast<Output>(o));
    if (id != 0) (void)common::storeTag(memory_, blockedId_, id);
  }
  out_ = {.heaterSetC = common::loadTag(memory_, heaterSv_),
          .heaterOn = on[at(Output::Pm1Heater)],
          .gateOpen = on[at(Output::Pm1Gate)],
          .aldOpen = {on[at(Output::Pm1Ald1)], on[at(Output::Pm1Ald2)]}};
}

}  // namespace aldex::plc
