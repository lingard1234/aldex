using System.Collections.Immutable;
using System.Diagnostics.CodeAnalysis;
using Aldex.Ctc.Module;
using Aldex.Ctc.Scheduling;

namespace Aldex.Ctc.Jobs;

/// <summary>JOB-02 states (simplified E40). The last three are final.</summary>
public enum JobState
{
    Queued, SettingUp, WaitingForStart, Processing, Paused, Stopping, Aborting, ProcessComplete, Stopped, Aborted,
}

public sealed record JobEvent(string JobId, JobState From, JobState To);

public enum WaferPlace { Waiting, Inside, Home }

/// <summary>One wafer of a job, from its carrier slot and back to it.</summary>
public sealed record JobWafer(int Slot, Wafer Wafer, WaferPlace Place = WaferPlace.Waiting);

/// <summary>Wafers of one carrier that get the same recipe.</summary>
public sealed class ProcessJob(string id, Carrier carrier, string recipe, IEnumerable<int> slots)
{
    private readonly List<JobWafer> _wafers = [.. slots.Select(s => new JobWafer(s, new Wafer(carrier.WaferId(s))))];

    public string Id { get; } = id;

    public Carrier Carrier { get; } = carrier;

    public string Recipe { get; } = recipe;

    public JobState State { get; internal set; } = JobState.Queued;

    /// <summary>In slot order.</summary>
    public IReadOnlyList<JobWafer> Wafers => _wafers;

    /// <summary>Progress: wafers back in the carrier, out of Wafers.Count.</summary>
    public int HomeCount => _wafers.Count(w => w.Place == WaferPlace.Home);

    public bool IsFinished => State is JobState.ProcessComplete or JobState.Stopped or JobState.Aborted;

    internal void Update(string waferId, Func<JobWafer, JobWafer> change)
    {
        var i = _wafers.FindIndex(w => w.Wafer.Id == waferId);
        if (i < 0) throw new InvalidOperationException($"wafer {waferId} is not in job {Id}");
        _wafers[i] = change(_wafers[i]);
    }

    /// <summary>Wafers that have not left the carrier never will.</summary>
    internal void CancelWaiting()
    {
        for (var i = 0; i < _wafers.Count; i++)
        {
            var w = _wafers[i];
            if (w.Place != WaferPlace.Waiting) continue;
            _wafers[i] = w with { Place = WaferPlace.Home, Wafer = w.Wafer with { Result = WaferResult.NotProcessed } };
        }
    }
}

/// <summary>
/// Process jobs and the control jobs that run them in order (JOB-02). Commands name a control job and act
/// on its current process job. Single-threaded: the caller serializes the calls.
/// </summary>
public sealed class JobManager(Func<string, bool> recipeExists, Func<bool> alarmActive)
{
    private static readonly CommandReply Accepted = new(true, "");

    private readonly Dictionary<string, Carrier> _carriers = [];
    private readonly Dictionary<string, ProcessJob> _processJobs = [];
    private readonly Dictionary<string, ProcessJob[]> _controlJobs = [];

    /// <summary>Every state change, for the host report (GEM-04) and the data log (DC-01).</summary>
    public event Action<JobEvent>? Changed;

    /// <summary>The control job that was started and has not ended. Only one runs at a time.</summary>
    public string? RunningControlJob { get; private set; }

    /// <summary>The process job that is running now, until its last wafer is home.</summary>
    public ProcessJob? Active =>
        RunningControlJob is { } id && Current(id) is { State: not (JobState.Queued or JobState.SettingUp) } job ? job : null;

    /// <summary>Wafers that may leave the carrier now, in slot order.</summary>
    public ImmutableArray<Wafer> Loadable => Active is { State: JobState.Processing } job
        ? [.. job.Wafers.Where(w => w.Place == WaferPlace.Waiting).Select(w => w.Wafer)]
        : [];

