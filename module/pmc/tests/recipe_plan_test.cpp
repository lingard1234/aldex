// RecipeExecutor and recipe-to-table conversion (W2).
#include "aldex/testing/Planned.hpp"

// PMC-01 conversion
TEST(PMC01, RoundsStepTimesToOneMillisecond) {
  ALDEX_PLANNED("W2", "and reports the summed rounding error");
}
TEST(PMC01, ZeroLengthStepIsRejected) { ALDEX_PLANNED("W2", "the recipe does not run"); }
TEST(PMC01, TmaAndH2oInOneStepIsRejected) { ALDEX_PLANNED("W2", "forbidden valve combination"); }
TEST(PMC01, MoreThan64StepsIsRejected) { ALDEX_PLANNED("W2", "64 steps convert, 65 fail"); }
TEST(PMC01, SameRecipeGivesSameHash) {
  ALDEX_PLANNED("W2", "a changed step time changes the hash");
}

// RecipeExecutor. Times from the PMC spec, section 2.2
TEST(RecipeExecutor, OneCycleRunsTmaPurgeH2oPurge) {
  ALDEX_PLANNED("W2", "0.05, 0.6, 0.05, 1.0 s in this order");
}
TEST(RecipeExecutor, RepeatsTheCycle40Times) {
  ALDEX_PLANNED("W2", "cycle count is 40 when ALD ends");
}
TEST(RecipeExecutor, MinimumTimeAndTimeoutAreSeparate) {
  ALDEX_PLANNED("W2", "a met condition waits for the minimum; an unmet one stops at the timeout");
}
TEST(RecipeExecutor, OneWaferRunsOnTheVirtualPlant) {
  ALDEX_PLANNED("W2", "IDLE to DONE with 40 cycles, result COMPLETE");
}
