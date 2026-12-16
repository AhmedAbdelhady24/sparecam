using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SpareCam;

public partial class MainWindow : Window
{
    private readonly PhoneSession _session;
    private readonly AudioPump _audio = new();
    private readonly ControlState _control = new();
    private bool _applying;
    private bool _paired;
    private bool _cameraReady;

    public MainWindow()
    {
        InitializeComponent();
        _session = new PhoneSession(new DispatcherSynchronizationContext(Dispatcher));
        _session.Status += text =>
        {
            Status.Text = text;
            var live = text.StartsWith("Connected ", StringComparison.Ordinal);
            var retrying = text.StartsWith("Reconnecting", StringComparison.Ordinal);
            Status.Foreground = live || retrying
                ? (System.Windows.Media.Brush)FindResource("Foam")
                : (System.Windows.Media.Brush)FindResource("Muted");
            RefreshLinkAction();
        };
        _session.PhonesChanged += phones =>
        {
            Phones.ItemsSource = phones;
        };
        _session.Video += OnVideo;
        _session.Audio += OnAudio;
        _session.RemoteControl += OnRemoteControl;
        _session.PairingChanged += OnPaired;
        FillChoices();
        ApplyStateToControls();
        Loaded += (_, _) => Startup();
        Closed += (_, _) => Shutdown();
        Phones.SelectionChanged += (_, _) =>
        {
            if (Phones.SelectedItem is DiscoveredPhone phone)
            {
                Address.Text = phone.Address;
            }
        };
    }

    private void ShowConnect_Click(object sender, RoutedEventArgs e) => ShowPage(ConnectPage);

    private void ShowCamera_Click(object sender, RoutedEventArgs e) => ShowPage(CameraPage);

    private void ShowStream_Click(object sender, RoutedEventArgs e) => ShowPage(StreamPage);

    private void ShowPage(UIElement page)
    {
        ConnectPage.Visibility = page == ConnectPage ? Visibility.Visible : Visibility.Collapsed;
        CameraPage.Visibility = page == CameraPage ? Visibility.Visible : Visibility.Collapsed;
        StreamPage.Visibility = page == StreamPage ? Visibility.Visible : Visibility.Collapsed;
        ConnectTab.Style = (Style)FindResource(page == ConnectPage ? "Raised" : "Ghost");
        CameraTab.Style = (Style)FindResource(page == CameraPage ? "Raised" : "Ghost");
        StreamTab.Style = (Style)FindResource(page == StreamPage ? "Raised" : "Ghost");
    }

    private void Startup()
    {
        _session.StartDiscovery();
        RefreshCableHint();
        AdminRegister.Visibility = Visibility.Collapsed;
        if (!NativeCamera.TryLoad(out var error))
        {
            CameraStatus.Text = error + " Teams will not list a camera until that DLL is running.";
            AdminRegister.Visibility = Visibility.Visible;
            return;
        }
        var registered = NativeCamera.SpareCam_Register();
        var elevated = NativeCamera.SpareCam_IsElevated() != 0;

        // Elevated Start uses a different token than a normal launch. Frame Server often
        // returns E_NOINTERFACE from IMFVirtualCamera::Start for CurrentUser cameras created
        // elevated, even when Register (HKLM) succeeded. Re-register, then relaunch normally.
        if (elevated)
        {
            CameraStatus.Text =
                "Administrator registration finished (0x" + registered.ToString("X8") +
                "). Restarting SpareCam without elevation so the virtual camera can start for your user session…";
            try
            {
                RelaunchUnelevated();
                Close();
            }
            catch (Exception ex)
            {
                CameraStatus.Text =
                    "Registered as administrator (0x" + registered.ToString("X8") +
                    ") but could not restart without elevation (" + ex.Message +
                    "). Quit this window and open SpareCam normally from the Start Menu.";
            }
            return;
        }

        // Start first so Frame Server can create Global\SpareCam_Frames_<SID>. Opening the
        // ring before Start is best-effort (admin/CI); WriteFrame retries until it exists.
        var started = NativeCamera.SpareCam_StartVirtualCamera();
        var created = NativeCamera.SpareCam_CreateFrameBuffer();
        _cameraReady = started == 0;
        if (_cameraReady)
        {
            CameraStatus.Text =
                "SpareCam is registered for this Windows session. In Teams or the Camera app, choose SpareCam. Windows adds “Windows Virtual Camera” to the name. It disappears when you quit.";
            return;
        }

        var stage = NativeCamera.StartStage();
        var stageText = string.IsNullOrWhiteSpace(stage) ? "IMFVirtualCamera::Start" : stage;
        AdminRegister.Visibility = Visibility.Visible;
        CameraStatus.Text =
            "The virtual camera did not start (0x" + started.ToString("X8") +
            ") at " + stageText +
            ". Register returned 0x" + registered.ToString("X8") +
            " and the frame buffer returned 0x" + created.ToString("X8") +
            ". Register prepares COM registration; frames cross to Frame Server via a Global shared-memory ring. Windows 11 22H2 or newer is required. If Teams lists SpareCam but the picture stays black, quit Teams from the tray and reopen after SpareCam Start. If Start keeps failing, use “Register camera as administrator” once, then open SpareCam normally.";
    }

