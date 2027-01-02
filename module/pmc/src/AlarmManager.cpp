#include "aldex/pmc/AlarmManager.hpp"

#include <utility>

namespace aldex::pmc {

AlarmManager::AlarmManager(CauseGone causeGone) : causeGone_(std::move(causeGone)) {}
std::uint32_t AlarmManager::raise(Alarm code, std::string_view module, std::int64_t nowMs,
                                  const AlarmDetail& detail) {
  // Always a new record that stays as it is.
  records_.push_back({.id = ++lastId_,
                      .code = code,
                      .module = std::string(module),
                      .detail = detail,
                      .raisedAtMs = nowMs});
  return lastId_;
}
AlarmReply AlarmManager::ack(std::uint32_t /*id*/, std::string_view /*user*/,
                             std::int64_t /*nowMs*/) {
  return AlarmReply::Ok;
}
AlarmReply AlarmManager::clear(std::uint32_t /*id*/, std::string_view /*user*/,
                               std::int64_t /*nowMs*/) {
  return AlarmReply::Ok;
}
void AlarmManager::newJob(std::int64_t /*nowMs*/) {}
bool AlarmManager::anyActive() const noexcept { return false; }
Severity severityOf(Alarm /*code*/) noexcept { return Severity::Info; }
std::string alarmText(const AlarmRecord& /*record*/) { return {}; }

}  // namespace aldex::pmc
