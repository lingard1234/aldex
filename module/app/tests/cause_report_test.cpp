// From an alarm of the PMC or the TMC to the files of the cause report (BBX-01, BBX-04), on the
// whole Module.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "aldex/app/CauseReporter.hpp"
#include "aldex/app/ModuleApp.hpp"
#include "aldex/plc/CauseGrade.hpp"

using namespace aldex;

namespace {

constexpr std::int64_t kSecondNs = 1'000'000'000;
constexpr int kTicksPerS = 1000 / app::ModuleApp::kTickMs;
constexpr plant::TimeSettings kSettings{};

class CauseReportRun : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok());
    params_ = plant::loadPlantParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML);
    params_.transfer = plant::loadTransferParams(ALDEX_ROBOT_PARAMS_YAML);
    folder_ = std::filesystem::path(::testing::TempDir()) /
              ::testing::UnitTest::GetInstance()->current_test_info()->name();
    std::filesystem::remove_all(folder_);
  }
  void TearDown() override { std::filesystem::remove_all(folder_); }

  void start(plant::TimeMode mode, const plant::FaultRequest& fault) {
    plant::FaultInjector faults;
    ASSERT_EQ(faults.inject(fault, 0), plant::FaultError::None);
    labels_ = faults.labels();
    app_ =
        std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
                                         plant::VirtualPlant(params_, 42, std::move(faults)), mode);
    app_->tick();
    app_->tick();
  }
  bool send(std::string_view module, std::string_view command, std::uint32_t seq) {
    ipc::Frame frame{.type = ipc::MessageType::Command, .seq = seq, .payload = {}};
    for (const std::string_view text : {module, command}) {
      frame.payload.push_back(static_cast<std::uint8_t>(text.size()));
      frame.payload.insert(frame.payload.end(), text.begin(), text.end());
    }
    return app_->handle(frame).at(10) != 0;
  }
  // Without frames if no dump came.
  common::BlackBoxDump dumpWithin(int seconds) {
    for (int i = 0; i < seconds * kTicksPerS; ++i) {
      app_->tick();
      if (auto dump = app_->takeDump(kSettings)) return std::move(*dump);
    }
    return {};
  }
  [[nodiscard]] app::CauseReporter reporter() const {
    return {folder_, plc::chamberFacts(params_), labels_};
  }
  static std::string textOf(const std::filesystem::path& file) {
    std::ifstream in(file);
    return {std::istreambuf_iterator<char>(in), {}};
  }

  common::IoMapResult io_;
  plant::PlantParams params_;
  std::vector<plant::FaultLabel> labels_;
  std::unique_ptr<app::ModuleApp> app_;
  std::filesystem::path folder_;
};

}  // namespace

TEST_F(CauseReportRun, ChamberAlarmLeavesARecordingAndAReportThatNamesThePump) {
  ASSERT_NO_FATAL_FAILURE(start(plant::TimeMode::Virtual,
                                {.kind = plant::FaultKind::PumpStop, .startNs = 20 * kSecondNs}));
  common::BlackBoxDump dump = dumpWithin(120);
  ASSERT_FALSE(dump.frames.empty());
  ASSERT_EQ(dump.alarms.size(), 1U);
  EXPECT_EQ(dump.alarms[0].module, "PM1");
  const std::string code = dump.alarms[0].code;
  EXPECT_EQ(dump.frames.back().ms - dump.frames.front().ms + 1,
            static_cast<std::int64_t>(dump.frames.size()));

  app::CauseReporter saver = reporter();
  saver.start(std::move(dump));
  const std::string line = saver.finished(true).value_or("");
  EXPECT_NE(line.find("PUMP_STOP"), std::string::npos) << line;
  int files = 0;
  for (const auto& entry : std::filesystem::directory_iterator(folder_)) {
    ++files;
    EXPECT_NE(entry.path().filename().string().find(code), std::string::npos);
    if (entry.path().extension() == ".bin") continue;
    EXPECT_NE(textOf(entry.path()).find("PUMP_STOP"), std::string::npos) << entry.path();
  }
  EXPECT_EQ(files, 3);  // .bin, .txt, .json
}

