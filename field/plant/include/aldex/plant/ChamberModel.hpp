#pragma once
// Chamber pressure, gas flow and valves (PLT-02):
//   V dP/dt = Qin - C(phi) P     integrated with Euler in 0.1 ms steps
// Qin is the N2 let in by the purge valves plus the pulse flow of every open ALD valve.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

namespace aldex::plant {

struct MfcParams {
  double fullScaleSccm = 0.0;
  double tauMs = 0.0;
  double deadbandSccm = 0.0;  // a smaller setpoint change does not move the MFC
  double accuracySccm = 0.0;  // largest constant error of one unit
};

struct ValveParams {
  double openMs = 0.0;
  double closeMs = 0.0;
  double spreadMs = 0.0;  // one valve differs from the nominal delay by at most this much
};

struct ConductancePoint {
  double openingPct = 0.0;
  double litersPerS = 0.0;
};

struct ChamberParams {
  double volumeL = 0.0;
  double overPressureTorr = 0.0;
  double throttleStrokeMs = 0.0;              // from closed to fully open
  std::vector<ConductancePoint> conductance;  // C(phi), 0 to 100 %, linear in between
  std::array<double, 2> pulseSccm{};          // ALD1, ALD2
  MfcParams mfc;
  ValveParams valve;
};

// pm_vN.yaml holds the chamber and names a valve profile in timing-profile.yaml. A missing key, an
// unusable value or a missing file throws std::runtime_error naming it. Only spread_ms is optional:
// a profile without it gives every valve the nominal delay.
[[nodiscard]] ChamberParams loadChamberParams(const std::filesystem::path& pmFile,
                                              const std::filesystem::path& timingFile);

// Set by the fault injector (PLT-06).
struct ValveFaults {
  bool stuckOpen = false;    // does not close any more, still opens
  bool stuckClosed = false;  // does not open any more, still closes
  double extraDelayMs = 0.0;
};

struct ChamberFaults {
  std::array<ValveFaults, 2> purge;  // purge valve of carrier A, B
  std::array<ValveFaults, 2> ald;    // ALD1, ALD2
  std::array<double, 2> mfcLoss{};   // blocked MFC of carrier A, B: 0.5 = half the flow
  double leakSccm = 0.0;             // let in from outside
  bool pumpStopped = false;
};

// A valve that follows its command after a delay of its own, rounded to whole 0.1 ms steps (at
// least one).
class Valve {
public:
  Valve(const ValveParams& params, std::mt19937_64& rng);

  // One 0.1 ms step. A command shorter than the rounded delay does not move the valve.
  void step(bool openCommand, const ValveFaults& faults = {}) noexcept;

  // The limit switches: open while gas can pass, closed otherwise.
  [[nodiscard]] bool isOpen() const noexcept { return open_; }
  // Completed open + close cycles since the start.
  [[nodiscard]] std::int64_t cycles() const noexcept { return cycles_; }

private:
  int openSteps_;
  int closeSteps_;
  int waited_ = 0;
  bool open_ = false;
  std::int64_t cycles_ = 0;
};

// Mass flow controller: first-order lag towards the setpoint plus a constant error.
class Mfc {
public:
  Mfc(const MfcParams& params, std::mt19937_64& rng);

  // One 0.1 ms step. A setpoint of 0 always shuts the flow off, NaN counts as 0.
  // loss is the share of the flow a blockage takes away, 0 to 1.
  void step(double setSccm, double loss = 0.0) noexcept;

  [[nodiscard]] double flowSccm() const noexcept { return flowSccm_; }

private:
  MfcParams params_;
  double errorSccm_;
  double setSccm_ = 0.0;  // the last setpoint that got past the deadband
  double flowSccm_ = 0.0;
};

// The motor of the throttle valve: towards its command at constant speed. Starts closed.
class ThrottleDrive {
public:
  explicit ThrottleDrive(double strokeMs) noexcept;
  // One 0.1 ms step. The command is limited to 0..100, NaN counts as 0.
  void step(double commandPct) noexcept;
  [[nodiscard]] double positionPct() const noexcept { return positionPct_; }

private:
  double stepPct_;
  double positionPct_ = 0.0;
};

struct ChamberInputs {
  std::array<double, 2> mfcSetSccm{};  // N2 carrier A, B
  std::array<bool, 2> purgeOpen{};     // purge valve of carrier A, B
  std::array<bool, 2> aldOpen{};       // ALD1 (TMA), ALD2 (H2O)
  double throttlePct = 0.0;  // phi, where the valve is, limited to 0..100, NaN counts as 0
  bool pumpOn = false;
};

class ChamberModel {
public:
  static constexpr int kStepsPerMs = 10;  // 0.1 ms step

  // params must come from loadChamberParams() or satisfy the same limits.
  // The seed decides the delay of every valve and the error of every MFC.
  ChamberModel(const ChamberParams& params, std::uint64_t seed);

  // One 0.1 ms step.
  void step(const ChamberInputs& in, const ChamberFaults& faults = {}) noexcept;

  [[nodiscard]] double pressureTorr() const noexcept { return pressureTorr_; }
  [[nodiscard]] bool overPressure() const noexcept {
    return pressureTorr_ > params_.overPressureTorr;
  }
  [[nodiscard]] const Mfc& mfc(std::size_t line) const { return mfcs_.at(line); }
  [[nodiscard]] const Valve& purgeValve(std::size_t line) const { return purgeValves_.at(line); }
  [[nodiscard]] const Valve& aldValve(std::size_t source) const { return aldValves_.at(source); }

private:
  ChamberParams params_;
  std::mt19937_64 rng_;  // used only while the valves and MFCs below are built
  std::array<Mfc, 2> mfcs_;
  std::array<Valve, 2> purgeValves_;
  std::array<Valve, 2> aldValves_;
  double pressureTorr_ = 0.0;
};

}  // namespace aldex::plant
