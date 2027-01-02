using System.Collections.Immutable;
using System.Globalization;
using System.Text.Json;
using Aldex.Ctc.Alarms;
using Aldex.Ctc.Jobs;
using Aldex.Ctc.Module;
using Aldex.Ctc.Scheduling;

namespace Aldex.Ctc;

public sealed record ModuleCommand(string Module, string Text);

/// <summary>The current or last job. Done counts the wafers that are back in the carrier.</summary>
public sealed record JobStatus(string Id, string State, int Done, int Total);

/// <summary>
/// Carries out what EquipmentController decides, with commands to the modules, from the start of a job until
/// its last wafer is home. It compares every action with what the sensors show: done, going on, or not
/// started. Not started means send it (again). So a lost command or reply needs no special case, and a
/// module refuses a command that came twice.
/// No I/O and no clock. Single-threaded: JobService serializes the calls.
/// </summary>
public sealed class AutoTransfer(AlarmBook alarms, string recipe, double runMinHeaterC, Action<string> log)
{
    private const int LoadLocks = 2;
    private const string ControlJob = "CJ";
    private const string None = "NONE";

    // Longer than a state needs to get here, or the command would be repeated before its effect is seen.
    private static readonly TimeSpan Retry = TimeSpan.FromSeconds(1);
    private static readonly TimeSpan MoveLimit = TimeSpan.FromSeconds(60);

    private readonly List<Pending> _pending = [];
    private JobManager? _jobs;
    private EquipmentController? _equipment;
    private ProcessJob? _job;
    private int _jobCount;
    private TimeSpan? _mismatchSince;
    private bool _lost;

    /// <summary>A job has started and not all its wafers are home.</summary>
    public bool IsRunning => _jobs?.RunningControlJob is not null;

    public JobStatus? Job => _job is null ? null
        : new JobStatus(_job.Id, _lost ? "TrackingLost" : _job.State.ToString(), _job.HomeCount, _job.Wafers.Count);

    public IReadOnlyList<JobWafer> Wafers => _job?.Wafers ?? [];

    /// <summary>START [slot[-slot]], PAUSE, RESUME, STOP or ABORT from the operator.</summary>
    public CommandReply Execute(string command, EquipmentStatus? status)
    {
        var words = command.Split(' ');
        if (words[0] == "START" && words.Length <= 2) return Start(words.ElementAtOrDefault(1), status);
        if (command is not ("PAUSE" or "RESUME" or "STOP" or "ABORT")) return Rejected("UNKNOWN_COMMAND");
        if (!IsRunning) return Rejected("NOT_RUNNING");
        if (_lost)
        {
            // Nobody knows where the wafers are, so there is nothing to bring home.
            if (command != "ABORT") return Rejected("TRACKING_LOST");
            log($"{_job!.Id} given up, its wafers were lost");
            (_jobs, _equipment, _job, _lost) = (null, null, null, false);
            return new CommandReply(true, None);
        }
        // Only a new start of the Module brings a robot back, whatever happened to the alarm.
        if (command == "RESUME" && status is not null && IsRobotInHold(status)) return Rejected("ROBOT_HOLD");
        var reply = command switch
        {
            "PAUSE" => _jobs!.Pause(ControlJob),
            "RESUME" => _jobs!.Resume(ControlJob),
            "STOP" => _jobs!.Stop(ControlJob),
            _ => _jobs!.Abort(ControlJob),
        };
        if (command == "ABORT" && reply.Accepted) alarms.Raise("JOB-ABORT", $"{_job!.Id} aborted by the operator");
        return reply.Accepted ? new CommandReply(true, None) : reply;
    }

    /// <summary>Call with every new state of the modules, and regularly. Returns what to send now.</summary>
    public IReadOnlyList<ModuleCommand> Update(EquipmentStatus status, TimeSpan now)
    {
        if (!IsRunning || _lost) return [];
        List<ModuleCommand> commands = [];
        foreach (var task in _pending.ToList()) Observe(task, status, now);
        ReportChamber(status);
        if (Mismatch(status) is { } where)
        {
            GiveUpAfterAWhile(where, now);
            return []; // a restarted Module has other wafers in the places of this job
        }
        _mismatchSince = null;
        foreach (var action in _equipment!.Step(now)) Begin(action, now);
        foreach (var task in _pending)
        {
            if (!task.Ready(status) || now - task.SentAt < Retry) continue;
            task.SentAt = now;
            commands.Add(task.Command);
        }
        return commands;
    }

    private static CommandReply Rejected(string reason) => new(false, reason);

