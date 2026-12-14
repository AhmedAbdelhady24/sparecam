using SixLabors.ImageSharp;
using SixLabors.ImageSharp.PixelFormats;
using SixLabors.ImageSharp.Processing;

namespace SpareCam;

static class Nv12
{
    public static (int Width, int Height) TargetSize(int width, int height)
    {
        if (height >= 1000 || width >= 1600)
        {
            return (1920, 1080);
        }
        if (height >= 600 || width >= 1000)
        {
            return (1280, 720);
        }
        return (640, 480);
    }

    public static byte[] FromJpeg(byte[] jpeg, int width, int height)
    {
        using var image = Image.Load<Rgba32>(jpeg);
        if (image.Width != width || image.Height != height)
        {
            image.Mutate(context => context.Resize(width, height));
        }
        var nv12 = new byte[width * height * 3 / 2];
        for (var y = 0; y < height; y++)
        {
            for (var x = 0; x < width; x++)
            {
                var pixel = image[x, y];
                nv12[y * width + x] = Luma(pixel.R, pixel.G, pixel.B);
            }
        }
        var uv = width * height;
        for (var y = 0; y < height; y += 2)
        {
            for (var x = 0; x < width; x += 2)
            {
                var a = image[x, y];
                var b = image[Math.Min(x + 1, width - 1), y];
                var c = image[x, Math.Min(y + 1, height - 1)];
                var d = image[Math.Min(x + 1, width - 1), Math.Min(y + 1, height - 1)];
                var r = (a.R + b.R + c.R + d.R) / 4;
                var g = (a.G + b.G + c.G + d.G) / 4;
                var bl = (a.B + b.B + c.B + d.B) / 4;
                nv12[uv++] = Chroma(-38 * r - 74 * g + 112 * bl);
                nv12[uv++] = Chroma(112 * r - 94 * g - 18 * bl);
            }
        }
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
