// PC to PLC interface: IO map, driver, polling, handshake, heartbeat (W2-W4).
#include "aldex/testing/Planned.hpp"

// PIF-01 IO map
TEST(PIF01, LoadsTagAddressTypeAndScale) {
  ALDEX_PLANNED("W2", "PM1.Heater.TempPV is D1000, INT16, 0.1 C");
}
TEST(PIF01, DuplicateAddressFails) { ALDEX_PLANNED("W2", "PIF-T5"); }
TEST(PIF01, OverlappingWordsFail) { ALDEX_PLANNED("W2", "a REAL32 at D1010 also occupies D1011"); }
TEST(PIF01, ValueOutsideTypeRangeFails) {
  ALDEX_PLANNED("W2", "a scaled value that does not fit INT16");
}
TEST(PIF01, UnknownTagFails) { ALDEX_PLANNED("W2", "reported at start, not at first use"); }
TEST(PIF01, AdjacentAddressesShareOnePollBlock) { ALDEX_PLANNED("W2", "fewer requests per poll"); }

// PIF-02 driver
TEST(PIF02, SimDriverReadsBackWordsAndBits) { ALDEX_PLANNED("W2", "what was written"); }
TEST(PIF02, FailedConnectReturnsAStatus) { ALDEX_PLANNED("W2", "no exception"); }

// PIF-03 polling and write queue
TEST(PIF03, OneRequestPerBlockPerPoll) { ALDEX_PLANNED("W3", "request count equals block count"); }
TEST(PIF03, LateReplyKeepsValueAndMarksItStale) { ALDEX_PLANNED("W3", "PIF-T6 with 200 ms delay"); }
TEST(PIF03, ThreeFailuresInARowRaiseAnAlarm) { ALDEX_PLANNED("W3", "two do not"); }
TEST(PIF03, QueuedWritesAreSentTogether) { ALDEX_PLANNED("W3", "between two polls"); }

// PIF-04 handshake
TEST(PIF04, NormalCommandFollowsReqAckDoneClear) {
  ALDEX_PLANNED("W3", "result OK and all bits back to 0");
}
TEST(PIF04, MissingAckFailsAfter500ms) {
  ALDEX_PLANNED("W3", "PLC_ACK_TIMEOUT and the next command still runs (PIF-T1)");
}
TEST(PIF04, MissingDoneFailsAfterCommandTimeout) {
  ALDEX_PLANNED("W3", "PLC_CMD_TIMEOUT: gate 5 s, pump 60 s");
}
TEST(PIF04, ErrorCodeBecomesAnAlarm) { ALDEX_PLANNED("W3", "ErrCode is passed up unchanged"); }
TEST(PIF04, BitsNotClearedFailAfter500ms) { ALDEX_PLANNED("W3", "PLC_HS_STUCK"); }
TEST(PIF04, NextCommandWaitsForClear) {
  ALDEX_PLANNED("W3", "no Req before Ack, Done and Err are 0");
}

// PIF-05 heartbeat
TEST(PIF05, StoppedPlcCounterRaisesCommLost) {
  ALDEX_PLANNED("W4", "PLC_COMM_LOST after 1 s and the module goes to Hold (PIF-T2)");
}
TEST(PIF05, StoppedPcCounterClosesProcessValves) {
  ALDEX_PLANNED("W4", "the PLC acts on its own after 1 s (PIF-T3)");
}
TEST(PIF05, ReconnectBacksOff) { ALDEX_PLANNED("W4", "0.5, 1, 2, then 5 s"); }
TEST(PIF05, ReconnectRereadsImageAndWaitsForOperator) {
  ALDEX_PLANNED("W4", "Hold is not released automatically");
}
