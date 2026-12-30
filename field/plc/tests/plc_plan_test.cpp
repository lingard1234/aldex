// Soft PLC: scan engine, function blocks, hard interlocks, pulse table, black box (W3).
#include <cstdint>

#include "aldex/plc/ScanStats.hpp"
#include "aldex/testing/Planned.hpp"

using aldex::plc::ScanStats;
using aldex::plc::ScanSummary;

// PLC-01 scan engine
TEST(PLC01, InputsStayFixedDuringOneScan) {
  ALDEX_PLANNED("W3", "a plant change mid-scan is seen in the next scan only");
}
TEST(PLC01, OutputsReachThePlantOnceAtScanEnd) {
  ALDEX_PLANNED("W3", "the %Q image is written in one step");
}
TEST(PLC01, OverrunIsCounted) {
  constexpr std::int64_t kMs = ScanStats::kPeriodNs;
  ScanStats stats;
  stats.record(0, 0, kMs);  // exactly 1 ms is still on time
  EXPECT_EQ(stats.summary().overruns, 0U);
  EXPECT_EQ(stats.summary().deadlineMisses, 0U);
  stats.record(kMs, kMs, 2 * kMs + 1);
  EXPECT_EQ(stats.summary().overruns, 1U);
  EXPECT_EQ(stats.summary().deadlineMisses, 1U);
}
TEST(PLC01, LateStartMissesTheDeadlineWithoutAnOverrun) {
  constexpr std::int64_t kMs = ScanStats::kPeriodNs;
  ScanStats stats;
  stats.record(0, 900'000, kMs + 1);  // woke up 0.9 ms late, ran for 0.1 ms
  EXPECT_EQ(stats.summary().overruns, 0U);
  EXPECT_EQ(stats.summary().deadlineMisses, 1U);
}
TEST(PLC01, JitterIsTheDistanceFromOneMillisecond) {
  ScanStats stats;
  stats.record(0, 0, 10'000);
  EXPECT_DOUBLE_EQ(stats.summary().jitterMaxUs, 0.0);  // one scan has no interval yet
  stats.record(1'000'000, 1'030'000, 1'040'000);       // 1.03 ms after the first
  stats.record(2'000'000, 2'010'000, 2'020'000);       // 0.98 ms after the second
  EXPECT_DOUBLE_EQ(stats.summary().jitterP50Us, 20.0);
  EXPECT_DOUBLE_EQ(stats.summary().jitterP99Us, 30.0);
  EXPECT_DOUBLE_EQ(stats.summary().jitterMaxUs, 30.0);
}
TEST(PLC01, StatisticsCoverTheWindowButTheWorstCaseIsKept) {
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
  ALDEX_PLANNED("W3", "Q is off at PT - 1 scan and on at PT");
}
TEST(PLC02, TonRestartsWhenInputDrops) { ALDEX_PLANNED("W3", "elapsed time returns to 0"); }
TEST(PLC02, TofHoldsOutputForPresetTime) {
  ALDEX_PLANNED("W3", "Q stays on for PT after IN turns off");
}
TEST(PLC02, RisingEdgeLastsOneScan) { ALDEX_PLANNED("W3", "R_TRIG pulses once while IN stays on"); }
TEST(PLC02, CounterCountsEdgesNotScans) { ALDEX_PLANNED("W3", "CTU adds one per rising edge"); }
TEST(PLC02, NonPositivePresetIsRejected) {
  ALDEX_PLANNED("W3", "PT = 0 or negative fails at construction");
}

// PLC-03 hard interlocks. IDs from the PMC spec, section 5.1
TEST(PLC03, Il02BlocksLoadLockDoorAndGateTogether) {
  ALDEX_PLANNED("W3", "atmosphere door and TM gate are never both open");
}
TEST(PLC03, Il03BlocksLoadLockGateAbove100mTorr) {
  ALDEX_PLANNED("W3", "LL gate needs LL pressure below 0.1 Torr");
}
TEST(PLC03, Il05BlocksPmGateOnPressureOrOpenAldValve) {
  ALDEX_PLANNED("W3", "needs P_PM <= P_TM and ALD1, ALD2 closed");
}
TEST(PLC03, Il07BlocksTmaAndH2oTogether) {
  ALDEX_PLANNED("W3", "the two precursor valves are never both open");
}
TEST(PLC03, Il09AllowsOnlyOneTmGate) { ALDEX_PLANNED("W3", "one of PM1-3, LL-A, LL-B at a time"); }
TEST(PLC03, Il11BlocksHeaterWithoutHeaterOk) {
  ALDEX_PLANNED("W3", "no heater output while HTR_OK = 0");
}
TEST(PLC03, StillBlocksWhenSoftInterlockIsBypassed) {
  ALDEX_PLANNED("W3", "a direct PLC command is masked at the output");
}
TEST(PLC03, RecordsWhichInterlockBlocked) {
  ALDEX_PLANNED("W3", "the interlock ID is left in the %M area");
}
TEST(PLC03, BadTableStartsWithDangerousOutputsOff) {
  ALDEX_PLANNED("W3", "load or CRC failure keeps every dangerous output off");
}
TEST(PLC03, RandomCommandsNeverProduceForbiddenOutputs) {
  ALDEX_PLANNED("W3", "property test over random commands and pressures");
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
