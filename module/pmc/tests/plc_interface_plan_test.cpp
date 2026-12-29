// PC to PLC interface: IO map, driver, polling, handshake, heartbeat (W2-W4).
#include <array>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/testing/Planned.hpp"

// PIF-01 IO map
namespace {

using namespace aldex::common;

IoMapResult load(const std::string& rows, std::span<const std::string_view> required = {}) {
  std::istringstream csv("Tag,Area,Addr,Type,Scale,Dir,설명\n" + rows);
  return loadIoMap(csv, required);
}

// Exactly one error, and it names what is wrong.
void expectOneError(const IoMapResult& r, const std::string& text) {
  ASSERT_EQ(r.errors.size(), 1u);
  EXPECT_NE(r.errors[0].find(text), std::string::npos) << r.errors[0];
}

}  // namespace

TEST(PIF01, LoadsTagAddressTypeAndScale) {
  std::ifstream csv(ALDEX_IO_MAP_CSV);
  ASSERT_TRUE(csv.is_open());
  const IoMapResult r = loadIoMap(csv);
  ASSERT_TRUE(r.ok()) << r.errors[0];

  const IoTag* temp = r.map.find("PM1.Heater.TempPV");
  ASSERT_NE(temp, nullptr);
  EXPECT_EQ(temp->area, IoArea::D);
  EXPECT_EQ(temp->addr, 1000);
  EXPECT_EQ(temp->type, IoType::Int16);
  EXPECT_DOUBLE_EQ(temp->scale, 0.1);
  EXPECT_EQ(temp->unit, "℃");
  EXPECT_EQ(temp->dir, IoDir::Read);

  const IoTag* pressure = r.map.find("PM1.Chamber.Pressure");
  ASSERT_NE(pressure, nullptr);
  EXPECT_EQ(pressure->type, IoType::Real32);
  EXPECT_DOUBLE_EQ(pressure->scale, 1.0);
  EXPECT_EQ(pressure->unit, "Torr");

  const IoTag* valve = r.map.find("PM1.Valve.ALD1.Open");
  ASSERT_NE(valve, nullptr);
  EXPECT_EQ(valve->area, IoArea::M);
  EXPECT_EQ(valve->type, IoType::Bit);
  EXPECT_EQ(valve->unit, "");
  EXPECT_EQ(valve->dir, IoDir::Write);
}
// PIF-T5
TEST(PIF01, DuplicateAddressFails) {
  expectOneError(load("A,D,1000,INT16,-,R,\nB,D,1000,INT16,-,W,\n"), "D1000");
  // The same number in another area is another address.
  EXPECT_TRUE(load("A,M,100,BIT,-,R,\nB,X,100,BIT,-,R,\n").ok());
}
TEST(PIF01, DuplicateTagFails) {
  expectOneError(load("A,D,1000,INT16,-,R,\nA,D,1001,INT16,-,R,\n"), "A");
}
TEST(PIF01, OverlappingWordsFail) {
  expectOneError(load("A,D,1010,REAL32,-,R,\nB,D,1011,INT16,-,R,\n"), "D1011");
  EXPECT_TRUE(load("A,D,1010,REAL32,-,R,\nB,D,1012,INT16,-,R,\n").ok());
}
TEST(PIF01, ValueOutsideTypeRangeFails) {
  const IoMapResult r = load("A,D,1000,INT16,0.1 ℃,W,\n");
  ASSERT_TRUE(r.ok());
  const IoTag& tag = *r.map.find("A");
  EXPECT_EQ(toInt16(tag, 300.0), 3000);
  EXPECT_EQ(toInt16(tag, 3276.7), 32767);
  EXPECT_EQ(toInt16(tag, 3276.74), 32767);  // rounded first, then checked
  EXPECT_EQ(toInt16(tag, 3276.8), std::nullopt);
  EXPECT_EQ(toInt16(tag, -3276.8), -32768);
  EXPECT_EQ(toInt16(tag, -3276.9), std::nullopt);
  EXPECT_EQ(toInt16(tag, std::numeric_limits<double>::quiet_NaN()), std::nullopt);
}
TEST(PIF01, UnknownTagFails) {
  constexpr std::array<std::string_view, 2> kRequired{"A", "PM1.Typo"};
  expectOneError(load("A,D,1000,INT16,-,R,\n", kRequired), "PM1.Typo");
}
TEST(PIF01, InvalidRowsFail) {
  for (const char* row : {
           "A,Z,1,INT16,-,R,",       // unknown area
           "A,D,1,INT32,-,R,",       // unknown type
           "A,D,1,INT16,-,RW,",      // unknown direction
           "A,D,-1,INT16,-,R,",      // negative address
           "A,D,12x,INT16,-,R,",     // not a number
           "A,D,65535,REAL32,-,R,",  // second word is past the last address
           "A,D,1,INT16,0 C,R,",     // zero scale cannot be inverted
           "A,D,1,BIT,-,R,",         // bit in the word area
           "A,M,1,INT16,-,R,",       // word in a bit area
           ",D,1,INT16,-,R,",        // no name
           "A,D,1,INT16",            // missing columns
       }) {
    const IoMapResult r = load(std::string(row) + "\n");
    EXPECT_EQ(r.errors.size(), 1u) << row;
  }
  std::istringstream empty("");
  EXPECT_FALSE(loadIoMap(empty).ok());
  std::istringstream noHeader("A,D,1,INT16,-,R,\n");
  EXPECT_FALSE(loadIoMap(noHeader).ok());
}
// A scale read wrongly gives a value that looks fine but is off by 10x, so be strict.
TEST(PIF01, MalformedScaleFails) {
  for (const char* scale :
       {"", "x0.1", "\"0.1 ℃\"", "0.1.2 C", "1e C", "0.1C", "0.1 2 C", "-0.1 C"}) {
    EXPECT_EQ(load("A,D,1,INT16," + std::string(scale) + ",R,\n").errors.size(), 1u) << scale;
  }
  for (const char* scale : {"-", "Torr", "0.1 ℃", "0.1", "0.5 cm3/min"}) {
    EXPECT_TRUE(load("A,D,1,INT16," + std::string(scale) + ",R,\n").ok()) << scale;
  }
}
TEST(PIF01, ReadErrorFails) {
  // Delivers the header and one row, then the device fails.
  struct FailingBuf : std::stringbuf {
    using std::stringbuf::stringbuf;
    int_type underflow() override {
      const int_type c = std::stringbuf::underflow();
      if (c == traits_type::eof()) throw std::runtime_error("read error");
      return c;
    }
  };
  FailingBuf buf("Tag,Area,Addr,Type,Scale,Dir,설명\nA,D,1,INT16,-,R,\n");
  std::istream csv(&buf);
  EXPECT_FALSE(loadIoMap(csv).ok());
}
TEST(PIF01, ReadsCsvSavedByExcel) {  // BOM, CRLF, blank last line
  std::istringstream csv(
      "\xEF\xBB\xBFTag,Area,Addr,Type,Scale,Dir,설명\r\nA,D,1,INT16,-,R,a, b\r\n\r\n");
  const IoMapResult r = loadIoMap(csv);
  ASSERT_TRUE(r.ok()) << r.errors[0];
  EXPECT_EQ(r.map.find("A")->description, "a, b");
}
TEST(PIF01, AdjacentAddressesShareOnePollBlock) {
  // Rows out of order on purpose. The REAL32 takes D1001 and D1002.
  const IoMapResult r = load(
      "C,D,1003,INT16,-,R,\nA,D,1000,INT16,-,R,\nB,D,1001,REAL32,-,R,\n"
      "Gap,D,1005,INT16,-,R,\nBit,M,1004,BIT,-,R,\n");
  ASSERT_TRUE(r.ok()) << r.errors[0];
  const std::vector<PollBlock> expected{
      {IoArea::D, 1000, 4}, {IoArea::D, 1005, 1}, {IoArea::M, 1004, 1}};
  EXPECT_EQ(r.map.pollBlocks, expected);
}

