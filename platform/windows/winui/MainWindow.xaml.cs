using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Text;
using Microsoft.UI.Composition.SystemBackdrops;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Foundation;
using Windows.System;

namespace VPodWindows;

public sealed class GameRow
{
    public string Id { get; set; } = "";
    public string Title { get; set; } = "";
    public string Subtitle { get; set; } = "";
    public string Version { get; set; } = "";
    public string Developer { get; set; } = "";
    public string Released { get; set; } = "";
}

public sealed class CatalogRow
{
    public string Kind { get; set; } = "";
    public string Id { get; set; } = "";
    public string Name { get; set; } = "";
    public string Version { get; set; } = "";
    public long Bytes { get; set; }
    public string State { get; set; } = "";
}

public sealed partial class MainWindow : Window
{
    private const int PanelW = 320;
    private const int PanelH = 240;
    private const int Scale = 2;

    private IntPtr _engine;
    private readonly DispatcherTimer _timer = new();
    private WriteableBitmap? _lcd;
    private byte[] _lcdBytes = Array.Empty<byte>();
    private uint[] _frame = new uint[PanelW * PanelH];
    private GCHandle _framePin;
    private uint _lastSeq;
    private int _tick;
    private bool _syncing;
    private bool _dragging;
    private bool _rewindHeld;
    private VpodEngineStatus _status;
    private List<GameRow> _games = new();
    private string _launchName = "";
    private bool _shelfLoaded;

    public MainWindow()
    {
        InitializeComponent();
        Title = "vPod";

        // Win11 22H2+ thin acrylic; Win10 falls back to Mica/None automatically.
        try { SystemBackdrop = new DesktopAcrylicBackdrop(); }
        catch { SystemBackdrop = new MicaBackdrop(); }

        ExtendsContentIntoTitleBar = true;
        SetTitleBar(Toolbar);

        _engine = VpodEngine.vpod_engine_create();
        _framePin = GCHandle.Alloc(_frame, GCHandleType.Pinned);

        var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        if (_engine != IntPtr.Zero)
        {
            VpodEngine.vpod_engine_smtc_init(_engine, hwnd);
            VpodEngine.vpod_engine_start(_engine);
        }

        _timer.Interval = TimeSpan.FromMilliseconds(33);
        _timer.Tick += (_, _) => OnTick();
        _timer.Start();

        Closed += (_, _) =>
        {
            _timer.Stop();
            if (_engine != IntPtr.Zero)
            {
                VpodEngine.vpod_engine_destroy(_engine);
                _engine = IntPtr.Zero;
            }
            if (_framePin.IsAllocated) _framePin.Free();
        };

        Root.Loaded += (_, _) => Root.Focus(FocusState.Programmatic);
        RefreshFromStatus(force: true);
    }

    // ---------- frame pump ----------

    private void OnTick()
    {
        if (_engine == IntPtr.Zero) return;
        _tick++;
        if (_tick % 3 == 0) VpodEngine.vpod_engine_pump(_engine);

        int has = VpodEngine.vpod_engine_grab(_engine, _framePin.AddrOfPinnedObject(), out uint seq);
        if (has != 0 && seq != _lastSeq)
        {
            _lastSeq = seq;
            DrawFrame();
        }
        if (_tick % 3 == 0)
        {
            VpodEngine.vpod_engine_status(_engine, out _status);
            RefreshFromStatus(force: false);
        }
    }

