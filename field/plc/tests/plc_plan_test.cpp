// Soft PLC: scan engine, function blocks, hard interlocks, pulse table, black box (W3).
#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/FunctionBlocks.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/ScanStats.hpp"
#include "aldex/plc/SoftPlc.hpp"
#include "aldex/testing/Planned.hpp"

using namespace aldex::plc;
using aldex::plant::PlantOutputs;
using aldex::plant::VirtualPlant;

namespace {

// The PLC with the real IO map and interlock table, driven the way a PC does it: by tag name,
// straight into the PLC memory. No soft interlock is in between.
class PlcTest : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = aldex::common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok()) << io_.errors.front();
    start(loadInterlocks(ALDEX_INTERLOCKS_YAML));
  }

  void start(InterlockTable table) {
    plc_ = std::make_unique<SoftPlc>(io_.map, std::move(table));
    plant_ = {};
  }
  void write(std::string_view tag, double value) {
    ASSERT_TRUE(aldex::common::storeTag(plc_->memory(), io_.map.at(tag), value));
  }
  double read(std::string_view tag) {
    return aldex::common::loadTag(plc_->memory(), io_.map.at(tag));
  }
  // The same order as in the Module: 1 ms of plant, then one scan.
  void scans(int count) {
    for (int i = 0; i < count; ++i) {
      for (int step = 0; step < 10; ++step) plant_.step();
      plc_->scan(plant_);
    }
  }

  aldex::common::IoMapResult io_;
  std::unique_ptr<SoftPlc> plc_;
  VirtualPlant plant_;
};
using PLC01 = PlcTest;
using PLC03Scan = PlcTest;

// Q for every scan, e.g. "0011". One character of in is one scan.
template <typename Block>
std::string trace(Block& block, std::string_view in) {
  std::string q;
  for (const char c : in) q += block.execute(c == '1').q ? '1' : '0';
  return q;
}
template <typename Edge>
std::string pulses(Edge& edge, std::string_view in) {
  std::string q;
  for (const char c : in) q += edge.execute(c == '1') ? '1' : '0';
  return q;
}

// Everything shut, load locks and chambers at vacuum, heaters at 300 C: any one output may turn on.
InterlockInputs safeInputs() {
  InterlockInputs in;
  in.closed.fill(true);
  for (const Analog a :
       {Analog::LlaTorr, Analog::LlbTorr, Analog::Pm1Torr, Analog::Pm2Torr, Analog::Pm3Torr}) {
    in.analog[at(a)] = 0.02;
  }
  in.analog[at(Analog::TmTorr)] = 0.1;
  for (const Analog a : {Analog::Pm1HeaterC, Analog::Pm2HeaterC, Analog::Pm3HeaterC}) {
    in.analog[at(a)] = 300.0;
  }
  return in;
}

OutputBits request(std::initializer_list<Output> outputs) {
  OutputBits bits{};
  for (const Output o : outputs) bits[at(o)] = true;
  return bits;
}

Interlocks specTable() { return Interlocks(loadInterlocks(ALDEX_INTERLOCKS_YAML)); }

// Each output alone, from rest. Returns the ID that blocked it, 0 if it turned on.
int tryAlone(const InterlockInputs& in, Output o) {
  Interlocks interlocks = specTable();
  const bool on = interlocks.apply(in, request({o}))[at(o)];
  EXPECT_EQ(on, interlocks.blockedBy(o) == 0);
  return interlocks.blockedBy(o);
}

struct Pm {
  Output gate;
  Output ald1;
  Output ald2;
  Output heater;
  Analog torr;
  Analog heaterC;
};
constexpr std::array<Pm, 3> kPms{{
    {Output::Pm1Gate, Output::Pm1Ald1, Output::Pm1Ald2, Output::Pm1Heater, Analog::Pm1Torr,
     Analog::Pm1HeaterC},
    {Output::Pm2Gate, Output::Pm2Ald1, Output::Pm2Ald2, Output::Pm2Heater, Analog::Pm2Torr,
     Analog::Pm2HeaterC},
    {Output::Pm3Gate, Output::Pm3Ald1, Output::Pm3Ald2, Output::Pm3Heater, Analog::Pm3Torr,
     Analog::Pm3HeaterC},
}};
struct LoadLock {
  Output door;
  Output gate;
  Analog torr;
};
constexpr std::array<LoadLock, 2> kLoadLocks{{
    {Output::LlaDoor, Output::LlaGate, Analog::LlaTorr},
    {Output::LlbDoor, Output::LlbGate, Analog::LlbTorr},
}};
constexpr std::array<Output, 5> kTmGates{Output::Pm1Gate, Output::Pm2Gate, Output::Pm3Gate,
                                         Output::LlaGate, Output::LlbGate};

