#include "aldex/pmc/AlarmManager.hpp"

#include <algorithm>
#include <format>
#include <limits>
#include <utility>

namespace aldex::pmc {
namespace {

constexpr std::string_view kClosedByNewJob = "JOB-NEW";

bool isActive(const AlarmRecord& r) noexcept {
  return r.state == AlarmState::Active || r.state == AlarmState::Acked;
}

std::string_view valveName(AldSource source) noexcept {
  switch (source) {
    case AldSource::None: return "ALD";
    case AldSource::Ald1: return "ALD1 TMA";
    case AldSource::Ald2: return "ALD2 H2O";
  }
  return "?";
}

std::string causeText(const AlarmRecord& r) {
  const AlarmDetail& d = r.detail;
  switch (r.code) {
    case Alarm::None: return "";
    case Alarm::HeaterDeviation:
      return std::format("heater fault: {:.1f} C, below {:.1f} C", d.value, d.limit);
    case Alarm::PreHeatTimeout:
      return std::format("pre-heat timeout: {:.1f} C off the setpoint, allowed {:.1f} C", d.value,
                         d.limit);
    case Alarm::MissingPulse:
    case Alarm::MissingPulseOnce:
      return std::format("{} pulse missing{}, cycle {}: dP {:.3f} Torr, needs {:.3f} Torr",
                         valveName(d.source), r.code == Alarm::MissingPulse ? " again" : "",
                         d.cycle, d.value, d.limit);
    case Alarm::PulseDeviation:
      return std::format("{} pulse off, cycle {}: dP {:+.1f} % from the golden, allowed {:.0f} %",
                         valveName(d.source), d.cycle, d.value, d.limit);
    case Alarm::PumpDownTimeout:
      return std::format("pump-down timeout: {:.3f} Torr, needs {:.3f} Torr (leak suspected)",
                         d.value, d.limit);
    case Alarm::GateInhibit:
      return std::format("chamber above the transfer module: {:.3f} Torr, TM {:.3f} Torr", d.value,
                         d.limit);
    case Alarm::LeakCheckFail:
      return std::format("leak check failed: {:.1f} mTorr/min, limit {:.1f}", d.value, d.limit);
    case Alarm::MonitorWaferFail:
      return std::format("monitor wafer failed: thickness {:+.1f} %, limit {:.1f} %, or particles",
                         d.value, d.limit);
    case Alarm::CleanRequired: return "wall deposit at its limit, clean required";
    case Alarm::UnloadWaitTooLong: return "processed wafer waits for unload";
    case Alarm::PulsesStopped:
      return std::format("PLC stopped the pulses after {} cycles", d.cycle);
    case Alarm::TvLockHigh:
      return std::format("throttle valve locked at {:.1f} %, UCL {:.1f} %", d.value, d.limit);
    case Alarm::TvLockTrend:
      return std::format("throttle valve lock rose {:.0f} wafers in a row to {:.1f} %", d.limit,
                         d.value);
  }
  return "?";
}

}  // namespace

AlarmManager::AlarmManager(CauseGone causeGone) : causeGone_(std::move(causeGone)) {
  records_.reserve(kMaxRecords);
}

std::uint32_t AlarmManager::raise(Alarm code, std::string_view module, std::int64_t nowMs,
                                  const AlarmDetail& detail) {
  for (AlarmRecord& r : records_) {
    if (r.code != code || r.module != module || !isActive(r)) continue;
    ++r.count;
    r.lastAtMs = nowMs;
    r.revision = ++revision_;
    return r.id;
  }
  if (records_.size() == kMaxRecords) {
    // The one that changed longest ago: a record that was cleared just now may not have been read
    // by the CTC yet, which would show it as active for ever.
    const auto oldest = std::ranges::min_element(records_, {}, [](const AlarmRecord& r) {
      return isActive(r) ? std::numeric_limits<std::uint64_t>::max() : r.revision;
    });
    // One active record per code and module at most, so there is always another.
    if (!isActive(*oldest)) records_.erase(oldest);
  }
  const Severity severity = severityOf(code);
  records_.push_back(
      {.id = ++lastId_,
       .code = code,
       .severity = severity,
       .state = severity == Severity::Alarm ? AlarmState::Active : AlarmState::Recorded,
       .module = std::string(module),
       .detail = detail,
       .raisedAtMs = nowMs,
       .lastAtMs = nowMs,
       .revision = ++revision_});
  return lastId_;
}

AlarmReply AlarmManager::ack(std::uint32_t id, std::string_view user, std::int64_t nowMs) {
  AlarmRecord* r = find(id);
  if (r == nullptr) return AlarmReply::UnknownAlarm;
  if (r->state != AlarmState::Active) return AlarmReply::NotActive;
  r->state = AlarmState::Acked;
  r->ackedAtMs = nowMs;
  r->ackedBy = user;
  r->revision = ++revision_;
  return AlarmReply::Ok;
}

AlarmReply AlarmManager::clear(std::uint32_t id, std::string_view user, std::int64_t nowMs) {
  AlarmRecord* r = find(id);
  if (r == nullptr) return AlarmReply::UnknownAlarm;
  if (r->state == AlarmState::Active) return AlarmReply::NotAcked;
  if (r->state != AlarmState::Acked) return AlarmReply::NotActive;
  if (!causeGone_(*r)) return AlarmReply::CauseRemains;
  r->state = AlarmState::Cleared;
  r->clearedAtMs = nowMs;
  r->clearedBy = user;
  r->revision = ++revision_;
  return AlarmReply::Ok;
}

void AlarmManager::newJob(std::int64_t nowMs) {
  for (AlarmRecord& r : records_) {
    if (!isActive(r)) continue;
    r.state = AlarmState::Cleared;
    r.clearedAtMs = nowMs;
    r.clearedBy = kClosedByNewJob;
    r.revision = ++revision_;
  }
}

bool AlarmManager::anyActive() const noexcept { return std::ranges::any_of(records_, isActive); }

AlarmRecord* AlarmManager::find(std::uint32_t id) noexcept {
  const auto it = std::ranges::find(records_, id, &AlarmRecord::id);
  return it == records_.end() ? nullptr : &*it;
}

Severity severityOf(Alarm code) noexcept {
  switch (code) {
    case Alarm::HeaterDeviation:
    case Alarm::PreHeatTimeout:
    case Alarm::MissingPulse:
    case Alarm::PumpDownTimeout:
    case Alarm::GateInhibit:
    case Alarm::LeakCheckFail:
    case Alarm::MonitorWaferFail:
    case Alarm::PulsesStopped: return Severity::Alarm;
    case Alarm::CleanRequired:
    case Alarm::UnloadWaitTooLong:
    case Alarm::MissingPulseOnce:
    case Alarm::PulseDeviation:
    case Alarm::TvLockHigh:
    case Alarm::TvLockTrend: return Severity::Warning;
    case Alarm::None: break;
  }
  return Severity::Info;
}

std::string_view actionOf(Alarm code) noexcept {
  switch (code) {
    case Alarm::None: return "";
    case Alarm::HeaterDeviation:
    case Alarm::MissingPulse:
    case Alarm::PulsesStopped: return "ABORT, POST, PUMP, DISABLE";
    case Alarm::PreHeatTimeout: return "ABORT, NOT PROCESSED";
    case Alarm::PumpDownTimeout: return "HOLD, GATE INHIBIT";
    case Alarm::GateInhibit: return "DISABLE";
    case Alarm::LeakCheckFail: return "LKHOLD";
    case Alarm::MonitorWaferFail: return "RETURN TO PRODUCTION BLOCKED";
    case Alarm::CleanRequired: return "DISABLE AFTER UNLOAD";
    case Alarm::MissingPulseOnce: return "COUNT";
    case Alarm::UnloadWaitTooLong:
    case Alarm::PulseDeviation: return "RECORD";
    case Alarm::TvLockHigh:
    case Alarm::TvLockTrend: return "RECORD, CHECK PUMP AND TRAP";
  }
  return "?";
}

std::string alarmText(const AlarmRecord& record) {
  std::string text = causeText(record);
  if (record.clearedBy == kClosedByNewJob) text += std::format(" (CLOSED BY {})", kClosedByNewJob);
  return text;
}

std::string_view toString(Severity s) noexcept {
  switch (s) {
    case Severity::Alarm: return "ALARM";
    case Severity::Warning: return "WARNING";
    case Severity::Info: return "INFO";
  }
  return "?";
}

std::string_view toString(AlarmState s) noexcept {
  switch (s) {
    case AlarmState::Recorded: return "RECORDED";
    case AlarmState::Active: return "ACTIVE";
    case AlarmState::Acked: return "ACKED";
    case AlarmState::Cleared: return "CLEARED";
  }
  return "?";
}

std::string_view toString(AlarmReply r) noexcept {
  switch (r) {
    case AlarmReply::Ok: return "OK";
    case AlarmReply::UnknownAlarm: return "UNKNOWN_ALARM";
    case AlarmReply::NotActive: return "NOT_ACTIVE";
    case AlarmReply::NotAcked: return "NOT_ACKED";
    case AlarmReply::CauseRemains: return "CAUSE_REMAINS";
  }
  return "?";
}

}  // namespace aldex::pmc
