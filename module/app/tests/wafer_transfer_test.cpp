// A wafer on its way through the whole Module: TMC, PMC, driver, Soft PLC and plant (PLT-03 with
// TMC-02 and TMC-03).
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aldex/app/ModuleApp.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/TagService.hpp"
#include "aldex/tmc/TmcController.hpp"

using namespace aldex;
using tmc::TmcEventKind;

namespace {

constexpr int kTicksPerS = 1000 / app::ModuleApp::kTickMs;

class WaferTransfer : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok());
    params_ = plant::loadPlantParams(ALDEX_PM_YAML, ALDEX_TIMING_PROFILE_YAML);
    params_.transfer = plant::loadTransferParams(ALDEX_ROBOT_PARAMS_YAML);
    start();
  }

  void start(plant::TimeMode mode = plant::TimeMode::Virtual, plant::FaultInjector faults = {}) {
    app_ =
        std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML),
                                         plant::VirtualPlant(params_, 42, std::move(faults)), mode);
    ticks(2);
  }
  void ticks(int count) {
    for (int i = 0; i < count; ++i) tick();
  }
  void tick() {
    app_->tick();
    for (const tmc::TmcEvent& e : app_->transferEvents()) {
      if (e.kind != TmcEventKind::None) events_.push_back(e);
    }
  }

  // The reason of the reply, "NONE" if the command was accepted.
  std::string send(std::string_view module, std::string_view command) {
    ipc::Frame frame{.type = ipc::MessageType::Command, .seq = 1, .payload = {}};
    for (const std::string_view text : {module, command}) {
      frame.payload.push_back(static_cast<std::uint8_t>(text.size()));
      frame.payload.insert(frame.payload.end(), text.begin(), text.end());
    }
    const ipc::Bytes reply = app_->handle(frame);
    // length 4, type 2, seq 4, accepted 1, text length 1
    EXPECT_GE(reply.size(), 12U);
    std::string reason(reply.begin() + 12, reply.end());
    EXPECT_EQ(reply.at(10) != 0, reason == "NONE");
    return reason;
  }

  // Sends a TMC command and waits for its event.
  void finish(std::string_view command, TmcEventKind kind) {
    ASSERT_EQ(send("TMC", command), "NONE") << command;
    waitFor(kind);
  }
  void waitFor(TmcEventKind kind) {
    events_.clear();
    for (int i = 0; i < 60 * kTicksPerS && events_.empty(); ++i) tick();
    ASSERT_EQ(events_.size(), 1U);
    ASSERT_EQ(events_[0].kind, kind) << events_[0].alarm;
  }
  void bringToChamber() {
    ASSERT_NO_FATAL_FAILURE(finish("MOVE LP1 LLA", TmcEventKind::Moved));
    ASSERT_NO_FATAL_FAILURE(finish("PUMP LLA", TmcEventKind::Pumped));
    ASSERT_NO_FATAL_FAILURE(finish("MOVE LLA PM1", TmcEventKind::Moved));
  }

  common::IoMapResult io_;
  plant::PlantParams params_;
  std::unique_ptr<app::ModuleApp> app_;
  std::vector<tmc::TmcEvent> events_;
};

}  // namespace

