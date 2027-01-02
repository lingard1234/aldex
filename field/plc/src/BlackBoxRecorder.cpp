#include "aldex/plc/BlackBoxRecorder.hpp"

#include <algorithm>

namespace aldex::plc {

void BlackBoxRecorder::push(const common::ScanFrame& frame) noexcept {
  ring_.push(frame);
  if (ready_) ++ready_->late;
  const bool newAlarm = frame.alarm != lastAlarm_ && frame.alarm != 0;
  lastAlarm_ = frame.alarm;
  if (!running_ && newAlarm) running_ = Cut{.alarm = frame.alarm};
  if (running_ && ++running_->after == kAfter) finish();
}

std::optional<std::int16_t> BlackBoxRecorder::ready() const noexcept {
  return ready_ ? std::optional(ready_->alarm) : std::nullopt;
}

std::size_t BlackBoxRecorder::take(std::span<common::ScanFrame> out) noexcept {
  if (!ready_) return 0;
  const Cut cut = *ready_;
  ready_.reset();
  if (cut.late >= ring_.size()) return 0;
  const std::size_t length = std::min(kBefore + cut.after, ring_.size() - cut.late);
  ring_.copyTo(out.first(length), cut.late);
  return length;
}

void BlackBoxRecorder::finish() noexcept {
  if (!running_) return;
  ready_ = running_;
  running_.reset();
}

}  // namespace aldex::plc
