#include "aldex/ipc/Protocol.hpp"

#include <algorithm>
#include <bit>
#include <string_view>

namespace aldex::ipc {
namespace {

constexpr std::size_t kLengthSize = 4;
constexpr std::size_t kHeaderSize = 6;  // type + seq
constexpr std::size_t kMaxLength = 65'536;
constexpr std::size_t kMaxText = 255;

// Little-endian whatever the host is.
template <typename T>
void put(Bytes& out, T value) {
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    out.push_back(static_cast<std::uint8_t>((value >> (8U * i)) & 0xFFU));
  }
}

template <typename T>
T get(std::span<const std::uint8_t> in) {
  T value = 0;
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    value = static_cast<T>(value | (static_cast<T>(in[i]) << (8U * i)));
  }
  return value;
}

void putText(Bytes& out, std::string_view text) {
  text = text.substr(0, kMaxText);
  out.push_back(static_cast<std::uint8_t>(text.size()));
  out.insert(out.end(), text.begin(), text.end());
}

void putDouble(Bytes& out, double value) { put(out, std::bit_cast<std::uint64_t>(value)); }

std::optional<std::string> takeText(std::span<const std::uint8_t>& in) {
  if (in.empty() || in.size() - 1 < in[0]) return std::nullopt;
  const std::size_t size = in[0];
  const auto text = in.subspan(1, size);
  in = in.subspan(1 + size);
  return std::string(text.begin(), text.end());
}

Bytes frame(MessageType type, std::uint32_t seq, const Bytes& payload) {
  Bytes out;
  out.reserve(kLengthSize + kHeaderSize + payload.size());
  put(out, static_cast<std::uint32_t>(kHeaderSize + payload.size()));
  put(out, static_cast<std::uint16_t>(type));
  put(out, seq);
  out.insert(out.end(), payload.begin(), payload.end());
  return out;
}

}  // namespace

Bytes encode(std::uint32_t seq, const ReplyMsg& msg) {
  Bytes payload;
  payload.push_back(msg.accepted ? 1 : 0);
  putText(payload, msg.reason);
  return frame(MessageType::Reply, seq, payload);
}

Bytes encode(std::uint32_t seq, const StateMsg& msg) {
  Bytes payload;
  putText(payload, msg.module);
  putText(payload, msg.state);
  putDouble(payload, msg.heaterC);
  putDouble(payload, msg.chamberTorr);
  payload.push_back(msg.wafer ? 1 : 0);
  putText(payload, msg.result);
  put(payload, msg.cycles);
  return frame(MessageType::State, seq, payload);
}

Bytes encode(std::uint32_t seq, const TransferStateMsg& msg) {
  Bytes payload;
  putText(payload, msg.module);
  for (const TransferStateMsg::Unit& unit : msg.units) {
    putText(payload, unit.state);
    putText(payload, unit.alarm);
    payload.push_back(unit.wafer ? 1 : 0);
  }
  put(payload, msg.loadPort);
  return frame(MessageType::TransferState, seq, payload);
}

Bytes encode(std::uint32_t seq, const AlarmMsg& msg) {
  Bytes payload;
  putText(payload, msg.source);
  put(payload, static_cast<std::uint64_t>(msg.run));
  put(payload, msg.id);
  for (const std::string_view text : {std::string_view(msg.module), std::string_view(msg.code),
                                      std::string_view(msg.state), std::string_view(msg.text)}) {
    putText(payload, text);
  }
  put(payload, msg.count);
  for (const std::int64_t atMs : {msg.raisedAtMs, msg.lastAtMs, msg.ackedAtMs, msg.clearedAtMs}) {
    put(payload, static_cast<std::uint64_t>(atMs));
  }
  putText(payload, msg.ackedBy);
  putText(payload, msg.clearedBy);
  return frame(MessageType::Alarm, seq, payload);
}

Bytes encode(std::uint32_t seq, const AlarmsSentMsg& msg) {
  Bytes payload;
  putText(payload, msg.source);
  return frame(MessageType::AlarmsSent, seq, payload);
}

std::optional<CommandMsg> decodeCommand(std::span<const std::uint8_t> payload) {
  auto module = takeText(payload);
  if (!module) return std::nullopt;
  auto command = takeText(payload);
  if (!command || !payload.empty()) return std::nullopt;
  return CommandMsg{.module = std::move(*module), .command = std::move(*command)};
}

std::optional<AlarmCommandMsg> decodeAlarmCommand(std::span<const std::uint8_t> payload) {
  auto source = takeText(payload);
  if (!source) return std::nullopt;
  auto command = takeText(payload);
  if (!command || payload.size() < sizeof(std::uint32_t)) return std::nullopt;
  const auto id = get<std::uint32_t>(payload);
  payload = payload.subspan(sizeof(std::uint32_t));
  auto user = takeText(payload);
  // Who did it is part of the record (ALM-01 [4]), so an empty name is no command.
  if (!user || user->empty() || !payload.empty()) return std::nullopt;
  return AlarmCommandMsg{.source = std::move(*source),
                         .command = std::move(*command),
                         .id = id,
                         .user = std::move(*user)};
}

void FrameReader::append(std::span<const std::uint8_t> bytes) {
  buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

std::optional<Frame> FrameReader::next() {
  if (broken_ || buffer_.size() < kLengthSize) return std::nullopt;
  const std::span<const std::uint8_t> in(buffer_);
  const std::size_t length = get<std::uint32_t>(in);
  if (length < kHeaderSize || length > kMaxLength) {
    broken_ = true;
    return std::nullopt;
  }
  if (in.size() - kLengthSize < length) return std::nullopt;

  const auto body = in.subspan(kLengthSize, length);
  const auto payload = body.subspan(kHeaderSize);
  Frame out{.type = static_cast<MessageType>(get<std::uint16_t>(body)),
            .seq = get<std::uint32_t>(body.subspan(2)),
            .payload = Bytes(payload.begin(), payload.end())};
  buffer_.erase(buffer_.begin(),
                buffer_.begin() + static_cast<Bytes::difference_type>(kLengthSize + length));
  return out;
}

}  // namespace aldex::ipc
