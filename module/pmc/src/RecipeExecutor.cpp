#include "aldex/pmc/RecipeExecutor.hpp"

#include <cstddef>

namespace aldex::pmc {

void RecipeExecutor::load(const common::StepTable& table) noexcept {
  table_ = table;
  cycleMs_ = 0;
  for (std::size_t i = 0; i < static_cast<std::size_t>(table_.stepCount); ++i) {
    cycleMs_ += table_.steps[i].durationMs;
  }
  restart();
}

StepPosition RecipeExecutor::stepAt(std::int64_t elapsedMs) const noexcept {
  if (cycleMs_ == 0) return {};  // nothing loaded
  StepPosition p{.cyclesDone = static_cast<int>(elapsedMs / cycleMs_)};
  std::int64_t left = elapsedMs % cycleMs_;
  std::size_t i = 0;
  while (left >= table_.steps[i].durationMs) {
    left -= table_.steps[i].durationMs;
    ++i;
  }
  p.step = static_cast<int>(i);
  p.valves = table_.steps[i].valves;
  return p;
}

}  // namespace aldex::pmc
