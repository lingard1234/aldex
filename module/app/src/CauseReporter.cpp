#include "aldex/app/CauseReporter.hpp"

#include <chrono>
#include <exception>
#include <format>
#include <utility>

#include "aldex/plc/CauseGrade.hpp"

namespace aldex::app {

CauseReporter::CauseReporter(const std::filesystem::path& folder, common::ChamberFacts facts,
                             std::vector<plant::FaultLabel> labels)
    : store_(folder), facts_(std::move(facts)), labels_(std::move(labels)) {}

void CauseReporter::start(common::BlackBoxDump dump) {
  if (running_.valid()) {
    const std::string line = running_.get();
    line_ = line_ ? *line_ + "\n" + line : line;
  }
  running_ = std::async(std::launch::async, [this, dump = std::move(dump)] { return work(dump); });
}

std::optional<std::string> CauseReporter::finished(bool wait) {
  std::optional<std::string> line = std::exchange(line_, std::nullopt);
  if (!running_.valid()) return line;
  if (!wait && running_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return line;
  const std::string last = running_.get();
  return line ? *line + "\n" + last : last;
}

std::string CauseReporter::work(const common::BlackBoxDump& dump) {
  try {
    const common::CauseReport report = common::explain(dump, facts_);
    std::string verdict;
    if (!labels_.empty()) verdict = toString(plc::grade(report, labels_));
    const std::filesystem::path base =
        store_.save(dump, common::toText(report, verdict), common::toJson(report, verdict));
    std::string causes;
    for (const common::Suspect& s : report.suspects) {
      if (s.rank == 1) causes += (causes.empty() ? "" : " or ") + s.cause;
    }
    return std::format("CAUSE {}: {} | report: {}.txt", report.alarm,
                       causes.empty() ? "unknown" : causes, base.string());
  } catch (const std::exception& e) {
    return std::format("CAUSE no report: {}", e.what());
  }
}

}  // namespace aldex::app
