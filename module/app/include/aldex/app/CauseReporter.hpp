#pragma once
// Turns a dump into a cause report and both into files, in a thread of its own: the control loop
// must not wait for a disk (BBX-01).

#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <vector>

#include "aldex/common/BlackBoxDump.hpp"
#include "aldex/common/CauseReport.hpp"
#include "aldex/plant/FaultInjector.hpp"

namespace aldex::app {

class CauseReporter {
public:
  // labels: the injected faults of this run, to grade every report. Empty: no grade.
  CauseReporter(const std::filesystem::path& folder, common::ChamberFacts facts,
                std::vector<plant::FaultLabel> labels);

  // Waits for the dump before, if that one is still being written.
  void start(common::BlackBoxDump dump);
  // One line for the log when a report is done: the first suspects and the file, or why it could
  // not be written. wait: until it is done.
  [[nodiscard]] std::optional<std::string> finished(bool wait = false);

private:
  [[nodiscard]] std::string work(const common::BlackBoxDump& dump);

  common::DumpStore store_;
  common::ChamberFacts facts_;
  std::vector<plant::FaultLabel> labels_;
  std::optional<std::string> line_;   // of a report that start() had to wait for
  std::future<std::string> running_;  // last: its thread uses the members above
};

}  // namespace aldex::app
