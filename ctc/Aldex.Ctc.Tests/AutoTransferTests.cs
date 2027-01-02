using Aldex.Ctc.Alarms;
using Aldex.Ctc.Jobs;
using Aldex.Ctc.Module;
using Aldex.Ctc.Scheduling;
using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>JOB-02 and SCH-01 on the commands and sensors of the Module.</summary>
public class AutoTransferTests
{
    private const double Tick = 0.5;

    private readonly AlarmBook _alarms = AlarmTests.NewBook();
    private readonly List<string> _log = [];
    private readonly AutoTransfer _transfer;
    private FakeModule _module = new();
    private double _now;

    public AutoTransferTests() => _transfer = new AutoTransfer(_alarms, "R", 295, _log.Add);

    /// <summary>Whether a command reaches the module.</summary>
    private Func<bool> Delivered { get; set; } = () => true;

    private IEnumerable<WaferResult> Results => _transfer.Wafers.Select(w => w.Wafer.Result);

    private IEnumerable<string> ActiveAlarms => _alarms.ChangedSince(0).Entries.Where(a => a.IsActive).Select(a => a.Code);

    private IEnumerable<string> AllAlarms => _alarms.ChangedSince(0).Entries.Select(a => a.Code);

    [Fact]
    public void Start_TakesEveryWaferThroughTheChamberAndHome()
    {
        Command("START 1-4");
        RunToEnd();
        Assert.Equal(new JobStatus("PJ1", "ProcessComplete", 4, 4), _transfer.Job);
        Assert.All(Results, r => Assert.Equal(WaferResult.Complete, r));
        AssertEverythingHome();
        Assert.Equal(4, _module.Accepted.Count(c => c == "RUN"));
        Assert.Contains("MOVE LP1 LLA", _module.Accepted);
        Assert.Contains("MOVE LP4 LLB", _module.Accepted); // both load locks are used
        Assert.Empty(_module.Refused);
        Assert.Empty(AllAlarms);

        Command("START 25"); // a load lock may still be in vacuum
        RunToEnd();
        Assert.Equal(new JobStatus("PJ2", "ProcessComplete", 1, 1), _transfer.Job);
        Assert.Equal("FOUP2-25", _transfer.Wafers.Single().Wafer.Id);
        AssertEverythingHome();
    }

    [Theory]
    [InlineData("START 0", "BAD_SLOT")]
    [InlineData("START 26", "BAD_SLOT")]
    [InlineData("START 3-1", "BAD_SLOT")]
    [InlineData("START 1-2-3", "BAD_SLOT")]
    [InlineData("START x", "BAD_SLOT")]
    [InlineData("START 1 2", "UNKNOWN_COMMAND")]
    [InlineData("GO", "UNKNOWN_COMMAND")]
    [InlineData("PAUSE", "NOT_RUNNING")]
    [InlineData("ABORT", "NOT_RUNNING")]
    public void Command_ThatMakesNoSenseIsRejected(string command, string reason)
    {
        Assert.Equal(new CommandReply(false, reason), _transfer.Execute(command, _module.Status));
        Assert.Null(_transfer.Job);
    }

    [Fact]
    public void Start_NeedsIdleAndEmptyEquipment()
    {
        void Rejected(string reason) => Assert.Equal(reason, _transfer.Execute("START", _module.Status).Reason);
        Assert.Equal("MODULE_OFFLINE", _transfer.Execute("START", null).Reason);

        _module.Put("PM1", true);
        Rejected("EQUIPMENT_NOT_EMPTY");
        _module.Put("PM1", false);
        _module.Put("LP3", false);
        Assert.Equal("NO_WAFER", _transfer.Execute("START 3", _module.Status).Reason);

        _module.Send(new("TMC", "MOVE LP1 LLA"));
        Rejected("BUSY");
        _module.FailNext = "ATM";
        _module.Advance(20);
        Rejected("ROBOT_HOLD");

        _module = new FakeModule();
        _module.Send(new("TMC", "PUMP LLA"));
        Rejected("BUSY");

        _module = new FakeModule();
        _alarms.Raise("SCH-DL-01", "any active alarm");
        Rejected("JOB-START-NG");
        ClearAlarms();
        Command("START");
        Rejected("JOB_RUNNING");
    }

