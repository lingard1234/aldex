#include "aldex/app/ModuleApp.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace aldex;

namespace {

class ModuleAppTest : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok());
    app_ = std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML));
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

  static ipc::Bytes reply(bool accepted, std::string reason) {
    return ipc::encode(5, ipc::ReplyMsg{.accepted = accepted, .reason = std::move(reason)});
  }

  common::IoMapResult io_;
  std::unique_ptr<app::ModuleApp> app_;
};

}  // namespace

// Setpoint: PMC -> driver -> PLC -> plant. Measured value: the same way back.
TEST_F(ModuleAppTest, SetpointReachesThePlantAndComesBack) {
  ticks(1);
  EXPECT_DOUBLE_EQ(app_->state().heaterC, 0.0);  // PLC registers are 0 until the PC writes one
  ticks(1);
  EXPECT_DOUBLE_EQ(app_->state().heaterC, 300.0);
  EXPECT_NEAR(app_->state().chamberTorr, 0.02, 1e-6);
}

TEST_F(ModuleAppTest, ScaleThatCannotHoldTheSetpointStopsTheStart) {
  io_.map.tags.find("PM1.Heater.TempSV")->second.scale = 0.001;
  EXPECT_THROW((app::ModuleApp{io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML)}),
               std::invalid_argument);
}

// PLC-03: the program runs, but nothing dangerous turns on.
TEST_F(ModuleAppTest, BadInterlockTableKeepsTheHeaterOff) {
  app_ = std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks("no-such-file.yaml"));
  ticks(5);
  EXPECT_DOUBLE_EQ(app_->state().heaterC, 25.0);  // ambient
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
  app_ = std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
                                          plant::TimeMode::Realtime);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  ticks(1);  // before the first tick the state is not a measured one
  while (app_->state().heaterC != 300.0 && std::chrono::steady_clock::now() < deadline) ticks(1);
  EXPECT_DOUBLE_EQ(app_->state().heaterC, 300.0);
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
  app_ = std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
                                          plant::TimeMode::Virtual, faults);
  ticks(3);
  EXPECT_DOUBLE_EQ(app_->state().heaterC, 300.0);
  ticks(1);
  EXPECT_DOUBLE_EQ(app_->state().heaterC, 308.0);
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
  app_ = std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
                                          plant::TimeMode::Realtime, faults);
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  ticks(1);
  while (app_->state().heaterC != 308.0 && std::chrono::steady_clock::now() < deadline) ticks(1);
  EXPECT_DOUBLE_EQ(app_->state().heaterC, 308.0);
}

// Nothing measured a clock, so there is nothing to report.
TEST_F(ModuleAppTest, VirtualModeHasNoTimingReport) {
  ticks(1);
  EXPECT_FALSE(app_->stopRealtime().has_value());
}
