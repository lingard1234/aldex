#pragma once
// Heater control until the PID (PLC-05): the baseline "v0" of the control design, plain P.
// P alone would settle about 13 C below 300 C, because without an error it asks for no power. So
// the duty that holds the setpoint is added as a fixed offset, as in prototype/mmi-v6.html (0.69).
// It fits a healthy heater only: a worn one settles below the setpoint, and only a PID gets it
// back.

#include <algorithm>

namespace aldex::plc {

class HeaterControl {
public:
  static constexpr int kPeriodScans = 100;  // temperature_loop in config/timing-profile.yaml

  static constexpr double kGainPerC = 0.05;  // prototype. A dead time of 2 s allows up to 0.23.
  // 1 / (2000 W x 0.2 K/W), the heater of pm_v1.yaml
  static constexpr double kHoldDutyPerC = 0.0025;
  static constexpr double kRoomC = 25.0;

  // Every scan. Returns the duty, 0..1, and works out a new one every 100 ms.
  // A broken sensor reads NaN and gives 0, but up to 100 ms late: the interlock is what turns the
  // heater off at once.
  double execute(double setC, double readingC) noexcept {
    if (wait_ == 0) {
      wait_ = kPeriodScans;
      const double duty = (setC - kRoomC) * kHoldDutyPerC + (setC - readingC) * kGainPerC;
      duty_ = duty > 0.0 ? std::min(duty, 1.0) : 0.0;  // NaN fails the comparison
    }
    --wait_;
    return duty_;
  }

private:
  int wait_ = 0;  // scans until the next calculation
  double duty_ = 0.0;
};

}  // namespace aldex::plc
