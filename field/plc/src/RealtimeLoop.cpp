#include "aldex/plc/RealtimeLoop.hpp"

namespace aldex::plc {

RealtimeLoop::RealtimeLoop(SoftPlc& plc, plant::VirtualPlant& plant, std::mutex& plcLock)
    : plc_(plc), plant_(plant), plcLock_(plcLock) {}
RealtimeLoop::~RealtimeLoop() { stop(); }
void RealtimeLoop::waitForScan() const {}
RealtimeReport RealtimeLoop::stop() { return {}; }

}  // namespace aldex::plc
