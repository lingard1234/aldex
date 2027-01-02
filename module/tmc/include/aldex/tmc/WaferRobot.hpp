#pragma once
// TMC-02: the pick and place sequence of one robot arm. It decides which sub-motion comes next and
// whether it is safe. Trajectories (TMC-01) and taught positions (TMC-04) are the motion layer's.

#include <array>
#include <cstddef>
#include <string_view>

namespace aldex::tmc {

enum class StationType { LoadPort, Aligner, LoadLock, ProcessModule };

struct Station {
  StationType type = StationType::LoadPort;
  int index = 0;  // carrier slot, LL-A / LL-B, PM1..3
};

enum class RobotStep {
  Idle,
  Approach,
  LowerZ,
  RaiseZ,
  Extend,
  Retract,
  Hold,  // stopped with the arm where it is; no command is accepted
};

enum class RobotReason {
  None,
  Busy,
  RobotHold,
  GateClosed,
  StationEmpty,
  StationOccupied,
  ArmOccupied,
  ArmEmpty,
};

enum class RobotAlarm {
  None,
  WaferPresenceMismatch,
  GateClosedDuringTransfer,
  MotionTimeout,  // PLT-03: the target was not reached within 3 s
};

struct RobotResult {
  bool accepted = false;
  RobotReason reason = RobotReason::None;
};

struct RobotInputs {
  bool gateOpen = false;  // gate or door this robot reaches through; ignored for the aligner
  bool stationHasWafer = false;
  bool armHasWafer = false;    // wafer sensor on the end effector
  bool motionTimeout = false;  // from the motion layer
  // Last sub-motion the motion layer finished. Naming the step, instead of a "done" bit, keeps a
  // stale bit from the previous sub-motion from skipping the next one.
  RobotStep reached = RobotStep::Idle;
};

// Wafer position update for the wafer tracker.
enum class WaferMove { None, StationToArm, ArmToStation };

struct RobotEvent {
  WaferMove wafer = WaferMove::None;
  bool completed = false;
  bool closeGate = false;  // the arm is out and the station has a gate
  RobotAlarm alarm = RobotAlarm::None;
};

class WaferRobot {
public:
  static constexpr std::size_t kStepCount = 5;

  [[nodiscard]] RobotResult pick(Station station, const RobotInputs& in) noexcept;
  [[nodiscard]] RobotResult place(Station station, const RobotInputs& in) noexcept;

  // Call every 10 ms.
  [[nodiscard]] RobotEvent onTickMs(int dtMs, const RobotInputs& in) noexcept;

  // The sub-motion to run now. Idle and Hold mean: do not move.
  [[nodiscard]] RobotStep step() const noexcept;
  [[nodiscard]] Station station() const noexcept { return station_; }

  // Time spent in each sub-motion of the current or last transfer, in the order they ran.
  [[nodiscard]] const std::array<int, kStepCount>& stepMs() const noexcept { return stepMs_; }
  [[nodiscard]] int totalMs() const noexcept;

private:
  enum class Mode { Idle, Pick, Place, Hold };

  [[nodiscard]] RobotResult checkReady(Station station, const RobotInputs& in) const noexcept;
  void start(Mode mode, Station station) noexcept;
  RobotEvent hold(RobotAlarm alarm) noexcept;

  Mode mode_ = Mode::Idle;
  std::size_t pos_ = 0;  // position in the pick or place sequence
  Station station_{};
  std::array<int, kStepCount> stepMs_{};
};

std::string_view toString(RobotStep s) noexcept;
std::string_view toString(RobotReason r) noexcept;
std::string_view toString(RobotAlarm a) noexcept;

}  // namespace aldex::tmc