    private void Shutdown()
    {
        _session.Dispose();
        _audio.Dispose();
        if (_cameraReady)
        {
            try
            {
                NativeCamera.SpareCam_StopVirtualCamera();
            }
            catch
            {
                // The camera thread already exited.
            }
        }
    }

    private void FillChoices()
    {
        Preset.ItemsSource = new[] { "latency", "balanced", "quality" };
        Facing.ItemsSource = new[] { "back", "front" };
        WhiteBalance.ItemsSource = new[] { "auto", "daylight", "cloudy", "tungsten", "fluorescent" };
        Resolution.ItemsSource = new[] { "480p", "720p", "1080p" };
        Fps.ItemsSource = new[] { "15", "24", "30" };
        BufferMode.ItemsSource = new[] { "latest", "smooth" };
        Rotation.ItemsSource = new[] { "0", "90", "180", "270" };
        AspectModeBox.ItemsSource = new[] { AspectSettings.Label(AspectMode.Fit), AspectSettings.Label(AspectMode.Fill) };
        AspectModeBox.SelectedItem = AspectSettings.Label(AspectSettings.Load());
    }

    private void ApplyStateToControls()
    {
        _applying = true;
        Preset.SelectedItem = _control.Preset;
        Facing.SelectedItem = _control.Facing;
        Torch.IsChecked = _control.Torch;
        Mirror.IsChecked = _control.Mirror;
        DeskView.IsChecked = _control.DeskView;
        DeskFallbackWarn.Visibility = _control.DeskFallback ? Visibility.Visible : Visibility.Collapsed;
        Mic.IsChecked = _control.Mic;
        Zoom.Value = _control.Zoom;
        Exposure.Value = _control.Ev;
        WhiteBalance.SelectedItem = _control.WhiteBalance;
        Resolution.SelectedItem = _control.Height >= 1080 ? "1080p" : _control.Height <= 480 ? "480p" : "720p";
        Fps.SelectedItem = _control.Fps.ToString();
        Quality.Value = _control.JpegQuality;
        BufferMode.SelectedItem = _control.Buffer;
        Rotation.SelectedItem = _control.Rotation.ToString();
        AspectModeBox.SelectedItem = AspectSettings.Label(AspectSettings.Load());
        ZoomLabel.Text = _control.Zoom.ToString("0.0");
        EvLabel.Text = _control.Ev.ToString("0.0");
        QualityLabel.Text = _control.JpegQuality.ToString();
        _applying = false;
    }

