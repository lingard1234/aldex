// E8: the same warm-up, 10 minutes of holding and one opened door for every heater controller.
// Prints the tables of docs/experiments/E8.md. Virtual time, so every run gives the same numbers.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "aldex/plant/HeaterModel.hpp"
#include "aldex/plc/HeaterControl.hpp"
#include "aldex/plc/Pid.hpp"

using aldex::plant::HeaterModel;
using aldex::plant::HeaterParams;
using aldex::plc::HeaterControl;
using aldex::plc::Pid;
using aldex::plc::PidGains;

namespace {

constexpr double kSetC = 300.0;
constexpr double kStartC = 25.0;
constexpr double kPeriodS = 0.1;
// In samples of 100 ms
constexpr std::size_t kHoldFrom = 4'000;
constexpr std::size_t kDoorOpens = 10'000;
constexpr std::size_t kDoorCloses = 10'600;
constexpr std::size_t kEnd = 12'000;
constexpr double kDoorLoss = 0.2;  // 20 % more heat lost

// Called every 100 ms with the reading, returns the duty.
using Controller = std::function<double(double)>;

Controller onOff() {
  return [](double c) { return c < kSetC ? 1.0 : 0.0; };
}

// The controller before PLC-05, with or without the duty that holds 300 C.
Controller proportional(double holdDuty) {
  return [holdDuty](double c) { return std::clamp(holdDuty + 0.05 * (kSetC - c), 0.0, 1.0); };
}

// The textbook sum: no anti-windup, no derivative filter.
Controller plainPid(const PidGains& g) {
  return [g, integral = 0.0, last = kStartC](double c) mutable {
    const double error = kSetC - c;
    integral += g.ki * kPeriodS * error;
    const double rate = (c - std::exchange(last, c)) / kPeriodS;
    return std::clamp(g.kp * error + integral - g.kd * rate, 0.0, 1.0);
  };
}

Controller pidBlock(const PidGains& g) {
  return [pid = Pid({.gains = {{.pv = 0.0, .gains = g}},
                     .periodS = kPeriodS,
                     .filterS = HeaterControl::kFilterS})](double c) mutable {
    return pid.execute({.setpoint = kSetC, .pv = c}).out;
  };
}

// The loop of the Soft PLC as it is, called once per scan.
Controller softPlc() {
  return [control = HeaterControl()](double c) mutable {
    double duty = 0.0;
    for (int scan = 0; scan < HeaterControl::kPeriodScans; ++scan) {
      duty = control.execute(kSetC, c);
    }
    return duty;
  };
}

// The true temperature every 100 ms.
std::vector<double> run(const HeaterParams& params, double powerLoss, const Controller& control) {
  HeaterModel heater(params, 42);
  std::vector<double> curve;
  curve.reserve(kEnd);
  for (std::size_t k = 0; k < kEnd; ++k) {
    curve.push_back(heater.actualC());
    const double duty = control(heater.sensorC());
    const bool door = k >= kDoorOpens && k < kDoorCloses;
    for (int step = 0; step < 100 * HeaterModel::kStepsPerMs; ++step) {
      const double lossW = (heater.actualC() - params.ambientC) / params.resistanceKPerW;
      heater.step({.output = duty, .disturbanceW = door ? -kDoorLoss * lossW : 0.0},
                  {.powerLoss = powerLoss});
    }
  }
  return curve;
}

// Seconds from `from` until the curve is within band and stays there up to `to`, or "-".
std::string settled(const std::vector<double>& curve, std::size_t from, std::size_t to,
                    double bandC) {
  std::size_t k = to;
  while (k > from && std::abs(curve[k - 1] - kSetC) <= bandC) --k;
  if (k == to) return "-";
  return std::format("{:.1f}", static_cast<double>(k - from) * kPeriodS);
}

void printRow(const std::string& name, const std::vector<double>& curve) {
  const auto at = [&](std::size_t k) { return curve.begin() + static_cast<std::ptrdiff_t>(k); };
  const double maxC = *std::max_element(at(0), at(kDoorOpens));
  std::vector<double> errors;
  double squares = 0.0;
  double sum = 0.0;
  for (std::size_t k = kHoldFrom; k < kDoorOpens; ++k) {
    const double e = curve[k] - kSetC;
    errors.push_back(std::abs(e));
    squares += e * e;
    sum += e;
  }
  std::ranges::sort(errors);
  const auto n = static_cast<double>(errors.size());
  const auto rank = [&](double q) { return errors[static_cast<std::size_t>(q * (n - 1.0))]; };
  double deviation = 0.0;
  for (std::size_t k = kDoorOpens; k < kDoorCloses; ++k) {
    deviation = std::max(deviation, std::abs(curve[k] - kSetC));
  }
  std::cout << std::format(
      "| {} | {:.2f} | {} | {} | {:+.2f} | {:.2f} | {:.2f} | {:.2f} | {:.2f} | {:.2f} | {} |\n",
      name, 100.0 * std::max(0.0, maxC - kSetC) / (kSetC - kStartC),
      settled(curve, 0, kDoorOpens, 0.02 * kSetC), settled(curve, 0, kDoorOpens, 1.0), sum / n,
      std::sqrt(squares / n), rank(0.95), rank(0.99), errors.back(), deviation,
      settled(curve, kDoorOpens, kDoorCloses, 1.0));
}

void printHeader(const std::string& title) {
  std::cout << "\n"
            << title << "\n\n"
            << "| 제어 | 오버슈트 % | 정착 ±2% s | 정착 ±1 ℃ s | 평균 오차 ℃ | RMS ℃ | P95 ℃ | "
               "P99 ℃ | 최대 ℃ | 문 열림 최대 편차 ℃ | 회복 s |\n"
            << "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
}

}  // namespace

