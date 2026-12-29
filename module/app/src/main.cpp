// Module process. Usage: aldex_module [io_map.csv] [command port] [state port]
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "aldex/app/ModuleApp.hpp"
#include "aldex/ipc/FrameServer.hpp"

namespace {

constexpr int kTicksPerState = 10;  // state every 100 ms

std::uint16_t parsePort(const std::string& text) {
  const int port = std::stoi(text);
  if (port < 0 || port > 65'535) throw std::out_of_range("port " + text);
  return static_cast<std::uint16_t>(port);
}

int run(int argc, char** argv) {
  const std::string path = argc > 1 ? argv[1] : "common/io_map.csv";
  std::ifstream csv(path);
  if (!csv) throw std::runtime_error("cannot open " + path);
  const aldex::common::IoMapResult io = aldex::common::loadIoMap(csv);
  for (const std::string& error : io.errors) std::cerr << path << ": " << error << '\n';
  if (!io.ok()) return 1;

  const auto app = std::make_unique<aldex::app::ModuleApp>(io.map);  // too big for the stack
  aldex::ipc::FrameServer commands(argc > 2 ? parsePort(argv[2]) : 7101);
  aldex::ipc::FrameServer states(argc > 3 ? parsePort(argv[3]) : 7102);
  std::cout << "Module: commands on " << commands.port() << ", state on " << states.port() << '\n'
            << std::flush;

  // The wall clock only paces the loop. All logic counts ticks.
  auto next = std::chrono::steady_clock::now();
  for (std::uint32_t tick = 0;; ++tick) {
    app->tick();
    commands.service([&](const aldex::ipc::Frame& frame) { return app->handle(frame); });
    states.service([](const aldex::ipc::Frame&) { return aldex::ipc::Bytes{}; });
    if (tick % kTicksPerState == 0) {
      states.send(aldex::ipc::encode(tick / kTicksPerState, app->state()));
    }
    next += std::chrono::milliseconds(aldex::app::ModuleApp::kTickMs);
    std::this_thread::sleep_until(next);
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& e) {
    std::cerr << "Module: " << e.what() << '\n';
    return 1;
  }
}
