using System.IO;
using System.Runtime.InteropServices;

namespace SpareCam;

static class NativeCamera
{
    public static bool TryLoad(out string error)
    {
        error = "";
        var path = Locate();
        if (path == null)
        {
            error = "SpareCam.Source.dll is not next to the app. Build the virtual camera project, then copy the DLL here.";
            return false;
        }
        if (LoadLibrary(path) == IntPtr.Zero)
        {
            error = "Windows could not load " + path;
            return false;
        }
        LoadedPath = path;
        return true;
    }

    public static string? LoadedPath { get; private set; }

    public static string LocateFolderHint()
    {
        return Locate() ?? Path.Combine(AppContext.BaseDirectory, "SpareCam.Source.dll");
    }

    private static string? Locate()
    {
        var names = new[]
        {
            Path.Combine(AppContext.BaseDirectory, "SpareCam.Source.dll"),
            Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", "build", "Release", "SpareCam.Source.dll")),
            Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..", "build", "Debug", "SpareCam.Source.dll")),
        };
        return names.FirstOrDefault(File.Exists);
    }

    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr LoadLibrary(string path);

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int SpareCam_CreateFrameBuffer();

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int SpareCam_WriteFrame(int width, int height, byte[] nv12, int size, long ptsUs);

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int SpareCam_Register();

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int SpareCam_StartVirtualCamera();

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int SpareCam_StopVirtualCamera();
}