    private CommandReply Start(string? slots, EquipmentStatus? status)
    {
        if (IsRunning) return Rejected("JOB_RUNNING");
        if (status is null) return Rejected("MODULE_OFFLINE");
        if (alarms.AnyActive) return Rejected("JOB-START-NG");
        var t = status.Transfer;
        if (IsRobotInHold(status)) return Rejected("ROBOT_HOLD");
        if (t.Atm.State != "IDLE" || t.Vtm.State != "IDLE" || t.LoadLock(0).State is not ("ATM" or "VACUUM") ||
            t.LoadLock(1).State is not ("ATM" or "VACUUM"))
        {
            return Rejected("BUSY");
        }
        // Wafers that somebody moved by hand belong to no job.
        if (t.Atm.Wafer || t.Vtm.Wafer || t.LoadLock(0).Wafer || t.LoadLock(1).Wafer || status.Pm1.Wafer)
        {
            return Rejected("EQUIPMENT_NOT_EMPTY");
        }
        if (!TryParseSlots(slots, out var wanted)) return Rejected("BAD_SLOT");

        // There is no FOUP exchange and no host yet, so START stands for a new carrier whose slot map the
        // host has confirmed (JOB-01 [3]).
        var number = _jobCount + 1;
        var carrier = new Carrier($"FOUP{number}");
        carrier.Place();
        carrier.Dock();
        carrier.OnMapping([.. Enumerable.Range(0, Carrier.SlotCount).Select(i => HasWafer(t, i + 1) ? SlotState.Present : SlotState.Empty)]);
        var jobs = new JobManager(name => name == recipe, () => alarms.AnyActive);
        jobs.AddCarrier(carrier);
        var id = $"PJ{number}";
        var created = jobs.CreateProcessJob(id, carrier.Id, recipe, wanted);
        if (!created.Accepted) return created;
        jobs.CreateControlJob(ControlJob, id);
        jobs.ConfirmCarrier(carrier.Id);
        var started = jobs.Start(ControlJob);
        if (!started.Accepted) return started;

        _jobCount = number;
        _jobs = jobs;
        _job = jobs.Find(id);
        _pending.Clear();
        _mismatchSince = null;
        jobs.Changed += e => log($"{e.JobId} {e.From} -> {e.To}");
        _equipment = new EquipmentController(jobs, new ReservingScheduler(), LoadLocks, chambers: 1, log);
        _equipment.AlarmRaised += a =>
        {
            alarms.Raise(a.Code, a.Text);
            log($"{a.Code} {a.Text}, snapshot {JsonSerializer.Serialize(a.Snapshot)}");
        };
        for (var i = 0; i < LoadLocks; i++) _equipment.LoadLockFound(i, PhaseOf(t.LoadLock(i).State)!.Value);
        log($"{id} started, {_job!.Wafers.Count} wafers");
        return new CommandReply(true, None);
    }

    // "3" or "1-3", nothing for every slot.
    private static bool TryParseSlots(string? text, out int[]? slots)
    {
        slots = null;
        if (text is null) return true;
        var ends = text.Split('-');
        if (ends.Length > 2) return false;
        if (!TryParse(ends[0], out var first) || !TryParse(ends[^1], out var last) || last < first) return false;
        slots = [.. Enumerable.Range(first, last - first + 1)];
        return true;

        static bool TryParse(string s, out int slot) =>
            int.TryParse(s, NumberStyles.None, CultureInfo.InvariantCulture, out slot) && slot is >= 1 and <= Carrier.SlotCount;
    }

    private void Begin(EquipmentAction action, TimeSpan now)
    {
        switch (action)
        {
            // There is no aligner yet (TMC-04). The wafer waits in its slot while the jobs see it there.
            case MoveWafer { To.Kind: StationKind.Aligner }:
                _equipment!.MoveDone(Robot.Atm);
                _equipment.AlignDone();
                return;
            case MoveWafer { From.Kind: StationKind.Aligner, To.Kind: StationKind.LoadPort }:
                _equipment!.MoveDone(Robot.Atm);
                return;
            case MoveWafer move:
                var slot = _job!.Wafers.First(w => w.Wafer.Id == move.WaferId).Slot;
                var (from, to) = (Place(move.From, slot), Place(move.To, slot));
                _pending.Add(new Pending(action, new("TMC", $"MOVE {from.Name} {to.Name}"), now)
                {
                    Ready = s => RobotOf(s, move.Robot).State == "IDLE" && from.HasWafer(s) && !to.HasWafer(s),
                });
                return;
            case PumpLoadLock pump:
                _pending.Add(new Pending(action, new("TMC", $"PUMP {LoadLockName(pump.Index)}"), now) { Ready = s => CanSwitch(s, pump.Index, "ATM") });
                return;
            case VentLoadLock vent:
                _pending.Add(new Pending(action, new("TMC", $"VENT {LoadLockName(vent.Index)}"), now) { Ready = s => CanSwitch(s, vent.Index, "VACUUM") });
                return;
            case RunProcess:
                // A cold chamber would take the wafer and give up after 60 s with PM-HT-01.
                _pending.Add(new Pending(action, new("PM1", "RUN"), now)
                {
                    Ready = s => s.Pm1.State == "IDLE" && s.Pm1.HeaterC >= runMinHeaterC,
                });
                return;
            case AbortProcess:
                _pending.Add(new Pending(action, new("PM1", "ABORT"), now) { Ready = s => IsAbortable(s.Pm1.State) });
                return;
        }
    }

