#pragma once
// Which faults a run gets (PLT-06 [2], [4]): written in a scenario file, given on the command line,
// or drawn from the seed.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "aldex/plant/FaultInjector.hpp"

namespace aldex::plant {

// PLT-06 [4]: 0 to 3 faults. Each starts within the window and stays until the run ends.
struct RandomFaults {
  std::int64_t windowMs = 0;
};

struct FaultScenario {
  std::vector<FaultRequest> faults;
  std::optional<RandomFaults> random;
};

// A missing file, an unknown key or an unusable value throws std::runtime_error naming it.
[[nodiscard]] FaultScenario loadFaultScenario(const std::filesystem::path& file);

// One fault in the same form as in the file: {kind: SENSOR_OPEN, module: PM1, start_ms: 5000}.
[[nodiscard]] FaultRequest parseFault(const std::string& yaml);

// All faults of the run, known before it starts. The same scenario and seed give the same faults
// with every compiler. Throws std::runtime_error if the injector refuses a written fault or the
// plant cannot show it. heaterDeadTimeMs comes from the plant parameters: the output
// reaches the heater that much later, and a heater fault shows only while there is power to lose.
[[nodiscard]] FaultInjector makeFaults(const FaultScenario& scenario, std::uint64_t seed,
                                       int heaterDeadTimeMs);

}  // namespace aldex::plant
