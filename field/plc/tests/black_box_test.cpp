// Black box: the cut around an alarm (BBX-01), which signal went first (BBX-02) and the cause
// report (BBX-04).
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aldex/common/BlackBoxDump.hpp"
#include "aldex/common/CauseReport.hpp"
#include "aldex/common/IoMap.hpp"
#include "aldex/common/ScanFrame.hpp"
#include "aldex/common/StepTable.hpp"
#include "aldex/common/StepTableWords.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/BlackBoxRecorder.hpp"
#include "aldex/plc/CauseGrade.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/VirtualField.hpp"

using namespace aldex;
using common::ScanFrame;
using common::Stage;
using plant::FaultKind;
using plant::Part;

namespace {

namespace fs = std::filesystem;

constexpr std::int64_t kMsNs = 1'000'000;

// PM1 and the PLC as a PC drives them: 200 sccm per line, the throttle at the process position and
// pulses without end. No warm-up: a heater that heats up shows a fault as well.
class BlackBoxRun {
public:
  explicit BlackBoxRun(plant::FaultInjector faults = {}, std::uint64_t seed = 42)
      : field_(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
               plant::VirtualPlant(params(), seed, std::move(faults))) {
    for (const auto& [tag, value] : {std::pair{"PM1.Heater.TempSV", 300.0},
                                     {"PM1.MFC.A.FlowSV", 200.0},
                                     {"PM1.MFC.B.FlowSV", 200.0},
                                     {"PM1.Throttle.PositionSV", 38.0}}) {
      write(tag, value);
    }
    common::StepTable table;
    table.steps[0] = {.valves = common::kValveAld1 | kPurge, .durationMs = 50};
    table.steps[1] = {.valves = kPurge, .durationMs = 600};
    table.steps[2] = {.valves = common::kValveAld2 | kPurge, .durationMs = 50};
    table.steps[3] = {.valves = kPurge, .durationMs = 1'000};
    table.stepCount = 4;
    table.cycles = 1'000;
    table.checksum = common::stepTableChecksum(table);
    const auto words = common::toWords(table);
    const auto at = static_cast<std::size_t>(io_.map.at("PM1.Pulse.Table").addr);
    std::ranges::copy(words, field_.plc().memory().words().subspan(at).begin());
    write("PM1.Pulse.Start", 1.0);
  }

  static plant::PlantParams params() {
    plant::PlantParams p = plant::loadPlantParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML);
    p.transfer = plant::loadTransferParams(ALDEX_ROBOT_PARAMS_YAML);
    return p;
  }
  static common::ChamberFacts facts() { return plc::chamberFacts(params()); }

