#include "aldex/common/SimDriver.hpp"

#include <algorithm>
#include <cstddef>

namespace aldex::common {
namespace {
bool inRange(int start, std::size_t count) {
  return start >= 0 && static_cast<std::size_t>(start) <= PlcMemory::kSize &&
         count <= PlcMemory::kSize - static_cast<std::size_t>(start);
}

template <typename T>
auto slice(std::span<T> area, int start, std::size_t count) {
  return area.subspan(static_cast<std::size_t>(start), count);
}
}  // namespace

std::unique_lock<std::mutex> SimDriver::lockPlc() const {
  return plcLock_ == nullptr ? std::unique_lock<std::mutex>() : std::unique_lock(*plcLock_);
}

void SimDriver::setReachable(bool reachable) noexcept {
  reachable_ = reachable;
  if (!reachable) connected_ = false;
}

PlcStatus SimDriver::connect() {
  connected_ = reachable_;
  return connected_ ? PlcStatus::Ok : PlcStatus::NotConnected;
}

PlcStatus SimDriver::readWords(IoArea area, int start, std::span<std::uint16_t> out) {
  if (!connected_) return PlcStatus::NotConnected;
  if (area != IoArea::D || !inRange(start, out.size())) return PlcStatus::BadAddress;
  const auto hold = lockPlc();
  std::ranges::copy(slice(plc_.words(), start, out.size()), out.begin());
  return PlcStatus::Ok;
}

PlcStatus SimDriver::writeWords(IoArea area, int start, std::span<const std::uint16_t> values) {
  if (!connected_) return PlcStatus::NotConnected;
  if (area != IoArea::D || !inRange(start, values.size())) return PlcStatus::BadAddress;
  const auto hold = lockPlc();
  std::ranges::copy(values, slice(plc_.words(), start, values.size()).begin());
  return PlcStatus::Ok;
}

PlcStatus SimDriver::readBits(IoArea area, int start, std::span<bool> out) {
  if (!connected_) return PlcStatus::NotConnected;
  if (area == IoArea::D || !inRange(start, out.size())) return PlcStatus::BadAddress;
  const auto hold = lockPlc();
  std::ranges::copy(slice(plc_.bits(area), start, out.size()), out.begin());
  return PlcStatus::Ok;
}

PlcStatus SimDriver::writeBits(IoArea area, int start, std::span<const bool> values) {
  if (!connected_) return PlcStatus::NotConnected;
  if (area == IoArea::D || !inRange(start, values.size())) return PlcStatus::BadAddress;
  const auto hold = lockPlc();
  std::ranges::copy(values, slice(plc_.bits(area), start, values.size()).begin());
  return PlcStatus::Ok;
}

}  // namespace aldex::common
