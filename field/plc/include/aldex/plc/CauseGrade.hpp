#pragma once
// What the virtual plant adds to a cause report: the facts about its chamber, and the right answer
// (BBX-04 [4], E18).

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "aldex/common/CauseReport.hpp"
#include "aldex/plant/FaultInjector.hpp"
#include "aldex/plant/VirtualPlant.hpp"

namespace aldex::plc {

// Here the facts come from the model and are exact. On a real chamber they have to be measured, and
// 5 % is what the rules allow for that.
inline constexpr double kFactsTolerance = 0.05;

[[nodiscard]] common::ChamberFacts chamberFacts(const plant::PlantParams& params);

// "VALVE_SLOW ALD1", "ROBOT_TIMEOUT VTM": the name a cause report uses for this fault.
[[nodiscard]] std::string causeName(const plant::FaultLabel& fault);

enum class Grade : std::uint8_t {
  First,    // the only first suspect
  Tied,     // one of several first suspects
  Top3,     // second or third
  Wrong,    // not among them
  Unknown,  // the report names no suspect
};

// Against the faults that had started when the alarm came. With several any of them is right.
[[nodiscard]] Grade grade(const common::CauseReport& report,
                          const std::vector<plant::FaultLabel>& labels);

[[nodiscard]] std::string_view toString(Grade grade) noexcept;

}  // namespace aldex::plc
