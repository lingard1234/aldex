// FdcMonitor, AlarmManager, MaintenanceManager (W4). PMC spec sections 4, 6 and 8.
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "aldex/common/StepTable.hpp"
#include "aldex/pmc/AlarmManager.hpp"
#include "aldex/pmc/FdcMonitor.hpp"
#include "aldex/pmc/PMStateMachine.hpp"
#include "aldex/testing/Planned.hpp"

using namespace aldex::pmc;

namespace {

constexpr std::array kGolden{0.314, 0.261};  // PM1 of the prototype

Pulse pulse(AldSource source, double deltaTorr, int cycle = 1, double baseTorr = 1.0) {
  return {.source = source, .baseTorr = baseTorr, .peakTorr = baseTorr + deltaTorr, .cycle = cycle};
}
Pulse tma(double deltaTorr, int cycle = 1) { return pulse(AldSource::Ald1, deltaTorr, cycle); }
Pulse h2o(double deltaTorr, int cycle = 1) { return pulse(AldSource::Ald2, deltaTorr, cycle); }

FdcMonitor monitor(std::array<double, 2> golden = kGolden) {
  FdcMonitor fdc(FdcParams{.goldenTorr = golden});
  fdc.startRun();
  return fdc;
}

// Wafers that lock the throttle valve at these positions. Returns the last one.
template <std::size_t N>
WaferFdc closeWafers(FdcMonitor& fdc, const std::array<double, N>& lockPct) {
  WaferFdc last;
  for (const double pct : lockPct) last = fdc.closeWafer(pct);
  return last;
}

AlarmManager manager(const bool& causeGone) {
  return AlarmManager([&causeGone](const AlarmRecord&) { return causeGone; });
}

}  // namespace

