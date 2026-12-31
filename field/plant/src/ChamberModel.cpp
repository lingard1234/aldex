#include "aldex/plant/ChamberModel.hpp"

namespace aldex::plant {

// Stub: the PLT-02 tests must fail first.
ChamberParams loadChamberParams(const std::filesystem::path& /*pmFile*/,
                                const std::filesystem::path& /*timingFile*/) {
  return {};
}

Valve::Valve(const ValveParams& /*params*/, std::mt19937_64& /*rng*/)
    : openSteps_(0), closeSteps_(0) {}
void Valve::step(bool /*openCommand*/) noexcept { waited_ = openSteps_ + closeSteps_; }

Mfc::Mfc(const MfcParams& params, std::mt19937_64& /*rng*/) : params_(params), errorSccm_(0.0) {}
void Mfc::step(double /*setSccm*/) noexcept { setSccm_ = errorSccm_; }

ChamberModel::ChamberModel(const ChamberParams& params, std::uint64_t seed)
    : params_(params),
      rng_(seed),
      mfcs_{Mfc(params.mfc, rng_), Mfc(params.mfc, rng_)},
      purgeValves_{Valve(params.valve, rng_), Valve(params.valve, rng_)},
      aldValves_{Valve(params.valve, rng_), Valve(params.valve, rng_)} {}
void ChamberModel::step(const ChamberInputs& /*in*/) noexcept {}

}  // namespace aldex::plant
