// Fault injection (PLT-06): the injector, and what each fault does to the chamber model. The heater
// faults are tested with the heater model in plant_plan_test.cpp.
#include "aldex/plant/FaultInjector.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <set>
#include <sstream>
#include <string>

#include "aldex/plant/ChamberModel.hpp"

namespace {

using aldex::plant::ChamberFaults;
using aldex::plant::ChamberInputs;
using aldex::plant::ChamberModel;
using aldex::plant::ChamberParams;
using aldex::plant::FaultError;
using aldex::plant::FaultInjector;
using aldex::plant::FaultKind;
using aldex::plant::FaultRequest;
using aldex::plant::HeaterInputs;
using aldex::plant::HeaterModel;
using aldex::plant::kWornHeaterLoss;
using aldex::plant::loadChamberParams;
using aldex::plant::loadHeaterParams;
using aldex::plant::Module;
using aldex::plant::ModuleFaults;
using aldex::plant::Part;
using aldex::plant::Valve;
using aldex::plant::ValveFaults;

constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kForever = std::numeric_limits<std::int64_t>::max();

// Every kind once, each on a target where it can happen.
const std::array<FaultRequest, 11> kOneOfEach{{
    {.kind = FaultKind::HeaterOpen},
    {.kind = FaultKind::HeaterWorn, .strength = kWornHeaterLoss},
    {.kind = FaultKind::SensorOpen},
    {.kind = FaultKind::SensorOffset, .strength = -5.0},
    {.kind = FaultKind::ValveStuckOpen, .part = Part::PurgeA},
    {.kind = FaultKind::ValveStuckClosed, .part = Part::Ald1},
    {.kind = FaultKind::ValveSlow, .part = Part::Ald2, .strength = 10.0},
    {.kind = FaultKind::MfcBlocked, .part = Part::MfcB, .strength = 0.5},
    {.kind = FaultKind::Leak, .strength = 20.0},
    {.kind = FaultKind::RobotTimeout, .module = Module::Vtm},
    {.kind = FaultKind::PumpStop},
}};

// The real chamber with MFCs and valves that are exactly nominal: 3 ms to open, 4 ms to close.
ChamberParams nominalChamber() {
  ChamberParams params = loadChamberParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML);
  params.mfc.accuracySccm = 0.0;
  params.valve.spreadMs = 0.0;
  return params;
}

constexpr ChamberInputs kProcess{
    .mfcSetSccm = {200.0, 200.0}, .purgeOpen = {true, true}, .throttlePct = 38.0, .pumpOn = true};

void run(ChamberModel& chamber, double ms, const ChamberInputs& in,
         const ChamberFaults& faults = {}) {
  const auto steps = std::lround(ms * ChamberModel::kStepsPerMs);
  for (long i = 0; i < steps; ++i) chamber.step(in, faults);
}

int stepsUntil(Valve& valve, bool open, const ValveFaults& faults) {
  int steps = 0;
  while (valve.isOpen() != open && steps < 1000) {
    valve.step(open, faults);
    ++steps;
  }
  return steps;
}

}  // namespace