    private void DrawFrame()
    {
        if (_lcd == null)
        {
            _lcd = new WriteableBitmap(PanelW * Scale, PanelH * Scale);
            _lcdBytes = new byte[PanelW * Scale * PanelH * Scale * 4];
            LcdImage.Source = _lcd;
        }
        int rowBytes = PanelW * Scale * 4;
        for (int y = 0; y < PanelH; y++)
        {
            int row0 = (y * 2) * rowBytes;
            int row1 = row0 + rowBytes;
            for (int x = 0; x < PanelW; x++)
            {
                uint px = _frame[y * PanelW + x];
                byte b0 = (byte)(px & 0xFF);
                byte b1 = (byte)((px >> 8) & 0xFF);
                byte b2 = (byte)((px >> 16) & 0xFF);
                int o = row0 + x * 2 * 4;
                for (int k = 0; k < 2; k++)
                {
                    int oo = o + k * 4;
                    _lcdBytes[oo] = b0;
                    _lcdBytes[oo + 1] = b1;
                    _lcdBytes[oo + 2] = b2;
                    _lcdBytes[oo + 3] = 0xFF;
                    _lcdBytes[row1 + x * 2 * 4 + k * 4] = b0;
                    _lcdBytes[row1 + x * 2 * 4 + k * 4 + 1] = b1;
                    _lcdBytes[row1 + x * 2 * 4 + k * 4 + 2] = b2;
                    _lcdBytes[row1 + x * 2 * 4 + k * 4 + 3] = 0xFF;
                }
            }
        }
        using (var stream = _lcd.PixelBuffer.AsStream())
        {
            stream.Write(_lcdBytes, 0, _lcdBytes.Length);
        }
        _lcd.Invalidate();
    }

    // ---------- status -> UI ----------

    private void RefreshFromStatus(bool force)
    {
        _syncing = true;
        try
        {
            HoldToggle.IsChecked = _status.hold != 0;
            HoldSwitch2.IsOn = _status.hold != 0;
            AccurateItem.IsChecked = _status.accurate != 0;
            AccurateSwitch.IsOn = _status.accurate != 0;
            RepriseItem.IsChecked = _status.repriseos != 0;
            RepriseSwitch.IsOn = _status.repriseos != 0;
            SystemButton.Content = string.IsNullOrEmpty(_status.system_label) ? "iPod Classic" : _status.system_label;
            GuestCombo.SelectedIndex = _status.system switch { 0 => 0, 2 => 1, 3 => 2, 4 => 3, _ => 0 };

            MuteToggle.IsChecked = _status.muted != 0;
            MuteSwitch.IsOn = _status.muted != 0;
            VolumeSlider.Value = _status.volume_pct;
            VolumeSlider2.Value = _status.volume_pct;

            string bat = _status.battery_passthrough == 0 ? "OFF"
                       : _status.battery_present == 0 ? "AC"
                       : _status.battery_charging != 0 ? $"{_status.battery_percent}% AC"
                       : $"{_status.battery_percent}%";
            BatteryButton.Content = bat;
            BatterySwitch.IsOn = _status.battery_passthrough != 0;

            GamingSwitch.IsOn = _status.gaming_enabled != 0;
            GamingStateText.Text = _status.gaming_enabled == 0
                ? "Off — turn on and the guest restarts with save states, pause and rewind."
                : (_status.gaming_valid != 0 && !string.IsNullOrEmpty(_status.gaming_summary)
                    ? _status.gaming_summary
                    : "On");
            RewindHoldToggle.IsChecked = _rewindHeld;

            PlayModeSwitch.IsOn = _status.play_mode != 0;
            PlayExposeSwitch.IsOn = _status.play_expose != 0;

            // Play shell: shelf when idle, starting card until the launch row is reached.
            bool installBusy = _status.install_active != 0;
            bool showShelf = _status.play_mode != 0 && _status.play_running == 0 && !installBusy;
            bool showStarting = _status.play_mode != 0 && _status.play_running != 0 && !installBusy
                               && _status.play_expose == 0 && _status.play_launched == 0;
            PlayShelf.Visibility = showShelf ? Visibility.Visible : Visibility.Collapsed;
            StartingCard.Visibility = showStarting ? Visibility.Visible : Visibility.Collapsed;
            ProgressCard.Visibility = installBusy ? Visibility.Visible : Visibility.Collapsed;
            if (showShelf && !_shelfLoaded) LoadShelf();
            if (!showShelf) { _shelfLoaded = false; _games.Clear(); }
            if (showStarting)
            {
                StartingTitle.Text = string.IsNullOrEmpty(_launchName) ? "Starting game…" : $"Starting {_launchName}…";
                string st = _status.play_status ?? "";
                if (st.StartsWith("v7 ")) st = st.Substring(3);
                StartingStatus.Text = st.Length > 0 ? st : "Waiting for the game to launch";
            }
            if (installBusy)
            {
                ProgressLabel.Text = _status.install_label ?? "";
                InstallBar.Value = Math.Max(0, _status.install_pct);
                bool done = _status.install_phase == 5 || _status.install_phase == 6;
                ProgressError.Text = done ? (_status.install_error ?? "") : "";
                ProgressDismiss.Visibility = done ? Visibility.Visible : Visibility.Collapsed;
            }

            string strip = "";
            string gsum = _status.gaming_summary ?? "";
            if (_status.gaming_enabled != 0 && gsum.Length > 0) strip = gsum;
            if (_status.playing != 0 || _status.has_track != 0)
            {
                string ttl = _status.title ?? "";
                string art = _status.artist ?? "";
                string now = _status.has_track != 0
                    ? (art.Length > 0 ? $"{ttl} — {art}" : ttl)
                    : "vPod";
                strip = strip.Length > 0 ? $"{strip}   ·   {now}" : now;
            }
            StatusText.Text = strip;
            StatusStrip.Visibility = strip.Length > 0 ? Visibility.Visible : Visibility.Collapsed;

            AboutText.Text = "vPod for Windows (WinUI 3 shell) — guest 320x240 on the OS material. "
                           + "Audio and GPU state run in the shared engine; this window never redraws the guest UI.";
        }
        finally { _syncing = false; }
    }

