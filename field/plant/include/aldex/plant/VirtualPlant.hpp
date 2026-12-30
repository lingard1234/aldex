#pragma once
// PLACEHOLDER physics: the heater is at its setpoint at once and the pressure never moves.
// HeaterModel (PLT-01) replaces the heater part once the PLC computes a heater output, and PLT-02
// (W2) the pressure part.

namespace aldex::plant {

struct PlantInputs {  // written by the PLC
  double heaterSetC = 25.0;
};

struct PlantOutputs {  // read by the PLC
  double heaterC = 25.0;
  double chamberTorr = 0.02;
  bool gateClosed = true;
};

class VirtualPlant {
public:
  // One 0.1 ms step.
  void step() noexcept { out_.heaterC = in_.heaterSetC; }

  void write(const PlantInputs& in) noexcept { in_ = in; }
  [[nodiscard]] const PlantOutputs& read() const noexcept { return out_; }

private:
  PlantInputs in_;
  PlantOutputs out_;
};

}  // namespace aldex::plant
