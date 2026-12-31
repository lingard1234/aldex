using Xunit;
using Aldex.Ctc.Jobs;
using Aldex.Ctc.Scheduling;

namespace Aldex.Ctc.Tests;

/// <summary>
/// Robots, load locks and chambers that only take time, in simulated time, around the real jobs and scheduler.
/// The default times are those of prototype/mmi-v6.html.
/// </summary>
internal sealed class EquipmentSim
{
    private const double AldStart = 30; // HEAT 20 + STAB 10
    private const double CycleTime = 1.7;
    private const int Cycles = 40;
    private const double PostAndPump = 14;

    private readonly PriorityQueue<Action, (TimeSpan At, int Order)> _events = new();
    private readonly TimeSpan?[] _processStart;
    private readonly int[] _run; // which run of the chamber a planned end belongs to
    private int _order;

    public EquipmentSim(IScheduler strategy, int wafers = 25, int loadLocks = 2, int chambers = 3)
    {
        Jobs = new JobManager(_ => true, () => false);
        Controller = new EquipmentController(Jobs, strategy, loadLocks, chambers, Log.Add);
        Controller.AlarmRaised += Alarms.Add;
        _processStart = new TimeSpan?[chambers];
        _run = new int[chambers];
        JobTests.AddMappedCarrier(Jobs, "FOUP1");
        Assert.True(Jobs.CreateProcessJob("PJ1", "FOUP1", "R", [.. Enumerable.Range(1, wafers)]).Accepted);
        Assert.True(Jobs.CreateControlJob("CJ1", "PJ1").Accepted);
        Jobs.ConfirmCarrier("FOUP1");
        Assert.True(Jobs.Start("CJ1").Accepted);
    }

    public JobManager Jobs { get; }

    public EquipmentController Controller { get; }

    public ProcessJob Job => Jobs.Find("PJ1")!;

    public List<SystemAlarm> Alarms { get; } = [];

    public List<string> Log { get; } = [];

    public int MaxInside { get; private set; }

    public TimeSpan Now { get; private set; }

    /// <summary>Seconds for a chamber's next process.</summary>
    public Func<double> ProcessTime { get; init; } = () => AldStart + Cycles * CycleTime + PostAndPump;

    /// <summary>Called after every step, to check something that must always hold.</summary>
    public Action<EquipmentSnapshot> Check { get; set; } = _ => { };

    public void At(double seconds, Action action) => _events.Enqueue(action, (TimeSpan.FromSeconds(seconds), _order++));

    public void RunUntil(Func<bool> done, double limit = 100_000)
    {
        while (true)
        {
            foreach (var action in Controller.Step(Now)) Execute(action);
            MaxInside = Math.Max(MaxInside, Controller.Snapshot.Inside.Count());
            Check(Controller.Snapshot);
            if (done() || Now.TotalSeconds >= limit) return;
            // The CTC also runs without events, or it could not notice that nothing happens.
            var tick = Now + TimeSpan.FromSeconds(10);
            if (_events.TryPeek(out _, out var next) && next.At <= tick)
            {
                Now = next.At > Now ? next.At : Now;
                _events.Dequeue()();
            }
            else
            {
                Now = tick;
            }
        }
    }

    public void RunToEnd() => RunUntil(() => Job.IsFinished);

    public bool InAld(int chamber) => _processStart[chamber] is { } start && (Now - start).TotalSeconds is >= AldStart and < AldStart + Cycles * CycleTime;

    /// <summary>An alarm in the chamber: its wafer is aborted and no new one is accepted.</summary>
    public void Fail(int chamber)
    {
        if (_processStart[chamber] is not null) Abort(chamber);
        Controller.ChamberReport(chamber, Controller.Snapshot.Chambers[chamber].Phase, false);
    }

    /// <summary>HOLD: the wafer cannot come out until Repair.</summary>
    public void Hold(int chamber)
    {
        _run[chamber]++;
        var processing = _processStart[chamber] is not null;
        _processStart[chamber] = null;
        Controller.ChamberReport(chamber, ChamberPhase.Blocked, false, processing ? WaferResult.CompleteWithAlarm : WaferResult.None);
    }

    public void Repair(int chamber)
    {
        var now = Controller.Snapshot.Chambers[chamber];
        var phase = now.Phase != ChamberPhase.Blocked ? now.Phase
            : now.Wafer is { NeedsProcess: false } ? ChamberPhase.Done : ChamberPhase.Idle;
        Controller.ChamberReport(chamber, phase, true);
    }

    private void Execute(EquipmentAction action)
    {
        switch (action)
        {
            case MoveWafer { Robot: Robot.Atm } move:
                After(6, () =>
                {
                    Controller.MoveDone(Robot.Atm);
                    if (move.To == Station.Aligner) After(8, Controller.AlignDone);
                });
                break;
            case MoveWafer:
                After(5, () => Controller.MoveDone(Robot.Vtm));
                break;
            case PumpLoadLock pump:
                After(14, () => Controller.LoadLockDone(pump.Index));
                break;
            case VentLoadLock vent:
                After(10, () => Controller.LoadLockDone(vent.Index));
                break;
            case RunProcess run:
                _processStart[run.Chamber] = Now;
                End(run.Chamber, ProcessTime(), WaferResult.Complete, Cycles);
                break;
            case AbortProcess abort:
                Abort(abort.Chamber);
                break;
        }
    }

    // PMC spec 2.1: HEAT and STAB give NOT PROCESSED, ALD gives PARTIAL, POST and PUMP just go on.
    private void Abort(int chamber)
    {
        var elapsed = (Now - _processStart[chamber]!.Value).TotalSeconds;
        if (elapsed >= AldStart + Cycles * CycleTime) return;
        _run[chamber]++;
        var cycles = Math.Max(0, (int)((elapsed - AldStart) / CycleTime));
        End(chamber, PostAndPump, elapsed < AldStart ? WaferResult.NotProcessed : WaferResult.Partial, cycles);
    }

    private void End(int chamber, double seconds, WaferResult result, int cycles)
    {
        var run = _run[chamber];
        After(seconds, () =>
        {
            if (run != _run[chamber]) return;
            _run[chamber]++;
            _processStart[chamber] = null;
            Controller.ChamberReport(chamber, ChamberPhase.Done, Controller.Snapshot.Chambers[chamber].Enabled, result, cycles);
        });
    }

    private void After(double seconds, Action action) => At(Now.TotalSeconds + seconds, action);
}
