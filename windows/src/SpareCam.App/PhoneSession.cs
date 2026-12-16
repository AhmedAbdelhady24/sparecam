using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;

namespace SpareCam;

sealed class DiscoveredPhone
{
    public required string Name { get; init; }
    public required string Address { get; init; }
    public int Port { get; init; }
    public string Label => Name + "  " + Address;
}

sealed class PhoneSession : IDisposable
{
    private readonly SynchronizationContext _ui;
    private UdpClient? _beacon;
    private TcpClient? _client;
    private NetworkStream? _stream;
    private Thread? _readThread;
    private readonly object _write = new();
    private readonly object _reconnectGate = new();
    private volatile bool _paired;
    private volatile bool _wantLink;
    private bool _overUsb;
    private string _lastHost = "";
    private string _lastPairing = "";
    private int _generation;
    private int _reconnectAttempt;
    private CancellationTokenSource? _reconnectCts;

    public PhoneSession(SynchronizationContext ui) => _ui = ui;

    public event Action<string>? Status;
    public event Action<IReadOnlyList<DiscoveredPhone>>? PhonesChanged;
    public event Action<byte[], int, int, long>? Video;
    public event Action<byte[]>? Audio;
    public event Action<ControlState>? RemoteControl;
    public event Action<bool>? PairingChanged;

    public bool Paired => _paired;
    public bool WantsLink => _wantLink;
    public bool Reconnecting => _wantLink && !_paired;
    public int ReconnectAttempt => _reconnectAttempt;

    public void StartDiscovery()
    {
        try
        {
            _beacon = new UdpClient();
            _beacon.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
            _beacon.Client.Bind(new IPEndPoint(IPAddress.Any, 4748));
            _beacon.BeginReceive(OnBeacon, null);
            PostStatus("Disconnected");
        }
        catch (Exception error)
        {
            PostStatus("Discovery is off: " + error.Message);
        }
    }

    public void Connect(string host, string pairingCode, bool overUsb = false)
    {
        CancelReconnectTimer();
        CloseSocket();
        _wantLink = true;
        _overUsb = overUsb;
        _lastHost = host.Trim();
        _lastPairing = pairingCode.Trim();
        var generation = ++_generation;
        PostStatus(overUsb ? "Connecting · USB" : "Connecting · Wi-Fi");
        ThreadPool.QueueUserWorkItem(_ => OpenTcp(generation));
    }

    public void ConnectUsb()
    {
        CancelReconnectTimer();
        CloseSocket();
        _wantLink = true;
        _overUsb = true;
        _lastHost = "127.0.0.1";
        _lastPairing = "";
        PostStatus("Forwarding USB port 4747…");
        ThreadPool.QueueUserWorkItem(_ =>
        {
            try
            {
                if (!_wantLink) return;
                var adb = AdbPath();
                if (adb == null)
                {
                    PostStatus("SpareCam cannot find adb. Install Android platform-tools. It is usually in %LOCALAPPDATA%\\Android\\Sdk\\platform-tools.");
                    ScheduleReconnect();
                    return;
                }
                var devices = RunAdb(adb, "devices -l");
                var serial = PreferredSerial(devices);
                if (serial == null)
                {
                    PostStatus(devices.Contains("unauthorized")
                        ? "The phone has not allowed USB debugging yet. Tap Allow on the phone."
                        : "No phone is visible to adb. Turn on USB debugging and accept the prompt.");
                    ScheduleReconnect();
                    return;
                }
                RunAdb(adb, "forward --remove-all");
                var forwarded = RunAdb(adb, "-s " + serial + " forward tcp:4747 tcp:4747").Trim();
                if (forwarded.Length > 0 && forwarded != "4747")
                {
                    PostStatus("USB forward failed: " + forwarded);
                    ScheduleReconnect();
                    return;
                }
                if (!_wantLink) return;
                PostStatus("Connecting · USB");
                var gen = Interlocked.Increment(ref _generation);
                OpenTcp(gen);
            }
            catch (Exception error)
            {
                PostStatus("adb failed: " + error.Message);
                ScheduleReconnect();
            }
        });
    }

    public void SendControl(ControlState state)
    {
        if (!_paired) return;
        try
        {
            Write(FrameCodec.EncodeControl(state));
        }
        catch (Exception error)
        {
            PostStatus(error.Message);
        }
    }

