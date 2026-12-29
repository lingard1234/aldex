using System.Text;
using Aldex.Ctc.Module;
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
        0x1F, 0, 0, 0, 3, 0, 1, 0, 0, 0, 3, "PM1", 4, "IDLE",
        0, 0, 0, 0, 0, 0xC0, 0x72, 0x40, 0, 0, 0, 0, 0, 0, 0xE0, 0x3F);

    [Fact]
    public void Command_MatchesTheSharedBytes() =>
        Assert.Equal(Command, ModuleProtocol.EncodeCommand(7, "PM1", "ENABLE"));

    [Fact]
    public async Task ReplyAndState_AreReadFromTheSharedBytes()
    {
        using var stream = new MemoryStream([.. Reply, .. State]);

        var reply = await ModuleProtocol.ReadFrameAsync(stream, default);
        Assert.Equal((MessageType.Reply, 7u), (reply.Type, reply.Seq));
        Assert.Equal(new CommandReply(false, "NO_WAFER"), ModuleProtocol.DecodeReply(reply.Payload));

        var state = await ModuleProtocol.ReadFrameAsync(stream, default);
        Assert.Equal(new ModuleState("PM1", "IDLE", 300.0, 0.5), ModuleProtocol.DecodeState(state.Payload));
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
