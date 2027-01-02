#pragma once
// Alarms of a module (spec 4): raise, ACK, CLEAR and the record that explains each one.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "aldex/pmc/PMState.hpp"

namespace aldex::pmc {

enum class AldSource : std::uint8_t { None, Ald1, Ald2 };  // TMA, H2O

// What was measured when the alarm was raised and the limit it broke. The unit depends on the code,
// see alarmText(). Numbers and not a text, so that raising an alarm in a tick does not allocate.
struct AlarmDetail {
  double value = 0.0;
  double limit = 0.0;
  int cycle = 0;  // from 1, 0: not in an ALD cycle
  AldSource source = AldSource::None;
};

enum class Severity : std::uint8_t { Alarm, Warning, Info };

enum class AlarmState : std::uint8_t {
  Recorded,  // WARNING and INFO: nothing to acknowledge
  Active,
  Acked,
  Cleared,
};

// Spec 4.1, without the lot: RUN does not tell the PMC which lot it is yet.
struct AlarmRecord {
  std::uint32_t id = 0;
  Alarm code = Alarm::None;
  Severity severity = Severity::Info;
  AlarmState state = AlarmState::Recorded;
  std::string module{};  // "PM1", "SYSTEM"
  AlarmDetail detail;    // of the first time: later ones are often only consequences
  int count = 1;
  std::int64_t raisedAtMs = 0;  // simulation time, like all others
  std::int64_t lastAtMs = 0;
  std::int64_t ackedAtMs = -1;  // -1: not yet
  std::int64_t clearedAtMs = -1;
  std::string ackedBy{};
  std::string clearedBy{};
  std::uint64_t revision = 0;  // of the last change, see AlarmManager::revision()
};

enum class AlarmReply : std::uint8_t { Ok, UnknownAlarm, NotActive, NotAcked, CauseRemains };

class AlarmManager {
public:
  // History kept here. Beyond it the record that changed longest ago goes, never an active one.
  static constexpr std::size_t kMaxRecords = 1024;

  // Whether the cause of an alarm is gone, so that it may be cleared.
  using CauseGone = std::function<bool(const AlarmRecord&)>;
  explicit AlarmManager(CauseGone causeGone);

  // Returns the id. An ALARM that is still active (ACKED included) for the same code and module is
  // counted in its record. Safe in a tick: no allocation for module names up to 15 characters.
  std::uint32_t raise(Alarm code, std::string_view module, std::int64_t nowMs,
                      const AlarmDetail& detail = {});
  AlarmReply ack(std::uint32_t id, std::string_view user, std::int64_t nowMs);
  AlarmReply clear(std::uint32_t id, std::string_view user, std::int64_t nowMs);
  // NEW JOB closes what the last job left active, whatever the cause (spec 4.2).
  void newJob(std::int64_t nowMs);

  // An ALARM that is not cleared yet. A job must not start or resume.
  [[nodiscard]] bool anyActive() const noexcept;
  // Grows with every change of a record, so a reader finds what is new since it last looked.
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
  // Oldest first.
  [[nodiscard]] const std::vector<AlarmRecord>& records() const noexcept { return records_; }

private:
  [[nodiscard]] AlarmRecord* find(std::uint32_t id) noexcept;

  CauseGone causeGone_;
  std::vector<AlarmRecord> records_;
  std::uint32_t lastId_ = 0;
  std::uint64_t revision_ = 0;
};

// Columns of spec 4.3.
[[nodiscard]] Severity severityOf(Alarm code) noexcept;
[[nodiscard]] std::string_view actionOf(Alarm code) noexcept;
// One line with the measured cause, for people: "ALD1 TMA pulse missing, cycle 2: dP 0.003 Torr,
// needs 0.063 Torr". Not for a tick, it allocates.
[[nodiscard]] std::string alarmText(const AlarmRecord& record);

[[nodiscard]] std::string_view toString(Severity s) noexcept;
[[nodiscard]] std::string_view toString(AlarmState s) noexcept;
[[nodiscard]] std::string_view toString(AlarmReply r) noexcept;

}  // namespace aldex::pmc
