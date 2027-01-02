#include "aldex/tmc/WaferRobot.hpp"

#include "SaturatedMs.hpp"

#include <numeric>

namespace aldex::tmc {
namespace {

using Sequence = std::array<RobotStep, WaferRobot::kStepCount>;

// TMC-02 [1]: get under the wafer, lift it, pull back. Place lowers it instead.
constexpr Sequence kPick{RobotStep::Approach, RobotStep::LowerZ, RobotStep::Extend,
                         RobotStep::RaiseZ, RobotStep::Retract};
constexpr Sequence kPlace{RobotStep::Approach, RobotStep::RaiseZ, RobotStep::Extend,
                          RobotStep::LowerZ, RobotStep::Retract};
constexpr std::size_t kTransfer = 3;  // the wafer changes hands in this step
constexpr std::size_t kLast = WaferRobot::kStepCount - 1;

constexpr bool hasGate(Station s) { return s.type != StationType::Aligner; }

}  // namespace

RobotResult WaferRobot::pick(Station station, const RobotInputs& in) noexcept {
  if (const RobotResult r = checkReady(station, in); !r.accepted) return r;
  if (in.armHasWafer) return {.accepted = false, .reason = RobotReason::ArmOccupied};
  if (!in.stationHasWafer) return {.accepted = false, .reason = RobotReason::StationEmpty};
  start(Mode::Pick, station);
  return {.accepted = true};
}

RobotResult WaferRobot::place(Station station, const RobotInputs& in) noexcept {
  if (const RobotResult r = checkReady(station, in); !r.accepted) return r;
  if (!in.armHasWafer) return {.accepted = false, .reason = RobotReason::ArmEmpty};
  if (in.stationHasWafer) return {.accepted = false, .reason = RobotReason::StationOccupied};
  start(Mode::Place, station);
  return {.accepted = true};
}

RobotEvent WaferRobot::onTickMs(int dtMs, const RobotInputs& in) noexcept {
  if (mode_ == Mode::Idle || mode_ == Mode::Hold) return {};
  stepMs_[pos_] = addSaturated(stepMs_[pos_], dtMs);

  const bool picking = mode_ == Mode::Pick;
  const bool reached = in.reached == step();
  const bool armOut = reached && pos_ == kLast;
  if (hasGate(station_) && !in.gateOpen && !armOut)
    return hold(RobotAlarm::GateClosedDuringTransfer);
  if (in.motionTimeout && !reached) return hold(RobotAlarm::MotionTimeout);
  // Until the wafer changes hands, a pick needs a full station and a place an empty one.
  if (pos_ < kTransfer && in.stationHasWafer != picking)
    return hold(RobotAlarm::WaferPresenceMismatch);
  if (!reached) return {};

  // Checked after every step, so a wafer lost on the way is found too.
  const bool waferExpected = picking == (pos_ >= kTransfer);
  if (in.armHasWafer != waferExpected) return hold(RobotAlarm::WaferPresenceMismatch);

  RobotEvent event;
  if (pos_ == kTransfer) event.wafer = picking ? WaferMove::StationToArm : WaferMove::ArmToStation;
  if (pos_ == kLast) {
    mode_ = Mode::Idle;
    event.completed = true;
    event.closeGate = hasGate(station_);
  } else {
    ++pos_;
  }
  return event;
}

RobotStep WaferRobot::step() const noexcept {
  switch (mode_) {
    case Mode::Idle: return RobotStep::Idle;
    case Mode::Pick: return kPick[pos_];
    case Mode::Place: return kPlace[pos_];
    case Mode::Hold: return RobotStep::Hold;
  }
  return RobotStep::Hold;
}

int WaferRobot::totalMs() const noexcept {
  return std::accumulate(stepMs_.begin(), stepMs_.end(), 0, addSaturated);
}

RobotResult WaferRobot::checkReady(Station station, const RobotInputs& in) const noexcept {
  if (mode_ == Mode::Hold) return {.accepted = false, .reason = RobotReason::RobotHold};
  if (mode_ != Mode::Idle) return {.accepted = false, .reason = RobotReason::Busy};
  if (hasGate(station) && !in.gateOpen)
    return {.accepted = false, .reason = RobotReason::GateClosed};
  return {.accepted = true};
}

void WaferRobot::start(Mode mode, Station station) noexcept {
  mode_ = mode;
  station_ = station;
  pos_ = 0;
  stepMs_.fill(0);
}

RobotEvent WaferRobot::hold(RobotAlarm alarm) noexcept {
  mode_ = Mode::Hold;
  return {.alarm = alarm};
}

std::string_view toString(RobotStep s) noexcept {
  switch (s) {
    case RobotStep::Idle: return "IDLE";
    case RobotStep::Approach: return "APPROACH";
    case RobotStep::LowerZ: return "LOWER_Z";
    case RobotStep::RaiseZ: return "RAISE_Z";
    case RobotStep::Extend: return "EXTEND";
    case RobotStep::Retract: return "RETRACT";
    case RobotStep::Hold: return "HOLD";
  }
  return "?";
}

std::string_view toString(RobotReason r) noexcept {
  switch (r) {
    case RobotReason::None: return "NONE";
    case RobotReason::Busy: return "BUSY";
    case RobotReason::RobotHold: return "ROBOT_HOLD";
    case RobotReason::GateClosed: return "GATE_CLOSED";
    case RobotReason::StationEmpty: return "STATION_EMPTY";
    case RobotReason::StationOccupied: return "STATION_OCCUPIED";
    case RobotReason::ArmOccupied: return "ARM_OCCUPIED";
    case RobotReason::ArmEmpty: return "ARM_EMPTY";
  }
  return "?";
}

std::string_view toString(RobotAlarm a) noexcept {
  switch (a) {
    case RobotAlarm::None: return "NONE";
    case RobotAlarm::WaferPresenceMismatch: return "Wafer Presence Mismatch";
    case RobotAlarm::GateClosedDuringTransfer: return "Gate Closed During Transfer";
    case RobotAlarm::MotionTimeout: return "Motion Timeout";
  }
  return "?";
}

}  // namespace aldex::tmc
