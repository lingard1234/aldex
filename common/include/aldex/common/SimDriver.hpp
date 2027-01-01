#pragma once
// Driver for a PLC living in the same process: no network, so runs are deterministic.
// Replaced by McProtocolDriver in W9 (PIF-06) once the PLC is a separate process.

#include <mutex>

#include "aldex/common/IPlcDriver.hpp"
#include "aldex/common/PlcMemory.hpp"

namespace aldex::common {

class SimDriver final : public IPlcDriver {
public:
  // plc must outlive the driver. Pass the lock the PLC scans under if it runs in another thread
  // (PLT-04 realtime): every request then moves its whole block between two scans.
  explicit SimDriver(PlcMemory& plc, std::mutex* plcLock = nullptr)
      : plc_(plc), plcLock_(plcLock) {}

  // Unplugs or replugs the simulated cable. connect() is needed again after replugging.
  void setReachable(bool reachable) noexcept;

  [[nodiscard]] PlcStatus connect() override;
  [[nodiscard]] PlcStatus readWords(IoArea area, int start, std::span<std::uint16_t> out) override;
  [[nodiscard]] PlcStatus writeWords(IoArea area, int start,
                                     std::span<const std::uint16_t> values) override;
  [[nodiscard]] PlcStatus readBits(IoArea area, int start, std::span<bool> out) override;
  [[nodiscard]] PlcStatus writeBits(IoArea area, int start, std::span<const bool> values) override;

private:
  [[nodiscard]] std::unique_lock<std::mutex> lockPlc() const;  // holds nothing without a lock

  PlcMemory& plc_;
  std::mutex* plcLock_;
  bool reachable_ = true;
  bool connected_ = false;
};

}  // namespace aldex::common
