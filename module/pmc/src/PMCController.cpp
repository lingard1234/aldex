#include "aldex/pmc/PMCController.hpp"

#include <utility>

namespace aldex::pmc {

PMCController::PMCController(std::string module, TagService& tags)
    : module_(std::move(module)),
      tags_(tags),
      heaterPv_(module_ + ".Heater.TempPV"),
      heaterSv_(module_ + ".Heater.TempSV"),
      pressure_(module_ + ".Chamber.Pressure"),
      gateClosed_(module_ + ".Gate.Closed") {}

void PMCController::tick(int dtMs) {
  ctx_.heaterC = tags_.value(heaterPv_);
  ctx_.chamberTorr = tags_.value(pressure_);
  ctx_.gateOpen = tags_.value(gateClosed_) == 0.0;
  // waferInside stays false until the TMC places wafers (W5), so RUN is rejected with NO_WAFER.
  // cyclesDone comes from RecipeExecutor (W2), the FDC fields from FdcMonitor (W4).

  // The returned alarm goes to AlarmManager (W4).
  machine_.onTickMs(dtMs, ctx_);

  // Rewritten every tick, so a lost write is repaired 10 ms later.
  (void)tags_.write(heaterSv_, ctx_.heaterSetC);
}

PmSnapshot PMCController::snapshot() const {
  return {.module = module_,
          .state = machine_.state(),
          .heaterC = ctx_.heaterC,
          .chamberTorr = ctx_.chamberTorr};
}

}  // namespace aldex::pmc
