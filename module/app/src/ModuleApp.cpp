#include "aldex/app/ModuleApp.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace aldex::app {
namespace {

constexpr int kScansPerTick = 10;  // 1 ms scan
constexpr int kStepsPerScan = 10;  // 0.1 ms plant step

// Names from the PMC spec, section 1.2.
constexpr std::array<std::pair<std::string_view, pmc::Cmd>, 7> kCommands{{
    {"RUN", pmc::Cmd::Run},
    {"ABORT", pmc::Cmd::Abort},
    {"ENABLE", pmc::Cmd::Enable},
    {"DISABLE", pmc::Cmd::Disable},
    {"START_PM", pmc::Cmd::StartPm},
    {"APPROVE", pmc::Cmd::Approve},
    {"GATE_REQ", pmc::Cmd::GateReq},
}};

}  // namespace

ModuleApp::ModuleApp(const common::IoMap& map)
    : plc_(map), driver_(plc_.memory()), tags_(map, driver_), pm1_("PM1", tags_) {
  (void)driver_.connect();  // SimDriver in the same process is always reachable
}

void ModuleApp::tick() {
  for (int scan = 0; scan < kScansPerTick; ++scan) {
    for (int step = 0; step < kStepsPerScan; ++step) plant_.step();
    plc_.scan(plant_);
  }
  // With SimDriver this cannot fail. PIF-03 / PIF-05 handle a lost PLC.
  (void)tags_.poll();
  pm1_.tick(kTickMs);
}

ipc::Bytes ModuleApp::handle(const ipc::Frame& frame) {
  if (frame.type != ipc::MessageType::Command) return {};
  const auto msg = ipc::decodeCommand(frame.payload);
  return ipc::encode(frame.seq,
                     msg ? run(*msg) : ipc::ReplyMsg{.accepted = false, .reason = "BAD_MESSAGE"});
}

ipc::ReplyMsg ModuleApp::run(const ipc::CommandMsg& msg) {
  if (msg.module != "PM1") return {.accepted = false, .reason = "UNKNOWN_MODULE"};
  for (const auto& [name, cmd] : kCommands) {
    if (name != msg.command) continue;
    const pmc::CmdResult result = pm1_.handle(cmd);
    return {.accepted = result.accepted, .reason = std::string(pmc::toString(result.reason))};
  }
  return {.accepted = false, .reason = "UNKNOWN_COMMAND"};
}

ipc::StateMsg ModuleApp::state() const {
  const pmc::PmSnapshot s = pm1_.snapshot();
  return {.module = s.module,
          .state = std::string(pmc::toString(s.state)),
          .heaterC = s.heaterC,
          .chamberTorr = s.chamberTorr};
}

}  // namespace aldex::app
