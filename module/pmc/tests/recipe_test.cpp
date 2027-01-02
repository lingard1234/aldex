// Recipe-to-table conversion and RecipeExecutor (PMC-01).
#include <gtest/gtest.h>
#include <unistd.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "aldex/common/SimDriver.hpp"
#include "aldex/common/StepTableWords.hpp"
#include "aldex/pmc/PMStateMachine.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/RecipeExecutor.hpp"
#include "aldex/pmc/TagService.hpp"

using namespace aldex::common;
using namespace aldex::pmc;

namespace {

constexpr std::uint16_t kCarrier = kValvePurgeA | kValvePurgeB;

ProcessRecipe withSteps(std::size_t count) {
  ProcessRecipe r;
  r.aldSteps.assign(count, {.valves = kCarrier, .timeMs = 10.0});
  return r;
}

RecipeError errorWithTime(double timeMs) {
  ProcessRecipe r;
  r.aldSteps[1].timeMs = timeMs;
  return convertRecipe(r).error;
}

// Registers that nobody executes: enough for what the executor writes.
struct FakePlc {
  FakePlc() {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io = loadIoMap(csv);
    EXPECT_TRUE(io.ok());
    driver = std::make_unique<SimDriver>(*memory);
    tags = std::make_unique<TagService>(io.map, *driver);
    EXPECT_EQ(driver->connect(), PlcStatus::Ok);
  }
  IoMapResult io;
  std::unique_ptr<PlcMemory> memory = std::make_unique<PlcMemory>();
  std::unique_ptr<SimDriver> driver;
  std::unique_ptr<TagService> tags;
};

}  // namespace

