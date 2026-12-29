#pragma once
// Top level of one process module (spec 7): takes commands, runs the tick, publishes the state.

#include <string>

#include "aldex/pmc/PMStateMachine.hpp"
#include "aldex/pmc/TagService.hpp"

namespace aldex::pmc {

struct PmSnapshot {
  std::string module;
  PMState state = PMState::Idle;
  double heaterC = 0.0;
  double chamberTorr = 0.0;
};

class PMCController {
public:
  // module is the tag prefix, e.g. "PM1". tags must outlive the controller.
  // Throws std::invalid_argument if the IO map cannot hold the heater setpoint.
  PMCController(std::string module, TagService& tags);

  CmdResult handle(Cmd c) { return machine_.onCommand(c, ctx_); }
  // Every 10 ms, after TagService::poll().
  void tick(int dtMs);
  [[nodiscard]] PmSnapshot snapshot() const;

private:
  std::string module_;
  TagService& tags_;
  std::string heaterPv_;
  std::string heaterSv_;
  std::string pressure_;
  std::string gateClosed_;
  PMStateMachine machine_;
  Context ctx_;
};

}  // namespace aldex::pmc
