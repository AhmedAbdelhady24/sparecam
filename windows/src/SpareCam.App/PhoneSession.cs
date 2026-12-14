using System.Buffers.Binary;
using System.Diagnostics;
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
    private volatile bool _paired;
    private int _generation;

    public PhoneSession(SynchronizationContext ui) => _ui = ui;

    public event Action<string>? Status;
    public event Action<IReadOnlyList<DiscoveredPhone>>? PhonesChanged;
    public event Action<byte[], int, int, long>? Video;
    public event Action<byte[]>? Audio;
    public event Action<ControlState>? RemoteControl;
    public event Action<bool>? PairingChanged;

    public bool Paired => _paired;

    public void StartDiscovery()
    {
        try
        {
            _beacon = new UdpClient();
            _beacon.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
            _beacon.Client.Bind(new IPEndPoint(IPAddress.Any, 4748));
            _beacon.BeginReceive(OnBeacon, null);
            PostStatus("Listening for phones on the network.");
        }
        catch (Exception error)
        {
            PostStatus("Discovery is off: " + error.Message);
        }
    }

    public void Connect(string host, string pairingCode)
    {
        Disconnect();
        var generation = ++_generation;
        ThreadPool.QueueUserWorkItem(_ =>
        {
            try
            {
                var client = new TcpClient();
                client.NoDelay = true;
                client.Connect(host.Trim(), 4747);
                if (generation != _generation)
                {
                    client.Close();
                    return;
                }
                _client = client;
                _stream = client.GetStream();
                _stream.ReadTimeout = 6000;
                Write(FrameCodec.EncodeHelloDesktop("SpareCam", pairingCode.Trim()));
                PostStatus("Connected. Waiting for the phone to accept the code.");
                _readThread = new Thread(() => ReadLoop(generation)) { IsBackground = true, Name = "sparecam-read" };
                _readThread.Start();
            }
            catch (Exception error)
            {
                PostStatus(error.Message);
            }
        });
    }

    public void ConnectUsb(string pairingCode)
    {
        PostStatus("Forwarding USB port 4747…");
        ThreadPool.QueueUserWorkItem(_ =>
        {
            try
            {
                var devices = RunAdb("devices");
                if (!devices.Contains("\tdevice"))
                {
                    PostStatus(devices.Contains("unauthorized")
                        ? "The phone has not allowed USB debugging yet."
                        : "No phone is visible to adb. Turn on USB debugging, accept the prompt, and install platform-tools.");
                    return;
                }
                RunAdb("forward tcp:4747 tcp:4747");
                _ui.Post(_ => Connect("127.0.0.1", pairingCode), null);
            }
            catch (Exception error)
            {
                PostStatus("adb failed: " + error.Message);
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
        _ui.Post(_ => PairingChanged?.Invoke(false), null);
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
            if (generation == _generation)
            {
                _paired = false;
                PostStatus(error is IOException ? "The phone disconnected." : error.Message);
                _ui.Post(_ => PairingChanged?.Invoke(false), null);
            }
        }
    }

    private void Handle(StreamMessage message)
    {
        switch (message)
        {
            case StreamMessage.Hello hello:
                _paired = true;
                PostStatus("Paired with " + hello.Fields["name"].AsString() + ".");
                _ui.Post(_ => PairingChanged?.Invoke(true), null);
                break;
            case StreamMessage.Video video:
                _ui.Post(_ => Video?.Invoke(video.Jpeg, video.Width, video.Height, video.PtsUs), null);
                break;
            case StreamMessage.Audio audio:
                _ui.Post(_ => Audio?.Invoke(audio.Pcm), null);
                break;
            case StreamMessage.Control control:
                var state = ControlState.FromJson(control.Fields);
                _ui.Post(_ => RemoteControl?.Invoke(state), null);
                break;
            case StreamMessage.Ping:
                Write(FrameCodec.EncodePong());
                break;
            case StreamMessage.PairReject reject:
                PostStatus(reject.Reason == "busy" ? "The phone is already paired with another computer." : "The pairing code was rejected.");
                Disconnect();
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

    private static string RunAdb(string args)
    {
        var start = new ProcessStartInfo("adb", args)
        {
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
            CreateNoWindow = true,
        };
        using var process = Process.Start(start) ?? throw new InvalidOperationException("adb is not on PATH. Install Android platform-tools.");
        var stdout = process.StandardOutput.ReadToEnd();
        var stderr = process.StandardError.ReadToEnd();
        process.WaitForExit(8000);
        return stdout + stderr;
    }
}
