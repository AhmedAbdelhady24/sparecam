using System.IO;
using System.Windows.Media.Imaging;

namespace SpareCam;

/// <summary>
/// Keeps the in-app JPEG preview independent of the virtual-camera NV12 publish path.
/// After IMFVirtualCamera::Start started succeeding, publishing ran on the UI thread and
/// starved preview paints (ImageSharp 720p/1080p conversion per frame).
/// </summary>
public static class VideoPreview
{
    private static int s_publishBusy;

    public static BitmapImage? TryCreateBitmap(byte[] jpeg, out string? error)
    {
        error = null;
        try
        {
            using var stream = new MemoryStream(jpeg);
            var bitmap = new BitmapImage();
            bitmap.BeginInit();
            bitmap.CacheOption = BitmapCacheOption.OnLoad;
            bitmap.StreamSource = stream;
            bitmap.EndInit();
            bitmap.Freeze();
            return bitmap;
        }
        catch (Exception ex)
        {
            error = ex.Message;
            return null;
        }
    }

    public static void QueueVirtualCameraFrame(
        byte[] jpeg,
        int width,
        int height,
        long ptsUs,
        Func<int, int, byte[], int, long, int>? writeFrame = null,
        AspectMode? aspectMode = null)
    {
        // Drop frames while a convert/write is already running — prevents CPU pile-up.
        if (Interlocked.CompareExchange(ref s_publishBusy, 1, 0) != 0)
        {
            return;
        }

        var payload = jpeg;
        var mode = aspectMode ?? AspectSettings.Load();
        writeFrame ??= NativeCamera.SpareCam_WriteFrame;
        ThreadPool.QueueUserWorkItem(_ =>
        {
            try
            {
                var (targetW, targetH) = Nv12.TargetSize(width, height);
                var nv12 = Nv12.FromJpeg(payload, targetW, targetH, mode);
                writeFrame(targetW, targetH, nv12, nv12.Length, ptsUs);
            }
            catch
            {
                // Preview already updated; camera publish is best-effort.
            }
            finally
            {
                Interlocked.Exchange(ref s_publishBusy, 0);
            }
        });
    }
}
