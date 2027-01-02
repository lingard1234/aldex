using Aldex.Ctc.Jobs;
using Aldex.Ctc.Scheduling;

namespace Aldex.Ctc;

public enum AlarmSeverity { Warning, Alarm }

/// <summary>An alarm of the CTC itself, with the equipment state at that moment.</summary>
public sealed record SystemAlarm(string Code, AlarmSeverity Severity, string Text, EquipmentSnapshot Snapshot);

/// <summary>
/// Keeps the equipment snapshot up to date and asks the strategy what to do next. It does no I/O and has no
/// clock: the caller reports what happened, calls Step, and carries out the actions Step returns.
/// Single-threaded. AutoTransfer connects it to the modules.
/// </summary>
public sealed class EquipmentController(JobManager jobs, IScheduler strategy, int loadLocks, int chambers, Action<string>? debugLog = null)
{
    private static readonly TimeSpan StallLimit = TimeSpan.FromSeconds(30);

    private readonly ReservingScheduler _fallback = new();
    private EquipmentSnapshot? _decided; // the strategy has already seen this one
    private ProcessJob? _aborted;
    private Stall? _stall;

    public event Action<SystemAlarm>? AlarmRaised;

    public EquipmentSnapshot Snapshot { get; private set; } = EquipmentSnapshot.Empty(loadLocks, chambers);

    /// <summary>Call after every report, and regularly so that a stall is noticed. now is simulated or real time.</summary>
    public IReadOnlyList<EquipmentAction> Step(TimeSpan now)
    {
        List<EquipmentAction> actions = [];
        if (jobs.Active is { State: JobState.Aborting } job && job != _aborted)
        {
            _aborted = job;
            actions.AddRange(AbortWafers());
        }
        actions.AddRange(RunChambers());
        var waiting = jobs.Loadable;
        if (!Snapshot.Waiting.SequenceEqual(waiting)) Snapshot = Snapshot with { Waiting = waiting };
        if (Snapshot != _decided)
        {
            actions.AddRange(Decide());
            _decided = Snapshot;
        }
        foreach (var action in actions) debugLog?.Invoke($"{strategy.Name} {Describe(action)}: {action.Reason}");
        CheckStall(now);
        return actions;
    }

    public void MoveDone(Robot robot)
    {
        var transfer = robot == Robot.Atm ? Snapshot.Atm : Snapshot.Vtm;
        Snapshot = Snapshot.FinishMove(robot);
        if (transfer!.To == Station.LoadPort) jobs.OnReturned(transfer.Wafer);
    }

    public void AlignDone() => Snapshot = Snapshot with { Aligner = Snapshot.Aligner with { Aligned = true } };

    /// <summary>What an empty load lock is at when the job starts: the last one may have left it in vacuum.</summary>
    public void LoadLockFound(int index, LoadLockPhase phase) =>
        Snapshot = Snapshot.With(index, Snapshot.LoadLocks[index] with { Phase = phase });

    /// <summary>The pump or vent that was running has ended.</summary>
    public void LoadLockDone(int index)
    {
        var loadLock = Snapshot.LoadLocks[index];
        Snapshot = Snapshot.With(index, loadLock with
        {
            Phase = loadLock.Phase switch
            {
                LoadLockPhase.Pumping => LoadLockPhase.Vacuum,
                LoadLockPhase.Venting => LoadLockPhase.Atm,
                _ => throw new InvalidOperationException($"{Station.LoadLock(index)} was not changing"),
            },
        });
    }

    /// <summary>The state of a chamber. result is what the PMC decided for the wafer, None while it is not known.</summary>
    public void ChamberReport(int index, ChamberPhase phase, bool enabled, WaferResult result = WaferResult.None, int cycles = 0)
    {
        var wafer = Snapshot.Chambers[index].Wafer;
        if (wafer is { NeedsProcess: true } && result != WaferResult.None) wafer = wafer with { Result = result, Cycles = cycles };
        if (phase == ChamberPhase.Done && wafer is not { NeedsProcess: false })
        {
            throw new InvalidOperationException($"{Station.Chamber(index)} is done without a wafer result");
        }
        Snapshot = Snapshot.With(index, new Chamber(phase, enabled, wafer));
    }