TEST(PLT06, EveryFaultReachesItsModelOnly) {
  for (const FaultRequest& request : kOneOfEach) {
    FaultInjector injector;
    ASSERT_EQ(injector.inject(request, 0), FaultError::None) << toString(request.kind);
    const ModuleFaults f = injector.at(request.module, 0);
    const auto is = [&](FaultKind kind) { return request.kind == kind; };
    SCOPED_TRACE(toString(request.kind));
    EXPECT_EQ(f.heater.heaterOpen, is(FaultKind::HeaterOpen));
    EXPECT_EQ(f.heater.powerLoss, is(FaultKind::HeaterWorn) ? 0.3 : 0.0);
    EXPECT_EQ(f.heater.sensorOpen, is(FaultKind::SensorOpen));
    EXPECT_EQ(f.heater.sensorOffsetC, is(FaultKind::SensorOffset) ? -5.0 : 0.0);
    EXPECT_EQ(f.chamber.purge[0].stuckOpen, is(FaultKind::ValveStuckOpen));
    EXPECT_EQ(f.chamber.ald[0].stuckClosed, is(FaultKind::ValveStuckClosed));
    EXPECT_EQ(f.chamber.ald[1].extraDelayMs, is(FaultKind::ValveSlow) ? 10.0 : 0.0);
    EXPECT_EQ(f.chamber.mfcLoss[1], is(FaultKind::MfcBlocked) ? 0.5 : 0.0);
    EXPECT_EQ(f.chamber.leakSccm, is(FaultKind::Leak) ? 20.0 : 0.0);
    EXPECT_EQ(f.robotTimeout, is(FaultKind::RobotTimeout));
    EXPECT_EQ(f.chamber.pumpStopped, is(FaultKind::PumpStop));
    // Same kind of valve or MFC next to the broken one.
    EXPECT_FALSE(f.chamber.purge[1].stuckOpen);
    EXPECT_FALSE(f.chamber.ald[1].stuckClosed);
    EXPECT_EQ(f.chamber.ald[0].extraDelayMs, 0.0);
    EXPECT_EQ(f.chamber.mfcLoss[0], 0.0);
    // Another module stays healthy.
    const ModuleFaults other = injector.at(Module::Pm2, 0);
    EXPECT_FALSE(other.heater.heaterOpen || other.heater.sensorOpen || other.chamber.pumpStopped ||
                 other.chamber.ald[0].stuckClosed || other.robotTimeout);
    EXPECT_EQ(other.chamber.leakSccm, 0.0);
  }
}

TEST(PLT06, FaultActsFromItsStartUntilItsEnd) {
  FaultInjector injector;
  const auto stopped = [&](std::int64_t timeNs) {
    return injector.at(Module::Pm1, timeNs).chamber.pumpStopped;
  };
  ASSERT_EQ(injector.inject({.kind = FaultKind::PumpStop, .startNs = 20 * kMs, .durationNs = kMs},
                            10 * kMs),
            FaultError::None);
  EXPECT_FALSE(stopped(20 * kMs - 1));
  EXPECT_TRUE(stopped(20 * kMs));
  EXPECT_TRUE(stopped(21 * kMs - 1));
  EXPECT_FALSE(stopped(21 * kMs));
  // No start: at once. No duration: until the run ends.
  ASSERT_EQ(injector.inject({.kind = FaultKind::PumpStop}, 30 * kMs), FaultError::None);
  EXPECT_FALSE(stopped(30 * kMs - 1));
  EXPECT_TRUE(stopped(30 * kMs));
  EXPECT_TRUE(stopped(kForever - 1));
  // start + duration would overflow.
  ASSERT_EQ(injector.inject({.kind = FaultKind::HeaterOpen, .durationNs = kForever}, 30 * kMs),
            FaultError::None);
  EXPECT_TRUE(injector.at(Module::Pm1, kForever - 1).heater.heaterOpen);
}

