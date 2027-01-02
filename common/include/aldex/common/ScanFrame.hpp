#pragma once
// What the black box keeps of one PLC scan (BBX-01): the process image of PM1, the step the pulse
// table is in, and the numbers that lead back to alarms and commands. This struct is also the file
// format of a dump, so a changed field needs a new kDumpMagic (BlackBoxDump.cpp).

#include <array>
#include <cstdint>
#include <type_traits>

namespace aldex::common {

// Bits of ScanFrame::bits.
inline constexpr std::uint16_t kSensorBreak = 1U << 0U;
inline constexpr std::uint16_t kGateClosed = 1U << 1U;
inline constexpr std::uint16_t kAld1Closed = 1U << 2U;  // limit switches
inline constexpr std::uint16_t kAld2Closed = 1U << 3U;
inline constexpr std::uint16_t kWaferPresent = 1U << 4U;
inline constexpr std::uint16_t kAtmTimeout = 1U << 5U;
inline constexpr std::uint16_t kVtmTimeout = 1U << 6U;
inline constexpr std::uint16_t kHeaterOn = 1U << 7U;  // outputs, after the interlocks
inline constexpr std::uint16_t kGateOut = 1U << 8U;
inline constexpr std::uint16_t kAld1Out = 1U << 9U;
inline constexpr std::uint16_t kAld2Out = 1U << 10U;
inline constexpr std::uint16_t kPurgeAOut = 1U << 11U;
inline constexpr std::uint16_t kPurgeBOut = 1U << 12U;

struct ScanFrame {
  std::int64_t ms = 0;  // scans since the PLC started, so simulation time in ms
  float heaterC = 0.0F;
  float heaterSetC = 0.0F;
  float heaterDuty = 0.0F;  // 0..1, after the interlocks
  float chamberTorr = 0.0F;
  float tmTorr = 0.0F;
  float throttlePct = 0.0F;
  std::array<float, 2> mfcSetSccm{};
  std::uint16_t bits = 0;
  std::int16_t interlockId = 0;  // a hard interlock that blocks an output in this scan, 0: none
  std::int16_t pulseState = 0;   // plc::PulseState
  std::int16_t pulseCycle = 0;
  std::int16_t pulseStep = 0;
  std::int16_t alarm = 0;            // number of the last alarm, see AlarmNote
  std::int16_t chamberCommand = 0;   // number of the last command PM1 took, see CommandNote
  std::int16_t transferCommand = 0;  // the same for the TMC

  [[nodiscard]] constexpr bool has(std::uint16_t bit) const noexcept { return (bits & bit) != 0; }
};
static_assert(std::is_trivially_copyable_v<ScanFrame>);
static_assert(sizeof(ScanFrame) == 56, "no padding: the bytes go into the file as they are");

}  // namespace aldex::common
