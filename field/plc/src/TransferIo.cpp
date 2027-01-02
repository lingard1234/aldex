#include "aldex/plc/TransferIo.hpp"

#include <cstddef>
#include <string>

namespace aldex::plc {
namespace {

constexpr std::array<Output, 2> kDoors{Output::LlaDoor, Output::LlbDoor};
constexpr std::array<Output, 2> kGates{Output::LlaGate, Output::LlbGate};
constexpr std::array<Analog, 2> kPressures{Analog::LlaTorr, Analog::LlbTorr};
constexpr std::size_t kSlotsPerWord = 13;  // 25 slots in two INT16 registers, sign bit unused

double bit(bool on) { return on ? 1.0 : 0.0; }

}  // namespace

TransferIo::TransferIo(const common::IoMap& map)
    : slotMap_{&map.at("LP.SlotMap.1"), &map.at("LP.SlotMap.2")},
      pm1Wafer_(&map.at("PM1.Wafer.Present")) {
  const auto robot = [&](const std::string& name) -> RobotTags {
    return {.target = {&map.at(name + ".R.Target"), &map.at(name + ".Theta.Target"),
                       &map.at(name + ".Z.Target")},
            .position = {&map.at(name + ".R.Position"), &map.at(name + ".Theta.Position"),
                         &map.at(name + ".Z.Position")},
            .wafer = &map.at(name + ".Wafer.Present"),
            .timeout = &map.at(name + ".Motion.Timeout")};
  };
  const auto loadLock = [&](const std::string& name) -> LoadLockTags {
    return {.pressure = &map.at(name + ".Pressure"),
            .doorClosed = &map.at(name + ".Door.Closed"),
            .gateClosed = &map.at(name + ".Gate.Closed"),
            .wafer = &map.at(name + ".Wafer.Present"),
            .doorOpen = &map.at(name + ".Door.Open"),
            .gateOpen = &map.at(name + ".Gate.Open"),
            .rough = &map.at(name + ".Valve.Rough.Open"),
            .softPump = &map.at(name + ".Valve.SoftPump.Open"),
            .vent = &map.at(name + ".Valve.Vent.Open")};
  };
  robots_ = {robot("ATM"), robot("VTM")};
  loadLocks_ = {loadLock("LLA"), loadLock("LLB")};
}

void TransferIo::read(const plant::TransferOutputs& in, common::PlcMemory& memory,
                      InterlockInputs& interlocks) const {
  for (std::size_t i = 0; i < robots_.size(); ++i) {
    const RobotTags& tags = robots_.at(i);
    const plant::RobotOutputs& robot = in.robots.at(i);
    for (std::size_t a = 0; a < plant::kAxes; ++a) {
      (void)common::storeTag(memory, *tags.position.at(a), robot.position.at(a));
    }
    (void)common::storeTag(memory, *tags.wafer, bit(robot.wafer));
    (void)common::storeTag(memory, *tags.timeout, bit(robot.motionTimeout));
  }
  for (std::size_t i = 0; i < loadLocks_.size(); ++i) {
    const LoadLockTags& tags = loadLocks_.at(i);
    const plant::LoadLockOutputs& lock = in.loadLocks.at(i);
    interlocks.closed[at(kDoors.at(i))] = lock.doorClosed;
    interlocks.closed[at(kGates.at(i))] = lock.gateClosed;
    interlocks.analog[at(kPressures.at(i))] = lock.torr;
    (void)common::storeTag(memory, *tags.pressure, lock.torr);
    (void)common::storeTag(memory, *tags.doorClosed, bit(lock.doorClosed));
    (void)common::storeTag(memory, *tags.gateClosed, bit(lock.gateClosed));
    (void)common::storeTag(memory, *tags.wafer, bit(lock.wafer));
  }
  std::array<unsigned, 2> words{};
  for (std::size_t slot = 0; slot < plant::kSlots; ++slot) {
    if (in.slots.at(slot)) words.at(slot / kSlotsPerWord) |= 1U << (slot % kSlotsPerWord);
  }
  (void)common::storeTag(memory, *slotMap_[0], words[0]);
  (void)common::storeTag(memory, *slotMap_[1], words[1]);
  (void)common::storeTag(memory, *pm1Wafer_, bit(in.pm1Wafer));
}

void TransferIo::request(const common::PlcMemory& memory, OutputBits& requested) const {
  for (std::size_t i = 0; i < loadLocks_.size(); ++i) {
    requested[at(kDoors.at(i))] = common::loadTag(memory, *loadLocks_.at(i).doorOpen) != 0.0;
    requested[at(kGates.at(i))] = common::loadTag(memory, *loadLocks_.at(i).gateOpen) != 0.0;
  }
}

plant::TransferInputs TransferIo::outputs(const common::PlcMemory& memory,
                                          const OutputBits& on) const {
  plant::TransferInputs out;
  for (std::size_t i = 0; i < robots_.size(); ++i) {
    for (std::size_t a = 0; a < plant::kAxes; ++a) {
      out.target.at(i).at(a) = common::loadTag(memory, *robots_.at(i).target.at(a));
    }
  }
  for (std::size_t i = 0; i < loadLocks_.size(); ++i) {
    const LoadLockTags& tags = loadLocks_.at(i);
    out.loadLocks.at(i) = {.doorOpen = on[at(kDoors.at(i))],
                           .gateOpen = on[at(kGates.at(i))],
                           .softPumpOpen = common::loadTag(memory, *tags.softPump) != 0.0,
                           .roughOpen = common::loadTag(memory, *tags.rough) != 0.0,
                           .ventOpen = common::loadTag(memory, *tags.vent) != 0.0};
  }
  return out;
}

}  // namespace aldex::plc
