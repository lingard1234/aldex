#include "aldex/plant/FaultInjector.hpp"

namespace aldex::plant {

std::string_view toString(FaultKind /*kind*/) noexcept { return ""; }
std::string_view toString(Module /*module*/) noexcept { return ""; }
std::string_view toString(Part /*part*/) noexcept { return ""; }
std::string_view toString(FaultError /*error*/) noexcept { return ""; }

FaultError FaultInjector::inject(const FaultRequest& /*request*/, std::int64_t /*nowNs*/) {
  return FaultError::None;
}

ModuleFaults FaultInjector::at(Module /*module*/, std::int64_t /*timeNs*/) const noexcept {
  return {};
}

void FaultInjector::writeLabels(std::ostream& /*out*/, const TimeSettings& /*settings*/,
                                std::int64_t /*runEndNs*/) const {}

}  // namespace aldex::plant
