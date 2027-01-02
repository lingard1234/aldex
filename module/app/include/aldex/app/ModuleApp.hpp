#pragma once
// Plant, Soft PLC, PM1 and the TMC wired together. In virtual mode there is no clock: the caller
// decides how fast tick() is called, so tests run without waiting and give the same result every
// time. In realtime mode plant and PLC follow the clock on their own, and the caller has to pace
// tick().

#include <cstdint>
#include <mutex>
#include <optional>
#include <ostream>
#include <string_view>
#include <vector>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/ipc/Protocol.hpp"
#include "aldex/plant/TimeMode.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/RealtimeLoop.hpp"
#include "aldex/plc/VirtualField.hpp"
#include "aldex/pmc/PMCController.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/TagService.hpp"
#include "aldex/tmc/TmcController.hpp"

namespace aldex::app {

class ModuleApp {
public:
  static constexpr int kTickMs = 10;
  static constexpr int kScansPerTick = 10;  // 1 ms scan
  static constexpr int kStepsPerScan = plc::VirtualField::kStepsPerScan;

  // Throws std::invalid_argument if the map lacks a needed tag or cannot hold the setpoint. map
  // must outlive the app. A bad interlock table does not stop the start: see SoftPlc.
  // Realtime starts the plant and PLC threads here, so the plant brings its faults along.
  // run goes out with every alarm: a number that no other Module process has used.
  ModuleApp(const common::IoMap& map, plc::InterlockTable interlocks, plant::VirtualPlant plant,
            plant::TimeMode mode = plant::TimeMode::Virtual, std::int64_t run = 0);

  // Replaces the default recipe. False while a wafer is processed. fdc turns the pulse detection
  // on, see PMCController::loadRecipe().
  [[nodiscard]] bool loadRecipe(const pmc::ConvertedRecipe& recipe,
                                const pmc::FdcParams& fdc = {}) {
    return pm1_.loadRecipe(recipe, fdc);
  }

  // 10 ms: 10 PLC scans with 10 plant steps each, then one TMC and one PMC tick. In realtime the
  // field runs by itself and this waits for the next scan, up to 1 ms if the PLC is on time.
  void tick();

  // What the robots and load locks finished, or which alarm stopped them, in the last tick.
  [[nodiscard]] const tmc::TmcController::Events& transferEvents() const noexcept {
    return transferEvents_;
  }

  // Realtime only: ends the threads and returns how well the scans kept their period. The app must
  // not tick after that.
  std::optional<plc::RealtimeReport> stopRealtime();

  // The faults that happened so far (PLT-06 [3]). In realtime only after stopRealtime().
  void writeFaultLabels(std::ostream& out, const plant::TimeSettings& settings) const;

  // One line for every alarm and warning since the last call: when, where, what was measured
  // against which limit, and the automatic action of spec 4.3. Call it between ticks, it allocates.
  void logNewAlarms(std::ostream& out);

  // Alarm records that changed since the last call, for the CTC. At most kAlarmFrames, the rest
  // comes with the next calls: a CTC that connects late must not get a long history in one burst.
  // Call it between ticks, it allocates.
  static constexpr std::size_t kAlarmFrames = 16;
  [[nodiscard]] std::vector<ipc::Bytes> takeAlarmFrames();
  // For a new connection: send every record again, and say when all of them were sent.
  void resendAlarms() noexcept;

  // Answers one frame from the CTC.
  [[nodiscard]] ipc::Bytes handle(const ipc::Frame& frame);
  [[nodiscard]] ipc::StateMsg state() const;
  [[nodiscard]] ipc::TransferStateMsg transferState() const;

private:
  [[nodiscard]] ipc::ReplyMsg run(const ipc::CommandMsg& msg);
  [[nodiscard]] ipc::ReplyMsg run(const ipc::AlarmCommandMsg& msg);
  [[nodiscard]] ipc::ReplyMsg runChamber(std::string_view command);

  std::mutex plcLock_;  // never contended in virtual mode
  plc::VirtualField field_;
  common::SimDriver driver_;
  pmc::TagService tags_;
  pmc::PMCController pm1_;
  tmc::TmcController tmc_;
  tmc::TmcController::Events transferEvents_;
  std::int64_t run_;
  std::uint32_t loggedAlarmId_ = 0;
  std::uint64_t sentAlarms_ = 0;  // revision of the last record the CTC got
  std::uint32_t alarmSeq_ = 0;
  bool resending_ = true;
  std::optional<plc::RealtimeLoop> realtime_;  // last: its threads end before the rest goes away
};

}  // namespace aldex::app