TEST(PLT06, ConflictingFaultsAreRejected) {
  FaultInjector injector;
  const auto inject = [&](FaultKind kind, Part part, std::int64_t startMs, std::int64_t durationMs,
                          Module module = Module::Pm1) {
    return injector.inject({.kind = kind,
                            .module = module,
                            .part = part,
                            .startNs = startMs * kMs,
                            .durationNs = durationMs * kMs},
                           0);
  };
  const FaultKind open = FaultKind::ValveStuckOpen;
  const FaultKind closed = FaultKind::ValveStuckClosed;
  ASSERT_EQ(inject(open, Part::Ald1, 100, 100), FaultError::None);
  EXPECT_EQ(inject(closed, Part::Ald1, 100, 100), FaultError::Conflict);
  EXPECT_EQ(inject(closed, Part::Ald1, 50, 51), FaultError::Conflict);
  EXPECT_EQ(inject(closed, Part::Ald1, 199, 50), FaultError::Conflict);
  // The same fault twice: the two strengths, or two labels for one cause, would contradict.
  EXPECT_EQ(inject(open, Part::Ald1, 150, 100), FaultError::Conflict);
  // A refused fault leaves no trace.
  EXPECT_EQ(injector.labels().size(), 1U);
  EXPECT_FALSE(injector.at(Module::Pm1, 150 * kMs).chamber.ald[0].stuckClosed);
  // Not at the same time, not the same valve, not the same module.
  EXPECT_EQ(inject(closed, Part::Ald1, 50, 50), FaultError::None);
  EXPECT_EQ(inject(closed, Part::Ald1, 200, 50), FaultError::None);
  EXPECT_EQ(inject(closed, Part::Ald2, 100, 100), FaultError::None);
  EXPECT_EQ(inject(closed, Part::Ald1, 100, 100, Module::Pm2), FaultError::None);
  // Different faults of one valve can happen together.
  EXPECT_EQ(injector.inject({.kind = FaultKind::ValveSlow, .part = Part::Ald1, .strength = 5.0}, 0),
            FaultError::None);
}

TEST(PLT06, ImpossibleRequestsAreRejected) {
  FaultInjector injector;
  const auto inject = [&](const FaultRequest& request) { return injector.inject(request, kMs); };
  const double nan = std::numeric_limits<double>::quiet_NaN();
  EXPECT_EQ(inject({.kind = FaultKind::PumpStop, .startNs = kMs - 1}), FaultError::BadTime);
  EXPECT_EQ(inject({.kind = FaultKind::PumpStop, .durationNs = 0}), FaultError::BadTime);
  EXPECT_EQ(inject({.kind = FaultKind::PumpStop, .durationNs = -1}), FaultError::BadTime);

  EXPECT_EQ(inject({.kind = FaultKind::ValveStuckOpen}), FaultError::BadTarget);
  EXPECT_EQ(inject({.kind = FaultKind::ValveStuckOpen, .part = Part::MfcA}), FaultError::BadTarget);
  EXPECT_EQ(inject({.kind = FaultKind::MfcBlocked, .part = Part::Ald1, .strength = 0.5}),
            FaultError::BadTarget);
  EXPECT_EQ(inject({.kind = FaultKind::PumpStop, .part = Part::Ald1}), FaultError::BadTarget);
  EXPECT_EQ(inject({.kind = FaultKind::PumpStop, .module = Module::Vtm}), FaultError::BadTarget);
  EXPECT_EQ(inject({.kind = FaultKind::RobotTimeout}), FaultError::BadTarget);

  for (const double strength : {0.0, -0.1, 1.1, nan}) {
    EXPECT_EQ(inject({.kind = FaultKind::HeaterWorn, .strength = strength}),
              FaultError::BadStrength);
    EXPECT_EQ(inject({.kind = FaultKind::MfcBlocked, .part = Part::MfcA, .strength = strength}),
              FaultError::BadStrength);
  }
  for (const double strength : {0.0, -1.0, 1e9, nan}) {
    EXPECT_EQ(inject({.kind = FaultKind::ValveSlow, .part = Part::Ald1, .strength = strength}),
              FaultError::BadStrength);
    EXPECT_EQ(inject({.kind = FaultKind::Leak, .strength = strength}), FaultError::BadStrength);
  }
  for (const double strength : {0.0, nan, std::numeric_limits<double>::infinity()}) {
    EXPECT_EQ(inject({.kind = FaultKind::SensorOffset, .strength = strength}),
              FaultError::BadStrength);
  }
  // A strength that would be ignored is refused instead.
  EXPECT_EQ(inject({.kind = FaultKind::HeaterOpen, .strength = 0.5}), FaultError::BadStrength);
  EXPECT_TRUE(injector.labels().empty());
}

