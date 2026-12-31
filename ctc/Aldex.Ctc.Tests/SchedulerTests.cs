using Aldex.Ctc.Jobs;
using Aldex.Ctc.Scheduling;
using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>SCH-01 strategies, SCH-02 deadlock prevention.</summary>
public class SchedulerTests
{
    private static readonly Wafer Done = new("done", WaferResult.Complete, 40);

    [Fact]
    public void Decide_DoesNotChangeTheSnapshot()
    {
        var snapshot = Waiting(EquipmentSnapshot.Empty(2, 3), 5)
            .With(0, new LoadLock(LoadLockPhase.Vacuum, new Wafer("next")))
            .With(1, new Chamber(ChamberPhase.Done, true, Done));
        var before = Text(snapshot);
        foreach (var strategy in new IScheduler[] { new FifoScheduler(), new ReservingScheduler() })
        {
            var first = strategy.Decide(snapshot);
            Assert.NotEmpty(first);
            Assert.All(first, a => Assert.NotEmpty(a.Reason));
            Assert.Equal(first, strategy.Decide(snapshot));
            Assert.Equal(before, Text(snapshot));
        }
    }

    [Fact]
    public void Decide_LogsTheReasonOfEveryAction()
    {
        var sim = new EquipmentSim(new ReservingScheduler(), wafers: 1);
        sim.RunToEnd();
        // LP-AL-LL-PM-LL-LP is five moves.
        Assert.Equal(5, sim.Log.Count(l => l.Contains(" -> ")));
        Assert.All(sim.Log, l => Assert.StartsWith("S1 ", l));
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public void Decide_FallsBackToS1WhenAStrategyThrows(bool throws)
    {
        var sim = new EquipmentSim(new BadScheduler(throws), wafers: 3);
        sim.RunToEnd();
        Assert.Equal(JobState.ProcessComplete, sim.Job.State);
        Assert.NotEmpty(sim.Alarms);
        Assert.All(sim.Alarms, a => Assert.Equal(("SCH-FB-01", AlarmSeverity.Warning), (a.Code, a.Severity)));
    }

    [Fact]
    public void Pick_NeedsAReservedDestination()
    {
        var full = EquipmentSnapshot.Empty(2, 1)
            .With(0, new LoadLock(LoadLockPhase.Vacuum, new Wafer("next")))
            .With(0, new Chamber(ChamberPhase.Processing, true, new Wafer("inside")));
        Assert.DoesNotContain(new ReservingScheduler().Decide(full), a => a is MoveWafer);

        var free = full.With(0, new Chamber());
        var pick = Assert.Single(new ReservingScheduler().Decide(free).OfType<MoveWafer>());
        Assert.Equal((Station.LoadLock(0), Station.Chamber(0)), (pick.From, pick.To));

        // While the robot is on its way, both ends are taken.
        var moving = free.Start(pick);
        Assert.True(moving.IsReserved(Station.Chamber(0)));
        Assert.True(moving.IsReserved(Station.LoadLock(0)));
        Assert.Throws<InvalidOperationException>(() => moving.Start(new VentLoadLock(0, "")));
        Assert.False(moving.FinishMove(Robot.Vtm).IsReserved(Station.Chamber(0)));
    }

    [Fact]
    public void Start_RefusesMovesTheEquipmentCannotDo()
    {
        var raw = new Wafer("raw");
        var s = EquipmentSnapshot.Empty(2, 2)
            .With(0, new LoadLock(LoadLockPhase.Vacuum, raw))
            .With(1, new LoadLock(LoadLockPhase.Vacuum))
            .With(0, new Chamber(ChamberPhase.Idle, false))
            .With(1, new Chamber(ChamberPhase.Processing, true, raw));
        AssertRefused(s, Robot.Vtm, Station.LoadLock(0), Station.Chamber(0)); // disabled
        AssertRefused(s, Robot.Vtm, Station.LoadLock(0), Station.Chamber(1)); // full
        AssertRefused(s, Robot.Vtm, Station.Chamber(1), Station.LoadLock(1)); // still processing
        AssertRefused(s, Robot.Atm, Station.LoadLock(0), Station.LoadPort); // in vacuum
        AssertRefused(s, Robot.Vtm, Station.LoadLock(0), Station.LoadPort); // out of reach

        static void AssertRefused(EquipmentSnapshot s, Robot robot, Station from, Station to) =>
            Assert.Throws<InvalidOperationException>(() => s.Start(new MoveWafer(robot, "raw", from, to, "")));
    }

    [Theory]
    [InlineData(2, 3)]
    [InlineData(2, 1)]
    [InlineData(1, 3)]
    [InlineData(1, 1)]
    public void Load_IsLimitedByWip(int loadLocks, int chambers)
    {
        // Slow chambers, so wafers pile up as far as the scheduler lets them.
        var sim = new EquipmentSim(new ReservingScheduler(), 25, loadLocks, chambers) { ProcessTime = () => 1000 };
        sim.RunToEnd();
        Assert.Equal(JobState.ProcessComplete, sim.Job.State);
        Assert.InRange(sim.MaxInside, 1, chambers + loadLocks - 1);
        if (loadLocks == 2) Assert.Equal(chambers + 1, sim.MaxInside);
        Assert.Empty(sim.Alarms);
    }

    [Fact]
    public void Load_KeepsOneLoadLockForUnloading()
    {
        var aligned = EquipmentSnapshot.Empty(2, 3) with { Aligner = new Aligner(new Wafer("aligned"), true) };
        var oneInbound = aligned.With(0, new LoadLock(LoadLockPhase.Vacuum, new Wafer("inbound")));
        Assert.Contains(new ReservingScheduler().Decide(oneInbound), a => a is MoveWafer { To.Kind: StationKind.LoadLock });

        var pmHolds = oneInbound.With(0, new Chamber(ChamberPhase.Processing, true, new Wafer("inside")));
        Assert.DoesNotContain(new ReservingScheduler().Decide(pmHolds), a => a is MoveWafer { To.Kind: StationKind.LoadLock });
    }

    [Fact]
    public void Load_WafersStuckInBlockedChambersDoNotStarveTheOthers()
    {
        var stuck = new Chamber(ChamberPhase.Blocked, false, new Wafer("stuck", WaferResult.CompleteWithAlarm));
        var snapshot = Waiting(EquipmentSnapshot.Empty(2, 3), 1).With(0, stuck).With(1, stuck);
        Assert.Contains(new ReservingScheduler().Decide(snapshot), a => a is MoveWafer { From.Kind: StationKind.LoadPort });
    }

    [Fact]
    public void LoadLock_StaysInVacuumForAWaferThatWaitsToLeave()
    {
        // The robot is busy, so the finished wafer in PM1 cannot be picked yet.
        var snapshot = Waiting(EquipmentSnapshot.Empty(2, 3), 5)
            .With(0, new LoadLock(LoadLockPhase.Vacuum))
            .With(1, new LoadLock(LoadLockPhase.Vacuum))
            .With(0, new Chamber(ChamberPhase.Done, true, Done)) with
        {
            Vtm = new Transfer(Robot.Vtm, new Wafer("moving"), Station.LoadLock(1), Station.Chamber(1)),
        };
        Assert.DoesNotContain(new ReservingScheduler().Decide(snapshot), a => a is VentLoadLock);
        // With nothing to unload, the same load lock goes back for the next wafer.
        Assert.Contains(new ReservingScheduler().Decide(snapshot.With(0, new Chamber())), a => a is VentLoadLock { Index: 0 });
    }

    // TC-11 of the PMC spec: two chambers fail during the job.
    [Fact]
    public void Load_TwoFailedChambersDoNotDeadlock()
    {
        var sim = new EquipmentSim(new ReservingScheduler());
        sim.At(200, () => sim.Fail(0));
        sim.At(250, () => sim.Fail(1));
        sim.Check = s =>
        {
            if (s.Chambers.Any(c => c.Wafer is not null))
            {
                Assert.Contains(s.LoadLocks, l => l.Wafer is not { NeedsProcess: true });
            }
        };
        sim.RunToEnd();
        Assert.Equal(JobState.ProcessComplete, sim.Job.State);
        Assert.Equal(25, sim.Job.HomeCount);
        Assert.Empty(sim.Alarms);
    }

    // TC-02 of the PMC spec: S0 fills its only load lock while every chamber waits to unload.
    [Fact]
    public void Stall_Over30SecondsRaisesDeadlockAlarm()
    {
        var sim = new EquipmentSim(new FifoScheduler());
        TimeSpan? stuckAt = null;
        sim.Check = s => stuckAt = s.IsBusy ? null : stuckAt ?? sim.Now;
        sim.RunUntil(() => sim.Alarms.Count > 0, 2000);

        var alarm = Assert.Single(sim.Alarms);
        Assert.Equal(("SCH-DL-01", AlarmSeverity.Alarm), (alarm.Code, alarm.Severity));
        Assert.InRange((sim.Now - stuckAt!.Value).TotalSeconds, 30.001, 40);
        Assert.Equal(3, alarm.Snapshot.Chambers.Count(c => c.Phase == ChamberPhase.Done));
        Assert.Equal(JobState.Paused, sim.Job.State); // JOB HOLD

        sim.RunUntil(() => false, sim.Now.TotalSeconds + 300);
        Assert.Single(sim.Alarms); // reported once
    }

    [Fact]
    public void Stall_CausedByAnAlarmIsNotADeadlock()
    {
        var sim = new EquipmentSim(new ReservingScheduler());
        foreach (var chamber in new[] { 0, 1, 2 }) sim.At(200, () => sim.Hold(chamber));
        sim.RunUntil(() => false, 1000);

        var alarm = Assert.Single(sim.Alarms);
        Assert.Equal(("SCH-WO-01", AlarmSeverity.Warning), (alarm.Code, alarm.Severity));
        Assert.Equal(JobState.Processing, sim.Job.State);

        foreach (var chamber in new[] { 0, 1, 2 }) sim.Repair(chamber);
        sim.RunToEnd();
        Assert.Equal(JobState.ProcessComplete, sim.Job.State);
        Assert.Single(sim.Alarms);
    }

    [Fact]
    public void Stall_ThatIsStillThereAfterTheRepairIsADeadlock()
    {
        var sim = new EquipmentSim(new FifoScheduler());
        sim.At(200, () => sim.Hold(0)); // PM1 waits to unload, and S0 is about to deadlock
        sim.RunUntil(() => sim.Alarms.Count > 0, 2000);
        Assert.Equal("SCH-WO-01", Assert.Single(sim.Alarms).Code);

        sim.Repair(0);
        sim.RunUntil(() => false, sim.Now.TotalSeconds + 100);
        Assert.Equal(["SCH-WO-01", "SCH-DL-01"], sim.Alarms.Select(a => a.Code));
    }

    // E3, target 0 deadlocks. The seed of a failure is in the message.
    [Fact]
    public void Random_10000ScenariosNeverDeadlock()
    {
        for (var seed = 0; seed < 10_000; seed++)
        {
            var random = new Random(seed);
            var chambers = random.Next(1, 5);
            var loadLocks = random.Next(1, 3);
            var sim = new EquipmentSim(new ReservingScheduler(), random.Next(1, 13), loadLocks, chambers)
            {
                ProcessTime = () => random.Next(1, 300),
            };
            for (var n = random.Next(0, 4); n > 0; n--)
            {
                var chamber = random.Next(chambers);
                var at = random.Next(0, 1000);
                if (random.Next(2) == 0) sim.At(at, () => sim.Fail(chamber));
                else sim.At(at, () => sim.Hold(chamber));
                // Always repaired in the end, or a job could wait forever for the operator.
                sim.At(at + random.Next(1, 500), () => sim.Repair(chamber));
            }
            sim.RunToEnd();
            Assert.True(sim.Job.State == JobState.ProcessComplete, $"seed {seed}: {sim.Job.State}\n{Text(sim.Controller.Snapshot)}");
            Assert.True(sim.Alarms.All(a => a.Code == "SCH-WO-01"), $"seed {seed}: {string.Join(", ", sim.Alarms.Select(a => a.Code))}");
            Assert.True(sim.MaxInside <= chambers + loadLocks - 1, $"seed {seed}: {sim.MaxInside} wafers inside");
        }
    }

    private static EquipmentSnapshot Waiting(EquipmentSnapshot snapshot, int wafers) =>
        snapshot with { Waiting = [.. Enumerable.Range(1, wafers).Select(n => new Wafer($"W{n}"))] };

    private static string Text(EquipmentSnapshot s) => System.Text.Json.JsonSerializer.Serialize(s);

    /// <summary>Either throws, or asks for something impossible.</summary>
    private sealed class BadScheduler(bool throws) : IScheduler
    {
        public string Name => "BAD";

        public IReadOnlyList<EquipmentAction> Decide(EquipmentSnapshot snapshot) => throws
            ? throw new InvalidDataException("broken strategy")
            : [new MoveWafer(Robot.Vtm, "nobody", Station.LoadLock(0), Station.Chamber(0), "guess")];
    }
}
