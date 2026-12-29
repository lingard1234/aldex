using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Aldex.Ctc.Module;

namespace Aldex.Ctc.Mmi;

/// <summary>
/// JSON lines for the MMI: state at a fixed period, and a reply to each command. Layout: docs/protocols.md.
/// </summary>
public sealed class MmiServer(int port, TimeSpan statePeriod, ModuleLink module)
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
        using var timer = new PeriodicTimer(statePeriod);
        do
        {
            await connection.WriteLineAsync(StateLine(module.State), ct);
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
        try
        {
            var message = JsonNode.Parse(line)!;
            seq = (long)message["seq"]!;
            target = (string)message["module"]!;
            command = (string)message["command"]!;
            ArgumentNullException.ThrowIfNull(target);
            ArgumentNullException.ThrowIfNull(command);
            if (Encoding.UTF8.GetByteCount(target) > ModuleProtocol.MaxTextBytes ||
                Encoding.UTF8.GetByteCount(command) > ModuleProtocol.MaxTextBytes)
            {
                return (seq, new CommandReply(false, "BAD_MESSAGE"));
            }
        }
        catch (Exception e) when (e is JsonException or NullReferenceException or InvalidOperationException
            or FormatException or ArgumentException)
        {
            return (seq, new CommandReply(false, "BAD_MESSAGE"));
        }
        // Soft interlocks (ALM-03, W5) are checked here, before the command leaves the CTC.
        return (seq, await module.SendAsync(target, command, ct));
    }

    // Only PM1 exists so far. An offline module is still listed, without values.
    private static object StateLine(ModuleState? s) => new
    {
        type = "state",
        modules = new[]
        {
            new { id = "PM1", online = s is not null, state = s?.State, heaterC = s?.HeaterC, chamberTorr = s?.ChamberTorr },
        },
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
