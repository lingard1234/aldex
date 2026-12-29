#pragma once
// Fixed-size ring buffer of scan frames ("black box").
// The Soft PLC pushes one frame per scan (1 ms). When an alarm is raised, the last
// N frames are frozen into a dump so the alarm can be explained and later replayed.
//
// No allocation after construction: safe to call push() from the scan loop.

#include <array>
#include <cstddef>
#include <vector>

namespace aldex::common {

template <typename Frame, std::size_t Capacity>
class BlackBox {
  static_assert(Capacity > 0, "capacity must be positive");

public:
  void push(const Frame& f) noexcept {
    buf_[head_] = f;
    head_ = (head_ + 1) % Capacity;
    if (size_ < Capacity) ++size_;
  }

  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

  // Oldest -> newest copy of the last `n` frames (n is clamped to size()).
  // Called once per alarm, outside the hot path, so the allocation is fine.
  [[nodiscard]] std::vector<Frame> snapshot(std::size_t n = Capacity) const {
    if (n > size_) n = size_;
    std::vector<Frame> out;
    out.reserve(n);
    const std::size_t start = (head_ + Capacity - n) % Capacity;
    for (std::size_t i = 0; i < n; ++i) out.push_back(buf_[(start + i) % Capacity]);
    return out;
  }

private:
  std::array<Frame, Capacity> buf_{};
  std::size_t head_ = 0;  // next write position
  std::size_t size_ = 0;
};

}  // namespace aldex::common
