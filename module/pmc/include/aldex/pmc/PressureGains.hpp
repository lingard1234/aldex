#pragma once
// Gains of the throttle valve loop by chamber pressure: low, process, high (PMC-04). The PMC sends
// them to the PLC, whose PID interpolates.

#include <array>

namespace aldex::pmc {

struct PressureGain {
  double torr = 0.0;
  double kp = 0.0;  // % of opening per Torr
  double ki = 0.0;  // % per Torr and second
};

// Found by a search on the chamber model of pm_v1.yaml for the shortest settling time with at most
// 3 % overshoot, then rounded (docs/experiments/E9.md).
inline constexpr std::array<PressureGain, 3> kPressureGains{{
    {.torr = 0.3, .kp = 5.0, .ki = 230.0},
    {.torr = 1.0, .kp = 25.0, .ki = 350.0},
    {.torr = 3.0, .kp = 23.0, .ki = 21.0},
}};

}  // namespace aldex::pmc
