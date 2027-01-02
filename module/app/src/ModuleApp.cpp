#include "aldex/app/ModuleApp.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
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

// One file holds the geometry of the plant and the taught positions. Teaching errors come with
// TMC-04.
tmc::Teaching teach(const plant::TransferParams& params) {
  const auto positions = [](const std::array<plant::StationParams, 3>& stations) {
    std::array<tmc::TaughtPosition, 3> out{};
    for (std::size_t i = 0; i < stations.size(); ++i) {
      const plant::StationParams& s = stations.at(i);
      out.at(i) = {
          .thetaDeg = s.thetaDeg, .extendMm = s.extendMm, .lowZMm = s.lowZMm, .liftMm = s.liftMm};
    }
    return out;
  };
  tmc::Teaching teaching{.atm = positions(params.atmStations),
                         .vtm = positions(params.vtmStations),
                         .slotPitchMm = params.slotPitchMm};
  for (std::size_t a = 0; a < tmc::kAxes; ++a) {
    teaching.tolerance.at(a) = params.robot.axes.at(a).tolerance;
  }
  return teaching;
}

}  // namespace

ModuleApp::ModuleApp(const common::IoMap& map, plc::InterlockTable interlocks,
                     plant::VirtualPlant plant, plant::TimeMode mode, std::int64_t run)
    : field_(map, std::move(interlocks), std::move(plant)),
      driver_(field_.plc().memory(), &plcLock_),
      tags_(map, driver_),
      pm1_("PM1", tags_),
      tmc_(tags_, teach(field_.plant().transfer().params())),
      run_(run) {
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
  pm1_.setWaferInside(tags_.value("PM1.Wafer.Present") != 0.0);
  pm1_.setOtherTmGateOpen(tags_.value("LLA.Gate.Closed") == 0.0 ||
                          tags_.value("LLB.Gate.Closed") == 0.0);
  transferEvents_ = tmc_.tick(kTickMs, pm1_.handle(pmc::Cmd::GateReq).accepted);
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
  const auto answer = [&](const auto& msg) {
    return ipc::encode(frame.seq,
                       msg ? run(*msg) : ipc::ReplyMsg{.accepted = false, .reason = "BAD_MESSAGE"});
  };
  if (frame.type == ipc::MessageType::Command) return answer(ipc::decodeCommand(frame.payload));
  if (frame.type == ipc::MessageType::AlarmCommand) {
    return answer(ipc::decodeAlarmCommand(frame.payload));
  }
  return {};
}

ipc::ReplyMsg ModuleApp::run(const ipc::CommandMsg& msg) {
  if (msg.module == "PM1") return runChamber(msg.command);
  if (msg.module != "TMC") return {.accepted = false, .reason = "UNKNOWN_MODULE"};
  const pmc::CmdResult gate = pm1_.handle(pmc::Cmd::GateReq);
  const tmc::TmcReply reply = tmc_.handle(msg.command, pmc::toString(gate.reason));
  return {.accepted = reply.accepted, .reason = std::string(reply.reason)};
}

ipc::ReplyMsg ModuleApp::runChamber(std::string_view command) {
  for (const auto& [name, cmd] : kCommands) {
    if (name != command) continue;
    // The PMC only sees the gate sensor, and the gate may still be about to open.
    if ((cmd == pmc::Cmd::Run || cmd == pmc::Cmd::StartPm) && tmc_.usesChamber()) {
      return {.accepted = false, .reason = std::string(pmc::toString(pmc::Reason::GateOpen))};
    }
    const pmc::CmdResult result = pm1_.handle(cmd);
    return {.accepted = result.accepted, .reason = std::string(pmc::toString(result.reason))};
  }
  return {.accepted = false, .reason = "UNKNOWN_COMMAND"};
}

ipc::ReplyMsg ModuleApp::run(const ipc::AlarmCommandMsg& msg) {
  if (msg.source != "PM1") return {.accepted = false, .reason = "UNKNOWN_MODULE"};
  pmc::AlarmReply reply{};
  if (msg.command == "ACK") {
    reply = pm1_.ackAlarm(msg.id, msg.user);
  } else if (msg.command == "CLEAR") {
    reply = pm1_.clearAlarm(msg.id, msg.user);
  } else {
    return {.accepted = false, .reason = "UNKNOWN_COMMAND"};
  }
  const bool ok = reply == pmc::AlarmReply::Ok;
  return {.accepted = ok, .reason = ok ? "NONE" : std::string(pmc::toString(reply))};
}

void ModuleApp::resendAlarms() noexcept {
  sentAlarms_ = 0;
  resending_ = true;
}

std::vector<ipc::Bytes> ModuleApp::takeAlarmFrames() {
  std::vector<ipc::Bytes> frames;
  const std::uint64_t newest = pm1_.alarms().revision();
  if (sentAlarms_ != newest) {
    std::vector<const pmc::AlarmRecord*> changed;
    for (const pmc::AlarmRecord& r : pm1_.alarms().records()) {
      if (r.revision > sentAlarms_) changed.push_back(&r);
    }
    // In the order of the changes, so that one number tells what was sent.
    std::ranges::sort(changed, {}, &pmc::AlarmRecord::revision);
    if (changed.size() > kAlarmFrames) changed.resize(kAlarmFrames);
    for (const pmc::AlarmRecord* r : changed) {
      frames.push_back(
          ipc::encode(++alarmSeq_, ipc::AlarmMsg{.source = "PM1",
                                                 .run = run_,
                                                 .id = r->id,
                                                 .module = r->module,
                                                 .code = std::string(pmc::toString(r->code)),
                                                 .state = std::string(pmc::toString(r->state)),
                                                 .text = pmc::alarmText(*r),
                                                 .count = static_cast<std::uint32_t>(r->count),
                                                 .raisedAtMs = r->raisedAtMs,
                                                 .lastAtMs = r->lastAtMs,
                                                 .ackedAtMs = r->ackedAtMs,
                                                 .clearedAtMs = r->clearedAtMs,
                                                 .ackedBy = r->ackedBy,
                                                 .clearedBy = r->clearedBy}));
      sentAlarms_ = r->revision;
    }
  }
  if (resending_ && sentAlarms_ == newest) {
    frames.push_back(ipc::encode(++alarmSeq_, ipc::AlarmsSentMsg{.source = "PM1"}));
    resending_ = false;
  }
  return frames;
}

ipc::StateMsg ModuleApp::state() const {
  const pmc::PmSnapshot s = pm1_.snapshot();
  return {.module = s.module,
          .state = std::string(pmc::toString(s.state)),
          .heaterC = s.heaterC,
          .chamberTorr = s.chamberTorr,
          .wafer = tags_.value("PM1.Wafer.Present") != 0.0,
          .result = std::string(pmc::toString(s.result)),
          .cycles = static_cast<std::uint32_t>(s.waferCycles)};
}

ipc::TransferStateMsg ModuleApp::transferState() const {
  const tmc::TmcStatus s = tmc_.status();
  const auto unit = [](const tmc::TmcStatus::Unit& u) {
    return ipc::TransferStateMsg::Unit{
        .state = std::string(u.state), .alarm = std::string(u.alarm), .wafer = u.wafer};
  };
  return {.module = "TMC",
          .units = {unit(s.atm), unit(s.vtm), unit(s.lla), unit(s.llb)},
          .loadPort = s.loadPort};
}

}  // namespace aldex::app
