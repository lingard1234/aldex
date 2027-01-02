using Aldex.Ctc.Module;
using Aldex.Ctc.Scheduling;

namespace Aldex.Ctc.Tests;

/// <summary>
/// The Module process as the CTC sees it: text commands, sensors, and refusals of what is impossible. Simulated
/// time. The real one is in module/app, its commands are in docs/protocols.md.
/// </summary>
internal sealed class FakeModule
{
    private const double MoveTime = 12;
    private const double PumpTime = 14;
    private const double StateTime = 10; // each of HEAT, STAB, ALD, POST, PUMP

    private static readonly string[] Process = ["HEAT", "STAB", "ALD", "POST", "PUMP", "DONE"];

    private readonly Dictionary<string, bool> _wafers = new() { ["LLA"] = false, ["LLB"] = false, ["PM1"] = false };
    private readonly Dictionary<string, Robot?> _robots = new() { ["ATM"] = null, ["VTM"] = null };
    private readonly Dictionary<string, (string State, double Until)> _locks = new() { ["LLA"] = ("ATM", 0), ["LLB"] = ("ATM", 0) };
    private double _now;
    private double _stateUntil;

    public FakeModule()
    {
        for (var slot = 1; slot <= 25; slot++) _wafers[$"LP{slot}"] = true;
    }

    public string Pm { get; set; } = "IDLE";
    public double HeaterC { get; set; } = 300;
    public WaferResult Result { get; private set; }
    public List<string> Accepted { get; } = [];
    public List<string> Refused { get; } = [];

    /// <summary>The next motion of this robot, or the next switch of this load lock, ends in HOLD.</summary>
    public string? FailNext { get; set; }

    public EquipmentStatus Status => new(
        new ModuleState("PM1", Pm, HeaterC, 0.02, _wafers["PM1"], Result, Result == WaferResult.Partial ? 12 : 0),
        new TransferState(RobotUnit("ATM"), RobotUnit("VTM"), LockUnit("LLA"), LockUnit("LLB"),
            (uint)Enumerable.Range(1, 25).Where(s => _wafers[$"LP{s}"]).Sum(s => 1L << (s - 1))));

    public void Put(string station, bool wafer) => _wafers[station] = wafer;

    public void Advance(double seconds)
    {
        _now += seconds;
        foreach (var (name, robot) in _robots.ToList())
        {
            if (robot is null || robot.Hold || _now < robot.Until) continue;
            if (FailNext == name)
            {
                (FailNext, _robots[name]) = (null, robot with { Hold = true });
                continue;
            }
            // The gate of a disabled chamber stays shut, and the robot waits in front of it.
            if (robot.To == "PM1" && Pm != "IDLE") continue;
            _wafers[robot.To] = true;
            _robots[name] = null;
        }
        foreach (var (name, (state, until)) in _locks.ToList())
        {
            if (state is not ("PUMPING" or "VENTING") || _now < until) continue;
            _locks[name] = (FailNext == name ? "HOLD" : state == "PUMPING" ? "VACUUM" : "ATM", 0);
            if (FailNext == name) FailNext = null;
        }
        if (Pm == "DONE" && !_wafers["PM1"]) Pm = "IDLE";
        var step = Array.IndexOf(Process, Pm);
        if (step is < 0 or 5 || _now < _stateUntil) return;
        Enter(Process[step + 1]);
        if (Pm == "DONE" && Result == WaferResult.None) Result = WaferResult.Complete;
    }

    public CommandReply Send(ModuleCommand command)
    {
        var reason = command.Module == "PM1" ? SendPm(command.Text) : SendTmc(command.Text.Split(' '));
        (reason == "NONE" ? Accepted : Refused).Add(reason == "NONE" ? command.Text : $"{command.Text}: {reason}");
        return new CommandReply(reason == "NONE", reason);
    }

    private string SendPm(string command)
    {
        if (command == "RUN")
        {
            if (Pm != "IDLE") return "NOT_IDLE";
            if (!_wafers["PM1"]) return "NO_WAFER";
            if (_robots["VTM"] is { From: "PM1" } or { To: "PM1" }) return "GATE_OPEN";
            Result = WaferResult.None;
            Enter("HEAT");
            return "NONE";
        }
        if (Pm is not ("HEAT" or "STAB" or "ALD")) return "NOT_ABORTABLE";
        Result = Pm == "ALD" ? WaferResult.Partial : WaferResult.NotProcessed;
        Enter("POST");
        return "NONE";
    }

    private string SendTmc(string[] words)
    {
        if (words[0] != "MOVE")
        {
            var (state, _) = _locks[words[1]];
            if (state is "PUMPING" or "VENTING") return "BUSY";
            if (_robots.Values.Any(r => r is not null && (r.From == words[1] || r.To == words[1]))) return "STATION_BUSY";
            _locks[words[1]] = (words[0] == "PUMP" ? "PUMPING" : "VENTING", _now + PumpTime);
            return "NONE";
        }
        var (from, to) = (words[1], words[2]);
        var name = from == "PM1" || to == "PM1" ? "VTM" : "ATM";
        if (_robots[name] is { } robot) return robot.Hold ? "ROBOT_HOLD" : "BUSY";
        foreach (var station in new[] { from, to })
        {
            if (_locks.TryGetValue(station, out var l) && l.State != (name == "ATM" ? "ATM" : "VACUUM")) return "LL_NOT_READY";
        }
        if (!_wafers[from]) return "STATION_EMPTY";
        if (_wafers[to]) return "STATION_OCCUPIED";
        if (name == "VTM" && Pm is not ("IDLE" or "DONE")) return "NOT_IDLE";
        _wafers[from] = false; // on the arm from now on
        _robots[name] = new Robot(from, to, _now + MoveTime);
        return "NONE";
    }

    private void Enter(string state)
    {
        Pm = state;
        _stateUntil = _now + StateTime;
    }

    private TransferUnit RobotUnit(string name) => _robots[name] switch
    {
        null => new("IDLE", "NONE", false),
        { Hold: true } => new("HOLD", "Motion Timeout", true),
        _ => new("MOVING", "NONE", true),
    };

    private TransferUnit LockUnit(string name) =>
        new(_locks[name].State, _locks[name].State == "HOLD" ? "Pumpdown Timeout" : "NONE", _wafers[name]);

    private sealed record Robot(string From, string To, double Until, bool Hold = false);
}
