using System.Net;
using System.Net.Sockets;
using Aldex.Ctc.Alarms;

namespace Aldex.Ctc.Module;

/// <summary>
/// Connection to the Module process: one socket for command and reply, one for state and alarms.
/// Keeps reconnecting, so the programs can start in any order. Heartbeat supervision is SYS-02 (W5).
/// </summary>
public sealed class ModuleLink(int commandPort, int statePort, TimeSpan retryDelay, TimeSpan replyTimeout, AlarmBook alarms)
{
    private readonly SemaphoreSlim _oneCommandAtATime = new(1);
    private volatile Session? _session;
    private volatile ModuleState? _state;
    private volatile EquipmentStatus? _status;
    private uint _seq;

    /// <summary>The latest state, or null while the module is offline.</summary>
    public ModuleState? State => _state;

    /// <summary>The latest complete picture, or null while the module is offline.</summary>
    public EquipmentStatus? Status => _status;

    public async Task RunAsync(CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            try
            {
                using var commands = await ConnectAsync(commandPort, ct);
                using var states = await ConnectAsync(statePort, ct);
                alarms.BeginSync(); // before a command can go out, see AlarmBook.ExecuteAsync
                _session = new Session(commands, states);
                while (true)
                {
                    var frame = await ModuleProtocol.ReadFrameAsync(states.GetStream(), ct);
                    switch (frame.Type)
                    {
                        case MessageType.State:
                            _state = ModuleProtocol.DecodeState(frame.Payload);
                            break;
                        case MessageType.TransferState when _state is { } pm1: // sent right after it
                            _status = new EquipmentStatus(pm1, ModuleProtocol.DecodeTransferState(frame.Payload));
                            break;
                        case MessageType.Alarm:
                            alarms.Apply(ModuleProtocol.DecodeAlarm(frame.Payload));
                            break;
                        case MessageType.AlarmsSent:
                            alarms.EndSync(ModuleProtocol.DecodeAlarmsSent(frame.Payload));
                            break;
                    }
                }
            }
            catch (Exception e) when (e is IOException or SocketException or InvalidDataException or ObjectDisposedException)
            {
                // Lost or not started yet: offline until the next attempt succeeds.
            }
            finally
            {
                _session = null;
                _state = null;
                _status = null;
            }
            await Task.Delay(retryDelay, ct);
        }
    }

    /// <summary>
    /// Never throws for a lost module: the reason says what happened. ct only cancels the wait for
    /// earlier commands; one that was sent runs until its reply or the timeout.
    /// </summary>
    public Task<CommandReply> SendAsync(string module, string command, CancellationToken ct) =>
        SendAsync(seq => ModuleProtocol.EncodeCommand(seq, module, command), ct);

    /// <summary>ACK or CLEAR for a record of the module. Otherwise like SendAsync.</summary>
    public Task<CommandReply> SendAlarmAsync(string source, string command, uint id, string user, CancellationToken ct) =>
        SendAsync(seq => ModuleProtocol.EncodeAlarmCommand(seq, source, command, id, user), ct);

    private async Task<CommandReply> SendAsync(Func<uint, byte[]> encode, CancellationToken ct)
    {
        await _oneCommandAtATime.WaitAsync(ct);
        try
        {
            if (_session is not { } session) return new CommandReply(false, "MODULE_OFFLINE");
            var stream = session.Commands;
            // Not linked to ct: a caller that leaves must not stop the read in the middle of a frame,
            // which would make the socket unusable for the next command.
            using var timeout = new CancellationTokenSource(replyTimeout);
            try
            {
                var seq = ++_seq;
                await stream.WriteAsync(encode(seq), timeout.Token);
                return await ReadReplyAsync(stream, seq, timeout.Token);
            }
            catch (OperationCanceledException)
            {
                // The read may have stopped in the middle of a frame, so the socket is unusable.
                session.Close();
                return new CommandReply(false, "MODULE_TIMEOUT");
            }
            catch (Exception e) when (e is IOException or ObjectDisposedException or InvalidDataException)
            {
                session.Close();
                return new CommandReply(false, "MODULE_OFFLINE");
            }
        }
        finally
        {
            _oneCommandAtATime.Release();
        }
    }

    private static async Task<CommandReply> ReadReplyAsync(Stream stream, uint seq, CancellationToken ct)
    {
        while (true)
        {
            var frame = await ModuleProtocol.ReadFrameAsync(stream, ct);
            if (frame.Type == MessageType.Reply && frame.Seq == seq) return ModuleProtocol.DecodeReply(frame.Payload);
        }
    }

    private static async Task<TcpClient> ConnectAsync(int port, CancellationToken ct)
    {
        var client = new TcpClient { NoDelay = true };
        try
        {
            await client.ConnectAsync(IPAddress.Loopback, port, ct);
            return client;
        }
        catch
        {
            client.Dispose();
            throw;
        }
    }

    private sealed class Session(TcpClient commands, TcpClient states)
    {
        public NetworkStream Commands { get; } = commands.GetStream();

        /// <summary>Closing the state socket ends the read in RunAsync, which then reconnects both.</summary>
        public void Close()
        {
            commands.Dispose();
            states.Dispose();
        }
    }
}
