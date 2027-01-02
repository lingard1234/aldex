#include "aldex/tmc/TmcController.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>

#include "SaturatedMs.hpp"

namespace aldex::tmc {
namespace {

constexpr std::string_view kNone = "NONE";
constexpr std::string_view kChamberWafer = "PM1.Wafer.Present";
constexpr std::string_view kChamberGateClosed = "PM1.Gate.Closed";
constexpr std::string_view kChamberGateOpen = "PM1.Gate.Open";
constexpr std::array<std::string_view, 2> kSlotMaps{"LP.SlotMap.1", "LP.SlotMap.2"};
constexpr int kSlotsPerWord = 13;
constexpr std::size_t kAtm = 0;
constexpr std::size_t kVtm = 1;

// The first word of text, which loses it.
std::string_view takeWord(std::string_view& text) {
  const std::string_view word = text.substr(0, text.find(' '));
  text.remove_prefix(std::min(word.size() + 1, text.size()));
  return word;
}

std::optional<Station> parseStation(std::string_view name) {
  if (name == "LLA") return Station{.type = StationType::LoadLock, .index = 0};
  if (name == "LLB") return Station{.type = StationType::LoadLock, .index = 1};
  if (name == "PM1") return Station{.type = StationType::ProcessModule, .index = 0};
  if (!name.starts_with("LP")) return std::nullopt;
  name.remove_prefix(2);
  int slot = 0;
  const char* end = name.data() + name.size();
  const auto [rest, error] = std::from_chars(name.data(), end, slot);
  if (error != std::errc{} || rest != end || slot < 1 || slot > kLoadPortSlots) return std::nullopt;
  return Station{.type = StationType::LoadPort, .index = slot - 1};
}

bool same(Station a, Station b) { return a.type == b.type && a.index == b.index; }

// The vacuum robot cannot leave the vacuum, the atmospheric one cannot enter it.
bool reaches(std::size_t arm, Station station) {
  if (station.type == StationType::LoadLock) return true;
  return (arm == kVtm) == (station.type == StationType::ProcessModule);
}

}  // namespace

TmcController::TmcController(pmc::TagService& tags, const Teaching& teaching)
    : tags_(tags), teaching_(teaching) {
  constexpr std::array<std::string_view, 2> kArms{"ATM", "VTM"};
  constexpr std::array<std::string_view, kAxes> kAxisNames{".R", ".Theta", ".Z"};
  for (std::size_t i = 0; i < arms_.size(); ++i) {
    Arm& arm = arms_.at(i);
    arm.name = kArms.at(i);
    const std::string name(arm.name);
    for (std::size_t a = 0; a < kAxes; ++a) {
      arm.positionTags.at(a) = name + std::string(kAxisNames.at(a)) + ".Position";
      arm.targetTags.at(a) = name + std::string(kAxisNames.at(a)) + ".Target";
    }
    arm.waferTag = name + ".Wafer.Present";
    arm.timeoutTag = name + ".Motion.Timeout";
  }
  constexpr std::array<std::string_view, 2> kLocks{"LLA", "LLB"};
  for (std::size_t i = 0; i < locks_.size(); ++i) {
    Lock& lock = locks_.at(i);
    lock.name = kLocks.at(i);
    const std::string name(lock.name);
    lock.pressureTag = name + ".Pressure";
    lock.doorClosedTag = name + ".Door.Closed";
    lock.gateClosedTag = name + ".Gate.Closed";
    lock.waferTag = name + ".Wafer.Present";
    lock.doorOpenTag = name + ".Door.Open";
    lock.gateOpenTag = name + ".Gate.Open";
    lock.roughTag = name + ".Valve.Rough.Open";
    lock.softPumpTag = name + ".Valve.SoftPump.Open";
    lock.ventTag = name + ".Valve.Vent.Open";
  }
}

TmcReply TmcController::handle(std::string_view command, std::string_view chamberGate) {
  const std::string_view verb = takeWord(command);
  if (verb == "MOVE") {
    const auto from = parseStation(takeWord(command));
    const auto to = parseStation(takeWord(command));
    if (!from || !to || !command.empty()) return {.reason = "UNKNOWN_STATION"};
    return move(*from, *to, chamberGate);
  }
  if (verb != "PUMP" && verb != "VENT") return {.reason = "UNKNOWN_COMMAND"};
  const auto station = parseStation(command);
  if (!station || station->type != StationType::LoadLock) return {.reason = "UNKNOWN_STATION"};
  return switchLock(static_cast<std::size_t>(station->index), verb == "PUMP");
}

TmcReply TmcController::move(Station from, Station to, std::string_view chamberGate) {
  const auto canDo = [&](std::size_t arm) { return reaches(arm, from) && reaches(arm, to); };
  if (same(from, to) || (!canDo(kAtm) && !canDo(kVtm))) return {.reason = "NOT_REACHABLE"};
  // Between the two load locks both could do it. The wafer stays in vacuum then.
  const std::size_t index = canDo(kVtm) ? kVtm : kAtm;
  Arm& arm = arms_.at(index);
  if (arm.phase == Phase::Hold) return {.reason = toString(RobotReason::RobotHold)};
  if (arm.phase != Phase::Idle) return {.reason = toString(RobotReason::Busy)};
  const LoadLockState ready = index == kVtm ? LoadLockState::Vacuum : LoadLockState::Atm;
  for (const Station s : {from, to}) {
    if (s.type == StationType::LoadLock &&
        locks_.at(static_cast<std::size_t>(s.index)).logic.state() != ready) {
      return {.reason = "LL_NOT_READY"};
    }
  }
  if (tags_.value(arm.waferTag) != 0.0) return {.reason = toString(RobotReason::ArmOccupied)};
  if (!hasWafer(from)) return {.reason = toString(RobotReason::StationEmpty)};
  if (hasWafer(to)) return {.reason = toString(RobotReason::StationOccupied)};
  const bool chamber =
      from.type == StationType::ProcessModule || to.type == StationType::ProcessModule;
  if (chamber && chamberGate != kNone) return {.reason = chamberGate};

  arm.from = from;
  arm.to = to;
  arm.elapsedMs = 0;
  arm.phase = Phase::OpenFrom;
  return {.accepted = true};
}

TmcReply TmcController::switchLock(std::size_t index, bool pump) {
  Lock& lock = locks_.at(index);
  // The sensors alone are not enough: a robot may be on its way with the gate still shut.
  if (inUse({.type = StationType::LoadLock, .index = static_cast<int>(index)})) {
    return {.reason = "STATION_BUSY"};
  }
  const LoadLockInputs in = lockInputs(lock);
  const LoadLockResult result = pump ? lock.logic.pump(in) : lock.logic.vent(in);
  if (result.accepted) lock.alarm = TmcStatus::Unit::kNoAlarm;
  return {.accepted = result.accepted, .reason = toString(result.reason)};
}

bool TmcController::inUse(Station station) const noexcept {
  return std::ranges::any_of(arms_, [&](const Arm& arm) {
    return arm.phase != Phase::Idle && (same(arm.from, station) || same(arm.to, station));
  });
}

bool TmcController::usesChamber() const noexcept {
  return inUse({.type = StationType::ProcessModule, .index = 0});
}

bool TmcController::hasWafer(Station station) const {
  switch (station.type) {
    case StationType::LoadPort: {
      const auto word = static_cast<std::size_t>(station.index / kSlotsPerWord);
      const auto bits = static_cast<unsigned>(tags_.value(kSlotMaps.at(word)));
      return ((bits >> static_cast<unsigned>(station.index % kSlotsPerWord)) & 1U) != 0;
    }
    case StationType::LoadLock:
      return tags_.value(locks_.at(static_cast<std::size_t>(station.index)).waferTag) != 0.0;
    case StationType::ProcessModule: return tags_.value(kChamberWafer) != 0.0;
    case StationType::Aligner: break;  // not built yet
  }
  return false;
}

bool TmcController::isGateOpen(const Arm& arm, Station station) const {
  if (station.type == StationType::LoadLock) {
    const Lock& lock = locks_.at(static_cast<std::size_t>(station.index));
    return tags_.value(&arm == &arms_[kAtm] ? lock.doorClosedTag : lock.gateClosedTag) == 0.0;
  }
  return tags_.value(kChamberGateClosed) == 0.0;
}

bool TmcController::setGate(const Arm& arm, Station station, bool open, bool chamberGateAllowed) {
  if (station.type == StationType::LoadPort) return true;  // no door in the model
  if (station.type == StationType::LoadLock) {
    Lock& lock = locks_.at(static_cast<std::size_t>(station.index));
    (&arm == &arms_[kAtm] ? lock.doorOpen : lock.gateOpen) = open;
  } else {
    // PM1 agreed when the move was accepted, but that may have changed since (DISABLE). A gate that
    // this controller opened stays open without it, because the arm may be inside.
    chamberGateOpen_ =
        open && (chamberGateAllowed || (chamberGateOpen_ && isGateOpen(arm, station)));
    if (open && !chamberGateOpen_) return false;
  }
  return isGateOpen(arm, station) == open;
}

LoadLockInputs TmcController::lockInputs(const Lock& lock) const {
  return {.pressureTorr = tags_.value(lock.pressureTag),
          .atmDoorClosed = tags_.value(lock.doorClosedTag) != 0.0,
          .vacuumGateClosed = tags_.value(lock.gateClosedTag) != 0.0};
}

TmcController::Events TmcController::tick(int dtMs, bool chamberGateAllowed) {
  Events events;
  std::size_t next = 0;
  for (Arm& arm : arms_) events.at(next++) = tickArm(arm, dtMs, chamberGateAllowed);
  for (Lock& lock : locks_) events.at(next++) = tickLock(lock, dtMs);
  writeOutputs();
  return events;
}

TmcEvent TmcController::tickArm(Arm& arm, int dtMs, bool chamberGateAllowed) {
  if (arm.phase == Phase::Idle || arm.phase == Phase::Hold) return {};
  arm.elapsedMs = addSaturated(arm.elapsedMs, dtMs);
  const bool picking = arm.phase == Phase::OpenFrom;
  const Station station = arm.phase <= Phase::CloseFrom ? arm.from : arm.to;
  switch (arm.phase) {
    case Phase::OpenFrom:
    case Phase::OpenTo: {
      if (!setGate(arm, station, true, chamberGateAllowed)) return {};
      const RobotInputs in{.gateOpen = true,
                           .stationHasWafer = hasWafer(station),
                           .armHasWafer = tags_.value(arm.waferTag) != 0.0};
      const RobotResult result =
          picking ? arm.robot.pick(station, in) : arm.robot.place(station, in);
      // Checked when the move was accepted, so a wafer has appeared or is gone since.
      if (!result.accepted) return hold(arm, RobotAlarm::WaferPresenceMismatch);
      arm.phase = picking ? Phase::Pick : Phase::Place;
      aim(arm);
      return {};
    }
    case Phase::Pick:
    case Phase::Place: return tickTransfer(arm, dtMs);

    case Phase::CloseFrom:
      if (setGate(arm, station, false, false)) arm.phase = Phase::OpenTo;
      return {};
    case Phase::CloseTo:
      if (!setGate(arm, station, false, false)) return {};
      arm.phase = Phase::Idle;
      return {.kind = TmcEventKind::Moved, .unit = arm.name, .elapsedMs = arm.elapsedMs};

    case Phase::Idle:
    case Phase::Hold: break;
  }
  return {};
}

TmcEvent TmcController::tickTransfer(Arm& arm, int dtMs) {
  bool inPosition = true;
  for (std::size_t a = 0; a < kAxes; ++a) {
    const double error = std::abs(tags_.value(arm.positionTags.at(a)) - arm.target.at(a));
    // REAL32 registers round in the seventh digit, and the encoder may sit right on the limit.
    const double rounding = 1e-4 + 2e-7 * std::abs(arm.target.at(a));
    inPosition = inPosition && error <= teaching_.tolerance.at(a) + rounding;
  }
  arm.inPositionMs = inPosition ? arm.inPositionMs + dtMs : 0;

  const Station station = arm.robot.station();
  const RobotStep step = arm.robot.step();
  const RobotEvent event = arm.robot.onTickMs(
      dtMs, {.gateOpen = station.type == StationType::LoadPort || isGateOpen(arm, station),
             .stationHasWafer = hasWafer(station),
             .armHasWafer = tags_.value(arm.waferTag) != 0.0,
             .motionTimeout = tags_.value(arm.timeoutTag) != 0.0,
             .reached = arm.inPositionMs >= teaching_.settleMs ? step : RobotStep::Idle});
  if (event.alarm != RobotAlarm::None) return hold(arm, event.alarm);
  if (event.completed) {
    arm.phase = arm.phase == Phase::Pick ? Phase::CloseFrom : Phase::CloseTo;
  } else if (arm.robot.step() != step) {
    aim(arm);
  }
  return {};
}

// TMC-02: no automatic retry. The gate stays open, because the arm may still be in it.
TmcEvent TmcController::hold(Arm& arm, RobotAlarm alarm) {
  arm.phase = Phase::Hold;
  for (std::size_t a = 0; a < kAxes; ++a) arm.target.at(a) = tags_.value(arm.positionTags.at(a));
  arm.alarm = toString(alarm);
  return {.kind = TmcEventKind::Alarm, .unit = arm.name, .alarm = arm.alarm};
}

const TaughtPosition& TmcController::taught(const Arm& arm, Station station) const {
  const bool atm = &arm == &arms_[kAtm];
  if (station.type == StationType::LoadLock) {
    const auto lock = static_cast<std::size_t>(station.index);
    return atm ? teaching_.atm.at(lock + 1) : teaching_.vtm.at(lock);
  }
  return atm ? teaching_.atm[0] : teaching_.vtm[2];
}

// One axis at a time, so the arm never turns or lifts halfway through a gate.
void TmcController::aim(Arm& arm) noexcept {
  const Station station = arm.robot.station();
  const TaughtPosition& place = taught(arm, station);
  const double lowZ =
      place.lowZMm +
      (station.type == StationType::LoadPort ? teaching_.slotPitchMm * station.index : 0.0);
  switch (arm.robot.step()) {
    case RobotStep::Approach: arm.target[1] = place.thetaDeg; break;
    case RobotStep::LowerZ: arm.target[2] = lowZ; break;
    case RobotStep::RaiseZ: arm.target[2] = lowZ + place.liftMm; break;
    case RobotStep::Extend: arm.target[0] = place.extendMm; break;
    case RobotStep::Retract: arm.target[0] = 0.0; break;
    case RobotStep::Idle:
    case RobotStep::Hold: break;
  }
  arm.inPositionMs = 0;
}

TmcEvent TmcController::tickLock(Lock& lock, int dtMs) {
  const LoadLockEvent event = lock.logic.onTickMs(dtMs, lockInputs(lock));
  if (event.alarm != LoadLockAlarm::None) {
    lock.alarm = toString(event.alarm);
    return {.kind = TmcEventKind::Alarm, .unit = lock.name, .alarm = lock.alarm};
  }
  if (!event.completed) return {};
  return {.kind = lock.logic.state() == LoadLockState::Vacuum ? TmcEventKind::Pumped
                                                              : TmcEventKind::Vented,
          .unit = lock.name,
          .elapsedMs = lock.logic.elapsedMs()};
}

TmcStatus TmcController::status() const {
  const auto robot = [this](const Arm& arm) {
    return TmcStatus::Unit{.state = arm.phase == Phase::Idle   ? "IDLE"
                                    : arm.phase == Phase::Hold ? "HOLD"
                                                               : "MOVING",
                           .alarm = arm.alarm,
                           .wafer = tags_.value(arm.waferTag) != 0.0};
  };
  const auto lock = [this](const Lock& l) {
    return TmcStatus::Unit{.state = toString(l.logic.state()),
                           .alarm = l.alarm,
                           .wafer = tags_.value(l.waferTag) != 0.0};
  };
  return {.atm = robot(arms_[kAtm]),
          .vtm = robot(arms_[kVtm]),
          .lla = lock(locks_[0]),
          .llb = lock(locks_[1]),
          .loadPort = static_cast<std::uint32_t>(tags_.value(kSlotMaps[0])) |
                      (static_cast<std::uint32_t>(tags_.value(kSlotMaps[1])) << kSlotsPerWord)};
}

// Rewritten every tick, so a lost write is repaired 10 ms later.
void TmcController::writeOutputs() {
  const auto write = [this](std::string_view tag, bool on) {
    (void)tags_.write(tag, on ? 1.0 : 0.0);
  };
  for (const Arm& arm : arms_) {
    for (std::size_t a = 0; a < kAxes; ++a) {
      (void)tags_.write(arm.targetTags.at(a), arm.target.at(a));
    }
  }
  for (const Lock& lock : locks_) {
    const LoadLockOutputs valves = lock.logic.outputs();
    write(lock.doorOpenTag, lock.doorOpen);
    write(lock.gateOpenTag, lock.gateOpen);
    write(lock.roughTag, valves.roughValve);
    write(lock.softPumpTag, valves.softPumpValve);
    write(lock.ventTag, valves.ventValve);
  }
  write(kChamberGateOpen, chamberGateOpen_);
}

}  // namespace aldex::tmc
