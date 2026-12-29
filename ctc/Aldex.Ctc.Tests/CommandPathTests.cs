using System.Net;
using System.Net.Sockets;
using System.Text.Json.Nodes;
using Aldex.Ctc.Mmi;
using Aldex.Ctc.Module;
using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>A fake Module process and a fake MMI around the real CTC, over real sockets.</summary>
public sealed class CommandPathTests : IAsyncDisposable
{
    private static readonly TimeSpan Short = TimeSpan.FromMilliseconds(50);

    private readonly CancellationTokenSource _stop = new(TimeSpan.FromSeconds(20));
    private readonly TcpListener _commands = new(IPAddress.Loopback, 0);
    private readonly TcpListener _states = new(IPAddress.Loopback, 0);
    private readonly Task _ctc;
    private readonly TcpClient _mmi = new();
    private readonly StreamReader _reader;
    private readonly StreamWriter _writer;

    public CommandPathTests()
    {
        _commands.Start();
        _states.Start();
        var link = new ModuleLink(PortOf(_commands), PortOf(_states), Short, 5 * Short);
        var server = new MmiServer(0, Short, link);
        server.Start();
        _ctc = Task.WhenAll(link.RunAsync(_stop.Token), server.RunAsync(_stop.Token));
        _mmi.Connect(IPAddress.Loopback, server.Port);
        _reader = new StreamReader(_mmi.GetStream());
        _writer = new StreamWriter(_mmi.GetStream()) { AutoFlush = true };
    }

    public async ValueTask DisposeAsync()
    {
        await _stop.CancelAsync();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => _ctc);
        _mmi.Dispose();
        _commands.Stop();
        _states.Stop();
        _stop.Dispose();
    }

    [Fact]
    public async Task StateAndCommand_PassThroughTheCtc()
    {
        using var commands = await _commands.AcceptTcpClientAsync(_stop.Token);
        using var states = await _states.AcceptTcpClientAsync(_stop.Token);
        await states.GetStream().WriteAsync(ModuleProtocolTests.State, _stop.Token);
        var pm1 = await NextAsync(m => (string?)m["type"] == "state" && (bool)Pm1(m)["online"]!);
        Assert.Equal("IDLE", (string?)Pm1(pm1)["state"]);
        Assert.Equal(300.0, (double)Pm1(pm1)["heaterC"]!);
        Assert.Equal(0.5, (double)Pm1(pm1)["chamberTorr"]!);

        await _writer.WriteLineAsync("""{"type":"command","seq":42,"module":"PM1","command":"RUN"}""");
        var command = await ModuleProtocol.ReadFrameAsync(commands.GetStream(), _stop.Token);
        Assert.Equal(ModuleProtocol.EncodeCommand(command.Seq, "PM1", "RUN")[10..], command.Payload);
        var answer = ModuleProtocolTests.Reply.ToArray();
        BitConverter.TryWriteBytes(answer.AsSpan(6), command.Seq);
        await commands.GetStream().WriteAsync(answer, _stop.Token);

        await AssertReplyAsync(42, "NO_WAFER");
    }

    [Fact]
    public async Task LostModule_GoesOfflineAndComesBack()
    {
        using (await _commands.AcceptTcpClientAsync(_stop.Token))
        using (var states = await _states.AcceptTcpClientAsync(_stop.Token))
        {
            await states.GetStream().WriteAsync(ModuleProtocolTests.State, _stop.Token);
            await NextAsync(m => (string?)m["type"] == "state" && (bool)Pm1(m)["online"]!);
        }
        await NextAsync(m => (string?)m["type"] == "state" && !(bool)Pm1(m)["online"]!);

        using var commandsAgain = await _commands.AcceptTcpClientAsync(_stop.Token);
        using var statesAgain = await _states.AcceptTcpClientAsync(_stop.Token);
        await statesAgain.GetStream().WriteAsync(ModuleProtocolTests.State, _stop.Token);
        await NextAsync(m => (string?)m["type"] == "state" && (bool)Pm1(m)["online"]!);
    }

    [Fact]
    public async Task CommandWithoutReply_TimesOut()
    {
        using var commands = await _commands.AcceptTcpClientAsync(_stop.Token);
        using var states = await _states.AcceptTcpClientAsync(_stop.Token);
        await states.GetStream().WriteAsync(ModuleProtocolTests.State, _stop.Token);
        await NextAsync(m => (string?)m["type"] == "state" && (bool)Pm1(m)["online"]!);

        await _writer.WriteLineAsync("""{"type":"command","seq":1,"module":"PM1","command":"RUN"}""");
        await AssertReplyAsync(1, "MODULE_TIMEOUT");
    }

    [Theory]
    [InlineData("not json")]
    [InlineData("{}")]
    [InlineData("""{"seq":"x","module":"PM1","command":"RUN"}""")]
    [InlineData("[]")]
    public async Task BadLine_IsAnsweredAndTheConnectionSurvives(string line)
    {
        await _writer.WriteLineAsync(line);
        await AssertReplyAsync(0, "BAD_MESSAGE");
        await NextAsync(m => (string?)m["type"] == "state");
    }

    private static int PortOf(TcpListener listener) => ((IPEndPoint)listener.LocalEndpoint).Port;

    private static JsonNode Pm1(JsonNode message) => message["modules"]![0]!;

    private async Task AssertReplyAsync(long seq, string reason)
    {
        var reply = await NextAsync(m => (string?)m["type"] == "reply");
        Assert.Equal(seq, (long)reply["seq"]!);
        Assert.False((bool)reply["accepted"]!);
        Assert.Equal(reason, (string?)reply["reason"]);
    }

    private async Task<JsonNode> NextAsync(Func<JsonNode, bool> wanted)
    {
        while (true)
        {
            var line = await _reader.ReadLineAsync(_stop.Token);
            Assert.NotNull(line);
            var message = JsonNode.Parse(line)!;
            if (wanted(message)) return message;
        }
    }
}
