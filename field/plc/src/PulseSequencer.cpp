#include "aldex/plc/PulseSequencer.hpp"

#include <algorithm>
#include <limits>

namespace aldex::plc {
namespace {

using common::StepRow;

constexpr std::array<std::uint16_t, PulseSequencer::kAldValves> kAldBits{common::kValveAld1,
                                                                         common::kValveAld2};
constexpr std::uint16_t kPurge = common::kValvePurgeA | common::kValvePurgeB;
constexpr std::uint16_t kKnownValves = common::kValveAld1 | common::kValveAld2 | kPurge;

}  // namespace

std::uint16_t PulseSequencer::execute(const In& in) noexcept {
  ++scan_;
  watchSwitches(in.closed);
  const bool startEdge = startEdge_.execute(in.start);

  if (state_ == PulseState::Running) {
    if (in.abort) {
      state_ = PulseState::Aborted;
    } else {
      advance();
    }
  } else if (startEdge && !in.abort) {
    start(in);
  }

  switch (state_) {
    case PulseState::Idle: requested_ = 0; break;
    case PulseState::Running: requested_ = request(); break;
    // However a run ended, the chamber is purged until the next one.
    case PulseState::Done:
    case PulseState::Aborted:
    case PulseState::Rejected: requested_ = kPurge; break;
  }
  return requested_;
}

std::uint16_t PulseSequencer::confirm(const std::array<int, kAldValves>& blockedBy) noexcept {
  bool blocked = false;
  for (std::size_t v = 0; v < kAldValves; ++v) {
    blocked = blocked || ((requested_ & kAldBits[v]) != 0 && blockedBy[v] != 0);
  }
  std::uint16_t out = requested_;
  if (blocked) {
    state_ = PulseState::Aborted;
    alarm_ = PulseAlarm::Interlock;
    out = kPurge;
  }
  for (std::size_t v = 0; v < kAldValves; ++v) {
    const bool wanted = (requested_ & kAldBits[v]) != 0;
    record(v, (out & kAldBits[v]) != 0, wanted ? blockedBy[v] : 0);
  }
  return out;
}

void PulseSequencer::start(const In& in) noexcept {
  table_ = common::fromWords(in.table);
  tableAt_ = scan_;
  cycle_ = 0;
  step_ = 0;
  alarm_ = check(in.leads);
  if (alarm_ != PulseAlarm::None) {
    state_ = PulseState::Rejected;
    return;
  }
  leads_ = in.leads;
  // Make room for the earliest command of the first step.
  std::int32_t first = 0;
  for (const ValveLead& lead : leads_) first = std::max({first, lead.openMs, lead.closeMs});
  elapsedMs_ = -first;
  state_ = PulseState::Running;
}

PulseAlarm PulseSequencer::check(const std::array<ValveLead, kAldValves>& leads) const noexcept {
  // The count comes first: the checksum reads that many rows.
  constexpr auto kMaxSteps = static_cast<std::int32_t>(common::StepTable::kMaxSteps);
  if (table_.stepCount < 0 || table_.stepCount > kMaxSteps ||
      table_.checksum != common::stepTableChecksum(table_)) {
    return PulseAlarm::Checksum;
  }
  // The cycle number has to fit its INT16 register.
  if (table_.stepCount == 0 || table_.cycles < 1 ||
      table_.cycles > std::numeric_limits<std::int16_t>::max()) {
    return PulseAlarm::BadTable;
  }
  for (const ValveLead& lead : leads) {
    if (lead.openMs < 0 || lead.openMs > kMaxLeadMs || lead.closeMs < 0 ||
        lead.closeMs > kMaxLeadMs) {
      return PulseAlarm::BadTable;
    }
  }
  constexpr std::uint16_t kBothAld = common::kValveAld1 | common::kValveAld2;
  for (std::int32_t s = 0; s < table_.stepCount; ++s) {
    const StepRow& row = table_.steps[static_cast<std::size_t>(s)];
    if (row.durationMs < 1 || (row.valves & ~kKnownValves) != 0) return PulseAlarm::BadTable;
    if ((row.valves & kBothAld) == kBothAld) return PulseAlarm::BadTable;
    for (std::size_t v = 0; v < kAldValves; ++v) {
      // A pulse shorter than this would vanish or fall apart when its two edges are moved.
      const std::int32_t shift = leads[v].openMs - leads[v].closeMs;
      if ((row.valves & kAldBits[v]) != 0 && row.durationMs <= std::max(shift, -shift)) {
        return PulseAlarm::BadTable;
      }
    }
  }
  return PulseAlarm::None;
}

void PulseSequencer::advance() noexcept {
  const Position next = ahead(1);
  cycle_ = next.cycle;
  step_ = next.step;
  elapsedMs_ = next.elapsedMs;
  if (cycle_ >= table_.cycles) state_ = PulseState::Done;
}

PulseSequencer::Position PulseSequencer::ahead(std::int32_t ms) const noexcept {
  // elapsedMs_ is below the step's duration, which may be near the INT32 limit: no plain sum.
  Position at{.cycle = cycle_, .step = step_, .elapsedMs = elapsedMs_};
  while (at.cycle < table_.cycles) {
    const std::int32_t left =
        table_.steps[static_cast<std::size_t>(at.step)].durationMs - std::max(at.elapsedMs, 0);
    const std::int32_t waiting = std::min(at.elapsedMs, 0);  // before the first step
    if (ms + waiting < left) {
      at.elapsedMs += ms;
      return at;
    }
    ms += waiting - left;
    at.elapsedMs = 0;
    if (++at.step == table_.stepCount) {
      at.step = 0;
      ++at.cycle;
    }
  }
  return at;
}

bool PulseSequencer::planned(std::uint16_t valve, const Position& at) const noexcept {
  return at.elapsedMs >= 0 && at.cycle < table_.cycles &&
         (table_.steps[static_cast<std::size_t>(at.step)].valves & valve) != 0;
}

std::uint16_t PulseSequencer::request() const noexcept {
  std::uint16_t valves = 0;
  const Position now = ahead(0);
  // The chamber was being purged until now and has to be until the first step begins.
  if (now.elapsedMs < 0) valves |= kPurge;
  if (planned(common::kValvePurgeA, now)) valves |= common::kValvePurgeA;
  if (planned(common::kValvePurgeB, now)) valves |= common::kValvePurgeB;
  for (std::size_t v = 0; v < kAldValves; ++v) {
    // Opening edges move openMs earlier and closing edges closeMs earlier.
    const bool byOpen = planned(kAldBits[v], ahead(leads_[v].openMs));
    const bool byClose = planned(kAldBits[v], ahead(leads_[v].closeMs));
    const bool on = leads_[v].openMs >= leads_[v].closeMs ? byOpen || byClose : byOpen && byClose;
    if (on) valves |= kAldBits[v];
  }
  return valves;
}

// The length of the pulse planned to begin at `at`: neighbouring steps with the valve open add up.
std::int32_t PulseSequencer::targetMs(std::uint16_t valve, Position at) const noexcept {
  std::int64_t sum = 0;
  for (std::int32_t s = 0; s < table_.stepCount && planned(valve, at); ++s) {
    sum += table_.steps[static_cast<std::size_t>(at.step)].durationMs - at.elapsedMs;
    at.elapsedMs = 0;
    if (++at.step == table_.stepCount) {
      at.step = 0;
      ++at.cycle;
    }
  }
  return static_cast<std::int32_t>(
      std::min<std::int64_t>(sum, std::numeric_limits<std::int32_t>::max()));
}

void PulseSequencer::watchSwitches(const std::array<bool, kAldValves>& closed) noexcept {
  for (std::size_t v = 0; v < kAldValves; ++v) {
    std::optional<PulseRecord>& open = open_[v];
    if (!open) continue;
    PulseRecord& pulse = *open;
    if (pulse.openedAt == PulseRecord::kNever) {
      if (!closed[v]) pulse.openedAt = scan_;
    } else if (closed[v] && pulse.offAt != PulseRecord::kNever) {
      pulse.closedAt = scan_;
      finish(open);
    }
  }
}

void PulseSequencer::record(std::size_t valve, bool on, int blockedBy) noexcept {
  std::optional<PulseRecord>& open = open_[valve];
  if ((on && !on_[valve]) || (blockedBy != 0 && !on_[valve])) {
    if (open) finish(open);  // the switch never reported closed
    const Position begin = ahead(leads_[valve].openMs);
    open = PulseRecord{.valve = static_cast<int>(valve),
                       .cycle = begin.cycle + 1,
                       .tableAt = tableAt_,
                       .targetMs = targetMs(kAldBits[valve], begin)};
    if (on) open->onAt = scan_;
  }
  if (open && blockedBy != 0) open->interlockId = blockedBy;
  if (open && !on && open->offAt == PulseRecord::kNever) {
    open->offAt = open->onAt == PulseRecord::kNever ? PulseRecord::kNever : scan_;
    // Still shut when the command goes away: it never opened and will not any more.
    if (open->openedAt == PulseRecord::kNever) finish(open);
  }
  on_[valve] = on;
}

void PulseSequencer::finish(std::optional<PulseRecord>& open) noexcept {
  if (!open) return;
  PulseRecord& pulse = *open;
  if (pulse.openedAt == PulseRecord::kNever) {
    pulse.widthErrorMs = -pulse.targetMs;
    pulse.hasWidth = true;
  } else if (pulse.closedAt != PulseRecord::kNever) {
    pulse.widthErrorMs =
        static_cast<std::int32_t>(pulse.closedAt - pulse.openedAt) - pulse.targetMs;
    pulse.hasWidth = true;
  }
  records_.push(pulse);
  open.reset();
}

}  // namespace aldex::plc