    // ---------- click wheel ----------

    private sealed record WheelHit(int Sector, double Distance, double AngleDeg);

    private WheelHit HitTest(Point p)
    {
        double cx = WheelHost.ActualWidth / 2, cy = WheelHost.ActualHeight / 2;
        double dx = p.X - cx, dy = p.Y - cy;
        double d = Math.Sqrt(dx * dx + dy * dy);
        double ang = Math.Atan2(dy, dx) * 180.0 / Math.PI;
        int sector;
        if (d <= 58) sector = 5;
        else if (d > 150) sector = 0;
        else if (ang >= -135 && ang < -45) sector = 1;
        else if (ang >= -45 && ang < 45) sector = 2;
        else if (ang >= 45 && ang < 135) sector = 3;
        else sector = 4;
        return new WheelHit(sector, d, ang);
    }

    private int WheelPos(Point p)
    {
        double cx = WheelHost.ActualWidth / 2, cy = WheelHost.ActualHeight / 2;
        double dx = p.X - cx, dy = p.Y - cy;
        double ang = Math.Atan2(dx, -dy) * 180.0 / Math.PI;
        if (ang < 0) ang += 360;
        int pos = (int)(ang / 3.0 + 0.5);
        if (pos >= 120) pos -= 120;
        if (pos < 0) pos += 120;
        return pos;
    }

    private void ShowFinger(Point p)
    {
        double cx = WheelHost.ActualWidth / 2, cy = WheelHost.ActualHeight / 2;
        double dx = p.X - cx, dy = p.Y - cy;
        double d = Math.Sqrt(dx * dx + dy * dy);
        if (d < 0.01) return;
        double r = Math.Min(d, 128);
        FingerDot.Visibility = Visibility.Visible;
        FingerDot.Margin = new Thickness(cx + dx / d * r - 11, cy + dy / d * r - 11, 0, 0);
    }

