#include "aldex/app/BlackBoxNotes.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace aldex::app {
namespace {

// The registers are INT16, and 0 means none.
std::int16_t next(std::int16_t number) noexcept {
  return number == std::numeric_limits<std::int16_t>::max() ? std::int16_t{1}
                                                            : static_cast<std::int16_t>(number + 1);
}

}  // namespace

void BlackBoxNotes::alarm(std::string_view module, std::string_view code, std::string text) {
  lastAlarm_ = next(lastAlarm_);
  alarms_.push_back({.number = lastAlarm_,
                     .module = std::string(module),
                     .code = std::string(code),
                     .text = std::move(text)});
  if (alarms_.size() > kMaxNotes) alarms_.pop_front();
  (void)tags_.write("PC.Alarm.Number", lastAlarm_);
}

void BlackBoxNotes::command(const std::string& module, std::string_view command,
                            std::uint32_t requestId) {
  lastCommand_ = next(lastCommand_);
  commands_.push_back({.number = lastCommand_,
                       .requestId = requestId,
                       .module = module,
                       .command = std::string(command)});
  if (commands_.size() > kMaxNotes) commands_.pop_front();
  (void)tags_.write(module + ".Command.Number", lastCommand_);
}

void BlackBoxNotes::explainNumbers(common::BlackBoxDump& dump) const {
  const auto shown = [&](auto matches) { return std::ranges::any_of(dump.frames, matches); };
  for (const common::AlarmNote& a : alarms_) {
    if (shown([&](const common::ScanFrame& f) { return f.alarm == a.number; })) {
      dump.alarms.push_back(a);
    }
  }
  for (const common::CommandNote& c : commands_) {
    if (shown([&](const common::ScanFrame& f) {
          return f.chamberCommand == c.number || f.transferCommand == c.number;
        })) {
      dump.commands.push_back(c);
    }
  }
}

}  // namespace aldex::app
