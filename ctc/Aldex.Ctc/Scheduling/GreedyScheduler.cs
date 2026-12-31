namespace Aldex.Ctc.Scheduling;

/// <summary>
/// Starts every transfer that is possible now. A wafer is only picked when its next station is free, and
/// both ends stay reserved until it arrives. The strategies differ in when a new wafer may come in.
/// </summary>
public abstract class GreedyScheduler : IScheduler
{
    public abstract string Name { get; }

    public IReadOnlyList<EquipmentAction> Decide(EquipmentSnapshot snapshot)
    {
        // Each choice sees the result of the ones before it, so two robots never take the same station.
        var plan = new Plan(snapshot);
        if (plan.Now.Atm is null && ChooseAtm(plan.Now) is { } atm) plan.Add(atm);
        if (plan.Now.Vtm is null && ChooseVtm(plan.Now) is { } vtm) plan.Add(vtm);
        for (var i = 0; i < LoadLocksUsed(snapshot); i++)
        {
            if (ChooseLoadLock(plan.Now, i) is { } change) plan.Add(change);
        }
        return plan.Actions;
    }

    protected abstract int LoadLocksUsed(EquipmentSnapshot s);

    /// <summary>May a wafer leave the carrier?</summary>
    protected abstract bool MayLoad(EquipmentSnapshot s);

    /// <summary>May an unprocessed wafer enter a load lock?</summary>
    protected abstract bool MayEnterLoadLock(EquipmentSnapshot s);

    // Wafers on their way out come first: they free the stations that the others need.
    private MoveWafer? ChooseAtm(EquipmentSnapshot s)
    {
        if (FindLoadLock(s, LoadLockPhase.Atm, w => w is { NeedsProcess: false }) is { } back)
        {
            return Move(Robot.Atm, s.LoadLocks[back].Wafer!, Station.LoadLock(back), Station.LoadPort, "finished wafer is at atmosphere");
        }
        if (s.Aligner is { Aligned: true, Wafer: { } aligned })
        {
            if (!aligned.NeedsProcess) return Move(Robot.Atm, aligned, Station.Aligner, Station.LoadPort, "aborted before its process");
            if (MayEnterLoadLock(s) && FindLoadLock(s, LoadLockPhase.Atm, w => w is null) is { } entry)
            {
                return Move(Robot.Atm, aligned, Station.Aligner, Station.LoadLock(entry), "aligned and a load lock is free");
            }
        }
        if (s.Aligner.Wafer is null && !s.Waiting.IsEmpty && MayLoad(s))
        {
            return Move(Robot.Atm, s.Waiting[0], Station.LoadPort, Station.Aligner, $"next in the carrier, {s.Inside.Count()} inside");
        }
        return null;
    }

    private MoveWafer? ChooseVtm(EquipmentSnapshot s)
    {
        if (FindLoadLock(s, LoadLockPhase.Vacuum, w => w is { NeedsProcess: true }) is { } next)
        {
            for (var i = 0; i < s.Chambers.Length; i++)
            {
                if (s.Chambers[i] is { Usable: true, Phase: ChamberPhase.Idle, Wafer: null })
                {
                    return Move(Robot.Vtm, s.LoadLocks[next].Wafer!, Station.LoadLock(next), Station.Chamber(i), "chamber is free");
                }
            }
        }
        if (FindLoadLock(s, LoadLockPhase.Vacuum, w => w is null) is { } exit)
        {
            for (var i = 0; i < s.Chambers.Length; i++)
            {
                if (WaitsToLeave(s.Chambers[i]))
                {
                    return Move(Robot.Vtm, s.Chambers[i].Wafer!, Station.Chamber(i), Station.LoadLock(exit), "chamber is done and a load lock is free");
                }
            }
        }
        return null;
    }

