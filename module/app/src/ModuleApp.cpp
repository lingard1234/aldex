#include "aldex/app/ModuleApp.hpp"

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
                     plant::VirtualPlant plant, plant::TimeMode mode)
    : field_(map, std::move(interlocks), std::move(plant)),
      driver_(field_.plc().memory(), &plcLock_),
      tags_(map, driver_),
      pm1_("PM1", tags_),
      tmc_(tags_, teach(field_.plant().transfer().params())),
      notes_(tags_) {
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
  noteAlarms();
}

// Only ALARMs: a warning stops nothing, so there is nothing to explain.
void ModuleApp::noteAlarms() {
  for (const tmc::TmcEvent& event : transferEvents_) {
    if (event.kind == tmc::TmcEventKind::Alarm) notes_.alarm(event.unit, event.alarm, {});
  }
  const std::vector<pmc::AlarmRecord>& records = pm1_.alarms().records();
  if (records.empty() || records.back().id == notedAlarmId_) return;
  for (const pmc::AlarmRecord& r : records) {
    if (r.id <= notedAlarmId_) continue;
    notedAlarmId_ = r.id;
    if (r.severity == pmc::Severity::Alarm) {
      notes_.alarm(r.module, pmc::toString(r.code), pmc::alarmText(r));
    }
  }
}

std::optional<common::BlackBoxDump> ModuleApp::takeDump(const plant::TimeSettings& settings,
                                                        bool lastCall) {
  common::BlackBoxDump dump;
  {
    const std::scoped_lock hold(plcLock_);
    plc::BlackBoxRecorder& recorder = field_.plc().blackBox();
    if (lastCall) recorder.finish();
    const std::optional<std::int16_t> alarm = recorder.ready();
    if (!alarm) return std::nullopt;
    dump.alarm = *alarm;
  }
  // Not under the lock: a fresh 0.7 MB costs more than filling it.
  dump.frames.resize(plc::BlackBoxRecorder::kDumpFrames);
  {
    const std::scoped_lock hold(plcLock_);
    dump.frames.resize(field_.plc().blackBox().take(dump.frames));
  }
  dump.run = plant::logHeader(settings);
  notes_.explainNumbers(dump);
  return dump;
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
  if (!msg) return ipc::encode(frame.seq, {.accepted = false, .reason = "BAD_MESSAGE"});
  const ipc::ReplyMsg reply = run(*msg);
  if (reply.accepted) notes_.command(msg->module, msg->command, frame.seq);
  return ipc::encode(frame.seq, reply);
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

ipc::StateMsg ModuleApp::state() const {
  const pmc::PmSnapshot s = pm1_.snapshot();
  return {.module = s.module,
          .state = std::string(pmc::toString(s.state)),
          .heaterC = s.heaterC,
          .chamberTorr = s.chamberTorr};
}

}  // namespace aldex::app
