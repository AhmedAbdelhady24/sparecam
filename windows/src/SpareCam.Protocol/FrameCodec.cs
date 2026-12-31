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
    public int Rotation { get; set; }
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
    public bool Mirror { get; set; }
    public bool DeskView { get; set; }
    public string DeskPreset { get; set; } = "custom";
    public double DeskX0 { get; set; }
    public double DeskY0 { get; set; }
    public double DeskX1 { get; set; } = 1.0;
    public double DeskY1 { get; set; }
    public double DeskX2 { get; set; } = 1.0;
    public double DeskY2 { get; set; } = 1.0;
    public double DeskX3 { get; set; }
    public double DeskY3 { get; set; } = 1.0;
    public bool DeskFallback { get; set; }

    // Front starts mirrored; back starts off.
    public static bool DefaultMirror(string facing) =>
        string.Equals(facing, "front", StringComparison.OrdinalIgnoreCase);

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
                Buffer = "latest";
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

    public static ControlState FromJson(Dictionary<string, JsonValue> fields)
    {
        var state = new ControlState();
        if (fields.TryGetValue("facing", out var facing)) state.Facing = facing.AsString();
        if (fields.TryGetValue("torch", out var torch)) state.Torch = torch.AsBool();
        if (fields.TryGetValue("rotation", out var rotation)) state.Rotation = rotation.AsInt();
        if (fields.TryGetValue("zoom", out var zoom)) state.Zoom = zoom.AsDouble();
        if (fields.TryGetValue("ev", out var ev)) state.Ev = ev.AsDouble();
        if (fields.TryGetValue("wb", out var wb)) state.WhiteBalance = wb.AsString();
        if (fields.TryGetValue("preset", out var preset)) state.Preset = preset.AsString();
        if (fields.TryGetValue("width", out var width)) state.Width = width.AsInt();
        if (fields.TryGetValue("height", out var height)) state.Height = height.AsInt();
        if (fields.TryGetValue("fps", out var fps)) state.Fps = fps.AsInt();
        if (fields.TryGetValue("jpegQuality", out var quality)) state.JpegQuality = quality.AsInt();
        if (fields.TryGetValue("mic", out var mic)) state.Mic = mic.AsBool();
        if (fields.TryGetValue("buffer", out var buffer)) state.Buffer = buffer.AsString();
        if (fields.TryGetValue("mirror", out var mirror)) state.Mirror = mirror.AsBool();
        if (fields.TryGetValue("deskView", out var deskView)) state.DeskView = deskView.AsBool();
        if (fields.TryGetValue("deskPreset", out var deskPreset)) state.DeskPreset = deskPreset.AsString();
        if (fields.TryGetValue("deskX0", out var deskX0)) state.DeskX0 = deskX0.AsDouble();
        if (fields.TryGetValue("deskY0", out var deskY0)) state.DeskY0 = deskY0.AsDouble();
        if (fields.TryGetValue("deskX1", out var deskX1)) state.DeskX1 = deskX1.AsDouble();
        if (fields.TryGetValue("deskY1", out var deskY1)) state.DeskY1 = deskY1.AsDouble();
        if (fields.TryGetValue("deskX2", out var deskX2)) state.DeskX2 = deskX2.AsDouble();
        if (fields.TryGetValue("deskY2", out var deskY2)) state.DeskY2 = deskY2.AsDouble();
        if (fields.TryGetValue("deskX3", out var deskX3)) state.DeskX3 = deskX3.AsDouble();
        if (fields.TryGetValue("deskY3", out var deskY3)) state.DeskY3 = deskY3.AsDouble();
        if (fields.TryGetValue("deskFallback", out var deskFallback)) state.DeskFallback = deskFallback.AsBool();
        return state;
    }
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
            ("rotation", state.Rotation),
            ("zoom", state.Zoom),
            ("ev", state.Ev),
            ("wb", state.WhiteBalance),
            ("preset", state.Preset),
            ("width", state.Width),
            ("height", state.Height),
            ("fps", state.Fps),
            ("jpegQuality", state.JpegQuality),
            ("mic", state.Mic),
            ("buffer", state.Buffer),
            ("mirror", state.Mirror),
            ("deskView", state.DeskView),
            ("deskPreset", state.DeskPreset),
            ("deskX0", state.DeskX0),
            ("deskY0", state.DeskY0),
            ("deskX1", state.DeskX1),
            ("deskY1", state.DeskY1),
            ("deskX2", state.DeskX2),
            ("deskY2", state.DeskY2),
            ("deskX3", state.DeskX3),
            ("deskY3", state.DeskY3),
            ("deskFallback", state.DeskFallback)));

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
