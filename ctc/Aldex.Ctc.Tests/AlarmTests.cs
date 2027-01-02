using Aldex.Ctc.Alarms;
using Aldex.Ctc.Jobs;
using Aldex.Ctc.Module;
using Aldex.Ctc.Scheduling;
using Xunit;
using YamlDotNet.Core;

namespace Aldex.Ctc.Tests;

/// <summary>ALM-01 alarm collection.</summary>
public class AlarmTests
{
    private TimeSpan _now;
    private readonly AlarmBook _book;

    // Nothing runs it, so every command to a module is answered with MODULE_OFFLINE.
    private readonly ModuleLink _offline;

    public AlarmTests()
    {
        _book = NewBook(() => _now);
        _offline = new ModuleLink(1, 1, TimeSpan.Zero, TimeSpan.Zero, _book);
    }

    internal static AlarmBook NewBook(Func<TimeSpan>? now = null) =>
        new(AlarmDefinitions.Load(Path.Combine(AppContext.BaseDirectory, "alarms.yaml")), now ?? (() => TimeSpan.Zero));

    private static ModuleAlarm FromPm(
        uint id, string code, long raisedAtMs, AlarmState state = AlarmState.Active, long? clearedAtMs = null, long run = 1) =>
        new("PM1", run, id, "PM1", code, state, "text", 1, raisedAtMs, raisedAtMs, ClearedAtMs: clearedAtMs);

    private IReadOnlyList<AlarmEntry> All => [.. _book.ChangedSince(0).Entries.OrderBy(e => e.Id)];

    private AlarmEntry Get(string code) => All.Single(e => e.Code == code);

    private string Send(int id, string command) =>
        _book.ExecuteAsync(id, command, "kim", _offline, default).GetAwaiter().GetResult() is { Accepted: false } no ? no.Reason : "OK";

    // ALM-01 [3]. The heater breaks, then the temperature is off, then the job is aborted.
    [Fact]
    public void Collect_FirstCauseIsTheRoot()
    {
        _book.Apply(FromPm(1, "PM-TC-02", 1_000));
        _book.Apply(FromPm(2, "PM-HT-01", 2_000));
        _book.Raise("JOB-ABORT", "abort");
        var heater = Get("PM-TC-02");
        Assert.Null(heater.RootId);
        Assert.Equal(heater.Id, Get("PM-HT-01").RootId);
        Assert.Equal(heater.Id, Get("JOB-ABORT").RootId);
    }

    [Fact]
    public void Collect_ClearedAlarmIsNoCauseOfALaterOne()
    {
        _book.Apply(FromPm(1, "PM-TC-02", 1_000, AlarmState.Cleared, 5_000));
        _book.Apply(FromPm(2, "FDC-MP-00", 2_000, AlarmState.Recorded)); // came while it was active
        _book.Apply(FromPm(3, "PM-PD-01", 6_000));
        Assert.Equal(Get("PM-TC-02").Id, Get("FDC-MP-00").RootId);
        Assert.Null(Get("PM-PD-01").RootId);
    }

    // After a reconnect the records come in the order of their last change, here the ACK of the first.
    [Fact]
    public void Collect_RootDoesNotDependOnTheOrderOfArrival()
    {
        _book.Apply(FromPm(2, "PM-HT-01", 2_000));
        _book.Apply(FromPm(3, "PM-PD-01", 3_000));
        _book.Apply(FromPm(1, "PM-TC-02", 1_000, AlarmState.Acked));
        var heater = Get("PM-TC-02");
        Assert.Null(heater.RootId);
        Assert.Equal(heater.Id, Get("PM-HT-01").RootId);
        Assert.Equal(heater.Id, Get("PM-PD-01").RootId);
    }

    [Fact]
    public void Collect_UnknownCodeIsAFault()
    {
        _book.Apply(FromPm(1, "XX-99", 0));
        var alarm = Get("XX-99");
        Assert.Equal(("Unknown Alarm", AlarmGrade.Fault), (alarm.Definition.Name, alarm.Definition.Grade));
        _book.Raise("YY-99", "");
        Assert.Equal(AlarmState.Active, Get("YY-99").State);
    }

