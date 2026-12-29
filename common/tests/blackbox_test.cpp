#include "aldex/common/BlackBox.hpp"

#include <gtest/gtest.h>

using aldex::common::BlackBox;

namespace {
struct Frame {
  int scan = 0;
  double chamberTorr = 0.0;
};
}  // namespace

TEST(BlackBox, KeepsFramesInOrderBeforeWrap) {
  BlackBox<Frame, 4> bb;
  for (int i = 0; i < 3; ++i) bb.push({i, 0.0});
  const auto s = bb.snapshot();
  ASSERT_EQ(s.size(), 3u);
  EXPECT_EQ(s.front().scan, 0);
  EXPECT_EQ(s.back().scan, 2);
}

TEST(BlackBox, OverwritesOldestAfterWrap) {
  BlackBox<Frame, 4> bb;
  for (int i = 0; i < 10; ++i) bb.push({i, 0.0});
  const auto s = bb.snapshot();
  ASSERT_EQ(s.size(), 4u);
  EXPECT_EQ(s[0].scan, 6);
  EXPECT_EQ(s[3].scan, 9);
}

TEST(BlackBox, SnapshotOfLastNFrames) {
  BlackBox<Frame, 8> bb;
  for (int i = 0; i < 20; ++i) bb.push({i, 0.0});
  const auto s = bb.snapshot(3);
  ASSERT_EQ(s.size(), 3u);
  EXPECT_EQ(s[0].scan, 17);
  EXPECT_EQ(s[2].scan, 19);
}
