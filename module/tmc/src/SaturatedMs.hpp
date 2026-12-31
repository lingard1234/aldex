#pragma once

#include <limits>

namespace aldex::tmc {

// A stuck robot or a vent that never ends can count for weeks; int milliseconds would overflow
// after 24 days.
constexpr int addSaturated(int a, int b) {
  return a > std::numeric_limits<int>::max() - b ? std::numeric_limits<int>::max() : a + b;
}

}  // namespace aldex::tmc