// FdcMonitor
TEST(FdcMonitor, JudgesPeakMinusBaseline) {
  FdcMonitor fdc = monitor();
  for (const double base : {0.02, 1.0, 2.5}) {
    EXPECT_EQ(fdc.onPulseEnd(pulse(AldSource::Ald1, kGolden[0], 1, base)).code, Alarm::None);
  }
  // The peak alone is as high as that of a good pulse, but nothing rose.
  EXPECT_EQ(fdc.onPulseEnd(pulse(AldSource::Ald1, 0.0, 1, 1.314)).code, Alarm::MissingPulseOnce);
}
TEST(FdcMonitor, PulseBelow20PercentOfGoldenIsMissing) {
  for (const auto& [ratio, missed] : {std::pair{0.0, 1}, {0.199, 1}, {0.201, 0}, {1.0, 0}}) {
    FdcMonitor fdc = monitor();
    (void)fdc.onPulseEnd(h2o(ratio * kGolden[1]));
    EXPECT_EQ(fdc.consecutiveMissed(), missed) << ratio;
  }
  // Exactly 20 %. Without a base pressure nothing is lost to rounding.
  FdcMonitor fdc = monitor();
  (void)fdc.onPulseEnd(pulse(AldSource::Ald1, 0.20 * kGolden[0], 1, 0.0));
  EXPECT_EQ(fdc.consecutiveMissed(), 0);
}
TEST(FdcMonitor, OneMissedPulseIsAWarning) {
  FdcMonitor fdc = monitor();
  const FdcWarning w = fdc.onPulseEnd(tma(0.003, 7));
  EXPECT_EQ(w.code, Alarm::MissingPulseOnce);
  EXPECT_EQ(severityOf(w.code), Severity::Warning);
  // What was measured and what it was judged by.
  EXPECT_NEAR(w.detail.value, 0.003, 1e-9);
  EXPECT_NEAR(w.detail.limit, 0.0628, 1e-9);
  EXPECT_EQ(w.detail.cycle, 7);
  EXPECT_EQ(w.detail.source, AldSource::Ald1);
}
TEST(FdcMonitor, TwoInARowRaiseTheAlarm) {
  FdcMonitor fdc = monitor();
  PMStateMachine sm;
  sm.forceState(PMState::Ald);
  Context ctx;
  (void)fdc.onPulseEnd(tma(0.0, 1));
  ctx.consecutiveMissedPulses = fdc.consecutiveMissed();
  EXPECT_EQ(sm.onTickMs(10, ctx), Alarm::None);
  (void)fdc.onPulseEnd(h2o(kGolden[1], 1));                  // the other valve works
  EXPECT_EQ(fdc.onPulseEnd(tma(0.0, 2)).code, Alarm::None);  // no warning next to the alarm
  ctx.consecutiveMissedPulses = fdc.consecutiveMissed();
  EXPECT_EQ(sm.onTickMs(10, ctx), Alarm::MissingPulse);
  EXPECT_EQ(fdc.lastMissed().cycle, 2);
}
TEST(FdcMonitor, GoodPulseResetsTheCount) {
  FdcMonitor fdc = monitor();
  EXPECT_EQ(fdc.onPulseEnd(tma(0.0)).code, Alarm::MissingPulseOnce);
  EXPECT_TRUE(fdc.valveSuspect());
  EXPECT_EQ(fdc.onPulseEnd(tma(kGolden[0])).code, Alarm::None);
  EXPECT_FALSE(fdc.valveSuspect());
  EXPECT_EQ(fdc.onPulseEnd(tma(0.0)).code, Alarm::MissingPulseOnce);
  EXPECT_EQ(fdc.consecutiveMissed(), 1);
}
TEST(FdcMonitor, OneMissOfEachValveIsNotTwoInARow) {
  FdcMonitor fdc = monitor();
  (void)fdc.onPulseEnd(tma(0.0));
  (void)fdc.onPulseEnd(h2o(0.0));
  EXPECT_EQ(fdc.consecutiveMissed(), 1);
}
TEST(FdcMonitor, DeviationAbove10PercentIsAWarning) {
  for (const auto& [ratio, code] : {std::pair{0.899, Alarm::PulseDeviation},
                                    {0.901, Alarm::None},
                                    {1.099, Alarm::None},
                                    {1.101, Alarm::PulseDeviation}}) {
    FdcMonitor fdc = monitor();
    EXPECT_EQ(fdc.onPulseEnd(tma(ratio * kGolden[0])).code, code) << ratio;
  }
  // Once per wafer, or 40 cycles would give 40 warnings.
  FdcMonitor fdc = monitor();
  EXPECT_EQ(fdc.onPulseEnd(tma(0.5 * kGolden[0])).code, Alarm::PulseDeviation);
  EXPECT_EQ(fdc.onPulseEnd(tma(0.5 * kGolden[0])).code, Alarm::None);
  fdc.startRun();
  EXPECT_EQ(fdc.onPulseEnd(tma(0.5 * kGolden[0])).code, Alarm::PulseDeviation);
}
// Gas of a pulse is gone again after its purge. A rise that stays comes from something else, such
// as the chamber filling up after a pump-down, and says nothing about the valve.
TEST(FdcMonitor, RiseThatStaysIsNotJudged) {
  FdcMonitor fdc = monitor();
  (void)fdc.onPulseEnd(tma(0.0));
  ASSERT_TRUE(fdc.valveSuspect());
  Pulse filling = tma(kGolden[0]);
  filling.baseTorr = 0.02;
  filling.peakTorr = filling.endTorr = 1.0;
  EXPECT_EQ(fdc.onPulseEnd(filling).code, Alarm::None);
  EXPECT_TRUE(fdc.valveSuspect());
  EXPECT_EQ(fdc.consecutiveMissed(), 1);
  EXPECT_EQ(fdc.closeWafer(std::nullopt).dp[0].count, 1);

  Pulse good = tma(kGolden[0]);
  good.endTorr = good.baseTorr + 0.1 * kGolden[0];  // not quite purged yet
  EXPECT_EQ(fdc.onPulseEnd(good).code, Alarm::None);
  EXPECT_FALSE(fdc.valveSuspect());
}
TEST(FdcMonitor, EachPmHasItsOwnGolden) {
  FdcMonitor pm1 = monitor();
  FdcMonitor pm3 = monitor({1.04 * kGolden[0], 1.04 * kGolden[1]});
  const Pulse p = tma(0.92 * kGolden[0]);
  EXPECT_EQ(pm1.onPulseEnd(p).code, Alarm::None);
  EXPECT_EQ(pm3.onPulseEnd(p).code, Alarm::PulseDeviation);
}
TEST(FdcMonitor, WithoutAGoldenNothingIsJudged) {
  FdcMonitor fdc = monitor({0.0, 0.0});
  EXPECT_EQ(fdc.onPulseEnd(tma(0.0)).code, Alarm::None);
  EXPECT_EQ(fdc.consecutiveMissed(), 0);
  EXPECT_FALSE(fdc.valveSuspect());
}
// The pulse is over when the next one starts. The sample taken then belongs to the new one.
TEST(FdcMonitor, SamplesBecomePulses) {
  using namespace aldex::common;
  constexpr std::uint16_t kPurge = kValvePurgeA | kValvePurgeB;
  FdcMonitor fdc = monitor();
  const auto at = [&fdc](double torr, std::uint16_t valves, int done) {
    return fdc.sample({.torr = torr, .running = valves != 0, .valves = valves, .cyclesDone = done});
  };
  EXPECT_EQ(at(1.0, 0, 0).code, Alarm::None);  // not started: the base of the first pulse
  EXPECT_EQ(at(1.1, kPurge | kValveAld1, 0).code, Alarm::None);
  EXPECT_EQ(at(1.2, kPurge | kValveAld1, 0).code, Alarm::None);
  EXPECT_EQ(at(1.314, kPurge, 0).code, Alarm::None);  // the valve closes a little late
  EXPECT_EQ(at(1.0, kPurge, 0).code, Alarm::None);
  EXPECT_EQ(at(1.0, kPurge | kValveAld2, 0).code, Alarm::None);  // judges the good TMA pulse
  EXPECT_EQ(at(1.0, kPurge, 0).code, Alarm::None);
  const FdcWarning w = at(1.3, kPurge | kValveAld1, 1);  // judges the H2O pulse
  EXPECT_EQ(w.code, Alarm::MissingPulseOnce);
  EXPECT_EQ(w.detail.source, AldSource::Ald2);
  EXPECT_EQ(w.detail.cycle, 1);
  // The run ends: the last pulse is judged too.
  EXPECT_EQ(at(1.0, 0, 2).code, Alarm::None);
  const WaferFdc wafer = fdc.closeWafer(std::nullopt);
  EXPECT_EQ(wafer.dp[0].count, 2);
  EXPECT_NEAR(wafer.dp[0].meanTorr, 0.307, 1e-9);
  EXPECT_NEAR(wafer.dp[0].stdTorr, 0.007, 1e-9);
  EXPECT_NEAR(wafer.dp[0].minTorr, 0.300, 1e-9);
  EXPECT_EQ(wafer.missed, 1);
}
TEST(FdcMonitor, PulseThatWasCutOffIsNotJudged) {
  using namespace aldex::common;
  FdcMonitor fdc = monitor();
  (void)fdc.sample({.torr = 1.0});
  (void)fdc.sample({.torr = 1.0, .running = true, .valves = kValveAld1});
  fdc.discardPulse();
  EXPECT_EQ(fdc.sample({.torr = 1.0}).code, Alarm::None);
  EXPECT_EQ(fdc.consecutiveMissed(), 0);
}
TEST(FdcMonitor, BaselineComesFromFirstFiveWafers) {
  FdcMonitor fdc = monitor();
  // Mean 38, sigma 1.
  EXPECT_FALSE(closeWafers(fdc, std::array{37.0, 39.0, 37.0, 39.0, 38.0}).tvUclPct.has_value());
  const WaferFdc sixth = fdc.closeWafer(38.0);
  EXPECT_NEAR(sixth.tvUclPct.value_or(0.0), 38.0 + 3.0 * std::sqrt(0.8), 1e-9);
  EXPECT_EQ(fdc.closeWafer(39.0).tvUclPct, sixth.tvUclPct);  // later ones do not move it
  // All the same: sigma is at least 0.2 %p.
  fdc.resetBaseline();
  EXPECT_NEAR(
      closeWafers(fdc, std::array{38.0, 38.0, 38.0, 38.0, 38.0, 38.0}).tvUclPct.value_or(0.0), 38.6,
      1e-9);
}
TEST(FdcMonitor, LockPositionAboveUclIsAWarning) {
  FdcMonitor fdc = monitor();
  EXPECT_EQ(closeWafers(fdc, std::array{38.0, 38.0, 38.0, 38.0, 38.0, 38.59}).tvHigh.code,
            Alarm::None);
  const FdcWarning w = fdc.closeWafer(38.61).tvHigh;
  EXPECT_EQ(w.code, Alarm::TvLockHigh);
  EXPECT_NEAR(w.detail.value, 38.61, 1e-9);
  EXPECT_NEAR(w.detail.limit, 38.6, 1e-9);
  EXPECT_EQ(fdc.closeWafer(38.61).tvHigh.code, Alarm::None);  // once per baseline
}
TEST(FdcMonitor, FiveRisesInARowAreAWarning) {
  FdcMonitor fdc = monitor();
  EXPECT_EQ(closeWafers(fdc, std::array{38.00, 38.01, 38.02, 38.03, 38.04}).tvTrend.code,
            Alarm::None);
  EXPECT_EQ(fdc.closeWafer(38.05).tvTrend.code, Alarm::TvLockTrend);
  fdc.resetBaseline();
  EXPECT_EQ(
      closeWafers(fdc, std::array{38.00, 38.01, 38.02, 38.03, 38.04, 38.04, 38.05}).tvTrend.code,
      Alarm::None);  // a wafer without a rise starts the count again
}

