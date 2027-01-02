#pragma once
// Runs the ALD cycles of a recipe (spec 7). The PLC keeps the time (PLC-04): this class downloads
// the step table, says start and stop, and reads back how many cycles are done.

#include <cstdint>
#include <string>

#include "aldex/common/StepTable.hpp"
#include "aldex/pmc/TagService.hpp"

namespace aldex::pmc {

struct StepPosition {
  int cyclesDone = 0;
  int step = 0;  // index in the table
  std::uint16_t valves = 0;
};

class RecipeExecutor {
public:
  // module is the tag prefix, e.g. "PM1". tags must outlive the executor.
  RecipeExecutor(const std::string& module, TagService& tags);

  // table must come from convertRecipe(). Not while running.
  void load(const common::StepTable& table) noexcept;

  // Downloads the table for this many cycles and starts it. The PLC starts on a rising edge, so
  // stopped() must have been true for at least one scan. If the PLC does not take the writes,
  // failed() is true.
  void start(int cycles);
  // Closes the ALD valves within one scan. Harmless when nothing runs, so it can be repeated to
  // repair a lost write.
  void stop();
  [[nodiscard]] bool started() const noexcept { return started_; }
  // The PLC took the last stop().
  [[nodiscard]] bool stopped() const noexcept { return stopped_; }

  // Both as of the last TagService::poll(), and only of the run started last.
  [[nodiscard]] int cyclesDone() const;
  // The PLC is running the table, and the valves of the step it is in.
  [[nodiscard]] bool running() const;
  [[nodiscard]] std::uint16_t valves() const;
  // The PLC refused the table, or an interlock stopped it.
  [[nodiscard]] bool failed() const;

  // What the recipe wants at a time counted from the start of the first cycle. A step ends exactly
  // at its duration.
  [[nodiscard]] StepPosition stepAt(std::int64_t elapsedMs) const noexcept;

private:
  TagService& tags_;
  std::string tableTag_;
  std::string startTag_;
  std::string abortTag_;
  std::string stateTag_;
  std::string cycleTag_;
  std::string stepTag_;
  common::StepTable table_;
  std::int64_t cycleMs_ = 0;
  bool started_ = false;
  bool stopped_ = false;
  bool writeFailed_ = false;
};

}  // namespace aldex::pmc
