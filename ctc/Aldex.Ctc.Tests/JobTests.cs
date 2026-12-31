using Aldex.Ctc.Jobs;
using Aldex.Ctc.Scheduling;
using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>JOB-01 carrier mapping, JOB-02 job control.</summary>
public class JobTests
{
    private readonly List<JobEvent> _events = [];
    private readonly JobManager _jobs;
    private bool _alarm;

    public JobTests()
    {
        _jobs = new JobManager(recipe => recipe == "ALD", () => _alarm);
        _jobs.Changed += _events.Add;
    }

    [Fact]
    public void Carrier_GoesThroughItsStatesInOrder()
    {
        var carrier = new Carrier("FOUP1");
        Assert.Equal(CarrierState.NotPresent, carrier.State);
        Assert.Throws<InvalidOperationException>(carrier.Dock);
        carrier.Place();
        Assert.Equal(CarrierState.Placed, carrier.State);
        carrier.Dock();
        Assert.Equal(CarrierState.Docked, carrier.State);
        Assert.Throws<InvalidOperationException>(carrier.Confirm);
        Assert.Equal(MappingOutcome.Mapped, carrier.OnMapping(AllPresent()));
        Assert.Equal(CarrierState.Mapped, carrier.State);
        carrier.StartProcess();
        Assert.Equal(CarrierState.InProcess, carrier.State);
        Assert.Throws<InvalidOperationException>(carrier.Undock);
        carrier.FinishProcess();
        Assert.Equal(CarrierState.Complete, carrier.State);
        carrier.Undock();
        Assert.Equal(CarrierState.ReadyToUnload, carrier.State);
        carrier.Remove();
        Assert.Equal(CarrierState.NotPresent, carrier.State);
        Assert.Empty(carrier.Slots);
    }

    [Fact]
    public void Mapping_DoubleAndCrossSlotsAreExcluded()
    {
        var slots = AllPresent();
        slots[1] = SlotState.DoubleSlot;
        slots[2] = SlotState.CrossSlot;
        slots[3] = SlotState.Empty;
        AddMappedCarrier(_jobs, "FOUP1", slots);

        Assert.True(_jobs.CreateProcessJob("PJ1", "FOUP1", "ALD", [1, 2, 3, 4, 5]).Accepted);

        Assert.Equal([1, 5], _jobs.Find("PJ1")!.Wafers.Select(w => w.Slot));
    }

    [Fact]
    public void Mapping_WaferIdIsCarrierAndSlot()
    {
        var sim = new EquipmentSim(new ReservingScheduler());
        var ids = sim.Job.Wafers.Select(w => w.Wafer.Id).ToList();
        Assert.Equal("FOUP1-01", ids[0]);
        Assert.Equal("FOUP1-25", ids[24]);
        Assert.Equal(25, ids.Distinct().Count());

        sim.RunToEnd();

        Assert.Equal(ids, sim.Job.Wafers.Select(w => w.Wafer.Id));
        Assert.All(sim.Job.Wafers, w => Assert.Equal($"FOUP1-{w.Slot:00}", w.Wafer.Id));
    }

    [Fact]
    public void Mapping_SensorErrorIsRetriedOnceThenHolds()
    {
        var recovers = DockedCarrier("A");
        Assert.Equal(MappingOutcome.MapAgain, recovers.OnMapping(null));
        Assert.Equal(CarrierState.Docked, recovers.State);
        Assert.Equal(MappingOutcome.Mapped, recovers.OnMapping(AllPresent()));

        var broken = DockedCarrier("B");
        Assert.Equal(MappingOutcome.MapAgain, broken.OnMapping(null));
        Assert.Equal(MappingOutcome.Hold, broken.OnMapping(null));
        Assert.Equal(CarrierState.Hold, broken.State);
        Assert.Throws<InvalidOperationException>(() => broken.OnMapping(AllPresent()));

        // Taken away and placed again, it starts over.
        broken.Remove();
        broken.Place();
        broken.Dock();
        Assert.Equal(MappingOutcome.MapAgain, broken.OnMapping(null));
    }

    [Fact]
    public void Mapping_WithTheWrongNumberOfSlotsIsASensorError()
    {
        Assert.Equal(MappingOutcome.MapAgain, DockedCarrier("A").OnMapping([SlotState.Present]));
    }

    [Fact]
    public void Create_UnknownRecipeIsRejected()
    {
        AddMappedCarrier(_jobs, "FOUP1");
        AssertRejected("UNKNOWN_RECIPE", _jobs.CreateProcessJob("PJ1", "FOUP1", "nope"));
        Assert.Null(_jobs.Find("PJ1"));
    }