TEST(PLT06, EachInjectionIsLabelled) {
  FaultInjector injector;
  ASSERT_EQ(injector.inject({.kind = FaultKind::HeaterWorn,
                             .module = Module::Pm2,
                             .startNs = 5 * kMs,
                             .durationNs = 10 * kMs,
                             .strength = 0.123456789},
                            0),
            FaultError::None);
  ASSERT_EQ(injector.inject({.kind = FaultKind::ValveStuckClosed, .part = Part::Ald1}, 7 * kMs),
            FaultError::None);
  ASSERT_EQ(injector.inject({.kind = FaultKind::PumpStop, .startNs = 20 * kMs}, 7 * kMs),
            FaultError::None);
  ASSERT_EQ(injector.labels().size(), 3U);
  EXPECT_EQ(injector.labels()[1].kind, FaultKind::ValveStuckClosed);
  EXPECT_EQ(injector.labels()[1].startNs, 7 * kMs);

  // The run ends just as the pump would have stopped: that fault never happened.
  std::ostringstream log;
  injector.writeLabels(log, {.seed = 42}, 20 * kMs);
  EXPECT_EQ(log.str(),
            "time_mode=virtual speed=1x seed=42\n"
            "kind,module,part,start_ns,end_ns,strength\n"
            "HEATER_WORN,PM2,,5000000,15000000,0.123456789\n"
            "VALVE_STUCK_CLOSED,PM1,ALD1,7000000,20000000,0\n");

  std::set<std::string_view> names;
  for (const FaultRequest& request : kOneOfEach) names.insert(toString(request.kind));
  EXPECT_EQ(names.size(), kOneOfEach.size());
}

TEST(PLT06, StuckValveStaysWhereItIsStuck) {
  std::mt19937_64 rng(1);
  Valve valve(nominalChamber().valve, rng);
  const ValveFaults stuckClosed{.stuckClosed = true};
  EXPECT_EQ(stepsUntil(valve, true, stuckClosed), 1000);
  EXPECT_EQ(stepsUntil(valve, true, {}), 30);  // repaired: the full delay starts again
  const ValveFaults stuckOpen{.stuckOpen = true};
  EXPECT_EQ(stepsUntil(valve, false, stuckOpen), 1000);
  EXPECT_EQ(valve.cycles(), 0);
  // Stuck closed is about opening, so an open valve still closes.
  EXPECT_EQ(stepsUntil(valve, false, stuckClosed), 40);
  EXPECT_EQ(stepsUntil(valve, true, stuckOpen), 30);
}

TEST(PLT06, SlowValveAddsItsDelayToBothDirections) {
  std::mt19937_64 rng(1);
  Valve valve(nominalChamber().valve, rng);
  const ValveFaults slow{.extraDelayMs = 2.5};
  EXPECT_EQ(stepsUntil(valve, true, slow), 55);
  EXPECT_EQ(stepsUntil(valve, false, slow), 65);
}

TEST(PLT06, StuckAldValveRemovesThePulse) {
  ChamberModel chamber(nominalChamber(), 1);
  run(chamber, 6000.0, kProcess);
  const double base = chamber.pressureTorr();
  ChamberInputs pulse = kProcess;
  pulse.aldOpen = {true, false};
  ChamberFaults faults;
  faults.ald[0].stuckClosed = true;
  run(chamber, 50.0, pulse, faults);
  EXPECT_NEAR(chamber.pressureTorr(), base, 1e-9);
  run(chamber, 50.0, pulse);
  EXPECT_GT(chamber.pressureTorr(), base + 0.1);
}

