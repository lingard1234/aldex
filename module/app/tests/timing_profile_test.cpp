// config/timing-profile.yaml is the design basis for every period. These tests keep the code and
// the profile from drifting apart, and keep unverified numbers from looking like datasheet values.
#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <set>
#include <string>

#include "aldex/app/Config.hpp"
#include "aldex/app/ModuleApp.hpp"
#include "aldex/plc/HeaterControl.hpp"
#include "aldex/plc/PressureControl.hpp"
#include "aldex/plc/ScanStats.hpp"
#include "aldex/pmc/PMStateMachine.hpp"

namespace {

YAML::Node profile() { return YAML::LoadFile(ALDEX_TIMING_PROFILE_YAML); }

double periodMs(const char* name) { return profile()["cycles"][name]["ms"].as<double>(); }

}  // namespace

TEST(TimingProfile, PeriodsMatchTheCode) {
  using aldex::app::ModuleApp;
  // The loop counts in ModuleApp::tick() decide the simulated periods, so derive them from there.
  constexpr double kScanMs = static_cast<double>(ModuleApp::kTickMs) / ModuleApp::kScansPerTick;
  EXPECT_DOUBLE_EQ(periodMs("pmc_tick"), ModuleApp::kTickMs);
  EXPECT_DOUBLE_EQ(periodMs("plc_scan"), kScanMs);
  EXPECT_DOUBLE_EQ(periodMs("plant_step"), kScanMs / ModuleApp::kStepsPerScan);
  EXPECT_DOUBLE_EQ(periodMs("plc_scan"), aldex::plc::ScanStats::kPeriodNs / 1e6);
  EXPECT_DOUBLE_EQ(periodMs("pressure_loop"), kScanMs * aldex::plc::PressureControl::kPeriodScans);
  EXPECT_DOUBLE_EQ(periodMs("temperature_loop"), kScanMs * aldex::plc::HeaterControl::kPeriodScans);
  EXPECT_DOUBLE_EQ(periodMs("state_publish"),
                   aldex::app::loadConfig(ALDEX_CONFIG_YML).statePeriodMs);
  EXPECT_EQ(profile()["recipes"]["fast_simulation"]["cycles"].as<int>(),
            aldex::pmc::PmParams{}.aldCycles);
}

TEST(TimingProfile, EveryValueNamesItsSource) {
  const std::set<std::string> kSources{"DATASHEET", "REFERENCE", "DERIVED", "ASSUMPTION"};
  int entries = 0;
  for (const auto& section : profile()) {
    for (const auto& entry : section.second) {
      const auto name = entry.first.as<std::string>();
      ASSERT_TRUE(entry.second["source"]) << name;
      const auto source = entry.second["source"].as<std::string>();
      EXPECT_EQ(kSources.count(source), 1U) << name << ": " << source;
      const bool published = source == "DATASHEET" || source == "REFERENCE";
      // A missing or empty url gives "", so a published value cannot lose its address unnoticed.
      const auto url = entry.second["url"].as<std::string>("");
      const bool isWebAddress = url.starts_with("https://") || url.starts_with("http://");
      EXPECT_EQ(isWebAddress, published) << name << ": " << url;
      ++entries;
    }
  }
  EXPECT_GT(entries, 0);
}
