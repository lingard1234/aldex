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
      throttlePv_(map.at("PM1.Throttle.PositionPV")),
      pressureSv_(map.at("PM1.Chamber.PressureSV")),
      pressureGains_{{{.torr = map.at("PM1.Pressure.Gain1.Torr"),
                       .kp = map.at("PM1.Pressure.Gain1.Kp"),
                       .ki = map.at("PM1.Pressure.Gain1.Ki")},
                      {.torr = map.at("PM1.Pressure.Gain2.Torr"),
                       .kp = map.at("PM1.Pressure.Gain2.Kp"),
                       .ki = map.at("PM1.Pressure.Gain2.Ki")},
                      {.torr = map.at("PM1.Pressure.Gain3.Torr"),
                       .kp = map.at("PM1.Pressure.Gain3.Kp"),
                       .ki = map.at("PM1.Pressure.Gain3.Ki")}}},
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

  // For the PC. A value the register cannot hold leaves the old one, the interlocks use in_.
  (void)common::storeTag(memory_, heaterPv_, in.heaterC);
  (void)common::storeTag(memory_, pressure_, in.chamberTorr);
  (void)common::storeTag(memory_, throttlePv_, in.throttlePct);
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

PressureControl::In SoftPlc::pressureInputs() const {
  PressureControl::In in{.setTorr = common::loadTag(memory_, pressureSv_),
                         .pressureTorr = in_.analog[at(Analog::Pm1Torr)],
                         .positionPct = common::loadTag(memory_, throttle_)};
  for (std::size_t i = 0; i < in.gains.size(); ++i) {
    const GainTags& tags = pressureGains_[i];
    in.gains[i] = {.pv = common::loadTag(memory_, tags.torr),
                   .gains = {.kp = common::loadTag(memory_, tags.kp),
                             .ki = common::loadTag(memory_, tags.ki)}};
  }
  return in;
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
          .throttlePct = pressureLoop_.execute(pressureInputs()),
          .transfer = transfer_.outputs(memory_, on)};

  (void)common::storeTag(memory_, pulseDone_, sequencer_.state() == PulseState::Done ? 1.0 : 0.0);
  (void)common::storeTag(memory_, pulseState_, static_cast<double>(sequencer_.state()));
  (void)common::storeTag(memory_, pulseAlarm_, static_cast<double>(sequencer_.alarm()));
  (void)common::storeTag(memory_, pulseCycle_, sequencer_.cyclesDone());
  (void)common::storeTag(memory_, pulseStep_, sequencer_.step());
}

}  // namespace aldex::plc