// The goal: RUN is refused without a wafer and accepted once the robots have brought one.
TEST_F(WaferTransfer, WaferGoesToTheChamberIsProcessedAndComesBack) {
  ASSERT_EQ(send("PM1", "RUN"), "NO_WAFER");
  ASSERT_NO_FATAL_FAILURE(bringToChamber());
  ticks(200 * kTicksPerS);  // until the heater, cold at the start, is steady at 300 C

  pmc::ProcessRecipe recipe;
  recipe.cycles = 1;
  ASSERT_TRUE(app_->loadRecipe(pmc::convertRecipe(recipe).recipe));
  ASSERT_EQ(send("PM1", "RUN"), "NONE");
  EXPECT_EQ(app_->state().state, "HEAT");
  EXPECT_EQ(send("TMC", "MOVE PM1 LLA"), "NOT_IDLE");  // PM1 refuses GATE_REQ
  for (int i = 0; i < 120 * kTicksPerS && app_->state().state != "DONE"; ++i) tick();
  ASSERT_EQ(app_->state().state, "DONE");

  ASSERT_NO_FATAL_FAILURE(finish("MOVE PM1 LLA", TmcEventKind::Moved));
  EXPECT_EQ(app_->state().state, "IDLE");
  ASSERT_NO_FATAL_FAILURE(finish("VENT LLA", TmcEventKind::Vented));
  ASSERT_NO_FATAL_FAILURE(finish("MOVE LLA LP1", TmcEventKind::Moved));
  EXPECT_EQ(send("PM1", "RUN"), "NO_WAFER");
  EXPECT_EQ(send("TMC", "MOVE LLA LP1"), "STATION_EMPTY");
}

// What the CTC follows the wafers by.
TEST_F(WaferTransfer, TransferStateShowsWhereTheWaferIs) {
  constexpr std::uint32_t kAllSlots = (1U << 25U) - 1U;
  const auto unit = [this](std::size_t i) { return app_->transferState().units.at(i); };
  EXPECT_EQ(app_->transferState().loadPort, kAllSlots);
  EXPECT_EQ(unit(0).state, "IDLE");
  EXPECT_EQ(unit(2).state, "ATM");

  ASSERT_EQ(send("TMC", "MOVE LP25 LLA"), "NONE");
  EXPECT_EQ(unit(0).state, "MOVING");  // already in the first state after the reply
  ASSERT_NO_FATAL_FAILURE(waitFor(TmcEventKind::Moved));
  EXPECT_EQ(unit(0).state, "IDLE");
  EXPECT_FALSE(unit(0).wafer);
  EXPECT_TRUE(unit(2).wafer);
  EXPECT_FALSE(unit(3).wafer);
  EXPECT_EQ(app_->transferState().loadPort, kAllSlots >> 1U);

  ASSERT_EQ(send("TMC", "PUMP LLA"), "NONE");
  EXPECT_EQ(unit(2).state, "PUMPING");
  ASSERT_NO_FATAL_FAILURE(waitFor(TmcEventKind::Pumped));
  EXPECT_EQ(unit(2).state, "VACUUM");
  EXPECT_FALSE(app_->state().wafer);
  ASSERT_NO_FATAL_FAILURE(finish("MOVE LLA PM1", TmcEventKind::Moved));
  EXPECT_TRUE(app_->state().wafer);

  ASSERT_EQ(send("PM1", "RUN"), "NONE");
  ASSERT_EQ(send("PM1", "ABORT"), "NONE");
  EXPECT_EQ(app_->state().result, "NOT PROCESSED");
}

// From the command until the gate is shut, whatever the gate sensor says.
TEST_F(WaferTransfer, ChamberStartsNothingWhileTheRobotUsesIt) {
  ASSERT_NO_FATAL_FAILURE(finish("MOVE LP1 LLA", TmcEventKind::Moved));
  ASSERT_NO_FATAL_FAILURE(finish("PUMP LLA", TmcEventKind::Pumped));
  ASSERT_EQ(send("TMC", "MOVE LLA PM1"), "NONE");
  events_.clear();
  int ticksMoving = 0;
  while (events_.empty() && ticksMoving < 60 * kTicksPerS) {
    ASSERT_EQ(send("PM1", "RUN"), "GATE_OPEN") << ticksMoving;
    tick();
    ++ticksMoving;
  }
  EXPECT_GT(ticksMoving, kTicksPerS);
  EXPECT_EQ(send("PM1", "RUN"), "NONE");
}