// AlarmManager
TEST(AlarmManager, AlarmGoesFromActiveToAckedToCleared) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t id = alarms.raise(Alarm::MissingPulse, "PM1", 1'000);
  const AlarmRecord& record = alarms.records().front();
  EXPECT_EQ(record.state, AlarmState::Active);
  EXPECT_TRUE(alarms.anyActive());
  EXPECT_EQ(alarms.clear(id, "kim", 1'500), AlarmReply::NotAcked);
  EXPECT_EQ(record.state, AlarmState::Active);
  EXPECT_EQ(alarms.ack(id, "kim", 2'000), AlarmReply::Ok);
  EXPECT_EQ(record.state, AlarmState::Acked);
  EXPECT_TRUE(alarms.anyActive());  // still blocks a job
  EXPECT_EQ(alarms.ack(id, "lee", 2'500), AlarmReply::NotActive);
  EXPECT_EQ(alarms.clear(id, "lee", 3'000), AlarmReply::Ok);
  EXPECT_EQ(record.state, AlarmState::Cleared);
  EXPECT_FALSE(alarms.anyActive());
  EXPECT_EQ(record.raisedAtMs, 1'000);
  EXPECT_EQ(record.ackedAtMs, 2'000);
  EXPECT_EQ(record.ackedBy, "kim");
  EXPECT_EQ(record.clearedAtMs, 3'000);
  EXPECT_EQ(record.clearedBy, "lee");
  EXPECT_EQ(alarms.clear(id, "lee", 4'000), AlarmReply::NotActive);
  EXPECT_EQ(alarms.ack(id + 1, "kim", 4'000), AlarmReply::UnknownAlarm);
}
TEST(AlarmManager, ClearIsRefusedWhileTheCauseRemains) {
  const auto causeGone = std::make_unique<bool>(false);
  AlarmManager alarms = manager(*causeGone);
  const std::uint32_t id = alarms.raise(Alarm::PumpDownTimeout, "PM1", 0);
  ASSERT_EQ(alarms.ack(id, "kim", 1), AlarmReply::Ok);
  EXPECT_EQ(alarms.clear(id, "kim", 2), AlarmReply::CauseRemains);
  EXPECT_EQ(alarms.records().front().state, AlarmState::Acked);
  EXPECT_EQ(alarms.records().front().clearedAtMs, -1);
  *causeGone = true;
  EXPECT_EQ(alarms.clear(id, "kim", 3), AlarmReply::Ok);
}
// The CTC gets what changed since it last asked, so no change may go unnoticed.
TEST(AlarmManager, EveryChangeRaisesTheRevision) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  std::uint64_t last = alarms.revision();
  const auto changed = [&] {
    const std::uint64_t before = std::exchange(last, alarms.revision());
    return last > before && alarms.records().back().revision == last;
  };
  const std::uint32_t id = alarms.raise(Alarm::PumpDownTimeout, "PM1", 1);
  EXPECT_TRUE(changed());
  (void)alarms.raise(Alarm::PumpDownTimeout, "PM1", 2);
  EXPECT_TRUE(changed());
  ASSERT_EQ(alarms.ack(id, "kim", 3), AlarmReply::Ok);
  EXPECT_TRUE(changed());
  ASSERT_EQ(alarms.clear(id, "kim", 4), AlarmReply::Ok);
  EXPECT_TRUE(changed());
  (void)alarms.raise(Alarm::PumpDownTimeout, "PM1", 5);
  EXPECT_TRUE(changed());
  alarms.newJob(6);
  EXPECT_TRUE(changed());
  EXPECT_EQ(alarms.ack(id, "kim", 7), AlarmReply::NotActive);
  EXPECT_EQ(alarms.revision(), last);
}

// The CTC may not have been told about the CLEAR yet, and would show the alarm as active for ever.
TEST(AlarmManager, FullHistoryDropsTheRecordThatChangedLongestAgo) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t id = alarms.raise(Alarm::PumpDownTimeout, "PM1", 0);
  while (alarms.records().size() < AlarmManager::kMaxRecords) {
    (void)alarms.raise(Alarm::MissingPulseOnce, "PM1", 1);
  }
  ASSERT_EQ(alarms.ack(id, "kim", 2), AlarmReply::Ok);
  ASSERT_EQ(alarms.clear(id, "kim", 3), AlarmReply::Ok);
  (void)alarms.raise(Alarm::MissingPulseOnce, "PM1", 4);
  ASSERT_EQ(alarms.records().size(), AlarmManager::kMaxRecords);
  EXPECT_EQ(alarms.records()[0].id, id);
  EXPECT_EQ(alarms.records()[1].id, id + 2);
}

TEST(AlarmManager, WarningsNeedNoAck) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t id = alarms.raise(Alarm::MissingPulseOnce, "PM1", 0);
  EXPECT_EQ(alarms.records().front().state, AlarmState::Recorded);
  EXPECT_FALSE(alarms.anyActive());
  EXPECT_EQ(alarms.ack(id, "kim", 1), AlarmReply::NotActive);
}
TEST(AlarmManager, SameActiveAlarmOnlyAddsToTheCount) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t id = alarms.raise(Alarm::PumpDownTimeout, "PM1", 1'000, {.value = 0.06});
  EXPECT_EQ(alarms.raise(Alarm::PumpDownTimeout, "PM1", 2'000, {.value = 0.09}), id);
  (void)alarms.ack(id, "kim", 2'500);
  EXPECT_EQ(alarms.raise(Alarm::PumpDownTimeout, "PM1", 3'000), id);  // ACKED is active too
  ASSERT_EQ(alarms.records().size(), 1U);
  const AlarmRecord& record = alarms.records().front();
  EXPECT_EQ(record.count, 3);
  EXPECT_EQ(record.raisedAtMs, 1'000);
  EXPECT_EQ(record.lastAtMs, 3'000);
  EXPECT_EQ(record.detail.value, 0.06);  // the first evidence stays
}
TEST(AlarmManager, AlarmAfterClearIsANewRecord) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t id = alarms.raise(Alarm::GateInhibit, "PM1", 1'000);
  (void)alarms.ack(id, "kim", 2'000);
  (void)alarms.clear(id, "kim", 3'000);
  EXPECT_NE(alarms.raise(Alarm::GateInhibit, "PM1", 4'000), id);
  ASSERT_EQ(alarms.records().size(), 2U);
  EXPECT_EQ(alarms.records()[0].raisedAtMs, 1'000);
  EXPECT_EQ(alarms.records()[0].clearedAtMs, 3'000);
  EXPECT_EQ(alarms.records()[0].count, 1);
  EXPECT_EQ(alarms.records()[1].state, AlarmState::Active);
}
TEST(AlarmManager, SameCodeOnAnotherModuleIsSeparate) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t pm1 = alarms.raise(Alarm::GateInhibit, "PM1", 0);
  EXPECT_NE(alarms.raise(Alarm::GateInhibit, "PM2", 0), pm1);
  EXPECT_EQ(alarms.records().size(), 2U);
}
TEST(AlarmManager, NewJobClosesAlarmsButKeepsHistory) {
  const bool causeGone = false;  // a new job does not ask for it
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t done = alarms.raise(Alarm::MissingPulseOnce, "PM1", 500);
  (void)alarms.raise(Alarm::MissingPulse, "PM1", 1'000);
  alarms.newJob(9'000);
  EXPECT_FALSE(alarms.anyActive());
  ASSERT_EQ(alarms.records().size(), 2U);
  EXPECT_EQ(alarms.records()[0].id, done);
  EXPECT_EQ(alarms.records()[0].clearedAtMs, -1);  // a warning was never open
  EXPECT_EQ(alarms.records()[1].state, AlarmState::Cleared);
  EXPECT_EQ(alarms.records()[1].clearedAtMs, 9'000);
  EXPECT_EQ(alarms.records()[1].clearedBy, "JOB-NEW");
  EXPECT_NE(alarmText(alarms.records()[1]).find("CLOSED BY JOB-NEW"), std::string::npos);
}
TEST(AlarmManager, FullHistoryNeverDropsAnActiveAlarm) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  const std::uint32_t active = alarms.raise(Alarm::MissingPulse, "PM1", 0);
  for (std::size_t i = 0; i < AlarmManager::kMaxRecords; ++i) {
    (void)alarms.raise(Alarm::MissingPulseOnce, "PM1", 1);
  }
  EXPECT_EQ(alarms.records().size(), AlarmManager::kMaxRecords);
  EXPECT_EQ(alarms.records().front().id, active);
}
TEST(AlarmManager, TextNamesTheMeasuredCause) {
  const bool causeGone = true;
  AlarmManager alarms = manager(causeGone);
  (void)alarms.raise(Alarm::MissingPulse, "PM1", 0,
                     {.value = 0.003, .limit = 0.0628, .cycle = 2, .source = AldSource::Ald1});
  EXPECT_EQ(alarmText(alarms.records().front()),
            "ALD1 TMA pulse missing again, cycle 2: dP 0.003 Torr, needs 0.063 Torr");
}

// MaintenanceManager
TEST(MaintenanceManager, RateOfRiseLimitIsInclusive) {
  ALDEX_PLANNED("W4", "5.0 mTorr/min passes, 5.1 fails");
}
TEST(MaintenanceManager, SeasoningResetsWallThickness) {
  ALDEX_PLANNED("W4", "accumulated thickness is 0 after a passed leak check");
}
TEST(MaintenanceManager, MonitorLimitsAreInclusive) {
  ALDEX_PLANNED("W4", "3 % and 20 particles pass; 3.1 % or 21 fail");
}
TEST(MaintenanceManager, ApprovalResetsTheSpcBaseline) {
  ALDEX_PLANNED("W4", "the next five wafers build a new one");
}
TEST(MaintenanceManager, WallThicknessOf3MicronsRequiresCleaning) {
  ALDEX_PLANNED("W4", "PM-CLN-01, then DISABLED after unload");
}
