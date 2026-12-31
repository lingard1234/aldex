#include "aldex/tmc/WaferRobot.hpp"

namespace aldex::tmc {

RobotResult WaferRobot::pick(Station, const RobotInputs&) noexcept { return {}; }
RobotResult WaferRobot::place(Station, const RobotInputs&) noexcept { return {}; }
RobotEvent WaferRobot::onTickMs(int, const RobotInputs&) noexcept { return {}; }
RobotStep WaferRobot::step() const noexcept { return RobotStep::Idle; }
int WaferRobot::totalMs() const noexcept { return 0; }
std::string_view toString(RobotStep) noexcept { return "?"; }
std::string_view toString(RobotReason) noexcept { return "?"; }
std::string_view toString(RobotAlarm) noexcept { return "?"; }

}  // namespace aldex::tmc
