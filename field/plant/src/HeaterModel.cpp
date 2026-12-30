#include "aldex/plant/HeaterModel.hpp"

namespace aldex::plant {

std::array<HeaterParams, 3> loadHeaterParams(const std::filesystem::path& /*file*/) { return {}; }

HeaterModel::HeaterModel(const HeaterParams& params, std::uint64_t seed)
    : params_(params), rng_(seed), actualC_(params.ambientC), sensorC_(params.ambientC) {}

void HeaterModel::step(const HeaterInputs& /*in*/, const HeaterFaults& /*faults*/) noexcept {}

}  // namespace aldex::plant
