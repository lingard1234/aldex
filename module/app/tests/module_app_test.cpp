#include "aldex/app/ModuleApp.hpp"

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <chrono>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aldex/plant/VirtualPlant.hpp"

using namespace aldex;

namespace {

class ModuleAppTest : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok());
    start(plc::loadInterlocks(ALDEX_INTERLOCKS_YAML));
  }

  static plant::VirtualPlant makePlant(plant::FaultInjector faults = {}) {
    return {plant::loadPlantParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML), 42,
            std::move(faults)};
  }

  void start(plc::InterlockTable interlocks, plant::TimeMode mode = plant::TimeMode::Virtual,
             plant::FaultInjector faults = {}) {
    app_ = std::make_unique<app::ModuleApp>(io_.map, std::move(interlocks),
                                            makePlant(std::move(faults)), mode);
  }

  void ticks(int count) {
    for (int i = 0; i < count; ++i) app_->tick();
  }

  ipc::Bytes send(std::string_view module, std::string_view command) {
    ipc::Frame frame{.type = ipc::MessageType::Command, .seq = 5, .payload = {}};
    for (const std::string_view text : {module, command}) {
      frame.payload.push_back(static_cast<std::uint8_t>(text.size()));
      frame.payload.insert(frame.payload.end(), text.begin(), text.end());
    }
    return app_->handle(frame);
  }

  ipc::Bytes sendAlarm(std::string_view source, std::string_view command, std::uint8_t id) {
    ipc::Frame frame{.type = ipc::MessageType::AlarmCommand, .seq = 5, .payload = {}};
    const auto text = [&frame](std::string_view t) {
      frame.payload.push_back(static_cast<std::uint8_t>(t.size()));
      frame.payload.insert(frame.payload.end(), t.begin(), t.end());
    };
    text(source);
    text(command);
    frame.payload.insert(frame.payload.end(), {id, 0, 0, 0});
    text("kim");
    return app_->handle(frame);
  }

  // A pump that stops at 1 s and, if repaired, runs again at 30 s: PM-GI-01 at 16 s.
  void startWithStoppedPump(bool repaired) {
    plant::FaultInjector faults;
    plant::FaultRequest stop{.kind = plant::FaultKind::PumpStop, .startNs = 1'000'000'000};
    if (repaired) stop.durationNs = 29'000'000'000;
    ASSERT_EQ(faults.inject(stop, 0), plant::FaultError::None);
    start(plc::loadInterlocks(ALDEX_INTERLOCKS_YAML), plant::TimeMode::Virtual, faults);
  }

  static ipc::MessageType typeOf(const ipc::Bytes& frame) {
    return static_cast<ipc::MessageType>(frame.at(4));
  }
  static bool contains(const ipc::Bytes& frame, std::string_view text) {
    return std::string(frame.begin(), frame.end()).find(text) != std::string::npos;
  }

  static ipc::Bytes reply(bool accepted, std::string reason) {
    return ipc::encode(5, ipc::ReplyMsg{.accepted = accepted, .reason = std::move(reason)});
  }

  common::IoMapResult io_;
  std::unique_ptr<app::ModuleApp> app_;
};

}  // namespace

// Setpoint: PMC -> driver -> PLC -> plant. Measured value: the same way back.
TEST_F(ModuleAppTest, IdleModuleHeatsUpAndStaysUnderVacuum) {
  ticks(1);
  EXPECT_NEAR(app_->state().heaterC, 25.0, 1.0);
  ticks(20'000);  // 200 s
  for (int i = 0; i < 1'000; ++i) {
    ticks(1);
    ASSERT_NEAR(app_->state().heaterC, 300.0, 1.0) << i;  // PMC spec 2.1: ready for a wafer
  }
  // 50 sccm of idle purge per line, throttle fully open. Below the 0.10 Torr of the TM.
  EXPECT_NEAR(app_->state().chamberTorr, 0.02, 0.005);
}

TEST_F(ModuleAppTest, ScaleThatCannotHoldTheSetpointStopsTheStart) {
  for (const char* tag :
       {"PM1.Heater.TempSV", "PM1.MFC.A.FlowSV", "PM1.MFC.B.FlowSV", "PM1.Throttle.PositionSV"}) {
    double& scale = io_.map.tags.find(tag)->second.scale;
    const double good = std::exchange(scale, 0.001);
    EXPECT_THROW((app::ModuleApp{io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML), makePlant()}),
                 std::invalid_argument)
        << tag;
    scale = good;
  }
}

// PLC-03: the program runs, but nothing dangerous turns on.
TEST_F(ModuleAppTest, BadInterlockTableKeepsTheHeaterOff) {
  start(plc::loadInterlocks("no-such-file.yaml"));
  ticks(500);                                     // a working heater would be 9 C warmer by now
  EXPECT_NEAR(app_->state().heaterC, 25.0, 1.0);  // ambient
  EXPECT_EQ(app_->state().state, "IDLE");
}

