#include "aldex/plc/RealtimeLoop.hpp"

#include <algorithm>

namespace aldex::plc {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::nanoseconds;

constexpr nanoseconds kScan{ScanStats::kPeriodNs};
constexpr nanoseconds kPlantStep{plant::VirtualPlant::kStepNs};
constexpr std::chrono::microseconds kSpin{200};
constexpr std::chrono::microseconds kPollScan{100};

std::int64_t ns(Clock::time_point t) {
  return std::chrono::duration_cast<nanoseconds>(t.time_since_epoch()).count();
}

// PLC-01 [6]: the OS wakes a sleeping thread late, so the last 200 us are spent awake.
void waitUntil(Clock::time_point release) {
  std::this_thread::sleep_until(release - kSpin);
  while (Clock::now() < release) {
  }
}

}  // namespace

RealtimeLoop::RealtimeLoop(SoftPlc& plc, plant::VirtualPlant& plant, std::mutex& plcLock)
    : plc_(plc), plant_(plant), plcLock_(plcLock), fromPlant_(plant.read()) {
  const Clock::time_point start = Clock::now();
  plantThread_ = std::thread([this, start] { runPlant(start); });
  try {
    plcThread_ = std::thread([this, start] { runPlc(start); });
  } catch (...) {
    stop();  // no destructor runs for a half-built loop, and a thread left running ends the program
    throw;
  }
}

RealtimeLoop::~RealtimeLoop() { stop(); }

// A late step does not move the later ones in either thread: both catch up, so simulation time
// stays on the clock and plant and PLC cannot drift apart.
void RealtimeLoop::runPlant(Clock::time_point start) {
  for (Clock::time_point release = start + kPlantStep; !stopping_; release += kPlantStep) {
    std::this_thread::sleep_until(release);
    {
      const std::scoped_lock hold(plcLock_);
      plant_.write(toPlant_);
    }
    plant_.step();  // outside the lock: the physics may get slow, the scan must not wait for it
    const std::scoped_lock hold(plcLock_);
    fromPlant_ = plant_.read();
  }
}

void RealtimeLoop::runPlc(Clock::time_point start) {
  for (Clock::time_point release = start + kScan; !stopping_; release += kScan) {
    waitUntil(release);
    const Clock::time_point begin = Clock::now();
    Clock::time_point locked;
    {
      const std::scoped_lock hold(plcLock_);
      locked = Clock::now();
      plc_.readInputs(fromPlant_);
      plc_.execute();
      toPlant_ = plc_.outputs();
      ++scansDone_;
    }
    stats_.record(ns(release), ns(begin), ns(Clock::now()));
    lockWaitMaxNs_ = std::max(lockWaitMaxNs_, ns(locked) - ns(begin));
  }
}

// Scans and writes exclude each other, and a scan counts itself before it lets go of the lock. So
// the next count belongs to a scan that came after every finished write.
void RealtimeLoop::waitForScan() const {
  const std::uint64_t before = scansDone_;
  while (scansDone_ == before && !stopping_) std::this_thread::sleep_for(kPollScan);
}

RealtimeReport RealtimeLoop::stop() {
  stopping_ = true;
  if (plantThread_.joinable()) plantThread_.join();
  if (plcThread_.joinable()) plcThread_.join();
  return {.scan = stats_.summary(), .lockWaitMaxUs = static_cast<double>(lockWaitMaxNs_) / 1000.0};
}

}  // namespace aldex::plc
