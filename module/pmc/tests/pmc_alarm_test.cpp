// FdcMonitor and AlarmManager inside PMCController. The test plays the PLC: it writes the registers
// the PMC reads.
#include <gtest/gtest.h>

#include <cstdint>
#include <fstream>
#include <memory>
#include <string_view>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/pmc/PMCController.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/TagService.hpp"

using namespace aldex;
using namespace aldex::pmc;

namespace {

class PmcAlarm : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok());
    driver_ = std::make_unique<common::SimDriver>(plc_);
    ASSERT_EQ(driver_->connect(), common::PlcStatus::Ok);
    tags_ = std::make_unique<TagService>(io_.map, *driver_);
    pm_ = std::make_unique<PMCController>("PM1", *tags_);
    ASSERT_TRUE(pm_->loadRecipe(convertRecipe({}).recipe, {.goldenTorr = {0.314, 0.261}}));
    plc("PM1.Heater.TempPV", 300.0);
    plc("PM1.Heater.Ok", 1.0);
    plc("PM1.Gate.Closed", 1.0);
    plc("PM1.Chamber.Pressure", 0.02);
  }

  void plc(std::string_view tag, double value) {
    ASSERT_TRUE(common::storeTag(plc_, io_.map.at(tag), value));
  }
  void tick(int ms = 10) {
    for (int t = 0; t < ms; t += 10) {
      ASSERT_EQ(tags_->poll(), common::PlcStatus::Ok);
      pm_->tick(10);
    }
  }
  void pressure(double torr) { plc("PM1.Chamber.Pressure", torr); }
  [[nodiscard]] PMState state() const { return pm_->snapshot().state; }

  // From IDLE with a wafer to the first tick in ALD, then lets the PLC run.
  void runToAld() {
    pm_->setWaferInside(true);
    tick();
    ASSERT_TRUE(pm_->handle(Cmd::Run).accepted);
    pressure(1.0);
    for (int i = 0; i < 10'000 && state() != PMState::Ald; ++i) tick();
    ASSERT_EQ(state(), PMState::Ald);
    tick();
    plc("PM1.Pulse.State", 1);
  }
  // One pulse and its purge, each seen for two ticks.
  void pulse(int step, double deltaTorr, int cyclesDone) {
    plc("PM1.Pulse.Cycle", cyclesDone);
    plc("PM1.Pulse.Step", step);
    pressure(1.0 + deltaTorr);
    tick(20);
    plc("PM1.Pulse.Step", step + 1);
    pressure(1.0);
    tick(20);
  }

  common::IoMapResult io_;
  common::PlcMemory plc_;
  std::unique_ptr<common::SimDriver> driver_;
  std::unique_ptr<TagService> tags_;
  std::unique_ptr<PMCController> pm_;
};

}  // namespace

// TC-03
TEST_F(PmcAlarm, StuckAld1WarnsThenAbortsAtOneOf40) {
  runToAld();
  pulse(0, 0.0, 0);
  pulse(2, 0.261, 0);
  const auto& records = pm_->alarms().records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].code, Alarm::MissingPulseOnce);
  EXPECT_EQ(records[0].detail.cycle, 1);
  pulse(0, 0.0, 1);
  EXPECT_EQ(state(), PMState::Ald);  // judged when the H2O pulse starts
  pulse(2, 0.261, 1);
  EXPECT_EQ(state(), PMState::Post);
  EXPECT_EQ(pm_->snapshot().result, WaferResult::Partial);
  EXPECT_EQ(pm_->snapshot().waferCycles, 1);
  ASSERT_EQ(records.size(), 2U);
  EXPECT_EQ(records[1].code, Alarm::MissingPulse);
  EXPECT_EQ(records[1].module, "PM1");
  EXPECT_EQ(records[1].detail.cycle, 2);
  EXPECT_EQ(records[1].detail.source, AldSource::Ald1);
  EXPECT_NEAR(records[1].detail.limit, 0.0628, 1e-9);
  EXPECT_TRUE(pm_->alarms().anyActive());
}

