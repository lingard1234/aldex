#include "aldex/plant/TimeMode.hpp"

#include <stdexcept>

namespace aldex::plant {

TimeSetup setUpTime(const TimeSettings& requested) {
  if (requested.speed != 1 && requested.speed != 10 && requested.speed != 100) {
    throw std::invalid_argument("speed " + std::to_string(requested.speed) +
                                " is not 1, 10 or 100");
  }
  TimeSetup setup{.settings = requested, .warning = {}};
  if (requested.mode == TimeMode::Realtime && requested.speed != 1) {
    setup.settings.speed = 1;
    setup.warning =
        "speed " + std::to_string(requested.speed) + "x refused: realtime mode runs at 1x only";
  }
  return setup;
}

std::string logHeader(const TimeSettings& settings) {
  return std::string("time_mode=") + (settings.mode == TimeMode::Virtual ? "virtual" : "realtime") +
         " speed=" + std::to_string(settings.speed) + "x seed=" + std::to_string(settings.seed);
}

}  // namespace aldex::plant
