using System.Text;
using Aldex.Ctc.Alarms;
using Aldex.Ctc.Module;
using Aldex.Ctc.Scheduling;
using Xunit;

namespace Aldex.Ctc.Tests;

/// <summary>The byte sequences are repeated in module/ipc/tests/protocol_test.cpp.</summary>
public class ModuleProtocolTests
{
    private static byte[] Bytes(params object[] parts) =>
        [.. parts.SelectMany(p => p is string s ? Encoding.ASCII.GetBytes(s) : [Convert.ToByte(p)])];

    public static readonly byte[] Command = Bytes(0x11, 0, 0, 0, 1, 0, 7, 0, 0, 0, 3, "PM1", 6, "ENABLE");
    public static readonly byte[] Reply = Bytes(0x10, 0, 0, 0, 2, 0, 7, 0, 0, 0, 0, 8, "NO_WAFER");
    public static readonly byte[] State = Bytes(
        0x2C, 0, 0, 0, 3, 0, 1, 0, 0, 0, 3, "PM1", 4, "IDLE",
        0, 0, 0, 0, 0, 0xC0, 0x72, 0x40, 0, 0, 0, 0, 0, 0, 0xE0, 0x3F,
        1, 7, "PARTIAL", 12, 0, 0, 0);

    public static readonly byte[] TransferState = Bytes(
        0x38, 0, 0, 0, 7, 0, 1, 0, 0, 0, 3, "TMC",
        4, "IDLE", 4, "NONE", 0, 4, "HOLD", 1, "x", 1, 3, "ATM", 4, "NONE", 0, 6, "VACUUM", 4, "NONE", 1,
        0xFE, 0xFF, 0xFF, 0x01);

    public static readonly byte[] Alarm = Bytes(
        0x57, 0, 0, 0, 4, 0, 1, 0, 0, 0, 3, "PM1", 9, 0, 0, 0, 0, 0, 0, 0, 7, 0, 0, 0, 3, "PM1", 8, "PM-PD-01", 5, "ACKED", 4, "leak", 2, 0, 0, 0,
        0x10, 0x27, 0, 0, 0, 0, 0, 0, 0x20, 0x4E, 0, 0, 0, 0, 0, 0, 0x30, 0x75, 0, 0, 0, 0, 0, 0,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 3, "kim", 0);
    public static readonly byte[] AlarmsSent = Bytes(0x0A, 0, 0, 0, 5, 0, 2, 0, 0, 0, 3, "PM1");
    public static readonly byte[] AlarmCommand = Bytes(0x16, 0, 0, 0, 6, 0, 8, 0, 0, 0, 3, "PM1", 3, "ACK", 7, 0, 0, 0, 3, "kim");

    /// <summary>Both state frames, as the Module sends them.</summary>
    public static byte[] Encode(EquipmentStatus s)
    {
        byte[] Text(string text) => [(byte)text.Length, .. Encoding.ASCII.GetBytes(text)];
        byte[] Flag(bool value) => [(byte)(value ? 1 : 0)];
        byte[] Unit(TransferUnit u) => [.. Text(u.State), .. Text(u.Alarm), .. Flag(u.Wafer)];
        var (p, t) = (s.Pm1, s.Transfer);
        byte[] values = [.. BitConverter.GetBytes(p.HeaterC), .. BitConverter.GetBytes(p.ChamberTorr)];
        byte[] pm = [.. Text("PM1"), .. Text(p.State), .. values, .. Flag(p.Wafer), .. Text("NONE"), .. BitConverter.GetBytes(p.Cycles)];
        byte[] units = [.. Unit(t.Atm), .. Unit(t.Vtm), .. Unit(t.Lla), .. Unit(t.Llb)];
        byte[] tmc = [.. Text("TMC"), .. units, .. BitConverter.GetBytes(t.LoadPort)];
        return [(byte)(pm.Length + 6), 0, 0, 0, 3, 0, 1, 0, 0, 0, .. pm, (byte)(tmc.Length + 6), 0, 0, 0, 7, 0, 1, 0, 0, 0, .. tmc];
    }

    [Fact]
    public void AlarmCommand_MatchesTheSharedBytes() =>
        Assert.Equal(AlarmCommand, ModuleProtocol.EncodeAlarmCommand(8, "PM1", "ACK", 7, "kim"));

    [Fact]
    public async Task Alarms_AreReadFromTheSharedBytes()
    {
        using var stream = new MemoryStream([.. Alarm, .. AlarmsSent]);
        var alarm = await ModuleProtocol.ReadFrameAsync(stream, default);
        Assert.Equal(MessageType.Alarm, alarm.Type);
        Assert.Equal(
            new ModuleAlarm("PM1", 9, 7, "PM1", "PM-PD-01", AlarmState.Acked, "leak", 2, 10_000, 20_000, 30_000, AckedBy: "kim"),
            ModuleProtocol.DecodeAlarm(alarm.Payload));
        for (var size = 0; size < alarm.Payload.Length; size++)
        {
            Assert.Throws<InvalidDataException>(() => ModuleProtocol.DecodeAlarm(alarm.Payload.AsSpan(0, size)));
        }

        var sent = await ModuleProtocol.ReadFrameAsync(stream, default);
        Assert.Equal(MessageType.AlarmsSent, sent.Type);
        Assert.Equal("PM1", ModuleProtocol.DecodeAlarmsSent(sent.Payload));
    }

    [Fact]
    public void Command_MatchesTheSharedBytes() =>
        Assert.Equal(Command, ModuleProtocol.EncodeCommand(7, "PM1", "ENABLE"));

    [Fact]
    public async Task ReplyAndState_AreReadFromTheSharedBytes()
    {
        using var stream = new MemoryStream([.. Reply, .. State, .. TransferState]);

        var reply = await ModuleProtocol.ReadFrameAsync(stream, default);
        Assert.Equal((MessageType.Reply, 7u), (reply.Type, reply.Seq));
        Assert.Equal(new CommandReply(false, "NO_WAFER"), ModuleProtocol.DecodeReply(reply.Payload));

        var state = await ModuleProtocol.ReadFrameAsync(stream, default);
        Assert.Equal(new ModuleState("PM1", "IDLE", 300.0, 0.5, true, WaferResult.Partial, 12), ModuleProtocol.DecodeState(state.Payload));

        var transfer = await ModuleProtocol.ReadFrameAsync(stream, default);
        Assert.Equal(
            new TransferState(new("IDLE", "NONE", false), new("HOLD", "x", true), new("ATM", "NONE", false), new("VACUUM", "NONE", true), 0x01FF_FFFE),
            ModuleProtocol.DecodeTransferState(transfer.Payload));
    }

    [Fact]
    public async Task ImpossibleLength_IsRejected()
    {
        using var stream = new MemoryStream([0xFF, 0xFF, 0xFF, 0xFF]);
        await Assert.ThrowsAsync<InvalidDataException>(() => ModuleProtocol.ReadFrameAsync(stream, default));
    }

    [Fact]
    public void CutOffPayload_IsRejected()
    {
        Assert.Throws<InvalidDataException>(() => ModuleProtocol.DecodeState([3, (byte)'P']));
        Assert.Throws<InvalidDataException>(() => ModuleProtocol.DecodeReply([]));
    }
}
