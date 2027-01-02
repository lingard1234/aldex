#pragma once
// Top level of the TMC: takes transfer commands, runs both robots and both load locks by tag name,
// and keeps the order gate open, robot, gate shut.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "aldex/pmc/TagService.hpp"
#include "aldex/tmc/LoadLock.hpp"
#include "aldex/tmc/WaferRobot.hpp"

namespace aldex::tmc {

inline constexpr std::size_t kAxes = 3;  // R, theta, Z
inline constexpr int kLoadPortSlots = 25;

struct TaughtPosition {
  double thetaDeg = 0.0;
  double extendMm = 0.0;
  double lowZMm = 0.0;  // the blade is under the wafer
  double liftMm = 0.0;
};

// Taught positions (an input of TMC-02) and when an axis has arrived (TMC-01 [4]).
struct Teaching {
  std::array<TaughtPosition, 3> atm{};  // LP slot 1, LLA, LLB
  std::array<TaughtPosition, 3> vtm{};  // LLA, LLB, PM1
  double slotPitchMm = 0.0;
  std::array<double, kAxes> tolerance{};
  int settleMs = 50;
};

struct TmcReply {
  bool accepted = false;
  std::string_view reason = "NONE";
};

enum class TmcEventKind : std::uint8_t { None, Moved, Pumped, Vented, Alarm };

struct TmcEvent {
  TmcEventKind kind = TmcEventKind::None;
  std::string_view unit{};   // ATM, VTM, LLA, LLB
  std::string_view alarm{};  // for Alarm
  int elapsedMs = 0;         // otherwise
};

// What the CTC needs to follow the wafers.
struct TmcStatus {
  struct Unit {
    std::string_view state;
    std::string_view alarm = kNoAlarm;  // why it is in HOLD
    bool wafer = false;
    static constexpr std::string_view kNoAlarm = "NONE";
  };
  Unit atm;  // robots: IDLE, MOVING, HOLD
  Unit vtm;
  Unit lla;  // load locks: LoadLockState
  Unit llb;
  std::uint32_t loadPort = 0;  // bit 0 is slot 1
};

class TmcController {
public:
  // tags must outlive the controller.
  TmcController(pmc::TagService& tags, const Teaching& teaching);

  // "MOVE <from> <to>", "PUMP <load lock>" or "VENT <load lock>". Stations: LP1 to LP25, LLA, LLB,
  // PM1. chamberGate: what PM1 answers to GATE_REQ now, "NONE" if it agrees.
  [[nodiscard]] TmcReply handle(std::string_view command, std::string_view chamberGate);

  // A wafer is on its way to or from PM1, from the command until the gate is shut. The gate may
  // open at any moment, so PM1 must not start anything.
  [[nodiscard]] bool usesChamber() const noexcept;

  // At most one event per robot and load lock in one tick.
  using Events = std::array<TmcEvent, 4>;
  // Every 10 ms, after TagService::poll().
  [[nodiscard]] Events tick(int dtMs, bool chamberGateAllowed);

  [[nodiscard]] TmcStatus status() const;

private:
  enum class Phase : std::uint8_t {
    Idle,
    OpenFrom,
    Pick,
    CloseFrom,
    OpenTo,
    Place,
    CloseTo,
    Hold,  // stopped by an alarm: gate and arm stay as they are
  };
  struct Arm {
    std::string_view name;
    WaferRobot robot;
    Phase phase = Phase::Idle;
    Station from;
    Station to;
    int elapsedMs = 0;
    int inPositionMs = 0;
    std::string_view alarm = TmcStatus::Unit::kNoAlarm;
    std::array<double, kAxes> target{};
    std::array<std::string, kAxes> positionTags;
    std::array<std::string, kAxes> targetTags;
    std::string waferTag;
    std::string timeoutTag;
  };
  struct Lock {
    std::string_view name;
    LoadLock logic;
    bool doorOpen = false;  // commands
    bool gateOpen = false;
    std::string_view alarm = TmcStatus::Unit::kNoAlarm;
    std::string pressureTag;
    std::string doorClosedTag;
    std::string gateClosedTag;
    std::string waferTag;
    std::string doorOpenTag;
    std::string gateOpenTag;
    std::string roughTag;
    std::string softPumpTag;
    std::string ventTag;
  };

  [[nodiscard]] TmcReply move(Station from, Station to, std::string_view chamberGate);
  [[nodiscard]] TmcReply switchLock(std::size_t lock, bool pump);
  [[nodiscard]] bool inUse(Station station) const noexcept;
  [[nodiscard]] bool hasWafer(Station station) const;
  [[nodiscard]] bool isGateOpen(const Arm& arm, Station station) const;
  // False while the station does not allow it yet.
  bool setGate(const Arm& arm, Station station, bool open, bool chamberGateAllowed);
  [[nodiscard]] LoadLockInputs lockInputs(const Lock& lock) const;

  TmcEvent tickArm(Arm& arm, int dtMs, bool chamberGateAllowed);
  TmcEvent tickTransfer(Arm& arm, int dtMs);
  TmcEvent tickLock(Lock& lock, int dtMs);
  TmcEvent hold(Arm& arm, RobotAlarm alarm);
  void aim(Arm& arm) noexcept;
  [[nodiscard]] const TaughtPosition& taught(const Arm& arm, Station station) const;
  void writeOutputs();

  pmc::TagService& tags_;
  Teaching teaching_;
  std::array<Arm, 2> arms_;  // ATM, VTM
  std::array<Lock, 2> locks_;
  bool chamberGateOpen_ = false;  // command
};

}  // namespace aldex::tmc
