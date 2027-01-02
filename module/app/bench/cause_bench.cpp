// E18: does the cause report name the injected fault? Wafers go round through the whole Module, one
// fault per run comes at a random time, and the first alarm after it is explained and graded with
// the label of the fault injector (PLT-06). Prints the tables of docs/experiments/E18.md. Only the
// time to make a report is wall time; everything else is the same in every run.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "aldex/app/ModuleApp.hpp"
#include "aldex/plc/CauseGrade.hpp"
#include "aldex/pmc/Recipe.hpp"

namespace {

using namespace aldex;
using plant::FaultKind;
using plc::Grade;

constexpr std::int64_t kNsPerMs = 1'000'000;
constexpr int kTickMs = app::ModuleApp::kTickMs;
constexpr int kWarmMs = 200'000;  // RUN before the heater is steady raises PM-HT-01 by itself
constexpr int kFirstFaultMs = 10'000;
constexpr int kLastFaultMs = 400'000;  // the second wafer is in the chamber
constexpr int kWatchMs = 200'000;      // after the fault

// The same dumps are also explained with chamber facts that are this much off. The bench takes the
// facts from the model itself, which no real tool could do.
constexpr std::array kOff{0.02, 0.05, 0.10};

struct Setup {
  common::IoMap map;
  std::filesystem::path interlocks;
  plant::PlantParams params;
  pmc::ConvertedRecipe recipe;
  pmc::FdcParams fdc;
  common::ChamberFacts facts;
};

struct Kind {
  plant::FaultTarget target;
  plant::Module module = plant::Module::Pm1;
};

struct Result {
  std::string fault;  // empty: a healthy run
  double strength = 0.0;
  std::uint64_t seed = 0;
  std::int64_t faultMs = 0;
  std::string alarm;  // empty: none came
  std::int64_t alarmMs = 0;
  std::int64_t signalMs = -1;  // of the right suspect, -1: not among them
  Grade grade = Grade::Unknown;
  std::string first;  // all suspects of rank 1
  double reportMs = 0.0;
  std::array<Grade, kOff.size()> gradeOff{};
};

std::int64_t draw(std::mt19937_64& rng, std::int64_t count) {
  return static_cast<std::int64_t>(rng() % static_cast<std::uint64_t>(count));
}

// The ranges of the random faults of PLT-06.
double drawStrength(std::mt19937_64& rng, FaultKind kind) {
  switch (kind) {
    case FaultKind::HeaterWorn: return plant::kWornHeaterLoss;
    case FaultKind::SensorOffset:
      return static_cast<double>(1 + draw(rng, 100)) * (draw(rng, 2) == 0 ? 0.1 : -0.1);
    case FaultKind::ValveSlow: return static_cast<double>(1 + draw(rng, 20));
    case FaultKind::MfcBlocked: return static_cast<double>(1 + draw(rng, 10)) / 10.0;
    case FaultKind::Leak: return 100.0 * static_cast<double>(1 + draw(rng, 10));
    default: return 0.0;
  }
}

// Every fact too high or too low by the same share, in a random pattern.
common::ChamberFacts offBy(common::ChamberFacts facts, double share, std::uint64_t seed) {
  std::mt19937_64 rng(seed);
  const auto factor = [&] { return draw(rng, 2) == 0 ? 1.0 + share : 1.0 - share; };
  facts.heaterPowerW *= factor();
  facts.heatCapacityJPerK *= factor();
  facts.heatResistanceKPerW *= factor();
  facts.volumeL *= factor();
  const double pumping = factor();
  for (auto& p : facts.pumping) p.litersPerS *= pumping;
  return facts;
}

bool send(app::ModuleApp& app, std::string_view module, std::string_view command) {
  ipc::Frame frame{.type = ipc::MessageType::Command, .seq = 1, .payload = {}};
  for (const std::string_view text : {module, command}) {
    frame.payload.push_back(static_cast<std::uint8_t>(text.size()));
    frame.payload.insert(frame.payload.end(), text.begin(), text.end());
  }
  return app.handle(frame).at(10) != 0;
}

// One wafer after the other. The Module refuses a step until the one before is done, so the next
// one is just tried again.
class WaferLoop {
public:
  void tick(app::ModuleApp& app, std::int64_t nowMs) {
    if (nowMs % 100 != 0) return;
    const std::string lock = wafer_ % 2 == 0 ? "LLA" : "LLB";
    const std::string slot = std::format("LP{}", 1 + wafer_ % 25);
    const std::array<std::string, 7> steps{
        "MOVE " + slot + " " + lock, "PUMP " + lock, "MOVE " + lock + " PM1",    "RUN",
        "MOVE PM1 " + lock,          "VENT " + lock, "MOVE " + lock + " " + slot};
    const std::string& step = steps.at(step_);
    if (step == "RUN" && nowMs < kWarmMs) return;
    if (!send(app, step == "RUN" ? "PM1" : "TMC", step)) return;
    if (++step_ == steps.size()) {
      step_ = 0;
      ++wafer_;
    }
  }
  [[nodiscard]] int wafers() const { return wafer_; }

private:
  std::size_t step_ = 0;
  int wafer_ = 0;
};

Result simulate(const Setup& setup, const std::optional<Kind>& kind, std::uint64_t seed) {
  Result result;
  result.seed = seed;
  plant::FaultInjector faults;
  std::int64_t endMs = kLastFaultMs + kWatchMs;
  if (kind) {
    std::mt19937_64 rng(seed);
    const plant::FaultRequest request{
        .kind = kind->target.kind,
        .module = kind->module,
        .part = kind->target.part,
        .startNs = (kFirstFaultMs + draw(rng, kLastFaultMs - kFirstFaultMs)) * kNsPerMs,
        .strength = drawStrength(rng, kind->target.kind)};
    if (faults.inject(request, 0) != plant::FaultError::None) {
      throw std::runtime_error("the fault was refused");
    }
    result.fault = plc::causeName(faults.labels()[0]);
    result.strength = request.strength;
    result.faultMs = *request.startNs / kNsPerMs;
    endMs = result.faultMs + kWatchMs;
  }
  const std::vector<plant::FaultLabel> labels = faults.labels();
  const auto app =
      std::make_unique<app::ModuleApp>(setup.map, plc::loadInterlocks(setup.interlocks),
                                       plant::VirtualPlant(setup.params, seed, std::move(faults)));
  if (!app->loadRecipe(setup.recipe, setup.fdc)) throw std::runtime_error("cannot load the recipe");

  WaferLoop loop;
  std::optional<common::BlackBoxDump> dump;
  for (std::int64_t ms = kTickMs; ms <= endMs && !dump; ms += kTickMs) {
    app->tick();
    loop.tick(*app, ms);
    dump = app->takeDump({});
  }
  if (!kind && loop.wafers() < 2) throw std::runtime_error("the healthy run is stuck");
  if (!dump) return result;

  const auto before = std::chrono::steady_clock::now();
  const common::CauseReport report = common::explain(*dump, setup.facts);
  const std::string files = common::toText(report) + common::toJson(report);
  result.reportMs =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
  if (files.empty()) throw std::runtime_error("empty report");

  result.alarm = report.alarm;
  result.alarmMs = report.alarmMs;
  result.grade = plc::grade(report, labels);
  for (std::size_t i = 0; i < kOff.size(); ++i) {
    result.gradeOff.at(i) =
        plc::grade(common::explain(*dump, offBy(setup.facts, kOff.at(i), seed)), labels);
  }
  for (const common::Suspect& s : report.suspects) {
    if (s.rank == 1) result.first += (result.first.empty() ? "" : " + ") + s.cause;
    if (s.cause == result.fault && result.signalMs < 0) result.signalMs = s.ms;
  }
  return result;
}

double percent(std::size_t part, std::size_t all) {
  return all == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(all);
}

// Nearest rank.
double percentile(std::vector<double> values, double share) {
  if (values.empty()) return std::nan("");
  std::ranges::sort(values);
  const auto rank = static_cast<std::size_t>(std::ceil(share * static_cast<double>(values.size())));
  return values[std::max<std::size_t>(rank, 1) - 1];
}

std::string spread(const std::vector<double>& v, int digits) {
  if (v.empty()) return "- | - | - | -";
  return std::format("{:.{}f} | {:.{}f} | {:.{}f} | {:.{}f}", percentile(v, 0.5), digits,
                     percentile(v, 0.95), digits, percentile(v, 0.99), digits, percentile(v, 1.0),
                     digits);
}

// "The first alarm is the cause", with the best table anybody could write: for every alarm the
// fault that raised it most often in these very runs. So it is the most this method can reach.
std::map<std::string, std::string> bestTable(const std::vector<Result>& results) {
  std::map<std::string, std::map<std::string, int>> seen;
  for (const Result& r : results) {
    if (!r.fault.empty() && !r.alarm.empty() && r.alarmMs >= r.faultMs) ++seen[r.alarm][r.fault];
  }
  std::map<std::string, std::string> table;
  for (const auto& [alarm, faults] : seen) {
    table[alarm] =
        std::ranges::max_element(faults, {}, [](const auto& entry) { return entry.second; })->first;
  }
  return table;
}

void print(const std::vector<Result>& results, const std::vector<std::string>& names) {
  const std::map<std::string, std::string> table = bestTable(results);
  struct Count {
    std::size_t runs = 0, alarms = 0, first = 0, tied = 0, top3 = 0, wrong = 0, unknown = 0,
                baseline = 0;
  };
  const auto count = [&](std::string_view name) {
    Count c;
    for (const Result& r : results) {
      if (r.fault.empty() || (!name.empty() && r.fault != name)) continue;
      ++c.runs;
      if (r.alarm.empty()) continue;
      ++c.alarms;
      switch (r.grade) {
        case Grade::First: ++c.first; break;
        case Grade::Tied: ++c.tied; break;
        case Grade::Top3: ++c.top3; break;
        case Grade::Wrong: ++c.wrong; break;
        case Grade::Unknown: ++c.unknown; break;
      }
      const auto guess = table.find(r.alarm);
      if (guess != table.end() && guess->second == r.fault) ++c.baseline;
    }
    return c;
  };
  const auto row = [&](const std::string& title, const Count& c) {
    std::cout << std::format("| {} | {} | {} | {} | {} | {} | {} | {} | {} |\n", title, c.runs,
                             c.alarms, c.first, c.tied, c.top3, c.wrong, c.unknown, c.baseline);
  };
  std::cout << "| fault | runs | alarms | first | tied | top3 | wrong | unknown | alarm table |\n"
               "| --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
  for (const std::string& name : names) row(name, count(name));
  const Count all = count("");
  row("all", all);
  std::cout << std::format(
      "\nfirst {:.1f} %, first or tied {:.1f} %, top 3 {:.1f} %, wrong {:.1f} %, unknown {:.1f} %, "
      "alarm table {:.1f} % of {} alarms\n",
      percent(all.first, all.alarms), percent(all.first + all.tied, all.alarms),
      percent(all.first + all.tied + all.top3, all.alarms), percent(all.wrong, all.alarms),
      percent(all.unknown, all.alarms), percent(all.baseline, all.alarms), all.alarms);

  std::cout << "\n| facts off by | first or tied | top3 | wrong | unknown |\n"
               "| --- | --- | --- | --- | --- |\n";
  for (std::size_t i = 0; i < kOff.size(); ++i) {
    const auto share = [&](auto matches) {
      return percent(static_cast<std::size_t>(std::ranges::count_if(
                         results,
                         [&](const Result& r) {
                           return !r.fault.empty() && !r.alarm.empty() && matches(r.gradeOff.at(i));
                         })),
                     all.alarms);
    };
    std::cout << std::format("| {:.0f} % | {:.1f} % | {:.1f} % | {:.1f} % | {:.1f} % |\n",
                             100.0 * kOff.at(i),
                             share([](Grade g) { return g == Grade::First || g == Grade::Tied; }),
                             share([](Grade g) { return g == Grade::Top3; }),
                             share([](Grade g) { return g == Grade::Wrong; }),
                             share([](Grade g) { return g == Grade::Unknown; }));
  }

  std::cout << "\nalarm table:";
  for (const auto& [alarm, fault] : table) std::cout << std::format(" {} = {};", alarm, fault);

  std::cout
      << "\n\n| s after the fault | P50 | P95 | P99 | max |\n| --- | --- | --- | --- | --- |\n";
  std::vector<double> toSignal;
  std::vector<double> toAlarm;
  std::vector<double> report;
  for (const Result& r : results) {
    if (r.alarm.empty()) continue;
    report.push_back(r.reportMs);
    if (r.fault.empty() || r.alarmMs < r.faultMs) continue;
    toAlarm.push_back(static_cast<double>(r.alarmMs - r.faultMs) / 1000.0);
    if (r.signalMs >= 0) toSignal.push_back(static_cast<double>(r.signalMs - r.faultMs) / 1000.0);
  }
  std::cout << "| signal | " << spread(toSignal, 3) << " |\n| alarm | " << spread(toAlarm, 3)
            << " |\n| report, ms of this computer | " << spread(report, 1) << " |\n";

  std::cout << "\nwrong, tied or unknown:\n";
  std::map<std::string, int> misses;
  for (const Result& r : results) {
    if (r.fault.empty() || r.alarm.empty() || r.grade == Grade::First) continue;
    ++misses[std::format("{} with {}: {} ({})", r.fault, r.alarm,
                         r.first.empty() ? "unknown" : r.first, toString(r.grade))];
  }
  for (const auto& [text, times] : misses) std::cout << std::format("- {} x {}\n", times, text);
  const auto healthy =
      std::ranges::count_if(results, [](const Result& r) { return r.fault.empty(); });
  const auto falseAlarms = std::ranges::count_if(
      results, [](const Result& r) { return r.fault.empty() && !r.alarm.empty(); });
  std::cout << std::format("\nhealthy runs: {}, with an alarm: {}\n", healthy, falseAlarms);
}

int run(std::span<const char* const> args) {
  if (args.size() != 8) {
    std::cerr << "usage: aldex_cause_bench IO_MAP INTERLOCKS PM_YAML ROBOT_YAML TIMING_PROFILE "
                 "RUNS FIRST_SEED CSV\n";
    return 1;
  }
  std::ifstream csv(args[0]);
  const common::IoMapResult io = common::loadIoMap(csv);
  if (!io.ok()) throw std::runtime_error("cannot use the IO map");
  Setup setup{
      .map = io.map,
      .interlocks = args[1],
      .params = plant::loadPlantParams(args[2], args[4]),
      .recipe = pmc::convertRecipe(pmc::loadProcessRecipe(args[4], "fast_simulation")).recipe,
      .fdc = pmc::loadFdcParams(args[4], "fast_simulation", "PM1"),
      .facts = {}};
  setup.params.transfer = plant::loadTransferParams(args[3]);
  setup.facts = plc::chamberFacts(setup.params);
  const int runs = std::stoi(args[5]);
  const std::uint64_t firstSeed = std::stoull(args[6]);

  std::vector<std::optional<Kind>> kinds{std::nullopt};  // healthy
  for (const plant::FaultTarget& target : plant::VirtualPlant::kVisibleFaults) {
    kinds.emplace_back(Kind{.target = target});
  }
  for (const plant::Module robot : {plant::Module::Efem, plant::Module::Vtm}) {
    kinds.emplace_back(Kind{.target = {.kind = FaultKind::RobotTimeout}, .module = robot});
  }
  std::vector<Result> results(kinds.size() * static_cast<std::size_t>(runs));
  std::atomic<std::size_t> next{0};
  std::atomic<bool> failed{false};
  {
    std::vector<std::jthread> workers;
    for (unsigned i = 0; i < std::max(1U, std::thread::hardware_concurrency()); ++i) {
      workers.emplace_back([&] {
        for (std::size_t job = next++; job < results.size() && !failed; job = next++) {
          try {
            // Every kind gets seeds of its own, or all faults would come at the same times.
            results[job] = simulate(setup, kinds[job % kinds.size()], firstSeed + job);
          } catch (const std::exception& e) {
            failed = true;
            std::cerr << std::format("seed {}: {}\n", firstSeed + job, e.what());
          }
        }
      });
    }
  }
  if (failed) return 1;

  std::vector<std::string> names;
  for (std::size_t i = 1; i < kinds.size(); ++i) names.push_back(results[i].fault);
  print(results, names);
  std::ofstream out(args[7]);
  out << "fault,strength,seed,fault_ms,alarm,alarm_ms,signal_ms,grade,first\n";
  for (const Result& r : results) {
    out << std::format("{},{:.1f},{},{},{},{},{},{},{}\n", r.fault, r.strength, r.seed, r.faultMs,
                       r.alarm, r.alarmMs, r.signalMs,
                       r.alarm.empty() ? std::string_view("NO_ALARM") : toString(r.grade), r.first);
  }
  out.close();
  if (!out) throw std::runtime_error(std::string("cannot write ") + args[7]);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(std::span<const char* const>(argv, static_cast<std::size_t>(argc)).subspan(1));
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