    private void AspectMode_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_applying || AspectModeBox.SelectedItem is not string label)
        {
            return;
        }
        AspectSettings.Save(AspectSettings.ParseLabel(label));
    }

    private void OnVideo(byte[] jpeg, int width, int height, long ptsUs)
    {
        var bitmap = VideoPreview.TryCreateBitmap(jpeg, out var error);
        if (bitmap == null)
        {
            if (!string.IsNullOrWhiteSpace(error))
            {
                Status.Text = error;
            }
            return;
        }

        Preview.Source = bitmap;
        PreviewHint.Visibility = Visibility.Collapsed;
        var nowUs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() * 1000;
        var delay = (nowUs - ptsUs) / 1000.0;
        Latency.Text = delay is > -2000 and < 10000 ? $"Delay {delay:0} ms" : "Delay —";

        // Never decode NV12 / WriteFrame on the UI thread — that blocked paints once Start succeeded.
        if (_cameraReady)
        {
            VideoPreview.QueueVirtualCameraFrame(jpeg, width, height, ptsUs);
        }
    }

    private void OnAudio(byte[] pcm)
    {
        if (Monitor.IsChecked == true || Cable.IsChecked == true)
        {
            _audio.Write(pcm);
        }
    }

    private void OnRemoteControl(ControlState state)
    {
        _control.Facing = state.Facing;
        _control.Torch = state.Torch;
        _control.Rotation = state.Rotation;
        _control.Zoom = state.Zoom;
        _control.Ev = state.Ev;
        _control.WhiteBalance = state.WhiteBalance;
        _control.Preset = state.Preset;
        _control.Width = state.Width;
        _control.Height = state.Height;
        _control.Fps = state.Fps;
        _control.JpegQuality = state.JpegQuality;
        _control.Mic = state.Mic;
        _control.Buffer = state.Buffer;
        _control.Mirror = state.Mirror;
        _control.DeskView = state.DeskView;
        _control.DeskFallback = state.DeskFallback;
        ApplyStateToControls();
    }

    private void OnPaired(bool paired)
    {
        _paired = paired;
        if (paired)
        {
            // Re-push local UI state after a drop so mirror / stream settings match again.
            PushControl();
            AudioRoute_Changed(this, new RoutedEventArgs());
        }
        else if (!_session.WantsLink)
        {
            _audio.Stop();
        }
        RefreshLinkAction();
    }

    private void ShowUsb_Click(object sender, RoutedEventArgs e) => ShowLink(usb: true);

    private void ShowWifi_Click(object sender, RoutedEventArgs e) => ShowLink(usb: false);

    private void ShowLink(bool usb)
    {
        UsbLink.Visibility = usb ? Visibility.Visible : Visibility.Collapsed;
        WifiLink.Visibility = usb ? Visibility.Collapsed : Visibility.Visible;
        UsbTab.Style = (Style)FindResource(usb ? "Raised" : "Ghost");
        WifiTab.Style = (Style)FindResource(usb ? "Ghost" : "Raised");
        RefreshLinkAction();
    }

    private void RefreshLinkAction()
    {
        LinkAction.Content = _paired || _session.WantsLink
            ? "Disconnect"
            : UsbLink.Visibility == Visibility.Visible ? "Connect USB" : "Connect Wi-Fi";
    }

    private void LinkAction_Click(object sender, RoutedEventArgs e)
    {
        if (_paired || _session.WantsLink)
        {
            _session.Disconnect();
            RefreshLinkAction();
            return;
        }
        if (UsbLink.Visibility == Visibility.Visible)
        {
            _session.ConnectUsb();
            return;
        }
        if (string.IsNullOrWhiteSpace(Address.Text) || Pairing.Text.Trim().Length != 6)
        {
            Status.Text = "Enter the phone’s address and the 6-digit code on its screen.";
            return;
        }
        _session.Connect(Address.Text, Pairing.Text);
    }

    private void Control_Changed(object sender, RoutedEventArgs e)
    {
        if (_applying || !IsLoaded) return;
        ReadControls();
        PushControl();
    }

    private void Control_Changed(object sender, SelectionChangedEventArgs e) => Control_Changed(sender, new RoutedEventArgs());

    private void Control_Changed(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (_applying || !IsLoaded) return;
        ReadControls();
        ZoomLabel.Text = _control.Zoom.ToString("0.0");
        EvLabel.Text = _control.Ev.ToString("0.0");
        QualityLabel.Text = _control.JpegQuality.ToString();
        PushControl();
    }

    private void ReadControls()
    {
        var preset = Preset.SelectedItem as string ?? "balanced";
        if (preset != _control.Preset)
        {
            _control.Preset = preset;
            _control.ApplyPreset();
            ApplyStateToControls();
        }
        var facing = Facing.SelectedItem as string ?? "back";
        var facingChanged = facing != _control.Facing;
        _control.Facing = facing;
        _control.Torch = Torch.IsChecked == true;
        // Front defaults to mirrored (selfie); back defaults off. Manual Mirror wins until the lens changes.
        _control.Mirror = facingChanged ? ControlState.DefaultMirror(facing) : Mirror.IsChecked == true;
        _control.DeskView = DeskView.IsChecked == true;
        _control.Rotation = int.TryParse(Rotation.SelectedItem as string, out var rotation) ? rotation : 0;
        _control.Mic = Mic.IsChecked == true;
        _control.Zoom = Math.Round(Zoom.Value, 1);
        _control.Ev = Math.Round(Exposure.Value, 1);
        _control.WhiteBalance = WhiteBalance.SelectedItem as string ?? "auto";
        _control.Fps = int.TryParse(Fps.SelectedItem as string, out var fps) ? fps : 24;
        _control.JpegQuality = (int)Quality.Value;
        _control.Buffer = BufferMode.SelectedItem as string ?? "latest";
        switch (Resolution.SelectedItem as string)
        {
            case "480p":
                _control.Width = 640;
                _control.Height = 480;
                break;
            case "1080p":
                _control.Width = 1920;
                _control.Height = 1080;
                break;
            default:
                _control.Width = 1280;
                _control.Height = 720;
                break;
        }
        if (facingChanged)
        {
            ApplyStateToControls();
        }
    }

    private void PushControl()
    {
        if (_paired)
        {
            _session.SendControl(_control);
        }
    }

    private void AudioRoute_Changed(object sender, RoutedEventArgs e)
    {
        if (!IsLoaded) return;
        RefreshCableHint();
        if (!_paired) return;
        try
        {
            if (Cable.IsChecked == true)
            {
                var cable = _audio.CablePlaybackName();
                if (cable == null)
                {
                    CableHint.Text = "No virtual cable is installed. Install VB-CABLE or VoiceMeeter, then turn this on again. Teams selects the recording side, usually CABLE Output.";
                    _audio.Stop();
                    return;
                }
                _audio.Start(cable);
                CableHint.Text = "Phone audio is playing into " + cable + ". In Teams, choose the matching microphone, usually CABLE Output.";
            }
            else if (Monitor.IsChecked == true)
            {
                _audio.Start(null);
                CableHint.Text = "You can hear the phone here. Teams will not, until a virtual cable is selected.";
            }
            else
            {
                _audio.Stop();
            }
        }
        catch (Exception error)
        {
            CableHint.Text = error.Message;
        }
    }

    private void RefreshCableHint()
    {
        if (!IsLoaded) return;
        try
        {
            var cable = _audio.CablePlaybackName();
            Cable.IsEnabled = true;
            if (cable == null && string.IsNullOrWhiteSpace(CableHint.Text))
            {
                CableHint.Text = "A selectable microphone needs VB-CABLE or VoiceMeeter. SpareCam does not install a kernel audio driver.";
            }
        }
        catch (Exception error)
        {
            Cable.IsEnabled = false;
            CableHint.Text = error.Message;
        }
    }

    private void Admin_Click(object sender, RoutedEventArgs e) => RelaunchAsAdmin();

    private void RelaunchAsAdmin()
    {
        Process.Start(new ProcessStartInfo(Environment.ProcessPath ?? "")
        {
            UseShellExecute = true,
            Verb = "runas",
        });
        Close();
    }

    private static void RelaunchUnelevated()
    {
        var path = Environment.ProcessPath;
        if (string.IsNullOrWhiteSpace(path))
        {
            throw new InvalidOperationException("Process path is unavailable.");
        }
        // explorer.exe starts the app with the normal (non-elevated) user token.
        Process.Start(new ProcessStartInfo
        {
            FileName = "explorer.exe",
            Arguments = "\"" + path + "\"",
            UseShellExecute = true,
        });
    }
}
