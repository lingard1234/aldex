#pragma once
// Heater temperature loop: the PID of PLC-05 every 100 ms, plus the duty that holds the setpoint
// as feedforward. Without the feedforward the integral would have to build up that duty after the
// warm-up, 20 s longer until the last degree (docs/experiments/E8.md).

#include "aldex/plc/Pid.hpp"

namespace aldex::plc {

class HeaterControl {
public:
  static constexpr int kPeriodScans = 100;  // temperature_loop in config/timing-profile.yaml

  // Tuned by hand on the nominal heater. With a dead time of 2 s it starts to swing at a kp of
  // about 0.23 per C, so this leaves a margin of 2 for chambers that differ.
  static constexpr PidGains kGains{.kp = 0.1, .ki = 0.005, .kd = 0.1};
  static constexpr double kFilterS = 1.0;  // the sensor noise is 0.1 C
  // 1 / (2000 W x 0.2 K/W), the heater of pm_v1.yaml
  static constexpr double kHoldDutyPerC = 0.0025;
  static constexpr double kRoomC = 25.0;

  // Every scan. Returns the duty, 0..1, and works out a new one every 100 ms.
  // cutOff: an interlock holds the heater off. The PID then starts anew once it is released.
  // A broken sensor reads NaN and gives 0, but up to 100 ms late: the interlock is what turns the
  // heater off at once.
  double execute(double setC, double readingC, bool cutOff = false) noexcept {
    if (cutOff) {
      pid_.reset();
      duty_ = 0.0;
    }
    if (wait_ == 0) {
      wait_ = kPeriodScans;
      if (!cutOff) {
        duty_ = pid_.execute({.setpoint = setC,
                              .pv = readingC,
                              .feedforward = (setC - kRoomC) * kHoldDutyPerC})
                    .out;
      }
    }
    --wait_;
    return duty_;
  }

private:
  Pid pid_{{.gains = {{.pv = 0.0, .gains = kGains}},
            .periodS = kPeriodScans / 1000.0,
            .filterS = kFilterS}};
  int wait_ = 0;  // scans until the next calculation
  double duty_ = 0.0;
};

}  // namespace aldex::plc
