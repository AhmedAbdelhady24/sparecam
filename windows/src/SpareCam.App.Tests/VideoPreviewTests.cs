using System.IO;
using System.Windows.Media.Imaging;
using SixLabors.ImageSharp;
using SixLabors.ImageSharp.Formats.Jpeg;
using SixLabors.ImageSharp.PixelFormats;
using Xunit;

namespace SpareCam.Tests;

[Collection("VideoPreviewSerial")]
public class VideoPreviewTests
{
    [Fact]
    public void TryCreateBitmap_loads_jpeg_for_in_app_preview()
    {
        var jpeg = MakeJpeg(320, 240, Rgba32.ParseHex("E85D04"));

        var bitmap = VideoPreview.TryCreateBitmap(jpeg, out var error);

        Assert.Null(error);
        Assert.NotNull(bitmap);
        Assert.Equal(320, bitmap!.PixelWidth);
        Assert.Equal(240, bitmap.PixelHeight);
        Assert.True(bitmap.IsFrozen);
    }

    [Fact]
    public void TargetSize_caps_virtual_camera_at_720p()
    {
        Assert.Equal((1280, 720), Nv12.TargetSize(1920, 1080));
        Assert.Equal((1280, 720), Nv12.TargetSize(1280, 720));
        Assert.Equal((1280, 720), Nv12.TargetSize(1080, 1920)); // portrait still publishes into 16:9 canvas
        Assert.Equal((640, 480), Nv12.TargetSize(640, 480));
    }

    [Fact]
    public void Preview_bitmap_is_ready_before_blocking_camera_write_returns()
    {
        var jpeg = MakeJpeg(640, 360, Rgba32.ParseHex("2A9D8F"));
        var writeStarted = new ManualResetEventSlim(false);
        var writeMayFinish = new ManualResetEventSlim(false);
        var writeFinished = new ManualResetEventSlim(false);

        BitmapImage? bitmap = null;
        string? error = null;

        // Mimic OnVideo: build preview first, then queue a write that blocks until released.
        bitmap = VideoPreview.TryCreateBitmap(jpeg, out error);
        Assert.Null(error);
        Assert.NotNull(bitmap);
        Assert.True(bitmap!.PixelWidth > 0);

        VideoPreview.QueueVirtualCameraFrame(
            jpeg,
            640,
            360,
            42,
            (_, _, _, _, _) =>
            {
                writeStarted.Set();
                Assert.True(writeMayFinish.Wait(TimeSpan.FromSeconds(5)));
                writeFinished.Set();
                return 0;
            });

        Assert.True(writeStarted.Wait(TimeSpan.FromSeconds(5)), "camera write never started on a worker thread");
        // Preview must already be usable while the camera write is still blocked.
        Assert.Equal(640, bitmap.PixelWidth);
        Assert.Equal(360, bitmap.PixelHeight);
        Assert.False(writeFinished.IsSet);

        writeMayFinish.Set();
        Assert.True(writeFinished.Wait(TimeSpan.FromSeconds(5)));
    }

    [Fact]
    public void QueueVirtualCameraFrame_swallows_write_failures_after_preview()
    {
        var jpeg = MakeJpeg(160, 120, Rgba32.ParseHex("264653"));
        var bitmap = VideoPreview.TryCreateBitmap(jpeg, out var error);
        Assert.NotNull(bitmap);
        Assert.Null(error);

        var observed = new ManualResetEventSlim(false);
        VideoPreview.QueueVirtualCameraFrame(
            jpeg,
            160,
            120,
            7,
            (_, _, _, _, _) =>
            {
                observed.Set();
                throw new InvalidOperationException("simulated WriteFrame failure");
            });

        Assert.True(observed.Wait(TimeSpan.FromSeconds(5)));
        Assert.Equal(160, bitmap!.PixelWidth);
    }

    private static byte[] MakeJpeg(int width, int height, Rgba32 color)
    {
        using var image = new Image<Rgba32>(width, height, color);
        using var stream = new MemoryStream();
        image.Save(stream, new JpegEncoder { Quality = 80 });
        return stream.ToArray();
    }
}
