#include "aldex/plc/SoftPlc.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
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
      pulseTable_(map.at("PM1.Pulse.Table")),
      pulseStart_(map.at("PM1.Pulse.Start")),
      pulseAbort_(map.at("PM1.Pulse.Abort")),
      pulseDone_(map.at("PM1.Pulse.Done")),
      pulseState_(map.at("PM1.Pulse.State")),
      pulseAlarm_(map.at("PM1.Pulse.Alarm")),
      pulseCycle_(map.at("PM1.Pulse.Cycle")),
      pulseStep_(map.at("PM1.Pulse.Step")),
      ald1OpenLead_(map.at("PM1.Valve.ALD1.OpenLead")),
      ald1CloseLead_(map.at("PM1.Valve.ALD1.CloseLead")),
      ald2OpenLead_(map.at("PM1.Valve.ALD2.OpenLead")),
      ald2CloseLead_(map.at("PM1.Valve.ALD2.CloseLead")),
      mfcAFlow_(map.at("PM1.MFC.A.FlowSV")),
      mfcBFlow_(map.at("PM1.MFC.B.FlowSV")),
      throttle_(map.at("PM1.Throttle.PositionSV")),
      alarmNumber_(map.at("PC.Alarm.Number")),
      chamberCommand_(map.at("PM1.Command.Number")),
      transferCommand_(map.at("TMC.Command.Number")),
      transfer_(map),
      interlocks_(std::move(interlocks)) {
  // PM2 and PM3 do not exist yet and nothing can open them. Without this their
  // missing switches would keep the PM1 gate shut (IL-09). Remove each one when it is wired.
  in_.closed.fill(true);
  if (pulseTable_.area != common::IoArea::D ||
      static_cast<std::size_t>(pulseTable_.addr) + common::kStepTableWords >
          common::PlcMemory::kSize) {
    throw std::invalid_argument("PM1.Pulse.Table does not fit in the D area");
  }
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

  transfer_.read(in.transfer, memory_, in_);

  frame_.heaterC = static_cast<float>(in.heaterC);
  frame_.chamberTorr = static_cast<float>(in.chamberTorr);
  frame_.tmTorr = static_cast<float>(in.tmTorr);
  frame_.bits = 0;
  mark(in.heaterSensorBreak, common::kSensorBreak);
  mark(in.gateClosed, common::kGateClosed);
  mark(in.aldClosed[0], common::kAld1Closed);
  mark(in.aldClosed[1], common::kAld2Closed);
  mark(in.transfer.pm1Wafer, common::kWaferPresent);
  mark(in.transfer.robots[0].motionTimeout, common::kAtmTimeout);
  mark(in.transfer.robots[1].motionTimeout, common::kVtmTimeout);

  // For the PC. A value the register cannot hold leaves the old one, the interlocks use in_.
  (void)common::storeTag(memory_, heaterPv_, in.heaterC);
  (void)common::storeTag(memory_, pressure_, in.chamberTorr);
  (void)common::storeTag(memory_, gateClosed_, in.gateClosed ? 1.0 : 0.0);
}

PulseSequencer::In SoftPlc::pulseInputs() const {
  const auto ms = [this](const common::IoTag& tag) {
    return static_cast<std::int32_t>(common::loadTag(memory_, tag));
  };
  return {.start = common::loadTag(memory_, pulseStart_) != 0.0,
          .abort = common::loadTag(memory_, pulseAbort_) != 0.0,
          .table = memory_.words()
                       .subspan(static_cast<std::size_t>(pulseTable_.addr))
                       .first<common::kStepTableWords>(),
          .leads = {ValveLead{.openMs = ms(ald1OpenLead_), .closeMs = ms(ald1CloseLead_)},
                    ValveLead{.openMs = ms(ald2OpenLead_), .closeMs = ms(ald2CloseLead_)}},
          .closed = {in_.closed[at(Output::Pm1Ald1)], in_.closed[at(Output::Pm1Ald2)]}};
}

