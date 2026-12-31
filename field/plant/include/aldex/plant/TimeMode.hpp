#pragma once
// Time mode, speed and seed of a run (PLT-04).

#include <cstdint>
#include <string>

namespace aldex::plant {

enum class TimeMode : std::uint8_t {
  Virtual,   // fixed steps, plant and PLC take turns: same seed, same result
  Realtime,  // plant and PLC follow the OS clock, to measure jitter (E6)
};

struct TimeSettings {
  TimeMode mode = TimeMode::Virtual;
  int speed = 1;  // how much faster than the wall clock. It never changes a result.
  std::uint64_t seed = 0;
};

struct TimeSetup {
  TimeSettings settings;
  std::string warning;  // empty, or why the requested speed was refused
};

// The settings to run with. Realtime refuses every speed but 1 and warns. A speed other than 1, 10
// or 100 throws std::invalid_argument in both modes.
[[nodiscard]] TimeSetup setUpTime(const TimeSettings& requested);

// The first line of every log, so two logs from different modes are never compared by mistake.
[[nodiscard]] std::string logHeader(const TimeSettings& settings);

}  // namespace aldex::plant