// Spec 4.3: cleared when the valve is repaired. Only a pulse can show that.
TEST_F(PmcAlarm, MissingPulseIsClearedOnlyAfterAGoodPulse) {
  runToAld();
  pulse(0, 0.0, 0);
  pulse(2, 0.261, 0);
  pulse(0, 0.0, 1);
  pulse(2, 0.261, 1);
  ASSERT_EQ(state(), PMState::Post);
  const std::uint32_t id = pm_->alarms().records().back().id;
  ASSERT_EQ(pm_->ackAlarm(id, "kim"), AlarmReply::Ok);

  plc("PM1.Pulse.State", 3);
  pressure(0.02);
  for (int i = 0; i < 10'000 && state() != PMState::Done; ++i) tick();
  pm_->setWaferInside(false);
  tick();
  ASSERT_EQ(state(), PMState::Disabled);
  EXPECT_EQ(pm_->clearAlarm(id, "kim"), AlarmReply::CauseRemains);
  EXPECT_EQ(pm_->handle(Cmd::Enable).reason, Reason::FaultActive);

  ASSERT_TRUE(pm_->handle(Cmd::StartPm).accepted);
  for (int i = 0; i < 10'000 && state() != PMState::Season; ++i) tick();
  ASSERT_EQ(state(), PMState::Season);
  pressure(1.0);
  tick();
  plc("PM1.Pulse.State", 1);
  pulse(0, 0.314, 0);
  EXPECT_EQ(pm_->clearAlarm(id, "kim"), AlarmReply::CauseRemains);
  pulse(2, 0.261, 0);  // now the TMA pulse is judged
  EXPECT_EQ(pm_->clearAlarm(id, "kim"), AlarmReply::Ok);
  EXPECT_FALSE(pm_->alarms().anyActive());
}

// Spec 2.1: HOLD lasts until the leak is gone. What the PMC can see of that is the pressure.
TEST_F(PmcAlarm, PumpDownTimeoutHoldsUntilThePressureFalls) {
  runToAld();
  plc("PM1.Pulse.Cycle", 40);
  plc("PM1.Pulse.State", 2);
  tick();
  ASSERT_EQ(state(), PMState::Post);
  pressure(0.06);
  tick(8'000 + 20'000);
  ASSERT_EQ(state(), PMState::Pump);
  tick();
  ASSERT_EQ(state(), PMState::Hold);
  ASSERT_FALSE(pm_->alarms().records().empty());
  const AlarmRecord& alarm = pm_->alarms().records().back();
  EXPECT_EQ(alarm.code, Alarm::PumpDownTimeout);
  EXPECT_NEAR(alarm.detail.value, 0.06, 1e-6);
  EXPECT_NEAR(alarm.detail.limit, 0.05, 1e-9);
  EXPECT_EQ(alarm.raisedAtMs, alarm.lastAtMs);
  ASSERT_EQ(pm_->ackAlarm(alarm.id, "kim"), AlarmReply::Ok);
  tick(60'000);
  EXPECT_EQ(state(), PMState::Hold);
  EXPECT_EQ(pm_->clearAlarm(alarm.id, "kim"), AlarmReply::CauseRemains);
  EXPECT_EQ(alarm.count, 1);

  pressure(0.049);
  tick();
  EXPECT_EQ(state(), PMState::Pump);
  EXPECT_EQ(pm_->clearAlarm(alarm.id, "kim"), AlarmReply::Ok);
  tick(6'000);
  EXPECT_EQ(state(), PMState::Done);
  EXPECT_EQ(pm_->snapshot().result, WaferResult::CompleteWithAlarm);
}

TEST_F(PmcAlarm, GateInhibitKeepsThePmDisabledWhileThePressureIsHigh) {
  pressure(0.11);
  tick(15'000);
  ASSERT_EQ(state(), PMState::Disabled);
  ASSERT_FALSE(pm_->alarms().records().empty());
  const AlarmRecord& alarm = pm_->alarms().records().back();
  EXPECT_EQ(alarm.code, Alarm::GateInhibit);
  EXPECT_EQ(alarm.raisedAtMs, 15'000);
  EXPECT_NEAR(alarm.detail.value, 0.11, 1e-6);
  EXPECT_NEAR(alarm.detail.limit, 0.10, 1e-9);
  tick();
  (void)pm_->ackAlarm(alarm.id, "kim");
  EXPECT_EQ(pm_->clearAlarm(alarm.id, "kim"), AlarmReply::CauseRemains);
  EXPECT_EQ(pm_->handle(Cmd::Enable).reason, Reason::FaultActive);
  pressure(0.099);
  tick();
  EXPECT_EQ(pm_->clearAlarm(alarm.id, "kim"), AlarmReply::Ok);
  EXPECT_TRUE(pm_->handle(Cmd::Enable).accepted);
}

// An operator's ABORT ends the run in the middle of a pulse. That is not a broken valve.
TEST_F(PmcAlarm, AbortDuringAPulseIsNotAMissingPulse) {
  runToAld();
  plc("PM1.Pulse.Step", 0);
  tick();
  ASSERT_TRUE(pm_->handle(Cmd::Abort).accepted);
  plc("PM1.Pulse.State", 3);
  tick(1'000);
  EXPECT_TRUE(pm_->alarms().records().empty());
}

// Spec 4.3 lists WT-01 under SYSTEM.
TEST_F(PmcAlarm, UnloadWaitIsRecordedForTheSystem) {
  runToAld();
  plc("PM1.Pulse.Cycle", 40);
  plc("PM1.Pulse.State", 2);
  pressure(0.02);
  for (int i = 0; i < 10'000 && state() != PMState::Done; ++i) tick();
  tick(20'010);
  ASSERT_EQ(pm_->alarms().records().size(), 1U);
  EXPECT_EQ(pm_->alarms().records()[0].code, Alarm::UnloadWaitTooLong);
  EXPECT_EQ(pm_->alarms().records()[0].module, "SYSTEM");
  EXPECT_FALSE(pm_->alarms().anyActive());
}

// One miss is a warning only. It must not keep other alarms from being cleared.
TEST_F(PmcAlarm, OneMissDoesNotBlockClearingAnotherAlarm) {
  runToAld();
  pulse(0, 0.314, 0);
  pulse(2, 0.0, 0);
  plc("PM1.Pulse.Cycle", 40);
  plc("PM1.Pulse.State", 2);
  tick();
  ASSERT_EQ(state(), PMState::Post);
  pressure(0.06);
  for (int i = 0; i < 10'000 && state() != PMState::Hold; ++i) tick();
  ASSERT_EQ(state(), PMState::Hold);
  const std::uint32_t id = pm_->alarms().records().back().id;
  ASSERT_EQ(pm_->ackAlarm(id, "kim"), AlarmReply::Ok);
  pressure(0.02);
  tick();
  EXPECT_EQ(pm_->clearAlarm(id, "kim"), AlarmReply::Ok);
}

// Spec 4.3: DISABLE. Finishing a PM with a dead valve is no use, only another PM brings it back.
TEST_F(PmcAlarm, ValveStillStuckInSeasonEndsThePm) {
  ASSERT_TRUE(pm_->handle(Cmd::Disable).accepted);
  ASSERT_TRUE(pm_->handle(Cmd::StartPm).accepted);
  for (int i = 0; i < 10'000 && state() != PMState::Season; ++i) tick();
  ASSERT_EQ(state(), PMState::Season);
  pressure(1.0);
  tick();
  plc("PM1.Pulse.State", 1);
  pulse(0, 0.0, 0);
  pulse(2, 0.261, 0);
  EXPECT_EQ(state(), PMState::Season);
  EXPECT_FALSE(pm_->alarms().anyActive());
  pulse(0, 0.0, 1);
  pulse(2, 0.261, 1);
  EXPECT_EQ(state(), PMState::Disabled);
  const auto& records = pm_->alarms().records();
  ASSERT_EQ(records.size(), 2U);
  EXPECT_EQ(records[1].code, Alarm::MissingPulse);
  EXPECT_EQ(records[1].detail.cycle, 2);
  EXPECT_EQ(records[1].count, 1);
  pressure(0.02);
  tick();
  EXPECT_FALSE(pm_->handle(Cmd::Enable).accepted);
  EXPECT_TRUE(pm_->handle(Cmd::StartPm).accepted);
}

TEST_F(PmcAlarm, WaferAbortedBeforeAldHasNoPulses) {
  runToAld();
  pulse(0, 0.314, 0);
  pulse(2, 0.261, 0);
  plc("PM1.Pulse.Cycle", 40);
  plc("PM1.Pulse.State", 2);
  pressure(0.02);
  for (int i = 0; i < 10'000 && state() != PMState::Done; ++i) tick();
  EXPECT_EQ(pm_->waferFdc().dp[0].count, 1);
  pm_->setWaferInside(false);
  tick();
  pm_->setWaferInside(true);
  ASSERT_TRUE(pm_->handle(Cmd::Run).accepted);
  ASSERT_TRUE(pm_->handle(Cmd::Abort).accepted);
  for (int i = 0; i < 10'000 && state() != PMState::Done; ++i) tick();
  ASSERT_EQ(state(), PMState::Done);
  EXPECT_EQ(pm_->waferFdc().dp[0].count, 0);
}

// Other pulse times give another dP, so the golden of the last recipe does not apply.
TEST_F(PmcAlarm, RecipeWithoutAGoldenIsNotJudged) {
  ASSERT_TRUE(pm_->loadRecipe(convertRecipe({}).recipe));
  runToAld();
  for (int cycle = 0; cycle < 3; ++cycle) {
    pulse(0, 0.0, cycle);
    pulse(2, 0.0, cycle);
  }
  EXPECT_EQ(state(), PMState::Ald);
  EXPECT_TRUE(pm_->alarms().records().empty());
}

// Spec 4.3, PM-TC-02: HTR_OK = 0 and below 295 C.
TEST_F(PmcAlarm, BrokenHeaterWireKeepsThePmDisabledUntilItIsRepaired) {
  tick();
  plc("PM1.Heater.Ok", 0.0);
  tick(1'000);
  EXPECT_EQ(state(), PMState::Idle);  // still hot
  EXPECT_TRUE(pm_->alarms().records().empty());
  plc("PM1.Heater.TempPV", 294.9);
  tick();
  EXPECT_EQ(state(), PMState::Disabled);
  const auto& records = pm_->alarms().records();
  ASSERT_EQ(records.size(), 1U);
  EXPECT_EQ(records[0].code, Alarm::HeaterDeviation);
  EXPECT_NEAR(records[0].detail.value, 294.9, 1e-3);
  EXPECT_EQ(records[0].detail.limit, 295.0);

  EXPECT_EQ(pm_->ackAlarm(records[0].id, "kim"), AlarmReply::Ok);
  EXPECT_EQ(pm_->clearAlarm(records[0].id, "kim"), AlarmReply::CauseRemains);
  EXPECT_EQ(pm_->handle(Cmd::Enable).reason, Reason::FaultActive);
  EXPECT_EQ(pm_->handle(Cmd::StartPm).reason, Reason::FaultActive);
  plc("PM1.Heater.Ok", 1.0);
  tick();
  EXPECT_EQ(pm_->clearAlarm(records[0].id, "kim"), AlarmReply::Ok);
  EXPECT_TRUE(pm_->handle(Cmd::Enable).accepted);
}