    // About 2.5 minutes after the start. RUN before that ends in PM-HT-01.
    [Fact]
    public void Run_WaitsForTheHeater()
    {
        _module.HeaterC = 294.9;
        Command("START 1");
        Run(200);
        Assert.Contains("MOVE LLA PM1", _module.Accepted);
        Assert.DoesNotContain("RUN", _module.Accepted);
        _module.HeaterC = 295;
        RunToEnd();
        Assert.Equal([WaferResult.Complete], Results);
        Assert.Empty(AllAlarms);
    }

    // A reply that is lost looks the same: the command is sent once more and refused.
    [Fact]
    public void LostCommand_IsSentAgain()
    {
        for (var seed = 0; seed < 50; seed++)
        {
            var random = new Random(seed);
            var test = new AutoTransferTests { Delivered = () => random.Next(3) > 0 };
            test.Command("START 1-4");
            test.RunToEnd();
            Assert.All(test.Results, r => Assert.Equal(WaferResult.Complete, r));
            test.AssertEverythingHome();
            Assert.Empty(test.AllAlarms);
        }
    }

    [Fact]
    public void OldState_RepeatsNoCommandThatWasDone()
    {
        Command("START 1-4");
        RunLate();
        Assert.All(Results, r => Assert.Equal(WaferResult.Complete, r));
        Assert.Equal(4, _module.Accepted.Count(c => c == "RUN"));
        Assert.Empty(AllAlarms);
    }

    [Fact]
    public void Abort_AtAnyMomentBringsEveryWaferHome()
    {
        for (var at = 0.0; at < 200; at += 1.5)
        {
            foreach (var lossy in new[] { false, true })
            {
                var random = new Random((int)at);
                var test = new AutoTransferTests { Delivered = () => !lossy || random.Next(3) > 0 };
                test.Command("START 1-4");
                test.Run(at);
                test.Command("ABORT");
                test.RunToEnd();
                Assert.Equal("Aborted", test._transfer.Job!.State);
                Assert.All(test.Results, r => Assert.NotEqual(WaferResult.None, r));
                test.AssertEverythingHome();
                Assert.Equal(["JOB-ABORT"], test.AllAlarms);
            }
        }
    }

    // RUN is on its way or was lost when ABORT comes, and the state still says IDLE.
    [Fact]
    public void Abort_WithAnOldStateStopsAProcessThatJustStarted()
    {
        for (var at = 30.0; at < 70; at += Tick)
        {
            foreach (var lossy in new[] { false, true })
            {
                var random = new Random((int)(at * 2));
                var test = new AutoTransferTests { Delivered = () => !lossy || random.Next(3) > 0 };
                test.Command("START 1-2");
                test.RunLate(at);
                var (heating, runs) = (test._module.Pm == "HEAT", test._module.Accepted.Count(c => c == "RUN"));
                test.Command("ABORT");
                test.RunLate();
                test.AssertEverythingHome();
                // From STAB it may reach ALD before the command arrives, which is PARTIAL.
                if (heating) Assert.Equal(WaferResult.NotProcessed, test._module.Result);
                Assert.Equal(runs, test._module.Accepted.Count(c => c == "RUN"));
                if (!lossy) Assert.Empty(test._module.Refused);
                Assert.DoesNotContain(WaferResult.Complete, test.Results);
            }
        }
    }

