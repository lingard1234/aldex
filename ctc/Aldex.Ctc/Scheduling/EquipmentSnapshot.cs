using System.Collections.Immutable;

namespace Aldex.Ctc.Scheduling;

/// <summary>What the MES receives for a wafer. None means it still needs its process.</summary>
public enum WaferResult { None, Complete, CompleteWithAlarm, Partial, NotProcessed }

/// <summary>Cycles is the number of finished ALD cycles, needed to judge a Partial wafer.</summary>
public sealed record Wafer(string Id, WaferResult Result = WaferResult.None, int Cycles = 0)
{
    public bool NeedsProcess => Result == WaferResult.None;
}

public enum StationKind { LoadPort, Aligner, LoadLock, Chamber }

public readonly record struct Station(StationKind Kind, int Index = 0)
{
    public static readonly Station LoadPort = new(StationKind.LoadPort);
    public static readonly Station Aligner = new(StationKind.Aligner);

    public static Station LoadLock(int index) => new(StationKind.LoadLock, index);

    public static Station Chamber(int index) => new(StationKind.Chamber, index);

    public override string ToString() => Kind switch
    {
        StationKind.LoadPort => "LP",
        StationKind.Aligner => "AL",
        StationKind.LoadLock => $"LL-{(char)('A' + Index)}",
        _ => $"PM{Index + 1}",
    };
}

public enum Robot { Atm, Vtm }

public enum LoadLockPhase { Atm, Pumping, Vacuum, Venting }

/// <summary>Blocked: the gate must stay closed (HOLD, maintenance), so a wafer inside cannot come out.</summary>
public enum ChamberPhase { Idle, Processing, Done, Blocked }

public sealed record Aligner(Wafer? Wafer = null, bool Aligned = false);

public sealed record LoadLock(LoadLockPhase Phase = LoadLockPhase.Atm, Wafer? Wafer = null);

public sealed record Chamber(ChamberPhase Phase = ChamberPhase.Idle, bool Enabled = true, Wafer? Wafer = null)
{
    public bool Usable => Enabled && Phase != ChamberPhase.Blocked;
}

/// <summary>A transfer a robot is doing. The wafer belongs to the robot until it ends.</summary>
public sealed record Transfer(Robot Robot, Wafer Wafer, Station From, Station To);

/// <summary>One thing the equipment is asked to do. Reason says why it was chosen, for the debug log.</summary>
public abstract record EquipmentAction(string Reason);

public sealed record MoveWafer(Robot Robot, string WaferId, Station From, Station To, string Reason) : EquipmentAction(Reason);

public sealed record PumpLoadLock(int Index, string Reason) : EquipmentAction(Reason);

public sealed record VentLoadLock(int Index, string Reason) : EquipmentAction(Reason);

public sealed record RunProcess(int Chamber, string WaferId, string Recipe, string Reason) : EquipmentAction(Reason);

public sealed record AbortProcess(int Chamber, string Reason) : EquipmentAction(Reason);

