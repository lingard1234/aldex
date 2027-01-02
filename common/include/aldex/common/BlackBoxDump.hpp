#pragma once
// The recording around one alarm, and the files it is kept in (BBX-01).

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "aldex/common/ScanFrame.hpp"

namespace aldex::common {

// A frame holds only the number. These say what it stands for.
struct AlarmNote {
  std::int16_t number = 0;
  std::string module;
  std::string code;
  std::string text;
};
struct CommandNote {
  std::int16_t number = 0;
  std::uint32_t requestId = 0;  // what the CTC called the request
  std::string module;
  std::string command;
};

struct BlackBoxDump {
  std::string run;         // time mode, speed and seed: what a replay needs
  std::int16_t alarm = 0;  // the one that started this dump
  std::vector<AlarmNote> alarms;
  std::vector<CommandNote> commands;
  std::vector<ScanFrame> frames;  // oldest first, one per ms

  // nullptr for a number that is not in the notes.
  [[nodiscard]] const AlarmNote* findAlarm(std::int16_t number) const noexcept;
  [[nodiscard]] const CommandNote* findCommand(std::int16_t number) const noexcept;
};

// Both throw std::runtime_error naming the file.
void writeDump(const BlackBoxDump& dump, const std::filesystem::path& file);
[[nodiscard]] BlackBoxDump readDump(const std::filesystem::path& file);

// A folder of dumps: <lot>_<alarm>_<time>.bin, next to it the cause report as .txt and .json.
class DumpStore {
public:
  // Left free on the disk after a dump is written.
  static constexpr std::uintmax_t kReserveBytes = 10'000'000;
  using FreeBytes = std::function<std::uintmax_t(const std::filesystem::path&)>;

  explicit DumpStore(std::filesystem::path folder, FreeBytes freeBytes = {});

  // Makes room by deleting the oldest dumps, never any other file. Returns the path without its
  // extension. Throws std::runtime_error if it still cannot write; nothing half-written stays.
  std::filesystem::path save(const BlackBoxDump& dump, const std::string& text,
                             const std::string& json);

private:
  void makeRoom(std::uintmax_t bytes) const;

  std::filesystem::path folder_;
  FreeBytes freeBytes_;
};

}  // namespace aldex::common
