#include "aldex/plc/Pid.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace aldex::plc {

namespace {

bool usable(std::span<const PidGainPoint> gains) noexcept {
  for (std::size_t i = 0; i < gains.size(); ++i) {
    const auto& [pv, g] = gains[i];
    if (!std::isfinite(pv) || !std::isfinite(g.kp) || !std::isfinite(g.ki) ||
        !std::isfinite(g.kd) || (i > 0 && !(gains[i - 1].pv < pv))) {
      return false;
    }
  }
  return !gains.empty();
}

}  // namespace

Pid::Pid(PidParams params) : p_(std::move(params)) {
  if (!usable(p_.gains) || !std::isfinite(p_.periodS) || p_.periodS <= 0.0 ||
      !std::isfinite(p_.filterS) || p_.filterS < 0.0 || !std::isfinite(p_.outMin) ||
      !std::isfinite(p_.outMax) || p_.outMin >= p_.outMax) {
    throw std::invalid_argument("unusable PID parameters");
  }
}

bool Pid::setGains(std::span<const PidGainPoint> gains) {
  if (!usable(gains)) return false;
  p_.gains.assign(gains.begin(), gains.end());
  return true;
}

PidGains Pid::gainsAt(double pv) const noexcept {
  if (pv <= p_.gains.front().pv) return p_.gains.front().gains;
  for (std::size_t i = 1; i < p_.gains.size(); ++i) {
    const PidGainPoint& a = p_.gains[i - 1];
    const PidGainPoint& b = p_.gains[i];
    if (pv > b.pv) continue;
    const double t = (pv - a.pv) / (b.pv - a.pv);
    return {.kp = std::lerp(a.gains.kp, b.gains.kp, t),
            .ki = std::lerp(a.gains.ki, b.gains.ki, t),
            .kd = std::lerp(a.gains.kd, b.gains.kd, t)};
  }
  return p_.gains.back().gains;
}

PidOut Pid::execute(const PidIn& in) noexcept {
  if (!std::isfinite(in.setpoint) || !std::isfinite(in.pv) || !std::isfinite(in.feedforward) ||
      (in.manual && !std::isfinite(in.manualOut))) {
    reset();
    return {.fault = true};
  }
  const PidGains g = gainsAt(in.pv);
  State next{.hasPv = true,
             .pv = in.pv,
             .error = in.setpoint - in.pv,
             .feedforward = in.feedforward,
             .integral = state_.integral};
  // On the PV and not on the error, so a new setpoint gives no kick.
  const double rate = state_.hasPv ? (in.pv - state_.pv) / p_.periodS : 0.0;
  next.ratePerS =
      state_.ratePerS + (rate - state_.ratePerS) * p_.periodS / (p_.filterS + p_.periodS);

  if (in.manual) {
    next.sum = std::clamp(in.manualOut, p_.outMin, p_.outMax);
    // What the integral would have to hold to give this output by itself.
    next.integral = next.sum - g.kp * next.error + g.kd * next.ratePerS - next.feedforward;
  } else {
    next.sum = state_.sum + g.kp * (next.error - state_.error) -
               g.kd * (next.ratePerS - state_.ratePerS) + (next.feedforward - state_.feedforward);
    // Anti-windup: towards a limit the integral only fills what the other terms leave. Beyond the
    // limit that is nothing, and it may only lead back.
    double step = g.ki * p_.periodS * next.error;
    if (step > 0.0) {
      step = std::min(step, std::max(0.0, p_.outMax - next.sum));
    } else {
      step = std::max(step, std::min(0.0, p_.outMin - next.sum));
    }
    next.sum += step;
    next.integral += step;
  }
  state_ = next;
  return {.out = std::clamp(next.sum, p_.outMin, p_.outMax),
          .error = next.error,
          .integral = next.integral};
}

}  // namespace aldex::plc