    [Fact]
    public void Create_CarrierInUseIsRejected()
    {
        AddMappedCarrier(_jobs, "FOUP1");
        Assert.True(_jobs.CreateProcessJob("PJ1", "FOUP1", "ALD", [1]).Accepted);
        AssertRejected("CARRIER_IN_USE", _jobs.CreateProcessJob("PJ2", "FOUP1", "ALD", [2]));
    }

    [Fact]
    public void Create_RejectsWhatCannotRun()
    {
        _jobs.AddCarrier(DockedCarrier("DOCKED"));
        AddMappedCarrier(_jobs, "EMPTY", new SlotState[Carrier.SlotCount]);
        AddMappedCarrier(_jobs, "FOUP1");
        AssertRejected("UNKNOWN_CARRIER", _jobs.CreateProcessJob("PJ1", "nope", "ALD"));
        AssertRejected("CARRIER_NOT_MAPPED", _jobs.CreateProcessJob("PJ1", "DOCKED", "ALD"));
        AssertRejected("NO_WAFER", _jobs.CreateProcessJob("PJ1", "EMPTY", "ALD"));
        AssertRejected("BAD_SLOT", _jobs.CreateProcessJob("PJ1", "FOUP1", "ALD", [26]));
        AssertRejected("UNKNOWN_JOB", _jobs.CreateControlJob("CJ1", "PJ1"));
        AssertRejected("UNKNOWN_JOB", _jobs.CreateControlJob("CJ1"));

        Assert.True(_jobs.CreateProcessJob("PJ1", "FOUP1", "ALD").Accepted);
        AssertRejected("DUPLICATE_ID", _jobs.CreateProcessJob("PJ1", "FOUP1", "ALD"));
        AssertRejected("JOB_IN_USE", _jobs.CreateControlJob("CJ1", "PJ1", "PJ1"));
        Assert.True(_jobs.CreateControlJob("CJ1", "PJ1").Accepted);
        AssertRejected("DUPLICATE_ID", _jobs.CreateControlJob("CJ1", "PJ1"));
        AssertRejected("JOB_IN_USE", _jobs.CreateControlJob("CJ2", "PJ1"));
    }

    [Fact]
    public void Start_WaitsForTheHostToConfirmTheSlotMap()
    {
        AddMappedCarrier(_jobs, "FOUP1");
        _jobs.CreateProcessJob("PJ1", "FOUP1", "ALD");
        _jobs.CreateControlJob("CJ1", "PJ1");
        AssertRejected("NOT_READY", _jobs.Start("CJ1"));
        AssertRejected("UNKNOWN_JOB", _jobs.Start("nope"));

        _jobs.ConfirmCarrier("FOUP1");
        Assert.True(_jobs.Start("CJ1").Accepted);

        Assert.Equal(CarrierState.InProcess, _jobs.Find("PJ1")!.Carrier.State);
        Assert.Equal(
            [
                new JobEvent("PJ1", JobState.Queued, JobState.SettingUp),
                new JobEvent("PJ1", JobState.SettingUp, JobState.WaitingForStart),
                new JobEvent("PJ1", JobState.WaitingForStart, JobState.Processing),
            ],
            _events);
    }

    [Fact]
    public void Start_IsRejectedWhileAnAlarmIsActive()
    {
        ReadyJob("1");
        _alarm = true;
        AssertRejected("JOB-START-NG", _jobs.Start("CJ1"));
        Assert.Equal(JobState.WaitingForStart, _jobs.Find("PJ1")!.State);

        _alarm = false;
        Assert.True(_jobs.Start("CJ1").Accepted);
        Assert.True(_jobs.Pause("CJ1").Accepted);
        _alarm = true;
        AssertRejected("JOB-START-NG", _jobs.Resume("CJ1"));
        Assert.Equal(JobState.Paused, _jobs.Find("PJ1")!.State);
    }

    [Fact]
    public void Start_OnlyOneControlJobRuns()
    {
        ReadyJob("1");
        ReadyJob("2");
        Assert.True(_jobs.Start("CJ1").Accepted);
        AssertRejected("JOB_RUNNING", _jobs.Start("CJ2"));
        AssertRejected("NOT_READY", _jobs.Start("CJ1"));
        AssertRejected("NOT_RUNNING", _jobs.Pause("CJ2"));
    }

