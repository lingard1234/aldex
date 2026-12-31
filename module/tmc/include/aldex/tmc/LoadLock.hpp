#pragma once
// TMC-03: one load lock, the small chamber that moves wafers between atmosphere and vacuum.

#include <string_view>

namespace aldex::tmc {

struct LoadLockParams {
  double vacuumTorr = 0.1;  // must be below, same limit as ALM-03 / PLC-IL-03
  int stableMs = 2'000;
  int pumpTimeoutMs = 120'000;
  double atmosphereTorr = 755.0;  // PLT-03: vent completes at 760 +/- 5 Torr
  bool softPump = false;          // start slowly so that particles are not stirred up
  double softPumpEndTorr = 100.0;
};

enum class LoadLockState {
  Atm,
  Pumping,
  Vacuum,
  Venting,
  Hold,  // stopped by an alarm, pressure unknown, valves closed; Pump or Vent leaves it
};

enum class LoadLockReason { None, Busy, AtmDoorOpen, VacuumGateOpen };

enum class LoadLockAlarm {
  None,
  PumpdownTimeout,  // suspected leak
  DoorOpened,       // the opposite door opened while pumping or venting
};

struct LoadLockResult {
  bool accepted = false;
  LoadLockReason reason = LoadLockReason::None;
};

struct LoadLockInputs {
  double pressureTorr = 760.0;
  bool atmDoorClosed = false;
  bool vacuumGateClosed = false;
};

struct LoadLockOutputs {
  bool softPumpValve = false;
  bool roughValve = false;
  bool ventValve = false;
};

struct LoadLockEvent {
  bool completed = false;
  LoadLockAlarm alarm = LoadLockAlarm::None;
};

class LoadLock {
public:
  LoadLock() = default;
  explicit LoadLock(const LoadLockParams& params) : p_(params) {}

  [[nodiscard]] LoadLockResult pump(const LoadLockInputs& in) noexcept;
  [[nodiscard]] LoadLockResult vent(const LoadLockInputs& in) noexcept;

  // Call every 10 ms.
  [[nodiscard]] LoadLockEvent onTickMs(int dtMs, const LoadLockInputs& in) noexcept;

  [[nodiscard]] LoadLockState state() const noexcept { return s_; }
  [[nodiscard]] LoadLockOutputs outputs() const noexcept;
  // Duration of the current or last pump or vent, including the stable time.
  [[nodiscard]] int elapsedMs() const noexcept { return elapsedMs_; }

private:
  void start(LoadLockState s, const LoadLockInputs& in) noexcept;
  LoadLockEvent tickPumping(int dtMs, const LoadLockInputs& in) noexcept;

  LoadLockParams p_{};
  LoadLockState s_ = LoadLockState::Atm;
  bool softStage_ = false;  // which valve is open while pumping
  int elapsedMs_ = 0;
  int belowTargetMs_ = 0;
};

std::string_view toString(LoadLockState s) noexcept;
std::string_view toString(LoadLockReason r) noexcept;
std::string_view toString(LoadLockAlarm a) noexcept;

}  // namespace aldex::tmc
