// Random command / input sequences. Checks rules that must hold in every order of events.
#include "aldex/pmc/PMStateMachine.hpp"

#include <gtest/gtest.h>

#include <map>
#include <random>
#include <set>

using namespace aldex::pmc;
using S = PMState;

namespace {
// Spec 2.1: where a tick may move each state. Written by hand, not derived from the code.
const std::map<S, std::set<S>> kTickMoves = {
    {S::Idle, {S::Disabled}},
    {S::Heat, {S::Stab, S::Post}},
    {S::Stab, {S::Ald, S::Post}},
    {S::Ald, {S::Post}},
    {S::Post, {S::Pump}},
    {S::Pump, {S::Done, S::Hold}},
    {S::Done, {S::Idle, S::Disabled}},
    {S::Hold, {S::Pump}},
    {S::Disabled, {}},
    {S::Clean, {S::LkHold, S::Season}},
    {S::LkHold, {S::Clean}},
    {S::Season, {S::Monitor}},
    {S::Monitor, {S::MonWait, S::Disabled}},
    {S::MonWait, {}},
};

Context randomContext(std::mt19937& rng) {
  auto chance = [&](int pct) { return static_cast<int>(rng() % 100U) < pct; };
  Context c;
  c.waferInside = chance(50);
  c.gateOpen = chance(10);
  c.faultActive = chance(5);
  c.heaterFault = chance(2);
  if (c.heaterFault) c.faultActive = true;
  c.leakPresent = chance(20);
  c.cleanRequired = chance(10);
  c.heaterC = chance(95) ? 300.0 : 290.0;
  c.aldValveOpen = chance(10);
  c.otherTmGateOpen = chance(10);
  c.cyclesDone = static_cast<int>(rng() % 41U);
  c.consecutiveMissedPulses = chance(5) ? 2 : 0;
  c.rorMTorrPerMin = chance(80) ? 1.0 : 9.0;
  c.monitorMeasured = chance(50);
  c.monitorThkDevPct = chance(70) ? 1.0 : 5.0;
  return c;
}
}  // namespace

TEST(PmRandom, RulesHoldInAnyOrderOfEvents) {
  std::set<S> visited;
  for (unsigned seed = 1; seed <= 10; ++seed) {
    std::mt19937 rng(seed);
    PMStateMachine sm;
    bool needsApproval = false;  // maintenance started, not approved yet
    double chamberTorr = 0.02;   // changes slowly, otherwise the pump-down timeout never happens

    for (int step = 0; step < 10'000; ++step) {
      SCOPED_TRACE(testing::Message() << "seed " << seed << ", step " << step);
      Context ctx = randomContext(rng);
      if (rng() % 30U == 0U) chamberTorr = rng() % 2U == 0U ? 0.02 : 1.0;
      ctx.chamberTorr = chamberTorr;
      const S before = sm.state();

      if (rng() % 10U == 0U) {
        const auto cmd = static_cast<Cmd>(rng() % 7U);
        const bool accepted = sm.onCommand(cmd, ctx).accepted;
        if (!accepted) {
          ASSERT_EQ(sm.state(), before) << "a rejected command changed the state";
        }
        if (accepted && cmd == Cmd::Run) {
          ASSERT_TRUE(before == S::Idle && ctx.waferInside && !ctx.gateOpen);
        }
        if (accepted && cmd == Cmd::StartPm) needsApproval = true;
        if (accepted && cmd == Cmd::Approve) {
          ASSERT_EQ(before, S::MonWait) << "approved outside MON_WAIT";
          needsApproval = false;
        }
      } else {
        sm.onTickMs(1'000, ctx);
        if (sm.state() != before) {
          ASSERT_TRUE(kTickMoves.at(before).contains(sm.state()))
              << toString(before) << " -> " << toString(sm.state());
        }
      }
      ASSERT_FALSE(needsApproval && sm.state() == S::Idle) << "IDLE without approval after PM";
      visited.insert(sm.state());
    }
  }
  EXPECT_EQ(visited.size(), kTickMoves.size()) << "some states were never reached";
}