// The soft half of PLC-IL-09: refused with its reason before the PLC has to block anything.
TEST_F(WaferTransfer, ChamberGateIsRefusedWhileALoadLockGateIsOpen) {
  ASSERT_NO_FATAL_FAILURE(finish("MOVE LP1 LLA", TmcEventKind::Moved));
  ASSERT_NO_FATAL_FAILURE(finish("PUMP LLA", TmcEventKind::Pumped));
  EXPECT_EQ(send("PM1", "GATE_REQ"), "NONE");
  ASSERT_EQ(send("TMC", "MOVE LLA PM1"), "NONE");
  ticks(kTicksPerS);  // the vacuum robot is at the load lock
  EXPECT_EQ(send("PM1", "GATE_REQ"), "IL09_OTHER_GATE");
  ASSERT_NO_FATAL_FAILURE(waitFor(TmcEventKind::Moved));
  EXPECT_EQ(send("PM1", "GATE_REQ"), "NONE");
}

// The TMC alone, with the sensors set by hand: a gate that the PLC still holds shut must not open
// after PM1 has taken its permission back. An open one stays, because the arm may be inside.
TEST_F(WaferTransfer, ChamberGateRequestEndsWithThePermissionUntilTheGateIsOpen) {
  common::PlcMemory memory;
  common::SimDriver driver(memory);
  pmc::TagService tags(io_.map, driver);
  ASSERT_EQ(driver.connect(), common::PlcStatus::Ok);
  tmc::TmcController tmc(tags, {});
  const auto set = [&](const char* tag, double value) {
    ASSERT_TRUE(common::storeTag(memory, io_.map.at(tag), value));
  };
  const auto gateRequested = [&](bool allowed) {
    (void)tags.poll();
    (void)tmc.tick(app::ModuleApp::kTickMs, allowed);
    return common::loadTag(memory, io_.map.at("PM1.Gate.Open")) != 0.0;
  };
  for (const char* tag : {"LLA.Door.Closed", "LLA.Gate.Closed", "PM1.Gate.Closed"}) set(tag, 1.0);
  set("PM1.Wafer.Present", 1.0);
  (void)tags.poll();
  ASSERT_TRUE(tmc.handle("PUMP LLA", "NONE").accepted);
  for (int i = 0; i < 10 * kTicksPerS; ++i) ASSERT_FALSE(gateRequested(true));
  ASSERT_EQ(tmc.handle("MOVE PM1 LLA", "NONE").reason, "NONE");

  EXPECT_TRUE(gateRequested(true));
  EXPECT_FALSE(gateRequested(false));
  set("PM1.Gate.Closed", 0.0);  // a sensor that flickers is no permission
  EXPECT_FALSE(gateRequested(false));
  set("PM1.Gate.Closed", 1.0);
  EXPECT_FALSE(gateRequested(false));
  EXPECT_TRUE(gateRequested(true));
  set("PM1.Gate.Closed", 0.0);
  EXPECT_TRUE(gateRequested(false));
}

// The plant says "arrived" for an encoder at 2047.07 here. Rounded to REAL32 the same distance
// looks 0.0001 longer, and a robot that stops there gives no timeout either.
TEST_F(WaferTransfer, RoundingInTheRegistersDoesNotHideAnArrival) {
  common::PlcMemory memory;
  common::SimDriver driver(memory);
  pmc::TagService tags(io_.map, driver);
  ASSERT_EQ(driver.connect(), common::PlcStatus::Ok);
  tmc::Teaching teaching;
  teaching.atm[0] = {.thetaDeg = 90.0, .extendMm = 2047.120047, .lowZMm = 10.0, .liftMm = 6.0};
  teaching.tolerance = {0.05, 0.005, 0.05};
  tmc::TmcController tmc(tags, teaching);
  const auto load = [&](const char* tag) { return common::loadTag(memory, io_.map.at(tag)); };
  const auto set = [&](const char* tag, double value) {
    ASSERT_TRUE(common::storeTag(memory, io_.map.at(tag), value));
  };
  set("LP.SlotMap.1", 1.0);
  for (const char* tag : {"LLA.Door.Closed", "LLA.Gate.Closed"}) set(tag, 1.0);
  (void)tags.poll();
  ASSERT_EQ(tmc.handle("MOVE LP1 LLA", "NONE").reason, "NONE");
  for (int i = 0; i < 5 * kTicksPerS && load("ATM.Z.Target") < 16.0; ++i) {
    (void)tags.poll();
    (void)tmc.tick(app::ModuleApp::kTickMs, true);
    set("ATM.Theta.Position", load("ATM.Theta.Target"));
    set("ATM.Z.Position", load("ATM.Z.Target"));
    set("ATM.R.Position", load("ATM.R.Target") > 0.0 ? 2047.07 : 0.0);
  }
  EXPECT_DOUBLE_EQ(load("ATM.Z.Target"), 16.0);  // arrived, so it lifts the wafer
}

