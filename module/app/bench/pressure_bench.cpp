// E9: throttle valve at a fixed position, a PID with one set of gains and the PID with gains by
// pressure, on the same chamber. Prints the tables of docs/experiments/E9.md. Virtual time, so
// every run gives the same numbers.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "aldex/plant/ChamberModel.hpp"
#include "aldex/plc/PressureControl.hpp"
#include "aldex/pmc/PressureGains.hpp"

using aldex::plant::ChamberFaults;
using aldex::plant::ChamberModel;
using aldex::plant::ChamberParams;
using aldex::plant::ThrottleDrive;
using aldex::plc::PidGainPoint;
using aldex::plc::PressureControl;

namespace {

using Gains = std::array<PidGainPoint, PressureControl::kGainPoints>;

constexpr double kProcessSccm = 200.0;  // per line, PMC spec 2.1
constexpr double kIdleSccm = 50.0;
constexpr double kFixedPct = 38.0;  // before PMC-04
constexpr double kBand = 0.02;      // settling band of the control design

Gains scheduled() {
  Gains gains{};
  for (std::size_t i = 0; i < gains.size(); ++i) {
    const aldex::pmc::PressureGain& g = aldex::pmc::kPressureGains.at(i);
    gains.at(i) = {.pv = g.torr, .gains = {.kp = g.kp, .ki = g.ki}};
  }
  return gains;
}

// The best single set of the same search.
Gains single() {
  Gains gains = scheduled();
  for (PidGainPoint& point : gains) point.gains = {.kp = 60.0, .ki = 280.0};
  return gains;
}

struct Drive {
  double setTorr = 0.0;  // 0: the valve goes to positionPct
  double positionPct = 100.0;
  double sccm = kProcessSccm;
  std::array<bool, 2> ald{};
};

class Chamber {
public:
  Chamber(const ChamberParams& params, std::uint64_t seed, const Gains& gains)
      : model_(params, seed), valve_(params.throttleStrokeMs), gains_(gains) {
    for (int ms = 0; ms < 5'000; ++ms) (void)scan({.sccm = kIdleSccm});  // idle purge, valve open
  }

  // 1 ms. Returns the pressure.
  double scan(const Drive& drive) {
    const double command = control_.execute({.setTorr = drive.setTorr,
                                             .pressureTorr = model_.pressureTorr(),
                                             .positionPct = drive.positionPct,
                                             .gains = gains_});
    for (int step = 0; step < ChamberModel::kStepsPerMs; ++step) {
      model_.step({.mfcSetSccm = {drive.sccm, drive.sccm},
                   .purgeOpen = {true, true},
                   .aldOpen = drive.ald,
                   .throttlePct = valve_.positionPct(),
                   .pumpOn = true},
                  faults);
      valve_.step(command);
    }
    return model_.pressureTorr();
  }

  [[nodiscard]] double valvePct() const noexcept { return valve_.positionPct(); }

  ChamberFaults faults;

private:
  ChamberModel model_;
  ThrottleDrive valve_;
  PressureControl control_;
  Gains gains_;
};

double quantile(std::vector<double> values, double q) {
  std::ranges::sort(values);
  return values.at(static_cast<std::size_t>(q * static_cast<double>(values.size() - 1)));
}

// 1. Error at 1.00 Torr, 10 s after the flow starts. Every seed is another pair of MFCs.
void printHolding(const ChamberParams& params) {
  constexpr int kSeeds = 100;
  struct Case {
    std::string name;
    ChamberFaults faults;
    double conductance = 1.0;
  };
  std::array<Case, 4> cases{{{.name = "정상 (MFC 오차 ±1% FS)", .faults = {}},
                             {.name = "MFC A가 30% 막힘", .faults = {}},
                             {.name = "리크 50 sccm", .faults = {}},
                             {.name = "배기가 20% 약해짐", .faults = {}, .conductance = 0.8}}};
  cases[1].faults.mfcLoss[0] = 0.3;
  cases[2].faults.leakSccm = 50.0;

  std::cout << "\n| 상황 | 제어 | 오차 P50 % | P95 % | P99 % | 최대 % |\n"
            << "| --- | --- | --- | --- | --- | --- |\n";
  for (const Case& c : cases) {
    ChamberParams changed = params;
    for (auto& point : changed.conductance) point.litersPerS *= c.conductance;
    for (const bool control : {false, true}) {
      std::vector<double> errors;
      for (int seed = 1; seed <= kSeeds; ++seed) {
        Chamber chamber(changed, static_cast<std::uint64_t>(seed), scheduled());
        chamber.faults = c.faults;
        double torr = 0.0;
        for (int ms = 0; ms < 10'000; ++ms) {
          torr = chamber.scan({.setTorr = control ? 1.0 : 0.0, .positionPct = kFixedPct});
        }
        errors.push_back(100.0 * std::abs(torr - 1.0));
      }
      std::cout << std::format("| {} | {} | {:.2f} | {:.2f} | {:.2f} | {:.2f} |\n", c.name,
                               control ? "압력 제어" : "38% 고정 (바꾸기 전)",
                               quantile(errors, 0.5), quantile(errors, 0.95),
                               quantile(errors, 0.99), quantile(errors, 1.0));
    }
  }
}

// 2. From one pressure to the next, 5 s each.
std::vector<std::vector<double>> printSteps(const ChamberParams& params) {
  struct Step {
    std::string name;
    double torr;
    double sccm;
  };
  const std::array<Step, 6> steps{{{"대기에서 1.0", 1.0, kProcessSccm},
                                   {"1.0에서 0.3", 0.3, kProcessSccm},
                                   {"0.3에서 1.0", 1.0, kProcessSccm},
                                   {"1.0에서 3.0", 3.0, kProcessSccm},
                                   {"3.0에서 1.0", 1.0, kProcessSccm},
                                   {"1.0, 유량 25% 감소", 1.0, 0.75 * kProcessSccm}}};
  std::cout
      << "\n| 압력 변화 (Torr) | 게인 | 정착 ±2% s | 오버슈트 % | 마지막 1초의 최대 오차 % |\n"
      << "| --- | --- | --- | --- | --- |\n";
  std::array<Chamber, 2> chambers{Chamber(params, 42, single()), Chamber(params, 42, scheduled())};
  std::array<double, 2> last{};
  std::vector<std::vector<double>> curves(2);
  for (std::size_t c = 0; c < 2; ++c) last.at(c) = chambers.at(c).scan({.sccm = kIdleSccm});
  for (const Step& step : steps) {
    for (std::size_t c = 0; c < 2; ++c) {
      // A disturbance has no direction: then any deviation counts.
      const double from = last.at(c);
      const bool sameSet = std::abs(from - step.torr) < kBand * step.torr;
      int settledMs = 0;
      double over = 0.0;
      double end = 0.0;
      for (int ms = 0; ms < 5'000; ++ms) {
        const double torr = chambers.at(c).scan({.setTorr = step.torr, .sccm = step.sccm});
        curves.at(c).push_back(torr);
        const double e = (torr - step.torr) / step.torr;
        if (std::abs(e) > kBand) settledMs = ms + 1;
        over = std::max(over, sameSet ? std::abs(e) : (step.torr > from ? e : -e));
        if (ms >= 4'000) end = std::max(end, std::abs(e));
        last.at(c) = torr;
      }
      std::cout << std::format("| {} | {} | {:.2f} | {:.1f} | {:.2f} |\n", step.name,
                               c == 0 ? "하나로 고정" : "구간별 (지금)", settledMs / 1000.0,
                               100.0 * over, 100.0 * end);
    }
  }
  return curves;
}

// 3. Ten ALD cycles with the valve locked as the spec says, and with the control left on.
void printPulses(const ChamberParams& params) {
  std::cout << "\n| ALD 중 밸브 | 펄스 중 최대 편차 % | 퍼지 끝의 최대 오차 % | 밸브가 움직인 폭 "
               "(%p) |\n| --- | --- | --- | --- |\n";
  for (const bool locked : {true, false}) {
    Chamber chamber(params, 42, scheduled());
    for (int ms = 0; ms < 10'000; ++ms) (void)chamber.scan({.setTorr = 1.0});
    const double lockPct = chamber.valvePct();
    double peak = 0.0;
    double purged = 0.0;
    double lowPct = 100.0;
    double highPct = 0.0;
    for (int ms = 0; ms < 17'000; ++ms) {
      const int t = ms % 1'700;  // TMA 50, purge 600, H2O 50, purge 1000 ms
      const double torr = chamber.scan({.setTorr = locked ? 0.0 : 1.0,
                                        .positionPct = lockPct,
                                        .ald = {t < 50, t >= 650 && t < 700}});
      peak = std::max(peak, std::abs(torr - 1.0));
      if (t == 649 || t == 1'699) purged = std::max(purged, std::abs(torr - 1.0));
      lowPct = std::min(lowPct, chamber.valvePct());
      highPct = std::max(highPct, chamber.valvePct());
    }
    std::cout << std::format("| {} | {:.1f} | {:.2f} | {:.1f} |\n",
                             locked ? "위치 고정 (지금)" : "압력 제어 계속", 100.0 * peak,
                             100.0 * purged, highPct - lowPct);
  }
}

}  // namespace

int main(int argc, char** argv) try {
  if (argc != 4) {
    std::cerr << "usage: aldex_pressure_bench pm_v1.yaml timing-profile.yaml curves.csv\n";
    return 1;
  }
  const ChamberParams params = aldex::plant::loadChamberParams(argv[1], argv[2]);
  printHolding(params);
  const std::vector<std::vector<double>> curves = printSteps(params);
  printPulses(params);

  std::ofstream csv(argv[3]);
  csv << "s,single,scheduled\n";
  for (std::size_t ms = 0; ms < curves[0].size(); ms += 10) {
    csv << std::format("{:.2f},{:.4f},{:.4f}\n", static_cast<double>(ms) / 1000.0, curves[0][ms],
                       curves[1][ms]);
  }
  csv.close();
  if (!csv) {
    std::cerr << "cannot write " << argv[3] << "\n";
    return 1;
  }
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << "\n";
  return 1;
}