TEST_F(ModuleAppTest, CommandChangesTheReportedState) {
  ticks(2);
  EXPECT_EQ(app_->state().state, "IDLE");
  EXPECT_EQ(send("PM1", "DISABLE"), reply(true, "NONE"));
  EXPECT_EQ(app_->state().state, "DISABLED");
  EXPECT_EQ(send("PM1", "ENABLE"), reply(true, "NONE"));
  EXPECT_EQ(app_->state().state, "IDLE");
}

TEST_F(ModuleAppTest, RejectionCarriesTheReason) {
  ticks(2);
  EXPECT_EQ(send("PM1", "RUN"), reply(false, "NO_WAFER"));
  EXPECT_EQ(app_->state().state, "IDLE");
  EXPECT_EQ(send("PM1", "FLY"), reply(false, "UNKNOWN_COMMAND"));
  EXPECT_EQ(app_->state().state, "IDLE");
  EXPECT_EQ(send("PM9", "DISABLE"), reply(false, "UNKNOWN_MODULE"));
  EXPECT_EQ(app_->state().state, "IDLE");
}

TEST_F(ModuleAppTest, MalformedCommandIsAnswered) {
  EXPECT_EQ(app_->handle({.type = ipc::MessageType::Command, .seq = 5, .payload = {9}}),
            reply(false, "BAD_MESSAGE"));
  EXPECT_EQ(app_->state().state, "IDLE");
}

// PLT-04 [2]. The same way as above, but plant and PLC run in their own threads.
TEST_F(ModuleAppTest, RealtimeModeRunsTheSameLoopOnTheClock) {
  start(plc::loadInterlocks(ALDEX_INTERLOCKS_YAML), plant::TimeMode::Realtime);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  // Purge flow: PMC -> PLC -> plant, and back as the pressure. 0 until gas flows.
  ticks(1);  // before the first tick the state is not a measured one
  while (app_->state().chamberTorr < 0.01 && std::chrono::steady_clock::now() < deadline) ticks(1);
  EXPECT_GE(app_->state().chamberTorr, 0.01);
  EXPECT_EQ(send("PM1", "DISABLE"), reply(true, "NONE"));
  EXPECT_EQ(app_->state().state, "DISABLED");

  const auto report = app_->stopRealtime();
  ASSERT_TRUE(report.has_value());
  EXPECT_GT(report.value_or(plc::RealtimeReport{}).scan.scans, 0U);
}

// PLT-06: from the request to the state the CTC sees and to the label.
TEST_F(ModuleAppTest, InjectedFaultShowsInTheStateAndInTheLabels) {
  plant::FaultInjector faults;
  ASSERT_EQ(
      faults.inject(
          {.kind = plant::FaultKind::SensorOffset, .startNs = 30'000'000, .strength = 8.0}, 0),
      plant::FaultError::None);
  start(plc::loadInterlocks(ALDEX_INTERLOCKS_YAML), plant::TimeMode::Virtual, faults);
  ticks(3);
  EXPECT_NEAR(app_->state().heaterC, 25.0, 1.0);
  ticks(1);
  EXPECT_NEAR(app_->state().heaterC, 33.0, 1.0);
  std::ostringstream labels;
  app_->writeFaultLabels(labels, {.seed = 42});
  EXPECT_EQ(labels.str(),
            "time_mode=virtual speed=1x seed=42\n"
            "kind,module,part,start_ns,end_ns,strength\n"
            "SENSOR_OFFSET,PM1,,30000000,40000000,8\n");
}

TEST_F(ModuleAppTest, InjectedFaultHappensInRealtimeToo) {
  plant::FaultInjector faults;
  ASSERT_EQ(faults.inject({.kind = plant::FaultKind::SensorOffset, .strength = 8.0}, 0),
            plant::FaultError::None);
  start(plc::loadInterlocks(ALDEX_INTERLOCKS_YAML), plant::TimeMode::Realtime, faults);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  ticks(1);
  while (app_->state().heaterC < 31.0 && std::chrono::steady_clock::now() < deadline) ticks(1);
  EXPECT_NEAR(app_->state().heaterC, 33.0, 2.0);
}

// Nothing measured a clock, so there is nothing to report.
TEST_F(ModuleAppTest, VirtualModeHasNoTimingReport) {
  ticks(1);
  EXPECT_FALSE(app_->stopRealtime().has_value());
}

