#include "aldex/app/ModuleApp.hpp"

#include <array>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace aldex::app {
namespace {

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

ModuleApp::ModuleApp(const common::IoMap& map, plc::InterlockTable interlocks,
                     plant::VirtualPlant plant, plant::TimeMode mode)
    : field_(map, std::move(interlocks), std::move(plant)),
      driver_(field_.plc().memory(), &plcLock_),
      tags_(map, driver_),
      pm1_("PM1", tags_) {
  (void)driver_.connect();  // SimDriver in the same process is always reachable
  if (mode == plant::TimeMode::Realtime) {
    realtime_.emplace(field_.plc(), field_.plant(), plcLock_);
  }
}

void ModuleApp::tick() {
  if (realtime_) {
    // The PLC scans on its own clock. If the OS stalls it, polling now would read registers from
    // before the last tick's commands, such as the cycle count of the previous wafer.
    realtime_->waitForScan();
  } else {
    for (int scan = 0; scan < kScansPerTick; ++scan) field_.scan();
  }
  // With SimDriver this cannot fail. PIF-03 / PIF-05 handle a lost PLC.
  (void)tags_.poll();
  pm1_.tick(kTickMs);
}

std::optional<plc::RealtimeReport> ModuleApp::stopRealtime() {
  if (!realtime_) return std::nullopt;
  return realtime_->stop();
}

void ModuleApp::writeFaultLabels(std::ostream& out, const plant::TimeSettings& settings) const {
  field_.plant().faults().writeLabels(out, settings, field_.nowNs());
}

void ModuleApp::logNewAlarms(std::ostream& out) {
  // Ids only grow, and the oldest records may be gone by now.
  for (const pmc::AlarmRecord& r : pm1_.alarms().records()) {
    if (r.id <= loggedAlarmId_) continue;
    loggedAlarmId_ = r.id;
    out << std::format("{} t={}.{:03}s {} {} {} | action: {}\n", pmc::toString(r.severity),
                       r.raisedAtMs / 1000, r.raisedAtMs % 1000, r.module, pmc::toString(r.code),
                       pmc::alarmText(r), pmc::actionOf(r.code));
  }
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
