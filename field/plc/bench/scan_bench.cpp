// E16: runs the PLC scan against the real clock and prints how well the 1 ms period was kept.
// Usage: aldex_scan_bench <io_map.csv> <interlocks.yaml> <pm params> <timing profile> <seconds>
// This is a measurement tool. The PLC itself never reads the clock (ADR-003).
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "aldex/common/IoMap.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/ScanStats.hpp"
#include "aldex/plc/SoftPlc.hpp"

namespace {

using Clock = std::chrono::steady_clock;
using aldex::plc::ScanStats;
using aldex::plc::ScanSummary;

constexpr int kScansPerSecond = 1000;
constexpr int kMaxSeconds = 3600;  // one hour, the jitter run of the control design
constexpr int kPlantStepsPerScan = 10;

std::int64_t ns(Clock::time_point t) {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}

// spin = 0 is a plain sleep_until. PLC-01 [6] sleeps until 200 us before the release, then spins.
void waitUntil(Clock::time_point release, std::chrono::microseconds spin) {
  std::this_thread::sleep_until(release - spin);
  while (Clock::now() < release) {
  }
}

ScanSummary measure(const aldex::common::IoMap& map, const aldex::plc::InterlockTable& interlocks,
                    const aldex::plant::PlantParams& params, int seconds,
                    std::chrono::microseconds spin) {
  const auto plc = std::make_unique<aldex::plc::SoftPlc>(map, interlocks);
  aldex::plant::VirtualPlant plant(params, 42);
  const int scans = seconds * kScansPerSecond;
  ScanStats stats(static_cast<std::size_t>(scans));

  // A late scan does not move the later releases, so one stall can miss several deadlines.
  auto release = Clock::now() + std::chrono::milliseconds(10);
  for (int i = 0; i < scans; ++i) {
    waitUntil(release, spin);
    const auto start = Clock::now();
    plc->scan(plant);
    const auto end = Clock::now();
    stats.record(ns(release), ns(start), ns(end));
    for (int step = 0; step < kPlantStepsPerScan; ++step) plant.step();
    release += std::chrono::nanoseconds(ScanStats::kPeriodNs);
  }
  return stats.summary();
}

void printRow(const std::string& name, const ScanSummary& s) {
  std::cout << "| " << name << " | " << s.scans << " | " << s.execMeanUs << " | " << s.execP95Us
            << " | " << s.execP99Us << " | " << s.execMaxUs << " | " << s.jitterP50Us << " | "
            << s.jitterP95Us << " | " << s.jitterP99Us << " | " << s.jitterMaxUs << " | "
            << s.overruns << " | " << s.deadlineMisses << " |\n"
            << std::flush;
}

int run(int argc, char** argv) {
  if (argc != 6) {
    throw std::runtime_error(
        "usage: aldex_scan_bench <io_map.csv> <interlocks.yaml> <pm params> <timing profile> "
        "<seconds>");
  }
  const std::string arg = argv[5];
  std::size_t parsed = 0;
  const int seconds = std::stoi(arg, &parsed);
  // stoi stops at the first non-digit, so "1.5" would silently measure 1 second.
  if (parsed != arg.size() || seconds < 1 || seconds > kMaxSeconds) {
    throw std::runtime_error("seconds must be a whole number from 1 to 3600");
  }
  std::ifstream csv(argv[1]);
  const aldex::common::IoMapResult io = aldex::common::loadIoMap(csv);
  if (!io.ok()) throw std::runtime_error(std::string(argv[1]) + ": " + io.errors.front());
  const aldex::plc::InterlockTable interlocks = aldex::plc::loadInterlocks(argv[2]);
  if (!interlocks.ok()) throw std::runtime_error(interlocks.errors.front());
  const aldex::plant::PlantParams params = aldex::plant::loadPlantParams(argv[3], argv[4]);

  std::cout << std::fixed << std::setprecision(2)
            << "| 대기 방식 | 스캔 수 | 실행 평균 µs | 실행 p95 µs | 실행 p99 µs | 실행 최대 µs | "
               "지터 p50 µs "
               "| 지터 p95 µs | 지터 p99 µs | 지터 최대 µs | 오버런 | Deadline Miss |\n"
            << "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
  printRow("sleep_until",
           measure(io.map, interlocks, params, seconds, std::chrono::microseconds(0)));
  printRow("sleep_until + 200 µs 스핀",
           measure(io.map, interlocks, params, seconds, std::chrono::microseconds(200)));
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "scan_bench: " << e.what() << '\n';
    return 1;
  }
}
