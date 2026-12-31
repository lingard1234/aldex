#pragma once
// ALD pulse table (PLC-04). The PC downloads the whole cycle once and says start; from then on the
// PLC keeps the time, one step at a time, on its own 1 ms scans.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "aldex/common/BlackBox.hpp"
#include "aldex/common/StepTable.hpp"
#include "aldex/common/StepTableWords.hpp"
#include "aldex/plc/FunctionBlocks.hpp"

namespace aldex::plc {

enum class PulseState : std::uint8_t {
  Idle,  // nothing has run yet, all valves closed
  Running,
  Done,      // every cycle ran
  Aborted,   // stopped by the PC or by an interlock
  Rejected,  // the table was not accepted, nothing ran
};

enum class PulseAlarm : std::uint8_t { None = 0, Checksum = 1, BadTable = 2, Interlock = 3 };

// How long before the wanted moment a valve gets its command (E6 v4). 0 = not calibrated.
struct ValveLead {
  std::int32_t openMs = 0;
  std::int32_t closeMs = 0;
};

// One opening of an ALD valve. Times are scan numbers, so milliseconds since the PLC started.
struct PulseRecord {
  static constexpr std::int64_t kNever = -1;

  int valve = 0;           // 0 = ALD1, 1 = ALD2
  std::int32_t cycle = 0;  // from 1
  std::int64_t tableAt = kNever;
  std::int64_t onAt = kNever;  // output on; kNever if an interlock blocked it from the start
  std::int64_t offAt = kNever;
  std::int64_t openedAt = kNever;  // limit switch
  std::int64_t closedAt = kNever;
  std::int32_t targetMs = 0;
  std::int32_t widthErrorMs = 0;  // measured at the switch, minus the target. See hasWidth.
  bool hasWidth = false;          // false if the valve never closed again
  int interlockId = 0;            // the rule that cut this pulse
};

class PulseSequencer {
public:
  static constexpr std::size_t kAldValves = 2;
  static constexpr std::int32_t kMaxLeadMs = 100;
  static constexpr std::size_t kMaxRecords = 256;

  struct In {
    bool start = false;  // starts on the rising edge
    bool abort = false;  // level: no start while it is on
    std::span<const std::uint16_t, common::kStepTableWords> table;
    std::array<ValveLead, kAldValves> leads{};
    std::array<bool, kAldValves> closed{};  // limit switches
  };

  // Once per scan: first execute(), then the interlocks on what it asks for, then confirm().
  // Returns the valve bits (common::kValve...) this scan should open.
  [[nodiscard]] std::uint16_t execute(const In& in) noexcept;

  // blockedBy: the interlock ID for each ALD valve, 0 if it was let through. Returns the bits to
  // write. A block ends the run, and the safe state goes out in this same scan.
  [[nodiscard]] std::uint16_t confirm(const std::array<int, kAldValves>& blockedBy) noexcept;

  [[nodiscard]] PulseState state() const noexcept { return state_; }
  [[nodiscard]] PulseAlarm alarm() const noexcept { return alarm_; }  // of the last start
  [[nodiscard]] std::int32_t cyclesDone() const noexcept { return cycle_; }
  [[nodiscard]] std::int32_t step() const noexcept { return step_; }
  // The last kMaxRecords finished pulses. Do not call it inside a scan, it allocates.
  [[nodiscard]] std::vector<PulseRecord> pulses() const { return records_.snapshot(); }

private:
  struct Position {
    std::int32_t cycle = 0;
    std::int32_t step = 0;
    std::int32_t elapsedMs = 0;
  };

  void start(const In& in) noexcept;
  [[nodiscard]] PulseAlarm check(const std::array<ValveLead, kAldValves>& leads) const noexcept;
  [[nodiscard]] Position ahead(std::int32_t ms) const noexcept;
  [[nodiscard]] bool planned(std::uint16_t valve, const Position& at) const noexcept;
  [[nodiscard]] std::uint16_t request() const noexcept;
  [[nodiscard]] std::int32_t targetMs(std::uint16_t valve, Position at) const noexcept;
  void advance() noexcept;
  void watchSwitches(const std::array<bool, kAldValves>& closed) noexcept;
  void record(std::size_t valve, bool on, int blockedBy) noexcept;
  void finish(std::optional<PulseRecord>& open) noexcept;

  RTrig startEdge_;
  common::StepTable table_;
  std::array<ValveLead, kAldValves> leads_{};
  PulseState state_ = PulseState::Idle;
  PulseAlarm alarm_ = PulseAlarm::None;
  // Progress. elapsedMs_ is negative while the first commands are being sent ahead of time.
  std::int32_t cycle_ = 0;
  std::int32_t step_ = 0;
  std::int32_t elapsedMs_ = 0;

  std::uint16_t requested_ = 0;
  std::int64_t scan_ = -1;
  std::int64_t tableAt_ = PulseRecord::kNever;
  std::array<bool, kAldValves> on_{};
  std::array<std::optional<PulseRecord>, kAldValves> open_{};  // pulses still being measured
  common::BlackBox<PulseRecord, kMaxRecords> records_;
};

}  // namespace aldex::plc