    // PMC spec 3.3. A wafer that is being processed gets its result from the PMC, every other one is
    // NOT PROCESSED here. From then on the scheduler takes them home like finished wafers.
    private IEnumerable<EquipmentAction> AbortWafers()
    {
        var s = Snapshot;
        Snapshot = s with
        {
            Aligner = s.Aligner with { Wafer = Cancel(s.Aligner.Wafer) },
            LoadLocks = [.. s.LoadLocks.Select(l => l with { Wafer = Cancel(l.Wafer) })],
            Chambers = [.. s.Chambers.Select(c => c.Phase == ChamberPhase.Processing ? c : c with { Wafer = Cancel(c.Wafer) })],
            Atm = s.Atm is null ? null : s.Atm with { Wafer = Cancel(s.Atm.Wafer)! },
            Vtm = s.Vtm is null ? null : s.Vtm with { Wafer = Cancel(s.Vtm.Wafer)! },
        };
        return Enumerable.Range(0, s.Chambers.Length)
            .Where(i => s.Chambers[i].Phase == ChamberPhase.Processing)
            .Select(i => new AbortProcess(i, "job abort"));
    }

    private static Wafer? Cancel(Wafer? wafer) =>
        wafer is { NeedsProcess: true } ? wafer with { Result = WaferResult.NotProcessed } : wafer;

    private List<EquipmentAction> RunChambers()
    {
        List<EquipmentAction> actions = [];
        for (var i = 0; i < Snapshot.Chambers.Length; i++)
        {
            if (Snapshot.Chambers[i] is not { Phase: ChamberPhase.Idle, Wafer: { NeedsProcess: true } wafer } chamber) continue;
            if (chamber.Enabled)
            {
                Snapshot = Snapshot.With(i, chamber with { Phase = ChamberPhase.Processing });
                actions.Add(new RunProcess(i, wafer.Id, jobs.Active!.Recipe, "wafer is in the chamber"));
            }
            else
            {
                // Disabled while the wafer was on its way.
                Snapshot = Snapshot.With(i, chamber with { Wafer = Cancel(wafer) });
            }
        }
        return actions;
    }

    private IReadOnlyList<EquipmentAction> Decide()
    {
        IReadOnlyList<EquipmentAction> actions;
        EquipmentSnapshot after;
        try
        {
            (actions, after) = Ask(strategy);
        }
        catch (Exception e)
        {
            // A broken strategy, or one that asks for something impossible, must not stop production.
            Raise("SCH-FB-01", AlarmSeverity.Warning, $"{strategy.Name} failed, using {_fallback.Name}: {e.Message}");
            (actions, after) = Ask(_fallback);
        }
        Snapshot = after;
        foreach (var move in actions.OfType<MoveWafer>().Where(m => m.From == Station.LoadPort)) jobs.OnLoaded(move.WaferId);
        return actions;
    }

    private (IReadOnlyList<EquipmentAction> Actions, EquipmentSnapshot After) Ask(IScheduler scheduler)
    {
        var actions = scheduler.Decide(Snapshot);
        return (actions, actions.Aggregate(Snapshot, (s, action) => s.Start(action)));
    }

    private void CheckStall(TimeSpan now)
    {
        var active = jobs.Active;
        var hasWork = active is not null && (Snapshot.Inside.Any() || !Snapshot.Waiting.IsEmpty);
        if (!hasWork || Snapshot.IsBusy)
        {
            _stall = null;
            return;
        }
        var needsOperator = Snapshot.Chambers.Any(c => c is { Phase: ChamberPhase.Blocked, Wafer: not null }) ||
            !Snapshot.Chambers.Any(c => c.Usable);
        // A command or a repair may get things moving, so the 30 s start again.
        if (_stall is null || _stall.State != active!.State || _stall.NeedsOperator != needsOperator)
        {
            _stall = new Stall(now, active!.State, needsOperator);
        }
        if (_stall.Reported || now - _stall.Since <= StallLimit) return;
        _stall = _stall with { Reported = true };
        if (needsOperator)
        {
            Raise("SCH-WO-01", AlarmSeverity.Warning, "waiting for the operator: a chamber is blocked");
            return;
        }
        Raise("SCH-DL-01", AlarmSeverity.Alarm, "scheduler deadlock: the modules are healthy but nothing moved for 30 s");
        jobs.Pause(jobs.RunningControlJob!);
        _stall = _stall with { State = active.State }; // our own pause is not progress
    }

    private void Raise(string code, AlarmSeverity severity, string text) =>
        AlarmRaised?.Invoke(new SystemAlarm(code, severity, text, Snapshot));

    private static string Describe(EquipmentAction action) => action switch
    {
        MoveWafer m => $"{m.Robot} {m.WaferId} {m.From} -> {m.To}",
        PumpLoadLock p => $"pump {Station.LoadLock(p.Index)}",
        VentLoadLock v => $"vent {Station.LoadLock(v.Index)}",
        RunProcess r => $"run {r.WaferId} in {Station.Chamber(r.Chamber)}",
        AbortProcess a => $"abort {Station.Chamber(a.Chamber)}",
        _ => action.ToString(),
    };

    /// <summary>Since when nothing has moved, and under which conditions.</summary>
    private sealed record Stall(TimeSpan Since, JobState State, bool NeedsOperator, bool Reported = false);
}