    [Fact]
    public void ControlJob_RunsItsProcessJobsInOrder()
    {
        foreach (var n in new[] { "1", "2" })
        {
            AddMappedCarrier(_jobs, "FOUP" + n);
            _jobs.CreateProcessJob("PJ" + n, "FOUP" + n, "ALD", [1]);
            _jobs.ConfirmCarrier("FOUP" + n);
        }
        _jobs.CreateControlJob("CJ1", "PJ2", "PJ1");
        _jobs.Start("CJ1");
        Assert.Equal("PJ2", _jobs.Active!.Id);
        Assert.Equal(JobState.Queued, _jobs.Find("PJ1")!.State);

        ProcessOne("FOUP2-01");
        Assert.Equal(JobState.ProcessComplete, _jobs.Find("PJ2")!.State);
        Assert.Equal(CarrierState.Complete, _jobs.Find("PJ2")!.Carrier.State);
        Assert.Equal("PJ1", _jobs.Active!.Id);

        ProcessOne("FOUP1-01");
        Assert.Null(_jobs.Active);
        Assert.Null(_jobs.RunningControlJob);
    }

    [Fact]
    public void Pause_LoadsNoNewWaferUntilResume()
    {
        var sim = new EquipmentSim(new ReservingScheduler());
        sim.RunUntil(() => sim.Job.HomeCount == 3);
        Assert.True(sim.Jobs.Pause("CJ1").Accepted);
        sim.RunUntil(() => !sim.Controller.Snapshot.Inside.Any());
        var home = sim.Job.HomeCount;
        sim.RunUntil(() => false, sim.Now.TotalSeconds + 300);
        Assert.Equal(home, sim.Job.HomeCount);
        Assert.InRange(home, 4, 24);
        Assert.Empty(sim.Alarms); // paused is not stuck

        Assert.True(sim.Jobs.Resume("CJ1").Accepted);
        sim.RunToEnd();
        Assert.Equal(JobState.ProcessComplete, sim.Job.State);
        Assert.All(sim.Job.Wafers, w => Assert.Equal(WaferResult.Complete, w.Wafer.Result));
    }

    [Fact]
    public void Stop_FinishesWafersInProcess()
    {
        var sim = new EquipmentSim(new ReservingScheduler());
        sim.RunUntil(() => sim.Job.HomeCount == 3);
        var inside = sim.Controller.Snapshot.Inside.Select(w => w.Id).ToHashSet();
        Assert.NotEmpty(inside);

        Assert.True(sim.Jobs.Stop("CJ1").Accepted);
        Assert.Equal(JobState.Stopping, sim.Job.State);
        sim.RunToEnd();

        Assert.Equal(JobState.Stopped, sim.Job.State);
        Assert.Equal(3 + inside.Count, sim.Job.Wafers.Count(w => w.Wafer.Result == WaferResult.Complete));
        Assert.All(sim.Job.Wafers.Skip(3 + inside.Count), w => Assert.Equal(WaferResult.NotProcessed, w.Wafer.Result));
    }

    // TC-08 of the PMC spec: 2 PARTIAL, 23 NOT PROCESSED, everything back in the carrier.
    [Fact]
    public void Abort_ReturnsEveryWaferToItsSlot()
    {
        var sim = new EquipmentSim(new ReservingScheduler());
        sim.RunUntil(() => Enumerable.Range(0, 3).Count(sim.InAld) == 2);
        Assert.Equal(0, sim.Job.HomeCount);

        Assert.True(sim.Jobs.Abort("CJ1").Accepted);
        Assert.Equal(JobState.Aborting, sim.Job.State);
        sim.RunToEnd();

        Assert.Equal(JobState.Aborted, sim.Job.State);
        Assert.Equal(25, sim.Job.HomeCount);
        Assert.Empty(sim.Controller.Snapshot.Inside);
        Assert.Equal(2, sim.Job.Wafers.Count(w => w.Wafer.Result == WaferResult.Partial));
        Assert.Equal(23, sim.Job.Wafers.Count(w => w.Wafer.Result == WaferResult.NotProcessed));
        Assert.Contains(sim.Job.Wafers, w => w.Wafer is { Result: WaferResult.Partial, Cycles: > 0 and < 40 });
        Assert.Empty(sim.Alarms);
    }

    // The wafer may be on a robot, in the aligner or in a load lock when ABORT comes.
    [Fact]
    public void Abort_AtAnyMomentBringsEveryWaferHome()
    {
        for (var second = 0; second < 400; second++)
        {
            var sim = new EquipmentSim(new ReservingScheduler());
            var at = second;
            sim.RunUntil(() => sim.Now.TotalSeconds >= at, at);
            Assert.True(sim.Jobs.Abort("CJ1").Accepted);
            sim.RunToEnd();
            Assert.Equal(JobState.Aborted, sim.Job.State);
            Assert.All(sim.Job.Wafers, w => Assert.NotEqual(WaferResult.None, w.Wafer.Result));
            Assert.Empty(sim.Controller.Snapshot.Inside);
            Assert.Empty(sim.Alarms);
        }
    }

