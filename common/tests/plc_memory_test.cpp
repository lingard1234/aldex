#include "aldex/common/PlcMemory.hpp"

#include <gtest/gtest.h>

#include <limits>
#include <memory>

using namespace aldex::common;

namespace {
IoTag makeTag(IoArea area, int addr, IoType type, double scale = 1.0) {
  IoTag tag;
  tag.area = area;
  tag.addr = addr;
  tag.type = type;
  tag.scale = scale;
  return tag;
}
}  // namespace

TEST(PlcMemory, TagsComeBackInEngineeringUnits) {
  const auto memory = std::make_unique<PlcMemory>();
  const IoTag temp = makeTag(IoArea::D, 10, IoType::Int16, 0.1);
  const IoTag pressure = makeTag(IoArea::D, 20, IoType::Real32);
  const IoTag gate = makeTag(IoArea::X, 30, IoType::Bit);
  EXPECT_TRUE(storeTag(*memory, temp, -12.3));
  EXPECT_TRUE(storeTag(*memory, pressure, 1.0));
  EXPECT_TRUE(storeTag(*memory, gate, 1.0));
  EXPECT_NEAR(loadTag(*memory, temp), -12.3, 1e-9);
  EXPECT_DOUBLE_EQ(loadTag(*memory, pressure), 1.0);
  EXPECT_DOUBLE_EQ(loadTag(*memory, gate), 1.0);
  // 1.0f is 0x3F800000: low word first.
  EXPECT_EQ(memory->words()[20], 0x0000);
  EXPECT_EQ(memory->words()[21], 0x3F80);
}

TEST(PlcMemory, ValueThatDoesNotFitLeavesMemoryUnchanged) {
  const auto memory = std::make_unique<PlcMemory>();
  const IoTag temp = makeTag(IoArea::D, 10, IoType::Int16, 0.1);
  const IoTag pressure = makeTag(IoArea::D, 20, IoType::Real32);
  ASSERT_TRUE(storeTag(*memory, temp, 300.0));
  EXPECT_FALSE(storeTag(*memory, temp, 5000.0));
  EXPECT_FALSE(storeTag(*memory, pressure, std::numeric_limits<double>::infinity()));
  EXPECT_DOUBLE_EQ(loadTag(*memory, temp), 300.0);
}
