using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;

namespace SpareCam;

static class NativeCamera
{
    public static bool TryLoad(out string error)
    {
        error = "";
        EnsureEmbeddedSource();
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

    private static void EnsureEmbeddedSource()
    {
        var dest = Path.Combine(AppContext.BaseDirectory, "SpareCam.Source.dll");
        if (File.Exists(dest))
        {
            return;
        }
        var asm = Assembly.GetExecutingAssembly();
        var name = asm.GetManifestResourceNames()
            .FirstOrDefault(n => n.EndsWith("SpareCam.Source.dll", StringComparison.OrdinalIgnoreCase));
        if (name == null)
        {
            return;
        }
        try
        {
            using var stream = asm.GetManifestResourceStream(name);
            if (stream == null)
            {
                return;
            }
            Directory.CreateDirectory(AppContext.BaseDirectory);
            using var file = File.Create(dest);
            stream.CopyTo(file);
        }
        catch
        {
            // Leave Locate() to report a missing DLL.
        }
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
    public static extern int SpareCam_IsElevated();

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int SpareCam_StartVirtualCamera();

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    private static extern IntPtr SpareCam_StartStage();

    public static string StartStage()
    {
        var ptr = SpareCam_StartStage();
        return ptr == IntPtr.Zero ? "" : (Marshal.PtrToStringUni(ptr) ?? "");
    }

    [DllImport("SpareCam.Source.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int SpareCam_StopVirtualCamera();
}