/// <summary>
/// Everything a scheduler may look at (SCH-01). It is immutable: every change returns a new snapshot,
/// so a strategy can try actions on its own copy and cannot touch the real state.
/// The stations of a transfer stay reserved until it ends (SCH-02). That is the reservation table.
/// </summary>
public sealed record EquipmentSnapshot(
    ImmutableArray<Wafer> Waiting,
    Aligner Aligner,
    ImmutableArray<LoadLock> LoadLocks,
    ImmutableArray<Chamber> Chambers,
    Transfer? Atm = null,
    Transfer? Vtm = null)
{
    public static EquipmentSnapshot Empty(int loadLocks, int chambers) => new(
        [],
        new Aligner(),
        [.. Enumerable.Repeat(new LoadLock(), loadLocks)],
        [.. Enumerable.Repeat(new Chamber(), chambers)]);

    /// <summary>Every wafer between leaving the carrier and coming back.</summary>
    public IEnumerable<Wafer> Inside =>
        new[] { Aligner.Wafer, Atm?.Wafer, Vtm?.Wafer }
            .Concat(LoadLocks.Select(l => l.Wafer))
            .Concat(Chambers.Select(c => c.Wafer))
            .OfType<Wafer>();

    /// <summary>Something will finish on its own, so the equipment is not stuck.</summary>
    public bool IsBusy =>
        Atm is not null || Vtm is not null || Aligner is { Wafer: not null, Aligned: false } ||
        LoadLocks.Any(l => l.Phase is LoadLockPhase.Pumping or LoadLockPhase.Venting) ||
        Chambers.Any(c => c.Phase == ChamberPhase.Processing);

    public bool IsReserved(Station station) =>
        Atm?.From == station || Atm?.To == station || Vtm?.From == station || Vtm?.To == station;

    /// <summary>
    /// The snapshot right after the action starts. Throws InvalidOperationException for an action the
    /// equipment could not do, whichever strategy asked for it.
    /// </summary>
    public EquipmentSnapshot Start(EquipmentAction action) => action switch
    {
        MoveWafer move => StartMove(move),
        PumpLoadLock pump => Switch(pump.Index, LoadLockPhase.Atm, LoadLockPhase.Pumping),
        VentLoadLock vent => Switch(vent.Index, LoadLockPhase.Vacuum, LoadLockPhase.Venting),
        _ => throw new InvalidOperationException($"a scheduler cannot ask for {action}"),
    };

    /// <summary>The robot has put its wafer down.</summary>
    public EquipmentSnapshot FinishMove(Robot robot)
    {
        var transfer = (robot == Robot.Atm ? Atm : Vtm) ?? throw new InvalidOperationException($"{robot} has no transfer");
        var after = robot == Robot.Atm ? this with { Atm = null } : this with { Vtm = null };
        return after.Put(transfer.To, transfer.Wafer);
    }

    public EquipmentSnapshot With(int index, LoadLock loadLock) => this with { LoadLocks = LoadLocks.SetItem(index, loadLock) };

    public EquipmentSnapshot With(int index, Chamber chamber) => this with { Chambers = Chambers.SetItem(index, chamber) };

    private EquipmentSnapshot StartMove(MoveWafer move)
    {
        var (robot, id, from, to, _) = move;
        Require((robot == Robot.Atm ? Atm : Vtm) is null, "the robot is busy", move);
        Require(from != to && Reaches(robot, from) && Reaches(robot, to), "the robot cannot reach the station", move);
        Require(from.Kind == StationKind.LoadPort || !IsReserved(from), "the source is in use", move);
        Require(to.Kind == StationKind.LoadPort || !IsReserved(to), "the destination is reserved", move);
        var wafer = WaferAt(from, id);
        Require(wafer is not null, "the wafer is not ready there", move);
        Require(Accepts(to, wafer!), "the destination cannot take the wafer", move);
        var transfer = new Transfer(robot, wafer!, from, to);
        var taken = Take(from, wafer!);
        return robot == Robot.Atm ? taken with { Atm = transfer } : taken with { Vtm = transfer };
    }

    private EquipmentSnapshot Switch(int index, LoadLockPhase from, LoadLockPhase to)
    {
        // The gate or door is open during a transfer.
        if (LoadLocks[index].Phase != from || IsReserved(Station.LoadLock(index)))
        {
            throw new InvalidOperationException($"{Station.LoadLock(index)} cannot change to {to}");
        }
        return With(index, LoadLocks[index] with { Phase = to });
    }

    private bool Reaches(Robot robot, Station station) => station.Kind switch
    {
        StationKind.LoadLock => LoadLocks[station.Index].Phase == (robot == Robot.Atm ? LoadLockPhase.Atm : LoadLockPhase.Vacuum),
        StationKind.Chamber => robot == Robot.Vtm,
        _ => robot == Robot.Atm,
    };

    private Wafer? WaferAt(Station station, string id)
    {
        var wafer = station.Kind switch
        {
            StationKind.LoadPort => Waiting.FirstOrDefault(w => w.Id == id),
            StationKind.Aligner => Aligner.Aligned ? Aligner.Wafer : null,
            StationKind.LoadLock => LoadLocks[station.Index].Wafer,
            _ => Chambers[station.Index] is { Phase: ChamberPhase.Idle or ChamberPhase.Done, Wafer: { NeedsProcess: false } done } ? done : null,
        };
        return wafer?.Id == id ? wafer : null;
    }

    private bool Accepts(Station station, Wafer wafer) => station.Kind switch
    {
        StationKind.LoadPort => !wafer.NeedsProcess,
        StationKind.Aligner => Aligner.Wafer is null,
        StationKind.LoadLock => LoadLocks[station.Index].Wafer is null,
        _ => wafer.NeedsProcess && Chambers[station.Index] is { Usable: true, Phase: ChamberPhase.Idle, Wafer: null },
    };

    private EquipmentSnapshot Take(Station station, Wafer wafer) => station.Kind switch
    {
        StationKind.LoadPort => this with { Waiting = Waiting.Remove(wafer) },
        StationKind.Aligner => this with { Aligner = new Aligner() },
        StationKind.LoadLock => With(station.Index, LoadLocks[station.Index] with { Wafer = null }),
        _ => With(station.Index, Chambers[station.Index] with { Wafer = null, Phase = ChamberPhase.Idle }),
    };

    private EquipmentSnapshot Put(Station station, Wafer wafer) => station.Kind switch
    {
        StationKind.LoadPort => this, // back in the carrier, which the job tracks
        StationKind.Aligner => this with { Aligner = new Aligner(wafer) },
        StationKind.LoadLock => With(station.Index, LoadLocks[station.Index] with { Wafer = wafer }),
        _ => With(station.Index, Chambers[station.Index] with { Wafer = wafer }),
    };

    private static void Require(bool condition, string problem, MoveWafer move)
    {
        if (!condition) throw new InvalidOperationException($"{move.Robot} {move.WaferId} {move.From} -> {move.To}: {problem}");
    }
}