// PIF-02 driver
TEST(PIF02, SimDriverReadsBackWordsAndBits) {
  const auto plc = std::make_unique<PlcMemory>();
  SimDriver driver(*plc);
  ASSERT_EQ(driver.connect(), PlcStatus::Ok);

  const std::array<std::uint16_t, 2> words{1234, 65535};
  ASSERT_EQ(driver.writeWords(IoArea::D, 1000, words), PlcStatus::Ok);
  std::array<std::uint16_t, 2> readWords{};
  ASSERT_EQ(driver.readWords(IoArea::D, 1000, readWords), PlcStatus::Ok);
  EXPECT_EQ(readWords, words);

  const std::array<bool, 3> bits{true, false, true};
  ASSERT_EQ(driver.writeBits(IoArea::M, 100, bits), PlcStatus::Ok);
  std::array<bool, 3> readBits{};
  ASSERT_EQ(driver.readBits(IoArea::M, 100, readBits), PlcStatus::Ok);
  EXPECT_EQ(readBits, bits);

  // Out of range or the wrong kind of area is refused, not wrapped around.
  EXPECT_EQ(driver.writeWords(IoArea::D, 65535, words), PlcStatus::BadAddress);
  EXPECT_EQ(driver.readWords(IoArea::M, 0, readWords), PlcStatus::BadAddress);
  EXPECT_EQ(driver.readBits(IoArea::D, 0, readBits), PlcStatus::BadAddress);
}
TEST(PIF02, FailedConnectReturnsAStatus) {
  const auto plc = std::make_unique<PlcMemory>();
  SimDriver driver(*plc);
  std::array<std::uint16_t, 1> word{};
  EXPECT_EQ(driver.readWords(IoArea::D, 0, word), PlcStatus::NotConnected);
  driver.setReachable(false);
  EXPECT_EQ(driver.connect(), PlcStatus::NotConnected);
  driver.setReachable(true);
  EXPECT_EQ(driver.connect(), PlcStatus::Ok);
  EXPECT_EQ(driver.readWords(IoArea::D, 0, word), PlcStatus::Ok);
}