// BBX-04 [3]: the number that the CTC gave the command, to find it in the log of the CTC.
TEST_F(CauseReportRun, RobotAlarmNamesTheCommandInProgress) {
  ASSERT_NO_FATAL_FAILURE(start(plant::TimeMode::Virtual, {.kind = plant::FaultKind::RobotTimeout,
                                                           .module = plant::Module::Efem,
                                                           .startNs = 2 * kSecondNs}));
  ASSERT_TRUE(send("TMC", "MOVE LP1 LLA", 77));
  ASSERT_FALSE(send("TMC", "MOVE LP2 LLB", 78));  // refused, so it is not in the recording
  const common::BlackBoxDump dump = dumpWithin(60);
  ASSERT_FALSE(dump.frames.empty());
  ASSERT_EQ(dump.commands.size(), 1U);
  const common::CauseReport report = common::explain(dump, plc::chamberFacts(params_));
  EXPECT_EQ(report.command, "TMC MOVE LP1 LLA");
  EXPECT_EQ(report.requestId, 77U);
  EXPECT_EQ(plc::grade(report, labels_), plc::Grade::First);
}

TEST_F(CauseReportRun, RunThatEndsSoonAfterTheAlarmStillLeavesADump) {
  ASSERT_NO_FATAL_FAILURE(start(plant::TimeMode::Virtual, {.kind = plant::FaultKind::RobotTimeout,
                                                           .module = plant::Module::Efem,
                                                           .startNs = 2 * kSecondNs}));
  ASSERT_TRUE(send("TMC", "MOVE LP1 LLA", 1));
  bool alarm = false;
  for (int i = 0; i < 60 * kTicksPerS && !alarm; ++i) {
    app_->tick();
    for (const tmc::TmcEvent& e : app_->transferEvents())
      alarm |= e.kind == tmc::TmcEventKind::Alarm;
  }
  ASSERT_TRUE(alarm);
  app_->tick();  // the PLC reads the number in its next scan
  EXPECT_FALSE(app_->takeDump(kSettings));
  EXPECT_TRUE(app_->takeDump(kSettings, true));
}

// A disk that fails must not stop the tool.
TEST_F(CauseReportRun, FolderThatCannotBeWrittenIsSaidInTheLog) {
  std::ofstream(folder_) << "a file where the folder should be";
  app::CauseReporter saver = reporter();
  common::BlackBoxDump dump;
  dump.alarm = 1;
  dump.alarms.push_back({.number = 1, .module = "PM1", .code = "PM-GI-01", .text = ""});
  dump.frames.resize(1);
  dump.frames[0].alarm = 1;
  saver.start(std::move(dump));
  const std::string line = saver.finished(true).value_or("");
  EXPECT_NE(line.find("no report"), std::string::npos) << line;
}

// The PLC scans in a thread of its own here. Run it under TSan after a change of the locking.
TEST_F(CauseReportRun, RealtimeRunIsRecordedToo) {
  ASSERT_NO_FATAL_FAILURE(start(plant::TimeMode::Realtime, {.kind = plant::FaultKind::RobotTimeout,
                                                            .module = plant::Module::Efem,
                                                            .startNs = kSecondNs / 2}));
  ASSERT_TRUE(send("TMC", "MOVE LP1 LLA", 5));
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
  common::BlackBoxDump dump;
  while (dump.frames.empty() && std::chrono::steady_clock::now() < deadline) dump = dumpWithin(1);
  ASSERT_FALSE(dump.frames.empty());
  for (std::size_t i = 1; i < dump.frames.size(); ++i) {
    ASSERT_EQ(dump.frames[i].ms, dump.frames[i - 1].ms + 1) << i;
  }
}