    public void Disconnect()
    {
        _wantLink = false;
        CancelReconnectTimer();
        _reconnectAttempt = 0;
        CloseSocket();
        PostStatus("Disconnected");
        _ui.Post(_ => PairingChanged?.Invoke(false), null);
    }

    private void OpenTcp(int generation)
    {
        try
        {
            var client = new TcpClient();
            client.NoDelay = true;
            client.Connect(_lastHost, 4747);
            if (generation != _generation || !_wantLink)
            {
                client.Close();
                return;
            }
            _client = client;
            _stream = client.GetStream();
            _stream.ReadTimeout = System.Threading.Timeout.Infinite;
            Write(FrameCodec.EncodeHelloDesktop("SpareCam", _lastPairing));
            PostStatus(_overUsb ? "Connecting · USB" : "Connecting · Wi-Fi");
            _readThread = new Thread(() => ReadLoop(generation)) { IsBackground = true, Name = "sparecam-read" };
            _readThread.Start();
        }
        catch (Exception error)
        {
            if (generation == _generation && _wantLink)
            {
                PostStatus(error.Message);
                ScheduleReconnect();
            }
        }
    }

    private void CloseSocket()
    {
        _generation++;
        _paired = false;
        try
        {
            _client?.Close();
        }
        catch
        {
            // The read loop observes the closed socket.
        }
        _client = null;
        _stream = null;
    }

    public void Dispose()
    {
        Disconnect();
        _beacon?.Close();
    }

    private void ReadLoop(int generation)
    {
        try
        {
            var stream = _stream;
            if (stream == null) return;
            while (generation == _generation)
            {
                var header = ReadExact(stream, 4);
                var length = BinaryPrimitives.ReadInt32LittleEndian(header);
                if (length < 1 || length > FrameCodec.MaxBody) throw new IOException("bad length");
                var body = ReadExact(stream, length);
                var framed = new byte[4 + length];
                header.CopyTo(framed, 0);
                body.CopyTo(framed, 4);
                var message = FrameCodec.DecodeAll(framed)[0];
                Handle(message);
            }
        }
        catch (Exception error)
        {
            if (generation != _generation) return;
            _paired = false;
            _ui.Post(_ => PairingChanged?.Invoke(false), null);
            if (_wantLink)
            {
                ScheduleReconnect();
            }
            else
            {
                PostStatus(error is IOException ? "Disconnected" : error.Message);
            }
        }
    }

    private void ScheduleReconnect()
    {
        if (!_wantLink) return;
        CancellationToken token;
        int attempt;
        lock (_reconnectGate)
        {
            if (!_wantLink) return;
            _reconnectCts?.Cancel();
            _reconnectCts?.Dispose();
            _reconnectCts = new CancellationTokenSource();
            token = _reconnectCts.Token;
            _reconnectAttempt = Math.Max(1, _reconnectAttempt + 1);
            attempt = _reconnectAttempt;
        }
        PostStatus(ReconnectPolicy.StatusText(attempt));
        var delay = ReconnectPolicy.DelayMs(attempt);
        ThreadPool.QueueUserWorkItem(_ =>
        {
            try
            {
                if (token.WaitHandle.WaitOne(delay)) return;
            }
            catch (ObjectDisposedException)
            {
                return;
            }
            if (!_wantLink || token.IsCancellationRequested) return;
            if (_overUsb)
            {
                _ui.Post(__ =>
                {
                    if (_wantLink) ConnectUsb();
                }, null);
            }
            else
            {
                _ui.Post(__ =>
                {
                    if (_wantLink) Connect(_lastHost, _lastPairing, false);
                }, null);
            }
        });
    }

    private void CancelReconnectTimer()
    {
        lock (_reconnectGate)
        {
            _reconnectCts?.Cancel();
            _reconnectCts?.Dispose();
            _reconnectCts = null;
        }
    }