    [Theory]
    [InlineData("")]
    [InlineData("A: {name: n, grade: alarm, actions: []}")]
    [InlineData("A: {name: n, grade: bad, actions: [], guide: g}")]
    [InlineData("A: {name: n, grade: alarm, actions: [fly], guide: g}")]
    [InlineData("A: {name: n, grade: -1, actions: [], guide: g}")]
    [InlineData("A: {name: n, grade: alarm, actions: [hold, 7], guide: g}")]
    [InlineData("A: {name: n, grade: alarm, actions: null, guide: g}")]
    [InlineData("A: {name: null, grade: alarm, actions: [], guide: g}")]
    [InlineData("A: {name: n, grade: alarm, actions: [], guide: }")]
    [InlineData("A: null")]
    [InlineData("A: {name: n, grade: alarm, actions: [], guide: g}\nA: {name: n, grade: info, actions: [], guide: g}")]
    public void Definitions_IncompleteFileStopsTheStart(string yaml) =>
        Assert.ThrowsAny<YamlException>(() => AlarmDefinitions.Parse(yaml));

    // ALM-01 [2] for warnings, PMC spec 4.2 for alarms.
    [Fact]
    public void Raise_RepetitionIsCounted()
    {
        _book.Raise("SCH-FB-01", "first");
        _now = TimeSpan.FromMilliseconds(999);
        _book.Raise("SCH-FB-01", "again");
        Assert.Equal((2u, 999L, "first"), (Get("SCH-FB-01").Count, Get("SCH-FB-01").LastAtMs, Get("SCH-FB-01").Text));
        _now = TimeSpan.FromMilliseconds(1_999);
        _book.Raise("SCH-FB-01", "later");
        Assert.Equal(2, All.Count);

        _book.Raise("SCH-DL-01", "");
        _now = TimeSpan.FromHours(1);
        _book.Raise("SCH-DL-01", "");
        Assert.Equal(2u, Get("SCH-DL-01").Count);
    }

    [Fact]
    public void Execute_OwnAlarmGoesFromActiveToAckedToCleared()
    {
        _book.Raise("SCH-DL-01", "");
        var id = Get("SCH-DL-01").Id;
        Assert.Equal("NOT_ACKED", Send(id, "CLEAR"));
        _now = TimeSpan.FromSeconds(1);
        Assert.Equal("OK", Send(id, "ACK"));
        Assert.True(_book.AnyActive);
        Assert.Equal("NOT_ACTIVE", Send(id, "ACK"));
        _now = TimeSpan.FromSeconds(2);
        Assert.Equal("OK", Send(id, "CLEAR"));
        Assert.False(_book.AnyActive);
        Assert.Equal("NOT_ACTIVE", Send(id, "CLEAR"));
        var alarm = Get("SCH-DL-01");
        Assert.Equal((1_000, 2_000, "kim", "kim"), (alarm.AckedAtMs, alarm.ClearedAtMs, alarm.AckedBy, alarm.ClearedBy));
        Assert.Equal("UNKNOWN_ALARM", Send(99, "ACK"));
        Assert.Equal("UNKNOWN_COMMAND", Send(id, "HIDE"));
    }

    // Only the module knows whether the cause is gone, so the copy must not change by itself.
    [Fact]
    public void Execute_AlarmOfAnOfflineModuleStays()
    {
        _book.Apply(FromPm(1, "PM-PD-01", 0));
        Assert.Equal("MODULE_OFFLINE", Send(Get("PM-PD-01").Id, "ACK"));
        Assert.Equal(AlarmState.Active, Get("PM-PD-01").State);
    }

    [Fact]
    public void ChangedSince_GivesEachChangeOnce()
    {
        _book.Apply(FromPm(1, "PM-PD-01", 0));
        var (first, revision) = _book.ChangedSince(0);
        Assert.Single(first);
        Assert.Empty(_book.ChangedSince(revision).Entries);
        _book.Apply(FromPm(1, "PM-PD-01", 0)); // the same again
        Assert.Empty(_book.ChangedSince(revision).Entries);
        _book.Apply(FromPm(1, "PM-PD-01", 0, AlarmState.Acked));
        var changed = Assert.Single(_book.ChangedSince(revision).Entries);
        Assert.Equal((first[0].Id, AlarmState.Acked), (changed.Id, changed.State));
    }