// PIF-03 polling and write queue
TEST(PIF03, OneRequestPerBlockPerPoll) { ALDEX_PLANNED("W3", "request count equals block count"); }
TEST(PIF03, LateReplyKeepsValueAndMarksItStale) { ALDEX_PLANNED("W3", "PIF-T6 with 200 ms delay"); }
TEST(PIF03, ThreeFailuresInARowRaiseAnAlarm) { ALDEX_PLANNED("W3", "two do not"); }
TEST(PIF03, QueuedWritesAreSentTogether) { ALDEX_PLANNED("W3", "between two polls"); }

// PIF-04 handshake
TEST(PIF04, NormalCommandFollowsReqAckDoneClear) {
  ALDEX_PLANNED("W3", "result OK and all bits back to 0");
}
TEST(PIF04, MissingAckFailsAfter500ms) {
  ALDEX_PLANNED("W3", "PLC_ACK_TIMEOUT and the next command still runs (PIF-T1)");
}
TEST(PIF04, MissingDoneFailsAfterCommandTimeout) {
  ALDEX_PLANNED("W3", "PLC_CMD_TIMEOUT: gate 5 s, pump 60 s");
}
TEST(PIF04, ErrorCodeBecomesAnAlarm) { ALDEX_PLANNED("W3", "ErrCode is passed up unchanged"); }
TEST(PIF04, BitsNotClearedFailAfter500ms) { ALDEX_PLANNED("W3", "PLC_HS_STUCK"); }
TEST(PIF04, NextCommandWaitsForClear) {
  ALDEX_PLANNED("W3", "no Req before Ack, Done and Err are 0");
}

// PIF-05 heartbeat
TEST(PIF05, StoppedPlcCounterRaisesCommLost) {
  ALDEX_PLANNED("W4", "PLC_COMM_LOST after 1 s and the module goes to Hold (PIF-T2)");
}
TEST(PIF05, StoppedPcCounterClosesProcessValves) {
  ALDEX_PLANNED("W4", "the PLC acts on its own after 1 s (PIF-T3)");
}
TEST(PIF05, ReconnectBacksOff) { ALDEX_PLANNED("W4", "0.5, 1, 2, then 5 s"); }
TEST(PIF05, ReconnectRereadsImageAndWaitsForOperator) {
  ALDEX_PLANNED("W4", "Hold is not released automatically");
}
