#pragma once
// Fault injection (PLT-06): which fault is active in which module at which simulation time. Every
// accepted fault is also a ground-truth label, kept apart from the signals, to grade fault
// detection later (E12, E18).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <ostream>
#include <string_view>
#include <vector>

#include "aldex/plant/ChamberModel.hpp"
#include "aldex/plant/HeaterModel.hpp"
#include "aldex/plant/TimeMode.hpp"

namespace aldex::plant {

// PLT-06 [1]. What strength means is noted where the fault has one. The others need strength 0.
enum class FaultKind : std::uint8_t {
  HeaterOpen,
  HeaterWorn,  // share of the power that is lost: kWornHeaterLoss in the spec
  SensorOpen,
  SensorOffset,  // degrees C added to the reading
  ValveStuckOpen,
  ValveStuckClosed,
  ValveSlow,   // ms added to the opening and the closing delay
  MfcBlocked,  // share of the flow that is lost
  Leak,        // sccm let in from outside
  RobotTimeout,
  PumpStop,
};

inline constexpr double kWornHeaterLoss = 0.3;  // PLT-06 [1]: 30 % less power

enum class Module : std::uint8_t { Pm1, Pm2, Pm3, Efem, Vtm };

// The valve or MFC inside the module. None for every other fault.
enum class Part : std::uint8_t { None, Ald1, Ald2, PurgeA, PurgeB, MfcA, MfcB };

struct FaultRequest {
  FaultKind kind = FaultKind::HeaterOpen;
  Module module = Module::Pm1;
  Part part = Part::None;
  std::optional<std::int64_t> startNs = std::nullopt;     // simulation time, empty: now
  std::optional<std::int64_t> durationNs = std::nullopt;  // empty: until the run ends
  double strength = 0.0;
};

enum class FaultError : std::uint8_t {
  None,
  BadTarget,    // this kind of fault cannot happen there
  BadTime,      // starts in the past or does not last
  BadStrength,  // outside the range of this kind
  Conflict,     // overlaps the same or the opposite fault on the same target
};

// An accepted fault. Active from startNs up to, not including, endNs.
struct FaultLabel {
  FaultKind kind = FaultKind::HeaterOpen;
  Module module = Module::Pm1;
  Part part = Part::None;
  std::int64_t startNs = 0;
  std::int64_t endNs = 0;
  double strength = 0.0;
};

// What the models of one module need for one step.
struct ModuleFaults {
  HeaterFaults heater;
  ChamberFaults chamber;
  bool robotTimeout = false;
};

[[nodiscard]] std::string_view toString(FaultKind kind) noexcept;
[[nodiscard]] std::string_view toString(Module module) noexcept;
[[nodiscard]] std::string_view toString(Part part) noexcept;
[[nodiscard]] std::string_view toString(FaultError error) noexcept;

class FaultInjector {
public:
  // A refused fault changes nothing and leaves no label. Not for the scan: it allocates.
  [[nodiscard]] FaultError inject(const FaultRequest& request, std::int64_t nowNs);

  // The faults of a step that starts at timeNs. Depends only on the labels and the time, so a
  // replay with the same labels sees the same faults.
  [[nodiscard]] ModuleFaults at(Module module, std::int64_t timeNs) const noexcept;

  // In the order of injection, faults that have not started yet included.
  [[nodiscard]] const std::vector<FaultLabel>& labels() const noexcept { return labels_; }

  // The label log as CSV, for a run that ended at runEndNs. A fault scheduled for later never
  // happened, so it is left out, and an end after the run is written as the end of the run.
  void writeLabels(std::ostream& out, const TimeSettings& settings, std::int64_t runEndNs) const;

private:
  std::vector<FaultLabel> labels_;
};

}  // namespace aldex::plant
