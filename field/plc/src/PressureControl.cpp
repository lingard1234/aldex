#include "aldex/plc/PressureControl.hpp"

namespace aldex::plc {

double PressureControl::execute(const In& in) noexcept {
  const bool control = in.setTorr > 0.0;  // NaN fails
  if (wait_ == 0) {
    wait_ = kPeriodScans;
    std::array<PidGainPoint, kGainPoints> gains = in.gains;
    for (PidGainPoint& point : gains) {
      // A wider valve lowers the pressure, so the PID works with negative gains.
      point.gains = {.kp = -point.gains.kp, .ki = -point.gains.ki};
    }
    // Empty registers hold three points at 0 Torr and are refused like any other bad table.
    const bool tableOk = pid_.setGains(gains);
    // While the valve follows a position the PID follows too, so it takes over without a jump. Its
    // setpoint follows the pressure, or going from 0 Torr to the real one would be a step.
    const PidOut pid = pid_.execute({.setpoint = control ? in.setTorr : in.pressureTorr,
                                     .pv = in.pressureTorr,
                                     .manual = !control || !tableOk,
                                     .manualOut = in.positionPct});
    usable_ = tableOk && !pid.fault;
    out_ = pid.out;
  }
  --wait_;
  return control && usable_ ? out_ : in.positionPct;
}

}  // namespace aldex::plc
