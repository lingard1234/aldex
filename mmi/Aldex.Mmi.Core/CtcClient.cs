using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;

namespace Aldex.Mmi.Core;

public interface ICtcClient
{
    /// <summary>The job is null before the first one.</summary>
    event Action<IReadOnlyList<ModuleStatus>, JobStatus?>? StateReceived;
    event Action<CommandReply>? ReplyReceived;
    event Action? Disconnected;

    /// <summary>Returns the sequence number the reply will carry, or null if there is no connection.</summary>
    Task<long?> SendAsync(string module, string command);
}

/// <summary>Connection to the CTC. Keeps reconnecting. Events are raised on a background thread.</summary>
public sealed class CtcClient(int port, TimeSpan retryDelay) : ICtcClient
{
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    private readonly SemaphoreSlim _oneLineAtATime = new(1);
    private volatile NetworkStream? _stream;
    private long _seq;

    public event Action<IReadOnlyList<ModuleStatus>, JobStatus?>? StateReceived;
    public event Action<CommandReply>? ReplyReceived;
    public event Action? Disconnected;

    public async Task RunAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            try
            {
                using var client = new TcpClient { NoDelay = true };
                await client.ConnectAsync(IPAddress.Loopback, port, ct);
                _stream = client.GetStream();
                using var reader = new StreamReader(_stream);
                while (await reader.ReadLineAsync(ct) is { } line) Dispatch(line);
            }
            catch (Exception e) when (e is IOException or SocketException or JsonException)
            {
                // Lost or not started yet: try again below.
            }
            finally
            {
                _stream = null;
                Disconnected?.Invoke();
            }
            await Task.Delay(retryDelay, ct);
        }
    }

    public async Task<long?> SendAsync(string module, string command)
    {
        await _oneLineAtATime.WaitAsync();
        try
        {
            if (_stream is not { } stream) return null;
            var seq = ++_seq;
            var line = JsonSerializer.Serialize(new { type = "command", seq, module, command }) + "\n";
            await stream.WriteAsync(Encoding.UTF8.GetBytes(line));
            return seq;
        }
        catch (Exception e) when (e is IOException or ObjectDisposedException)
        {
            return null;
        }
        finally
        {
            _oneLineAtATime.Release();
        }
    }

    private void Dispatch(string line)
    {
        using var message = JsonDocument.Parse(line);
        switch (message.RootElement.GetProperty("type").GetString())
        {
            case "state":
                StateReceived?.Invoke(
                    message.RootElement.GetProperty("modules").Deserialize<List<ModuleStatus>>(Json)!,
                    message.RootElement.TryGetProperty("job", out var job) ? job.Deserialize<JobStatus>(Json) : null);
                break;
            case "reply":
                ReplyReceived?.Invoke(message.RootElement.Deserialize<CommandReply>(Json)!);
                break;
        }
    }
}
