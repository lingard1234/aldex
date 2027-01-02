#pragma once
// Robots and load locks (PLT-03): the atmospheric (ATM) and the vacuum (VTM) robot, load locks A
// and B, and where every wafer really is. The PLC sees only the sensors.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <random>

namespace aldex::plant {

inline constexpr std::size_t kAxes = 3;  // R (extend), theta (rotate), Z (lift)
inline constexpr std::size_t kSlots = 25;

// Lengths in mm, angles in degrees.
struct AxisParams {
  double maxSpeed = 0.0;
  double maxAccel = 0.0;
  double frictionPerS = 0.0;  // deceleration per speed
  double resolution = 0.0;    // of the encoder
  double tolerance = 0.0;     // this close to the target counts as reached
};

struct SlipParams {
  double limitMPerS2 = 0.0;
  double ratePerS = 0.0;  // slips per second at twice the limit
  double bladeRadiusMm = 0.0;
};

struct RobotParams {
  std::array<AxisParams, kAxes> axes{};
  double motionTimeoutMs = 0.0;
  SlipParams slip;
};

struct StationParams {
  double thetaDeg = 0.0;
  double extendMm = 0.0;
  double lowZMm = 0.0;  // the blade is under the wafer
  double liftMm = 0.0;  // from there to the wafer resting on the blade
};

struct LoadLockParams {
  double pumpTauMs = 0.0;
  double softPumpTauMs = 0.0;
  double ventTauMs = 0.0;
};

// The default has no stations, no wafers and axes that never move: a tool without wafer handling.
struct TransferParams {
  RobotParams robot;                           // both robots are the same type
  std::array<StationParams, 3> atmStations{};  // LP slot 1, LLA, LLB
  std::array<StationParams, 3> vtmStations{};  // LLA, LLB, PM1
  double slotPitchMm = 0.0;
  int wafers = 0;  // in the load port at the start, from slot 1 on
  std::array<LoadLockParams, 2> loadLocks{};
};

// A missing key, an unusable value or a missing file throws std::runtime_error naming it.
[[nodiscard]] TransferParams loadTransferParams(const std::filesystem::path& file);

// One servo axis, second order: a = u - friction * v. The drive picks u so that the axis can still
// stop at the target, within the speed and acceleration limits.
class RobotAxis {
public:
  explicit RobotAxis(const AxisParams& params) : p_(params) {}

  // One 0.1 ms step.
  void step(double target) noexcept;
  void halt() noexcept;

  [[nodiscard]] double position() const noexcept { return position_; }
  [[nodiscard]] double speed() const noexcept { return speed_; }
  [[nodiscard]] double accel() const noexcept { return accel_; }
  [[nodiscard]] double encoder() const noexcept;
  [[nodiscard]] bool near(double target) const noexcept;

private:
  AxisParams p_;
  double position_ = 0.0;
  double speed_ = 0.0;
  double accel_ = 0.0;
};

class RobotModel {
public:
  RobotModel(const RobotParams& params, std::uint64_t seed);

  // One 0.1 ms step. blocked: the robot does not move (ROBOT_TIMEOUT of PLT-06).
  void step(const std::array<double, kAxes>& target, bool blocked) noexcept;

  void setWafer(bool onBlade) noexcept;
  [[nodiscard]] bool hasWafer() const noexcept { return wafer_; }
  // A wafer that slipped is still on the blade, but not over the sensor.
  [[nodiscard]] bool waferSensor() const noexcept { return wafer_ && !slipped_; }
  // The target was not reached within the limit. Cleared when it is, or by another target.
  [[nodiscard]] bool motionTimeout() const noexcept { return timeout_; }
  [[nodiscard]] const RobotAxis& axis(std::size_t i) const { return axes_.at(i); }

private:
  void slip() noexcept;

  RobotParams p_;
  std::array<RobotAxis, kAxes> axes_;
  std::array<double, kAxes> target_{};
  std::mt19937_64 rng_;
  std::int64_t movingSteps_ = 0;
  bool moving_ = false;
  bool timeout_ = false;
  bool wafer_ = false;
  bool slipped_ = false;
};

struct LoadLockInputs {
  bool doorOpen = false;  // to atmosphere
  bool gateOpen = false;  // to the transfer module
  bool softPumpOpen = false;
  bool roughOpen = false;
  bool ventOpen = false;
};

// Pressure of one load lock: P(t) = P0 e^(-t/tau) while pumping, the same shape towards
// atmosphere while venting.
class LoadLockModel {
public:
  explicit LoadLockModel(const LoadLockParams& params);

  void step(const LoadLockInputs& in) noexcept;  // 0.1 ms
  [[nodiscard]] double pressureTorr() const noexcept { return pressureTorr_; }

private:
  double pumpKeep_;  // share of the pressure left after one step
  double softPumpKeep_;
  double ventKeep_;
  double pressureTorr_ = 760.0;
};

struct TransferInputs {                               // written by the PLC
  std::array<std::array<double, kAxes>, 2> target{};  // ATM, VTM
  std::array<LoadLockInputs, 2> loadLocks{};
};

struct RobotOutputs {
  std::array<double, kAxes> position{};
  bool wafer = false;
  bool motionTimeout = false;
};

struct LoadLockOutputs {
  double torr = 760.0;
  bool doorClosed = true;
  bool gateClosed = true;
  bool wafer = false;
};

struct TransferOutputs {  // read by the PLC
  std::array<RobotOutputs, 2> robots{};
  std::array<LoadLockOutputs, 2> loadLocks{};
  std::array<bool, kSlots> slots{};
  bool pm1Wafer = false;
};

class TransferModel {
public:
  // The seed decides when a wafer slips.
  explicit TransferModel(const TransferParams& params = {}, std::uint64_t seed = 0);

  // One 0.1 ms step. blocked: ATM, VTM.
  void step(const TransferInputs& in, const std::array<bool, 2>& blocked) noexcept;

  [[nodiscard]] const TransferOutputs& read() const noexcept { return out_; }
  [[nodiscard]] const TransferParams& params() const noexcept { return p_; }

private:
  void handOver(std::size_t robot, double zBefore) noexcept;
  void exchange(RobotModel& robot, bool& station, bool up) noexcept;
  void updateOutputs(const TransferInputs& in) noexcept;

  TransferParams p_;
  std::array<RobotModel, 2> robots_;
  std::array<LoadLockModel, 2> loadLocks_;
  std::array<bool, kSlots> slots_{};
  std::array<bool, 2> loadLockWafer_{};
  bool pm1Wafer_ = false;
  TransferOutputs out_;
};

}  // namespace aldex::plant