    private void OnWheelPressed(object sender, PointerRoutedEventArgs e)
    {
        if (_engine == IntPtr.Zero) return;
        Point p = e.GetCurrentPoint(WheelHost).Position;
        WheelHit hit = HitTest(p);
        if (hit.Sector == 0) return;
        if (hit.Sector == 5)
        {
            VpodEngine.vpod_engine_sector(_engine, 5);
            return;
        }
        VpodEngine.vpod_engine_sector(_engine, hit.Sector);
        _dragging = true;
        VpodEngine.vpod_engine_touch(_engine, WheelPos(p));
        ShowFinger(p);
        WheelHost.CapturePointer(e.Pointer);
    }

    private void OnWheelMoved(object sender, PointerRoutedEventArgs e)
    {
        if (!_dragging || _engine == IntPtr.Zero) return;
        Point p = e.GetCurrentPoint(WheelHost).Position;
        VpodEngine.vpod_engine_touch(_engine, WheelPos(p));
        ShowFinger(p);
    }

    private void OnWheelReleased(object sender, PointerRoutedEventArgs e)
    {
        if (!_dragging || _engine == IntPtr.Zero) return;
        _dragging = false;
        VpodEngine.vpod_engine_touch_lift(_engine);
        FingerDot.Visibility = Visibility.Collapsed;
        WheelHost.ReleasePointerCapture(e.Pointer);
    }

    private void OnWheelScrolled(object sender, PointerRoutedEventArgs e)
    {
        if (_engine == IntPtr.Zero) return;
        int delta = e.GetCurrentPoint(WheelHost).Properties.MouseWheelDelta;
        for (int i = 0; i < Math.Max(1, Math.Abs(delta) / 120); i++)
            VpodEngine.vpod_engine_key(_engine, delta > 0 ? 'q' : 'e');
        e.Handled = true;
    }

    // ---------- keyboard ----------

