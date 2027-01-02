#pragma once
// Fault detection (FDC) of one PM, spec 4.3 and 8: did every ALD pulse reach the chamber, and does
// the throttle valve drift. It judges the rise dP = peak - pressure right before the pulse, because
// the base pressure moves with the flow and the throttle valve.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "aldex/pmc/AlarmManager.hpp"
#include "aldex/pmc/PMState.hpp"

namespace aldex::pmc {

struct FdcParams {
  // Expected dP of ALD1 and ALD2 in this PM: chambers differ. 0: unknown, pulses are not judged.
  std::array<double, 2> goldenTorr{};
  double missingRatio = 0.20;    // below this share of the golden the pulse is missing
  double deviationRatio = 0.10;  // PK-01 above this
  double tvSigmaMinPct = 0.2;    // lower bound of sigma, in % of opening
};

struct Pulse {
  AldSource source = AldSource::None;
  double baseTorr = 0.0;
  double peakTorr = 0.0;
  int cycle = 0;         // from 1
  double endTorr = 0.0;  // after its purge
};

// What the PMC knows at one tick.
struct PulseSample {
  double torr = 0.0;
  bool running = false;      // the PLC runs a step table
  std::uint16_t valves = 0;  // of the step it is in, common::kValve...
  int cyclesDone = 0;
};

struct FdcWarning {
  Alarm code = Alarm::None;
  AlarmDetail detail;
};

struct PulseStats {
  int count = 0;
  double meanTorr = 0.0;
  double stdTorr = 0.0;
  double minTorr = 0.0;
};

struct WaferFdc {
  std::array<PulseStats, 2> dp;  // ALD1, ALD2
  int missed = 0;
  std::optional<double> tvLockPct;
  std::optional<double> tvUclPct;  // empty while the baseline is being built
  FdcWarning tvHigh;               // FDC-TV-01 or None
  FdcWarning tvTrend;              // FDC-TV-02 or None
};

class FdcMonitor {
public:
  static constexpr int kBaselineWafers = 5;
  static constexpr int kTrendRises = 5;

  FdcMonitor() = default;
  explicit FdcMonitor(const FdcParams& params) : p_(params) {}

  // For the next run. Keeps the throttle valve baseline.
  void setParams(const FdcParams& params) noexcept { p_ = params; }

  // Before the first pulse of a wafer, SEASON or MONITOR.
  void startRun() noexcept;
  // Every tick, also between pulses: the last sample before a pulse is its base. Steps shorter than
  // a tick may be missed. A pulse is judged when the next one starts or the run ends, so a slow
  // valve still counts as a pulse.
  FdcWarning sample(const PulseSample& s) noexcept;
  // The run was cut off: the pulse that was going on says nothing.
  void discardPulse() noexcept { pulse_.source = AldSource::None; }

  // Returns MP-00 or PK-01 (once per run). The second miss in a row is no warning but the alarm
  // MP-01, which PMStateMachine raises from consecutiveMissed(). A rise that is still there after
  // the purge is not judged: the chamber is filling up, as in the first cycle of SEASON.
  FdcWarning onPulseEnd(const Pulse& pulse) noexcept;
  // ALD1 and ALD2 are counted apart: a good H2O pulse says nothing about the TMA valve.
  [[nodiscard]] int consecutiveMissed() const noexcept;
  [[nodiscard]] const AlarmDetail& lastMissed() const noexcept { return lastMissed_; }
  // The latest pulse of a valve was missing. Only a good pulse of that valve ends this.
  [[nodiscard]] bool valveSuspect() const noexcept { return suspect_[0] || suspect_[1]; }

  // Wafer done. tvLockPct is the position the throttle valve was locked at, if known.
  WaferFdc closeWafer(std::optional<double> tvLockPct) noexcept;
  // Spec 6: the next five wafers after an approved PM build a new baseline.
  void resetBaseline() noexcept { tv_ = {}; }

private:
  struct Running {  // mean and variance without keeping the values
    int count = 0;
    double mean = 0.0;
    double squares = 0.0;
    double min = 0.0;
    void add(double x) noexcept;
    [[nodiscard]] double sigma() const noexcept;  // of the population, as in the prototype
  };
  struct TvBaseline {
    Running first;
    double last = 0.0;
    int rises = 0;
    bool highRaised = false;  // once per baseline, or every wafer would repeat it
    bool trendRaised = false;
  };

  void judgeTv(double lockPct, WaferFdc& wafer) noexcept;

  FdcParams p_;
  Pulse pulse_;  // going on, source None: none
  double lastTorr_ = 0.0;
  bool inStep_ = false;  // its valve is still commanded open
  std::array<Running, 2> dp_;
  std::array<int, 2> consecutive_{};
  std::array<bool, 2> suspect_{};
  int missed_ = 0;
  bool deviationRaised_ = false;
  AlarmDetail lastMissed_;
  TvBaseline tv_;
};

}  // namespace aldex::pmc
