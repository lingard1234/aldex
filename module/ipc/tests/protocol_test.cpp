#include "aldex/ipc/Protocol.hpp"

#include <gtest/gtest.h>

#include <array>
#include <span>

using namespace aldex::ipc;

// The byte sequences below are repeated in ctc/Aldex.Ctc.Tests/ModuleProtocolTests.cs. If one side
// changes, its test fails before the two programs stop understanding each other.
namespace {
const Bytes kCommand{0x11, 0,   0,   0,   1, 0,   7,   0,   0,   0,  // length, type, seq
                     3,    'P', 'M', '1', 6, 'E', 'N', 'A', 'B', 'L', 'E'};
const Bytes kReply{0x10, 0, 0, 0, 2, 0, 7, 0, 0, 0, 0, 8, 'N', 'O', '_', 'W', 'A', 'F', 'E', 'R'};
const Bytes kState{0x2C, 0,   0,   0,   3,   0,   1,    0,    0,   0,  3,    'P',  'M',  '1',
                   4,    'I', 'D', 'L', 'E', 0,   0,    0,    0,   0,  0xC0, 0x72, 0x40,  // 300.0
                   0,    0,   0,   0,   0,   0,   0xE0, 0x3F,                             // 0.5
                   1,    7,   'P', 'A', 'R', 'T', 'I',  'A',  'L', 12, 0,    0,    0};
const Bytes kTransferState{0x38, 0,   0,   0,   7,   0,   1,   0,   0,    0,    3,    'T',
                           'M',  'C', 4,   'I', 'D', 'L', 'E', 4,   'N',  'O',  'N',  'E',
                           0,    4,   'H', 'O', 'L', 'D', 1,   'x', 1,    3,    'A',  'T',
                           'M',  4,   'N', 'O', 'N', 'E', 0,   6,   'V',  'A',  'C',  'U',
                           'U',  'M', 4,   'N', 'O', 'N', 'E', 1,   0xFE, 0xFF, 0xFF, 0x01};
const Bytes kAlarm{0x57, 0,    0,    0,    4,    0,    1,    0,    0,   0,            //
                   3,    'P',  'M',  '1',  9,    0,    0,    0,    0,   0,   0,   0,  // source, run
                   7,    0,    0,    0,                                               // id
                   3,    'P',  'M',  '1',  8,    'P',  'M',  '-',  'P', 'D', '-', '0', '1',  //
                   5,    'A',  'C',  'K',  'E',  'D',  4,    'l',  'e', 'a', 'k',            //
                   2,    0,    0,    0,                             // count
                   0x10, 0x27, 0,    0,    0,    0,    0,    0,     // 10 000 ms
                   0x20, 0x4E, 0,    0,    0,    0,    0,    0,     // 20 000 ms
                   0x30, 0x75, 0,    0,    0,    0,    0,    0,     // 30 000 ms
                   0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // -1: not yet
                   3,    'k',  'i',  'm',  0};
const Bytes kAlarmsSent{0x0A, 0, 0, 0, 5, 0, 2, 0, 0, 0, 3, 'P', 'M', '1'};
const Bytes kAlarmCommand{0x16, 0, 0,   0,   6,   0, 8, 0, 0, 0, 3,   'P', 'M',
                          '1',  3, 'A', 'C', 'K', 7, 0, 0, 0, 3, 'k', 'i', 'm'};
}  // namespace

TEST(Protocol, AlarmsMatchTheSharedBytes) {
  EXPECT_EQ(encode(1, AlarmMsg{.source = "PM1",
                               .run = 9,
                               .id = 7,
                               .module = "PM1",
                               .code = "PM-PD-01",
                               .state = "ACKED",
                               .text = "leak",
                               .count = 2,
                               .raisedAtMs = 10'000,
                               .lastAtMs = 20'000,
                               .ackedAtMs = 30'000,
                               .clearedAtMs = -1,
                               .ackedBy = "kim",
                               .clearedBy = ""}),
            kAlarm);
  EXPECT_EQ(encode(2, AlarmsSentMsg{.source = "PM1"}), kAlarmsSent);
}

TEST(Protocol, AlarmCommandIsReadAndChecked) {
  FrameReader reader;
  reader.append(kAlarmCommand);
  const Frame frame = reader.next().value_or(Frame{});
  EXPECT_EQ(frame.type, MessageType::AlarmCommand);
  const AlarmCommandMsg msg = decodeAlarmCommand(frame.payload).value_or(AlarmCommandMsg{});
  EXPECT_EQ(msg.source, "PM1");
  EXPECT_EQ(msg.command, "ACK");
  EXPECT_EQ(msg.id, 7U);
  EXPECT_EQ(msg.user, "kim");
  // Cut off anywhere it is no command, and nobody may act without a name.
  for (std::size_t size = 0; size < frame.payload.size(); ++size) {
    EXPECT_FALSE(decodeAlarmCommand(std::span(frame.payload).first(size)).has_value()) << size;
  }
  Bytes noUser(frame.payload.begin(), frame.payload.end() - 4);
  noUser.push_back(0);
  EXPECT_FALSE(decodeAlarmCommand(noUser).has_value());
}

TEST(Protocol, ReplyAndStateMatchTheSharedBytes) {
  EXPECT_EQ(encode(7, ReplyMsg{.accepted = false, .reason = "NO_WAFER"}), kReply);
  EXPECT_EQ(encode(1, StateMsg{"PM1", "IDLE", 300.0, 0.5, true, "PARTIAL", 12}), kState);
  EXPECT_EQ(
      encode(1,
             TransferStateMsg{
                 .module = "TMC",
                 .units = {{{"IDLE"}, {"HOLD", "x", true}, {"ATM"}, {"VACUUM", "NONE", true}}},
                 .loadPort = 0x01FFFFFE}),
      kTransferState);
}

TEST(Protocol, CommandArrivingByteByByteIsOneFrame) {
  FrameReader reader;
  for (std::size_t i = 0; i < kCommand.size(); ++i) {
    EXPECT_FALSE(reader.next().has_value()) << i;
    reader.append(std::array{kCommand[i]});
  }
  const Frame frame = reader.next().value_or(Frame{});
  EXPECT_EQ(frame.type, MessageType::Command);
  EXPECT_EQ(frame.seq, 7u);
  const CommandMsg command = decodeCommand(frame.payload).value_or(CommandMsg{});
  EXPECT_EQ(command.module, "PM1");
  EXPECT_EQ(command.command, "ENABLE");
  EXPECT_FALSE(reader.next().has_value());
}

TEST(Protocol, TwoFramesInOneChunkAreSplit) {
  FrameReader reader;
  reader.append(kCommand);
  reader.append(kCommand);
  EXPECT_TRUE(reader.next().has_value());
  EXPECT_TRUE(reader.next().has_value());
  EXPECT_FALSE(reader.next().has_value());
}

TEST(Protocol, ImpossibleLengthBreaksTheStream) {
  for (const Bytes& bad : {Bytes{5, 0, 0, 0}, Bytes{0xFF, 0xFF, 0xFF, 0xFF}}) {
    FrameReader reader;
    reader.append(bad);
    EXPECT_FALSE(reader.next().has_value());
    EXPECT_TRUE(reader.broken());
  }
}

TEST(Protocol, TruncatedCommandIsRejected) {
  EXPECT_FALSE(decodeCommand({}).has_value());
  EXPECT_FALSE(decodeCommand(Bytes{3, 'P', 'M'}).has_value());
  EXPECT_FALSE(decodeCommand(Bytes{3, 'P', 'M', '1'}).has_value());
}
