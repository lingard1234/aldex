// TMC: robot pick and place, load lock (W5).
#include "aldex/testing/Planned.hpp"

// TMC-02 pick and place
TEST(TMC02, PickNeedsAnOpenGateAndAWafer) {
  ALDEX_PLANNED("W5", "refused when the gate is closed or the station is empty");
}
TEST(TMC02, PlaceNeedsAnEmptyStation) {
  ALDEX_PLANNED("W5", "refused when a wafer is already there");
}
TEST(TMC02, WaferSensorMismatchHoldsTheRobot) {
  ALDEX_PLANNED("W5", "Wafer Presence Mismatch, no automatic retry");
}

// TMC-03 load lock
TEST(TMC03, PumpNeedsTheAtmosphereDoorClosed) { ALDEX_PLANNED("W5", "refused while it is open"); }
TEST(TMC03, VentNeedsTheVacuumGateClosed) { ALDEX_PLANNED("W5", "refused while it is open"); }
TEST(TMC03, PumpDownTimesOutAfter120s) { ALDEX_PLANNED("W5", "Pumpdown Timeout alarm"); }
TEST(TMC03, PumpDownCompletesAfterTwoStableSeconds) {
  ALDEX_PLANNED("W5", "below 0.1 Torr, then 2 s");
}
