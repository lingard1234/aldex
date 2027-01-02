#pragma once
// Hard interlocks (PLC-03, PMC spec 5.1). The last step before the outputs leave the PLC: whatever
// asked for a dangerous output, it stays off unless every rule for it holds.
// The rules are data (interlocks.yaml), not code.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aldex::plc {

// Every dangerous output of the tool. Off is the safe state of all of them.
enum class Output : std::uint8_t {
  LlaDoor,  // load lock to atmosphere
  LlaGate,  // load lock to transfer module
  LlbDoor,
  LlbGate,
  Pm1Gate,
  Pm2Gate,
  Pm3Gate,
  Pm1Ald1,  // TMA
  Pm1Ald2,  // H2O
  Pm2Ald1,
  Pm2Ald2,
  Pm3Ald1,
  Pm3Ald2,
  Pm1Heater,
  Pm2Heater,
  Pm3Heater,
};
inline constexpr std::size_t kOutputCount = 16;

enum class Analog : std::uint8_t {
  LlaTorr,
  LlbTorr,
  TmTorr,
  Pm1Torr,
  Pm2Torr,
  Pm3Torr,
  Pm1HeaterC,
  Pm2HeaterC,
  Pm3HeaterC,
};
inline constexpr std::size_t kAnalogCount = 9;

// Signals that say "this part works".
enum class Digital : std::uint8_t {
  Pm1HeaterOk,  // HTR_OK
  Pm2HeaterOk,
  Pm3HeaterOk,
};
inline constexpr std::size_t kDigitalCount = 3;

[[nodiscard]] constexpr std::size_t at(Output o) noexcept { return static_cast<std::size_t>(o); }
[[nodiscard]] constexpr std::size_t at(Analog a) noexcept { return static_cast<std::size_t>(a); }
[[nodiscard]] constexpr std::size_t at(Digital d) noexcept { return static_cast<std::size_t>(d); }

using OutputBits = std::array<bool, kOutputCount>;

// The sensors the rules look at. A value nobody has set blocks: closed and ok are false and an
// analog value is NaN, which fails every comparison. A broken sensor is reported as NaN for the
// same reason.
struct InterlockInputs {
  InterlockInputs() { analog.fill(std::numeric_limits<double>::quiet_NaN()); }

  OutputBits closed{};  // limit switch "fully closed", unused for heaters
  std::array<double, kAnalogCount> analog{};
  std::array<bool, kDigitalCount> ok{};
};

// `output` may be on only while every condition given here holds.
struct InterlockRule {
  struct Below {
    Analog value;
    double limit;
  };
  struct NotAbove {
    Analog value;
    Analog limit;
  };

  int id = 0;  // 5 means PLC-IL-05
  Output output{};
  std::vector<Output> closed;        // these are shut and not commanded open
  std::optional<Below> below;        // value < limit
  std::optional<NotAbove> notAbove;  // value <= limit
  std::optional<Digital> ok{};       // the part reports that it works
};

struct InterlockTable {
  std::vector<InterlockRule> rules;
  std::vector<std::string> errors;
  [[nodiscard]] bool ok() const noexcept { return errors.empty(); }
};

// Never throws: the PLC has to start even with a bad table, with every dangerous output off.
// The first line of the file is the CRC-32 of the rest, line ends counted as \n.
[[nodiscard]] InterlockTable loadInterlocks(const std::filesystem::path& file);
[[nodiscard]] InterlockTable parseInterlocks(std::string_view text);
[[nodiscard]] std::uint32_t crc32(std::string_view text) noexcept;

class Interlocks {
public:
  // The "blocked by" ID when there is no usable table.
  static constexpr int kNoTable = -1;

  // A table with errors is dropped as a whole: then nothing ever turns on.
  explicit Interlocks(InterlockTable table);

  // Once per scan. Does not allocate.
  const OutputBits& apply(const InterlockInputs& in, const OutputBits& requested) noexcept;

  // Why a requested output is off after the last apply(): the rule ID, or 0 if it is not blocked.
  [[nodiscard]] int blockedBy(Output o) const noexcept { return blockedBy_[at(o)]; }

private:
  [[nodiscard]] bool holds(const InterlockRule& rule, const InterlockInputs& in,
                           const OutputBits& requested) const noexcept;

  std::vector<InterlockRule> rules_;
  OutputBits covered_{};  // outputs with at least one rule; the others never turn on
  OutputBits on_{};       // result of the last scan
  std::array<int, kOutputCount> blockedBy_{};
};

}  // namespace aldex::plc