    [Fact]
    public void Abort_BeforeTheHeaterIsReadyProcessesNothing()
    {
        _module.HeaterC = 100;
        Command("START 1-3");
        Run(200);
        Command("ABORT");
        RunToEnd();
        Assert.All(Results, r => Assert.Equal(WaferResult.NotProcessed, r));
        Assert.DoesNotContain("RUN", _module.Accepted);
        AssertEverythingHome();
    }

    [Fact]
    public void PauseAndStop_LoadNoNewWafer()
    {
        Command("START 1-10");
        Run(20);
        Command("PAUSE");
        Run(600);
        var loaded = _module.Accepted.Count(c => c.StartsWith("MOVE LP", StringComparison.Ordinal));
        Assert.Equal((loaded, "Paused"), (_transfer.Job!.Done, _transfer.Job.State));
        AssertEverythingHome();
        Command("RESUME");
        Run(30);
        Command("STOP");
        RunToEnd();
        Assert.Equal("Stopped", _transfer.Job.State);
        Assert.Contains(WaferResult.NotProcessed, Results);
        Assert.DoesNotContain(WaferResult.Partial, Results);
        AssertEverythingHome();
    }

    [Fact]
    public void RobotInHold_PausesTheJobAndIsNotTriedAgain()
    {
        _module.FailNext = "VTM";
        Command("START 1-3");
        Run(300);
        Assert.Equal(["TM-RB-01"], ActiveAlarms);
        Assert.Contains("Motion Timeout", _alarms.ChangedSince(0).Entries[0].Text);
        Assert.Equal("Paused", _transfer.Job!.State);
        Assert.Single(_module.Accepted, c => c.EndsWith("PM1", StringComparison.Ordinal));
        Assert.Empty(_module.Refused);
        ClearAlarms();
        Assert.Equal("ROBOT_HOLD", _transfer.Execute("RESUME", _module.Status).Reason);
    }

    [Fact]
    public void LoadLockInHold_IsTriedAgainAfterTheAlarmIsCleared()
    {
        _module.FailNext = "LLA";
        Command("START 1-3");
        Run(300);
        Assert.Equal(["LL-PD-01"], ActiveAlarms);
        Assert.Equal("Paused", _transfer.Job!.State);
        Assert.Single(_module.Accepted, c => c == "PUMP LLA");
        Assert.Equal("JOB-START-NG", _transfer.Execute("RESUME", _module.Status).Reason);

        ClearAlarms();
        Command("RESUME");
        RunToEnd();
        Assert.All(Results, r => Assert.Equal(WaferResult.Complete, r));
        AssertEverythingHome();
    }

    // All wafers are in the carrier again, whatever the job believes.
    [Fact]
    public void RestartedModule_StopsTheJobUntilItIsAborted()
    {
        Command("START 1-3");
        Run(60);
        _module = new FakeModule();
        Run(10);
        Assert.Equal(["TM-WL-01"], ActiveAlarms);
        Assert.Equal("TrackingLost", _transfer.Job!.State);
        Assert.Empty(_module.Accepted);
        Assert.Equal("TRACKING_LOST", _transfer.Execute("RESUME", _module.Status).Reason);

        Command("ABORT");
        Assert.Equal("JOB-START-NG", _transfer.Execute("START", _module.Status).Reason);
        ClearAlarms();
        Command("START 1");
        RunToEnd();
        Assert.Equal([WaferResult.Complete], Results);
    }

    // A wafer that is in its slot again must not be fetched for a job that is over.
    [Fact]
    public void RestartedModule_GetsNoCommandForLostWafers()
    {
        var lost = 0;
        for (var at = 0.5; at < 200; at += Tick)
        {
            var test = new AutoTransferTests();
            test.Command("START 1-4");
            test.Run(at);
            test._module = new FakeModule();
            test.RunUntil(() => !test._transfer.IsRunning || test._transfer.Job!.State == "TrackingLost");
            if (test._transfer.Job!.State == "TrackingLost")
            {
                lost++;
                Assert.Empty(test._module.Accepted);
            }
            else
            {
                Assert.All(test.Results, r => Assert.Equal(WaferResult.Complete, r)); // nothing had left the carrier
            }
            test.AssertEverythingHome();
        }
        Assert.True(lost > 300, $"{lost}");
    }

