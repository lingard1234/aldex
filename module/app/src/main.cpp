// Module process. The command line is in Options.hpp.
#include <array>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include "aldex/app/Config.hpp"
#include "aldex/app/ModuleApp.hpp"
#include "aldex/app/Options.hpp"
#include "aldex/ipc/FrameServer.hpp"
#include "aldex/plant/FaultScenario.hpp"
#include "aldex/plant/TimeMode.hpp"
#include "aldex/plant/TransferModel.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/pmc/Recipe.hpp"

namespace {

volatile std::sig_atomic_t stopRequested = 0;

void requestStop(int /*signal*/) { stopRequested = 1; }

// The numbers of E16, measured in the real program.
void printTiming(const aldex::plc::RealtimeReport& r) {
  std::cout << "Module: scans=" << r.scan.scans << " exec_us mean=" << r.scan.execMeanUs
            << " p95=" << r.scan.execP95Us << " p99=" << r.scan.execP99Us
            << " max=" << r.scan.execMaxUs << " jitter_us p50=" << r.scan.jitterP50Us
            << " p95=" << r.scan.jitterP95Us << " p99=" << r.scan.jitterP99Us
            << " max=" << r.scan.jitterMaxUs << " overruns=" << r.scan.overruns
            << " deadline_misses=" << r.scan.deadlineMisses
            << " lock_wait_max_us=" << r.lockWaitMaxUs << '\n'
            << std::flush;
}

void printTransfers(const aldex::tmc::TmcController::Events& events) {
  using aldex::tmc::TmcEventKind;
  for (const aldex::tmc::TmcEvent& event : events) {
    if (event.kind == TmcEventKind::None) continue;
    std::cout << "Module: " << event.unit;
    if (event.kind == TmcEventKind::Alarm) {
      std::cout << " ALARM " << event.alarm;
    } else {
      std::cout << (event.kind == TmcEventKind::Moved    ? " MOVE"
                    : event.kind == TmcEventKind::Pumped ? " PUMP"
                                                         : " VENT")
                << " done ms=" << event.elapsedMs;
    }
    std::cout << '\n' << std::flush;
  }
}

int run(std::span<const char* const> args) {
  const aldex::app::Options options = aldex::app::parseOptions(args);
  const aldex::app::Config config = aldex::app::loadConfig(options.config);
  std::cout << "Module: " << aldex::plant::logHeader(config.time.settings) << '\n' << std::flush;
  if (!config.time.warning.empty()) std::cerr << "Module: warning: " << config.time.warning << '\n';
  std::ifstream csv(config.ioMap);
  if (!csv) throw std::runtime_error("cannot open " + config.ioMap.string());
  const aldex::common::IoMapResult io = aldex::common::loadIoMap(csv);
  for (const std::string& error : io.errors)
    std::cerr << config.ioMap.string() << ": " << error << '\n';
  if (!io.ok()) return 1;
  const aldex::pmc::RecipeResult recipe =
      aldex::pmc::convertRecipe(aldex::pmc::loadProcessRecipe(config.timingProfile, config.recipe));
  if (!recipe.ok()) {
    throw std::runtime_error("recipe " + config.recipe + ": " +
                             std::string(aldex::pmc::toString(recipe.error)));
  }
  if (recipe.recipe.roundingErrorMs > 0.0) {
    std::cerr << "Module: warning: recipe " << config.recipe << " is off by "
              << recipe.recipe.roundingErrorMs << " ms after rounding to 1 ms\n";
  }

  aldex::plc::InterlockTable interlocks = aldex::plc::loadInterlocks(config.interlocks);
  for (const std::string& error : interlocks.errors) std::cerr << error << '\n';
  if (!interlocks.ok())
    std::cerr << "Module: hard interlocks unusable, all dangerous outputs stay off\n";

  const std::uint64_t seed = config.time.settings.seed;
  aldex::plant::PlantParams params =
      aldex::plant::loadPlantParams(config.plantParams, config.timingProfile);
  params.transfer = aldex::plant::loadTransferParams(config.robotParams);
  aldex::plant::FaultInjector faults =
      aldex::plant::makeFaults(options.faults, seed, params.heater.deadTimeMs);
  // The wall clock only names this process for the CTC, no logic uses it.
  const std::int64_t processRun = std::chrono::system_clock::now().time_since_epoch().count();
  // On the heap: too big for the stack.
  const auto app = std::make_unique<aldex::app::ModuleApp>(
      io.map, std::move(interlocks), aldex::plant::VirtualPlant(params, seed, std::move(faults)),
      config.time.settings.mode, processRun);
  const aldex::pmc::FdcParams fdc =
      aldex::pmc::loadFdcParams(config.timingProfile, config.recipe, "PM1");
  if (fdc.goldenTorr[0] == 0.0) {
    std::cerr << "Module: warning: recipe " << config.recipe
              << " has no golden for PM1, missing pulses are not detected\n";
  }
  if (!app->loadRecipe(recipe.recipe, fdc)) throw std::runtime_error("cannot load the recipe");
  aldex::ipc::FrameServer commands(config.commandPort);
  aldex::ipc::FrameServer states(config.statePort);
  std::cout << "Module: commands on " << commands.port() << ", state on " << states.port() << '\n'
            << std::flush;

  // Opened before the run, so a path that cannot be written does not cost a whole run.
  std::ofstream labels;
  if (options.labels) {
    const std::array inputs{options.config,     options.scenario.value_or(""),
                            config.ioMap,       config.timingProfile,
                            config.plantParams, config.robotParams,
                            config.interlocks};
    aldex::app::requireNotAnInput(*options.labels, inputs);
    labels.open(*options.labels);
    if (!labels) throw std::runtime_error("cannot write " + options.labels->string());
  }

  const auto ticksPerState =
      static_cast<std::uint32_t>(config.statePeriodMs / aldex::app::ModuleApp::kTickMs);
  // The wall clock only paces the loop, speed only shortens the wait. All logic counts ticks.
  const std::chrono::microseconds wait(aldex::app::ModuleApp::kTickMs * 1000 /
                                       config.time.settings.speed);
  // Ctrl+C and kill end the loop, so the timing of a realtime run is printed and the
  // fault labels are written.
  (void)std::signal(SIGINT, requestStop);
  (void)std::signal(SIGTERM, requestStop);
  std::uint32_t connection = 0;
  auto next = std::chrono::steady_clock::now();
  for (std::uint32_t tick = 0; stopRequested == 0; ++tick) {
    app->tick();
    printTransfers(app->transferEvents());
    app->logNewAlarms(std::cout);
    std::cout.flush();
    commands.service([&](const aldex::ipc::Frame& frame) { return app->handle(frame); });
    states.service([](const aldex::ipc::Frame&) { return aldex::ipc::Bytes{}; });
    if (states.connections() != connection) {
      connection = states.connections();
      app->resendAlarms();
    }
    if (states.connected()) {
      for (const aldex::ipc::Bytes& alarm : app->takeAlarmFrames()) states.send(alarm);
    }
    if (tick % ticksPerState == 0) {
      // The CTC takes the two as one picture, so the transfer state comes last.
      states.send(aldex::ipc::encode(tick / ticksPerState, app->state()));
      states.send(aldex::ipc::encode(tick / ticksPerState, app->transferState()));
    }
    next += wait;
    std::this_thread::sleep_until(next);
  }
  if (const auto report = app->stopRealtime()) printTiming(*report);
  if (options.labels) {
    app->writeFaultLabels(labels, config.time.settings);
    labels.close();
    if (!labels) throw std::runtime_error("cannot write " + options.labels->string());
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const std::span<const char* const> args(argv, static_cast<std::size_t>(argc));
    return run(args.empty() ? args : args.subspan(1));
  } catch (const std::exception& e) {
    std::cerr << "Module: " << e.what() << '\n';
    return 1;
  }
}
