#pragma once
// Plant and Soft PLC in real time (PLT-04 [2]): one thread each, both following the OS clock, so
// scans really start late and really jitter. Only for timing measurements (E6, E16): two runs never
// give the same result.
//
// The threads share nothing but what plcLock guards: the plant IO and the PLC memory.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <thread>

#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/ScanStats.hpp"
#include "aldex/plc/SoftPlc.hpp"

namespace aldex::plc {

struct RealtimeReport {
  ScanSummary scan;
  double lockWaitMaxUs = 0.0;  // longest wait of a scan for plcLock, part of its execution time
};

class RealtimeLoop {
public:
  // Starts both threads. Until stop() the caller may touch plc only with plcLock held and plant not
  // at all. All three must outlive the loop.
  RealtimeLoop(SoftPlc& plc, plant::VirtualPlant& plant, std::mutex& plcLock);
  ~RealtimeLoop();
  RealtimeLoop(const RealtimeLoop&) = delete;
  RealtimeLoop& operator=(const RealtimeLoop&) = delete;
  RealtimeLoop(RealtimeLoop&&) = delete;
  RealtimeLoop& operator=(RealtimeLoop&&) = delete;

  // Blocks until a scan that began after this call has ended, so the PLC has seen everything
  // written before it. Returns at once after stop().
  void waitForScan() const;

  // Ends both threads after their current step. Calling it again returns the same report.
  RealtimeReport stop();

private:
  using Clock = std::chrono::steady_clock;

  void runPlant(Clock::time_point start);
  void runPlc(Clock::time_point start);

  SoftPlc& plc_;
  plant::VirtualPlant& plant_;
  std::mutex& plcLock_;
  plant::PlantInputs toPlant_;     // guarded by plcLock_
  plant::PlantOutputs fromPlant_;  // guarded by plcLock_

  // PLC thread only, until it is joined.
  ScanStats stats_;
  std::int64_t lockWaitMaxNs_ = 0;

  std::atomic<std::uint64_t> scansBegun_{0};
  std::atomic<std::uint64_t> scansDone_{0};
  std::atomic<bool> stopping_{false};
  std::thread plantThread_;
  std::thread plcThread_;
};

}  // namespace aldex::plc
