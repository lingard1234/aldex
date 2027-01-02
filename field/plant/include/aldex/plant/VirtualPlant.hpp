#pragma once
// What the PLC sees: PM1 from HeaterModel (PLT-01) and ChamberModel (PLT-02), the robots and load
// locks from TransferModel (PLT-03).
// PLACEHOLDER: the gate follows its command at once, the transfer module pressure never moves and
// the vacuum pump always runs.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>

#include "aldex/plant/ChamberModel.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plant/HeaterModel.hpp"
#include "aldex/plant/TransferModel.hpp"

namespace aldex::plant {

struct PlantInputs {        // written by the PLC
  double heaterDuty = 0.0;  // 0..1, without effect while heaterOn is false
  bool heaterOn = false;
  bool gateOpen = false;
  std::array<bool, 2> aldOpen{};       // ALD1 (TMA), ALD2 (H2O)
  std::array<bool, 2> purgeOpen{};     // N2 carrier A, B
  std::array<double, 2> mfcSetSccm{};  // N2 carrier A, B
  double throttlePct = 0.0;            // 0 closed, 100 fully open
  TransferInputs transfer{};
};

struct PlantOutputs {  // read by the PLC
  double heaterC = 25.0;
  bool heaterSensorBreak = false;
  bool heaterOk = true;  // HTR_OK: the heater wire is whole. Says nothing about the sensor
  double chamberTorr = 0.02;
  double tmTorr = 0.10;  // transfer module, the value the PMC assumes too
  bool gateClosed = true;
  std::array<bool, 2> aldClosed{true, true};
  TransferOutputs transfer{};
};

struct FaultTarget {
  FaultKind kind = FaultKind::HeaterOpen;
  Part part = Part::None;
};

struct PlantParams {
  HeaterParams heater;
  ChamberParams chamber;
  TransferParams transfer{};  // the default moves no wafer
};

// PM1 from pm_vN.yaml, its valves from timing-profile.yaml. Throws like loadHeaterParams() and
// loadChamberParams(). The robots have a file of their own, see loadTransferParams().
[[nodiscard]] PlantParams loadPlantParams(const std::filesystem::path& pmFile,
                                          const std::filesystem::path& timingFile);

class VirtualPlant {
public:
  // The faults of PM1 that change a signal here. A label for a fault nobody could see would be a
  // wrong answer key. The purge valves are missing because they stay open once gas flows, so a
  // stuck or slow one would change nothing. PM2 and PM3 do not exist yet.
  static constexpr std::array<FaultTarget, 14> kVisibleFaults{{
      {.kind = FaultKind::HeaterOpen},
      {.kind = FaultKind::HeaterWorn},
      {.kind = FaultKind::SensorOpen},
      {.kind = FaultKind::SensorOffset},
      {.kind = FaultKind::ValveStuckOpen, .part = Part::Ald1},
      {.kind = FaultKind::ValveStuckOpen, .part = Part::Ald2},
      {.kind = FaultKind::ValveStuckClosed, .part = Part::Ald1},
      {.kind = FaultKind::ValveStuckClosed, .part = Part::Ald2},
      {.kind = FaultKind::ValveSlow, .part = Part::Ald1},
      {.kind = FaultKind::ValveSlow, .part = Part::Ald2},
      {.kind = FaultKind::MfcBlocked, .part = Part::MfcA},
      {.kind = FaultKind::MfcBlocked, .part = Part::MfcB},
      {.kind = FaultKind::Leak},
      {.kind = FaultKind::PumpStop},
  }};

  // The seed decides the sensor noise, the valve delays and the MFC errors and
  // whether a wafer slips.
  VirtualPlant(const PlantParams& params, std::uint64_t seed, FaultInjector faults = {});

  static constexpr std::int64_t kStepNs = 100'000;  // 0.1 ms

  // The clock stops at its limit (292 years) instead of overflowing.
  [[nodiscard]] static constexpr std::int64_t nextTimeNs(std::int64_t timeNs) noexcept {
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    return timeNs > kMax - kStepNs ? kMax : timeNs + kStepNs;
  }

  // One 0.1 ms step.
  void step() noexcept;

  void write(const PlantInputs& in) noexcept { in_ = in; }
  [[nodiscard]] const PlantOutputs& read() const noexcept { return out_; }
  // Simulation time since the start.
  [[nodiscard]] std::int64_t timeNs() const noexcept { return timeNs_; }
  [[nodiscard]] const FaultInjector& faults() const noexcept { return faults_; }
  [[nodiscard]] const TransferModel& transfer() const noexcept { return transfer_; }

private:
  void publish() noexcept;

  FaultInjector faults_;  // fixed for the run, so a thread may read it while it steps
  HeaterModel heater_;
  ChamberModel chamber_;
  TransferModel transfer_;
  PlantInputs in_;
  PlantOutputs out_;
  std::int64_t timeNs_ = 0;
};

}  // namespace aldex::plant
