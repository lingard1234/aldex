#pragma once
// Chamber pressure loop: the PID of PLC-05 every 10 ms on the throttle valve, with gains that
// depend on the pressure (PMC-04). Around 0.3 Torr the same valve movement changes the pressure
// 20 times less than around 3 Torr, so no single gain fits both (docs/experiments/E9.md).

#include <array>
#include <cstddef>
#include <span>

#include "aldex/plc/Pid.hpp"

namespace aldex::plc {

class PressureControl {
public:
  static constexpr int kPeriodScans = 10;  // pressure_loop in config/timing-profile.yaml
  static constexpr std::size_t kGainPoints = 3;

  struct In {
    double setTorr = 0.0;  // 0: the valve goes to positionPct instead
    double pressureTorr = 0.0;
    double positionPct = 0.0;
    // From the PC, by rising pressure. kp in % of opening per Torr, ki per second, kd unused.
    std::array<PidGainPoint, kGainPoints> gains{};
  };

  // Every scan. Returns the command for the valve, 0..100 %. Without a usable gain table or
  // pressure reading it is positionPct: 0 % would shut the pump off.
  double execute(const In& in) noexcept;

private:
  Pid pid_{{.gains = {{.pv = 0.0}, {.pv = 1.0}, {.pv = 2.0}},  // replaced before use
            .periodS = kPeriodScans / 1000.0,
            .outMax = 100.0}};
  int wait_ = 0;  // scans until the next calculation
  bool usable_ = false;
  double out_ = 0.0;
};

}  // namespace aldex::plc
