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
        Func<int, int, byte[], int, long, int>? writeFrame = null)
    {
        // Copy in case the session reuses buffers later; publish must not touch the UI thread.
        var payload = jpeg;
        writeFrame ??= NativeCamera.SpareCam_WriteFrame;
        ThreadPool.QueueUserWorkItem(_ =>
        {
            try
            {
                var (targetW, targetH) = Nv12.TargetSize(width, height);
                var nv12 = Nv12.FromJpeg(payload, targetW, targetH);
                writeFrame(targetW, targetH, nv12, nv12.Length, ptsUs);
            }
            catch
            {
                // Preview already updated; camera publish is best-effort.
            }
        });
    }
}
