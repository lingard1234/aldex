#include "aldex/plant/FaultScenario.hpp"

namespace aldex::plant {

FaultScenario loadFaultScenario(const std::filesystem::path& /*file*/) { return {}; }
FaultRequest parseFault(const std::string& /*yaml*/) { return {}; }
FaultInjector makeFaults(const FaultScenario& /*scenario*/, std::uint64_t /*seed*/) { return {}; }

}  // namespace aldex::plant
