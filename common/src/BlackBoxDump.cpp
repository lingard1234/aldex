#include "aldex/common/BlackBoxDump.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <fstream>
#include <regex>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace aldex::common {
namespace {

namespace fs = std::filesystem;

static_assert(std::endian::native == std::endian::little, "a dump is written byte by byte");

constexpr std::string_view kDumpMagic = "ALDEXBB1";
constexpr std::uint32_t kMaxText = 4096;
constexpr std::uint32_t kMaxItems = 1'000'000;
constexpr std::array<std::string_view, 3> kExtensions{".bin", ".txt", ".json"};

template <typename T>
void put(std::ostream& out, const T& value) {
  const auto bytes = std::bit_cast<std::array<char, sizeof(T)>>(value);
  out.write(bytes.data(), bytes.size());
}
void put(std::ostream& out, const std::string& text) {
  const std::string_view kept = std::string_view(text).substr(0, kMaxText);
  put(out, static_cast<std::uint32_t>(kept.size()));
  out.write(kept.data(), static_cast<std::streamsize>(kept.size()));
}

template <typename T>
T get(std::istream& in) {
  std::array<char, sizeof(T)> bytes{};
  if (!in.read(bytes.data(), bytes.size())) throw std::runtime_error("is cut off");
  return std::bit_cast<T>(bytes);
}
// A broken length must not ask for gigabytes.
std::uint32_t getCount(std::istream& in, std::uint32_t max) {
  const auto count = get<std::uint32_t>(in);
  if (count > max) throw std::runtime_error("is damaged");
  return count;
}
std::string getText(std::istream& in) {
  std::string text(getCount(in, kMaxText), '\0');
  if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
    throw std::runtime_error("is cut off");
  }
  return text;
}

fs::path withExtension(const fs::path& base, std::string_view extension) {
  fs::path file = base;
  file += extension;  // not replace_extension(): the time in the name has a dot
  return file;
}

void removeDump(const fs::path& base) {
  for (const std::string_view extension : kExtensions) {
    std::error_code ignored;
    fs::remove(withExtension(base, extension), ignored);
  }
}

bool isDumpName(const std::string& name) {
  static const std::regex pattern(R"([A-Za-z0-9-]+_[A-Za-z0-9-]+_[0-9]+\.[0-9]{3}(-[0-9]+)?\.bin)");
  return std::regex_match(name, pattern);
}

}  // namespace

const AlarmNote* BlackBoxDump::findAlarm(std::int16_t number) const noexcept {
  const auto it = std::ranges::find(alarms, number, &AlarmNote::number);
  return it == alarms.end() ? nullptr : &*it;
}

const CommandNote* BlackBoxDump::findCommand(std::int16_t number) const noexcept {
  const auto it = std::ranges::find(commands, number, &CommandNote::number);
  return it == commands.end() ? nullptr : &*it;
}

void writeDump(const BlackBoxDump& dump, const fs::path& file) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out.write(kDumpMagic.data(), kDumpMagic.size());
  put(out, dump.run);
  put(out, dump.alarm);
  put(out, static_cast<std::uint32_t>(dump.alarms.size()));
  for (const AlarmNote& a : dump.alarms) {
    put(out, a.number);
    for (const std::string& text : {a.module, a.code, a.text}) put(out, text);
  }
  put(out, static_cast<std::uint32_t>(dump.commands.size()));
  for (const CommandNote& c : dump.commands) {
    put(out, c.number);
    put(out, c.requestId);
    for (const std::string& text : {c.module, c.command}) put(out, text);
  }
  put(out, static_cast<std::uint32_t>(dump.frames.size()));
  for (const ScanFrame& frame : dump.frames) put(out, frame);
  out.close();
  if (!out) throw std::runtime_error("cannot write " + file.string());
}

BlackBoxDump readDump(const fs::path& file) {
  try {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot be opened");
    std::string magic(kDumpMagic.size(), '\0');
    in.read(magic.data(), static_cast<std::streamsize>(magic.size()));
    if (magic != kDumpMagic) throw std::runtime_error("is not a dump of this version");
    BlackBoxDump dump;
    dump.run = getText(in);
    dump.alarm = get<std::int16_t>(in);
    for (std::uint32_t left = getCount(in, kMaxItems); left > 0; --left) {
      AlarmNote a;
      a.number = get<std::int16_t>(in);
      a.module = getText(in);
      a.code = getText(in);
      a.text = getText(in);
      dump.alarms.push_back(std::move(a));
    }
    for (std::uint32_t left = getCount(in, kMaxItems); left > 0; --left) {
      CommandNote c;
      c.number = get<std::int16_t>(in);
      c.requestId = get<std::uint32_t>(in);
      c.module = getText(in);
      c.command = getText(in);
      dump.commands.push_back(std::move(c));
    }
    for (std::uint32_t left = getCount(in, kMaxItems); left > 0; --left) {
      dump.frames.push_back(get<ScanFrame>(in));
    }
    return dump;
  } catch (const std::runtime_error& e) {
    throw std::runtime_error(file.string() + " " + e.what());
  }
}

DumpStore::DumpStore(fs::path folder, FreeBytes freeBytes)
    : folder_(std::move(folder)), freeBytes_(std::move(freeBytes)) {
  if (!freeBytes_) freeBytes_ = [](const fs::path& at) { return fs::space(at).available; };
}

void DumpStore::makeRoom(std::uintmax_t bytes) const {
  if (freeBytes_(folder_) >= bytes) return;
  std::vector<std::pair<fs::file_time_type, fs::path>> dumps;
  for (const fs::directory_entry& entry : fs::directory_iterator(folder_)) {
    if (!entry.is_regular_file() || !isDumpName(entry.path().filename().string())) continue;
    dumps.emplace_back(entry.last_write_time(), entry.path().parent_path() / entry.path().stem());
  }
  std::ranges::sort(dumps);
  for (const auto& [written, base] : dumps) {
    removeDump(base);
    if (freeBytes_(folder_) >= bytes) return;
  }
}

fs::path DumpStore::save(const BlackBoxDump& dump, const std::string& text,
                         const std::string& json) {
  const AlarmNote* alarm = dump.findAlarm(dump.alarm);
  std::int64_t alarmMs = 0;
  for (const ScanFrame& frame : dump.frames) {
    alarmMs = frame.ms;
    if (frame.alarm == dump.alarm) break;
  }
  fs::path base;
  try {
    fs::create_directories(folder_);
    // RUN does not tell the Module its lot yet.
    const std::string name = std::format("NOLOT_{}_{:06}.{:03}", alarm ? alarm->code : "UNKNOWN",
                                         alarmMs / 1000, alarmMs % 1000);
    base = folder_ / name;
    // Simulation time starts at 0 in every run, so the name may be taken by an earlier one.
    for (int n = 2; fs::exists(withExtension(base, ".bin")); ++n) {
      base = folder_ / std::format("{}-{}", name, n);
    }
    makeRoom(dump.frames.size() * sizeof(ScanFrame) + text.size() + json.size() + kReserveBytes);
  } catch (const fs::filesystem_error& e) {
    throw std::runtime_error(e.what());
  }
  try {
    writeDump(dump, withExtension(base, ".bin"));
    for (const auto& [extension, content] : {std::pair{".txt", &text}, std::pair{".json", &json}}) {
      const fs::path file = withExtension(base, extension);
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      out << *content;
      out.close();
      if (!out) throw std::runtime_error("cannot write " + file.string());
    }
  } catch (const std::runtime_error&) {
    removeDump(base);
    throw;
  }
  return base;
}

}  // namespace aldex::common