int main(int argc, char** argv) try {
  if (argc != 3) {
    std::cerr << "usage: aldex_heater_bench pm_v1.yaml curves.csv\n";
    return 1;
  }
  const std::array<HeaterParams, 3> chambers = aldex::plant::loadHeaterParams(argv[1]);
  const double holdDuty = (kSetC - HeaterControl::kRoomC) * HeaterControl::kHoldDutyPerC;
  const PidGains& gains = HeaterControl::kGains;

  const std::vector<std::pair<std::string, Controller>> versions{
      {"On/Off", onOff()},
      {"P", proportional(0.0)},
      {"P + 유지 출력 (바꾸기 전)", proportional(holdDuty)},
      {"PID v1 (안티와인드업 없음)", plainPid(gains)},
      {"PID v2 (안티와인드업, 미분 필터)", pidBlock(gains)},
      {"PID v4 (피드포워드, 지금)", softPlc()},
  };
  printHeader("PM1");
  std::vector<std::vector<double>> curves;
  for (const auto& [name, control] : versions) {
    curves.push_back(run(chambers[0], 0.0, control));
    printRow(name, curves.back());
  }

  printHeader("다른 히터");
  const std::array<std::pair<std::string, std::pair<HeaterParams, double>>, 3> heaters{{
      {"PM2", {chambers[1], 0.0}},
      {"PM3", {chambers[2], 0.0}},
      {"PM1, 10% 열화", {chambers[0], 0.1}},
  }};
  for (const auto& [name, heater] : heaters) {
    printRow(name + ", P + 유지 출력", run(heater.first, heater.second, proportional(holdDuty)));
    printRow(name + ", PID v4", run(heater.first, heater.second, softPlc()));
  }

  std::ofstream csv(argv[2]);
  csv << "s,on_off,p,p_hold,pid_v1,pid_v2,pid_v4\n";
  for (std::size_t k = 0; k < kEnd; k += 5) {
    csv << std::format("{:.1f}", static_cast<double>(k) * kPeriodS);
    for (const std::vector<double>& curve : curves) csv << std::format(",{:.3f}", curve[k]);
    csv << "\n";
  }
  csv.close();
  if (!csv) {
    std::cerr << "cannot write " << argv[2] << "\n";
    return 1;
  }
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << "\n";
  return 1;
}
