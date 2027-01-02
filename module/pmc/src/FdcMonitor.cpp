#include "aldex/pmc/FdcMonitor.hpp"

namespace aldex::pmc {

void FdcMonitor::startRun() noexcept {}
FdcWarning FdcMonitor::sample(const PulseSample& /*s*/) noexcept { return {}; }
FdcWarning FdcMonitor::onPulseEnd(const Pulse& /*pulse*/) noexcept { return {}; }
int FdcMonitor::consecutiveMissed() const noexcept { return 0; }
WaferFdc FdcMonitor::closeWafer(std::optional<double> /*tvLockPct*/) noexcept { return {}; }

}  // namespace aldex::pmc
