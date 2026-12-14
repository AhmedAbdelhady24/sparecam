using System.Buffers.Binary;
using System.Text;

namespace SpareCam;

public enum MessageType : byte
{
    Hello = 1,
    Video = 2,
    Audio = 3,
    Control = 4,
    Ping = 5,
    Pong = 6,
    PairReject = 7,
}

public abstract record StreamMessage
{
    public sealed record Hello(Dictionary<string, JsonValue> Fields) : StreamMessage;
    public sealed record Video(long PtsUs, int Width, int Height, byte[] Jpeg) : StreamMessage;
    public sealed record Audio(long PtsUs, int SampleRate, int Channels, byte[] Pcm) : StreamMessage;
    public sealed record Control(Dictionary<string, JsonValue> Fields) : StreamMessage;
    public sealed record Ping : StreamMessage;
    public sealed record Pong : StreamMessage;
    public sealed record PairReject(string Reason) : StreamMessage;
}

public sealed class ControlState
{
    public string Facing { get; set; } = "back";
    public bool Torch { get; set; }
    public double Zoom { get; set; } = 1.0;
    public double Ev { get; set; }
    public string WhiteBalance { get; set; } = "auto";
    public string Preset { get; set; } = "balanced";
    public int Width { get; set; } = 1280;
    public int Height { get; set; } = 720;
    public int Fps { get; set; } = 24;
    public int JpegQuality { get; set; } = 60;
    public bool Mic { get; set; } = true;
    public string Buffer { get; set; } = "latest";

    public void ApplyPreset()
    {
        switch (Preset)
        {
            case "latency":
                Width = 640;
                Height = 480;
                Fps = 15;
                JpegQuality = 45;
                Buffer = "latest";
                break;
            case "quality":
                Width = 1920;
                Height = 1080;
                Fps = 30;
                JpegQuality = 80;
                Buffer = "smooth";
                break;
            default:
                Preset = "balanced";
                Width = 1280;
                Height = 720;
                Fps = 24;
                JpegQuality = 60;
                Buffer = "latest";
                break;
        }
    }

    public static ControlState FromJson(Dictionary<string, JsonValue> fields) => new()
    {
        Facing = fields["facing"].AsString(),
        Torch = fields["torch"].AsBool(),
        Zoom = fields["zoom"].AsDouble(),
        Ev = fields["ev"].AsDouble(),
        WhiteBalance = fields["wb"].AsString(),
        Preset = fields["preset"].AsString(),
        Width = fields["width"].AsInt(),
        Height = fields["height"].AsInt(),
        Fps = fields["fps"].AsInt(),
        JpegQuality = fields["jpegQuality"].AsInt(),
        Mic = fields["mic"].AsBool(),
        Buffer = fields["buffer"].AsString(),
    };
}

public static class FrameCodec
{
    public const int MaxBody = 8_000_000;

    public static byte[] EncodeHelloDesktop(string name, string pairing, int version = 1) =>
        Frame(MessageType.Hello, Json(
            ("role", "desktop"),
            ("name", name),
            ("version", version),
            ("pairing", pairing)));

    public static byte[] EncodeHelloPhone(string name, int width, int height, int fps, bool audio, int version = 1) =>
        Frame(MessageType.Hello, Json(
            ("role", "phone"),
            ("name", name),
            ("version", version),
            ("width", width),
            ("height", height),
            ("fps", fps),
            ("audio", audio)));

    public static byte[] EncodeControl(ControlState state) =>
        Frame(MessageType.Control, Json(
            ("type", "set"),
            ("facing", state.Facing),
            ("torch", state.Torch),
            ("zoom", state.Zoom),
            ("ev", state.Ev),
            ("wb", state.WhiteBalance),
            ("preset", state.Preset),
            ("width", state.Width),
            ("height", state.Height),
            ("fps", state.Fps),
            ("jpegQuality", state.JpegQuality),
            ("mic", state.Mic),
            ("buffer", state.Buffer)));

