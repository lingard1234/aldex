// PLT-03 behind the Soft PLC: registers, sensors and the hard interlocks of the load locks.
#include <gtest/gtest.h>

#include <fstream>
#include <memory>
#include <string_view>

#include "aldex/common/IoMap.hpp"
#include "aldex/common/PlcMemory.hpp"
#include "aldex/plant/VirtualPlant.hpp"
#include "aldex/plc/Interlocks.hpp"
#include "aldex/plc/SoftPlc.hpp"

using namespace aldex;

namespace {

class TransferIoTest : public ::testing::Test {
protected:
  void SetUp() override {
    std::ifstream csv(ALDEX_IO_MAP_CSV);
    io_ = common::loadIoMap(csv);
    ASSERT_TRUE(io_.ok()) << io_.errors.front();
    plc_ = std::make_unique<plc::SoftPlc>(io_.map, plc::loadInterlocks(ALDEX_INTERLOCKS_YAML));
    plant::PlantParams params =
        plant::loadPlantParams(ALDEX_PM_PARAMS_YAML, ALDEX_TIMING_PROFILE_YAML);
    params.transfer = plant::loadTransferParams(ALDEX_ROBOT_PARAMS_YAML);
    plant_ = std::make_unique<plant::VirtualPlant>(params, 1);
  }
  void write(std::string_view tag, double value) {
    ASSERT_TRUE(common::storeTag(plc_->memory(), io_.map.at(tag), value));
  }
  double read(std::string_view tag) { return common::loadTag(plc_->memory(), io_.map.at(tag)); }
  void scans(int count) {
    for (int i = 0; i < count; ++i) {
      for (int step = 0; step < 10; ++step) plant_->step();
      plc_->scan(*plant_);
    }
  }

  common::IoMapResult io_;
  std::unique_ptr<plc::SoftPlc> plc_;
  std::unique_ptr<plant::VirtualPlant> plant_;
};

}  // namespace

TEST_F(TransferIoTest, TargetMovesTheRobotAndThePositionComesBack) {
  write("ATM.Theta.Target", 90.0);
  write("VTM.Z.Target", 20.0);
  scans(2500);
  EXPECT_NEAR(read("ATM.Theta.Position"), 90.0, 0.005);
  EXPECT_NEAR(read("VTM.Z.Position"), 20.0, 0.05);
  EXPECT_DOUBLE_EQ(read("VTM.Theta.Position"), 0.0);
  EXPECT_DOUBLE_EQ(read("ATM.Motion.Timeout"), 0.0);
}

TEST_F(TransferIoTest, SlotMapHasOneBitPerSlot) {
  scans(1);
  EXPECT_DOUBLE_EQ(read("LP.SlotMap.1"), 8191.0);  // 13 slots
  EXPECT_DOUBLE_EQ(read("LP.SlotMap.2"), 4095.0);  // 12 slots
}

// PLC-IL-02 and 03 on real sensors. The PC writes straight into the registers here.
TEST_F(TransferIoTest, LoadLockGateOpensOnlyInVacuum) {
  write("LLA.Gate.Open", 1.0);
  scans(3);
  EXPECT_DOUBLE_EQ(read("LLA.Gate.Closed"), 1.0);
  EXPECT_DOUBLE_EQ(read("PLC.Interlock.LastId"), 3.0);
  write("LLA.Valve.Rough.Open", 1.0);
  scans(14'000);
  EXPECT_LT(read("LLA.Pressure"), 0.1);
  EXPECT_DOUBLE_EQ(read("LLA.Gate.Closed"), 0.0);
  write("LLA.Door.Open", 1.0);
  scans(3);
  EXPECT_DOUBLE_EQ(read("LLA.Door.Closed"), 1.0);
  EXPECT_DOUBLE_EQ(read("PLC.Interlock.LastId"), 2.0);
}

// PLC-IL-09
TEST_F(TransferIoTest, OnlyOneGateToTheTransferModuleOpens) {
  write("PM1.Gate.Open", 1.0);
  write("LLA.Valve.Rough.Open", 1.0);
  scans(14'000);
  ASSERT_DOUBLE_EQ(read("PM1.Gate.Closed"), 0.0);
  write("LLA.Gate.Open", 1.0);
  scans(3);
  EXPECT_DOUBLE_EQ(read("LLA.Gate.Closed"), 1.0);
  EXPECT_DOUBLE_EQ(read("PLC.Interlock.LastId"), 9.0);
}
