#include "aldex/tmc/LoadLock.hpp"

namespace aldex::tmc {

LoadLockResult LoadLock::pump(const LoadLockInputs&) noexcept { return {}; }
LoadLockResult LoadLock::vent(const LoadLockInputs&) noexcept { return {}; }
LoadLockEvent LoadLock::onTickMs(int, const LoadLockInputs&) noexcept { return {}; }
LoadLockOutputs LoadLock::outputs() const noexcept { return {}; }
std::string_view toString(LoadLockState) noexcept { return "?"; }
std::string_view toString(LoadLockReason) noexcept { return "?"; }
std::string_view toString(LoadLockAlarm) noexcept { return "?"; }

}  // namespace aldex::tmc