void SoftPlc::execute() {
  std::uint16_t valves = sequencer_.execute(pulseInputs());
  // The interlocks come last in a scan, so this is their answer from the scan before.
  const bool heaterCutOff = interlocks_.blockedBy(Output::Pm1Heater) != 0;
  const double duty = heater_.execute(common::loadTag(memory_, heaterSv_),
                                      in_.analog[at(Analog::Pm1HeaterC)], heaterCutOff);

  // The PC may move an ALD valve by hand only when no table owns it, and not after a run that
  // failed.
  const bool byHand =
      sequencer_.state() == PulseState::Idle || sequencer_.state() == PulseState::Done;
  OutputBits requested{};
  requested[at(Output::Pm1Gate)] = common::loadTag(memory_, gateOpen_) != 0.0;
  requested[at(Output::Pm1Ald1)] =
      (valves & common::kValveAld1) != 0 || (byHand && common::loadTag(memory_, ald1Open_) != 0.0);
  requested[at(Output::Pm1Ald2)] =
      (valves & common::kValveAld2) != 0 || (byHand && common::loadTag(memory_, ald2Open_) != 0.0);
  transfer_.request(memory_, requested);
  requested[at(Output::Pm1Heater)] = true;  // no heater switch: the setpoint is the command

  // Hard interlocks. After this an output may only be turned off.
  const OutputBits& on = interlocks_.apply(in_, requested);
  for (std::size_t o = 0; o < kOutputCount; ++o) {
    const int id = interlocks_.blockedBy(static_cast<Output>(o));
    if (id != 0) (void)common::storeTag(memory_, blockedId_, id);
  }
  const bool ranBefore = sequencer_.state() == PulseState::Running;
  valves = sequencer_.confirm(
      {interlocks_.blockedBy(Output::Pm1Ald1), interlocks_.blockedBy(Output::Pm1Ald2)});
  const bool stopped = ranBefore && sequencer_.state() != PulseState::Running;
  const std::array<double, 2> n2Sccm{common::loadTag(memory_, mfcAFlow_),
                                     common::loadTag(memory_, mfcBFlow_)};
  // Before the first table nothing else opens the purge valves, and idle purge has to flow.
  const bool noTableYet = sequencer_.state() == PulseState::Idle;
  out_ = {.heaterDuty = on[at(Output::Pm1Heater)] ? duty : 0.0,
          .heaterOn = on[at(Output::Pm1Heater)],
          .gateOpen = on[at(Output::Pm1Gate)],
          .aldOpen = {on[at(Output::Pm1Ald1)] && !stopped, on[at(Output::Pm1Ald2)] && !stopped},
          .purgeOpen = {(valves & common::kValvePurgeA) != 0 || (noTableYet && n2Sccm[0] > 0.0),
                        (valves & common::kValvePurgeB) != 0 || (noTableYet && n2Sccm[1] > 0.0)},
          .mfcSetSccm = n2Sccm,
          .throttlePct = common::loadTag(memory_, throttle_),
          .transfer = transfer_.outputs(memory_, on)};

  (void)common::storeTag(memory_, pulseDone_, sequencer_.state() == PulseState::Done ? 1.0 : 0.0);
  (void)common::storeTag(memory_, pulseState_, static_cast<double>(sequencer_.state()));
  (void)common::storeTag(memory_, pulseAlarm_, static_cast<double>(sequencer_.alarm()));
  (void)common::storeTag(memory_, pulseCycle_, sequencer_.cyclesDone());
  (void)common::storeTag(memory_, pulseStep_, sequencer_.step());
  record();
}

void SoftPlc::record() noexcept {
  const auto number = [this](const common::IoTag& tag) {
    return static_cast<std::int16_t>(common::loadTag(memory_, tag));
  };
  ++frame_.ms;
  frame_.heaterSetC = static_cast<float>(common::loadTag(memory_, heaterSv_));
  frame_.heaterDuty = static_cast<float>(out_.heaterDuty);
  frame_.throttlePct = static_cast<float>(out_.throttlePct);
  frame_.mfcSetSccm = {static_cast<float>(out_.mfcSetSccm[0]),
                       static_cast<float>(out_.mfcSetSccm[1])};
  mark(out_.heaterOn, common::kHeaterOn);
  mark(out_.gateOpen, common::kGateOut);
  mark(out_.aldOpen[0], common::kAld1Out);
  mark(out_.aldOpen[1], common::kAld2Out);
  mark(out_.purgeOpen[0], common::kPurgeAOut);
  mark(out_.purgeOpen[1], common::kPurgeBOut);
  frame_.interlockId = 0;
  for (std::size_t o = 0; o < kOutputCount && frame_.interlockId == 0; ++o) {
    frame_.interlockId = static_cast<std::int16_t>(interlocks_.blockedBy(static_cast<Output>(o)));
  }
  frame_.pulseState = static_cast<std::int16_t>(sequencer_.state());
  frame_.pulseCycle = static_cast<std::int16_t>(sequencer_.cyclesDone());
  frame_.pulseStep = static_cast<std::int16_t>(sequencer_.step());
  frame_.alarm = number(alarmNumber_);
  frame_.chamberCommand = number(chamberCommand_);
  frame_.transferCommand = number(transferCommand_);
  blackBox_->push(frame_);
}

void SoftPlc::mark(bool on, std::uint16_t bit) noexcept {
  if (on) frame_.bits |= bit;
}

}  // namespace aldex::plc