    public ProcessJob? Find(string processJobId) => _processJobs.GetValueOrDefault(processJobId);

    /// <summary>A carrier that has left may be replaced by one with the same ID.</summary>
    public void AddCarrier(Carrier carrier)
    {
        if (_carriers.TryGetValue(carrier.Id, out var old) && old != carrier && old.State != CarrierState.NotPresent)
        {
            throw new InvalidOperationException($"carrier {carrier.Id} is already on a load port");
        }
        _carriers[carrier.Id] = carrier;
    }

    /// <summary>The host accepts the slot map (Proceed), which lets a job on this carrier start.</summary>
    public CommandReply ConfirmCarrier(string carrierId)
    {
        if (!_carriers.TryGetValue(carrierId, out var carrier)) return Rejected("UNKNOWN_CARRIER");
        if (carrier.State != CarrierState.Mapped) return Rejected("CARRIER_NOT_MAPPED");
        carrier.Confirm();
        foreach (var id in _controlJobs.Keys) Advance(id);
        return Accepted;
    }

    /// <summary>Without slots, every wafer. Slots that are empty or badly seated are left out.</summary>
    public CommandReply CreateProcessJob(string id, string carrierId, string recipe, IReadOnlyCollection<int>? slots = null)
    {
        if (_processJobs.ContainsKey(id)) return Rejected("DUPLICATE_ID");
        if (!recipeExists(recipe)) return Rejected("UNKNOWN_RECIPE");
        if (!_carriers.TryGetValue(carrierId, out var carrier)) return Rejected("UNKNOWN_CARRIER");
        if (_processJobs.Values.Any(j => j.Carrier == carrier && !j.IsFinished)) return Rejected("CARRIER_IN_USE");
        if (carrier.State != CarrierState.Mapped) return Rejected("CARRIER_NOT_MAPPED");
        if (slots is not null && slots.Any(s => s is < 1 or > Carrier.SlotCount)) return Rejected("BAD_SLOT");
        var present = Enumerable.Range(1, Carrier.SlotCount)
            .Where(s => carrier.Slots[s - 1] == SlotState.Present && (slots is null || slots.Contains(s)))
            .ToList();
        if (present.Count == 0) return Rejected("NO_WAFER");
        _processJobs.Add(id, new ProcessJob(id, carrier, recipe, present));
        return Accepted;
    }

    public CommandReply CreateControlJob(string id, params string[] processJobIds)
    {
        if (_controlJobs.ContainsKey(id)) return Rejected("DUPLICATE_ID");
        if (processJobIds.Length == 0 || !processJobIds.All(_processJobs.ContainsKey)) return Rejected("UNKNOWN_JOB");
        var used = _controlJobs.Values.SelectMany(jobs => jobs).Select(j => j.Id);
        if (processJobIds.Distinct().Count() != processJobIds.Length || processJobIds.Intersect(used).Any())
        {
            return Rejected("JOB_IN_USE");
        }
        _controlJobs.Add(id, [.. processJobIds.Select(p => _processJobs[p])]);
        Advance(id);
        return Accepted;
    }

    public CommandReply Start(string controlJobId)
    {
        if (!_controlJobs.ContainsKey(controlJobId)) return Rejected("UNKNOWN_JOB");
        if (alarmActive()) return Rejected("JOB-START-NG");
        if (RunningControlJob is { } running && running != controlJobId) return Rejected("JOB_RUNNING");
        if (Current(controlJobId) is not { State: JobState.WaitingForStart, Carrier.State: CarrierState.Mapped }) return Rejected("NOT_READY");
        RunningControlJob = controlJobId;
        Advance(controlJobId);
        return Accepted;
    }

    /// <summary>No new wafer leaves the carrier. Wafers already inside are finished and come back.</summary>
    public CommandReply Pause(string controlJobId)
    {
        if (!IsRunning(controlJobId, out var job) || job.State != JobState.Processing) return Rejected("NOT_RUNNING");
        Change(job, JobState.Paused);
        return Accepted;
    }

