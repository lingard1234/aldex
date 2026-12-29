#include "aldex/pmc/TagService.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <sstream>
#include <stdexcept>

#include "aldex/common/SimDriver.hpp"

using namespace aldex;

TEST(TagService, FailureKeepsTheLastValuesOfThePlc) {
  std::istringstream csv(
      "Tag,Area,Addr,Type,Scale,Dir,설명\nSV,D,10,INT16,0.1,W,\nPV,D,20,INT16,0.1,R,\n");
  const common::IoMapResult io = common::loadIoMap(csv);
  ASSERT_TRUE(io.ok());
  const auto plc = std::make_unique<common::PlcMemory>();
  common::SimDriver driver(*plc);
  const auto tags = std::make_unique<pmc::TagService>(io.map, driver);
  ASSERT_EQ(driver.connect(), common::PlcStatus::Ok);

  plc->words()[20] = 250;
  EXPECT_TRUE(tags->write("SV", 300.0));
  EXPECT_EQ(plc->words()[10], 3000);
  ASSERT_EQ(tags->poll(), common::PlcStatus::Ok);
  EXPECT_DOUBLE_EQ(tags->value("PV"), 25.0);

  EXPECT_FALSE(tags->write("SV", 5000.0));  // does not fit INT16
  driver.setReachable(false);
  plc->words()[20] = 999;
  EXPECT_FALSE(tags->write("SV", 100.0));
  EXPECT_EQ(tags->poll(), common::PlcStatus::NotConnected);
  EXPECT_DOUBLE_EQ(tags->value("SV"), 300.0);
  EXPECT_DOUBLE_EQ(tags->value("PV"), 25.0);
  EXPECT_THROW((void)tags->value("Typo"), std::invalid_argument);
}
