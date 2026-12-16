using SixLabors.ImageSharp;
using SixLabors.ImageSharp.PixelFormats;
using SixLabors.ImageSharp.Processing;

namespace SpareCam;

public static class Nv12
{
    // Virtual-camera canvas: Teams negotiates among fixed 16:9 types; we publish into 720p/VGA.
    public static (int Width, int Height) TargetSize(int width, int height)
    {
        if (height >= 600 || width >= 1000)
        {
            return (1280, 720);
        }
        return (640, 480);
    }

    /// <summary>
    /// Layout for mapping a source rectangle into an even-sized output canvas.
    /// Fit: scaled size ≤ canvas, offsets are destination paste origin, SrcX/SrcY unused (0).
    /// Fill: ScaledW/H ≥ canvas; SrcX/SrcY is the crop origin in the scaled image; offsets 0.
    /// </summary>
    public static AspectLayout ComputeLayout(int srcW, int srcH, int outW, int outH, AspectMode mode)
    {
        if (srcW <= 0 || srcH <= 0 || outW <= 0 || outH <= 0)
        {
            return new AspectLayout(0, 0, 0, 0, 0, 0);
        }

        outW &= ~1;
        outH &= ~1;
        if (outW < 2 || outH < 2)
        {
            return new AspectLayout(0, 0, 0, 0, 0, 0);
        }

        if (mode == AspectMode.Fill)
        {
            var scale = Math.Max((double)outW / srcW, (double)outH / srcH);
            var scaledW = Math.Max(2, (int)Math.Round(srcW * scale) & ~1);
            var scaledH = Math.Max(2, (int)Math.Round(srcH * scale) & ~1);
            // Grow by 2 if rounding made us slightly short of covering.
            if (scaledW < outW)
            {
                scaledW = outW;
            }
            if (scaledH < outH)
            {
                scaledH = outH;
            }
            var srcX = Math.Max(0, (scaledW - outW) / 2) & ~1;
            var srcY = Math.Max(0, (scaledH - outH) / 2) & ~1;
            return new AspectLayout(scaledW, scaledH, 0, 0, srcX, srcY);
        }

        // Fit: contain inside canvas, centre with bars.
        {
            var scale = Math.Min((double)outW / srcW, (double)outH / srcH);
            var scaledW = Math.Max(2, (int)Math.Round(srcW * scale) & ~1);
            var scaledH = Math.Max(2, (int)Math.Round(srcH * scale) & ~1);
            if (scaledW > outW)
            {
                scaledW = outW;
            }
            if (scaledH > outH)
            {
                scaledH = outH;
            }
            var ox = ((outW - scaledW) / 2) & ~1;
            var oy = ((outH - scaledH) / 2) & ~1;
            return new AspectLayout(scaledW, scaledH, ox, oy, 0, 0);
        }
    }

    public static byte[] FromJpeg(byte[] jpeg, int width, int height, AspectMode mode = AspectMode.Fit)
    {
        width &= ~1;
        height &= ~1;
        if (width < 2 || height < 2)
        {
            throw new ArgumentOutOfRangeException(nameof(width));
        }

        using var source = Image.Load<Rgba32>(jpeg);
        var layout = ComputeLayout(source.Width, source.Height, width, height, mode);

        using var canvas = new Image<Rgba32>(width, height, new Rgba32(0, 0, 0, 255));
        source.Mutate(ctx => ctx.Resize(layout.ScaledW, layout.ScaledH));

        if (mode == AspectMode.Fill)
        {
            var crop = new Rectangle(layout.SrcX, layout.SrcY, width, height);
            source.Mutate(ctx => ctx.Crop(crop));
            canvas.Mutate(ctx => ctx.DrawImage(source, new Point(0, 0), 1f));
        }
        else
        {
            canvas.Mutate(ctx => ctx.DrawImage(source, new Point(layout.OffsetX, layout.OffsetY), 1f));
        }

        return Encode(canvas, width, height);
    }

    private static byte[] Encode(Image<Rgba32> image, int width, int height)
    {
        var nv12 = new byte[width * height * 3 / 2];
        image.ProcessPixelRows(accessor =>
        {
            for (var y = 0; y < height; y++)
            {
                var row = accessor.GetRowSpan(y);
                var yBase = y * width;
                for (var x = 0; x < width; x++)
                {
                    ref readonly var pixel = ref row[x];
                    nv12[yBase + x] = Luma(pixel.R, pixel.G, pixel.B);
                }
            }

            var uv = width * height;
            for (var y = 0; y < height; y += 2)
            {
                var row0 = accessor.GetRowSpan(y);
                var row1 = accessor.GetRowSpan(Math.Min(y + 1, height - 1));
                for (var x = 0; x < width; x += 2)
                {
                    var x1 = Math.Min(x + 1, width - 1);
                    var a = row0[x];
                    var b = row0[x1];
                    var c = row1[x];
                    var d = row1[x1];
                    var r = (a.R + b.R + c.R + d.R) / 4;
                    var g = (a.G + b.G + c.G + d.G) / 4;
                    var bl = (a.B + b.B + c.B + d.B) / 4;
                    nv12[uv++] = Chroma(-38 * r - 74 * g + 112 * bl);
                    nv12[uv++] = Chroma(112 * r - 94 * g - 18 * bl);
                }
            }
        });
        return nv12;
    }

    private static byte Luma(int r, int g, int b)
    {
        var y = ((66 * r + 129 * g + 25 * b + 128) >> 8) + 16;
        return (byte)Math.Clamp(y, 0, 255);
    }

    private static byte Chroma(int value)
    {
        var c = ((value + 128) >> 8) + 128;
        return (byte)Math.Clamp(c, 0, 255);
    }
}

public readonly record struct AspectLayout(
    int ScaledW,
    int ScaledH,
    int OffsetX,
    int OffsetY,
    int SrcX,
    int SrcY);
