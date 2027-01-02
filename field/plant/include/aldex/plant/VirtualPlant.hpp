#pragma once
// PLACEHOLDER physics: the heater is at its setpoint at once, the pressures never move and every
// valve follows its command at once.
// HeaterModel (PLT-01) replaces the heater part once the PLC computes a heater output, and
// ChamberModel (PLT-02) the pressure and valve part once the PLC drives flows and throttle.

#include <array>
#include <cstdint>
#include <limits>
#include <utility>

#include "aldex/plant/FaultInjector.hpp"

namespace aldex::plant {

struct PlantInputs {  // written by the PLC
  double heaterSetC = 25.0;
  bool heaterOn = false;
  bool gateOpen = false;
  std::array<bool, 2> aldOpen{};    // ALD1 (TMA), ALD2 (H2O)
  std::array<bool, 2> purgeOpen{};  // N2 carrier A, B. No effect until ChamberModel is wired.
};

struct PlantOutputs {  // read by the PLC
  double heaterC = 25.0;
  bool heaterSensorBreak = false;
  double chamberTorr = 0.02;
  double tmTorr = 0.10;  // transfer module, the value the PMC assumes too
  bool gateClosed = true;
  std::array<bool, 2> aldClosed{true, true};
};

struct FaultTarget {
  FaultKind kind = FaultKind::HeaterOpen;
  Part part = Part::None;
};

class VirtualPlant {
public:
  // The faults of PM1 that change a signal here. The others need HeaterModel, ChamberModel or a
  // robot, and a label for a fault nobody could see would be a wrong answer key.
  static constexpr std::array<FaultTarget, 7> kVisibleFaults{{
      {.kind = FaultKind::HeaterOpen},
      {.kind = FaultKind::SensorOpen},
      {.kind = FaultKind::SensorOffset},
      {.kind = FaultKind::ValveStuckOpen, .part = Part::Ald1},
      {.kind = FaultKind::ValveStuckOpen, .part = Part::Ald2},
      {.kind = FaultKind::ValveStuckClosed, .part = Part::Ald1},
      {.kind = FaultKind::ValveStuckClosed, .part = Part::Ald2},
  }};

  VirtualPlant() = default;
  explicit VirtualPlant(FaultInjector faults) : faults_(std::move(faults)) {}

  static constexpr std::int64_t kStepNs = 100'000;  // 0.1 ms

  // The clock stops at its limit (292 years) instead of overflowing.
  [[nodiscard]] static constexpr std::int64_t nextTimeNs(std::int64_t timeNs) noexcept {
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    return timeNs > kMax - kStepNs ? kMax : timeNs + kStepNs;
  }

  // One 0.1 ms step.
  void step() noexcept {
    timeNs_ = nextTimeNs(timeNs_);
    constexpr double kAmbientC = 25.0;
    out_.heaterC = in_.heaterOn ? in_.heaterSetC : kAmbientC;
    out_.gateClosed = !in_.gateOpen;
    out_.aldClosed = {!in_.aldOpen[0], !in_.aldOpen[1]};
  }

  void write(const PlantInputs& in) noexcept { in_ = in; }
  [[nodiscard]] const PlantOutputs& read() const noexcept { return out_; }
  // Simulation time since the start.
  [[nodiscard]] std::int64_t timeNs() const noexcept { return timeNs_; }
  [[nodiscard]] const FaultInjector& faults() const noexcept { return faults_; }

private:
  FaultInjector faults_;  // fixed for the run, so a thread may read it while it steps
  PlantInputs in_;
  PlantOutputs out_;
  std::int64_t timeNs_ = 0;
};

}  // namespace aldex::plant
