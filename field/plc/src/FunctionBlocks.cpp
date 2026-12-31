#include "aldex/plc/FunctionBlocks.hpp"

#include <limits>
#include <stdexcept>
#include <string>

namespace aldex::plc {
namespace {

std::int32_t positive(std::int32_t preset, const char* name) {
  if (preset <= 0) throw std::invalid_argument(std::string(name) + " preset must be above 0");
  return preset;
}

}  // namespace

Ton::Ton(std::int32_t ptMs) : ptMs_(positive(ptMs, "TON")) {}

TimerOut Ton::execute(bool in) noexcept {
  if (!in || !lastIn_) {
    out_.etMs = 0;
  } else if (out_.etMs < ptMs_) {
    ++out_.etMs;
  }
  lastIn_ = in;
  out_.q = out_.etMs >= ptMs_;
  return out_;
}

Tof::Tof(std::int32_t ptMs) : ptMs_(positive(ptMs, "TOF")) {}

TimerOut Tof::execute(bool in) noexcept {
  if (in) {
    out_ = {.q = true, .etMs = 0};
  } else if (out_.q && !lastIn_) {
    ++out_.etMs;
    out_.q = out_.etMs < ptMs_;
  }
  lastIn_ = in;
  return out_;
}

bool RTrig::execute(bool clk) noexcept {
  const bool q = clk && !last_;
  last_ = clk;
  return q;
}

bool FTrig::execute(bool clk) noexcept {
  const bool q = !clk && last_;
  last_ = clk;
  return q;
}

Ctu::Ctu(std::int32_t pv) : pv_(positive(pv, "CTU")) {}

CounterOut Ctu::execute(bool cu, bool reset) noexcept {
  const bool edge = edge_.execute(cu);  // before the branch: an edge during a reset is used up
  if (reset) {
    cv_ = 0;
  } else if (edge && cv_ < std::numeric_limits<std::int32_t>::max()) {
    ++cv_;
  }
  return {.q = cv_ >= pv_, .cv = cv_};
}

Ctd::Ctd(std::int32_t pv) : pv_(positive(pv, "CTD")) {}

CounterOut Ctd::execute(bool cd, bool load) noexcept {
  const bool edge = edge_.execute(cd);
  if (load) {
    cv_ = pv_;
  } else if (edge && cv_ > 0) {
    --cv_;
  }
  return {.q = cv_ <= 0, .cv = cv_};
}

}  // namespace aldex::plc