    private void OnRootKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (_engine == IntPtr.Zero) return;
        int b = e.Key switch
        {
            VirtualKey.W or VirtualKey.Up => 'q',
            VirtualKey.S or VirtualKey.Down => 'e',
            VirtualKey.A or VirtualKey.Left => 'B',
            VirtualKey.D or VirtualKey.Right => 'F',
            VirtualKey.Enter => '\n',
            VirtualKey.Space => 'P',
            VirtualKey.Back or VirtualKey.Escape => 'M',
            VirtualKey.H => 'H',
            _ => -1
        };
        if (b >= 0) { VpodEngine.vpod_engine_key(_engine, b); e.Handled = true; }
        if (e.Key == VirtualKey.F10) { OpenQuickMenu(); e.Handled = true; }
    }

    // ---------- toolbar ----------

    private void OnHoldClick(object sender, RoutedEventArgs e)
    {
        SetOption("hold", HoldToggle.IsChecked == true ? "1" : "0");
    }

    private void OnHoldToggled2(object sender, RoutedEventArgs e)
    {
        if (!_syncing) SetOption("hold", HoldSwitch2.IsOn ? "1" : "0");
    }

    private void OnSystemPick(object sender, RoutedEventArgs e)
    {
        if (sender is MenuFlyoutItem item && int.TryParse(item.Tag?.ToString(), out int sys))
            SetOption("system", sys.ToString());
    }

    private void OnAccurateClick(object sender, RoutedEventArgs e)
    {
        SetOption("accurate", AccurateItem.IsChecked ? "1" : "0");
    }

    private void OnAccurateToggled(object sender, RoutedEventArgs e)
    {
        if (!_syncing) SetOption("accurate", AccurateSwitch.IsOn ? "1" : "0");
    }

    private void OnRepriseClick(object sender, RoutedEventArgs e)
    {
        SetOption("repriseos", RepriseItem.IsChecked ? "1" : "0");
    }

    private void OnRepriseToggled(object sender, RoutedEventArgs e)
    {
        if (!_syncing) SetOption("repriseos", RepriseSwitch.IsOn ? "1" : "0");
    }

    private void OnMuteClick(object sender, RoutedEventArgs e)
    {
        SetOption("muted", MuteToggle.IsChecked == true ? "1" : "0");
    }

    private void OnMuteToggled(object sender, RoutedEventArgs e)
    {
        if (!_syncing) SetOption("muted", MuteSwitch.IsOn ? "1" : "0");
    }

    private void OnVolumeChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (!_syncing) SetOption("volume", ((int)e.NewValue).ToString());
    }

    private void OnVolume2Changed(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (!_syncing) SetOption("volume", ((int)e.NewValue).ToString());
    }

    private void OnBatteryClick(object sender, RoutedEventArgs e)
    {
        SetOption("battery_passthrough", _status.battery_passthrough != 0 ? "0" : "1");
    }

    private void OnBatteryToggled(object sender, RoutedEventArgs e)
    {
        if (!_syncing) SetOption("battery_passthrough", BatterySwitch.IsOn ? "1" : "0");
    }

    private void OnSettingsClick(object sender, RoutedEventArgs e) => OpenQuickMenu();

    private void OnCloseClick(object sender, RoutedEventArgs e) => Close();

    private void OpenQuickMenu()
    {
        QuickOverlay.Visibility = Visibility.Visible;
        if (Nav.SelectedItem == null) Nav.SelectedItem = Nav.MenuItems[0];
        else OnNavSelection(Nav, null!);
        Nav.Focus(FocusState.Programmatic);
    }

    private void OnCloseQuickMenu(object sender, RoutedEventArgs e)
    {
        QuickOverlay.Visibility = Visibility.Collapsed;
        Root.Focus(FocusState.Programmatic);
    }

    private void OnNavSelection(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        string tag = (sender.SelectedItem as NavigationViewItem)?.Tag?.ToString() ?? "guest";
        PageGuest.Visibility = tag == "guest" ? Visibility.Visible : Visibility.Collapsed;
        PageAudio.Visibility = tag == "audio" ? Visibility.Visible : Visibility.Collapsed;
        PageGaming.Visibility = tag == "gaming" ? Visibility.Visible : Visibility.Collapsed;
        PagePlay.Visibility = tag == "play" ? Visibility.Visible : Visibility.Collapsed;
        PageStorage.Visibility = tag == "storage" ? Visibility.Visible : Visibility.Collapsed;
        PageUpdates.Visibility = tag == "updates" ? Visibility.Visible : Visibility.Collapsed;
        PageDeveloper.Visibility = tag == "developer" ? Visibility.Visible : Visibility.Collapsed;
        if (tag == "storage") RefreshStorageText();
    }

    private void SetOption(string key, string value)
    {
        if (_engine == IntPtr.Zero || _syncing) return;
        VpodEngine.vpod_engine_option(_engine, key, value);
    }

    // ---------- Guest page ----------

    private void OnGuestComboChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_syncing) return;
        int sys = GuestCombo.SelectedIndex switch { 1 => 2, 2 => 3, 3 => 4, _ => 0 };
        SetOption("system", sys.ToString());
    }

    // ---------- Gaming Extras page ----------

    private void OnGamingToggled(object sender, RoutedEventArgs e)
    {
        if (!_syncing) SetOption("gaming_extras", GamingSwitch.IsOn ? "1" : "0");
    }

    private void OnGamingPause(object sender, RoutedEventArgs e) =>
        Gaming(_status.gaming_paused != 0 ? "resume" : "pause", null);
    private void OnQuickSave(object sender, RoutedEventArgs e) => Gaming("save", "quick");
    private void OnQuickLoad(object sender, RoutedEventArgs e) => Gaming("load", "quick");
    private void OnSlotSave(object sender, RoutedEventArgs e) =>
        Gaming("save", (sender as FrameworkElement)?.Tag?.ToString() ?? "slot1");
    private void OnSlotLoad(object sender, RoutedEventArgs e) =>
        Gaming("load", (sender as FrameworkElement)?.Tag?.ToString() ?? "slot1");
    private void OnStepBack(object sender, RoutedEventArgs e) => Gaming("rewind", "back");
    private void OnStepForward(object sender, RoutedEventArgs e) => Gaming("rewind", "fwd");
    private void OnRewindHold(object sender, RoutedEventArgs e)
    {
        _rewindHeld = !_rewindHeld;
        Gaming("rewind", _rewindHeld ? "on" : "off");
        RewindHoldToggle.IsChecked = _rewindHeld;
    }

    private void Gaming(string verb, string? arg)
    {
        if (_engine == IntPtr.Zero) return;
        VpodEngine.vpod_engine_gaming(_engine, verb, arg);
    }

    // ---------- Play page & shelf ----------

    private void OnPlayModeToggled(object sender, RoutedEventArgs e)
    {
        if (_syncing) return;
        SetOption("play_mode", PlayModeSwitch.IsOn ? "1" : "0");
        _shelfLoaded = false;
    }

    private void OnPlayExposeToggled(object sender, RoutedEventArgs e)
    {
        if (!_syncing) SetOption("play_expose", PlayExposeSwitch.IsOn ? "1" : "0");
    }

    private void OnOpenShelf(object sender, RoutedEventArgs e)
    {
        SetOption("play_mode", "1");
        QuickOverlay.Visibility = Visibility.Collapsed;
    }

    private void OnBackToShelf(object sender, RoutedEventArgs e)
    {
        if (_engine != IntPtr.Zero) VpodEngine.vpod_engine_play_shelf(_engine);
    }

    private string ReadText(Func<IntPtr, UIntPtr, int> call)
    {
        long cap = 1 << 17;
        IntPtr buf = Marshal.AllocHGlobal((int)cap);
        try
        {
            call(buf, (UIntPtr)cap);
            string? s = Marshal.PtrToStringAnsi(buf);
            return s ?? "";
        }
        finally { Marshal.FreeHGlobal(buf); }
    }

    private void LoadShelf()
    {
        if (_engine == IntPtr.Zero) return;
        _shelfLoaded = true;
        _games = new List<GameRow>();
        string text = ReadText((b, c) => VpodEngine.vpod_engine_play_list(_engine, b, c));
        foreach (string line in text.Split('\n'))
        {
            string[] f = line.TrimEnd('\r').Split('\t');
            if (f.Length < 6 || f[0].Length == 0) continue;
            _games.Add(new GameRow
            {
                Id = f[0], Title = f[1], Version = f[2], Developer = f[3], Released = f[4],
                Subtitle = string.Join(" · ", new[] { f[2], f[3], f[4], f[5] }.Where(x => !string.IsNullOrWhiteSpace(x)))
            });
        }
        GameList.ItemsSource = _games;
        ShelfCount.Text = $"{_games.Count} game{(_games.Count == 1 ? "" : "s")}";
        ShelfEmpty.Visibility = _games.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        GameList.Visibility = _games.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
    }

    private void OnGameClick(object sender, ItemClickEventArgs e)
    {
        if (e.ClickedItem is GameRow g && _engine != IntPtr.Zero)
        {
            _launchName = g.Title;
            VpodEngine.vpod_engine_play_launch(_engine, g.Id);
        }
    }

    private void OnShelfAddMore(object sender, RoutedEventArgs e) => _ = ShowGetMoreAsync();

    private void OnShelfBack(object sender, RoutedEventArgs e) => SetOption("play_mode", "0");

    // ---------- install progress ----------

    private void OnProgressDismiss(object sender, RoutedEventArgs e)
    {
        if (_engine != IntPtr.Zero) VpodEngine.vpod_engine_install_ack(_engine);
        _shelfLoaded = false;
    }

    // ---------- Updates ----------

    private void OnUpdateReprise(object sender, RoutedEventArgs e)
    {
        if (_engine == IntPtr.Zero) return;
        int rc = VpodEngine.vpod_engine_update_reprise(_engine);
        UpdatesText.Text = rc == 0 ? "Updating RepriseOS and the vPod extensions…" : "Another install is running.";
        QuickOverlay.Visibility = Visibility.Collapsed;
    }

    private void OnUpdateHomebrew(object sender, RoutedEventArgs e)
    {
        if (_engine == IntPtr.Zero) return;
        int rc = VpodEngine.vpod_engine_install(_engine, 3, "extension", "", 0, "homebrew", null);
        UpdatesText.Text = rc == 0 ? "Updating installed homebrew…" : "Another install is running.";
        QuickOverlay.Visibility = Visibility.Collapsed;
    }

    // ---------- Storage ----------

    private void RefreshStorageText()
    {
        if (_engine == IntPtr.Zero) { StorageText.Text = ""; return; }
        string drive = ReadText((b, c) => VpodEngine.vpod_engine_storage(_engine, b, c));
        StorageText.Text = string.IsNullOrEmpty(drive) ? "vPod's own folder" : drive;
    }

    private async void OnChooseFolder(object sender, RoutedEventArgs e)
    {
        if (_engine == IntPtr.Zero) return;
        var picker = new Windows.Storage.Pickers.FolderPicker();
        picker.FileTypeFilter.Add("*");
        picker.SuggestedStartLocation = Windows.Storage.Pickers.PickerLocationId.MusicLibrary;
        var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        WinRT.Interop.InitializeWithWindow.Initialize(picker, hwnd);
        var folder = await picker.PickSingleFolderAsync();
        if (folder != null)
        {
            VpodEngine.vpod_engine_set_storage(_engine, folder.Path);
            RefreshStorageText();
        }
    }

    // ---------- Get More (catalog) ----------

    private void OnGetMoreClick(object sender, RoutedEventArgs e) => _ = ShowGetMoreAsync();

    private async System.Threading.Tasks.Task ShowGetMoreAsync()
    {
        if (_engine == IntPtr.Zero) return;
        string tsv = ReadText((b, c) => VpodEngine.vpod_engine_catalog(_engine, b, c));
        var rows = new List<CatalogRow>();
        foreach (string line in tsv.Split('\n'))
        {
            string[] f = line.TrimEnd('\r').Split('\t');
            if (f.Length < 6 || f[0].Length == 0) continue;
            long.TryParse(f[4], out long bytes);
            rows.Add(new CatalogRow { Kind = f[0], Id = f[1], Name = f[2], Version = f[3], Bytes = bytes, State = f[5] });
        }

        var panel = new StackPanel { Spacing = 6, MinWidth = 420 };
        if (rows.Count == 0)
            panel.Children.Add(new TextBlock { Text = "The catalog is empty. Check the network connection and try again." });
        foreach (CatalogRow r in rows)
        {
            string suffix = r.State == "update" ? "  [Update available]"
                : r.State == "staged" ? "  — Restart needed"
                : r.State == "installed" ? "  — Installed" : "";
            var b = new Button
            {
                Content = $"{r.Name}  {r.Version}{suffix}",
                Tag = r,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                HorizontalContentAlignment = HorizontalAlignment.Left
            };
            b.Click += (s, _) =>
            {
                if (s is Button btn && btn.Tag is CatalogRow row && _engine != IntPtr.Zero)
                {
                    bool remove = row.State == "installed";
                    VpodEngine.vpod_engine_install(_engine, 1, row.Kind, row.Id, remove ? 1 : 0, row.Name, null);
                }
            };
            panel.Children.Add(b);
        }
        var dialog = new ContentDialog
        {
            Title = "Get More",
            Content = new ScrollViewer { Content = panel, MaxHeight = 480 },
            CloseButtonText = "Close",
            XamlRoot = Root.XamlRoot
        };
        await dialog.ShowAsync();
    }
}