// PMC-01 conversion
TEST(PMC01, RoundsStepTimesToOneMillisecond) {
  ProcessRecipe r;
  r.aldSteps = ProcessRecipe::aldCycle(50.4, 599.5, 50.0, 1000.25);
  r.stabMs = 9'999.75;
  const RecipeResult result = convertRecipe(r);
  ASSERT_TRUE(result.ok());
  const StepTable& t = result.recipe.table;
  EXPECT_EQ(t.steps[0].durationMs, 50);
  EXPECT_EQ(t.steps[1].durationMs, 600);
  EXPECT_EQ(t.steps[2].durationMs, 50);
  EXPECT_EQ(t.steps[3].durationMs, 1000);
  EXPECT_EQ(result.recipe.params.stabMs, 10'000);
  // Errors up and down must not cancel out.
  EXPECT_NEAR(result.recipe.roundingErrorMs, 0.4 + 0.5 + 0.25 + 0.25, 1e-9);

  EXPECT_DOUBLE_EQ(convertRecipe({}).recipe.roundingErrorMs, 0.0);
}
TEST(PMC01, ZeroLengthStepIsRejected) {
  EXPECT_EQ(errorWithTime(1.0), RecipeError::None);
  EXPECT_EQ(errorWithTime(0.5), RecipeError::None);  // rounds to 1 ms
  EXPECT_EQ(errorWithTime(0.49), RecipeError::BadTime);
  EXPECT_EQ(errorWithTime(0.0), RecipeError::BadTime);
  EXPECT_EQ(errorWithTime(-1.0), RecipeError::BadTime);

  ProcessRecipe r;
  r.stabMs = 0.0;  // the slow steps follow the same rule
  EXPECT_EQ(convertRecipe(r).error, RecipeError::BadTime);
}
TEST(PMC01, UnusableTimeIsRejected) {
  EXPECT_EQ(errorWithTime(std::numeric_limits<double>::quiet_NaN()), RecipeError::BadTime);
  EXPECT_EQ(errorWithTime(std::numeric_limits<double>::infinity()), RecipeError::BadTime);
  EXPECT_EQ(errorWithTime(1e12), RecipeError::BadTime);
  EXPECT_EQ(errorWithTime(1e9), RecipeError::BadTime);  // fits once, but not 40 times

  ProcessRecipe r;
  r.pumpMaxMs = r.pumpMinMs - 1.0;  // would time out before it may finish
  EXPECT_EQ(convertRecipe(r).error, RecipeError::BadTime);
  r = {};
  r.heatMaxMs = r.heatMinMs - 1.0;
  EXPECT_EQ(convertRecipe(r).error, RecipeError::BadTime);
}
TEST(PMC01, TmaAndH2oInOneStepIsRejected) {
  ProcessRecipe r;
  r.aldSteps[2].valves = kValveAld1 | kValveAld2 | kCarrier;
  EXPECT_EQ(convertRecipe(r).error, RecipeError::ForbiddenValves);
}
TEST(PMC01, MoreThan64StepsIsRejected) {
  const RecipeResult full = convertRecipe(withSteps(64));
  ASSERT_TRUE(full.ok());
  EXPECT_EQ(full.recipe.table.stepCount, 64);
  EXPECT_EQ(convertRecipe(withSteps(65)).error, RecipeError::TooManySteps);
  EXPECT_EQ(convertRecipe(withSteps(0)).error, RecipeError::NoSteps);
}
TEST(PMC01, CycleCountOutsideThePlcRangeIsRejected) {
  ProcessRecipe r;
  r.cycles = 0;
  EXPECT_EQ(convertRecipe(r).error, RecipeError::BadCycles);
  r.cycles = 1;
  EXPECT_TRUE(convertRecipe(r).ok());
  r.cycles = 32'767;  // the PLC counts in a signed 16-bit register
  EXPECT_TRUE(convertRecipe(r).ok());
  r.cycles = 32'768;
  EXPECT_EQ(convertRecipe(r).error, RecipeError::BadCycles);
}
TEST(PMC01, SameRecipeGivesSameHash) {
  const std::uint64_t hash = convertRecipe({}).recipe.hash;
  EXPECT_EQ(convertRecipe({}).recipe.hash, hash);

  ProcessRecipe r;
  r.aldSteps[0].timeMs = 51.0;
  EXPECT_NE(convertRecipe(r).recipe.hash, hash);
  r = {};
  r.aldSteps[0].valves = kValveAld2 | kCarrier;
  EXPECT_NE(convertRecipe(r).recipe.hash, hash);
  r = {};
  r.cycles = 41;
  EXPECT_NE(convertRecipe(r).recipe.hash, hash);
  for (double ProcessRecipe::*slow :
       {&ProcessRecipe::heatMinMs, &ProcessRecipe::heatMaxMs, &ProcessRecipe::stabMs,
        &ProcessRecipe::postMs, &ProcessRecipe::pumpMinMs, &ProcessRecipe::pumpMaxMs}) {
    r = {};
    r.*slow += 1.0;
    EXPECT_NE(convertRecipe(r).recipe.hash, hash);
  }
}
TEST(PMC01, TableCarriesItsChecksum) {
  StepTable t = convertRecipe({}).recipe.table;
  EXPECT_EQ(t.checksum, stepTableChecksum(t));
  t.steps[3].durationMs ^= 1;  // one bit lost on the way to the PLC
  EXPECT_NE(t.checksum, stepTableChecksum(t));
}
// Fixes the byte order and the constants, which the PLC side relies on.
TEST(PMC01, ChecksumOfAnEmptyTableIsKnown) {
  std::uint32_t expected = 2'166'136'261U;              // FNV-1a offset basis
  for (int i = 0; i < 8; ++i) expected *= 16'777'619U;  // eight zero bytes: multiply only
  EXPECT_EQ(stepTableChecksum({}), expected);
}
TEST(PMC01, RecipeKeepsTheParametersItDoesNotDecide) {
  PmParams base;
  base.rorLimitMTorrPerMin = 7.0;
  base.seasonCycles = 5;
  ProcessRecipe r;
  r.cycles = 3;
  const PmParams p = convertRecipe(r, base).recipe.params;
  EXPECT_DOUBLE_EQ(p.rorLimitMTorrPerMin, 7.0);
  EXPECT_EQ(p.seasonCycles, 5);
  EXPECT_EQ(p.aldCycles, 3);
}

// Profiles in config/timing-profile.yaml
TEST(PMC01, FastProfileIsTheDefaultRecipe) {
  const ProcessRecipe fast = loadProcessRecipe(ALDEX_TIMING_PROFILE_YAML, "fast_simulation");
  EXPECT_EQ(convertRecipe(fast).recipe.hash, convertRecipe({}).recipe.hash);
}
TEST(PMC01, ReferenceProfileKeepsThePublishedTimes) {
  const RecipeResult r =
      convertRecipe(loadProcessRecipe(ALDEX_TIMING_PROFILE_YAML, "reference_ald"));
  ASSERT_TRUE(r.ok());
  constexpr std::array<int, 4> kExpectedMs{60, 45'000, 30, 45'000};
  for (std::size_t i = 0; i < kExpectedMs.size(); ++i) {
    EXPECT_EQ(r.recipe.table.steps.at(i).durationMs, kExpectedMs.at(i)) << i;
  }
}
TEST(PMC01, ProfileErrorNamesTheKey) {
  const std::filesystem::path file = std::filesystem::path(::testing::TempDir()) /
                                     ("aldex_recipe_" + std::to_string(::getpid()) + ".yaml");
  const auto errorOf = [&](const std::string& yaml) {
    std::ofstream(file) << yaml;
    std::string error;
    try {
      (void)loadProcessRecipe(file, "a");
    } catch (const std::runtime_error& e) {
      error = e.what();
    }
    std::filesystem::remove(file);
    return error;
  };
  const std::string good = "recipes: {a: {tma_ms: 1, purge1_ms: 2, h2o_ms: 3, purge2_ms: 4";
  EXPECT_EQ(errorOf(good + ", cycles: 5}}"), "");
  EXPECT_NE(errorOf(good + "}}").find("recipes.a.cycles"), std::string::npos);
  EXPECT_NE(errorOf(good + ", cycles: many}}").find("recipes.a.cycles"), std::string::npos);
  EXPECT_NE(errorOf("recipes: {b: {}}").find("recipes.a"), std::string::npos);
  EXPECT_NE(errorOf("valves: {}").find("recipes"), std::string::npos);
  EXPECT_THROW((void)loadProcessRecipe("no-such-file.yaml", "a"), std::runtime_error);
}

// The golden belongs to one PM and one recipe (spec 8).
TEST(PMC01, GoldenIsReadForTheModuleOrLeftUnknown) {
  const std::filesystem::path file = std::filesystem::path(::testing::TempDir()) /
                                     ("aldex_golden_" + std::to_string(::getpid()) + ".yaml");
  const auto load = [&](const std::string& golden) {
    std::ofstream(file) << "recipes: {a: {tma_ms: 1" << golden << "}}";
    const auto remove = [&] { std::filesystem::remove(file); };
    try {
      const FdcParams fdc = loadFdcParams(file, "a", "PM1");
      remove();
      return fdc.goldenTorr;
    } catch (const std::runtime_error& e) {
      remove();
      EXPECT_NE(std::string(e.what()).find("recipes.a.golden_dp_torr"), std::string::npos);
      throw;
    }
  };
  using Golden = std::array<double, 2>;
  EXPECT_EQ(load(", golden_dp_torr: {PM1: {ald1: 0.3, ald2: 0.2}}"), (Golden{0.3, 0.2}));
  EXPECT_EQ(load(", golden_dp_torr: {PM2: {ald1: 0.3, ald2: 0.2}}"), (Golden{}));
  EXPECT_EQ(load(""), (Golden{}));
  // Half a golden or a zero would switch the detection of a valve off without a word.
  for (const char* bad :
       {"{PM1: {ald1: 0.3}}", "{PM1: {ald1: 0.3, ald2: 0}}", "{PM1: {ald1: 0.3, ald2: .nan}}",
        "{PM1: {ald1: 0.3, ald2: .inf}}", "{PM1: {ald1: 0.3, ald2: x}}", "{PM1: 0.3}", "0.3"}) {
    EXPECT_THROW((void)load(std::string(", golden_dp_torr: ") + bad), std::runtime_error) << bad;
  }
}

// RecipeExecutor. Times from the PMC spec, section 2.2
TEST(RecipeExecutor, OneCycleRunsTmaPurgeH2oPurge) {
  const FakePlc plc;
  RecipeExecutor executor("PM1", *plc.tags);
  executor.load(convertRecipe({}).recipe.table);
  struct Edge {
    std::int64_t startMs;
    std::int64_t endMs;
    int valves;
  };
  constexpr std::array<Edge, 4> kEdges{{{0, 50, kValveAld1 | kCarrier},
                                        {50, 650, kCarrier},
                                        {650, 700, kValveAld2 | kCarrier},
                                        {700, 1700, kCarrier}}};
  for (std::size_t i = 0; i < kEdges.size(); ++i) {
    for (const std::int64_t t : {kEdges.at(i).startMs, kEdges.at(i).endMs - 1}) {
      const StepPosition p = executor.stepAt(t);
      EXPECT_EQ(p.step, static_cast<int>(i)) << t;
      EXPECT_EQ(p.valves, kEdges.at(i).valves) << t;
      EXPECT_EQ(p.cyclesDone, 0) << t;
    }
  }
  EXPECT_EQ(executor.stepAt(1700).step, 0);
  EXPECT_EQ(executor.stepAt(1700).cyclesDone, 1);
}
TEST(RecipeExecutor, RepeatsTheCycle40Times) {
  constexpr int kTickMs = 10;
  const ConvertedRecipe recipe = convertRecipe({}).recipe;
  const FakePlc plc;
  RecipeExecutor executor("PM1", *plc.tags);
  executor.load(recipe.table);
  PMStateMachine machine(recipe.params);
  machine.forceState(PMState::Ald);
  Context ctx{.waferInside = true};
  int elapsedMs = 0;
  while (machine.state() == PMState::Ald && elapsedMs < 100'000) {
    elapsedMs += kTickMs;
    ctx.cyclesDone = executor.stepAt(elapsedMs).cyclesDone;
    machine.onTickMs(kTickMs, ctx);
  }
  EXPECT_EQ(machine.state(), PMState::Post);
  EXPECT_EQ(machine.waferCycles(), 40);
  EXPECT_EQ(elapsedMs, 40 * 1700);
}
TEST(RecipeExecutor, StartDownloadsTheTableForTheseCycles) {
  const FakePlc plc;
  RecipeExecutor executor("PM1", *plc.tags);
  executor.load(convertRecipe({}).recipe.table);
  executor.start(20);
  const auto words = plc.memory->words().subspan(3000).first<kStepTableWords>();
  const StepTable received = fromWords(words);
  EXPECT_EQ(received.cycles, 20);
  EXPECT_EQ(received.stepCount, 4);
  EXPECT_EQ(received.checksum, stepTableChecksum(received));
  EXPECT_FALSE(executor.failed());
}
TEST(RecipeExecutor, LostDownloadIsAFailure) {
  const FakePlc plc;
  RecipeExecutor executor("PM1", *plc.tags);
  executor.load(convertRecipe({}).recipe.table);
  plc.driver->setReachable(false);
  executor.start(40);
  EXPECT_TRUE(executor.failed());
  executor.stop();
  EXPECT_FALSE(executor.failed());
}
// The recipe's own minimum and maximum, not the defaults of the state machine.
TEST(RecipeExecutor, MinimumTimeAndTimeoutAreSeparate) {
  ProcessRecipe r;
  r.heatMinMs = 100.0;
  r.heatMaxMs = 300.0;
  const PmParams params = convertRecipe(r).recipe.params;
  const auto stateAfter = [&](int ms, double heaterC) {
    PMStateMachine machine(params);
    const Context ctx{.waferInside = true, .heaterC = heaterC};
    EXPECT_TRUE(machine.onCommand(Cmd::Run, ctx).accepted);
    Alarm alarm = Alarm::None;
    for (int t = 0; t < ms && alarm == Alarm::None; t += 10) alarm = machine.onTickMs(10, ctx);
    return std::pair{machine.state(), alarm};
  };
  EXPECT_EQ(stateAfter(90, 300.0), std::pair(PMState::Heat, Alarm::None));
  EXPECT_EQ(stateAfter(100, 300.0), std::pair(PMState::Stab, Alarm::None));
  EXPECT_EQ(stateAfter(300, 290.0), std::pair(PMState::Heat, Alarm::None));
  EXPECT_EQ(stateAfter(310, 290.0), std::pair(PMState::Post, Alarm::PreHeatTimeout));
}
