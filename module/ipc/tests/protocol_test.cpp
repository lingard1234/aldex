#include "aldex/ipc/Protocol.hpp"

#include <gtest/gtest.h>

#include <array>

using namespace aldex::ipc;

// The byte sequences below are repeated in ctc/Aldex.Ctc.Tests/ModuleProtocolTests.cs. If one side
// changes, its test fails before the two programs stop understanding each other.
namespace {
const Bytes kCommand{0x11, 0,   0,   0,   1, 0,   7,   0,   0,   0,  // length, type, seq
                     3,    'P', 'M', '1', 6, 'E', 'N', 'A', 'B', 'L', 'E'};
const Bytes kReply{0x10, 0, 0, 0, 2, 0, 7, 0, 0, 0, 0, 8, 'N', 'O', '_', 'W', 'A', 'F', 'E', 'R'};
const Bytes kState{0x1F, 0,   0,   0,   3,   0, 1,    0,   0, 0, 3,    'P',  'M',  '1',
                   4,    'I', 'D', 'L', 'E', 0, 0,    0,   0, 0, 0xC0, 0x72, 0x40,  // 300.0
                   0,    0,   0,   0,   0,   0, 0xE0, 0x3F};                        // 0.5
}  // namespace

TEST(Protocol, ReplyAndStateMatchTheSharedBytes) {
  EXPECT_EQ(encode(7, ReplyMsg{.accepted = false, .reason = "NO_WAFER"}), kReply);
  EXPECT_EQ(encode(1, StateMsg{"PM1", "IDLE", 300.0, 0.5}), kState);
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
