namespace SpareCam;

/// <summary>Backoff for desktop auto-reconnect after an unintentional drop.</summary>
public static class ReconnectPolicy
{
    public const int MinDelayMs = 1_000;
    public const int MaxDelayMs = 5_000;

    /// <summary>Attempt 1 → 1s, 2 → 2s, 3 → 4s, then capped at 5s.</summary>
    public static int DelayMs(int attempt)
    {
        if (attempt < 1) attempt = 1;
        var shift = Math.Min(attempt - 1, 16);
        var delay = (long)MinDelayMs << shift;
        return (int)Math.Min(delay, MaxDelayMs);
    }

    public static string StatusText(int attempt) =>
        "Reconnecting… attempt " + Math.Max(1, attempt);
}
