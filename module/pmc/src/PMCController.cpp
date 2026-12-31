#include "aldex/pmc/PMCController.hpp"

#include <stdexcept>
#include <utility>

namespace aldex::pmc {

PMCController::PMCController(std::string module, TagService& tags)
    : module_(std::move(module)),
      tags_(tags),
      heaterPv_(module_ + ".Heater.TempPV"),
      heaterSv_(module_ + ".Heater.TempSV"),
      pressure_(module_ + ".Chamber.Pressure"),
      gateClosed_(module_ + ".Gate.Closed") {
  // Retrying every tick would never help, so refuse to start.
  if (!tags_.fits(heaterSv_, ctx_.heaterSetC)) {
    throw std::invalid_argument(heaterSv_ + " cannot hold the setpoint: check its scale");
  }
  executor_.load(convertRecipe({}).recipe.table);
}

bool PMCController::loadRecipe(const ConvertedRecipe& recipe) {
  if (machine_.state() != PMState::Idle && machine_.state() != PMState::Disabled) return false;
  if (recipe.table.stepCount < 1) return false;  // ALD would never end
  machine_.setParams(recipe.params);
  executor_.load(recipe.table);
  return true;
}

void PMCController::tick(int dtMs) {
  ctx_.heaterC = tags_.value(heaterPv_);
  ctx_.chamberTorr = tags_.value(pressure_);
  ctx_.gateOpen = tags_.value(gateClosed_) == 0.0;
  // waferInside stays false until the TMC places wafers (W5), so RUN is rejected with NO_WAFER.
  // The FDC fields come from FdcMonitor (W4).
  if (machine_.outputs().runAldCycles) executor_.tick(dtMs);
  ctx_.cyclesDone = executor_.position().cyclesDone;
  const PMState before = machine_.state();

  // The returned alarm goes to AlarmManager (W4).
  machine_.onTickMs(dtMs, ctx_);
  // ALD, SEASON and MONITOR each count their own cycles, and MONITOR follows SEASON directly.
  if (machine_.state() != before) executor_.restart();

  // Rewritten every tick, so a lost write is repaired 10 ms later.
  (void)tags_.write(heaterSv_, ctx_.heaterSetC);
}

PmSnapshot PMCController::snapshot() const {
  return {.module = module_,
          .state = machine_.state(),
          .heaterC = ctx_.heaterC,
          .chamberTorr = ctx_.chamberTorr,
          .result = machine_.waferResult(),
          .waferCycles = machine_.waferCycles()};
}

}  // namespace aldex::pmc
