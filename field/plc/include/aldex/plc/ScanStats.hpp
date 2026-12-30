#pragma once
// Scan time statistics (PLC-01 [5]). Takes timestamps as arguments and never reads a clock, so the
// PLC logic stays deterministic and the tests do not wait.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace aldex::plc {

struct ScanSummary {
  // Whole run.
  std::uint64_t scans = 0;
  std::uint64_t overruns = 0;        // the scan itself took longer than the period
  std::uint64_t deadlineMisses = 0;  // finished after release + period, also when it started late
  double execMaxUs = 0.0;
  double jitterMaxUs = 0.0;
  // Last `window` scans.
  double execMeanUs = 0.0;
  double execP95Us = 0.0;
  double execP99Us = 0.0;
  double jitterP50Us = 0.0;
  double jitterP95Us = 0.0;
  double jitterP99Us = 0.0;
};

class ScanStats {
public:
  static constexpr std::int64_t kPeriodNs = 1'000'000;
  static constexpr std::size_t kDefaultWindow = 10'000;  // PLC-01 [5]

  explicit ScanStats(std::size_t window = kDefaultWindow);

  // releaseNs is when the scan should have started. Does not allocate.
  void record(std::int64_t releaseNs, std::int64_t startNs, std::int64_t endNs) noexcept;

  // Sorts copies, so call it outside the scan.
  [[nodiscard]] ScanSummary summary() const;

private:
  std::vector<std::int64_t> execNs_;    // ring buffer
  std::vector<std::int64_t> jitterNs_;  // ring buffer, |interval - period|, from the second scan on
  std::uint64_t scans_ = 0;
  std::uint64_t overruns_ = 0;
  std::uint64_t deadlineMisses_ = 0;
  std::int64_t execMaxNs_ = 0;
  std::int64_t jitterMaxNs_ = 0;
  std::int64_t lastStartNs_ = 0;
};

}  // namespace aldex::plc