    public static byte[] EncodeVideo(long ptsUs, int width, int height, byte[] jpeg)
    {
        var payload = new byte[12 + jpeg.Length];
        BinaryPrimitives.WriteUInt64LittleEndian(payload, unchecked((ulong)ptsUs));
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(8), (ushort)width);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(10), (ushort)height);
        jpeg.CopyTo(payload.AsSpan(12));
        return Frame(MessageType.Video, payload);
    }

    public static byte[] EncodeAudio(long ptsUs, int sampleRate, int channels, byte[] pcm)
    {
        var payload = new byte[14 + pcm.Length];
        BinaryPrimitives.WriteUInt64LittleEndian(payload, unchecked((ulong)ptsUs));
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8), (uint)sampleRate);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(12), (ushort)channels);
        pcm.CopyTo(payload.AsSpan(14));
        return Frame(MessageType.Audio, payload);
    }

    public static byte[] EncodePing() => Frame(MessageType.Ping, Array.Empty<byte>());

    public static byte[] EncodePong() => Frame(MessageType.Pong, Array.Empty<byte>());

    public static byte[] EncodePairReject(string reason) =>
        Frame(MessageType.PairReject, Json(("reason", reason)));

    public static byte[] EncodeBeacon(string name, int port, string id, int version = 1) =>
        Encoding.UTF8.GetBytes(FlatJson.Encode(new (string, object?)[]
        {
            ("app", "sparecam"),
            ("v", version),
            ("name", name),
            ("port", port),
            ("id", id),
        }));

    public static List<StreamMessage> DecodeAll(ReadOnlySpan<byte> blob)
    {
        var messages = new List<StreamMessage>();
        var offset = 0;
        while (offset < blob.Length)
        {
            if (offset + 4 > blob.Length)
            {
                throw new FormatException("truncated length");
            }
            var length = BinaryPrimitives.ReadInt32LittleEndian(blob.Slice(offset, 4));
            offset += 4;
            if (length < 1 || length > MaxBody)
            {
                throw new FormatException("bad length");
            }
            if (offset + length > blob.Length)
            {
                throw new FormatException("truncated body");
            }
            var body = blob.Slice(offset, length);
            offset += length;
            messages.Add(Decode((MessageType)body[0], body[1..]));
        }
        return messages;
    }

    public static byte[] Frame(MessageType type, byte[] payload)
    {
        var rest = 1 + payload.Length;
        var message = new byte[4 + rest];
        BinaryPrimitives.WriteInt32LittleEndian(message, rest);
        message[4] = (byte)type;
        payload.CopyTo(message.AsSpan(5));
        return message;
    }

    private static byte[] Json(params (string Key, object? Value)[] fields) =>
        Encoding.UTF8.GetBytes(FlatJson.Encode(fields));

    private static StreamMessage Decode(MessageType type, ReadOnlySpan<byte> payload)
    {
        switch (type)
        {
            case MessageType.Hello:
                return new StreamMessage.Hello(FlatJson.Parse(Encoding.UTF8.GetString(payload)));
            case MessageType.Control:
                return new StreamMessage.Control(FlatJson.Parse(Encoding.UTF8.GetString(payload)));
            case MessageType.PairReject:
            {
                var fields = FlatJson.Parse(Encoding.UTF8.GetString(payload));
                return new StreamMessage.PairReject(fields["reason"].AsString());
            }
            case MessageType.Ping:
                return new StreamMessage.Ping();
            case MessageType.Pong:
                return new StreamMessage.Pong();
            case MessageType.Video:
            {
                var pts = BinaryPrimitives.ReadInt64LittleEndian(payload);
                var width = BinaryPrimitives.ReadUInt16LittleEndian(payload.Slice(8, 2));
                var height = BinaryPrimitives.ReadUInt16LittleEndian(payload.Slice(10, 2));
                return new StreamMessage.Video(pts, width, height, payload[12..].ToArray());
            }
            case MessageType.Audio:
            {
                var pts = BinaryPrimitives.ReadInt64LittleEndian(payload);
                var rate = BinaryPrimitives.ReadInt32LittleEndian(payload.Slice(8, 4));
                var channels = BinaryPrimitives.ReadUInt16LittleEndian(payload.Slice(12, 2));
                return new StreamMessage.Audio(pts, rate, channels, payload[14..].ToArray());
            }
            default:
                throw new FormatException("unknown message type");
        }
    }
}
