using Aldex.Ctc.Module;

namespace Aldex.Ctc;

/// <summary>Runs AutoTransfer on the real connection, and keeps commands by hand out of its way.</summary>
public sealed class JobService(AutoTransfer transfer, ModuleLink module, Func<TimeSpan> now, Action<string> log)
{
    private static readonly TimeSpan Period = TimeSpan.FromMilliseconds(50);

    // Until the effect of a command by hand shows in the state.
    private static readonly TimeSpan Settle = TimeSpan.FromSeconds(1);

    private readonly object _gate = new();
    private int _manual; // on their way
    private TimeSpan? _manualAt;

    public JobStatus? Job
    {
        get
        {
            lock (_gate) return transfer.Job;
        }
    }

    public async Task RunAsync(CancellationToken ct)
    {
        var lastRefusal = "";
        using var timer = new PeriodicTimer(Period);
        while (await timer.WaitForNextTickAsync(ct))
        {
            IReadOnlyList<ModuleCommand> commands;
            lock (_gate)
            {
                if (module.Status is not { } status) continue; // offline: wait, nothing is lost
                commands = transfer.Update(status, now());
            }
            foreach (var command in commands)
            {
                var reply = await module.SendAsync(command.Module, command.Text, ct);
                var refusal = reply.Accepted ? "" : $"{command.Module} {command.Text} refused: {reply.Reason}";
                if (refusal.Length > 0 && refusal != lastRefusal) log(refusal); // it is tried again every second
                lastRefusal = refusal;
            }
        }
    }

    public CommandReply Execute(string command)
    {
        lock (_gate)
        {
            if (command.StartsWith("START", StringComparison.Ordinal) && !transfer.IsRunning &&
                (_manual > 0 || now() - _manualAt < Settle))
            {
                return new CommandReply(false, "BUSY");
            }
            return transfer.Execute(command, module.Status);
        }
    }

    /// <summary>A command of the operator to one module. Those that move or start a wafer belong to the job.</summary>
    public async Task<CommandReply> SendManualAsync(string target, string command, CancellationToken ct)
    {
        lock (_gate)
        {
            if (transfer.IsRunning && (target == "TMC" || command == "RUN")) return new CommandReply(false, "JOB_RUNNING");
            _manual++;
        }
        try
        {
            return await module.SendAsync(target, command, ct);
        }
        finally
        {
            lock (_gate)
            {
                _manual--;
                _manualAt = now();
            }
        }
    }
}