    private void Handle(StreamMessage message)
    {
        switch (message)
        {
            case StreamMessage.Hello:
                _paired = true;
                _reconnectAttempt = 0;
                CancelReconnectTimer();
                PostStatus(_overUsb ? "Connected · USB" : "Connected · Wi-Fi");
                _ui.Post(_ => PairingChanged?.Invoke(true), null);
                break;
            case StreamMessage.Video video:
                _ui.Post(_ => Video?.Invoke(video.Jpeg, video.Width, video.Height, video.PtsUs), null);
                break;
            case StreamMessage.Audio audio:
                _ui.Post(_ => Audio?.Invoke(audio.Pcm), null);
                break;
            case StreamMessage.Control control:
                try
                {
                    var state = ControlState.FromJson(control.Fields);
                    _ui.Post(_ => RemoteControl?.Invoke(state), null);
                }
                catch
                {
                    // A bad control must not drop the camera stream.
                }
                break;
            case StreamMessage.Ping:
                Write(FrameCodec.EncodePong());
                break;
            case StreamMessage.PairReject reject:
                _wantLink = false;
                CancelReconnectTimer();
                _reconnectAttempt = 0;
                PostStatus(reject.Reason == "busy" ? "The phone is already paired with another computer." : "The pairing code was rejected.");
                CloseSocket();
                _ui.Post(_ => PairingChanged?.Invoke(false), null);
                break;
        }
    }

    private readonly Dictionary<string, DiscoveredPhone> _phones = new();

    private void OnBeacon(IAsyncResult result)
    {
        try
        {
            if (_beacon == null) return;
            var endpoint = new IPEndPoint(IPAddress.Any, 0);
            var bytes = _beacon.EndReceive(result, ref endpoint);
            var json = Encoding.UTF8.GetString(bytes);
            var fields = FlatJson.Parse(json);
            if (fields.TryGetValue("app", out var app) && app.AsString() == "sparecam" && endpoint.Address != null)
            {
                var phone = new DiscoveredPhone
                {
                    Name = fields["name"].AsString(),
                    Address = endpoint.Address.ToString(),
                    Port = fields["port"].AsInt(),
                };
                lock (_phones)
                {
                    _phones[phone.Address] = phone;
                    var snapshot = _phones.Values.ToList();
                    _ui.Post(_ => PhonesChanged?.Invoke(snapshot), null);
                }
            }
        }
        catch
        {
            return;
        }
        try
        {
            _beacon?.BeginReceive(OnBeacon, null);
        }
        catch
        {
            // Discovery socket closed.
        }
    }

    private void Write(byte[] bytes)
    {
        var stream = _stream;
        if (stream == null) return;
        lock (_write)
        {
            stream.Write(bytes, 0, bytes.Length);
            stream.Flush();
        }
    }

    private static byte[] ReadExact(NetworkStream stream, int size)
    {
        var buffer = new byte[size];
        var offset = 0;
        while (offset < size)
        {
            var read = stream.Read(buffer, offset, size - offset);
            if (read <= 0) throw new IOException("closed");
            offset += read;
        }
        return buffer;
    }

    private void PostStatus(string text) => _ui.Post(_ => Status?.Invoke(text), null);

    private static string? PreferredSerial(string listing)
    {
        var online = listing.Split('\n')
            .Select(line => line.TrimEnd())
            .Where(line => line.Contains("\tdevice") || line.Contains(" device"))
            .Where(line => !line.StartsWith("List of"))
            .ToList();
        var usb = online.Where(line => line.Contains("usb:")).ToList();
        var chosen = usb.FirstOrDefault() ?? (online.Count == 1 ? online[0] : null);
        if (chosen == null) return null;
        return chosen.Split(new[] { ' ', '\t' }, StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
    }

    private static string? AdbPath()
    {
        var candidates = new List<string>();
        foreach (var key in new[] { "ANDROID_HOME", "ANDROID_SDK_ROOT" })
        {
            var root = Environment.GetEnvironmentVariable(key);
            if (!string.IsNullOrEmpty(root)) candidates.Add(Path.Combine(root, "platform-tools", "adb.exe"));
        }
        var local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        candidates.Add(Path.Combine(local, "Android", "Sdk", "platform-tools", "adb.exe"));
        var path = Environment.GetEnvironmentVariable("PATH") ?? "";
        foreach (var dir in path.Split(Path.PathSeparator))
        {
            if (dir.Length > 0) candidates.Add(Path.Combine(dir, "adb.exe"));
        }
        return candidates.FirstOrDefault(File.Exists);
    }

    private static string RunAdb(string adb, string args)
    {
        var start = new ProcessStartInfo(adb, args)
        {
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            CreateNoWindow = true,
        };
        using var process = Process.Start(start) ?? throw new InvalidOperationException("adb failed to start.");
        var stdout = process.StandardOutput.ReadToEnd();
        var stderr = process.StandardError.ReadToEnd();
        process.WaitForExit(8000);
        return stdout + stderr;
    }
}