TEST_F(WaferTransfer, MaintenanceCannotStartWhileAWaferIsOnItsWay) {
  ASSERT_NO_FATAL_FAILURE(finish("MOVE LP1 LLA", TmcEventKind::Moved));
  ASSERT_NO_FATAL_FAILURE(finish("PUMP LLA", TmcEventKind::Pumped));
  ASSERT_EQ(send("TMC", "MOVE LLA PM1"), "NONE");
  ASSERT_EQ(send("PM1", "DISABLE"), "NONE");
  ASSERT_EQ(send("PM1", "START_PM"), "GATE_OPEN");
  // PM1 takes no wafer while it is disabled, so the robot waits in front of the gate.
  events_.clear();
  ticks(30 * kTicksPerS);
  EXPECT_TRUE(events_.empty());
  ASSERT_EQ(send("PM1", "ENABLE"), "NONE");
  ASSERT_NO_FATAL_FAILURE(waitFor(TmcEventKind::Moved));
  EXPECT_EQ(send("PM1", "RUN"), "NONE");
}

TEST_F(WaferTransfer, RefusedCommandsSayWhyAndMoveNothing) {
  const std::vector<std::pair<std::string, std::string>> cases{
      {"", "UNKNOWN_COMMAND"},
      {"FLY LP1 LLA", "UNKNOWN_COMMAND"},
      {"MOVE", "UNKNOWN_STATION"},
      {"MOVE LP1", "UNKNOWN_STATION"},
      {"MOVE LP0 LLA", "UNKNOWN_STATION"},
      {"MOVE LP26 LLA", "UNKNOWN_STATION"},
      {"MOVE LP1x LLA", "UNKNOWN_STATION"},
      {"MOVE LP1 LLA PM1", "UNKNOWN_STATION"},
      {"MOVE LP1 PM1", "NOT_REACHABLE"},  // the load lock is in between
      {"MOVE LLA LLA", "NOT_REACHABLE"},
      {"MOVE LLA PM1", "LL_NOT_READY"},  // not pumped down
      {"MOVE LLA LP1", "STATION_EMPTY"},
      {"MOVE LP1 LP2", "STATION_OCCUPIED"},
      {"PUMP PM1", "UNKNOWN_STATION"},
      {"PUMP", "UNKNOWN_STATION"},
  };
  for (const auto& [command, reason] : cases) EXPECT_EQ(send("TMC", command), reason) << command;
  ticks(kTicksPerS);
  EXPECT_TRUE(events_.empty());
  ASSERT_NO_FATAL_FAILURE(finish("MOVE LP25 LLB", TmcEventKind::Moved));
  EXPECT_EQ(send("TMC", "MOVE LP1 LLB"), "STATION_OCCUPIED");
  EXPECT_EQ(send("TMC", "MOVE LP25 LLA"), "STATION_EMPTY");
}

