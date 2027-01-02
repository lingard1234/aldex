#include "aldex/plant/ChamberModel.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "ParamFile.hpp"

namespace aldex::plant {
namespace {

constexpr double kStepS = 0.001 / ChamberModel::kStepsPerMs;
constexpr double kStepMs = 1.0 / ChamberModel::kStepsPerMs;
constexpr double kMaxValveMs = 1000.0;
// Far above any real chamber. They keep the pressure finite: NaN would never count as
// over-pressure.
constexpr double kMaxSccm = 100'000.0;
constexpr double kMinVolumeL = 0.001;
constexpr double kMaxVolumeL = 1000.0;
constexpr double kAtmosphereTorr = 760.0;
// 1 sccm is 1 cm3 per minute of gas at 0 C and 760 Torr.
constexpr double kTorrLPerSPerSccm = kAtmosphereTorr / 1000.0 / 60.0;

// 0..max. NaN becomes 0, so one bad PLC value cannot stay in the integration.
double limited(double value, double max) noexcept {
  return value > 0.0 ? std::min(value, max) : 0.0;
}

std::vector<ConductancePoint> readConductance(const YAML::Node& chamber) {
  const std::string name = "chamber.conductance";
  const auto rows = read<std::vector<std::vector<double>>>(chamber, "conductance", name);
  std::vector<ConductancePoint> curve;
  for (const std::vector<double>& row : rows) {
    require(row.size() == 2 && std::isfinite(row[0]) && std::isfinite(row[1]), name,
            "a list of [opening %, L/s]");
    const ConductancePoint point{.openingPct = row[0], .litersPerS = row[1]};
    require(point.litersPerS >= 0.0, name, "0 or more");
    require(curve.empty() || (point.openingPct > curve.back().openingPct &&
                              point.litersPerS >= curve.back().litersPerS),
            name, "in rising order");
    curve.push_back(point);
  }
  require(curve.size() >= 2 && curve.front().openingPct == 0.0 && curve.back().openingPct == 100.0,
          name, "given from 0 to 100 %");
  require(curve.back().litersPerS > 0.0, name, "above 0 L/s when fully open");
  return curve;
}

MfcParams readMfc(const YAML::Node& mfc) {
  const auto number = [&](const std::string& key) { return readNumber(mfc, key, "mfc." + key); };
  const double fullScale = number("full_scale_sccm");
  const double tauMs = number("tau_ms");
  const double deadband = number("deadband_fs");
  const double accuracy = number("accuracy_fs");
  require(fullScale > 0.0 && fullScale <= kMaxSccm, "mfc.full_scale_sccm",
          "above 0 and up to 100000");
  require(tauMs >= kStepMs, "mfc.tau_ms", "at least one 0.1 ms step");
  require(deadband >= 0.0 && deadband < 1.0, "mfc.deadband_fs", "0 or more and below 1");
  require(accuracy >= 0.0 && accuracy < 1.0, "mfc.accuracy_fs", "0 or more and below 1");
  return {.fullScaleSccm = fullScale,
          .tauMs = tauMs,
          .deadbandSccm = deadband * fullScale,
          .accuracySccm = accuracy * fullScale};
}

ValveParams readValve(const YAML::Node& timing, const std::string& profile) {
  const std::string name = "valves." + profile;
  const YAML::Node valve = child(child(timing, "valves", "valves"), profile, name);
  const auto number = [&](const std::string& key) {
    return readNumber(valve, key, name + "." + key);
  };
  require(valve.IsMap(), name, "a map of delays");
  const bool twoTimes = valve["open_ms"] || valve["close_ms"];
  require(!(twoTimes && valve["response_ms"]), name, "either open_ms and close_ms or response_ms");
  ValveParams p;
  if (twoTimes) {
    p.openMs = number("open_ms");
    p.closeMs = number("close_ms");
  } else {  // most datasheets give one response time for both directions
    p.openMs = number("response_ms");
    p.closeMs = p.openMs;
  }
  if (valve["spread_ms"]) p.spreadMs = number("spread_ms");
  const auto [shortest, longest] = std::minmax(p.openMs, p.closeMs);
  require(shortest >= kStepMs && longest <= kMaxValveMs, name + " delay", "0.1 to 1000 ms");
  require(p.spreadMs >= 0.0 && p.spreadMs < shortest, name + ".spread_ms",
          "0 or more and below the delay");
  return p;
}

int delaySteps(double nominalMs, double spreadMs, std::mt19937_64& rng) {
  std::uniform_real_distribution<double> spread(-spreadMs, spreadMs);
  const double ms = nominalMs + spread(rng);
  return std::max(1, static_cast<int>(std::lround(ms * ChamberModel::kStepsPerMs)));
}

double conductance(const std::vector<ConductancePoint>& curve, double openingPct) noexcept {
  for (std::size_t i = 1; i < curve.size(); ++i) {
    const ConductancePoint& a = curve[i - 1];
    const ConductancePoint& b = curve[i];
    if (openingPct > b.openingPct) continue;
    return std::lerp(a.litersPerS, b.litersPerS,
                     (openingPct - a.openingPct) / (b.openingPct - a.openingPct));
  }
  return curve.back().litersPerS;
}

}  // namespace

ChamberParams loadChamberParams(const std::filesystem::path& pmFile,
                                const std::filesystem::path& timingFile) {
  ChamberParams p;
  std::string profile;
  try {
    const YAML::Node root = YAML::LoadFile(pmFile.string());
    const YAML::Node chamber = child(root, "chamber", "chamber");
    p.volumeL = readNumber(chamber, "volume_l", "chamber.volume_l");
    p.overPressureTorr = readNumber(chamber, "over_pressure_torr", "chamber.over_pressure_torr");
    p.conductance = readConductance(chamber);
    require(p.volumeL >= kMinVolumeL && p.volumeL <= kMaxVolumeL, "chamber.volume_l",
            "0.001 to 1000");
    // Otherwise one Euler step removes more gas than the chamber holds.
    require(p.conductance.back().litersPerS * kStepS < p.volumeL, "chamber.volume_l",
            "more than the pump removes in 0.1 ms");
    require(p.overPressureTorr > 0.0, "chamber.over_pressure_torr", "above 0");
    p.throttleStrokeMs = readNumber(chamber, "throttle_stroke_ms", "chamber.throttle_stroke_ms");
    require(p.throttleStrokeMs >= kStepMs, "chamber.throttle_stroke_ms",
            "at least one 0.1 ms step");
    const YAML::Node pulse = child(chamber, "pulse_sccm", "chamber.pulse_sccm");
    for (std::size_t i = 0; i < p.pulseSccm.size(); ++i) {
      const std::string key = "ALD" + std::to_string(i + 1);
      const std::string name = "chamber.pulse_sccm." + key;
      p.pulseSccm.at(i) = readNumber(pulse, key, name);
      require(p.pulseSccm.at(i) >= 0.0 && p.pulseSccm.at(i) <= kMaxSccm, name, "0 to 100000");
    }
    p.mfc = readMfc(child(root, "mfc", "mfc"));
    profile = read<std::string>(root, "valve_profile", "valve_profile");
  } catch (const std::exception& e) {
    throw std::runtime_error(pmFile.string() + ": " + e.what());
  }
  try {
    p.valve = readValve(YAML::LoadFile(timingFile.string()), profile);
  } catch (const std::exception& e) {
    throw std::runtime_error(timingFile.string() + ": " + e.what());
  }
  return p;
}

Valve::Valve(const ValveParams& params, std::mt19937_64& rng)
    : openSteps_(delaySteps(params.openMs, params.spreadMs, rng)),
      closeSteps_(delaySteps(params.closeMs, params.spreadMs, rng)) {}

void Valve::step(bool openCommand, const ValveFaults& faults) noexcept {
  const bool stuck = openCommand ? faults.stuckClosed : faults.stuckOpen;
  if (openCommand == open_ || stuck) {
    waited_ = 0;
    return;
  }
  const auto extraSteps = static_cast<int>(std::lround(faults.extraDelayMs / kStepMs));
  if (++waited_ < (openCommand ? openSteps_ : closeSteps_) + extraSteps) return;
  waited_ = 0;
  open_ = openCommand;
  if (!open_) ++cycles_;
}

Mfc::Mfc(const MfcParams& params, std::mt19937_64& rng)
    : params_(params),
      errorSccm_(
          std::uniform_real_distribution<double>(-params.accuracySccm, params.accuracySccm)(rng)) {}

void Mfc::step(double setSccm, double loss) noexcept {
  const double wanted = limited(setSccm, params_.fullScaleSccm);
  // 0 passes the deadband, or a small flow could never be shut off.
  if (wanted == 0.0 || std::abs(wanted - setSccm_) > params_.deadbandSccm) setSccm_ = wanted;
  const double target =
      setSccm_ == 0.0 ? 0.0 : limited(setSccm_ + errorSccm_, params_.fullScaleSccm);
  flowSccm_ += (target * (1.0 - loss) - flowSccm_) * kStepMs / params_.tauMs;
}

ThrottleDrive::ThrottleDrive(double strokeMs) noexcept : stepPct_(100.0 * kStepMs / strokeMs) {}

void ThrottleDrive::step(double commandPct) noexcept {
  const double distance = limited(commandPct, 100.0) - positionPct_;
  positionPct_ += std::clamp(distance, -stepPct_, stepPct_);
}

ChamberModel::ChamberModel(const ChamberParams& params, std::uint64_t seed)
    : params_(params),
      rng_(seed),
      mfcs_{Mfc(params.mfc, rng_), Mfc(params.mfc, rng_)},
      purgeValves_{Valve(params.valve, rng_), Valve(params.valve, rng_)},
      aldValves_{Valve(params.valve, rng_), Valve(params.valve, rng_)} {}

void ChamberModel::step(const ChamberInputs& in, const ChamberFaults& faults) noexcept {
  // Pressure first: this step runs with the flows and valve positions it started with.
  double inflowSccm = 0.0;
  for (std::size_t i = 0; i < mfcs_.size(); ++i) {
    if (purgeValves_[i].isOpen()) inflowSccm += mfcs_[i].flowSccm();
    if (aldValves_[i].isOpen()) inflowSccm += params_.pulseSccm[i];
  }
  // Outside air cannot push the chamber above its own pressure, not even within one step.
  const double toAtmosphereSccm = std::max(0.0, kAtmosphereTorr - pressureTorr_) * params_.volumeL /
                                  (kStepS * kTorrLPerSPerSccm);
  inflowSccm += std::min(faults.leakSccm, toAtmosphereSccm);
  const double pumpedLPerS = in.pumpOn && !faults.pumpStopped
                                 ? conductance(params_.conductance, limited(in.throttlePct, 100.0))
                                 : 0.0;
  const double netTorrLPerS = inflowSccm * kTorrLPerSPerSccm - pumpedLPerS * pressureTorr_;
  // The step cannot remove more gas than there is; only rounding could go below 0.
  pressureTorr_ = std::max(0.0, pressureTorr_ + kStepS * netTorrLPerS / params_.volumeL);

  for (std::size_t i = 0; i < mfcs_.size(); ++i) {
    mfcs_[i].step(in.mfcSetSccm[i], faults.mfcLoss[i]);
    purgeValves_[i].step(in.purgeOpen[i], faults.purge[i]);
    aldValves_[i].step(in.aldOpen[i], faults.ald[i]);
  }
}

}  // namespace aldex::plant
