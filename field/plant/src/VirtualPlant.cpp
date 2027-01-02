#include "aldex/plant/VirtualPlant.hpp"

#include <utility>

namespace aldex::plant {

PlantParams loadPlantParams(const std::filesystem::path& pmFile,
                            const std::filesystem::path& timingFile) {
  return {.heater = loadHeaterParams(pmFile)[0], .chamber = loadChamberParams(pmFile, timingFile)};
}

VirtualPlant::VirtualPlant(const PlantParams& params, std::uint64_t seed, FaultInjector faults)
    : faults_(std::move(faults)),
      heater_(params.heater, seed),
      throttle_(params.chamber.throttleStrokeMs),
      chamber_(params.chamber, seed),
      transfer_(params.transfer, seed) {
  publish();
}

void VirtualPlant::step() noexcept {
  const ModuleFaults faults = faults_.at(Module::Pm1, timeNs_);
  transfer_.step(in_.transfer, {faults_.at(Module::Efem, timeNs_).robotTimeout,
                                faults_.at(Module::Vtm, timeNs_).robotTimeout});
  timeNs_ = nextTimeNs(timeNs_);
  heater_.step({.output = in_.heaterOn ? in_.heaterDuty : 0.0}, faults.heater);
  chamber_.step({.mfcSetSccm = in_.mfcSetSccm,
                 .purgeOpen = in_.purgeOpen,
                 .aldOpen = in_.aldOpen,
                 .throttlePct = throttle_.positionPct(),
                 .pumpOn = true},
                faults.chamber);
  throttle_.step(in_.throttlePct);
  publish();
}

void VirtualPlant::publish() noexcept {
  out_.heaterC = heater_.sensorC();
  out_.heaterSensorBreak = heater_.sensorBreak();
  out_.chamberTorr = chamber_.pressureTorr();
  out_.throttlePct = throttle_.positionPct();
  out_.gateClosed = !in_.gateOpen;
  out_.aldClosed = {!chamber_.aldValve(0).isOpen(), !chamber_.aldValve(1).isOpen()};
  out_.transfer = transfer_.read();
}

}  // namespace aldex::plant
