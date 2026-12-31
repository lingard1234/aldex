#include "aldex/plant/TimeMode.hpp"

namespace aldex::plant {

TimeSetup setUpTime(const TimeSettings& requested) {
  return {.settings = requested, .warning = {}};
}

std::string logHeader(const TimeSettings& /*settings*/) { return {}; }

}  // namespace aldex::plant
