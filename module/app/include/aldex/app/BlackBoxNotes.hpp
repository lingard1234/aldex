#pragma once
// What the numbers in the black box stand for. The PLC records only numbers, because a PC can hand
// it nothing else; the Module gives them out and keeps what they mean.

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>

#include "aldex/common/BlackBoxDump.hpp"
#include "aldex/pmc/TagService.hpp"

namespace aldex::app {

class BlackBoxNotes {
public:
  // tags must outlive this.
  explicit BlackBoxNotes(pmc::TagService& tags) : tags_(tags) {}

  // Starts a cut in the PLC.
  void alarm(std::string_view module, std::string_view code, std::string text);
  // A command that was accepted by "PM1" or "TMC". requestId is the number the CTC gave it.
  void command(const std::string& module, std::string_view command, std::uint32_t requestId);

  // Adds the meaning of the numbers that are in the frames.
  void explainNumbers(common::BlackBoxDump& dump) const;

private:
  // Far more than one dump can show.
  static constexpr std::size_t kMaxNotes = 1'000;

  pmc::TagService& tags_;
  std::deque<common::AlarmNote> alarms_;
  std::deque<common::CommandNote> commands_;
  std::int16_t lastAlarm_ = 0;
  std::int16_t lastCommand_ = 0;
};

}  // namespace aldex::app
