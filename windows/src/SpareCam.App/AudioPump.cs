using NAudio.CoreAudioApi;
using NAudio.Wave;

namespace SpareCam;

sealed class AudioPump : IDisposable
{
    private WasapiOut? _output;
    private BufferedWaveProvider? _buffer;
    private readonly object _gate = new();

    public IReadOnlyList<string> PlaybackDevices()
    {
        var names = new List<string>();
        using var enumerator = new MMDeviceEnumerator();
        foreach (var device in enumerator.EnumerateAudioEndPoints(DataFlow.Render, DeviceState.Active))
        {
            names.Add(device.FriendlyName);
            device.Dispose();
        }
        return names;
    }

    public string? CablePlaybackName()
    {
        return PlaybackDevices().FirstOrDefault(name =>
            name.Contains("CABLE Input", StringComparison.OrdinalIgnoreCase) ||
            name.Contains("Voicemeeter Input", StringComparison.OrdinalIgnoreCase) ||
            name.Contains("VoiceMeeter Input", StringComparison.OrdinalIgnoreCase));
    }

    public void Start(string? playbackName)
    {
        lock (_gate)
        {
            Stop();
            _buffer = new BufferedWaveProvider(new WaveFormat(48000, 16, 1))
            {
                DiscardOnBufferOverflow = true,
                BufferDuration = TimeSpan.FromMilliseconds(80),
            };
            _output = playbackName == null ? new WasapiOut(AudioClientShareMode.Shared, 20) : new WasapiOut(Find(playbackName), AudioClientShareMode.Shared, true, 20);
            _output.Init(_buffer);
            _output.Play();
        }
    }

    public void Write(byte[] pcm)
    {
        lock (_gate)
        {
            _buffer?.AddSamples(pcm, 0, pcm.Length);
        }
    }

    public void Stop()
    {
        lock (_gate)
        {
            _output?.Stop();
            _output?.Dispose();
            _output = null;
            _buffer = null;
        }
    }

    public void Dispose() => Stop();

    private static MMDevice Find(string name)
    {
        using var enumerator = new MMDeviceEnumerator();
        foreach (var device in enumerator.EnumerateAudioEndPoints(DataFlow.Render, DeviceState.Active))
        {
            if (device.FriendlyName == name)
            {
                return device;
            }
            device.Dispose();
        }
        throw new InvalidOperationException("Audio device disappeared: " + name);
    }
}