TEST(PLT06, BlockedMfcLosesItsShareOfTheFlow) {
  ChamberModel chamber(nominalChamber(), 1);
  run(chamber, 6000.0, kProcess);
  const double healthy = chamber.pressureTorr();
  ChamberFaults faults;
  faults.mfcLoss = {0.5, 0.0};
  run(chamber, 6000.0, kProcess, faults);
  EXPECT_NEAR(chamber.mfc(0).flowSccm(), 100.0, 1e-3);
  EXPECT_NEAR(chamber.mfc(1).flowSccm(), 200.0, 1e-3);
  EXPECT_NEAR(chamber.pressureTorr(), 0.75 * healthy, 1e-5);
}

TEST(PLT06, LeakRaisesThePressureOfAnIsolatedChamber) {
  ChamberModel chamber(nominalChamber(), 1);
  run(chamber, 1000.0, {});
  EXPECT_EQ(chamber.pressureTorr(), 0.0);
  ChamberFaults faults;
  faults.leakSccm = 6.0;
  run(chamber, 1000.0, {}, faults);
  // 6 sccm for one second is 0.076 Torr L, in 0.3 L.
  EXPECT_NEAR(chamber.pressureTorr(), 6.0 * 760.0 / 60'000.0 / 0.3, 1e-9);
}

TEST(PLT06, LeakStopsAtAtmosphericPressure) {
  // In a tiny chamber one step of a big leak is worth 50 Torr.
  ChamberParams tiny = nominalChamber();
  tiny.volumeL = 0.0025;
  tiny.conductance = {{.openingPct = 0.0, .litersPerS = 0.0},
                      {.openingPct = 100.0, .litersPerS = 1.0}};
  ChamberFaults faults;
  faults.leakSccm = 100'000.0;
  for (const ChamberParams& params : {nominalChamber(), tiny}) {
    ChamberModel chamber(params, 1);
    run(chamber, 10'000.0, {}, faults);
    EXPECT_NEAR(chamber.pressureTorr(), 760.0, 1e-6);
    // Process gas can still go above it, and the leak adds nothing then.
    ChamberInputs gas = kProcess;
    gas.pumpOn = false;
    ChamberModel healthy = chamber;
    run(chamber, 1000.0, gas, faults);
    run(healthy, 1000.0, gas);
    EXPECT_GT(chamber.pressureTorr(), 765.0);
    EXPECT_NEAR(chamber.pressureTorr(), healthy.pressureTorr(), 1e-6);
  }
}

TEST(PLT06, StoppedPumpRemovesNoGas) {
  ChamberModel chamber(nominalChamber(), 1);
  run(chamber, 6000.0, kProcess);
  ChamberModel pumpOff = chamber;
  ChamberInputs off = kProcess;
  off.pumpOn = false;
  ChamberFaults faults;
  faults.pumpStopped = true;
  run(chamber, 100.0, kProcess, faults);
  run(pumpOff, 100.0, off);
  EXPECT_GT(chamber.pressureTorr(), 2.0);
  EXPECT_EQ(chamber.pressureTorr(), pumpOff.pressureTorr());
}

TEST(PLT06, InjectedHeaterBreakCoolsThePedestal) {
  // The injector and the model together, as the Module will run them.
  HeaterModel heater(loadHeaterParams(ALDEX_PM_PARAMS_YAML)[0], 1);
  FaultInjector injector;
  constexpr std::int64_t kStepNs = 100'000;
  constexpr std::int64_t kBreakNs = 20'000 * kMs;
  ASSERT_EQ(injector.inject({.kind = FaultKind::HeaterOpen, .startNs = kBreakNs}, 0),
            FaultError::None);
  double hottest = 0.0;
  for (std::int64_t timeNs = 0; timeNs < 40'000 * kMs; timeNs += kStepNs) {
    heater.step(HeaterInputs{.output = 1.0}, injector.at(Module::Pm1, timeNs).heater);
    if (timeNs + kStepNs == kBreakNs) hottest = heater.actualC();
  }
  EXPECT_GT(hottest, 80.0);
  EXPECT_LT(heater.actualC(), hottest - 5.0);
}