    private Pending? RunTask => _pending.Find(p => p.Action is RunProcess);

    private Pending? AbortTask => _pending.Find(p => p.Action is AbortProcess);

    // After HOLD the operator has to look first. Clearing the alarm means that it can be tried again.
    private bool CanSwitch(EquipmentStatus s, int index, string from) =>
        s.Transfer.LoadLock(index).State is var state && (state == from || (state == "HOLD" && !alarms.AnyActive));

    private void Observe(Pending task, EquipmentStatus s, TimeSpan now)
    {
        switch (task.Action)
        {
            case MoveWafer move:
                var robot = RobotOf(s, move.Robot);
                var slot = _job!.Wafers.First(w => w.Wafer.Id == move.WaferId).Slot;
                if (robot is { State: "IDLE", Wafer: false } && Place(move.To, slot).HasWafer(s))
                {
                    _pending.Remove(task);
                    _equipment!.MoveDone(move.Robot);
                    return;
                }
                ReportHold(task, robot, "TM-RB-01", move.Robot == Robot.Atm ? "ATM" : "VTM");
                // For example a chamber that was disabled while the robot waits for its gate.
                if (!task.Reported && now - task.Since > MoveLimit)
                {
                    task.Reported = true;
                    alarms.Raise("SCH-WO-01", $"waiting for the operator: {task.Command.Text} has not finished");
                }
                break;
            case PumpLoadLock pump: ObserveLoadLock(task, s, pump.Index, "VACUUM"); break;
            case VentLoadLock vent: ObserveLoadLock(task, s, vent.Index, "ATM"); break;
            case RunProcess: ObserveRun(task, s, now); break;
            // While RUN is open, the chamber may still be about to start.
            case AbortProcess when !IsAbortable(s.Pm1.State) && RunTask is null: _pending.Remove(task); break;
        }
    }

    private void ObserveLoadLock(Pending task, EquipmentStatus s, int index, string target)
    {
        var loadLock = s.Transfer.LoadLock(index);
        if (loadLock.State == target)
        {
            _pending.Remove(task);
            _equipment!.LoadLockDone(index);
            return;
        }
        ReportHold(task, loadLock, "LL-PD-01", LoadLockName(index));
    }

    private void ObserveRun(Pending task, EquipmentStatus s, TimeSpan now)
    {
        if (s.Pm1.State != "IDLE")
        {
            _pending.Remove(task); // it runs, or it was disabled: ReportChamber tells which
            if (AbortTask is not null && PhaseOfChamber(s.Pm1.State) == ChamberPhase.Blocked && !HasResult(s.Pm1.State))
            {
                _equipment!.ChamberReport(0, ChamberPhase.Blocked, false, WaferResult.NotProcessed);
            }
        }
        else if (AbortTask is { } abort && (task.SentAt is null || now - task.SentAt >= Retry))
        {
            // It never started, so there is nothing to abort.
            _pending.Remove(task);
            _pending.Remove(abort);
            _equipment!.ChamberReport(0, ChamberPhase.Idle, true, WaferResult.NotProcessed);
        }
    }

    // TMC-02: no automatic retry.
    private void ReportHold(Pending task, TransferUnit unit, string code, string name)
    {
        if (unit.State != "HOLD")
        {
            task.InHold = false;
            return;
        }
        if (task.InHold) return;
        task.InHold = true;
        alarms.Raise(code, $"{name} stopped during {task.Command.Text}: {unit.Alarm}");
        _jobs!.Pause(ControlJob); // refused when it is already ending, which loads no wafer either
    }

    private void ReportChamber(EquipmentStatus s)
    {
        // Until RUN is seen, IDLE would look like a chamber that needs another RUN.
        if (RunTask is not null) return;
        var chamber = _equipment!.Snapshot.Chambers[0];
        var phase = PhaseOfChamber(s.Pm1.State);
        if (phase == ChamberPhase.Done && chamber.Wafer is null) phase = ChamberPhase.Idle; // the robot is taking it out
        var enabled = phase != ChamberPhase.Blocked;
        var result = HasResult(s.Pm1.State) ? s.Pm1.Result : WaferResult.None;
        var news = chamber.Wafer is { NeedsProcess: true } && result != WaferResult.None;
        if (phase == chamber.Phase && enabled == chamber.Enabled && !news) return;
        _equipment.ChamberReport(0, phase, enabled, result, s.Pm1.Cycles);
    }

