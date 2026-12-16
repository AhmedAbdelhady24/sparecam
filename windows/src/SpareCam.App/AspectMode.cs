using Microsoft.Win32;

namespace SpareCam;

/// <summary>
/// How phone frames map into the fixed virtual-camera canvas (usually 1280×720).
/// Fit = preserve aspect with black bars (default). Fill = centre-crop to cover.
/// </summary>
public enum AspectMode
{
    Fit = 0,
    Fill = 1,
}

public static class AspectSettings
{
    private const string KeyPath = @"Software\SpareCam";
    private const string ValueName = "AspectMode";

    public static AspectMode Load()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(KeyPath);
            var raw = key?.GetValue(ValueName) as int?;
            if (raw is (int)AspectMode.Fill)
            {
                return AspectMode.Fill;
            }
        }
        catch
        {
            // Default Fit.
        }
        return AspectMode.Fit;
    }

    public static void Save(AspectMode mode)
    {
        try
        {
            using var key = Registry.CurrentUser.CreateSubKey(KeyPath);
            key?.SetValue(ValueName, (int)mode, RegistryValueKind.DWord);
        }
        catch
        {
            // Best-effort persistence.
        }
    }

    public static string Label(AspectMode mode) => mode switch
    {
        AspectMode.Fill => "Fill (crop)",
        _ => "Fit",
    };

    public static AspectMode ParseLabel(string? label) =>
        string.Equals(label, "Fill (crop)", StringComparison.OrdinalIgnoreCase)
            ? AspectMode.Fill
            : AspectMode.Fit;
}
