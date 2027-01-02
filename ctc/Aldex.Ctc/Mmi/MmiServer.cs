using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Aldex.Ctc.Alarms;
using Aldex.Ctc.Module;

namespace Aldex.Ctc.Mmi;

/// <summary>
/// JSON lines for the MMI: state at a fixed period, every alarm that is new or changed, and a reply to each command. Layout: docs/protocols.md.
/// </summary>
public sealed class MmiServer(int port, TimeSpan statePeriod, ModuleLink module, AlarmBook alarms, JobService jobs)
{
    private readonly TcpListener _listener = new(IPAddress.Loopback, port);

    public int Port => ((IPEndPoint)_listener.LocalEndpoint).Port;

    /// <summary>Opens the port, so a port in use fails here and not in the background.</summary>
    public void Start() => _listener.Start();

    public async Task RunAsync(CancellationToken ct)
    {
        try
        {
            while (true)
            {
                var client = await _listener.AcceptTcpClientAsync(ct);
                _ = ServeAsync(client, ct);
            }
        }
        finally
        {
            _listener.Stop();
        }
    }

    private async Task ServeAsync(TcpClient client, CancellationToken ct)
    {
        using var _ = client;
        using var closed = CancellationTokenSource.CreateLinkedTokenSource(ct);
        client.NoDelay = true;
        var connection = new Connection(client.GetStream());
        var tasks = new[] { SendStatesAsync(connection, closed.Token), AnswerCommandsAsync(connection, closed.Token) };
        await Task.WhenAny(tasks); // the MMI left, or the CTC is stopping
        await closed.CancelAsync();
        try
        {
            await Task.WhenAll(tasks);
        }
        catch (Exception e) when (e is IOException or OperationCanceledException)
        {
            // Normal end of a connection.
        }
        catch (Exception e)
        {
            Console.Error.WriteLine($"MMI connection failed: {e}");
        }
    }

    private async Task SendStatesAsync(Connection connection, CancellationToken ct)
    {
        var sent = 0L; // a new connection gets the whole history
        using var timer = new PeriodicTimer(statePeriod);
        do
        {
            await connection.WriteLineAsync(StateLine(module.State, jobs.Job), ct);
            (var changed, sent) = alarms.ChangedSince(sent);
            foreach (var alarm in changed) await connection.WriteLineAsync(AlarmLine(alarm), ct);
        } while (await timer.WaitForNextTickAsync(ct));
    }

    private async Task AnswerCommandsAsync(Connection connection, CancellationToken ct)
    {
        while (await connection.Reader.ReadLineAsync(ct) is { } line)
        {
            var (seq, reply) = await ExecuteAsync(line, ct);
            await connection.WriteLineAsync(new { type = "reply", seq, accepted = reply.Accepted, reason = reply.Reason }, ct);
        }
    }

    private async Task<(long Seq, CommandReply Reply)> ExecuteAsync(string line, CancellationToken ct)
    {
        long seq = 0;
        string target;
        string command;
        int? alarm = null;
        try
        {
            var message = JsonNode.Parse(line)!;
            seq = (long)message["seq"]!;
            // An alarm command names the alarm and the user where the others name the module.
            if ((string?)message["type"] == "alarmCommand") alarm = (int)message["id"]!;
            target = (string)message[alarm is null ? "module" : "user"]!;
            command = (string)message["command"]!;
            ArgumentNullException.ThrowIfNull(target);
            ArgumentNullException.ThrowIfNull(command);
            if (Encoding.UTF8.GetByteCount(target) > ModuleProtocol.MaxTextBytes ||
                Encoding.UTF8.GetByteCount(command) > ModuleProtocol.MaxTextBytes ||
                (alarm is not null && string.IsNullOrWhiteSpace(target)))
            {
                return (seq, new CommandReply(false, "BAD_MESSAGE"));
            }
        }
        catch (Exception e) when (e is JsonException or NullReferenceException or InvalidOperationException
            or FormatException or ArgumentException)
        {
            return (seq, new CommandReply(false, "BAD_MESSAGE"));
        }
        if (alarm is { } id) return (seq, await alarms.ExecuteAsync(id, command, target, module, ct));
        // Soft interlocks (ALM-03, W5) are checked here, before the command leaves the CTC.
        return (seq, target == "JOB" ? jobs.Execute(command) : await jobs.SendManualAsync(target, command, ct));
    }

    // Only PM1 exists so far. An offline module is still listed, without values.
    private static object StateLine(ModuleState? s, JobStatus? job) => new
    {
        type = "state",
        modules = new[]
        {
            new { id = "PM1", online = s is not null, state = s?.State, heaterC = s?.HeaterC, chamberTorr = s?.ChamberTorr },
        },
        job = job is null ? null : new { id = job.Id, state = job.State, done = job.Done, total = job.Total },
    };

    private static object AlarmLine(AlarmEntry a) => new
    {
        type = "alarm",
        id = a.Id,
        code = a.Code,
        name = a.Definition.Name,
        grade = a.Definition.Grade.ToString().ToUpperInvariant(),
        actions = a.Definition.Actions.Select(x => x.ToString().ToUpperInvariant()),
        guide = a.Definition.Guide,
        module = a.Module,
        state = a.State.ToString().ToUpperInvariant(),
        text = a.Text,
        count = a.Count,
        raisedAtMs = a.RaisedAtMs,
        lastAtMs = a.LastAtMs,
        ackedAtMs = a.AckedAtMs,
        ackedBy = a.AckedBy,
        clearedAtMs = a.ClearedAtMs,
        clearedBy = a.ClearedBy,
        rootId = a.RootId,
    };

    // States and replies come from two tasks, so whole lines are written one at a time.
    private sealed class Connection(NetworkStream stream)
    {
        private readonly SemaphoreSlim _oneLineAtATime = new(1);

        public StreamReader Reader { get; } = new(stream);

        public async Task WriteLineAsync(object message, CancellationToken ct)
        {
            var bytes = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(message) + "\n");
            await _oneLineAtATime.WaitAsync(ct);
            try
            {
                await stream.WriteAsync(bytes, ct);
            }
            finally
            {
                _oneLineAtATime.Release();
            }
        }
    }
}
