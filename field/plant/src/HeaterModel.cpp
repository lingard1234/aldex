#include "aldex/plant/HeaterModel.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace aldex::plant {
namespace {

constexpr double kStepS = 0.001 / HeaterModel::kStepsPerMs;
constexpr double kStepsPerHour = 3600.0 / kStepS;
constexpr int kMaxDeadTimeMs = 60'000;  // bounds the ring buffer

void require(bool ok, const std::string& name, const std::string& rule) {
  if (!ok) throw std::runtime_error(name + " must be " + rule);
}

YAML::Node child(const YAML::Node& parent, const std::string& key, const std::string& name) {
  if (!parent.IsMap() || !parent[key]) throw std::runtime_error(name + " is missing");
  return parent[key];
}

template <typename T>
T read(const YAML::Node& section, const std::string& key, const std::string& name) {
  const YAML::Node value = child(section, key, name);
  try {
    return value.as<T>();
  } catch (const YAML::Exception&) {
    throw std::runtime_error(name + " has an invalid value");
  }
}

double readNumber(const YAML::Node& section, const std::string& key, const std::string& name) {
  const auto value = read<double>(section, key, name);
  require(std::isfinite(value), name, "a finite number");
  return value;
}

HeaterParams readNominal(const YAML::Node& heater) {
  const auto number = [&](const std::string& key) {
    return readNumber(heater, key, "heater." + key);
  };
  const HeaterParams p{.powerW = number("power_w"),
                       .heatCapacityJPerK = number("heat_capacity_j_per_k"),
                       .resistanceKPerW = number("resistance_k_per_w"),
                       .ambientC = number("ambient_c"),
                       .deadTimeMs = read<int>(heater, "dead_time_ms", "heater.dead_time_ms"),
                       .noiseSigmaC = number("noise_sigma_c"),
                       .driftCPerHour = number("drift_c_per_hour"),
                       .minC = number("min_c"),
                       .maxC = number("max_c")};
  require(p.powerW > 0.0, "heater.power_w", "above 0");
  require(p.heatCapacityJPerK > 0.0, "heater.heat_capacity_j_per_k", "above 0");
  require(p.resistanceKPerW > 0.0, "heater.resistance_k_per_w", "above 0");
  require(p.deadTimeMs >= 0 && p.deadTimeMs <= kMaxDeadTimeMs, "heater.dead_time_ms",
          "0 to " + std::to_string(kMaxDeadTimeMs));
  require(p.noiseSigmaC >= 0.0, "heater.noise_sigma_c", "0 or more");
  require(p.minC < p.ambientC, "heater.min_c", "below ambient_c");
  require(p.maxC > p.ambientC, "heater.max_c", "above ambient_c");
  return p;
}

// PLT-01 [4]: chambers differ by at most 5 %. The product is checked too: it can overflow or
// round to zero although both factors are in range.
void scale(double& value, const YAML::Node& chamber, const std::string& key,
           const std::string& chamberName, const std::string& nominalName) {
  const std::string name = chamberName + "." + key;
  const double ratio = readNumber(chamber, key, name);
  require(ratio >= 0.95 && ratio <= 1.05, name, "0.95 to 1.05");
  value *= ratio;
  require(std::isfinite(value) && value > 0.0, nominalName + " times " + name,
          "a finite number above 0");
}

}  // namespace

std::array<HeaterParams, 3> loadHeaterParams(const std::filesystem::path& file) {
  try {
    const YAML::Node root = YAML::LoadFile(file.string());
    const HeaterParams nominal = readNominal(child(root, "heater", "heater"));
    const YAML::Node chambers = child(root, "chambers", "chambers");
    std::array<HeaterParams, 3> result;
    for (std::size_t i = 0; i < result.size(); ++i) {
      const std::string pm = "PM" + std::to_string(i + 1);
      const std::string name = "chambers." + pm;
      const YAML::Node chamber = child(chambers, pm, name);
      HeaterParams& p = result.at(i);
      p = nominal;
      scale(p.powerW, chamber, "power", name, "heater.power_w");
      scale(p.heatCapacityJPerK, chamber, "heat_capacity", name, "heater.heat_capacity_j_per_k");
      scale(p.resistanceKPerW, chamber, "resistance", name, "heater.resistance_k_per_w");
    }
    return result;
  } catch (const std::exception& e) {
    throw std::runtime_error(file.string() + ": " + e.what());
  }
}

HeaterModel::HeaterModel(const HeaterParams& params, std::uint64_t seed)
    : params_(params),
      // One slot more than theta: the oldest slot is the output from exactly theta ago.
      delay_(static_cast<std::size_t>(params.deadTimeMs) * kStepsPerMs + 1, 0.0),
      rng_(seed),
      actualC_(params.ambientC),
      sensorC_(params.ambientC) {}

double HeaterModel::delayed(double output) noexcept {
  delay_[next_] = output;
  next_ = (next_ + 1) % delay_.size();
  return delay_[next_];
}

void HeaterModel::step(const HeaterInputs& in, const HeaterFaults& faults) noexcept {
  if (faulted_) return;

  // A fault cuts the power at the heater itself, so it acts without the dead time of the output.
  const double u = delayed(std::clamp(in.output, 0.0, 1.0));  // NaN stays NaN and is caught below
  const double powerW = faults.heaterOpen ? 0.0 : params_.powerW * (1.0 - faults.powerLoss) * u;
  const double lossW = (actualC_ - params_.ambientC) / params_.resistanceKPerW;
  const double nextC =
      actualC_ + kStepS * (powerW - lossW + in.disturbanceW) / params_.heatCapacityJPerK;

  // Written so that NaN fails too. The last good values stay.
  if (!(nextC >= params_.minC && nextC <= params_.maxC)) {
    faulted_ = true;
    sensorBreak_ = true;
    return;
  }
  actualC_ = nextC;
  ++steps_;

  // Drawn on every step, so a sensor fault does not shift the noise that follows it.
  const double noiseC = params_.noiseSigmaC * noise_(rng_);
  sensorBreak_ = faults.sensorOpen;
  if (faults.sensorOpen) return;
  const double driftC = params_.driftCPerHour * static_cast<double>(steps_) / kStepsPerHour;
  sensorC_ = actualC_ + noiseC + driftC + faults.sensorOffsetC;
}

}  // namespace aldex::plant
