#include "aldex/pmc/FdcMonitor.hpp"

#include <algorithm>
#include <cmath>

#include "aldex/common/StepTable.hpp"

namespace aldex::pmc {
namespace {

AldSource sourceOf(std::uint16_t valves) noexcept {
  if ((valves & common::kValveAld1) != 0) return AldSource::Ald1;
  if ((valves & common::kValveAld2) != 0) return AldSource::Ald2;
  return AldSource::None;
}

}  // namespace

void FdcMonitor::Running::add(double x) noexcept {
  min = count == 0 ? x : std::min(min, x);
  ++count;
  const double off = x - mean;
  mean += off / count;
  squares += off * (x - mean);
}

double FdcMonitor::Running::sigma() const noexcept {
  return count == 0 ? 0.0 : std::sqrt(squares / count);
}

void FdcMonitor::startRun() noexcept {
  discardPulse();
  inStep_ = false;
  dp_ = {};
  consecutive_ = {};
  missed_ = 0;
  deviationRaised_ = false;
}

FdcWarning FdcMonitor::sample(const PulseSample& s) noexcept {
  const AldSource source = s.running ? sourceOf(s.valves) : AldSource::None;
  const bool starts = source != AldSource::None && (!inStep_ || source != pulse_.source);
  FdcWarning warning;
  // This sample may already show the next pulse, so it does not count for the last one.
  if (pulse_.source != AldSource::None && (starts || !s.running)) {
    pulse_.endTorr = starts ? lastTorr_ : s.torr;
    warning = onPulseEnd(pulse_);
    discardPulse();
  }
  if (starts) {
    pulse_ = {
        .source = source, .baseTorr = lastTorr_, .peakTorr = s.torr, .cycle = s.cyclesDone + 1};
  } else if (pulse_.source != AldSource::None) {
    pulse_.peakTorr = std::max(pulse_.peakTorr, s.torr);
  }
  inStep_ = source != AldSource::None;
  lastTorr_ = s.torr;
  return warning;
}

FdcWarning FdcMonitor::onPulseEnd(const Pulse& pulse) noexcept {
  if (pulse.source == AldSource::None) return {};
  const std::size_t i = pulse.source == AldSource::Ald1 ? 0 : 1;
  const double delta = std::max(0.0, pulse.peakTorr - pulse.baseTorr);
  const double golden = p_.goldenTorr[i];
  const double least = p_.missingRatio * golden;
  if (golden > 0.0 && pulse.endTorr - pulse.baseTorr >= least) return {};
  dp_[i].add(delta);
  if (golden <= 0.0) return {};

  if (delta < least) {
    ++missed_;
    ++consecutive_[i];
    suspect_[i] = true;
    lastMissed_ = {.value = delta, .limit = least, .cycle = pulse.cycle, .source = pulse.source};
    if (consecutive_[i] > 1) return {};
    return {.code = Alarm::MissingPulseOnce, .detail = lastMissed_};
  }
  consecutive_[i] = 0;
  suspect_[i] = false;
  const double deviation = (delta - golden) / golden;
  if (std::abs(deviation) <= p_.deviationRatio || deviationRaised_) return {};
  deviationRaised_ = true;
  return {.code = Alarm::PulseDeviation,
          .detail = {.value = 100.0 * deviation,
                     .limit = 100.0 * p_.deviationRatio,
                     .cycle = pulse.cycle,
                     .source = pulse.source}};
}

int FdcMonitor::consecutiveMissed() const noexcept {
  return std::max(consecutive_[0], consecutive_[1]);
}

WaferFdc FdcMonitor::closeWafer(std::optional<double> tvLockPct) noexcept {
  WaferFdc wafer;
  for (std::size_t i = 0; i < dp_.size(); ++i) {
    wafer.dp[i] = {.count = dp_[i].count,
                   .meanTorr = dp_[i].mean,
                   .stdTorr = dp_[i].sigma(),
                   .minTorr = dp_[i].min};
  }
  wafer.missed = missed_;
  wafer.tvLockPct = tvLockPct;
  if (tvLockPct) judgeTv(*tvLockPct, wafer);
  return wafer;
}

void FdcMonitor::judgeTv(double lockPct, WaferFdc& wafer) noexcept {
  const bool firstWafer = tv_.first.count == 0;
  tv_.rises = !firstWafer && lockPct > tv_.last ? tv_.rises + 1 : 0;
  if (tv_.rises >= kTrendRises && !tv_.trendRaised) {
    tv_.trendRaised = true;
    wafer.tvTrend = {.code = Alarm::TvLockTrend,
                     .detail = {.value = lockPct, .limit = static_cast<double>(kTrendRises)}};
  }
  tv_.last = lockPct;

  if (tv_.first.count < kBaselineWafers) {
    tv_.first.add(lockPct);
    return;
  }
  const double ucl = tv_.first.mean + 3.0 * std::max(p_.tvSigmaMinPct, tv_.first.sigma());
  wafer.tvUclPct = ucl;
  if (lockPct > ucl && !tv_.highRaised) {
    tv_.highRaised = true;
    wafer.tvHigh = {.code = Alarm::TvLockHigh, .detail = {.value = lockPct, .limit = ucl}};
  }
}

}  // namespace aldex::pmc
