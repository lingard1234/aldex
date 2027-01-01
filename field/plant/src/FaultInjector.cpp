#include "aldex/plant/FaultInjector.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

namespace aldex::plant {
namespace {

// The same limits as the parameters of a healthy valve and MFC (ChamberModel.cpp).
constexpr double kMaxExtraDelayMs = 1000.0;
constexpr double kMaxLeakSccm = 100'000.0;
constexpr double kStepMs = 1.0 / ChamberModel::kStepsPerMs;

bool isPm(Module module) noexcept {
  return module == Module::Pm1 || module == Module::Pm2 || module == Module::Pm3;
}

bool targetFits(FaultKind kind, Module module, Part part) noexcept {
  switch (kind) {
    case FaultKind::RobotTimeout: return !isPm(module) && part == Part::None;
    case FaultKind::ValveStuckOpen:
    case FaultKind::ValveStuckClosed:
    case FaultKind::ValveSlow:
      return isPm(module) && (part == Part::Ald1 || part == Part::Ald2 || part == Part::PurgeA ||
                              part == Part::PurgeB);
    case FaultKind::MfcBlocked: return isPm(module) && (part == Part::MfcA || part == Part::MfcB);
    case FaultKind::HeaterOpen:
    case FaultKind::HeaterWorn:
    case FaultKind::SensorOpen:
    case FaultKind::SensorOffset:
    case FaultKind::Leak:
    case FaultKind::PumpStop: return isPm(module) && part == Part::None;
  }
  return false;
}

// Written so that NaN fails every range.
bool strengthFits(FaultKind kind, double strength) noexcept {
  switch (kind) {
    case FaultKind::HeaterWorn:
    case FaultKind::MfcBlocked: return strength > 0.0 && strength <= 1.0;
    case FaultKind::SensorOffset: return std::isfinite(strength) && strength != 0.0;
    case FaultKind::ValveSlow:  // less than one step would do nothing
      return strength >= kStepMs && strength <= kMaxExtraDelayMs;
    case FaultKind::Leak: return strength > 0.0 && strength <= kMaxLeakSccm;
    case FaultKind::HeaterOpen:
    case FaultKind::SensorOpen:
    case FaultKind::ValveStuckOpen:
    case FaultKind::ValveStuckClosed:
    case FaultKind::RobotTimeout:
    case FaultKind::PumpStop: return strength == 0.0;
  }
  return false;
}

bool exclude(FaultKind a, FaultKind b) noexcept {
  return a == b || (a == FaultKind::ValveStuckOpen && b == FaultKind::ValveStuckClosed) ||
         (a == FaultKind::ValveStuckClosed && b == FaultKind::ValveStuckOpen);
}

ValveFaults& valveOf(ChamberFaults& chamber, Part part) noexcept {
  if (part == Part::PurgeA) return chamber.purge[0];
  if (part == Part::PurgeB) return chamber.purge[1];
  return part == Part::Ald1 ? chamber.ald[0] : chamber.ald[1];
}

void apply(const FaultLabel& fault, ModuleFaults& out) noexcept {
  switch (fault.kind) {
    case FaultKind::HeaterOpen: out.heater.heaterOpen = true; return;
    case FaultKind::HeaterWorn: out.heater.powerLoss = fault.strength; return;
    case FaultKind::SensorOpen: out.heater.sensorOpen = true; return;
    case FaultKind::SensorOffset: out.heater.sensorOffsetC = fault.strength; return;
    case FaultKind::ValveStuckOpen: valveOf(out.chamber, fault.part).stuckOpen = true; return;
    case FaultKind::ValveStuckClosed: valveOf(out.chamber, fault.part).stuckClosed = true; return;
    case FaultKind::ValveSlow:
      valveOf(out.chamber, fault.part).extraDelayMs = fault.strength;
      return;
    case FaultKind::MfcBlocked:
      out.chamber.mfcLoss[fault.part == Part::MfcA ? 0 : 1] = fault.strength;
      return;
    case FaultKind::Leak: out.chamber.leakSccm = fault.strength; return;
    case FaultKind::RobotTimeout: out.robotTimeout = true; return;
    case FaultKind::PumpStop: out.chamber.pumpStopped = true; return;
  }
}

}  // namespace

std::string_view toString(FaultKind kind) noexcept {
  switch (kind) {
    case FaultKind::HeaterOpen: return "HEATER_OPEN";
    case FaultKind::HeaterWorn: return "HEATER_WORN";
    case FaultKind::SensorOpen: return "SENSOR_OPEN";
    case FaultKind::SensorOffset: return "SENSOR_OFFSET";
    case FaultKind::ValveStuckOpen: return "VALVE_STUCK_OPEN";
    case FaultKind::ValveStuckClosed: return "VALVE_STUCK_CLOSED";
    case FaultKind::ValveSlow: return "VALVE_SLOW";
    case FaultKind::MfcBlocked: return "MFC_BLOCKED";
    case FaultKind::Leak: return "LEAK";
    case FaultKind::RobotTimeout: return "ROBOT_TIMEOUT";
    case FaultKind::PumpStop: return "PUMP_STOP";
  }
  return "?";
}

std::string_view toString(Module module) noexcept {
  switch (module) {
    case Module::Pm1: return "PM1";
    case Module::Pm2: return "PM2";
    case Module::Pm3: return "PM3";
    case Module::Efem: return "EFEM";
    case Module::Vtm: return "VTM";
  }
  return "?";
}

std::string_view toString(Part part) noexcept {
  switch (part) {
    case Part::None: return "";
    case Part::Ald1: return "ALD1";
    case Part::Ald2: return "ALD2";
    case Part::PurgeA: return "PURGE_A";
    case Part::PurgeB: return "PURGE_B";
    case Part::MfcA: return "MFC_A";
    case Part::MfcB: return "MFC_B";
  }
  return "?";
}

std::string_view toString(FaultError error) noexcept {
  switch (error) {
    case FaultError::None: return "";
    case FaultError::BadTarget: return "BAD_TARGET";
    case FaultError::BadTime: return "BAD_TIME";
    case FaultError::BadStrength: return "BAD_STRENGTH";
    case FaultError::Conflict: return "CONFLICT";
  }
  return "?";
}

FaultError FaultInjector::inject(const FaultRequest& request, std::int64_t nowNs) {
  if (!targetFits(request.kind, request.module, request.part)) return FaultError::BadTarget;
  if (!strengthFits(request.kind, request.strength)) return FaultError::BadStrength;
  constexpr std::int64_t kEnd = std::numeric_limits<std::int64_t>::max();
  const std::int64_t startNs = request.startNs.value_or(nowNs);
  const std::int64_t durationNs = request.durationNs.value_or(kEnd);
  if (startNs < nowNs || startNs < 0 || durationNs <= 0) return FaultError::BadTime;
  const std::int64_t endNs = durationNs > kEnd - startNs ? kEnd : startNs + durationNs;

  const bool conflict = std::ranges::any_of(labels_, [&](const FaultLabel& other) {
    return other.module == request.module && other.part == request.part &&
           exclude(other.kind, request.kind) && startNs < other.endNs && other.startNs < endNs;
  });
  if (conflict) return FaultError::Conflict;
  labels_.push_back({.kind = request.kind,
                     .module = request.module,
                     .part = request.part,
                     .startNs = startNs,
                     .endNs = endNs,
                     .strength = request.strength});
  return FaultError::None;
}

ModuleFaults FaultInjector::at(Module module, std::int64_t timeNs) const noexcept {
  ModuleFaults faults;
  for (const FaultLabel& label : labels_) {
    if (label.module == module && timeNs >= label.startNs && timeNs < label.endNs) {
      apply(label, faults);
    }
  }
  return faults;
}

void FaultInjector::writeLabels(std::ostream& out, const TimeSettings& settings,
                                std::int64_t runEndNs) const {
  out << logHeader(settings) << "\nkind,module,part,start_ns,end_ns,strength\n";
  for (const FaultLabel& label : labels_) {
    if (label.startNs >= runEndNs) continue;
    // std::format writes a double so that reading it back gives the same bits.
    out << std::format("{},{},{},{},{},{}\n", toString(label.kind), toString(label.module),
                       toString(label.part), label.startNs, std::min(label.endNs, runEndNs),
                       label.strength);
  }
}

}  // namespace aldex::plant