    // Otherwise the MMI would keep showing the alarm as active.
    [Fact]
    public void ChangedSince_FullHistoryKeepsTheAlarmThatWasJustClosed()
    {
        _book.Raise("SCH-DL-01", "the oldest, active");
        for (var i = 0; i < 9_999; i++)
        {
            _now += TimeSpan.FromSeconds(1);
            _book.Raise("SCH-FB-01", "recorded");
        }
        var (all, revision) = _book.ChangedSince(0);
        Assert.Equal(10_000, all.Count);
        var id = Get("SCH-DL-01").Id;
        Assert.Equal("OK", Send(id, "ACK"));
        Assert.Equal("OK", Send(id, "CLEAR"));

        _now += TimeSpan.FromSeconds(1);
        _book.Raise("SCH-FB-01", "one more");

        Assert.Contains(_book.ChangedSince(revision).Entries, e => e.Id == id && e.State == AlarmState.Cleared);
        Assert.Equal(10_000, All.Count);
    }

    [Fact]
    public void Sync_SameModuleAgainChangesNothing()
    {
        _book.Apply(FromPm(1, "PM-PD-01", 0));
        var revision = _book.ChangedSince(0).Revision;
        _book.BeginSync();
        _book.Apply(FromPm(1, "PM-PD-01", 0));
        _book.EndSync("PM1");
        Assert.Empty(_book.ChangedSince(revision).Entries);
        Assert.True(_book.AnyActive);
    }

    // Nobody could ever clear the alarms of a process that is gone, and no job would start again.
    [Fact]
    public void Sync_AlarmsOfARestartedModuleAreClosed()
    {
        _book.Apply(FromPm(1, "PM-PD-01", 0));
        _book.Apply(FromPm(2, "PM-GI-01", 9_000));
        _book.BeginSync();
        Assert.True(_book.AnyActive);
        _book.Apply(FromPm(3, "PM-LK-01", 9_500, run: 2));
        _book.EndSync("PM1");
        Assert.Equal(("MODULE-RESTART", AlarmState.Cleared), (Get("PM-PD-01").ClearedBy, Get("PM-PD-01").State));
        Assert.Equal(("MODULE-RESTART", AlarmState.Cleared), (Get("PM-GI-01").ClearedBy, Get("PM-GI-01").State));
        Assert.Equal(AlarmState.Active, Get("PM-LK-01").State);
        Assert.Null(Get("PM-LK-01").RootId);
        Assert.Equal("NOT_ACTIVE", Send(Get("PM-PD-01").Id, "ACK"));
    }

    // The same fault in a second run of the simulation gives the same number, code and time.
    [Fact]
    public void Sync_SameAlarmOfARestartedModuleIsANewOne()
    {
        _book.Apply(FromPm(1, "PM-PD-01", 0));
        _book.BeginSync();
        _book.Apply(FromPm(1, "PM-PD-01", 0, run: 2));
        _book.EndSync("PM1");
        Assert.Equal([AlarmState.Cleared, AlarmState.Active], All.Select(e => e.State));
        Assert.Equal("MODULE-RESTART", All[0].ClearedBy);
    }

    // PMC spec 4.2 and TC-09, with an alarm of a module and with one of the scheduler.
    [Fact]
    public void Jobs_DoNotStartOrResumeWhileAnAlarmIsActive()
    {
        var jobs = new JobManager(_ => true, () => _book.AnyActive);
        JobTests.AddMappedCarrier(jobs, "FOUP1");
        Assert.True(jobs.CreateProcessJob("PJ1", "FOUP1", "R").Accepted);
        Assert.True(jobs.CreateControlJob("CJ1", "PJ1").Accepted);
        jobs.ConfirmCarrier("FOUP1");
        var controller = new EquipmentController(jobs, new StuckScheduler(), 1, 1);
        controller.AlarmRaised += a => _book.Raise(a.Code, a.Text);

        _book.Apply(FromPm(1, "PM-PD-01", 0));
        Assert.Equal("JOB-START-NG", jobs.Start("CJ1").Reason);
        _book.Apply(FromPm(1, "PM-PD-01", 0, AlarmState.Cleared, 1_000));
        Assert.True(jobs.Start("CJ1").Accepted);

        controller.Step(TimeSpan.Zero);
        controller.Step(TimeSpan.FromSeconds(31));
        var id = Get("SCH-DL-01").Id;
        Assert.Equal("JOB-START-NG", jobs.Resume("CJ1").Reason);
        Assert.Equal("OK", Send(id, "ACK"));
        Assert.Equal("JOB-START-NG", jobs.Resume("CJ1").Reason);
        Assert.Equal("OK", Send(id, "CLEAR"));
        Assert.True(jobs.Resume("CJ1").Accepted);
    }

    private sealed class StuckScheduler : IScheduler
    {
        public string Name => "stuck";

        public IReadOnlyList<EquipmentAction> Decide(EquipmentSnapshot snapshot) => [];
    }
}
