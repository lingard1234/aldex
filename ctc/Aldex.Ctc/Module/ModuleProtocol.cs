using System.Buffers.Binary;
using System.Text;
using Aldex.Ctc.Alarms;

namespace Aldex.Ctc.Module;

public enum MessageType : ushort { Command = 1, Reply = 2, State = 3, Alarm = 4, AlarmsSent = 5, AlarmCommand = 6 }

public sealed record Frame(MessageType Type, uint Seq, byte[] Payload);

public sealed record CommandReply(bool Accepted, string Reason);

public sealed record ModuleState(string Module, string State, double HeaterC, double ChamberTorr);

/// <summary>
/// One alarm record as the module has it now. Source is the module that owns it, Module whose alarm it is:
/// the source or SYSTEM. Run tells one Module process from the next, whose ids start at 1 again. Times are
/// simulation time.
/// </summary>
public sealed record ModuleAlarm(
    string Source, long Run, uint Id, string Module, string Code, AlarmState State, string Text, uint Count,
    long RaisedAtMs, long LastAtMs, long? AckedAtMs = null, long? ClearedAtMs = null, string? AckedBy = null, string? ClearedBy = null);

/// <summary>
/// Messages between the CTC and the Module process. Layout: docs/protocols.md.
/// The C++ side is module/ipc/src/Protocol.cpp; both test the same bytes.
/// </summary>
public static class ModuleProtocol
{
    public const int MaxTextBytes = byte.MaxValue;

    private const int HeaderSize = 6; // type + seq
    private const int MaxLength = 65_536;

    public static byte[] EncodeCommand(uint seq, string module, string command)
    {
        return Frame(MessageType.Command, seq, [.. Text(module), .. Text(command)]);
    }

    public static byte[] EncodeAlarmCommand(uint seq, string source, string command, uint id, string user)
    {
        var number = new byte[4];
        BinaryPrimitives.WriteUInt32LittleEndian(number, id);
        return Frame(MessageType.AlarmCommand, seq, [.. Text(source), .. Text(command), .. number, .. Text(user)]);
    }

    private static byte[] Frame(MessageType type, uint seq, byte[] payload)
    {
        var frame = new byte[4 + HeaderSize + payload.Length];
        BinaryPrimitives.WriteUInt32LittleEndian(frame, (uint)(HeaderSize + payload.Length));
        BinaryPrimitives.WriteUInt16LittleEndian(frame.AsSpan(4), (ushort)type);
        BinaryPrimitives.WriteUInt32LittleEndian(frame.AsSpan(6), seq);
        payload.CopyTo(frame, 4 + HeaderSize);
        return frame;
    }

    /// <summary>Throws EndOfStreamException when the peer closes, InvalidDataException on garbage.</summary>
    public static async Task<Frame> ReadFrameAsync(Stream stream, CancellationToken ct)
    {
        var prefix = new byte[4];
        await stream.ReadExactlyAsync(prefix, ct);
        var length = BinaryPrimitives.ReadUInt32LittleEndian(prefix);
        if (length is < HeaderSize or > MaxLength) throw new InvalidDataException($"frame length {length}");

        var body = new byte[length];
        await stream.ReadExactlyAsync(body, ct);
        return new Frame(
            (MessageType)BinaryPrimitives.ReadUInt16LittleEndian(body),
            BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(2)),
            body[HeaderSize..]);
    }

    public static CommandReply DecodeReply(ReadOnlySpan<byte> payload)
    {
        if (payload.IsEmpty) throw new InvalidDataException("empty reply");
        var accepted = payload[0] != 0;
        var rest = payload[1..];
        return new CommandReply(accepted, TakeText(ref rest));
    }

    public static ModuleState DecodeState(ReadOnlySpan<byte> payload)
    {
        var module = TakeText(ref payload);
        var state = TakeText(ref payload);
        if (payload.Length != 16) throw new InvalidDataException("state payload size");
        return new ModuleState(
            module,
            state,
            BinaryPrimitives.ReadDoubleLittleEndian(payload),
            BinaryPrimitives.ReadDoubleLittleEndian(payload[8..]));
    }

    public static ModuleAlarm DecodeAlarm(ReadOnlySpan<byte> payload)
    {
        var source = TakeText(ref payload);
        var run = BinaryPrimitives.ReadInt64LittleEndian(Take(ref payload, 8));
        var id = BinaryPrimitives.ReadUInt32LittleEndian(Take(ref payload, 4));
        var module = TakeText(ref payload);
        var code = TakeText(ref payload);
        var state = TakeText(ref payload) switch
        {
            "RECORDED" => AlarmState.Recorded,
            "ACTIVE" => AlarmState.Active,
            "ACKED" => AlarmState.Acked,
            "CLEARED" => AlarmState.Cleared,
            var other => throw new InvalidDataException($"alarm state {other}"),
        };
        var text = TakeText(ref payload);
        var count = BinaryPrimitives.ReadUInt32LittleEndian(Take(ref payload, 4));
        var raisedAtMs = BinaryPrimitives.ReadInt64LittleEndian(Take(ref payload, 8));
        var lastAtMs = BinaryPrimitives.ReadInt64LittleEndian(Take(ref payload, 8));
        var ackedAtMs = BinaryPrimitives.ReadInt64LittleEndian(Take(ref payload, 8));
        var clearedAtMs = BinaryPrimitives.ReadInt64LittleEndian(Take(ref payload, 8));
        var ackedBy = TakeText(ref payload);
        var clearedBy = TakeText(ref payload);
        if (!payload.IsEmpty) throw new InvalidDataException("alarm payload size");
        return new ModuleAlarm(
            source, run, id, module, code, state, text, count, raisedAtMs, lastAtMs,
            ackedAtMs < 0 ? null : ackedAtMs,
            clearedAtMs < 0 ? null : clearedAtMs,
            ackedBy.Length == 0 ? null : ackedBy,
            clearedBy.Length == 0 ? null : clearedBy);
    }

    /// <summary>The module that has sent all its alarms.</summary>
    public static string DecodeAlarmsSent(ReadOnlySpan<byte> payload) => TakeText(ref payload);

    private static ReadOnlySpan<byte> Take(ref ReadOnlySpan<byte> payload, int size)
    {
        if (payload.Length < size) throw new InvalidDataException("number is cut off");
        var bytes = payload[..size];
        payload = payload[size..];
        return bytes;
    }

    // One length byte, then UTF-8.
    private static byte[] Text(string value)
    {
        var bytes = Encoding.UTF8.GetBytes(value);
        if (bytes.Length > MaxTextBytes) throw new ArgumentException($"text longer than {MaxTextBytes} bytes", nameof(value));
        return [(byte)bytes.Length, .. bytes];
    }

    private static string TakeText(ref ReadOnlySpan<byte> payload)
    {
        if (payload.IsEmpty || payload.Length - 1 < payload[0]) throw new InvalidDataException("text is cut off");
        var text = Encoding.UTF8.GetString(payload.Slice(1, payload[0]));
        payload = payload[(1 + payload[0])..];
        return text;
    }
}
