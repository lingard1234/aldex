#pragma once
// Black box of the PLC (BBX-01): the last seconds of every scan, and a cut around an alarm.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "aldex/common/BlackBox.hpp"
#include "aldex/common/ScanFrame.hpp"

namespace aldex::plc {

class BlackBoxRecorder {
public:
  static constexpr std::size_t kBefore = 10'000;  // ADR-003: 10 s before the alarm, 2 s after it
  static constexpr std::size_t kAfter = 2'000;
  static constexpr std::size_t kDumpFrames = kBefore + kAfter;
  // How many scans the PC may be late before the oldest frames of a finished cut are overwritten.
  static constexpr std::size_t kSlack = 1'000;

  // Every scan, no allocation. A new alarm number starts a cut. Alarms until the cut is finished
  // belong to it.
  void push(const common::ScanFrame& frame) noexcept;

  // A finished cut that nobody has taken: its alarm.
  [[nodiscard]] std::optional<std::int16_t> ready() const noexcept;
  // Copies the cut to the front of out, which must hold kDumpFrames, and returns its length.
  // Shorter soon after the start, or if it was taken late.
  std::size_t take(std::span<common::ScanFrame> out) noexcept;

  // The run ends: do not wait for the rest of a cut that has begun.
  void finish() noexcept;

private:
  struct Cut {
    std::int16_t alarm = 0;
    std::size_t after = 0;  // frames since the alarm, its own included
    std::size_t late = 0;   // frames since the cut was finished
  };

  common::BlackBox<common::ScanFrame, kDumpFrames + kSlack> ring_;
  std::int16_t lastAlarm_ = 0;
  std::optional<Cut> running_;
  std::optional<Cut> ready_;
};

}  // namespace aldex::plc
