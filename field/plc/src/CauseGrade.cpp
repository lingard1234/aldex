#include "aldex/plc/CauseGrade.hpp"

#include <algorithm>

namespace aldex::plc {

common::ChamberFacts chamberFacts(const plant::PlantParams& params) {
  const plant::HeaterParams& heater = params.heater;
  const plant::ChamberParams& chamber = params.chamber;
  common::ChamberFacts facts{
      .heaterPowerW = heater.powerW,
      .heatCapacityJPerK = heater.heatCapacityJPerK,
      .heatResistanceKPerW = heater.resistanceKPerW,
      .ambientC = heater.ambientC,
      .heaterDeadTimeMs = heater.deadTimeMs,
      .volumeL = chamber.volumeL,
      .pumping = {},
      .flowErrorSccm = 2.0 * chamber.mfc.accuracySccm,
      .valveOpenMs = chamber.valve.openMs + chamber.valve.spreadMs,
      .valveCloseMs = chamber.valve.closeMs + chamber.valve.spreadMs,
      .tolerance = kFactsTolerance,
  };
  for (const plant::ConductancePoint& p : chamber.conductance) {
    facts.pumping.push_back({.throttlePct = p.openingPct, .litersPerS = p.litersPerS});
  }
  return facts;
}

std::string causeName(const plant::FaultLabel& fault) {
  std::string name(toString(fault.kind));
  if (fault.part != plant::Part::None) name.append(" ").append(toString(fault.part));
  if (fault.kind == plant::FaultKind::RobotTimeout) name.append(" ").append(toString(fault.module));
  return name;
}

Grade grade(const common::CauseReport& report, const std::vector<plant::FaultLabel>& labels) {
  if (report.suspects.empty()) return Grade::Unknown;
  const auto right = std::ranges::find_if(report.suspects, [&](const common::Suspect& s) {
    return std::ranges::any_of(labels, [&](const plant::FaultLabel& label) {
      return label.startNs <= report.alarmMs * 1'000'000 && causeName(label) == s.cause;
    });
  });
  if (right == report.suspects.end()) return Grade::Wrong;
  if (right->rank != 1) return Grade::Top3;
  return std::ranges::count(report.suspects, 1, &common::Suspect::rank) == 1 ? Grade::First
                                                                             : Grade::Tied;
}

std::string_view toString(Grade grade) noexcept {
  switch (grade) {
    case Grade::First: return "FIRST";
    case Grade::Tied: return "TIED_FIRST";
    case Grade::Top3: return "TOP3";
    case Grade::Wrong: return "WRONG";
    case Grade::Unknown: return "UNKNOWN";
  }
  return "?";
}

}  // namespace aldex::plc
