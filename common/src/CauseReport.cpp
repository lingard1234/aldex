#include "aldex/common/CauseReport.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <utility>

namespace aldex::common {
namespace {

using Frames = std::vector<ScanFrame>;

constexpr std::int16_t kPulsesRunning = 1;  // plc::PulseState
constexpr std::int16_t kPulsesAborted = 3;
constexpr int kTopSuspects = 3;

// Sums up to each frame, so that the mean of any window costs two lookups.
class Sums {
public:
  template <typename Value>
  Sums(const Frames& frames, Value value) {
    sums_.reserve(frames.size() + 1);
    sums_.push_back(0.0);
    for (std::size_t i = 0; i < frames.size(); ++i) sums_.push_back(sums_.back() + value(i));
  }
  // Frames from, ..., to - 1.
  [[nodiscard]] double sum(std::size_t from, std::size_t to) const {
    return sums_[to] - sums_[from];
  }
  [[nodiscard]] double mean(std::size_t from, std::size_t to) const {
    return sum(from, to) / static_cast<double>(to - from);
  }

private:
  std::vector<double> sums_;
};

// --- Switches: what they report is the fault itself. ---

void findFlag(const Frames& frames, std::uint16_t bit, const char* signal, const char* evidence,
              const char* cause, std::vector<Deviation>& out) {
  const auto it = std::ranges::find_if(frames, [&](const ScanFrame& f) { return f.has(bit); });
  if (it == frames.end()) return;
  out.push_back({.ms = it->ms,
                 .fromStart = it == frames.begin(),
                 .signal = signal,
                 .evidence = evidence,
                 .causes = {cause}});
}

// --- ALD valves: the limit switch has to follow the command in time. ---

void findValve(const Frames& frames, std::uint16_t outBit, std::uint16_t closedBit,
               const std::string& name, const ChamberFacts& facts, std::vector<Deviation>& out) {
  std::optional<Deviation> first;
  std::size_t commandAt = 0;
  for (std::size_t i = 0; i < frames.size(); ++i) {
    const bool open = frames[i].has(outBit);
    if (i == 0 || open != frames[i - 1].has(outBit)) commandAt = i;
    const bool follows = frames[i].has(closedBit) != open;
    const auto waited = static_cast<double>(i - commandAt);
    const double limit = std::ceil(open ? facts.valveOpenMs : facts.valveCloseMs);
    if (!first && !follows && waited > limit) {
      first = Deviation{.ms = frames[i].ms,
                        .signal = "PM1 " + name + " limit switch",
                        .evidence = std::format("not {} {:.0f} ms after the command",
                                                open ? "open" : "closed", waited),
                        .causes = {(open ? "VALVE_STUCK_CLOSED " : "VALVE_STUCK_OPEN ") + name}};
    } else if (first && follows && waited > limit && i > 0 &&
               frames[i - 1].has(closedBit) != frames[i].has(closedBit)) {
      // It got there after all.
      first->evidence = std::format("{} {:.0f} ms after the command, allowed {:.0f} ms",
                                    open ? "open" : "closed", waited, limit);
      first->causes = {"VALVE_SLOW " + name};
    }
  }
  if (first) out.push_back(std::move(*first));
}

// --- Temperature. ---

constexpr std::size_t kJumpMs = 50;
// The heater can change the reading by 0.17 C in 50 ms, and the noise of two means is 0.02 C.
constexpr double kJumpC = 0.35;

// Places where the reading moved faster than any heater could. Two means next to each other, or
// the noise would hide a small jump.
std::vector<std::size_t> findJumps(const Frames& frames, const Sums& temperature,
                                   const Sums& broken, std::vector<Deviation>& out) {
  std::vector<std::size_t> jumps;
  const auto stepAt = [&](std::size_t i) {
    return temperature.mean(i, i + kJumpMs) - temperature.mean(i - kJumpMs, i);
  };
  for (std::size_t i = kJumpMs; i + kJumpMs <= frames.size(); ++i) {
    if (broken.sum(i - kJumpMs, i + kJumpMs) > 0.0 || std::abs(stepAt(i)) <= kJumpC) continue;
    std::size_t at = i;
    for (const std::size_t end = std::min(i + 2 * kJumpMs, frames.size() - kJumpMs); i <= end;
         ++i) {
      if (std::abs(stepAt(i)) > std::abs(stepAt(at))) at = i;
    }
    if (jumps.empty()) {
      out.push_back(
          {.ms = frames[at].ms,
           .signal = "PM1 temperature reading",
           .evidence = std::format("jumped by {:+.1f} C, no heater is that fast", stepAt(at)),
           .causes = {"SENSOR_OFFSET"}});
    }
    jumps.push_back(at);
  }
  return jumps;
}

constexpr std::size_t kHeatWindowMs = 2'000;
constexpr std::size_t kHeatStepMs = 100;
constexpr std::size_t kHeatEdgeMs = 200;  // averaged at both ends for the slope
constexpr double kMinHeatW = 200.0;       // less says nothing about the heater
constexpr double kLostW = 100.0;          // a sensor that is 10 C off looks like 50 W
constexpr double kOpenShare = 0.8;

// Heat balance: commanded power = heat kept + heat lost to the surroundings.
void findHeater(const Frames& frames, const ChamberFacts& facts, const Sums& temperature,
                const Sums& broken, const std::vector<std::size_t>& jumps,
                std::vector<Deviation>& out) {
  const Sums duty(frames, [&](std::size_t i) { return frames[i].heaterDuty; });
  const auto delay = static_cast<std::size_t>(facts.heaterDeadTimeMs);
  std::optional<Deviation> first;
  double worstShare = 0.0;
  double worstLostW = 0.0;
  double worstInW = 0.0;
  for (std::size_t from = delay; from + kHeatWindowMs <= frames.size(); from += kHeatStepMs) {
    const std::size_t to = from + kHeatWindowMs;
    if (broken.sum(from, to) > 0.0 || std::ranges::any_of(jumps, [&](std::size_t at) {
          return at + kJumpMs > from && at < to + kJumpMs;
        })) {
      continue;
    }
    const double inW = facts.heaterPowerW * duty.mean(from - delay, to - delay);
    if (inW < kMinHeatW) continue;
    const double perS =
        (temperature.mean(to - kHeatEdgeMs, to) - temperature.mean(from, from + kHeatEdgeMs)) /
        (static_cast<double>(kHeatWindowMs - kHeatEdgeMs) / 1000.0);
    const double keptW = facts.heatCapacityJPerK * perS;
    const double leavingW =
        (temperature.mean(from, to) - facts.ambientC) / facts.heatResistanceKPerW;
    const double lostW = inW - keptW - leavingW;
    // Every term may be off, and in the worst case all in the same direction.
    if (lostW <= kLostW + facts.tolerance * (inW + std::abs(keptW) + std::abs(leavingW))) continue;
    if (!first) {
      first = Deviation{.ms = frames[to - 1].ms,
                        .fromStart = from == delay,
                        .signal = "PM1 heat balance",
                        .evidence = {},
                        .causes = {}};
    }
    if (lostW / inW > worstShare) {
      worstShare = lostW / inW;
      worstLostW = lostW;
      worstInW = inW;
    }
  }
  if (!first) return;
  first->evidence = std::format("{:.0f} W of {:.0f} W commanded do not arrive ({:.0f} %)",
                                worstLostW, worstInW, 100.0 * worstShare);
  first->causes = {worstShare >= kOpenShare ? "HEATER_OPEN" : "HEATER_WORN"};
  out.push_back(std::move(*first));
}

constexpr double kTemperatureBandC = 5.0;  // spec 4.3: PM-TC-02 below 295 C at a setpoint of 300 C

// Left its band after it had been inside. A consequence, so it names no cause.
void findTemperature(const Frames& frames, const Sums& temperature, std::vector<Deviation>& out) {
  bool wasInside = false;
  for (std::size_t to = kHeatStepMs; to <= frames.size(); to += kHeatStepMs) {
    const ScanFrame& last = frames[to - 1];
    const double offC = temperature.mean(to - kHeatStepMs, to) - last.heaterSetC;
    if (std::abs(offC) <= kTemperatureBandC) {
      wasInside = true;
    } else if (wasInside) {
      out.push_back({.ms = last.ms,
                     .signal = "PM1 temperature",
                     .evidence = std::format("{:+.1f} C off the setpoint, allowed {:.0f} C", offC,
                                             kTemperatureBandC),
                     .causes = {}});
      return;
    }
  }
}

// --- Gas. ---

constexpr double kSccmPerTorrLPerS = 60.0 * 1000.0 / 760.0;
constexpr std::size_t kGasWindowMs = 100;
constexpr std::size_t kGasStepMs = 50;
constexpr std::size_t kFlowSettleMs = 2'000;  // more than 6 time constants of an MFC
constexpr double kMaxThrottleStepPct = 0.5;   // per scan: the valve is not where the value says
constexpr std::size_t kPurgeMoveMs = 6;       // a purge valve has no switch, it takes up to 5 ms
constexpr double kGasMarginSccm = 5.0;        // on top of the error of the MFCs
constexpr double kPumpDeadShare = 0.8;

double pumpingLPerS(const ChamberFacts& facts, double throttlePct) {
  const auto& curve = facts.pumping;
  if (curve.empty()) return 0.0;
  const auto above = std::ranges::find_if(
      curve, [&](const ChamberFacts::Pumping& p) { return p.throttlePct >= throttlePct; });
  if (above == curve.begin()) return above->litersPerS;
  if (above == curve.end()) return curve.back().litersPerS;
  const auto& below = *(above - 1);
  return below.litersPerS + (above->litersPerS - below.litersPerS) *
                                (throttlePct - below.throttlePct) /
                                (above->throttlePct - below.throttlePct);
}

double commandedSccm(const ScanFrame& f) {
  return (f.has(kPurgeAOut) ? f.mfcSetSccm[0] : 0.0F) +
         (f.has(kPurgeBOut) ? f.mfcSetSccm[1] : 0.0F);
}

// Gas balance: gas let in = gas kept + gas pumped. Only while no pulse goes on and the flows have
// settled, because nobody measures how much a pulse or a moving MFC lets in.
void findGas(const Frames& frames, const ChamberFacts& facts, std::vector<Deviation>& out) {
  const Sums pumped(frames, [&](std::size_t i) {
    return frames[i].chamberTorr * pumpingLPerS(facts, frames[i].throttlePct) * kSccmPerTorrLPerS;
  });
  const Sums disturbed(frames, [&](std::size_t i) {
    const ScanFrame& f = frames[i];
    const bool pulse =
        f.has(kAld1Out) || f.has(kAld2Out) || !f.has(kAld1Closed) || !f.has(kAld2Closed);
    const bool throttleJumped =
        i > 0 && std::abs(f.throttlePct - frames[i - 1].throttlePct) > kMaxThrottleStepPct;
    constexpr std::uint16_t kPurge = kPurgeAOut | kPurgeBOut;
    const bool purgeMoves =
        i >= kPurgeMoveMs && ((f.bits ^ frames[i - kPurgeMoveMs].bits) & kPurge) != 0;
    return pulse || throttleJumped || purgeMoves ? 1.0 : 0.0;
  });
  const Sums flowChanged(frames, [&](std::size_t i) {
    return i > 0 && frames[i].mfcSetSccm != frames[i - 1].mfcSetSccm ? 1.0 : 0.0;
  });

  const double limit = facts.flowErrorSccm + kGasMarginSccm;
  const double sccmPerTorrStep =
      facts.volumeL * kSccmPerTorrLPerS / (static_cast<double>(kGasWindowMs) / 1000.0);
  std::optional<Deviation> first;
  bool tooMuch = false;
  double worst = 0.0;
  int pumpDead = 0;
  int pumpAlive = 0;
  for (std::size_t from = kFlowSettleMs; from + kGasWindowMs < frames.size(); from += kGasStepMs) {
    const std::size_t to = from + kGasWindowMs;  // the last frame
    if (disturbed.sum(from, to + 1) > 0.0 || flowChanged.sum(from - kFlowSettleMs, to + 1) > 0.0) {
      continue;
    }
    const double inSccm = commandedSccm(frames[from]);
    const double keptSccm = (frames[to].chamberTorr - frames[from].chamberTorr) * sccmPerTorrStep;
    const double pumpedSccm = pumped.mean(from, to + 1);
    const double extraSccm = keptSccm + pumpedSccm - inSccm;
    if (std::abs(extraSccm) <= limit + facts.tolerance * (std::abs(keptSccm) + pumpedSccm)) {
      continue;
    }
    if (!first) {
      tooMuch = extraSccm > 0.0;
      first = Deviation{.ms = frames[to].ms,
                        .fromStart = from == kFlowSettleMs,
                        .signal = "PM1 gas balance",
                        .evidence = {},
                        .causes = {}};
    }
    if ((extraSccm > 0.0) != tooMuch) continue;  // another fault on top: the first one counts
    if (std::abs(extraSccm) > std::abs(worst)) worst = extraSccm;
    // Without a pump all gas that flows in stays. Without a flow nothing tells the two apart: the
    // pressure stands still behind a dead pump and also where a leak and a pump are in balance.
    if (inSccm > limit) ++(keptSccm >= kPumpDeadShare * inSccm ? pumpDead : pumpAlive);
  }
  if (!first) return;
  if (!tooMuch) {
    first->evidence = std::format("{:.0f} sccm less gas than commanded", -worst);
    // There is no flow meter, and both lines run at the same flow.
    first->causes = {"MFC_BLOCKED MFC_A", "MFC_BLOCKED MFC_B"};
  } else {
    first->evidence = std::format("{:.0f} sccm more gas than the pump should leave", worst);
    if (pumpDead + pumpAlive == 0) {
      first->causes = {"LEAK", "PUMP_STOP"};
    } else {
      first->causes = {pumpDead > pumpAlive ? "PUMP_STOP" : "LEAK"};
    }
  }
  out.push_back(std::move(*first));
}

// --- Timeline. ---

void addAlarms(const BlackBoxDump& dump, std::vector<TimelineEntry>& out) {
  for (std::size_t i = 1; i < dump.frames.size(); ++i) {
    const std::int16_t number = dump.frames[i].alarm;
    if (number == dump.frames[i - 1].alarm) continue;
    const AlarmNote* note = dump.findAlarm(number);
    out.push_back({.ms = dump.frames[i].ms,
                   .stage = Stage::Alarm,
                   .text = note ? note->module + " " + note->code + " " + note->text
                                : std::format("alarm number {}", number)});
  }
}

void addInterlocks(const Frames& frames, std::vector<TimelineEntry>& out) {
  std::vector<std::int16_t> seen;
  for (const ScanFrame& f : frames) {
    if (f.interlockId == 0 || std::ranges::find(seen, f.interlockId) != seen.end()) continue;
    seen.push_back(f.interlockId);
    out.push_back({.ms = f.ms,
                   .stage = Stage::Interlock,
                   .text = f.interlockId < 0
                               ? "no usable interlock table, outputs stay off"
                               : std::format("PLC-IL-{:02} blocks an output", f.interlockId)});
  }
}

void addSafeOutputs(const Frames& frames, std::vector<TimelineEntry>& out) {
  // An output that went off before anything was wrong is normal operation.
  const auto earliest = std::ranges::min_element(out, {}, &TimelineEntry::ms);
  if (earliest == out.end()) return;
  const std::int64_t fromMs = earliest->ms;
  bool heaterSeen = false;
  bool valvesSeen = false;
  for (std::size_t i = 1; i < frames.size(); ++i) {
    const ScanFrame& was = frames[i - 1];
    const ScanFrame& is = frames[i];
    if (is.ms < fromMs) continue;
    if (!heaterSeen && was.has(kHeaterOn) && !is.has(kHeaterOn)) {
      heaterSeen = true;
      out.push_back({.ms = is.ms, .stage = Stage::SafeOutput, .text = "heater off"});
    }
    if (!valvesSeen && was.pulseState == kPulsesRunning && is.pulseState == kPulsesAborted) {
      valvesSeen = true;
      out.push_back({.ms = is.ms,
                     .stage = Stage::SafeOutput,
                     .text = "pulses stopped, ALD valves commanded shut, purge on"});
    }
  }
}

std::string seconds(std::int64_t ms) {
  const std::int64_t size = ms < 0 ? -ms : ms;
  return std::format("{}{}.{:03}", ms < 0 ? "-" : "", size / 1000, size % 1000);
}

std::string jsonText(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (static_cast<unsigned char>(c) < 0x20) {
      out += std::format("\\u{:04x}", static_cast<int>(c));
      continue;
    }
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + '"';
}

}  // namespace

std::vector<Deviation> findDeviations(const Frames& frames, const ChamberFacts& facts) {
  std::vector<Deviation> out;
  if (frames.empty()) return out;
  findFlag(frames, kSensorBreak, "PM1 temperature sensor", "reports a broken wire", "SENSOR_OPEN",
           out);
  findFlag(frames, kAtmTimeout, "ATM robot motion", "not in position 3 s after its target",
           "ROBOT_TIMEOUT EFEM", out);
  findFlag(frames, kVtmTimeout, "VTM robot motion", "not in position 3 s after its target",
           "ROBOT_TIMEOUT VTM", out);
  findValve(frames, kAld1Out, kAld1Closed, "ALD1", facts, out);
  findValve(frames, kAld2Out, kAld2Closed, "ALD2", facts, out);

  const Sums temperature(frames, [&](std::size_t i) { return frames[i].heaterC; });
  const Sums broken(frames, [&](std::size_t i) { return frames[i].has(kSensorBreak) ? 1.0 : 0.0; });
  const std::vector<std::size_t> jumps = findJumps(frames, temperature, broken, out);
  findHeater(frames, facts, temperature, broken, jumps, out);
  findTemperature(frames, temperature, out);
  findGas(frames, facts, out);
  std::ranges::stable_sort(out, {}, &Deviation::ms);
  return out;
}

CauseReport explain(const BlackBoxDump& dump, const ChamberFacts& facts) {
  CauseReport report;
  const auto alarmFrame =
      std::ranges::find(dump.frames, dump.alarm, [](const ScanFrame& f) { return f.alarm; });
  const AlarmNote* alarm = dump.findAlarm(dump.alarm);
  if (alarm != nullptr) report.alarm = alarm->code;
  if (alarmFrame != dump.frames.end()) {
    report.alarmMs = alarmFrame->ms;
    const bool transfer = alarm != nullptr && !alarm->module.starts_with("PM");
    const CommandNote* command =
        dump.findCommand(transfer ? alarmFrame->transferCommand : alarmFrame->chamberCommand);
    if (command != nullptr) {
      report.command = command->module + " " + command->command;
      report.requestId = command->requestId;
    }
  }

  int place = 0;
  for (const Deviation& d : findDeviations(dump.frames, facts)) {
    report.timeline.push_back({.ms = d.ms,
                               .stage = Stage::Signal,
                               .text = d.signal + ": " + d.evidence +
                                       (d.fromStart ? " (since the recording began)" : "")});
    if (d.causes.empty()) continue;
    const bool tied = !report.suspects.empty() && report.suspects.back().ms == d.ms;
    const int rank = tied ? report.suspects.back().rank : place + 1;
    place += static_cast<int>(d.causes.size());
    if (rank > kTopSuspects) continue;
    for (const std::string& cause : d.causes) {
      report.suspects.push_back({.rank = rank, .cause = cause, .ms = d.ms, .signal = d.signal});
    }
  }
  addAlarms(dump, report.timeline);
  addInterlocks(dump.frames, report.timeline);
  addSafeOutputs(dump.frames, report.timeline);
  std::ranges::stable_sort(report.timeline, [](const TimelineEntry& a, const TimelineEntry& b) {
    return std::pair(a.ms, a.stage) < std::pair(b.ms, b.stage);
  });
  return report;
}

std::string_view toString(Stage stage) noexcept {
  switch (stage) {
    case Stage::Signal: return "SIGNAL";
    case Stage::Alarm: return "ALARM";
    case Stage::Interlock: return "INTERLOCK";
    case Stage::SafeOutput: return "SAFE_OUTPUT";
  }
  return "?";
}

std::string toText(const CauseReport& report, std::string_view verdict) {
  std::string out =
      std::format("Cause report: {} at t={}s\n\nSuspects\n", report.alarm, seconds(report.alarmMs));
  if (report.suspects.empty()) out += "  unknown: no signal names a cause\n";
  for (const Suspect& s : report.suspects) {
    const auto sharing = std::ranges::count(report.suspects, s.rank, &Suspect::rank);
    out +=
        std::format("  {}. {} ({}){}\n", s.rank, s.cause, s.signal, sharing > 1 ? " - tied" : "");
  }
  out += std::format("\nCommand in progress: {}\n",
                     report.command.empty()
                         ? "none"
                         : std::format("{} (request {})", report.command, report.requestId));
  out += "\nTimeline (s from the alarm, +s since the line before)\n";
  std::int64_t before = report.timeline.empty() ? 0 : report.timeline.front().ms;
  for (const TimelineEntry& e : report.timeline) {
    out += std::format("  {:>8} {:>8}  {:<11} {}\n", seconds(e.ms - report.alarmMs),
                       "+" + seconds(e.ms - before), toString(e.stage), e.text);
    before = e.ms;
  }
  if (!verdict.empty()) out += std::format("\nInjected fault: {}\n", verdict);
  return out;
}

std::string toJson(const CauseReport& report, std::string_view verdict) {
  std::string out = std::format("{{\n  \"alarm\": {},\n  \"alarm_ms\": {},\n  \"suspects\": [",
                                jsonText(report.alarm), report.alarmMs);
  std::string_view comma;
  for (const Suspect& s : report.suspects) {
    out += std::format("{}\n    {{\"rank\": {}, \"cause\": {}, \"ms\": {}, \"signal\": {}}}", comma,
                       s.rank, jsonText(s.cause), s.ms, jsonText(s.signal));
    comma = ",";
  }
  out += std::format("],\n  \"command\": {},\n  \"request_id\": {},\n  \"timeline\": [",
                     report.command.empty() ? "null" : jsonText(report.command), report.requestId);
  comma = {};
  for (const TimelineEntry& e : report.timeline) {
    out += std::format("{}\n    {{\"ms\": {}, \"stage\": {}, \"text\": {}}}", comma, e.ms,
                       jsonText(toString(e.stage)), jsonText(e.text));
    comma = ",";
  }
  out += "]";
  if (!verdict.empty()) out += std::format(",\n  \"verdict\": {}", jsonText(verdict));
  return out + "\n}\n";
}

}  // namespace aldex::common