TEST_F(WaferTransfer, LoadLockInUseIsNotPumped) {
  ASSERT_EQ(send("TMC", "MOVE LP1 LLA"), "NONE");
  EXPECT_EQ(send("TMC", "MOVE LP2 LLB"), "BUSY");
  EXPECT_EQ(send("TMC", "PUMP LLA"), "STATION_BUSY");  // before the door has opened, too
  EXPECT_EQ(send("TMC", "PUMP LLB"), "NONE");
  EXPECT_EQ(send("TMC", "PUMP LLB"), "BUSY");
}

// ROBOT_TIMEOUT of PLT-06, from the injected fault to the refused command.
TEST_F(WaferTransfer, StuckRobotRaisesMotionTimeoutAndStaysInHold) {
  plant::FaultInjector faults;
  ASSERT_EQ(faults.inject({.kind = plant::FaultKind::RobotTimeout,
                           .module = plant::Module::Efem,
                           .startNs = 2'000'000'000,
                           .durationNs = 10'000'000'000},
                          0),
            plant::FaultError::None);
  start(plant::TimeMode::Virtual, std::move(faults));
  ASSERT_EQ(send("TMC", "MOVE LP1 LLA"), "NONE");
  ASSERT_NO_FATAL_FAILURE(waitFor(TmcEventKind::Alarm));
  EXPECT_EQ(events_[0].unit, "ATM");
  EXPECT_EQ(events_[0].alarm, "Motion Timeout");
  EXPECT_EQ(app_->transferState().units.at(0).state, "HOLD");
  EXPECT_EQ(app_->transferState().units.at(0).alarm, "Motion Timeout");
  ticks(20 * kTicksPerS);  // the fault is over, but there is no automatic retry
  EXPECT_EQ(events_.size(), 1U);
  EXPECT_EQ(send("TMC", "MOVE LP2 LLB"), "ROBOT_HOLD");
  EXPECT_EQ(send("TMC", "PUMP LLA"), "STATION_BUSY");  // the arm may be in the door
}

// PLT-03 [2] together with the exception of TMC-02.
TEST_F(WaferTransfer, SlippedWaferRaisesPresenceMismatch) {
  params_.transfer.robot.slip.limitMPerS2 = 0.1;
  params_.transfer.robot.slip.ratePerS = 1000.0;
  start();
  ASSERT_EQ(send("TMC", "MOVE LP1 LLA"), "NONE");
  ASSERT_NO_FATAL_FAILURE(waitFor(TmcEventKind::Alarm));
  EXPECT_EQ(events_[0].alarm, "Wafer Presence Mismatch");
  EXPECT_EQ(send("TMC", "MOVE LP2 LLB"), "ROBOT_HOLD");
}

TEST_F(WaferTransfer, BadInterlockTableKeepsTheDoorShut) {
  app_ = std::make_unique<app::ModuleApp>(io_.map, plc::loadInterlocks("no-such-file.yaml"),
                                          plant::VirtualPlant(params_, 42));
  ticks(2);
  ASSERT_EQ(send("TMC", "MOVE LP1 LLA"), "NONE");
  ASSERT_NO_FATAL_FAILURE(finish("PUMP LLB", TmcEventKind::Pumped));
  ticks(20 * kTicksPerS);
  EXPECT_EQ(send("TMC", "MOVE LP2 LLA"), "BUSY");  // the wafer is out, the door never opens
}

// A small load lock, because this one takes real seconds.
TEST_F(WaferTransfer, RealtimeModePumpsTheLoadLockToo) {
  params_.transfer.loadLocks[0].pumpTauMs = 50.0;
  start(plant::TimeMode::Realtime);
  ASSERT_EQ(send("TMC", "PUMP LLA"), "NONE");
  events_.clear();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while (events_.empty() && std::chrono::steady_clock::now() < deadline) tick();
  ASSERT_EQ(events_.size(), 1U);
  EXPECT_EQ(events_[0].kind, TmcEventKind::Pumped);
}
