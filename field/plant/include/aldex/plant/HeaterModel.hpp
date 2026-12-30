#pragma once
// Susceptor temperature (PLT-01):
//   C dT/dt = P u(t - theta) - (T - Tamb) / R     integrated with Euler in 0.1 ms steps
// The model keeps the true temperature and the sensor reading apart, so a log can tell a
// measurement error from a control error.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <random>
#include <vector>

namespace aldex::plant {

struct HeaterParams {
  double powerW = 0.0;             // P
  double heatCapacityJPerK = 0.0;  // C
  double resistanceKPerW = 0.0;    // R
  double ambientC = 0.0;           // Tamb, also the start temperature
  int deadTimeMs = 0;              // theta
  double noiseSigmaC = 0.0;
  double driftCPerHour = 0.0;
  double minC = 0.0;  // outside minC..maxC the integration has diverged
  double maxC = 0.0;
};

// PM1, PM2, PM3 from pm_vN.yaml. No defaults: a missing key, an unusable value or a missing file
// throws std::runtime_error naming it.
[[nodiscard]] std::array<HeaterParams, 3> loadHeaterParams(const std::filesystem::path& file);

struct HeaterInputs {
  double output = 0.0;        // u, limited to 0..1
  double disturbanceW = 0.0;  // extra heat flow, negative when a door opens or a cold wafer lands
};

// Set by the fault injector (PLT-06).
struct HeaterFaults {
  bool heaterOpen = false;     // broken wire: no power
  double powerLoss = 0.0;      // worn heater: 0.3 = 30 % less power
  bool sensorOpen = false;     // the reading stays at its last value
  double sensorOffsetC = 0.0;  // constant error on the reading
};

class HeaterModel {
public:
  static constexpr int kStepsPerMs = 10;  // 0.1 ms step

  // params must come from loadHeaterParams() or satisfy the same limits.
  HeaterModel(const HeaterParams& params, std::uint64_t seed);

  // One 0.1 ms step.
  void step(const HeaterInputs& in, const HeaterFaults& faults) noexcept;

  [[nodiscard]] double actualC() const noexcept { return actualC_; }
  [[nodiscard]] double sensorC() const noexcept { return sensorC_; }
  // For the PLC: do not trust sensorC().
  [[nodiscard]] bool sensorBreak() const noexcept { return sensorBreak_; }
  // The integration diverged. The model stays frozen until it is built again.
  [[nodiscard]] bool faulted() const noexcept { return faulted_; }

private:
  [[nodiscard]] double delayed(double output) noexcept;

  HeaterParams params_;
  std::vector<double> delay_;  // ring buffer: the outputs of the last theta
  std::size_t next_ = 0;
  std::int64_t steps_ = 0;
  std::mt19937_64 rng_;
  std::normal_distribution<double> noise_;
  double actualC_;
  double sensorC_;
  bool sensorBreak_ = false;
  bool faulted_ = false;
};

}  // namespace aldex::plant
