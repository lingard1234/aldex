#include "aldex/plc/ScanStats.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace aldex::plc {
namespace {

double toUs(std::int64_t ns) { return static_cast<double>(ns) / 1000.0; }

// The filled part of a ring buffer after `count` writes, smallest first.
std::vector<std::int64_t> sorted(const std::vector<std::int64_t>& ring, std::uint64_t count) {
  const auto used = static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(count, ring.size()));
  std::vector<std::int64_t> values(ring.begin(), ring.begin() + used);
  std::sort(values.begin(), values.end());
  return values;
}

// Nearest rank: always a value that was really measured.
double percentileUs(const std::vector<std::int64_t>& values, double p) {
  if (values.empty()) return 0.0;
  const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(values.size())));
  return toUs(values[std::max<std::size_t>(rank, 1) - 1]);
}

}  // namespace

ScanStats::ScanStats(std::size_t window) : execNs_(window), jitterNs_(window) {
  if (window == 0) throw std::invalid_argument("ScanStats window must be above 0");
}

void ScanStats::record(std::int64_t releaseNs, std::int64_t startNs, std::int64_t endNs) noexcept {
  const std::int64_t execNs = endNs - startNs;
  execNs_[scans_ % execNs_.size()] = execNs;
  execMaxNs_ = std::max(execMaxNs_, execNs);
  if (execNs > kPeriodNs) ++overruns_;
  if (endNs > releaseNs + kPeriodNs) ++deadlineMisses_;

  if (scans_ > 0) {
    const std::int64_t offNs = startNs - lastStartNs_ - kPeriodNs;
    const std::int64_t jitterNs = offNs < 0 ? -offNs : offNs;
    jitterNs_[(scans_ - 1) % jitterNs_.size()] = jitterNs;
    jitterMaxNs_ = std::max(jitterMaxNs_, jitterNs);
  }
  lastStartNs_ = startNs;
  ++scans_;
}

ScanSummary ScanStats::summary() const {
  if (scans_ == 0) return {};
  const auto exec = sorted(execNs_, scans_);
  const auto jitter = sorted(jitterNs_, scans_ - 1);
  const std::int64_t sumNs = std::accumulate(exec.begin(), exec.end(), std::int64_t{0});
  return {.scans = scans_,
          .overruns = overruns_,
          .deadlineMisses = deadlineMisses_,
          .execMaxUs = toUs(execMaxNs_),
          .jitterMaxUs = toUs(jitterMaxNs_),
          .execMeanUs = toUs(sumNs) / static_cast<double>(exec.size()),
          .execP95Us = percentileUs(exec, 0.95),
          .execP99Us = percentileUs(exec, 0.99),
          .jitterP50Us = percentileUs(jitter, 0.50),
          .jitterP95Us = percentileUs(jitter, 0.95),
          .jitterP99Us = percentileUs(jitter, 0.99)};
}

}  // namespace aldex::plc