// The log names the cause: what was measured, the limit it broke and what the module did.
TEST_F(ModuleAppTest, EveryAlarmIsLoggedOnceWithItsCause) {
  plant::FaultInjector faults;
  ASSERT_EQ(faults.inject({.kind = plant::FaultKind::PumpStop, .startNs = 1'000'000'000}, 0),
            plant::FaultError::None);
  start(plc::loadInterlocks(ALDEX_INTERLOCKS_YAML), plant::TimeMode::Virtual, faults);
  std::ostringstream log;
  for (int i = 0; i < 3'000; ++i) {  // 30 s: PM-GI-01 comes 15 s after the pressure is too high
    ticks(1);
    app_->logNewAlarms(log);
  }
  const std::string text = log.str();
  EXPECT_EQ(text.find('\n'), text.size() - 1) << text;  // one line
  for (const char* part : {"ALARM t=16.", "PM1 PM-GI-01", "Torr", "action: DISABLE"}) {
    EXPECT_NE(text.find(part), std::string::npos) << part << " is not in " << text;
  }
}

// ALM-01: each change goes out once, and a new connection gets everything again.
TEST_F(ModuleAppTest, AlarmIsSentWhenItChangesAndAgainToANewConnection) {
  startWithStoppedPump(true);
  std::vector<ipc::Bytes> frames = app_->takeAlarmFrames();
  ASSERT_EQ(frames.size(), 1U);
  EXPECT_EQ(typeOf(frames[0]), ipc::MessageType::AlarmsSent);  // nothing so far, and it says so

  ticks(2'000);  // 20 s
  frames = app_->takeAlarmFrames();
  ASSERT_EQ(frames.size(), 1U);
  EXPECT_EQ(typeOf(frames[0]), ipc::MessageType::Alarm);
  for (const char* part : {"PM1", "PM-GI-01", "ACTIVE", "chamber above the transfer module"}) {
    EXPECT_TRUE(contains(frames[0], part)) << part;
  }
  EXPECT_TRUE(app_->takeAlarmFrames().empty());

  EXPECT_EQ(sendAlarm("PM1", "CLEAR", 1), reply(false, "NOT_ACKED"));
  EXPECT_TRUE(app_->takeAlarmFrames().empty());
  EXPECT_EQ(sendAlarm("PM1", "ACK", 1), reply(true, "NONE"));
  frames = app_->takeAlarmFrames();
  ASSERT_EQ(frames.size(), 1U);
  EXPECT_TRUE(contains(frames[0], "ACKED"));
  EXPECT_TRUE(contains(frames[0], "kim"));
  EXPECT_EQ(sendAlarm("PM1", "CLEAR", 1), reply(false, "CAUSE_REMAINS"));

  ticks(3'000);  // 50 s, the pump runs again since 30 s
  EXPECT_EQ(sendAlarm("PM1", "CLEAR", 1), reply(true, "NONE"));
  frames = app_->takeAlarmFrames();
  ASSERT_EQ(frames.size(), 1U);
  EXPECT_TRUE(contains(frames[0], "CLEARED"));

  app_->resendAlarms();
  frames = app_->takeAlarmFrames();
  ASSERT_EQ(frames.size(), 2U);
  EXPECT_TRUE(contains(frames[0], "CLEARED"));
  EXPECT_EQ(typeOf(frames[1]), ipc::MessageType::AlarmsSent);
}

TEST_F(ModuleAppTest, AlarmCommandIsRefusedWithAReason) {
  ticks(1);
  EXPECT_EQ(sendAlarm("PM1", "ACK", 1), reply(false, "UNKNOWN_ALARM"));
  EXPECT_EQ(app_->state().state, "IDLE");
  EXPECT_EQ(sendAlarm("PM1", "HIDE", 1), reply(false, "UNKNOWN_COMMAND"));
  EXPECT_EQ(app_->state().state, "IDLE");
  EXPECT_EQ(sendAlarm("PM9", "ACK", 1), reply(false, "UNKNOWN_MODULE"));
  EXPECT_EQ(app_->state().state, "IDLE");
  EXPECT_EQ(app_->handle({.type = ipc::MessageType::AlarmCommand, .seq = 5, .payload = {9}}),
            reply(false, "BAD_MESSAGE"));
  EXPECT_EQ(app_->state().state, "IDLE");
}

// The CTC shows the grade of config/alarms.yaml. It must be the severity the PMC acts on, and an
// alarm of the PMC must never be an unknown one there.
TEST(AlarmDefinitions, CoverEveryAlarmOfThePmcWithItsSeverity) {
  const YAML::Node file = YAML::LoadFile(ALDEX_ALARMS_YAML);
  for (int i = 1; i <= static_cast<int>(pmc::Alarm::TvLockTrend); ++i) {
    const auto alarm = static_cast<pmc::Alarm>(i);
    const std::string code(pmc::toString(alarm));
    ASSERT_TRUE(file[code]) << code;
    EXPECT_EQ(file[code]["grade"].as<std::string>(),
              pmc::severityOf(alarm) == pmc::Severity::Alarm ? "alarm" : "warning")
        << code;
  }
}
