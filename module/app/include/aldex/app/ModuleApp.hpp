#pragma once
// Plant, Soft PLC and PM1 wired together. Simulation time only: the caller decides how fast
// tick() is called, so tests run without waiting and give the same result every time.

#include "aldex/common/IoMap.hpp"
#include "aldex/common/SimDriver.hpp"
#include "aldex/ipc/Protocol.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/SoftPlc.hpp"
#include "aldex/pmc/PMCController.hpp"
#include "aldex/pmc/Recipe.hpp"
#include "aldex/pmc/TagService.hpp"

namespace aldex::app {

class ModuleApp {
public:
  static constexpr int kTickMs = 10;
  static constexpr int kScansPerTick = 10;  // 1 ms scan
  static constexpr int kStepsPerScan = 10;  // 0.1 ms plant step

  // Throws std::invalid_argument if the map lacks a needed tag or cannot hold the setpoint. map
  // must outlive the app. A bad interlock table does not stop the start: see SoftPlc.
  ModuleApp(const common::IoMap& map, plc::InterlockTable interlocks);

  // Replaces the default recipe. False while a wafer is processed.
  [[nodiscard]] bool loadRecipe(const pmc::ConvertedRecipe& recipe) {
    return pm1_.loadRecipe(recipe);
  }

  // 10 ms: 10 PLC scans with 10 plant steps each, then one PMC tick.
  void tick();

  // Answers one frame from the CTC.
  [[nodiscard]] ipc::Bytes handle(const ipc::Frame& frame);
  [[nodiscard]] ipc::StateMsg state() const;

private:
  [[nodiscard]] ipc::ReplyMsg run(const ipc::CommandMsg& msg);

  plant::VirtualPlant plant_;
  plc::SoftPlc plc_;
  common::SimDriver driver_;
  pmc::TagService tags_;
  pmc::PMCController pm1_;
};

}  // namespace aldex::app
