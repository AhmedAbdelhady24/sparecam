using System.IO;
using SixLabors.ImageSharp;
using SixLabors.ImageSharp.Formats.Jpeg;
using SixLabors.ImageSharp.PixelFormats;
using Xunit;

namespace SpareCam.Tests;

public class AspectLayoutTests
{
    [Fact]
    public void Fit_portrait_into_720p_pillarboxes_centred()
    {
        // 9:16 phone → 16:9 canvas: letterboxed sides (pillarbox).
        var layout = Nv12.ComputeLayout(1080, 1920, 1280, 720, AspectMode.Fit);

        Assert.True(layout.ScaledW <= 1280);
        Assert.True(layout.ScaledH <= 720);
        Assert.Equal(0, layout.SrcX);
        Assert.Equal(0, layout.SrcY);
        // Aspect of scaled ≈ source (within rounding).
        Assert.InRange(layout.ScaledW / (double)layout.ScaledH, 1080 / 1920.0 - 0.02, 1080 / 1920.0 + 0.02);
        // Centred horizontally; full height used for portrait into landscape.
        Assert.Equal(720, layout.ScaledH);
        Assert.Equal((1280 - layout.ScaledW) / 2 & ~1, layout.OffsetX);
        Assert.Equal(0, layout.OffsetY);
        Assert.True(layout.OffsetX > 100, "expected visible side bars");
    }

    [Fact]
    public void Fit_4x3_landscape_into_720p_pillarboxes()
    {
        // 4:3 is narrower than 16:9 → side bars, full height.
        var layout = Nv12.ComputeLayout(1440, 1080, 1280, 720, AspectMode.Fit);

        Assert.Equal(720, layout.ScaledH);
        Assert.True(layout.ScaledW < 1280);
        Assert.Equal(0, layout.OffsetY);
        Assert.True(layout.OffsetX > 0);
        Assert.Equal((1280 - layout.ScaledW) / 2 & ~1, layout.OffsetX);
    }

    [Fact]
    public void Fit_ultrawide_into_720p_letterboxes()
    {
        var layout = Nv12.ComputeLayout(2560, 1080, 1280, 720, AspectMode.Fit);

        Assert.Equal(1280, layout.ScaledW);
        Assert.True(layout.ScaledH < 720);
        Assert.Equal(0, layout.OffsetX);
        Assert.True(layout.OffsetY > 0);
    }

    [Fact]
    public void Fill_portrait_into_720p_centre_crops_height()
    {
        // Cover width of 16:9; tall phone is cropped top/bottom.
        var layout = Nv12.ComputeLayout(1080, 1920, 1280, 720, AspectMode.Fill);

        Assert.True(layout.ScaledW >= 1280);
        Assert.True(layout.ScaledH >= 720);
        Assert.Equal(0, layout.OffsetX);
        Assert.Equal(0, layout.OffsetY);
        Assert.True(layout.SrcY > 100);
        Assert.InRange(layout.SrcX, 0, 2);
        Assert.InRange(layout.SrcY * 2, layout.ScaledH - 722, layout.ScaledH - 720);
    }

    [Fact]
    public void Fill_ultrawide_into_720p_centre_crops_width()
    {
        var layout = Nv12.ComputeLayout(2560, 1080, 1280, 720, AspectMode.Fill);

        Assert.True(layout.ScaledW >= 1280);
        Assert.True(layout.ScaledH >= 720);
        Assert.True(layout.SrcX > 100);
        Assert.InRange(layout.SrcY, 0, 2);
        Assert.InRange(layout.SrcX * 2, layout.ScaledW - 1282, layout.ScaledW - 1280);
    }

    [Theory]
    [InlineData(1920, 1080)] // landscape back cam
    [InlineData(1080, 1920)] // portrait
    [InlineData(1440, 1080)] // 4:3
    [InlineData(720, 1280)]  // front portrait-ish
    public void Fit_never_exceeds_canvas_and_preserves_aspect(int srcW, int srcH)
    {
        var layout = Nv12.ComputeLayout(srcW, srcH, 1280, 720, AspectMode.Fit);
        Assert.True(layout.ScaledW <= 1280);
        Assert.True(layout.ScaledH <= 720);
        Assert.True(layout.OffsetX + layout.ScaledW <= 1280);
        Assert.True(layout.OffsetY + layout.ScaledH <= 720);
        var srcAspect = srcW / (double)srcH;
        var outAspect = layout.ScaledW / (double)layout.ScaledH;
        Assert.InRange(outAspect, srcAspect - 0.03, srcAspect + 0.03);
    }

    [Fact]
    public void FromJpeg_Fit_portrait_has_black_side_bars()
    {
        var jpeg = MakeSolidJpeg(540, 960, Rgba32.ParseHex("E0E0E0"));
        var nv12 = Nv12.FromJpeg(jpeg, 1280, 720, AspectMode.Fit);

        // Left bar should be near studio black (luma 16 range ≈ very dark).
        Assert.True(MeanY(nv12, 1280, 720, 0, 40) < 30);
        Assert.True(MeanY(nv12, 1280, 720, 1240, 40) < 30);
        // Centre column of the pillarboxed content should be bright.
        Assert.True(MeanY(nv12, 1280, 720, 620, 40) > 100);
    }

    [Fact]
    public void FromJpeg_Fill_portrait_has_no_side_bars()
    {
        var jpeg = MakeSolidJpeg(540, 960, Rgba32.ParseHex("E0E0E0"));
        var nv12 = Nv12.FromJpeg(jpeg, 1280, 720, AspectMode.Fill);

        Assert.True(MeanY(nv12, 1280, 720, 0, 40) > 100);
        Assert.True(MeanY(nv12, 1280, 720, 1240, 40) > 100);
        Assert.True(MeanY(nv12, 1280, 720, 620, 40) > 100);
    }

    [Fact]
    public void AspectSettings_round_trips_fill_label()
    {
        Assert.Equal(AspectMode.Fill, AspectSettings.ParseLabel("Fill (crop)"));
        Assert.Equal(AspectMode.Fit, AspectSettings.ParseLabel("Fit"));
        Assert.Equal("Fill (crop)", AspectSettings.Label(AspectMode.Fill));
        Assert.Equal("Fit", AspectSettings.Label(AspectMode.Fit));
    }

    private static byte[] MakeSolidJpeg(int width, int height, Rgba32 color)
    {
        using var image = new Image<Rgba32>(width, height, color);
        using var stream = new MemoryStream();
        image.Save(stream, new JpegEncoder { Quality = 90 });
        return stream.ToArray();
    }

    private static double MeanY(byte[] nv12, int width, int height, int x0, int cols)
    {
        double sum = 0;
        long n = 0;
        for (var y = 0; y < height; y++)
        {
            for (var x = x0; x < x0 + cols && x < width; x++)
            {
                sum += nv12[y * width + x];
                n++;
            }
        }
        return n == 0 ? 0 : sum / n;
    }
}