    [Fact]
    public void LostConnection_GoesOnWhereItWas()
    {
        for (var at = 0.0; at < 200; at += 7)
        {
            var test = new AutoTransferTests();
            test.Command("START 1-3");
            test.Run(at);
            test._module.Advance(100); // nothing reaches the CTC
            test._now += 100;
            test.RunToEnd();
            Assert.All(test.Results, r => Assert.Equal(WaferResult.Complete, r));
            Assert.Empty(test.AllAlarms);
        }
    }

    // How that wafer gets out is not decided yet. Until then the job only asks for help.
    [Fact]
    public void DisabledChamber_IsLeftAloneAndTheOperatorIsCalled()
    {
        _module.HeaterC = 20;
        Command("START 1");
        Run(100);
        _module.Pm = "DISABLED";
        Run(100);
        Assert.Equal(["SCH-WO-01"], AllAlarms);
        Assert.DoesNotContain(_module.Accepted.Concat(_module.Refused), c => c.StartsWith("MOVE PM1", StringComparison.Ordinal));

        _module.Pm = "IDLE";
        _module.HeaterC = 300;
        RunToEnd();
        Assert.Equal([WaferResult.Complete], Results);
    }

    [Fact]
    public void RobotWaitingAtAClosedGate_CallsTheOperator()
    {
        Command("START 1");
        RunUntil(() => _module.Accepted.Contains("MOVE LLA PM1"));
        _module.Pm = "DISABLED";
        Run(59);
        Assert.Empty(AllAlarms);
        Run(5);
        Assert.Equal(["SCH-WO-01"], AllAlarms);
        _module.Pm = "IDLE";
        RunToEnd();
        Assert.Equal([WaferResult.Complete], Results);
    }

    private void Command(string command) => Assert.Equal(new CommandReply(true, "NONE"), _transfer.Execute(command, _module.Status));

    private void Run(double seconds)
    {
        var end = _now + seconds;
        RunUntil(() => _now >= end);
    }

    /// <summary>Until the end of the job or the time, with states that are two steps old.</summary>
    private void RunLate(double until = 10_000)
    {
        EquipmentStatus[] late = [_module.Status, _module.Status];
        while (_transfer.IsRunning && _now < until)
        {
            Step(late[0]);
            late = [late[1], _module.Status];
        }
    }

    private void RunToEnd()
    {
        RunUntil(() => !_transfer.IsRunning);
        Assert.False(_transfer.IsRunning, string.Join('\n', _log.TakeLast(20)));
    }

    private void RunUntil(Func<bool> done)
    {
        for (var limit = _now + 20_000; !done() && _now < limit;) Step(_module.Status);
    }

    private void Step(EquipmentStatus status)
    {
        foreach (var command in _transfer.Update(status, TimeSpan.FromSeconds(_now)))
        {
            if (Delivered()) _module.Send(command);
        }
        _module.Advance(Tick);
        _now += Tick;
    }

    private void ClearAlarms()
    {
        foreach (var alarm in _alarms.ChangedSince(0).Entries.Where(a => a.IsActive))
        {
            foreach (var command in new[] { "ACK", "CLEAR" })
            {
                Assert.True(_alarms.ExecuteAsync(alarm.Id, command, "kim", null!, default).GetAwaiter().GetResult().Accepted);
            }
        }
    }

    private void AssertEverythingHome()
    {
        var s = _module.Status;
        Assert.Equal((1u << Carrier.SlotCount) - 1, s.Transfer.LoadPort);
        Assert.False(s.Transfer.Lla.Wafer || s.Transfer.Llb.Wafer || s.Transfer.Atm.Wafer || s.Transfer.Vtm.Wafer || s.Pm1.Wafer);
    }
}
