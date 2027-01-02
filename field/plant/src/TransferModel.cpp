#include "aldex/plant/TransferModel.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>

#include "ParamFile.hpp"

namespace aldex::plant {
namespace {

constexpr double kStepMs = 0.1;
constexpr double kStepS = kStepMs / 1000.0;
constexpr double kAtmosphereTorr = 760.0;
constexpr std::size_t kR = 0;
constexpr std::size_t kTheta = 1;
constexpr std::size_t kZ = 2;

// Drive gains. Braking is planned with less than the full acceleration, so there is some left to
// correct with.
constexpr double kPositionGainPerS = 20.0;
constexpr double kSpeedGainPerS = 200.0;
constexpr double kBrakeShare = 0.8;
constexpr double kStandstill = 1e-6;

// The blade is inside a station, so its Z moves a wafer.
constexpr double kInsideMm = 1.0;
constexpr double kInsideDeg = 0.1;

double keepPerStep(double tauMs) { return tauMs > 0.0 ? std::exp(-kStepMs / tauMs) : 1.0; }

double readPositive(const YAML::Node& section, const std::string& key, const std::string& name) {
  const double value = readNumber(section, key, name);
  require(value > 0.0, name, "greater than 0");
  return value;
}

double readNotNegative(const YAML::Node& section, const std::string& key, const std::string& name) {
  const double value = readNumber(section, key, name);
  require(value >= 0.0, name, "0 or more");
  return value;
}

AxisParams readAxis(const YAML::Node& axes, const std::string& key) {
  const std::string name = "axes." + key;
  const YAML::Node axis = child(axes, key, name);
  AxisParams p{.maxSpeed = readPositive(axis, "max_speed", name + ".max_speed"),
               .maxAccel = readPositive(axis, "max_accel", name + ".max_accel"),
               .frictionPerS = readNotNegative(axis, "friction_per_s", name + ".friction_per_s"),
               .resolution = readPositive(axis, "resolution", name + ".resolution"),
               .tolerance = readPositive(axis, "tolerance", name + ".tolerance")};
  // More would make the 0.1 ms steps unstable.
  require(p.frictionPerS <= 1000.0, name + ".friction_per_s", "0 to 1000");
  // Otherwise rounding alone could keep the axis from ever looking reached.
  require(p.tolerance > p.resolution, name + ".tolerance", "greater than the resolution");
  return p;
}

StationParams readStation(const YAML::Node& robot, const std::string& robotName,
                          const std::string& key) {
  const std::string name = std::string("stations.").append(robotName).append(".").append(key);
  const YAML::Node station = child(robot, key, name);
  return {.thetaDeg = readNumber(station, "theta_deg", name + ".theta_deg"),
          .extendMm = readPositive(station, "extend_mm", name + ".extend_mm"),
          .lowZMm = readNotNegative(station, "low_z_mm", name + ".low_z_mm"),
          .liftMm = readPositive(station, "lift_mm", name + ".lift_mm")};
}

LoadLockParams readLoadLock(const YAML::Node& loadLocks, const std::string& key) {
  const std::string name = "load_locks." + key;
  const YAML::Node lock = child(loadLocks, key, name);
  return {.pumpTauMs = readPositive(lock, "pump_tau_ms", name + ".pump_tau_ms"),
          .softPumpTauMs = readPositive(lock, "soft_pump_tau_ms", name + ".soft_pump_tau_ms"),
          .ventTauMs = readPositive(lock, "vent_tau_ms", name + ".vent_tau_ms")};
}

TransferParams readParams(const YAML::Node& root) {
  TransferParams p;
  const YAML::Node axes = child(root, "axes", "axes");
  p.robot.axes = {readAxis(axes, "r"), readAxis(axes, "theta"), readAxis(axes, "z")};
  p.robot.motionTimeoutMs = readPositive(root, "motion_timeout_ms", "motion_timeout_ms");
  const YAML::Node slip = child(root, "slip", "slip");
  p.robot.slip = {
      .limitMPerS2 = readPositive(slip, "limit_m_per_s2", "slip.limit_m_per_s2"),
      .ratePerS = readNotNegative(slip, "rate_per_s", "slip.rate_per_s"),
      .bladeRadiusMm = readNotNegative(slip, "blade_radius_mm", "slip.blade_radius_mm")};
  const YAML::Node stations = child(root, "stations", "stations");
  const YAML::Node atm = child(stations, "ATM", "stations.ATM");
  const YAML::Node vtm = child(stations, "VTM", "stations.VTM");
  p.atmStations = {readStation(atm, "ATM", "LP"), readStation(atm, "ATM", "LLA"),
                   readStation(atm, "ATM", "LLB")};
  p.vtmStations = {readStation(vtm, "VTM", "LLA"), readStation(vtm, "VTM", "LLB"),
                   readStation(vtm, "VTM", "PM1")};
  const YAML::Node port = child(root, "load_port", "load_port");
  p.slotPitchMm = readPositive(port, "slot_pitch_mm", "load_port.slot_pitch_mm");
  // Lifting higher would hit the wafer in the slot above.
  require(p.atmStations[0].liftMm < p.slotPitchMm, "stations.ATM.LP.lift_mm",
          "less than load_port.slot_pitch_mm");
  p.wafers = read<int>(port, "wafers", "load_port.wafers");
  require(p.wafers >= 0 && p.wafers <= static_cast<int>(kSlots), "load_port.wafers", "0 to 25");
  const YAML::Node locks = child(root, "load_locks", "load_locks");
  p.loadLocks = {readLoadLock(locks, "LLA"), readLoadLock(locks, "LLB")};
  return p;
}

}  // namespace

TransferParams loadTransferParams(const std::filesystem::path& file) {
  try {
    return readParams(YAML::LoadFile(file.string()));
  } catch (const std::exception& e) {
    throw std::runtime_error(file.string() + ": " + e.what());
  }
}

void RobotAxis::step(double target) noexcept {
  const double error = target - position_;
  if (std::abs(error) < kStandstill && std::abs(speed_) < kStandstill) {
    halt();
    return;
  }
  const double distance = std::abs(error);
  const double wanted =
      std::min({p_.maxSpeed, std::sqrt(2.0 * kBrakeShare * p_.maxAccel * distance),
                kPositionGainPerS * distance});
  const double drive = std::clamp(kSpeedGainPerS * (std::copysign(wanted, error) - speed_),
                                  -p_.maxAccel, p_.maxAccel);
  // Friction helps to brake, but the drive then gives less, so the limit holds for the sum.
  accel_ = std::clamp(drive - p_.frictionPerS * speed_, -p_.maxAccel, p_.maxAccel);
  speed_ += accel_ * kStepS;
  position_ += speed_ * kStepS;
}

void RobotAxis::halt() noexcept {
  speed_ = 0.0;
  accel_ = 0.0;
}

double RobotAxis::encoder() const noexcept {
  return p_.resolution > 0.0 ? std::round(position_ / p_.resolution) * p_.resolution : position_;
}

bool RobotAxis::near(double target) const noexcept {
  return std::abs(target - encoder()) <= p_.tolerance;
}

RobotModel::RobotModel(const RobotParams& params, std::uint64_t seed)
    : p_(params),
      axes_{RobotAxis(params.axes[kR]), RobotAxis(params.axes[kTheta]), RobotAxis(params.axes[kZ])},
      rng_(seed) {}

void RobotModel::step(const std::array<double, kAxes>& target, bool blocked) noexcept {
  // A register can hold NaN or infinity. The axes then keep their last good target.
  const bool usable = std::ranges::all_of(target, [](double t) { return std::isfinite(t); });
  if (usable && target != target_) {
    target_ = target;
    moving_ = true;
    movingSteps_ = 0;
    timeout_ = false;
  }
  for (std::size_t i = 0; i < kAxes; ++i) {
    if (blocked) {
      axes_.at(i).halt();
    } else {
      axes_.at(i).step(target_.at(i));
    }
  }
  if (waferSensor()) slip();

  if (!moving_) return;
  const bool reached = axes_[kR].near(target_[kR]) && axes_[kTheta].near(target_[kTheta]) &&
                       axes_[kZ].near(target_[kZ]);
  ++movingSteps_;
  if (reached) {
    moving_ = false;
    timeout_ = false;
  } else if (static_cast<double>(movingSteps_) * kStepMs >= p_.motionTimeoutMs) {
    timeout_ = true;
  }
}

// PLT-03 [2]. Only friction holds the wafer, so the horizontal acceleration of the blade counts.
void RobotModel::slip() noexcept {
  constexpr double kRadPerDeg = std::numbers::pi / 180.0;
  const double radiusMm = p_.slip.bladeRadiusMm + axes_[kR].position();
  const double omega = axes_[kTheta].speed() * kRadPerDeg;
  const double alpha = axes_[kTheta].accel() * kRadPerDeg;
  const double radial = axes_[kR].accel() - omega * omega * radiusMm;
  const double tangential = alpha * radiusMm + 2.0 * omega * axes_[kR].speed();
  const double excess = std::hypot(radial, tangential) / 1000.0 / p_.slip.limitMPerS2 - 1.0;
  if (!(excess > 0.0)) return;
  // 53 random bits make a double in [0, 1). The std distributions differ between libraries.
  const double draw = static_cast<double>(rng_() >> 11U) * 0x1p-53;
  slipped_ = draw < 1.0 - std::exp(-p_.slip.ratePerS * excess * kStepS);
}

void RobotModel::setWafer(bool onBlade) noexcept {
  wafer_ = onBlade;
  slipped_ = false;
}

LoadLockModel::LoadLockModel(const LoadLockParams& params)
    : pumpKeep_(keepPerStep(params.pumpTauMs)),
      softPumpKeep_(keepPerStep(params.softPumpTauMs)),
      ventKeep_(keepPerStep(params.ventTauMs)) {}

void LoadLockModel::step(const LoadLockInputs& in) noexcept {
  if (in.doorOpen) {
    pressureTorr_ = kAtmosphereTorr;
    return;
  }
  // The open gate does not change the pressure: both sides are in vacuum then (PLC-IL-03).
  if (in.roughOpen) pressureTorr_ *= pumpKeep_;
  if (in.softPumpOpen) pressureTorr_ *= softPumpKeep_;
  if (in.ventOpen) {
    pressureTorr_ = kAtmosphereTorr - (kAtmosphereTorr - pressureTorr_) * ventKeep_;
  }
}

TransferModel::TransferModel(const TransferParams& params, std::uint64_t seed)
    : p_(params),
      robots_{RobotModel(params.robot, seed), RobotModel(params.robot, seed + 1)},
      loadLocks_{LoadLockModel(params.loadLocks[0]), LoadLockModel(params.loadLocks[1])} {
  for (std::size_t i = 0; i < kSlots; ++i) slots_.at(i) = static_cast<int>(i) < p_.wafers;
  updateOutputs({});
}

void TransferModel::step(const TransferInputs& in, const std::array<bool, 2>& blocked) noexcept {
  for (std::size_t i = 0; i < robots_.size(); ++i) {
    const double zBefore = robots_.at(i).axis(kZ).position();
    robots_.at(i).step(in.target.at(i), blocked.at(i));
    if (robots_.at(i).axis(kZ).position() != zBefore) handOver(i, zBefore);
  }
  for (std::size_t i = 0; i < loadLocks_.size(); ++i) loadLocks_.at(i).step(in.loadLocks.at(i));
  updateOutputs(in);
}

// The wafer changes hands when the blade passes the height where it rests, halfway up the lift.
void TransferModel::handOver(std::size_t robot, double zBefore) noexcept {
  RobotModel& arm = robots_.at(robot);
  const double z = arm.axis(kZ).position();
  const auto passes = [&](const StationParams& s, double offsetMm) {
    const double rest = s.lowZMm + s.liftMm / 2.0 + offsetMm;
    return s.liftMm > 0.0 && (zBefore < rest) != (z < rest) &&
           std::abs(arm.axis(kR).position() - s.extendMm) < kInsideMm &&
           std::abs(arm.axis(kTheta).position() - s.thetaDeg) < kInsideDeg;
  };
  const bool up = z > zBefore;
  if (robot == 0) {
    for (std::size_t slot = 0; slot < kSlots; ++slot) {
      if (passes(p_.atmStations[0], p_.slotPitchMm * static_cast<double>(slot))) {
        exchange(arm, slots_.at(slot), up);
      }
    }
    if (passes(p_.atmStations[1], 0.0)) exchange(arm, loadLockWafer_[0], up);
    if (passes(p_.atmStations[2], 0.0)) exchange(arm, loadLockWafer_[1], up);
  } else {
    if (passes(p_.vtmStations[0], 0.0)) exchange(arm, loadLockWafer_[0], up);
    if (passes(p_.vtmStations[1], 0.0)) exchange(arm, loadLockWafer_[1], up);
    if (passes(p_.vtmStations[2], 0.0)) exchange(arm, pm1Wafer_, up);
  }
}

void TransferModel::exchange(RobotModel& robot, bool& station, bool up) noexcept {
  // Two wafers in one place would be a crash, which is not modelled: nothing moves then.
  if (up ? !station || robot.hasWafer() : station || !robot.hasWafer()) return;
  robot.setWafer(up);
  station = !up;
}

void TransferModel::updateOutputs(const TransferInputs& in) noexcept {
  for (std::size_t i = 0; i < robots_.size(); ++i) {
    const RobotModel& robot = robots_.at(i);
    RobotOutputs& out = out_.robots.at(i);
    for (std::size_t a = 0; a < kAxes; ++a) out.position.at(a) = robot.axis(a).encoder();
    out.wafer = robot.waferSensor();
    out.motionTimeout = robot.motionTimeout();
  }
  for (std::size_t i = 0; i < loadLocks_.size(); ++i) {
    // Door and gate follow their command at once, like the gate of PM1.
    out_.loadLocks.at(i) = {.torr = loadLocks_.at(i).pressureTorr(),
                            .doorClosed = !in.loadLocks.at(i).doorOpen,
                            .gateClosed = !in.loadLocks.at(i).gateOpen,
                            .wafer = loadLockWafer_.at(i)};
  }
  out_.slots = slots_;
  out_.pm1Wafer = pm1Wafer_;
}

}  // namespace aldex::plant