    // The sensors and the snapshot disagree, and no robot is moving that could explain it. The usual reason
    // is a Module that was started again. A moment is given to a state that came late.
    private void GiveUpAfterAWhile(string where, TimeSpan now)
    {
        _mismatchSince ??= now;
        if (now - _mismatchSince < Retry) return;
        _lost = true;
        _pending.Clear();
        alarms.Raise("TM-WL-01", $"wafer tracking lost at {where}");
        log($"{_job!.Id} stopped: wafer tracking lost at {where}");
    }

    private string? Mismatch(EquipmentStatus s)
    {
        var snapshot = _equipment!.Snapshot;
        foreach (var task in _pending)
        {
            if (task.Action is MoveWafer move && RobotOf(s, move.Robot).State == "IDLE" && !task.Ready(s)) return task.Command.Text;
        }
        if (snapshot.Atm is null && s.Transfer.Atm.Wafer) return "ATM";
        if (snapshot.Vtm is null && s.Transfer.Vtm.Wafer) return "VTM";
        for (var i = 0; i < LoadLocks; i++)
        {
            if (snapshot.IsReserved(Station.LoadLock(i))) continue;
            var (phase, wafer) = snapshot.LoadLocks[i];
            var seen = s.Transfer.LoadLock(i);
            if (seen.Wafer != wafer is not null) return LoadLockName(i);
            if (phase is LoadLockPhase.Atm or LoadLockPhase.Vacuum && PhaseOf(seen.State) != phase) return LoadLockName(i);
        }
        if (snapshot.IsReserved(Station.Chamber(0))) return null;
        return s.Pm1.Wafer != snapshot.Chambers[0].Wafer is not null ? "PM1" : null;
    }

    private static bool IsRobotInHold(EquipmentStatus s) => s.Transfer.Atm.State == "HOLD" || s.Transfer.Vtm.State == "HOLD";

    private static TransferUnit RobotOf(EquipmentStatus s, Robot robot) => robot == Robot.Atm ? s.Transfer.Atm : s.Transfer.Vtm;

    private static string LoadLockName(int index) => index == 0 ? "LLA" : "LLB";

    private static bool HasWafer(TransferState t, int slot) => ((t.LoadPort >> (slot - 1)) & 1) != 0;

    // A station as the TMC names it, and its wafer sensor. The aligner stands for the slot.
    private static (string Name, Func<EquipmentStatus, bool> HasWafer) Place(Station station, int slot) => station.Kind switch
    {
        StationKind.LoadLock => (LoadLockName(station.Index), s => s.Transfer.LoadLock(station.Index).Wafer),
        StationKind.Chamber => ("PM1", s => s.Pm1.Wafer),
        _ => ($"LP{slot}", s => HasWafer(s.Transfer, slot)),
    };

    private static LoadLockPhase? PhaseOf(string state) => state switch
    {
        "ATM" => LoadLockPhase.Atm,
        "PUMPING" => LoadLockPhase.Pumping,
        "VACUUM" => LoadLockPhase.Vacuum,
        "VENTING" => LoadLockPhase.Venting,
        _ => null,
    };

    // PMC spec 2.1 and 2.3: the gate opens in IDLE and DONE only.
    private static ChamberPhase PhaseOfChamber(string state) => state switch
    {
        "IDLE" => ChamberPhase.Idle,
        "HEAT" or "STAB" or "ALD" or "POST" or "PUMP" => ChamberPhase.Processing,
        "DONE" => ChamberPhase.Done,
        _ => ChamberPhase.Blocked,
    };

    private static bool IsAbortable(string state) => state is "HEAT" or "STAB" or "ALD";

    // In the other states the result is still that of the last wafer.
    private static bool HasResult(string state) => PhaseOfChamber(state) is ChamberPhase.Processing or ChamberPhase.Done || state == "HOLD";

    /// <summary>An action that the sensors have not confirmed yet.</summary>
    private sealed class Pending(EquipmentAction action, ModuleCommand command, TimeSpan since)
    {
        public EquipmentAction Action { get; } = action;
        public ModuleCommand Command { get; } = command;
        public TimeSpan Since { get; } = since;

        /// <summary>It has not started and may be sent.</summary>
        public required Func<EquipmentStatus, bool> Ready { get; init; }
        public TimeSpan? SentAt { get; set; }
        public bool InHold { get; set; }
        public bool Reported { get; set; }
    }
}
