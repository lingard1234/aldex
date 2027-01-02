#pragma once
// PID function block (PLC-05), incremental form: each call adds the change of every term to the
// output of the last one. So manual to auto starts from the manual output, and a new gain changes
// only what comes next: neither makes the output jump.
// The sum is kept without the limits. Cutting it off would lose the proportional part that the
// error gives back later, and the output would leave its limit too early.

#include <span>
#include <vector>

namespace aldex::plc {

struct PidGains {
  double kp = 0.0;  // output per unit of error. Negative where more output lowers the PV.
  double ki = 0.0;  // per second
  double kd = 0.0;  // seconds
};

struct PidGainPoint {
  double pv = 0.0;
  PidGains gains{};
};

struct PidParams {
  // By rising PV: linear in between, constant outside. One point means fixed gains.
  std::vector<PidGainPoint> gains;
  double periodS = 0.0;  // time between two calls
  double filterS = 0.0;  // time constant of the derivative filter, 0: none
  double outMin = 0.0;
  double outMax = 1.0;
};

struct PidIn {
  double setpoint = 0.0;
  double pv = 0.0;
  double feedforward = 0.0;  // added to the output
  bool manual = false;
  double manualOut = 0.0;
};

struct PidOut {
  double out = 0.0;
  double error = 0.0;
  double integral = 0.0;  // the part of the output that the integral holds
  bool fault = false;     // an input is NaN: the output is 0
};

class Pid {
public:
  // Throws std::invalid_argument for params that cannot work.
  explicit Pid(PidParams params);

  PidOut execute(const PidIn& in) noexcept;
  // From the next call on. The output does not jump. False and no change if they cannot work.
  // Does not allocate for as many points as before or fewer.
  [[nodiscard]] bool setGains(std::span<const PidGainPoint> gains);
  // Forgets everything, as after power on. For when something else holds the output off: the
  // integral must not grow meanwhile.
  void reset() noexcept { state_ = {}; }

private:
  [[nodiscard]] PidGains gainsAt(double pv) const noexcept;

  struct State {
    bool hasPv = false;
    double pv = 0.0;
    double ratePerS = 0.0;  // of the PV, filtered
    double error = 0.0;
    double feedforward = 0.0;
    double sum = 0.0;  // the output before its limits
    double integral = 0.0;
  };

  PidParams p_;
  State state_;
};

}  // namespace aldex::plc
