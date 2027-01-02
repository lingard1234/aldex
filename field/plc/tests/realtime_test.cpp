// PLT-04 [2]: plant and PLC in their own threads on the OS clock.
// CI machines stall, so nothing here expects a scan to be on time. How well the period is kept is
// measured by E16.
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/common/StepTable.hpp"
#include "aldex/common/StepTableWords.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/RealtimeLoop.hpp"
#include "aldex/plc/VirtualField.hpp"

using namespace aldex;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {

class PLT04Realtime : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok()) << io_.errors.front();
    field_ = std::make_unique<plc::VirtualField>(
        io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
        plant::VirtualPlant(plant::loadPlantParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML),
                            42));
    driver_ = std::make_unique<common::SimDriver>(field_->plc().memory(), &lock_);
    ASSERT_EQ(driver_->connect(), common::PlcStatus::Ok);
  }

  [[nodiscard]] std::unique_ptr<plc::RealtimeLoop> start() {
    return std::make_unique<plc::RealtimeLoop>(field_->plc(), field_->plant(), lock_);
  }

  [[nodiscard]] double read(const char* tag) {
    const std::scoped_lock hold(lock_);
    return common::loadTag(field_->plc().memory(), io_.map.at(tag));
  }

  void write(const char* tag, double value) {
    const std::scoped_lock hold(lock_);
    ASSERT_TRUE(common::storeTag(field_->plc().memory(), io_.map.at(tag), value));
  }

  common::IoMapResult io_;
  std::mutex lock_;
  std::unique_ptr<plc::VirtualField> field_;
  std::unique_ptr<common::SimDriver> driver_;
};

}  // namespace

// Both threads advance, and neither ever runs ahead of the clock.
TEST_F(PLT04Realtime, PlantAndPlcFollowTheClock) {
  const auto begin = Clock::now();
  const auto loop = start();
  loop->waitForScan();
  std::this_thread::sleep_for(50ms);
  const plc::RealtimeReport report = loop->stop();
  const auto elapsedNs = std::chrono::nanoseconds(Clock::now() - begin).count();

  EXPECT_GT(field_->nowNs(), 0);
  EXPECT_LE(field_->nowNs(), elapsedNs);
  EXPECT_GT(report.scan.scans, 0U);
  EXPECT_LE(static_cast<std::int64_t>(report.scan.scans) * plc::ScanStats::kPeriodNs, elapsedNs);
}

// The flow goes PC -> PLC thread -> plant thread and comes back as the chamber pressure.
TEST_F(PLT04Realtime, ValuesCrossBothThreads) {
  const auto loop = start();
  write("PM1.Throttle.PositionSV", 38.0);
  write("PM1.MFC.A.FlowSV", 200.0);
  const auto deadline = Clock::now() + 10s;
  while (read("PM1.Chamber.Pressure") < 0.1 && Clock::now() < deadline) {
    std::this_thread::sleep_for(1ms);
  }
  EXPECT_GE(read("PM1.Chamber.Pressure"), 0.1);
}

// PLC-04 counts scans, so a late scan moves a pulse but never drops or adds a part of it.
TEST_F(PLT04Realtime, PulseTableRunsToItsEnd) {
  common::StepTable table;
  table.steps[0] = {.valves = common::kValveAld1, .durationMs = 20};
  table.steps[1] = {.valves = common::kValvePurgeA, .durationMs = 20};
  table.stepCount = 2;
  table.cycles = 2;
  table.checksum = stepTableChecksum(table);
  const auto words = toWords(table);

  const auto loop = start();
  ASSERT_EQ(driver_->writeWords(common::IoArea::D, io_.map.at("PM1.Pulse.Table").addr, words),
            common::PlcStatus::Ok);
  write("PM1.Pulse.Start", 1.0);
  const auto deadline = Clock::now() + 10s;
  while (read("PM1.Pulse.Done") == 0.0 && Clock::now() < deadline) {
    std::this_thread::sleep_for(1ms);
  }
  EXPECT_DOUBLE_EQ(read("PM1.Pulse.Cycle"), 2.0);
  loop->stop();

  const std::vector<plc::PulseRecord> pulses = field_->plc().pulses().pulses();
  ASSERT_EQ(pulses.size(), 2U);
  for (const plc::PulseRecord& pulse : pulses) EXPECT_EQ(pulse.offAt - pulse.onAt, 20);
}

// A request that arrives during a scan waits for its end, so no block is half old and half new.
TEST_F(PLT04Realtime, DriverWaitsWhileTheLockIsHeld) {
  std::vector<std::uint16_t> words(4);
  std::array<bool, 4> bits{};
  const std::vector<std::function<common::PlcStatus()>> requests{
      [&] { return driver_->readWords(common::IoArea::D, 0, words); },
      [&] { return driver_->writeWords(common::IoArea::D, 0, words); },
      [&] { return driver_->readBits(common::IoArea::M, 0, bits); },
      [&] { return driver_->writeBits(common::IoArea::M, 0, bits); }};
  for (std::size_t i = 0; i < requests.size(); ++i) {
    std::unique_lock hold(lock_);
    auto result = std::async(std::launch::async, requests[i]);
    EXPECT_EQ(result.wait_for(50ms), std::future_status::timeout) << i;
    hold.unlock();
    EXPECT_EQ(result.get(), common::PlcStatus::Ok) << i;
  }
}

// What was written before waitForScan() has been seen by the PLC after it, however late the PLC is.
TEST_F(PLT04Realtime, WaitForScanReturnsAfterAWholeNewScan) {
  const auto loop = start();
  for (const double sv : {100.0, 200.0, 300.0}) {
    write("PM1.MFC.A.FlowSV", sv);
    loop->waitForScan();
    const std::scoped_lock hold(lock_);
    EXPECT_DOUBLE_EQ(field_->plc().outputs().mfcSetSccm[0], sv);
  }

  std::unique_lock hold(lock_);  // stalls the PLC
  auto waiting = std::async(std::launch::async, [&] { loop->waitForScan(); });
  EXPECT_EQ(waiting.wait_for(50ms), std::future_status::timeout);
  hold.unlock();
  EXPECT_EQ(waiting.wait_for(10s), std::future_status::ready);
}

// A scan held up by the lock counts as slow, and the report says the lock did it.
TEST_F(PLT04Realtime, ReportShowsTheLockWait) {
  // The OS may stall the PLC before it reaches the lock. Then nothing waited, so try again.
  std::unique_ptr<plc::RealtimeLoop> loop;
  plc::RealtimeReport report;
  const auto deadline = Clock::now() + 10s;
  do {
    loop = start();
    loop->waitForScan();
    {
      const std::scoped_lock hold(lock_);
      std::this_thread::sleep_for(30ms);
    }
    loop->waitForScan();
    report = loop->stop();
  } while (report.lockWaitMaxUs <= 10'000.0 && Clock::now() < deadline);
  EXPECT_GT(report.lockWaitMaxUs, 10'000.0);
  EXPECT_GE(report.scan.execMaxUs, report.lockWaitMaxUs);
  EXPECT_GT(report.scan.overruns, 0U);
  EXPECT_GT(report.scan.deadlineMisses, 0U);

  EXPECT_EQ(loop->stop().scan.scans, report.scan.scans);  // stopping twice is harmless
  loop->waitForScan();                                    // and nothing waits for a stopped PLC
}