  void write(const char* tag, double value) {
    EXPECT_TRUE(common::storeTag(field_.plc().memory(), io_.map.at(tag), value)) << tag;
  }
  void runUntil(std::int64_t ms) {
    while (field_.nowNs() < ms * kMsNs) field_.scan();
  }
  [[nodiscard]] common::BlackBoxDump take() {
    common::BlackBoxDump dump;
    dump.alarm = field_.plc().blackBox().ready().value_or(0);
    dump.alarms = {{.number = 1, .module = "PM1", .code = "TEST-01", .text = "raised by hand"}};
    dump.frames.resize(plc::BlackBoxRecorder::kDumpFrames);
    dump.frames.resize(field_.plc().blackBox().take(dump.frames));
    return dump;
  }
  // Alarm 1 at this time, and the cut around it.
  [[nodiscard]] common::BlackBoxDump alarmAt(std::int64_t ms) {
    runUntil(ms);
    write("PC.Alarm.Number", 1.0);
    runUntil(ms + 2'000);
    return take();
  }
  [[nodiscard]] const plant::FaultInjector& faults() const { return field_.plant().faults(); }

private:
  static constexpr std::uint16_t kPurge = common::kValvePurgeA | common::kValvePurgeB;
  static common::IoMapResult load() {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    return common::loadIoMap(csv);
  }
  common::IoMapResult io_ = load();
  plc::VirtualField field_;
};

plant::FaultInjector inject(const std::vector<plant::FaultRequest>& requests) {
  plant::FaultInjector faults;
  for (const plant::FaultRequest& r : requests) {
    EXPECT_EQ(faults.inject(r, 0), plant::FaultError::None);
  }
  return faults;
}

std::vector<std::string> causesOfRank(const common::CauseReport& report, int rank) {
  std::vector<std::string> causes;
  for (const common::Suspect& s : report.suspects) {
    if (s.rank == rank) causes.push_back(s.cause);
  }
  return causes;
}

// An empty folder that goes away with the test.
class Folder {
public:
  Folder()
      : path_(fs::path(::testing::TempDir()) /
              ("aldex_dumps_" +
               std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()))) {
    fs::remove_all(path_);
  }
  Folder(const Folder&) = delete;
  Folder& operator=(const Folder&) = delete;
  Folder(Folder&&) = delete;
  Folder& operator=(Folder&&) = delete;
  ~Folder() {
    std::error_code ignored;
    fs::remove_all(path_, ignored);
  }
  [[nodiscard]] const fs::path& path() const { return path_; }

private:
  fs::path path_;
};

common::BlackBoxDump smallDump() {
  common::BlackBoxDump dump{
      .run = "time_mode=virtual speed=1x seed=42",
      .alarm = 7,
      .alarms = {{.number = 7, .module = "PM1", .code = "FDC-MP-01", .text = "pulse missing"}},
      .commands = {{.number = 3, .requestId = 70'000, .module = "PM1", .command = "RUN"}},
      .frames = {}};
  for (int i = 0; i < 5; ++i) {
    ScanFrame f;
    f.ms = 12'345 + i;
    f.heaterC = 300.25F;
    f.bits = common::kHeaterOn | common::kAld1Closed;
    f.alarm = i < 2 ? std::int16_t{0} : std::int16_t{7};
    f.chamberCommand = 3;
    dump.frames.push_back(f);
  }
  return dump;
}

}  // namespace

// --- BBX-01 ---

TEST(BBX01, DumpHolds10sBeforeAnd2sAfterAlarm) {
  const auto recorder = std::make_unique<plc::BlackBoxRecorder>();
  ScanFrame frame;
  for (frame.ms = 1; frame.ms <= 30'000; ++frame.ms) {
    if (frame.ms == 20'001) frame.alarm = 1;
    EXPECT_FALSE(frame.ms <= 22'000 && recorder->ready()) << frame.ms;
    recorder->push(frame);
    if (recorder->ready()) break;
  }
  std::vector<ScanFrame> dump(plc::BlackBoxRecorder::kDumpFrames);
  ASSERT_EQ(recorder->take(dump), 12'000U);
  EXPECT_FALSE(recorder->ready());
  for (std::size_t i = 0; i < dump.size(); ++i) {
    ASSERT_EQ(dump[i].ms, 10'001 + static_cast<std::int64_t>(i));
    ASSERT_EQ(dump[i].alarm != 0, i >= 10'000) << i;
  }
}

// The PC takes the cut between two scans of its choice, and the recording goes on meanwhile.
TEST(BBX01, CutTakenLateIsStillTheSame) {
  for (const int late : {0, 9, 1'000, 1'001}) {
    const auto recorder = std::make_unique<plc::BlackBoxRecorder>();
    ScanFrame frame;
    for (frame.ms = 1; frame.ms <= 22'000 + late; ++frame.ms) {
      frame.alarm = frame.ms > 20'000 ? 1 : 0;
      recorder->push(frame);
    }
    std::vector<ScanFrame> dump(plc::BlackBoxRecorder::kDumpFrames);
    // Later than the slack only the oldest frame is gone.
    ASSERT_EQ(recorder->take(dump), late > 1'000 ? 11'999U : 12'000U);
    EXPECT_EQ(dump[0].ms, late > 1'000 ? 10'002 : 10'001);
  }
}

TEST(BBX01, AlarmSoonAfterTheStartGivesAShorterDump) {
  const auto recorder = std::make_unique<plc::BlackBoxRecorder>();
  ScanFrame frame;
  for (frame.ms = 1; frame.ms <= 2'500; ++frame.ms) {
    frame.alarm = frame.ms > 500 ? 1 : 0;
    recorder->push(frame);
  }
  std::vector<ScanFrame> dump(plc::BlackBoxRecorder::kDumpFrames);
  ASSERT_EQ(recorder->take(dump), 2'500U);
  EXPECT_EQ(dump[0].ms, 1);
}

TEST(BBX01, AlarmsInOneWindowShareOneDump) {
  const auto recorder = std::make_unique<plc::BlackBoxRecorder>();
  std::vector<std::pair<std::int64_t, std::int16_t>> cuts;
  std::vector<ScanFrame> dump(plc::BlackBoxRecorder::kDumpFrames);
  ScanFrame frame;
  for (frame.ms = 1; frame.ms <= 30'000; ++frame.ms) {
    if (frame.ms == 10'000) frame.alarm = 1;
    if (frame.ms == 11'999) frame.alarm = 2;  // the last frame of the first cut
    if (frame.ms == 12'000) frame.alarm = 3;  // the first one after it
    recorder->push(frame);
    if (const auto alarm = recorder->ready()) {
      const std::size_t length = recorder->take(dump);
      cuts.emplace_back(dump[length - 1].ms, *alarm);
    }
  }
  EXPECT_EQ(cuts, (std::vector<std::pair<std::int64_t, std::int16_t>>{{11'999, 1}, {13'999, 3}}));
}

TEST(BBX01, CutThatHasBegunIsNotLostAtTheEndOfTheRun) {
  const auto recorder = std::make_unique<plc::BlackBoxRecorder>();
  recorder->finish();
  EXPECT_FALSE(recorder->ready());
  for (std::int64_t ms = 1; ms <= 30; ++ms) {
    ScanFrame frame;
    frame.ms = ms;
    frame.alarm = ms > 20 ? 1 : 0;
    recorder->push(frame);
  }
  recorder->finish();
  std::vector<ScanFrame> dump(plc::BlackBoxRecorder::kDumpFrames);
  EXPECT_EQ(recorder->take(dump), 30U);
}

// Every scan of the real PLC is one frame, and the alarm number comes from the PC's register.
TEST(BBX01, PlcRecordsItsImageEveryScan) {
  BlackBoxRun run;
  const common::BlackBoxDump dump = run.alarmAt(12'000);
  ASSERT_EQ(dump.frames.size(), 12'000U);
  EXPECT_EQ(dump.frames[9'999].alarm, 0);
  EXPECT_EQ(dump.frames[10'000].alarm, 1);
  for (std::size_t i = 1; i < dump.frames.size(); ++i) {
    ASSERT_EQ(dump.frames[i].ms, dump.frames[i - 1].ms + 1);
  }
  const ScanFrame& last = dump.frames.back();
  EXPECT_EQ(last.ms, 14'000);
  EXPECT_EQ(last.heaterSetC, 300.0F);
  EXPECT_EQ(last.heaterDuty, 1.0F);
  EXPECT_GT(last.heaterC, 50.0F);
  EXPECT_NEAR(last.chamberTorr, 1.0, 0.05);
  EXPECT_EQ(last.throttlePct, 38.0F);
  EXPECT_EQ(last.mfcSetSccm, (std::array{200.0F, 200.0F}));
  EXPECT_TRUE(last.has(common::kHeaterOn));
  EXPECT_TRUE(last.has(common::kGateClosed));
  EXPECT_EQ(last.pulseState, 1);
  EXPECT_EQ(last.pulseCycle, 13'999 / 1'700);
}

TEST(BBX01, FileGivesBackTheSameDump) {
  const Folder folder;
  const common::BlackBoxDump dump = smallDump();
  common::DumpStore store(folder.path());
  const fs::path base = store.save(dump, "text", "{}");
  EXPECT_EQ(base.filename(), "NOLOT_FDC-MP-01_000012.347");  // the time of the alarm
  const common::BlackBoxDump back = common::readDump(base.string() + ".bin");
  EXPECT_EQ(back.run, dump.run);
  EXPECT_EQ(back.alarm, 7);
  ASSERT_EQ(back.alarms.size(), 1U);
  EXPECT_EQ(back.alarms[0].text, "pulse missing");
  ASSERT_EQ(back.commands.size(), 1U);
  EXPECT_EQ(back.commands[0].requestId, 70'000U);
  ASSERT_EQ(back.frames.size(), 5U);
  EXPECT_EQ(back.frames[4].ms, 12'349);
  EXPECT_EQ(back.frames[4].heaterC, 300.25F);
  EXPECT_EQ(back.frames[4].bits, dump.frames[4].bits);

  // Another run has an alarm at the same simulation time.
  EXPECT_EQ(store.save(dump, "text", "{}").filename(), "NOLOT_FDC-MP-01_000012.347-2");

  fs::resize_file(base.string() + ".bin", 200);
  EXPECT_THROW((void)common::readDump(base.string() + ".bin"), std::runtime_error);
  EXPECT_THROW((void)common::readDump(base.string() + ".txt"), std::runtime_error);
}

TEST(BBX01, OldestDumpIsDeletedWhenDiskIsLow) {
  const Folder folder;
  const auto count = [&](std::string_view extension) {
    return std::ranges::count_if(fs::directory_iterator(folder.path()), [&](const auto& entry) {
      return entry.path().extension() == extension;
    });
  };
  // Room for three dumps and nothing else.
  common::DumpStore store(folder.path(), [&](const fs::path&) -> std::uintmax_t {
    return count(".bin") < 3 ? 2 * common::DumpStore::kReserveBytes : 0;
  });
  common::BlackBoxDump dump = smallDump();
  std::vector<fs::path> saved;
  for (int i = 0; i < 3; ++i) {
    for (ScanFrame& f : dump.frames) f.ms += 1'000;
    saved.push_back(store.save(dump, "text", "{}"));
    // In the order of writing, whatever the clock of the file system can tell apart.
    fs::last_write_time(saved.back().string() + ".bin",
                        fs::file_time_type::clock::now() - std::chrono::hours(10 - i));
  }
  std::ofstream(folder.path() / "notes.bin") << "not a dump";
  fs::last_write_time(folder.path() / "notes.bin",
                      fs::file_time_type::clock::now() - std::chrono::hours(99));

  for (ScanFrame& f : dump.frames) f.ms += 1'000;
  const fs::path newest = store.save(dump, "text", "{}");
  EXPECT_TRUE(fs::exists(folder.path() / "notes.bin"));
  for (const char* extension : {".bin", ".txt", ".json"}) {
    EXPECT_FALSE(fs::exists(saved[0].string() + extension)) << extension;
    EXPECT_TRUE(fs::exists(saved[2].string() + extension)) << extension;
    EXPECT_TRUE(fs::exists(newest.string() + extension)) << extension;
  }
}

// --- BBX-02 ---

TEST(BBX02, FirstSignalOutOfRangeRanksFirst) {
  // The heater wire breaks, the temperature falls out of its band, then the pump stops.
  BlackBoxRun run(inject({{.kind = FaultKind::HeaterOpen, .startNs = 205'000 * kMsNs},
                          {.kind = FaultKind::PumpStop, .startNs = 210'000 * kMsNs}}));
  const common::BlackBoxDump dump = run.alarmAt(211'000);
  const auto deviations = common::findDeviations(dump.frames, BlackBoxRun::facts());
  std::vector<std::string> signals;
  signals.reserve(deviations.size());
  for (const common::Deviation& d : deviations) signals.push_back(d.signal);
  EXPECT_EQ(signals,
            (std::vector<std::string>{"PM1 heat balance", "PM1 temperature", "PM1 gas balance"}));
  const common::CauseReport report = common::explain(dump, BlackBoxRun::facts());
  EXPECT_EQ(causesOfRank(report, 1), std::vector<std::string>{"HEATER_OPEN"});
  EXPECT_EQ(causesOfRank(report, 2), std::vector<std::string>{"PUMP_STOP"});
}

TEST(BBX02, SignalsInTheSameScanShareFirstPlace) {
  std::vector<ScanFrame> frames(100);
  for (std::size_t i = 0; i < frames.size(); ++i) {
    frames[i].ms = static_cast<std::int64_t>(i) + 1;
    frames[i].bits = common::kAld1Closed | common::kAld2Closed;
    if (i >= 50) frames[i].bits |= common::kSensorBreak | common::kVtmTimeout;
    if (i >= 60) frames[i].bits |= common::kAtmTimeout;
  }
  const common::CauseReport report =
      common::explain({.run = {}, .alarm = 0, .alarms = {}, .commands = {}, .frames = frames},
                      BlackBoxRun::facts());
  EXPECT_EQ(causesOfRank(report, 1),
            (std::vector<std::string>{"SENSOR_OPEN", "ROBOT_TIMEOUT VTM"}));
  EXPECT_TRUE(causesOfRank(report, 2).empty());
  EXPECT_EQ(causesOfRank(report, 3), std::vector<std::string>{"ROBOT_TIMEOUT EFEM"});
  EXPECT_NE(common::toText(report).find("1. SENSOR_OPEN (PM1 temperature sensor) - tied"),
            std::string::npos);
}

// --- BBX-04 ---

TEST(BBX04, TimelineRunsFromFirstSignalToSafeOutput) {
  // 450 C and more on the sensor: the hard interlock turns the heater off in the next scan.
  BlackBoxRun run(
      inject({{.kind = FaultKind::SensorOffset, .startNs = 11'000 * kMsNs, .strength = 450.0}}));
  const common::CauseReport report = common::explain(run.alarmAt(11'500), BlackBoxRun::facts());
  std::vector<std::pair<Stage, std::int64_t>> stages;
  stages.reserve(report.timeline.size());
  for (const common::TimelineEntry& e : report.timeline) stages.emplace_back(e.stage, e.ms);
  ASSERT_EQ(stages, (std::vector<std::pair<Stage, std::int64_t>>{{Stage::Signal, 11'001},
                                                                 {Stage::Interlock, 11'001},
                                                                 {Stage::SafeOutput, 11'001},
                                                                 {Stage::Alarm, 11'501}}));
  const std::string text = common::toText(report);
  EXPECT_NE(text.find("-0.500   +0.000  SAFE_OUTPUT heater off"), std::string::npos) << text;
  EXPECT_NE(text.find("0.000   +0.500  ALARM       PM1 TEST-01 raised by hand"), std::string::npos)
      << text;
}

TEST(BBX04, ReportNamesTheCommandInProgress) {
  BlackBoxRun run;
  run.write("PM1.Command.Number", 3.0);
  run.write("TMC.Command.Number", 4.0);
  common::BlackBoxDump dump = run.alarmAt(3'000);
  dump.commands = {{.number = 3, .requestId = 70'000, .module = "PM1", .command = "RUN"},
                   {.number = 4, .requestId = 70'001, .module = "TMC", .command = "PUMP LLB"}};
  common::CauseReport report = common::explain(dump, BlackBoxRun::facts());
  EXPECT_EQ(report.command, "PM1 RUN");
  EXPECT_EQ(report.requestId, 70'000U);
  // The alarm of a robot has nothing to do with the recipe in PM1.
  dump.alarms[0].module = "VTM";
  report = common::explain(dump, BlackBoxRun::facts());
  EXPECT_EQ(report.command, "TMC PUMP LLB");
  EXPECT_NE(common::toJson(report).find("\"request_id\": 70001"), std::string::npos);
}

TEST(BBX04, NoSignalOutOfRangeIsReportedAsUnknown) {
  for (const std::uint64_t seed : {1U, 42U}) {
    BlackBoxRun run({}, seed);
    // Warming up at full power, and at the setpoint.
    for (const std::int64_t ms : {12'000, 200'000}) {
      const common::CauseReport report = common::explain(run.alarmAt(ms), BlackBoxRun::facts());
      EXPECT_TRUE(report.suspects.empty()) << report.suspects.front().cause << " seed " << seed;
      ASSERT_EQ(report.timeline.size(), 1U);
      EXPECT_EQ(report.timeline[0].stage, Stage::Alarm);
      EXPECT_NE(common::toText(report).find("unknown: no signal names a cause"), std::string::npos);
      run.write("PC.Alarm.Number", 0.0);
    }
  }
}

// Every pattern of too high and too low. Nobody can measure a chamber exactly.
std::vector<common::ChamberFacts> factsOffBy(double share) {
  std::vector<common::ChamberFacts> all;
  for (unsigned pattern = 0; pattern < 32; ++pattern) {
    const auto factor = [&](unsigned bit) {
      return (pattern & (1U << bit)) != 0 ? 1.0 + share : 1.0 - share;
    };
    common::ChamberFacts facts = BlackBoxRun::facts();
    facts.heaterPowerW *= factor(0);
    facts.heatCapacityJPerK *= factor(1);
    facts.heatResistanceKPerW *= factor(2);
    facts.volumeL *= factor(3);
    for (auto& p : facts.pumping) p.litersPerS *= factor(4);
    all.push_back(std::move(facts));
  }
  return all;
}

TEST(BBX04, FactsThatAreFivePercentOffBlameNoHealthyPart) {
  BlackBoxRun run({});
  for (const std::int64_t ms : {12'000, 200'000}) {
    const common::BlackBoxDump dump = run.alarmAt(ms);
    for (const common::ChamberFacts& facts : factsOffBy(0.05)) {
      const common::CauseReport report = common::explain(dump, facts);
      ASSERT_TRUE(report.suspects.empty()) << common::toText(report);
    }
    run.write("PC.Alarm.Number", 0.0);
  }
}

// PID keeps the temperature, so only the balance shows a worn heater: the hardest one to keep.
TEST(BBX04, FactsThatAreFivePercentOffStillShowTheFault) {
  for (const plant::FaultRequest& fault :
       {plant::FaultRequest{.kind = FaultKind::HeaterWorn,
                            .startNs = 191'000 * kMsNs,
                            .strength = plant::kWornHeaterLoss},
        plant::FaultRequest{.kind = FaultKind::PumpStop, .startNs = 191'000 * kMsNs},
        plant::FaultRequest{
            .kind = FaultKind::Leak, .startNs = 191'000 * kMsNs, .strength = 100.0}}) {
    BlackBoxRun run(inject({fault}));
    const common::BlackBoxDump dump = run.alarmAt(199'000);
    for (const common::ChamberFacts& facts : factsOffBy(0.05)) {
      const common::CauseReport report = common::explain(dump, facts);
      ASSERT_EQ(plc::grade(report, run.faults().labels()), plc::Grade::First)
          << plc::causeName(run.faults().labels()[0]) << '\n'
          << common::toText(report);
    }
  }
}

// E18 in small: every kind once, with the alarm raised by hand 6 s after the fault. How often it is
// right with other strengths, other moments and the real alarms is measured by `make exp E=E18`.
TEST(BBX04, FirstCauseMatchesTheInjectedFault) {
  struct Case {
    plant::FaultRequest fault;
    plc::Grade expected = plc::Grade::First;
  };
  using plc::Grade;
  std::vector<Case> cases{
      {{.kind = FaultKind::HeaterOpen}},
      {{.kind = FaultKind::HeaterWorn, .strength = plant::kWornHeaterLoss}},
      {{.kind = FaultKind::SensorOpen}},
      {{.kind = FaultKind::SensorOffset, .strength = -2.0}},
      {{.kind = FaultKind::ValveStuckOpen, .part = Part::Ald1}},
      {{.kind = FaultKind::ValveStuckOpen, .part = Part::Ald2}},
      {{.kind = FaultKind::ValveStuckClosed, .part = Part::Ald1}},
      {{.kind = FaultKind::ValveStuckClosed, .part = Part::Ald2}},
      {{.kind = FaultKind::ValveSlow, .part = Part::Ald1, .strength = 5.0}},
      {{.kind = FaultKind::ValveSlow, .part = Part::Ald2, .strength = 5.0}},
      // No flow meter and the same flow in both lines: the signals cannot tell which one.
      {{.kind = FaultKind::MfcBlocked, .part = Part::MfcA, .strength = 0.3}, Grade::Tied},
      {{.kind = FaultKind::MfcBlocked, .part = Part::MfcB, .strength = 0.3}, Grade::Tied},
      {{.kind = FaultKind::Leak, .strength = 300.0}},
      {{.kind = FaultKind::PumpStop}},
  };
  ASSERT_EQ(cases.size(), plant::VirtualPlant::kVisibleFaults.size());
  for (Case& c : cases) {
    c.fault.startNs = 11'000 * kMsNs;
    BlackBoxRun run(inject({c.fault}));
    const common::CauseReport report = common::explain(run.alarmAt(17'000), BlackBoxRun::facts());
    EXPECT_EQ(plc::grade(report, run.faults().labels()), c.expected)
        << plc::causeName(run.faults().labels()[0]) << '\n'
        << common::toText(report);
  }
}

TEST(BBX04, RobotThatStandsStillIsNamed) {
  for (const auto& [module, tag] : {std::pair{plant::Module::Efem, "ATM.Theta.Target"},
                                    std::pair{plant::Module::Vtm, "VTM.Theta.Target"}}) {
    BlackBoxRun run(inject({{.kind = FaultKind::RobotTimeout, .module = module}}));
    run.write(tag, 90.0);
    const common::CauseReport report = common::explain(run.alarmAt(4'000), BlackBoxRun::facts());
    EXPECT_EQ(plc::grade(report, run.faults().labels()), plc::Grade::First)
        << common::toText(report);
  }
}

TEST(BBX04, GradeLooksAtTheFaultsBeforeTheAlarmOnly) {
  common::CauseReport report;
  report.alarmMs = 10;
  const auto labels = [](std::int64_t startMs) {
    return inject({{.kind = FaultKind::Leak, .startNs = startMs * kMsNs, .strength = 100.0}})
        .labels();
  };
  EXPECT_EQ(plc::grade(report, labels(5)), plc::Grade::Unknown);
  report.suspects = {{.rank = 1, .cause = "PUMP_STOP", .ms = 7, .signal = {}},
                     {.rank = 2, .cause = "LEAK", .ms = 8, .signal = {}}};
  EXPECT_EQ(plc::grade(report, labels(5)), plc::Grade::Top3);
  EXPECT_EQ(plc::grade(report, labels(11)), plc::Grade::Wrong);
  report.suspects[1].rank = 1;
  EXPECT_EQ(plc::grade(report, labels(5)), plc::Grade::Tied);
}
