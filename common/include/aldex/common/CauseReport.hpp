#pragma once
// Why did the alarm come (BBX-02, BBX-04)? Rules over a dump, no guessing: every signal is compared
// with what the outputs of the PLC should have caused, and the one that left that range first names
// the first suspect.
//
// A fixed range would call the warm-up a fault and would miss a worn heater that the controller
// compensates. So the heater and the gas are checked as a balance: what went in must be what stayed
// plus what went out.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "aldex/common/BlackBoxDump.hpp"

namespace aldex::common {

// What is known about the healthy chamber, measured once when a tool is set up.
struct ChamberFacts {
  double heaterPowerW = 0.0;
  double heatCapacityJPerK = 0.0;
  double heatResistanceKPerW = 0.0;  // to the surroundings
  double ambientC = 0.0;
  int heaterDeadTimeMs = 0;
  double volumeL = 0.0;
  struct Pumping {
    double throttlePct = 0.0;
    double litersPerS = 0.0;
  };
  std::vector<Pumping> pumping;  // 0 to 100 %, linear in between
  double flowErrorSccm = 0.0;    // the most all healthy MFCs together are off
  double valveOpenMs = 0.0;      // the slowest healthy ALD valve
  double valveCloseMs = 0.0;
  // How far power, capacity, resistance, volume and pumping may each be off, as a share. A balance
  // that such an error explains is not a fault.
  double tolerance = 0.0;
};

// A signal outside its range. ms is when it could first be told, which is later than the fault by
// up to the window of the rule.
struct Deviation {
  std::int64_t ms = 0;
  bool fromStart = false;  // the recording never shows it healthy
  std::string signal;      // "PM1 gas balance"
  std::string evidence;    // measured against expected
  // Names as in the fault labels (PLT-06). Several: the signals cannot tell them apart. None: a
  // signal that only follows from others.
  std::vector<std::string> causes;
};

struct Suspect {
  int rank = 0;  // equal for signals of the same scan
  std::string cause;
  std::int64_t ms = 0;
  std::string signal;
};

enum class Stage : std::uint8_t { Signal, Alarm, Interlock, SafeOutput };

struct TimelineEntry {
  std::int64_t ms = 0;
  Stage stage = Stage::Signal;
  std::string text;
};

struct CauseReport {
  std::string alarm;  // code of the alarm that started the dump
  std::int64_t alarmMs = 0;
  std::vector<Suspect> suspects;  // ranks 1 to 3. Empty: unknown
  std::vector<TimelineEntry> timeline;
  std::string command;  // in progress at the alarm, empty: none
  std::uint32_t requestId = 0;
};

// In the order of their time.
[[nodiscard]] std::vector<Deviation> findDeviations(const std::vector<ScanFrame>& frames,
                                                    const ChamberFacts& facts);
[[nodiscard]] CauseReport explain(const BlackBoxDump& dump, const ChamberFacts& facts);

[[nodiscard]] std::string_view toString(Stage stage) noexcept;
// For people. verdict is an extra line, empty: none.
[[nodiscard]] std::string toText(const CauseReport& report, std::string_view verdict = {});
[[nodiscard]] std::string toJson(const CauseReport& report, std::string_view verdict = {});

}  // namespace aldex::common