    [Fact]
    public void Abort_BeforeStartEndsAtOnceAndFreesTheCarrier()
    {
        ReadyJob("1");
        Assert.True(_jobs.Abort("CJ1").Accepted);
        Assert.Equal(JobState.Aborted, _jobs.Find("PJ1")!.State);
        AssertRejected("NOT_RUNNING", _jobs.Abort("CJ1"));
        Assert.True(_jobs.CreateProcessJob("PJ2", "FOUP1", "ALD").Accepted);
    }

    [Fact]
    public void Stop_BetweenTwoProcessJobsEndsTheControlJob()
    {
        foreach (var n in new[] { "1", "2" })
        {
            AddMappedCarrier(_jobs, "FOUP" + n);
            _jobs.CreateProcessJob("PJ" + n, "FOUP" + n, "ALD", [1]);
        }
        _jobs.CreateControlJob("CJ1", "PJ1", "PJ2");
        _jobs.ConfirmCarrier("FOUP1"); // the second one is not confirmed
        _jobs.Start("CJ1");
        ProcessOne("FOUP1-01");
        Assert.Equal(JobState.SettingUp, _jobs.Find("PJ2")!.State);

        Assert.True(_jobs.Stop("CJ1").Accepted);

        Assert.Equal(JobState.Stopped, _jobs.Find("PJ2")!.State);
        Assert.Null(_jobs.RunningControlJob);
        ReadyJob("3");
        Assert.True(_jobs.Start("CJ3").Accepted);
    }

    [Fact]
    public void Carrier_UnusedOneCanLeaveAndComeBack()
    {
        ReadyJob("1");
        var carrier = _jobs.Find("PJ1")!.Carrier;
        carrier.Undock();
        AssertRejected("NOT_READY", _jobs.Start("CJ1")); // its wafers are not there any more
        Assert.True(_jobs.Abort("CJ1").Accepted);
        carrier.Remove();

        AddMappedCarrier(_jobs, "FOUP1");
        Assert.True(_jobs.CreateProcessJob("PJ2", "FOUP1", "ALD").Accepted);
        var twice = Assert.Throws<InvalidOperationException>(() => AddMappedCarrier(_jobs, "FOUP1"));
        Assert.Contains("FOUP1", twice.Message);
    }

    [Fact]
    public void Confirm_ForAWrongCarrierIsRejected()
    {
        _jobs.AddCarrier(DockedCarrier("DOCKED"));
        AssertRejected("UNKNOWN_CARRIER", _jobs.ConfirmCarrier("nope"));
        AssertRejected("CARRIER_NOT_MAPPED", _jobs.ConfirmCarrier("DOCKED"));
    }

    internal static void AddMappedCarrier(JobManager jobs, string id, SlotState[]? slots = null)
    {
        var carrier = DockedCarrier(id);
        Assert.Equal(MappingOutcome.Mapped, carrier.OnMapping(slots ?? AllPresent()));
        jobs.AddCarrier(carrier);
    }

    private static Carrier DockedCarrier(string id)
    {
        var carrier = new Carrier(id);
        carrier.Place();
        carrier.Dock();
        return carrier;
    }

    private static SlotState[] AllPresent() => [.. Enumerable.Repeat(SlotState.Present, Carrier.SlotCount)];

    private static void AssertRejected(string reason, Module.CommandReply reply)
    {
        Assert.False(reply.Accepted);
        Assert.Equal(reason, reply.Reason);
    }

    private void ReadyJob(string n)
    {
        AddMappedCarrier(_jobs, "FOUP" + n);
        Assert.True(_jobs.CreateProcessJob("PJ" + n, "FOUP" + n, "ALD").Accepted);
        Assert.True(_jobs.CreateControlJob("CJ" + n, "PJ" + n).Accepted);
        _jobs.ConfirmCarrier("FOUP" + n);
    }

    private void ProcessOne(string wafer)
    {
        Assert.Equal(wafer, Assert.Single(_jobs.Loadable).Id);
        _jobs.OnLoaded(wafer);
        Assert.Empty(_jobs.Loadable);
        _jobs.OnReturned(new Wafer(wafer, WaferResult.Complete, 40));
    }
}
