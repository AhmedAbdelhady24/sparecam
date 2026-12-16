using Xunit;

namespace SpareCam.Tests;

public class FrameCodecTests
{
    [Fact]
    public void GoldenFixtureRoundTrips()
    {
        var path = Path.Combine(AppContext.BaseDirectory, "golden.bin");
        var golden = File.ReadAllBytes(path);
        var messages = FrameCodec.DecodeAll(golden);
        Assert.Equal(8, messages.Count);

        var desktop = Assert.IsType<StreamMessage.Hello>(messages[0]);
        Assert.Equal("desktop", desktop.Fields["role"].AsString());
        Assert.Equal("SpareCam", desktop.Fields["name"].AsString());
        Assert.Equal("123456", desktop.Fields["pairing"].AsString());

        var phone = Assert.IsType<StreamMessage.Hello>(messages[1]);
        Assert.Equal("Pixel", phone.Fields["name"].AsString());
        Assert.Equal(1280, phone.Fields["width"].AsInt());
        Assert.Equal(24, phone.Fields["fps"].AsInt());
        Assert.True(phone.Fields["audio"].AsBool());

        var control = Assert.IsType<StreamMessage.Control>(messages[2]);
        var state = ControlState.FromJson(control.Fields);
        Assert.Equal("back", state.Facing);
        Assert.False(state.Torch);
        Assert.Equal(1.0, state.Zoom);
        Assert.Equal(0.0, state.Ev);
        Assert.Equal("latest", state.Buffer);
        Assert.Equal(60, state.JpegQuality);
        Assert.False(state.Mirror);

        var video = Assert.IsType<StreamMessage.Video>(messages[3]);
        Assert.Equal(1_000_000, video.PtsUs);
        Assert.Equal(640, video.Width);
        Assert.Equal(480, video.Height);
        Assert.Equal(new byte[] { 0xFF, 0xD8, 0xFF, 0xD9 }, video.Jpeg);

        var audio = Assert.IsType<StreamMessage.Audio>(messages[4]);
        Assert.Equal(2_000_000, audio.PtsUs);
        Assert.Equal(48000, audio.SampleRate);
        Assert.Equal(1, audio.Channels);
        Assert.Equal(new byte[] { 0x00, 0x00, 0xFF, 0x7F }, audio.Pcm);

        Assert.IsType<StreamMessage.Ping>(messages[5]);
        Assert.IsType<StreamMessage.Pong>(messages[6]);
        var reject = Assert.IsType<StreamMessage.PairReject>(messages[7]);
        Assert.Equal("bad-code", reject.Reason);

        var rebuilt = new MemoryStream();
        rebuilt.Write(FrameCodec.EncodeHelloDesktop("SpareCam", "123456"));
        rebuilt.Write(FrameCodec.EncodeHelloPhone("Pixel", 1280, 720, 24, true));
        rebuilt.Write(FrameCodec.EncodeControl(state));
        rebuilt.Write(FrameCodec.EncodeVideo(video.PtsUs, video.Width, video.Height, video.Jpeg));
        rebuilt.Write(FrameCodec.EncodeAudio(audio.PtsUs, audio.SampleRate, audio.Channels, audio.Pcm));
        rebuilt.Write(FrameCodec.EncodePing());
        rebuilt.Write(FrameCodec.EncodePong());
        rebuilt.Write(FrameCodec.EncodePairReject("bad-code"));
        Assert.Equal(golden, rebuilt.ToArray());
    }

    [Fact]
    public void PresetsFillCaptureSettings()
    {
        var latency = new ControlState { Preset = "latency" };
        latency.ApplyPreset();
        Assert.Equal(640, latency.Width);
        Assert.Equal(15, latency.Fps);
        Assert.Equal(45, latency.JpegQuality);
        Assert.Equal("latest", latency.Buffer);

        var quality = new ControlState { Preset = "quality" };
        quality.ApplyPreset();
        Assert.Equal(1920, quality.Width);
        Assert.Equal("latest", quality.Buffer);
    }

    [Fact]
    public void MirrorRoundTrips()
    {
        var state = new ControlState { Mirror = true, Facing = "front" };
        var encoded = FrameCodec.EncodeControl(state);
        var messages = FrameCodec.DecodeAll(encoded);
        var control = Assert.IsType<StreamMessage.Control>(Assert.Single(messages));
        var decoded = ControlState.FromJson(control.Fields);
        Assert.True(decoded.Mirror);
        Assert.Equal("front", decoded.Facing);
    }

    [Fact]
    public void DeskViewRoundTrips()
    {
        var state = new ControlState
        {
            DeskView = true,
            DeskPreset = "monitor",
            DeskX0 = 0.1,
            DeskY0 = 0.2,
            DeskX1 = 0.9,
            DeskY1 = 0.2,
            DeskX2 = 0.8,
            DeskY2 = 0.9,
            DeskX3 = 0.2,
            DeskY3 = 0.9,
            DeskFallback = true,
        };
        var encoded = FrameCodec.EncodeControl(state);
        var messages = FrameCodec.DecodeAll(encoded);
        var control = Assert.IsType<StreamMessage.Control>(Assert.Single(messages));
        var decoded = ControlState.FromJson(control.Fields);
        Assert.True(decoded.DeskView);
        Assert.Equal("monitor", decoded.DeskPreset);
        Assert.Equal(0.1, decoded.DeskX0);
        Assert.Equal(0.2, decoded.DeskY0);
        Assert.Equal(0.9, decoded.DeskX1);
        Assert.Equal(0.2, decoded.DeskY1);
        Assert.Equal(0.8, decoded.DeskX2);
        Assert.Equal(0.9, decoded.DeskY2);
        Assert.Equal(0.2, decoded.DeskX3);
        Assert.Equal(0.9, decoded.DeskY3);
        Assert.True(decoded.DeskFallback);
    }

    [Theory]
    [InlineData("back", false)]
    [InlineData("front", true)]
    [InlineData("FRONT", true)]
    public void DefaultMirrorFollowsFacing(string facing, bool expected)
    {
        Assert.Equal(expected, ControlState.DefaultMirror(facing));
    }
}
