#include "aldex/pmc/RecipeExecutor.hpp"

#include <cstddef>

#include "aldex/common/StepTableWords.hpp"

namespace aldex::pmc {
namespace {

// Values of PMn.Pulse.State, see io_map.csv.
constexpr double kPlcRunning = 1.0;
constexpr double kPlcAborted = 3.0;
constexpr double kPlcRejected = 4.0;

}  // namespace

RecipeExecutor::RecipeExecutor(const std::string& module, TagService& tags)
    : tags_(tags),
      tableTag_(module + ".Pulse.Table"),
      startTag_(module + ".Pulse.Start"),
      abortTag_(module + ".Pulse.Abort"),
      stateTag_(module + ".Pulse.State"),
      cycleTag_(module + ".Pulse.Cycle"),
      stepTag_(module + ".Pulse.Step") {}

void RecipeExecutor::load(const common::StepTable& table) noexcept {
  table_ = table;
  cycleMs_ = 0;
  for (std::size_t i = 0; i < static_cast<std::size_t>(table_.stepCount); ++i) {
    cycleMs_ += table_.steps[i].durationMs;
  }
}

void RecipeExecutor::start(int cycles) {
  common::StepTable table = table_;
  table.cycles = cycles;
  table.checksum = common::stepTableChecksum(table);
  started_ = true;
  stopped_ = false;
  // If the next poll fails, the result of the last run must not pass for this one.
  tags_.forget(stateTag_);
  tags_.forget(cycleTag_);
  // Start goes last: the PLC reads the table when it sees the edge.
  writeFailed_ = !tags_.writeWords(tableTag_, common::toWords(table)) ||
                 !tags_.write(abortTag_, 0.0) || !tags_.write(startTag_, 1.0);
}

void RecipeExecutor::stop() {
  started_ = false;
  // Try both even if the first is lost.
  const bool aborted = tags_.write(abortTag_, 1.0);
  const bool startLow = tags_.write(startTag_, 0.0);
  stopped_ = aborted && startLow;
}

int RecipeExecutor::cyclesDone() const {
  // Before the start the register still holds the count of the last wafer.
  return started_ && !writeFailed_ ? static_cast<int>(tags_.value(cycleTag_)) : 0;
}

bool RecipeExecutor::running() const {
  return started_ && !writeFailed_ && tags_.value(stateTag_) == kPlcRunning;
}

std::uint16_t RecipeExecutor::valves() const {
  if (!running()) return 0;
  const auto step = static_cast<int>(tags_.value(stepTag_));
  if (step < 0 || step >= table_.stepCount) return 0;
  return table_.steps[static_cast<std::size_t>(step)].valves;
}

bool RecipeExecutor::failed() const {
  if (!started_) return false;
  const double state = tags_.value(stateTag_);
  return writeFailed_ || state == kPlcAborted || state == kPlcRejected;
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
