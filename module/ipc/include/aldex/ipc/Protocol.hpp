#pragma once
// Messages between the Module process and the CTC. Layout: docs/protocols.md.
// The C# side is ctc/Aldex.Ctc/Module/ModuleProtocol.cs; both test the same bytes.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aldex::ipc {

using Bytes = std::vector<std::uint8_t>;

enum class MessageType : std::uint16_t {
  Command = 1,
  Reply = 2,
  State = 3,
  Alarm = 4,
  AlarmsSent = 5,
  AlarmCommand = 6,
  TransferState = 7,
};

struct Frame {
  MessageType type = MessageType::Command;
  std::uint32_t seq = 0;
  Bytes payload;
};

struct CommandMsg {
  std::string module;
  std::string command;
};

struct ReplyMsg {
  bool accepted = false;
  std::string reason;
};

struct StateMsg {
  std::string module;
  std::string state;
  double heaterC = 0.0;
  double chamberTorr = 0.0;
  bool wafer = false;           // in the chamber now
  std::string result = "NONE";  // of the current or last wafer
  std::uint32_t cycles = 0;     // of that wafer, set when its ALD ends
};

// Robots and load locks. Sent right after the StateMsg of the same moment.
struct TransferStateMsg {
  struct Unit {
    std::string state;
    std::string alarm = "NONE";
    bool wafer = false;
  };
  std::string module;
  std::array<Unit, 4> units;   // ATM, VTM, LLA, LLB
  std::uint32_t loadPort = 0;  // bit 0 is slot 1
};

// One alarm record as it is now. Sent again whenever it changes.
struct AlarmMsg {
  std::string source;    // the process module that owns the record and answers ACK and CLEAR
  std::int64_t run = 0;  // tells one Module process from the next, whose ids start at 1 again
  std::uint32_t id = 0;
  std::string module;  // whose alarm it is: the source or "SYSTEM"
  std::string code;
  std::string state;
  std::string text;
  std::uint32_t count = 1;
  // Simulation time. -1: not yet.
  std::int64_t raisedAtMs = 0;
  std::int64_t lastAtMs = 0;
  std::int64_t ackedAtMs = -1;
  std::int64_t clearedAtMs = -1;
  std::string ackedBy;
  std::string clearedBy;
};

// After a new connection: every record of this source has been sent.
struct AlarmsSentMsg {
  std::string source;
};

struct AlarmCommandMsg {
  std::string source;
  std::string command;  // ACK or CLEAR
  std::uint32_t id = 0;
  std::string user;
};

[[nodiscard]] Bytes encode(std::uint32_t seq, const ReplyMsg& msg);
[[nodiscard]] Bytes encode(std::uint32_t seq, const StateMsg& msg);
[[nodiscard]] Bytes encode(std::uint32_t seq, const TransferStateMsg& msg);
[[nodiscard]] Bytes encode(std::uint32_t seq, const AlarmMsg& msg);
[[nodiscard]] Bytes encode(std::uint32_t seq, const AlarmsSentMsg& msg);
// Empty if the payload is malformed.
[[nodiscard]] std::optional<CommandMsg> decodeCommand(std::span<const std::uint8_t> payload);
[[nodiscard]] std::optional<AlarmCommandMsg> decodeAlarmCommand(
    std::span<const std::uint8_t> payload);

// Cuts a TCP byte stream into frames.
class FrameReader {
public:
  void append(std::span<const std::uint8_t> bytes);
  // The next complete frame, or empty if more bytes are needed.
  [[nodiscard]] std::optional<Frame> next();
  // An impossible length was received: the stream cannot be resynchronised, so disconnect.
  [[nodiscard]] bool broken() const noexcept { return broken_; }

private:
  Bytes buffer_;
  bool broken_ = false;
};

}  // namespace aldex::ipc