    public CommandReply Resume(string controlJobId)
    {
        if (!IsRunning(controlJobId, out var job) || job.State != JobState.Paused) return Rejected("NOT_PAUSED");
        if (alarmActive()) return Rejected("JOB-START-NG");
        Change(job, JobState.Processing);
        return Accepted;
    }

    /// <summary>Wafers inside are finished, the rest are not started.</summary>
    public CommandReply Stop(string controlJobId) => End(controlJobId, JobState.Stopping, JobState.Stopped);

    /// <summary>Wafers inside come back as they are. EquipmentController aborts the chambers.</summary>
    public CommandReply Abort(string controlJobId) => End(controlJobId, JobState.Aborting, JobState.Aborted);

    public void OnLoaded(string waferId) => ActiveOrThrow().Update(waferId, w => w with { Place = WaferPlace.Inside });

    /// <summary>The wafer is back in its slot.</summary>
    public void OnReturned(Wafer wafer)
    {
        var job = ActiveOrThrow();
        job.Update(wafer.Id, w => w with { Place = WaferPlace.Home, Wafer = wafer });
        FinishIfHome(job);
    }

    private static CommandReply Rejected(string reason) => new(false, reason);

    private ProcessJob? Current(string controlJobId) => _controlJobs[controlJobId].FirstOrDefault(j => !j.IsFinished);

    private ProcessJob ActiveOrThrow() => Active ?? throw new InvalidOperationException("no job is running");

    private bool IsRunning(string controlJobId, [NotNullWhen(true)] out ProcessJob? job)
    {
        job = controlJobId == RunningControlJob ? Active : null;
        return job is not null;
    }

    private CommandReply End(string controlJobId, JobState ending, JobState ended)
    {
        if (!_controlJobs.TryGetValue(controlJobId, out var jobs)) return Rejected("UNKNOWN_JOB");
        var current = Current(controlJobId);
        // An abort may follow a stop, not the other way round.
        if (current is null || current.State == ending || current.State == JobState.Aborting) return Rejected("NOT_RUNNING");
        // The jobs behind the current one first, or finishing it would start them.
        foreach (var job in jobs.Where(j => !j.IsFinished && (j != current || current.State < JobState.Processing)).Reverse())
        {
            job.CancelWaiting();
            Change(job, ended);
        }
        if (!current.IsFinished)
        {
            current.CancelWaiting();
            Change(current, ending);
            FinishIfHome(current);
        }
        else if (RunningControlJob == controlJobId)
        {
            RunningControlJob = null; // it was between two process jobs
        }
        return Accepted;
    }

    private void FinishIfHome(ProcessJob job)
    {
        if (job.HomeCount != job.Wafers.Count) return;
        var controlJob = RunningControlJob!;
        job.Carrier.FinishProcess();
        Change(job, job.State switch
        {
            JobState.Stopping => JobState.Stopped,
            JobState.Aborting => JobState.Aborted,
            _ => JobState.ProcessComplete,
        });
        if (Current(controlJob) is null) RunningControlJob = null;
        else Advance(controlJob);
    }

    // Moves the current process job as far as it can go without an operator, the host or the equipment.
    private void Advance(string controlJobId)
    {
        if (Current(controlJobId) is not { } job) return;
        if (job.State == JobState.Queued) Change(job, JobState.SettingUp);
        if (job.State == JobState.SettingUp && job.Carrier.Confirmed) Change(job, JobState.WaitingForStart);
        if (job is { State: JobState.WaitingForStart, Carrier.State: CarrierState.Mapped } && RunningControlJob == controlJobId)
        {
            job.Carrier.StartProcess();
            Change(job, JobState.Processing);
        }
    }

    private void Change(ProcessJob job, JobState to)
    {
        var from = job.State;
        job.State = to;
        Changed?.Invoke(new JobEvent(job.Id, from, to));
    }
}
