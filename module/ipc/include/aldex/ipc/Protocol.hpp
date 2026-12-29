#pragma once
// Messages between the Module process and the CTC. Layout: docs/protocols.md.
// The C# side is ctc/Aldex.Ctc/Module/ModuleProtocol.cs; both test the same bytes.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace aldex::ipc {

using Bytes = std::vector<std::uint8_t>;

enum class MessageType : std::uint16_t { Command = 1, Reply = 2, State = 3 };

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
};

[[nodiscard]] Bytes encode(std::uint32_t seq, const ReplyMsg& msg);
[[nodiscard]] Bytes encode(std::uint32_t seq, const StateMsg& msg);
// Empty if the payload is malformed.
[[nodiscard]] std::optional<CommandMsg> decodeCommand(std::span<const std::uint8_t> payload);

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
