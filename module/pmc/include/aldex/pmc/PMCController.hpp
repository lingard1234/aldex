#pragma once
// Top level of one process module (spec 7): takes commands, runs the tick, publishes the state.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "aldex/pmc/AlarmManager.hpp"
#include "aldex/pmc/FdcMonitor.hpp"
#include "aldex/pmc/PMStateMachine.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/RecipeExecutor.hpp"
#include "aldex/pmc/TagService.hpp"

namespace aldex::pmc {

struct PmSnapshot {
  std::string module;
  PMState state = PMState::Idle;
  double heaterC = 0.0;
  double chamberTorr = 0.0;
  WaferResult result = WaferResult::None;  // current or last wafer
  int waferCycles = 0;                     // set when its ALD ends
};

class PMCController {
public:
  // module is the tag prefix, e.g. "PM1". tags must outlive the controller.
  // Throws std::invalid_argument if the IO map cannot hold a setpoint.
  PMCController(std::string module, TagService& tags);
  // The alarm manager asks this object whether a cause is gone.
  PMCController(const PMCController&) = delete;
  PMCController& operator=(const PMCController&) = delete;
  PMCController(PMCController&&) = delete;
  PMCController& operator=(PMCController&&) = delete;
  ~PMCController() = default;

  CmdResult handle(Cmd c);
  // Starts with the default ProcessRecipe. Refused for a recipe that failed to convert, and while a
  // wafer is processed or a PM is going on, so a running recipe never changes.
  // fdc holds what this PM measures with exactly this recipe: the pulse times change dP. Without a
  // golden no pulse is judged.
  [[nodiscard]] bool loadRecipe(const ConvertedRecipe& recipe, const FdcParams& fdc = {});
  // From whoever moves the wafers: the TMC (W5).
  void setWaferInside(bool inside) noexcept { ctx_.waferInside = inside; }
  // Another gate to the transfer module is open (PLC-IL-09). A PM knows only its own gate.
  void setOtherTmGateOpen(bool open) noexcept { ctx_.otherTmGateOpen = open; }
  // Every 10 ms, after TagService::poll().
  void tick(int dtMs);
  [[nodiscard]] PmSnapshot snapshot() const;

  [[nodiscard]] const AlarmManager& alarms() const noexcept { return alarms_; }
  AlarmReply ackAlarm(std::uint32_t id, std::string_view user) {
    return alarms_.ack(id, user, nowMs_);
  }
  AlarmReply clearAlarm(std::uint32_t id, std::string_view user) {
    return alarms_.clear(id, user, nowMs_);
  }
  void newJob() { alarms_.newJob(nowMs_); }
  // Of the last wafer that reached DONE.
  [[nodiscard]] const WaferFdc& waferFdc() const noexcept { return waferFdc_; }

private:
  void runPulses(PMState before);
  void writeSetpoints();
  void writePressureGains();
  void samplePulses();
  void onStateChange(PMState before);
  void raise(Alarm code, const AlarmDetail& detail);
  [[nodiscard]] AlarmDetail detailOf(Alarm code) const;
  [[nodiscard]] bool leaking() const noexcept;
  [[nodiscard]] bool causeGone() const noexcept;

  std::string module_;
  TagService& tags_;
  std::string heaterPv_;
  std::string heaterSv_;
  std::string pressure_;
  std::string gateClosed_;
  std::string mfcA_;
  std::string mfcB_;
  std::string throttle_;
  std::string throttlePv_;
  std::string pressureSv_;
  PMStateMachine machine_;
  RecipeExecutor executor_;
  PmParams params_;  // of the loaded recipe
  Context ctx_;
  FdcMonitor fdc_;
  AlarmManager alarms_;
  WaferFdc waferFdc_;
  bool gainsSent_ = false;
  // Where the throttle valve stood at the end of the last STAB. ALD keeps it there.
  double lockPct_ = params_.processThrottlePct;
  std::optional<double> waferLockPct_;  // empty until this wafer has finished its STAB
  std::int64_t nowMs_ = 0;              // simulation time since the start
};

}  // namespace aldex::pmc