// Neither can turn on while the other is on, in both orders, and not both at once either.
void expectNeverTogether(Output a, Output b, int id) {
  SCOPED_TRACE(std::to_string(at(a)) + " and " + std::to_string(at(b)));
  for (const auto& [first, second] : {std::pair{a, b}, std::pair{b, a}}) {
    Interlocks interlocks = specTable();
    InterlockInputs in = safeInputs();
    ASSERT_TRUE(interlocks.apply(in, request({first}))[at(first)]);
    // The limit switch has not moved yet: the command alone has to block.
    const OutputBits commanded = interlocks.apply(in, request({first, second}));
    EXPECT_TRUE(commanded[at(first)]) << "the one that is already open stays";
    EXPECT_FALSE(commanded[at(second)]);
    EXPECT_EQ(interlocks.blockedBy(second), id);
    // Commanded shut, but the switch does not say closed yet.
    in.closed[at(first)] = false;
    (void)interlocks.apply(in, request({}));
    EXPECT_FALSE(interlocks.apply(in, request({second}))[at(second)]);
    in.closed[at(first)] = true;
    EXPECT_TRUE(interlocks.apply(in, request({second}))[at(second)]);
  }
  Interlocks interlocks = specTable();
  const OutputBits both = interlocks.apply(safeInputs(), request({a, b}));
  EXPECT_FALSE(both[at(a)]);
  EXPECT_FALSE(both[at(b)]);
}

std::string withCrc(const std::string& body) {
  std::ostringstream text;
  text << "crc32: " << crc32(body) << '\n' << body;
  return text.str();
}

}  // namespace

