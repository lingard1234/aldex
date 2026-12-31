#include "aldex/tmc/LoadLock.hpp"

#include "SaturatedMs.hpp"

namespace aldex::tmc {

LoadLockResult LoadLock::pump(const LoadLockInputs& in) noexcept {
  if (s_ == LoadLockState::Pumping || s_ == LoadLockState::Venting)
    return {.accepted = false, .reason = LoadLockReason::Busy};
  if (!in.atmDoorClosed) return {.accepted = false, .reason = LoadLockReason::AtmDoorOpen};
  start(LoadLockState::Pumping, in);
  return {.accepted = true};
}

LoadLockResult LoadLock::vent(const LoadLockInputs& in) noexcept {
  if (s_ == LoadLockState::Pumping || s_ == LoadLockState::Venting)
    return {.accepted = false, .reason = LoadLockReason::Busy};
  if (!in.vacuumGateClosed) return {.accepted = false, .reason = LoadLockReason::VacuumGateOpen};
  start(LoadLockState::Venting, in);
  return {.accepted = true};
}

LoadLockEvent LoadLock::onTickMs(int dtMs, const LoadLockInputs& in) noexcept {
  switch (s_) {
    case LoadLockState::Pumping:
      elapsedMs_ = addSaturated(elapsedMs_, dtMs);
      return tickPumping(dtMs, in);

    case LoadLockState::Venting:
      elapsedMs_ = addSaturated(elapsedMs_, dtMs);
      if (!in.vacuumGateClosed) {
        s_ = LoadLockState::Hold;
        return {.alarm = LoadLockAlarm::DoorOpened};
      }
      if (in.pressureTorr >= p_.atmosphereTorr) {
        s_ = LoadLockState::Atm;
        return {.completed = true};
      }
      return {};

    case LoadLockState::Atm:
    case LoadLockState::Vacuum:
    case LoadLockState::Hold: return {};  // left by command only
  }
  return {};
}

LoadLockEvent LoadLock::tickPumping(int dtMs, const LoadLockInputs& in) noexcept {
  if (!in.atmDoorClosed) {
    s_ = LoadLockState::Hold;
    return {.alarm = LoadLockAlarm::DoorOpened};
  }
  // Latched, so noise around the limit does not make the two valves chatter.
  if (in.pressureTorr <= p_.softPumpEndTorr) softStage_ = false;

  // Written so that a NaN reading counts as "not reached".
  const bool belowTarget = in.pressureTorr < p_.vacuumTorr;
  belowTargetMs_ = belowTarget ? belowTargetMs_ + dtMs : 0;
  if (belowTargetMs_ >= p_.stableMs) {
    s_ = LoadLockState::Vacuum;
    return {.completed = true};
  }
  // The limit is for reaching the target: a chamber already below it may finish the stable time.
  if (!belowTarget && elapsedMs_ >= p_.pumpTimeoutMs) {
    s_ = LoadLockState::Hold;
    return {.alarm = LoadLockAlarm::PumpdownTimeout};
  }
  return {};
}

LoadLockOutputs LoadLock::outputs() const noexcept {
  const bool pumping = s_ == LoadLockState::Pumping;
  return {.softPumpValve = pumping && softStage_,
          .roughValve = pumping && !softStage_,
          .ventValve = s_ == LoadLockState::Venting};
}

void LoadLock::start(LoadLockState s, const LoadLockInputs& in) noexcept {
  s_ = s;
  // An unreadable (NaN) pressure starts slowly.
  softStage_ = p_.softPump && !(in.pressureTorr <= p_.softPumpEndTorr);
  elapsedMs_ = 0;
  belowTargetMs_ = 0;
}

std::string_view toString(LoadLockState s) noexcept {
  switch (s) {
    case LoadLockState::Atm: return "ATM";
    case LoadLockState::Pumping: return "PUMPING";
    case LoadLockState::Vacuum: return "VACUUM";
    case LoadLockState::Venting: return "VENTING";
    case LoadLockState::Hold: return "HOLD";
  }
  return "?";
}

std::string_view toString(LoadLockReason r) noexcept {
  switch (r) {
    case LoadLockReason::None: return "NONE";
    case LoadLockReason::Busy: return "BUSY";
    case LoadLockReason::AtmDoorOpen: return "ATM_DOOR_OPEN";
    case LoadLockReason::VacuumGateOpen: return "VACUUM_GATE_OPEN";
  }
  return "?";
}

std::string_view toString(LoadLockAlarm a) noexcept {
  switch (a) {
    case LoadLockAlarm::None: return "NONE";
    case LoadLockAlarm::PumpdownTimeout: return "Pumpdown Timeout";
    case LoadLockAlarm::DoorOpened: return "Load Lock Door Opened";
  }
  return "?";
}

}  // namespace aldex::tmc
