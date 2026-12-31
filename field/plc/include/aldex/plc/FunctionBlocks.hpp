#pragma once
// IEC 61131-3 function blocks (PLC-02), written the ST way (PLC-ST-01): inputs in, one execute()
// per scan, outputs out. Time is counted in scans of 1 ms, never read from a clock, so the blocks
// behave the same in simulation time and in real time.

#include <cstdint>

namespace aldex::plc {

struct TimerOut {
  bool q = false;
  std::int32_t etMs = 0;  // elapsed time, stops at the preset
};

// On-delay: Q turns on once IN has been on for PT. The scan where IN turns on is time 0.
class Ton {
public:
  // Throws std::invalid_argument unless ptMs is above 0. The same goes for every preset below.
  explicit Ton(std::int32_t ptMs);
  TimerOut execute(bool in) noexcept;

private:
  std::int32_t ptMs_;
  bool lastIn_ = false;
  TimerOut out_;
};

// Off-delay: Q follows IN on at once and stays on for PT after IN turns off.
class Tof {
public:
  explicit Tof(std::int32_t ptMs);
  TimerOut execute(bool in) noexcept;

private:
  std::int32_t ptMs_;
  bool lastIn_ = false;
  TimerOut out_;
};

// True for the one scan where the input turns on. An input that is on in the very first scan
// counts as an edge.
class RTrig {
public:
  bool execute(bool clk) noexcept;

private:
  bool last_ = false;
};

// True for the one scan where the input turns off. The first scan never is an edge.
class FTrig {
public:
  bool execute(bool clk) noexcept;

private:
  bool last_ = false;
};

struct CounterOut {
  bool q = false;
  std::int32_t cv = 0;
};

// Counts rising edges up. Q is on from PV upwards. Reset wins over an edge in the same scan.
class Ctu {
public:
  explicit Ctu(std::int32_t pv);
  CounterOut execute(bool cu, bool reset) noexcept;

private:
  std::int32_t pv_;
  std::int32_t cv_ = 0;
  RTrig edge_;
};

// Counts rising edges down from PV to 0. Q is on at 0, so it is on until the first load.
class Ctd {
public:
  explicit Ctd(std::int32_t pv);
  CounterOut execute(bool cd, bool load) noexcept;

private:
  std::int32_t pv_;
  std::int32_t cv_ = 0;
  RTrig edge_;
};

}  // namespace aldex::plc