// PLC-01 scan engine
TEST_F(PLC01, InputsStayFixedDuringOneScan) {
  write("PM1.Gate.Open", 1);
  PlantOutputs sensors;
  plc_->readInputs(sensors);
  sensors.chamberTorr = 5.0;  // the plant changes while the logic runs
  plc_->execute();
  EXPECT_TRUE(plc_->outputs().gateOpen);
  EXPECT_NEAR(read("PM1.Chamber.Pressure"), 0.02, 1e-6);

  plc_->readInputs(sensors);
  plc_->execute();
  EXPECT_FALSE(plc_->outputs().gateOpen);
  EXPECT_NEAR(read("PM1.Chamber.Pressure"), 5.0, 1e-6);
}
TEST_F(PLC01, OutputsReachThePlantOnceAtScanEnd) {
  write("PM1.Heater.TempSV", 300.0);
  write("PM1.Gate.Open", 1);
  plc_->readInputs(plant_.read());
  EXPECT_FALSE(plc_->outputs().heaterOn);
  plc_->execute();
  // The image is complete, but the plant has not been written.
  EXPECT_TRUE(plc_->outputs().heaterOn);
  EXPECT_TRUE(plc_->outputs().gateOpen);
  plant_.step();
  EXPECT_DOUBLE_EQ(plant_.read().heaterC, 25.0);
  EXPECT_TRUE(plant_.read().gateClosed);

  plc_->scan(plant_);
  plant_.step();
  EXPECT_DOUBLE_EQ(plant_.read().heaterC, 300.0);
  EXPECT_FALSE(plant_.read().gateClosed);
}
TEST_F(PLC01, CommandWrittenAfterAScanCountsInTheNextOne) {
  scans(1);
  write("PM1.Gate.Open", 1);
  EXPECT_FALSE(plc_->outputs().gateOpen);
  scans(1);
  EXPECT_TRUE(plc_->outputs().gateOpen);
}
TEST_F(PLC01, OverrunIsCounted) {
  constexpr std::int64_t kMs = ScanStats::kPeriodNs;
  ScanStats stats;
  stats.record(0, 0, kMs);  // exactly 1 ms is still on time
  EXPECT_EQ(stats.summary().overruns, 0U);
  EXPECT_EQ(stats.summary().deadlineMisses, 0U);
  stats.record(kMs, kMs, 2 * kMs + 1);
  EXPECT_EQ(stats.summary().overruns, 1U);
  EXPECT_EQ(stats.summary().deadlineMisses, 1U);
}
TEST_F(PLC01, LateStartMissesTheDeadlineWithoutAnOverrun) {
  constexpr std::int64_t kMs = ScanStats::kPeriodNs;
  ScanStats stats;
  stats.record(0, 900'000, kMs + 1);  // woke up 0.9 ms late, ran for 0.1 ms
  EXPECT_EQ(stats.summary().overruns, 0U);
  EXPECT_EQ(stats.summary().deadlineMisses, 1U);
}
TEST_F(PLC01, JitterIsTheDistanceFromOneMillisecond) {
  ScanStats stats;
  stats.record(0, 0, 10'000);
  EXPECT_DOUBLE_EQ(stats.summary().jitterMaxUs, 0.0);  // one scan has no interval yet
  stats.record(1'000'000, 1'030'000, 1'040'000);       // 1.03 ms after the first
  stats.record(2'000'000, 2'010'000, 2'020'000);       // 0.98 ms after the second
  EXPECT_DOUBLE_EQ(stats.summary().jitterP50Us, 20.0);
  EXPECT_DOUBLE_EQ(stats.summary().jitterP99Us, 30.0);
  EXPECT_DOUBLE_EQ(stats.summary().jitterMaxUs, 30.0);
}
TEST_F(PLC01, StatisticsCoverTheWindowButTheWorstCaseIsKept) {
  ScanStats stats(100);
  stats.record(0, 0, 500'000);  // the slowest scan, 100 scans before the end
  for (std::int64_t i = 1; i <= 100; ++i) {
    const std::int64_t start = i * ScanStats::kPeriodNs;
    stats.record(start, start, start + i * 1000);  // 1 to 100 us
  }
  const ScanSummary s = stats.summary();
  EXPECT_EQ(s.scans, 101U);
  EXPECT_DOUBLE_EQ(s.execMeanUs, 50.5);
  EXPECT_DOUBLE_EQ(s.execP95Us, 95.0);
  EXPECT_DOUBLE_EQ(s.execP99Us, 99.0);
  EXPECT_DOUBLE_EQ(s.execMaxUs, 500.0);
}

// PLC-02 function blocks
TEST(PLC02, TonTurnsOnAfterPresetTime) {
  Ton ton(3);
  EXPECT_EQ(trace(ton, "0111110"), "0000110");  // on at the 2nd scan, so Q at the 5th: 3 ms later
  Ton shortest(1);
  EXPECT_EQ(trace(shortest, "11"), "01");
}
TEST(PLC02, TonShowsElapsedTimeUpToThePreset) {
  Ton ton(3);
  for (const int et : {0, 1, 2, 3, 3}) EXPECT_EQ(ton.execute(true).etMs, et);
}
TEST(PLC02, TonRestartsWhenInputDrops) {
  Ton ton(3);
  EXPECT_EQ(trace(ton, "111"), "000");
  EXPECT_EQ(ton.execute(false).etMs, 0);
  EXPECT_EQ(trace(ton, "1111"), "0001");  // the full preset again
  EXPECT_EQ(trace(ton, "01"), "00");
}
TEST(PLC02, TofHoldsOutputForPresetTime) {
  Tof tof(3);
  EXPECT_EQ(trace(tof, "0010000"), "0011110");  // off at the 4th scan, Q off 3 ms later
  EXPECT_EQ(trace(tof, "1"), "1");
}
TEST(PLC02, TofRestartsWhenInputReturns) {
  Tof tof(3);
  EXPECT_EQ(trace(tof, "10010000"), "11111110");
  EXPECT_EQ(tof.execute(false).etMs, 3);
  EXPECT_EQ(tof.execute(true).etMs, 0);
  EXPECT_EQ(tof.execute(false).etMs, 0);
  EXPECT_EQ(tof.execute(false).etMs, 1);
}
TEST(PLC02, RisingEdgeLastsOneScan) {
  RTrig edge;
  EXPECT_EQ(pulses(edge, "0111011"), "0100010");
  RTrig onAtStart;
  EXPECT_EQ(pulses(onAtStart, "11"), "10");
}
TEST(PLC02, FallingEdgeLastsOneScan) {
  FTrig edge;
  EXPECT_EQ(pulses(edge, "0011000101"), "0000100010");
}
TEST(PLC02, CounterCountsEdgesNotScans) {
  Ctu counter(2);
  EXPECT_EQ(counter.execute(true, false).cv, 1);
  EXPECT_EQ(counter.execute(true, false).cv, 1);
  EXPECT_FALSE(counter.execute(false, false).q);
  EXPECT_TRUE(counter.execute(true, false).q);
  (void)counter.execute(false, false);
  EXPECT_EQ(counter.execute(true, false).cv, 3);  // goes on past PV, Q stays on
  EXPECT_TRUE(counter.execute(false, false).q);
}
TEST(PLC02, ResetWinsOverAnEdge) {
  Ctu counter(1);
  EXPECT_TRUE(counter.execute(true, false).q);
  (void)counter.execute(false, false);
  const CounterOut out = counter.execute(true, true);
  EXPECT_EQ(out.cv, 0);
  EXPECT_FALSE(out.q);
  EXPECT_EQ(counter.execute(true, false).cv, 0);  // that edge is used up
}
TEST(PLC02, DownCounterStopsAtZero) {
  Ctd counter(2);
  EXPECT_FALSE(counter.execute(false, true).q);
  EXPECT_EQ(counter.execute(true, false).cv, 1);
  EXPECT_EQ(counter.execute(true, false).cv, 1);
  (void)counter.execute(false, false);
  EXPECT_TRUE(counter.execute(true, false).q);
  (void)counter.execute(false, false);
  EXPECT_EQ(counter.execute(true, false).cv, 0);
  EXPECT_EQ(counter.execute(false, true).cv, 2);
}
TEST(PLC02, NonPositivePresetIsRejected) {
  for (const int preset : {0, -1}) {
    EXPECT_THROW(Ton{preset}, std::invalid_argument);
    EXPECT_THROW(Tof{preset}, std::invalid_argument);
    EXPECT_THROW(Ctu{preset}, std::invalid_argument);
    EXPECT_THROW(Ctd{preset}, std::invalid_argument);
  }
  EXPECT_NO_THROW(Ton{1});
}

// PLC-03 hard interlocks. IDs from the PMC spec, section 5.1
TEST(PLC03, EveryOutputTurnsOnAloneWhenSafe) {
  for (std::size_t o = 0; o < kOutputCount; ++o) {
    EXPECT_EQ(tryAlone(safeInputs(), static_cast<Output>(o)), 0) << o;
  }
}
TEST(PLC03, Il02BlocksLoadLockDoorAndGateTogether) {
  for (const LoadLock& ll : kLoadLocks) expectNeverTogether(ll.door, ll.gate, 2);
  // The door of one load lock and the gate of the other may be open together.
  Interlocks interlocks = specTable();
  const OutputBits on = interlocks.apply(safeInputs(), request({Output::LlaDoor, Output::LlbGate}));
  EXPECT_TRUE(on[at(Output::LlaDoor)] && on[at(Output::LlbGate)]);
}
TEST(PLC03, Il03BlocksLoadLockGateAbove100mTorr) {
  for (const LoadLock& ll : kLoadLocks) {
    InterlockInputs in = safeInputs();
    in.analog[at(ll.torr)] = 0.0999;
    EXPECT_EQ(tryAlone(in, ll.gate), 0);
    for (const double torr : {0.1, 760.0, std::numeric_limits<double>::quiet_NaN()}) {
      in.analog[at(ll.torr)] = torr;
      EXPECT_EQ(tryAlone(in, ll.gate), 3) << torr;
      EXPECT_EQ(tryAlone(in, ll.door), 0) << torr;
    }
  }
}
TEST(PLC03, Il05BlocksPmGateOnPressureOrOpenAldValve) {
  for (const Pm& pm : kPms) {
    InterlockInputs in = safeInputs();
    in.analog[at(pm.torr)] = 0.1;  // equal to the TM
    EXPECT_EQ(tryAlone(in, pm.gate), 0);
    in.analog[at(pm.torr)] = 0.1001;
    EXPECT_EQ(tryAlone(in, pm.gate), 5);
    in = safeInputs();
    in.analog[at(Analog::TmTorr)] = std::numeric_limits<double>::quiet_NaN();
    EXPECT_EQ(tryAlone(in, pm.gate), 5);

    for (const Output ald : {pm.ald1, pm.ald2}) {
      in = safeInputs();
      in.closed[at(ald)] = false;
      EXPECT_EQ(tryAlone(in, pm.gate), 5);
      // Commanded in the same scan: the valve is free to open, the gate is not.
      Interlocks interlocks = specTable();
      OutputBits on = interlocks.apply(safeInputs(), request({pm.gate, ald}));
      EXPECT_TRUE(on[at(ald)]);
      EXPECT_FALSE(on[at(pm.gate)]);
      // The gate was open first: still never both.
      interlocks = specTable();
      (void)interlocks.apply(safeInputs(), request({pm.gate}));
      on = interlocks.apply(safeInputs(), request({pm.gate, ald}));
      EXPECT_FALSE(on[at(pm.gate)] && on[at(ald)]);
      EXPECT_EQ(interlocks.blockedBy(pm.gate), 5);
    }
  }
}
TEST(PLC03, Il07BlocksTmaAndH2oTogether) {
  for (const Pm& pm : kPms) expectNeverTogether(pm.ald1, pm.ald2, 7);
}
TEST(PLC03, Il09AllowsOnlyOneTmGate) {
  for (std::size_t a = 0; a < kTmGates.size(); ++a) {
    for (std::size_t b = a + 1; b < kTmGates.size(); ++b) {
      expectNeverTogether(kTmGates[a], kTmGates[b], 9);
    }
  }
}
TEST(PLC03, Il11BlocksHeaterWithoutHeaterOk) {
  for (const Pm& pm : kPms) {
    InterlockInputs in = safeInputs();
    in.analog[at(pm.heaterC)] = 449.9;
    EXPECT_EQ(tryAlone(in, pm.heater), 0);
    for (const double tempC : {450.0, 1000.0, std::numeric_limits<double>::quiet_NaN()}) {
      in.analog[at(pm.heaterC)] = tempC;
      EXPECT_EQ(tryAlone(in, pm.heater), 11) << tempC;
    }
  }
}
TEST(PLC03, OutputTurnsOffInTheScanWhereItsConditionFails) {
  Interlocks interlocks = specTable();
  InterlockInputs in = safeInputs();
  const OutputBits requested = request({Output::Pm1Heater, Output::LlaGate});
  ASSERT_EQ(interlocks.apply(in, requested), requested);
  in.analog[at(Analog::Pm1HeaterC)] = 450.0;
  in.analog[at(Analog::LlaTorr)] = 0.1;
  EXPECT_EQ(interlocks.apply(in, requested), OutputBits{});
}
TEST_F(PLC03Scan, BrokenHeaterSensorTurnsTheHeaterOff) {
  PlantOutputs sensors;
  plc_->readInputs(sensors);
  plc_->execute();
  ASSERT_TRUE(plc_->outputs().heaterOn);
  sensors.heaterSensorBreak = true;  // the reading still looks fine
  plc_->readInputs(sensors);
  plc_->execute();
  EXPECT_FALSE(plc_->outputs().heaterOn);
  EXPECT_EQ(read("PLC.Interlock.LastId"), 11);
}
TEST_F(PLC03Scan, StillBlocksWhenSoftInterlockIsBypassed) {
  write("PM1.Valve.ALD1.Open", 1);
  scans(2);
  ASSERT_FALSE(plant_.read().aldClosed[0]);
  write("PM1.Valve.ALD2.Open", 1);
  write("PM1.Gate.Open", 1);
  scans(5);
  EXPECT_FALSE(plant_.read().aldClosed[0]);
  EXPECT_TRUE(plant_.read().aldClosed[1]);
  EXPECT_TRUE(plant_.read().gateClosed);
}
TEST_F(PLC03Scan, RecordsWhichInterlockBlocked) {
  scans(1);
  EXPECT_EQ(read("PLC.Interlock.LastId"), 0);
  write("PM1.Valve.ALD1.Open", 1);
  scans(2);
  write("PM1.Gate.Open", 1);
  scans(1);
  EXPECT_EQ(read("PLC.Interlock.LastId"), 5);
  write("PM1.Gate.Open", 0);
  scans(3);
  EXPECT_EQ(read("PLC.Interlock.LastId"), 5);  // kept, so a slow reader still sees it
  write("PM1.Valve.ALD2.Open", 1);
  scans(1);
  EXPECT_EQ(read("PLC.Interlock.LastId"), 7);
}
TEST_F(PLC03Scan, BadTableStartsWithDangerousOutputsOff) {
  start(loadInterlocks("no_such_file.yaml"));
  write("PM1.Heater.TempSV", 300.0);
  write("PM1.Valve.ALD1.Open", 1);
  write("PM1.Gate.Open", 1);
  scans(5);
  EXPECT_DOUBLE_EQ(plant_.read().heaterC, 25.0);
  EXPECT_TRUE(plant_.read().gateClosed);
  EXPECT_TRUE(plant_.read().aldClosed[0]);
  EXPECT_EQ(read("PLC.Interlock.LastId"), Interlocks::kNoTable);
  EXPECT_DOUBLE_EQ(read("PM1.Heater.TempPV"), 25.0);  // the PLC itself keeps running
}
TEST(PLC03, ChangedTableFailsTheCrc) {
  EXPECT_EQ(crc32("123456789"), 0xCBF43926U);  // the check value of the standard CRC-32
  std::ifstream file(ALDEX_INTERLOCKS_YAML);
  std::string text(std::istreambuf_iterator<char>(file), {});
  ASSERT_TRUE(parseInterlocks(text).ok());
  EXPECT_GE(parseInterlocks(text).rules.size(), 15U);

  std::string crlf;  // a Windows checkout of the same file
  for (const char c : text) {
    if (c == '\n') crlf += '\r';
    crlf += c;
  }
  EXPECT_TRUE(parseInterlocks(crlf).ok());

  text.replace(text.find("450 }"), 3, "950");
  const InterlockTable changed = parseInterlocks(text);
  ASSERT_FALSE(changed.ok());
  EXPECT_NE(changed.errors[0].find("crc32"), std::string::npos) << changed.errors[0];
  Interlocks interlocks(changed);
  EXPECT_EQ(interlocks.apply(safeInputs(), request({Output::Pm1Heater})), OutputBits{});
  EXPECT_EQ(interlocks.blockedBy(Output::Pm1Heater), Interlocks::kNoTable);
}
TEST(PLC03, UnusableTablesAreRejected) {
  std::ifstream file(ALDEX_INTERLOCKS_YAML);
  std::string text(std::istreambuf_iterator<char>(file), {});
  const std::string good = text.substr(text.find('\n') + 1);
  ASSERT_TRUE(parseInterlocks(withCrc(good)).ok());
  const std::vector<std::string> badRules{
      "{ id: 0, output: PM1.Gate, closed: [PM1.ALD1] }",
      "{ output: PM1.Gate, closed: [PM1.ALD1] }",
      "{ id: 40000, output: PM1.Gate, closed: [PM1.ALD1] }",
      "{ id: 5, output: PM9.Gate, closed: [PM1.ALD1] }",
      "{ id: 5, output: PM1.Gate }",
      "{ id: 5, output: PM1.Gate, closed: [] }",
      "{ id: 5, output: PM1.Gate, closed: [PM1.Gate] }",
      "{ id: 5, output: PM1.Gate, closed: [PM1.Heater] }",
      "{ id: 5, output: PM1.Gate, closed: PM1.ALD1 }",
      "{ id: 5, output: PM1.Gate, clsoed: [PM1.ALD1], below: { PM1.Pressure: 1 } }",
      "{ id: 5, output: PM1.Gate, below: { PM1.Pressure: .nan } }",
      "{ id: 5, output: PM1.Gate, below: { PM1.Pressure: 1, TM.Pressure: 1 } }",
      "{ id: 5, output: PM1.Gate, below: { PM1.Presure: 1 } }",
      "{ id: 5, output: PM1.Gate, not_above: { PM1.Pressure: 0.1 } }",
      "just text",
  };
  for (const std::string& rule : badRules) {
    std::string body = good;
    body.append("  - ").append(rule).append("\n");
    EXPECT_FALSE(parseInterlocks(withCrc(body)).ok()) << rule;
  }
  // A row that got lost leaves an output nobody guards.
  std::string unguarded = good;
  const std::size_t row = unguarded.find("  - { id: 11, output: PM2.Heater");
  unguarded.erase(row, unguarded.find('\n', row) + 1 - row);
  EXPECT_FALSE(parseInterlocks(withCrc(unguarded)).ok());
  EXPECT_FALSE(parseInterlocks("").ok());
  EXPECT_FALSE(parseInterlocks(good).ok());
  EXPECT_FALSE(parseInterlocks(withCrc("rules: [\n")).ok());
  EXPECT_FALSE(parseInterlocks(withCrc("rules: {}\n")).ok());
}
TEST(PLC03, OutputWithoutARuleNeverTurnsOn) {
  Interlocks interlocks{InterlockTable{}};
  EXPECT_EQ(interlocks.apply(safeInputs(), request({Output::Pm1Gate})), OutputBits{});
}
// The checks are written out here from the spec, not taken from the table.
TEST(PLC03, RandomCommandsNeverProduceForbiddenOutputs) {
  std::mt19937_64 rng(20261231);
  std::bernoulli_distribution coin(0.5);
  std::bernoulli_distribution rarely(0.05);
  std::uniform_real_distribution<double> lowTorr(0.0, 0.2);
  std::uniform_real_distribution<double> tempC(400.0, 500.0);
  Interlocks interlocks = specTable();
  InterlockInputs in = safeInputs();
  OutputBits requested{};
  std::array<int, kOutputCount> turnedOn{};

  for (int scan = 0; scan < 100'000; ++scan) {
    for (std::size_t o = 0; o < kOutputCount; ++o) {
      if (rarely(rng)) requested[o] = coin(rng);
    }
    for (std::size_t a = 0; a < at(Analog::Pm1HeaterC); ++a) {
      if (rarely(rng)) in.analog[a] = lowTorr(rng);
    }
    for (std::size_t a = at(Analog::Pm1HeaterC); a < kAnalogCount; ++a) {
      if (rarely(rng)) in.analog[a] = tempC(rng);
    }
    const OutputBits outputs = interlocks.apply(in, requested);
    const auto on = [&](Output o) { return outputs[at(o)]; };
    const auto torr = [&](Analog a) { return in.analog[at(a)]; };

    int gates = 0;
    for (const Output gate : kTmGates) gates += on(gate) ? 1 : 0;
    ASSERT_LE(gates, 1) << scan;
    for (const LoadLock& ll : kLoadLocks) {
      ASSERT_FALSE(on(ll.door) && on(ll.gate)) << scan;
      ASSERT_TRUE(!on(ll.gate) || torr(ll.torr) < 0.1) << scan;
    }
    for (const Pm& pm : kPms) {
      ASSERT_FALSE(on(pm.ald1) && on(pm.ald2)) << scan;
      ASSERT_FALSE(on(pm.gate) && (on(pm.ald1) || on(pm.ald2))) << scan;
      ASSERT_TRUE(!on(pm.gate) || torr(pm.torr) <= torr(Analog::TmTorr)) << scan;
      ASSERT_TRUE(!on(pm.heater) || torr(pm.heaterC) < 450.0) << scan;
    }
    for (std::size_t o = 0; o < kOutputCount; ++o) {
      ASSERT_TRUE(!outputs[o] || requested[o]) << "an interlock never turns an output on";
      ASSERT_EQ(interlocks.blockedBy(static_cast<Output>(o)) != 0, requested[o] && !outputs[o]);
      turnedOn[o] += outputs[o] ? 1 : 0;
      if (rarely(rng)) in.closed[o] = !outputs[o];  // the limit switches follow late
    }
  }
  // Without this, blocking everything would pass too.
  for (const int count : turnedOn) EXPECT_GT(count, 100);
}

// PLC-04 ALD pulse table
TEST(PLC04, PulseWidthIsWithinOneScan) {
  ALDEX_PLANNED("W3", "a 50 ms pulse is 50 ms, step edges on 1 ms scans");
}
TEST(PLC04, ChecksumMismatchIsRejected) {
  ALDEX_PLANNED("W3", "the table does not run and an alarm code is set");
}
TEST(PLC04, DoneIsSetAfterTargetCycles) { ALDEX_PLANNED("W3", "40 cycles, then the Done bit"); }
TEST(PLC04, AbortClosesAldValvesAndOpensPurge) {
  ALDEX_PLANNED("W3", "safe state within one scan");
}
TEST(PLC04, EachPulseIsRecorded) {
  ALDEX_PLANNED("W3",
                "table received, output on and off, limit switch times, width error, interlock ID");
}

// PLC-07 watchdog and gate feedback (PMC spec 5.2)
TEST(PLC07, ThreeOverrunsInARowTurnOutputsOff) {
  ALDEX_PLANNED("W3", "two overruns do not, the third sets PLC Fault");
}
TEST(PLC07, FaultNeedsCauseGoneAndReset) {
  ALDEX_PLANNED("W3", "neither one alone clears the fault");
}
TEST(GateFeedback, MissingOpenSensorAlarmsAfterTwoSeconds) {
  ALDEX_PLANNED("W3", "GV-FB-01 when the open sensor stays off for 2 s");
}
TEST(GateFeedback, OpenSensorWithoutOutputAlarmsAtOnce) {
  ALDEX_PLANNED("W3", "output off but sensor open is an immediate alarm");
}

// IPC-01 shared-memory IO image
TEST(IPC01, ReaderNeverSeesATornFrame) {
  ALDEX_PLANNED("W3", "seqlock under concurrent write; run with TSan");
}
TEST(IPC01, DeadPeerLeadsToSafeState) {
  ALDEX_PLANNED("W3", "heartbeat loss turns process outputs off");
}

// BBX-01 dump, BBX-02 first-out
TEST(BBX01, DumpHolds10sBeforeAnd2sAfterAlarm) {
  ALDEX_PLANNED("W3", "12,000 frames at 1 ms, alarm at frame 10,000");
}
TEST(BBX01, AlarmsInOneWindowShareOneDump) {
  ALDEX_PLANNED("W3", "a second alarm during capture does not start a new file");
}
TEST(BBX01, OldestDumpIsDeletedWhenDiskIsLow) { ALDEX_PLANNED("W3", "recording goes on"); }
TEST(BBX02, FirstSignalOutOfRangeRanksFirst) {
  ALDEX_PLANNED("W4", "heater break, then temperature, then pressure: heater is first");
}
TEST(BBX02, SignalsInTheSameScanShareFirstPlace) {
  ALDEX_PLANNED("W4", "a tie is reported as a tie");
}

// BBX-04 cause report
TEST(BBX04, TimelineRunsFromFirstSignalToSafeOutput) {
  ALDEX_PLANNED("W4", "first signal, alarm, interlock, safe output, each with its scan time");
}
TEST(BBX04, ReportNamesTheCommandInProgress) {
  ALDEX_PLANNED("W4", "the command ID in the frame leads back to the operator action");
}
TEST(BBX04, NoSignalOutOfRangeIsReportedAsUnknown) {
  ALDEX_PLANNED("W4", "the report does not guess a cause");
}
TEST(BBX04, FirstCauseMatchesTheInjectedFault) {
  ALDEX_PLANNED("W4", "E18: compared with the PLT-06 label for every fault type");
}
