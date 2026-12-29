// FdcMonitor, AlarmManager, MaintenanceManager (W4). PMC spec sections 4, 6 and 8.
#include "aldex/testing/Planned.hpp"

// FdcMonitor
TEST(FdcMonitor, JudgesPeakMinusBaseline) {
  ALDEX_PLANNED("W4", "a shifted base pressure alone is not a missing pulse");
}
TEST(FdcMonitor, PulseBelow20PercentOfGoldenIsMissing) {
  ALDEX_PLANNED("W4", "at or above 20 % is not");
}
TEST(FdcMonitor, OneMissedPulseIsAWarning) {
  ALDEX_PLANNED("W4", "FDC-MP-00, the wafer continues");
}
TEST(FdcMonitor, TwoInARowRaiseTheAlarm) { ALDEX_PLANNED("W4", "FDC-MP-01"); }
TEST(FdcMonitor, GoodPulseResetsTheCount) {
  ALDEX_PLANNED("W4", "miss, good, miss stays a warning");
}
TEST(FdcMonitor, DeviationAbove10PercentIsAWarning) { ALDEX_PLANNED("W4", "FDC-PK-01"); }
TEST(FdcMonitor, EachPmHasItsOwnGolden) {
  ALDEX_PLANNED("W4", "the same peak can pass on PM1 and warn on PM2");
}
TEST(FdcMonitor, BaselineComesFromFirstFiveWafers) {
  ALDEX_PLANNED("W4", "UCL = mean + 3 sigma, sigma at least 0.2 %p");
}
TEST(FdcMonitor, LockPositionAboveUclIsAWarning) { ALDEX_PLANNED("W4", "FDC-TV-01"); }
TEST(FdcMonitor, FiveRisesInARowAreAWarning) { ALDEX_PLANNED("W4", "FDC-TV-02"); }

// AlarmManager
TEST(AlarmManager, AlarmGoesFromActiveToAckedToCleared) {
  ALDEX_PLANNED("W4", "CLEAR before ACK is refused");
}
TEST(AlarmManager, ClearIsRefusedWhileTheCauseRemains) { ALDEX_PLANNED("W4", "stays ACKED"); }
TEST(AlarmManager, WarningsNeedNoAck) {
  ALDEX_PLANNED("W4", "recorded only, anyActive() stays false");
}
TEST(AlarmManager, SameActiveAlarmOnlyAddsToTheCount) {
  ALDEX_PLANNED("W4", "one record, count 2, last time updated");
}
TEST(AlarmManager, AlarmAfterClearIsANewRecord) {
  ALDEX_PLANNED("W4", "the old record keeps its times");
}
TEST(AlarmManager, SameCodeOnAnotherModuleIsSeparate) {
  ALDEX_PLANNED("W4", "key is code + module");
}
TEST(AlarmManager, NewJobClosesAlarmsButKeepsHistory) { ALDEX_PLANNED("W4", "CLOSED BY JOB-NEW"); }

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
