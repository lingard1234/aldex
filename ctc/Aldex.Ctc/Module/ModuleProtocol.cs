using System.Buffers.Binary;
using System.Text;

namespace Aldex.Ctc.Module;

public enum MessageType : ushort { Command = 1, Reply = 2, State = 3 }

public sealed record Frame(MessageType Type, uint Seq, byte[] Payload);

public sealed record CommandReply(bool Accepted, string Reason);

public sealed record ModuleState(string Module, string State, double HeaterC, double ChamberTorr);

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
        byte[] payload = [.. Text(module), .. Text(command)];
        var frame = new byte[4 + HeaderSize + payload.Length];
        BinaryPrimitives.WriteUInt32LittleEndian(frame, (uint)(HeaderSize + payload.Length));
        BinaryPrimitives.WriteUInt16LittleEndian(frame.AsSpan(4), (ushort)MessageType.Command);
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
