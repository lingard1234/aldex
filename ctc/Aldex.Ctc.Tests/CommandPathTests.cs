using System.Buffers.Binary;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text.Json.Nodes;
using Aldex.Ctc.Alarms;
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
    private readonly ModuleLink _link;
    private readonly Task _ctc;
    private readonly TcpClient _mmi = new();
    private readonly StreamReader _reader;
    private readonly StreamWriter _writer;

    public CommandPathTests()
    {
        _commands.Start();
        _states.Start();
        var alarms = AlarmTests.NewBook();
        _link = new ModuleLink(PortOf(_commands), PortOf(_states), Short, 5 * Short, alarms);
        var clock = Stopwatch.StartNew();
        var jobs = new JobService(new AutoTransfer(alarms, "R", 295, _ => { }), _link, () => clock.Elapsed, _ => { });
        var server = new MmiServer(0, Short, _link, alarms, jobs);
        server.Start();
        _ctc = Task.WhenAll(_link.RunAsync(_stop.Token), server.RunAsync(_stop.Token), jobs.RunAsync(_stop.Token));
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
        await commands.GetStream().WriteAsync(ReplyTo(command.Seq), _stop.Token);

        await AssertReplyAsync(42, "NO_WAFER");
    }

    // ALM-01: module -> CTC -> MMI, and the ACK back to the record the module knows.
    [Fact]
    public async Task AlarmAndItsAck_PassThroughTheCtc()
    {
        using var commands = await _commands.AcceptTcpClientAsync(_stop.Token);
        using var states = await _states.AcceptTcpClientAsync(_stop.Token);
        await states.GetStream().WriteAsync(ModuleProtocolTests.Alarm, _stop.Token);
        var alarm = await NextAsync(m => (string?)m["type"] == "alarm");
        Assert.Equal(
            ("PM-PD-01", "Pump-down timeout", "ALARM", "PM1", "ACKED", "leak"),
            ((string?)alarm["code"], (string?)alarm["name"], (string?)alarm["grade"], (string?)alarm["module"],
                (string?)alarm["state"], (string?)alarm["text"]));
        Assert.Equal((10_000, 30_000, "kim"), ((long)alarm["raisedAtMs"]!, (long)alarm["ackedAtMs"]!, (string?)alarm["ackedBy"]));
        Assert.Null(alarm["clearedAtMs"]);
        Assert.False(string.IsNullOrEmpty((string?)alarm["guide"]));

        var id = (int)alarm["id"]!;
        await _writer.WriteLineAsync($$"""{"type":"alarmCommand","seq":9,"id":{{id}},"command":"CLEAR","user":"lee"}""");
        var command = await ModuleProtocol.ReadFrameAsync(commands.GetStream(), _stop.Token);
        Assert.Equal(ModuleProtocol.EncodeAlarmCommand(command.Seq, "PM1", "CLEAR", 7, "lee")[10..], command.Payload);
        await commands.GetStream().WriteAsync(ReplyTo(command.Seq), _stop.Token);
        await AssertReplyAsync(9, "NO_WAFER"); // whatever the module answers
    }

    // MMI -> job -> first command to the robot. By hand the robot is then out of reach.
    [Fact]
    public async Task Job_StartsTheRobotAndKeepsManualCommandsOut()
    {
        using var commands = await _commands.AcceptTcpClientAsync(_stop.Token);
        using var states = await _states.AcceptTcpClientAsync(_stop.Token);
        await _writer.WriteLineAsync("""{"type":"command","seq":1,"module":"JOB","command":"START"}""");
        await AssertReplyAsync(1, "MODULE_OFFLINE");

        var idle = new FakeModule().Status;
        await states.GetStream().WriteAsync(ModuleProtocolTests.Encode(idle), _stop.Token);
        await NextAsync(m => (string?)m["type"] == "state" && (bool)Pm1(m)["online"]! && m["job"] is null);
        await _writer.WriteLineAsync("""{"type":"command","seq":2,"module":"JOB","command":"START 1-3"}""");
        var reply = await NextAsync(m => (string?)m["type"] == "reply");
        Assert.Equal((2, true), ((long)reply["seq"]!, (bool)reply["accepted"]!));

        var command = await ModuleProtocol.ReadFrameAsync(commands.GetStream(), _stop.Token);
        Assert.Equal(ModuleProtocol.EncodeCommand(command.Seq, "TMC", "MOVE LP1 LLA")[10..], command.Payload);
        await commands.GetStream().WriteAsync(ReplyTo(command.Seq), _stop.Token);
        var job = (await NextAsync(m => m["job"] is not null))["job"]!;
        Assert.Equal(("PJ1", "Processing", 0, 3), ((string?)job["id"], (string?)job["state"], (int)job["done"]!, (int)job["total"]!));

        await _writer.WriteLineAsync("""{"type":"command","seq":3,"module":"TMC","command":"PUMP LLA"}""");
        await AssertReplyAsync(3, "JOB_RUNNING");
        await _writer.WriteLineAsync("""{"type":"command","seq":4,"module":"PM1","command":"RUN"}""");
        await AssertReplyAsync(4, "JOB_RUNNING");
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

    [Fact]
    public async Task MmiLeavingDuringACommand_DoesNotBreakTheNextOne()
    {
        using var commands = await _commands.AcceptTcpClientAsync(_stop.Token);
        using var states = await _states.AcceptTcpClientAsync(_stop.Token);
        await states.GetStream().WriteAsync(ModuleProtocolTests.State, _stop.Token);
        await NextAsync(m => (string?)m["type"] == "state" && (bool)Pm1(m)["online"]!);

        using var gone = new CancellationTokenSource();
        var first = _link.SendAsync("PM1", "RUN", gone.Token);
        var firstSeq = (await ModuleProtocol.ReadFrameAsync(commands.GetStream(), _stop.Token)).Seq;
        var answer = ReplyTo(firstSeq);
        await commands.GetStream().WriteAsync(answer.AsMemory(0, 7), _stop.Token); // half a frame
        await gone.CancelAsync();
        await commands.GetStream().WriteAsync(answer.AsMemory(7), _stop.Token);
        Assert.Equal("NO_WAFER", (await first).Reason);

        var second = _link.SendAsync("PM1", "RUN", _stop.Token);
        var secondSeq = (await ModuleProtocol.ReadFrameAsync(commands.GetStream(), _stop.Token)).Seq;
        await commands.GetStream().WriteAsync(ReplyTo(secondSeq), _stop.Token);
        Assert.Equal("NO_WAFER", (await second).Reason);
    }

    [Fact]
    public async Task TextTooLongForTheModule_IsAnsweredWithItsSeq()
    {
        await _writer.WriteLineAsync($$"""{"type":"command","seq":3,"module":"PM1","command":"{{new string('A', 256)}}"}""");
        await AssertReplyAsync(3, "BAD_MESSAGE");
    }

    [Theory]
    [InlineData("not json")]
    [InlineData("{}")]
    [InlineData("""{"seq":"x","module":"PM1","command":"RUN"}""")]
    [InlineData("[]")]
    [InlineData("""{"type":"alarmCommand","seq":0,"id":1,"command":"ACK"}""")]
    [InlineData("""{"type":"alarmCommand","seq":0,"id":1,"command":"ACK","user":" "}""")]
    [InlineData("""{"type":"alarmCommand","seq":0,"id":"x","command":"ACK","user":"kim"}""")]
    public async Task BadLine_IsAnsweredAndTheConnectionSurvives(string line)
    {
        await _writer.WriteLineAsync(line);
        await AssertReplyAsync(0, "BAD_MESSAGE");
        await NextAsync(m => (string?)m["type"] == "state");
    }

    private static int PortOf(TcpListener listener) => ((IPEndPoint)listener.LocalEndpoint).Port;

    private static byte[] ReplyTo(uint seq)
    {
        var answer = ModuleProtocolTests.Reply.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(answer.AsSpan(6), seq);
        return answer;
    }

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