    // Pump and vent never undo each other: an empty load lock is pumped for a wafer that waits to leave
    // or when nothing may come in, and vented only when neither is the case.
    private EquipmentAction? ChooseLoadLock(EquipmentSnapshot s, int index)
    {
        if (s.IsReserved(Station.LoadLock(index))) return null;
        var (phase, wafer) = s.LoadLocks[index];
        if (phase == LoadLockPhase.Atm && wafer is { NeedsProcess: true }) return new PumpLoadLock(index, "wafer goes in");
        if (phase == LoadLockPhase.Vacuum && wafer is { NeedsProcess: false }) return new VentLoadLock(index, "wafer goes out");
        if (wafer is not null) return null;

        var comesIn = (s.Aligner.Wafer is { NeedsProcess: true } || (!s.Waiting.IsEmpty && MayLoad(s))) && MayEnterLoadLock(s);
        var otherInVacuum = OtherEmpty(s, index, LoadLockPhase.Vacuum, LoadLockPhase.Pumping);
        var otherAtAtm = OtherEmpty(s, index, LoadLockPhase.Atm, LoadLockPhase.Venting);
        var waitsToLeave = s.Chambers.Any(WaitsToLeave);
        var willLeave = s.Chambers.Any(c => c.Wafer is not null);
        if (phase == LoadLockPhase.Atm && !otherInVacuum && (waitsToLeave || (willLeave && (!comesIn || otherAtAtm))))
        {
            return new PumpLoadLock(index, "for a wafer from a chamber");
        }
        if (phase == LoadLockPhase.Vacuum && comesIn && !otherAtAtm && (otherInVacuum || !waitsToLeave))
        {
            return new VentLoadLock(index, "for the next wafer");
        }
        return null;
    }

    private bool OtherEmpty(EquipmentSnapshot s, int index, LoadLockPhase a, LoadLockPhase b)
    {
        for (var i = 0; i < LoadLocksUsed(s); i++)
        {
            var other = s.LoadLocks[i];
            if (i != index && other.Wafer is null && (other.Phase == a || other.Phase == b) && !s.IsReserved(Station.LoadLock(i))) return true;
        }
        return false;
    }

    private int? FindLoadLock(EquipmentSnapshot s, LoadLockPhase phase, Func<Wafer?, bool> wanted)
    {
        for (var i = 0; i < LoadLocksUsed(s); i++)
        {
            if (s.LoadLocks[i].Phase == phase && wanted(s.LoadLocks[i].Wafer) && !s.IsReserved(Station.LoadLock(i))) return i;
        }
        return null;
    }

    private static bool WaitsToLeave(Chamber c) =>
        c is { Phase: ChamberPhase.Idle or ChamberPhase.Done, Wafer.NeedsProcess: false };

    private static MoveWafer Move(Robot robot, Wafer wafer, Station from, Station to, string reason) => new(robot, wafer.Id, from, to, reason);

    private sealed class Plan(EquipmentSnapshot start)
    {
        public EquipmentSnapshot Now { get; private set; } = start;

        public List<EquipmentAction> Actions { get; } = [];

        public void Add(EquipmentAction action)
        {
            Now = Now.Start(action);
            Actions.Add(action);
        }
    }
}

/// <summary>S0: the baseline. One load lock and no limit on what comes in, so it can deadlock (TC-02).</summary>
public sealed class FifoScheduler : GreedyScheduler
{
    public override string Name => "S0";

    protected override int LoadLocksUsed(EquipmentSnapshot s) => 1;

    protected override bool MayLoad(EquipmentSnapshot s) => true;

    protected override bool MayEnterLoadLock(EquipmentSnapshot s) => true;
}

/// <summary>S1: lets a wafer in only when every wafer inside keeps a way out (SCH-02).</summary>
public sealed class ReservingScheduler : GreedyScheduler
{
    public override string Name => "S1";

    protected override int LoadLocksUsed(EquipmentSnapshot s) => s.LoadLocks.Length;

    // A broken chamber counts only while a wafer is in it. Otherwise that wafer would use up a place
    // that belongs to the healthy chambers.
    protected override bool MayLoad(EquipmentSnapshot s) =>
        s.Chambers.Any(c => c.Usable) &&
        s.Inside.Count() < s.Chambers.Count(c => c.Usable || c.Wafer is not null) + s.LoadLocks.Length - 1;

    // While a chamber holds a wafer, one load lock stays free of unprocessed wafers. If they all had one,
    // no chamber could unload and no load lock could empty. A wafer on its way to a chamber needs no rule:
    // the load lock it came from is reserved until it arrives.
    protected override bool MayEnterLoadLock(EquipmentSnapshot s) =>
        s.Chambers.All(c => c.Wafer is null) ||
        s.LoadLocks.Count(l => l.Wafer is { NeedsProcess: true }) + 1 < s.LoadLocks.Length;
}
