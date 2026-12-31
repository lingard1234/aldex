// Module process. Usage: aldex_module [config file]
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "aldex/app/Config.hpp"
#include "aldex/app/ModuleApp.hpp"
#include "aldex/ipc/FrameServer.hpp"
#include "aldex/pmc/Recipe.hpp"

namespace {

int run(int argc, char** argv) {
  const aldex::app::Config config = aldex::app::loadConfig(argc > 1 ? argv[1] : "config/aldex.yml");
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

  const auto app = std::make_unique<aldex::app::ModuleApp>(io.map);  // too big for the stack
  if (!app->loadRecipe(recipe.recipe)) throw std::runtime_error("cannot load the recipe");
  aldex::ipc::FrameServer commands(config.commandPort);
  aldex::ipc::FrameServer states(config.statePort);
  std::cout << "Module: commands on " << commands.port() << ", state on " << states.port() << '\n'
            << std::flush;

  const auto ticksPerState =
      static_cast<std::uint32_t>(config.statePeriodMs / aldex::app::ModuleApp::kTickMs);
  // The wall clock only paces the loop. All logic counts ticks.
  auto next = std::chrono::steady_clock::now();
  for (std::uint32_t tick = 0;; ++tick) {
    app->tick();
    commands.service([&](const aldex::ipc::Frame& frame) { return app->handle(frame); });
    states.service([](const aldex::ipc::Frame&) { return aldex::ipc::Bytes{}; });
    if (tick % ticksPerState == 0) {
      states.send(aldex::ipc::encode(tick / ticksPerState, app->state()));
    }
    next += std::chrono::milliseconds(aldex::app::ModuleApp::kTickMs);
    std::this_thread::sleep_until(next);
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "Module: " << e.what() << '\n';
    return 1;
  }
}
