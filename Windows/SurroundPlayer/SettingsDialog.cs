// Settings: port of SettingsView.swift (device, surround, sync). Changes apply at once,
// like the macOS app (the model reopens the current file at the same position).
using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace SurroundPlayer;

public sealed class SettingsDialog : ContentDialog
{
    private readonly PlayerModel _m;
    private readonly ComboBox _device = new() { HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly TextBlock _deviceNote = Note("");
    private readonly ComboBox _codec = new() { Header = "Surround output", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly TextBlock _mcNote = Note(
        "Multichannel PCM: surround is decoded and sent as uncompressed PCM in its own channel layout and sample rate " +
        "(up to 7.1, 24-bit/192 kHz), with exclusive access, bit-for-bit, nothing re-encoded. Needs HDMI straight into " +
        "an AV receiver (or a TV that passes it on over HDMI eARC): optical/S/PDIF can't carry it, so a TV feeding an " +
        "amp over optical downmixes it to stereo. If the device refuses the layout, the player falls back to stereo PCM.");
    private readonly ComboBox _ac3Rate = new() { Header = "Dolby Digital bitrate", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly ComboBox _dtsRate = new() { Header = "DTS bitrate", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly CheckBox _passthrough = new();
    private readonly CheckBox _stereo = new() { Content = "Also encode stereo sources" };
    private readonly TextBlock _dtsNote = Note(
        "DTS: in this mode native DTS tracks (and the DTS core of DTS-HD) also pass through untouched. The DTS encoder is " +
        "FFmpeg's, which is marked experimental and is less refined than its AC3 encoder. Some TVs don't accept or forward " +
        "DTS; if the device refuses it the player falls back to PCM, and if the amp goes silent use Dolby Digital.");
    private readonly Slider _latency = new() { Minimum = -500, Maximum = 1000, StepFrequency = 10, Header = "Audio latency" };
    private readonly TextBlock _latencyText = new() { VerticalAlignment = VerticalAlignment.Center, Width = 64, TextAlignment = TextAlignment.Right };
    private bool _loading;

    // stereo upmix (port of the Mac's Settings > Stereo Upmix)
    private readonly ComboBox _upmixMode = new() { Header = "Upmix stereo to 5.1", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly TextBlock _upmixBlurb = Note("");
    private readonly StackPanel _upmixControls = new() { Spacing = 10 };
    private readonly CheckBox _upmixVideo = new() { Content = "Also for videos with stereo sound" };
    // mono to surround (1.11.0)
    private readonly ComboBox _monoMode = new() { Header = "Mono recordings", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly ComboBox _monoSize = new() { Header = "Room sound", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly Slider _monoAmount = new() { Header = "Room amount", Minimum = 0, Maximum = 100, StepFrequency = 5, IsThumbToolTipEnabled = false };
    private readonly TextBlock _monoAmountLabel = new() { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
    private readonly List<(Slider Slider, TextBlock Label, Func<double> Get, Func<double, string> Format)> _upmixSliders = new();
    private readonly ComboBox _upmixXover = new() { Header = "Bass crossover", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly ComboBox _upmixMove = new() { Header = "Bass to subwoofer", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly ComboBox _upmixHighcut = new() { Header = "Rear high-cut", HorizontalAlignment = HorizontalAlignment.Stretch };
    private static readonly int[] Crossovers = { 60, 80, 100, 120, 150, 200, 250 };
    private static readonly int[] Highcuts = { 0, 4000, 6000, 7000, 8000, 10000, 12000, 16000 };

    private IntPtr _owner;   // the window that holds the settings (for the file dialogs)
    /// Shown in its own window (1.14.0, movable) rather than as a dialog: SettingsWindow takes Content and calls these.
    public IntPtr OwnerWindow { get => _owner; set => _owner = value; }
    private event Action? HostShown, HostHidden;
    public void NotifyShown() => HostShown?.Invoke();
    public void NotifyHidden() => HostHidden?.Invoke();

    public SettingsDialog(PlayerModel model, XamlRoot? root, IntPtr owner = default)
    {
        _m = model;
        if (root != null) XamlRoot = root;
        _owner = owner;
        Opened += (_, _) => NotifyShown();
        Closed += (_, _) => NotifyHidden();
        Title = "Settings";
        CloseButtonText = "Done";
        DefaultButton = ContentDialogButton.Close;

        _codec.Items.Add("Dolby Digital bitstream (AC3, transcoded)");
        _codec.Items.Add("DTS bitstream (transcoded)");
        _codec.Items.Add("Multichannel PCM (no transcoding, HDMI to an AV receiver)");
        _codec.Items.Add("Off (stereo PCM)");
        _codec.Items.Add("Headphones (virtual surround)");
        _codec.Items.Add("Virtual surround speakers (two speakers, 1.13.0)");
        foreach (var s in new[] { "384 kb/s", "448 kb/s (DVD)", "640 kb/s (Blu-ray, best)" }) _ac3Rate.Items.Add(s);
        foreach (var s in new[] { "1509 kb/s (full rate, best)", "754 kb/s (half rate)" }) _dtsRate.Items.Add(s);

        var panel = new StackPanel { Spacing = 10, Width = 480 };
        panel.Children.Add(Section("Audio Device"));
        panel.Children.Add(_device);
        panel.Children.Add(_deviceNote);
        panel.Children.Add(Section("Surround"));
        panel.Children.Add(_codec);
        panel.Children.Add(_mcNote);
        panel.Children.Add(_ac3Rate);
        panel.Children.Add(_dtsRate);
        panel.Children.Add(_passthrough);
        panel.Children.Add(_stereo);
        panel.Children.Add(Note(
            "Multichannel audio (E-AC3, DTS-HD, TrueHD, AAC, FLAC, …) is decoded, downmixed to 5.1 when needed and re-encoded " +
            "to the chosen format, then sent as an IEC 61937 bitstream with exclusive access to the device (WASAPI exclusive " +
            "mode, as Kodi does). The TV only has to forward it over optical to the amp. Stereo sources play as PCM unless " +
            "the option above is on; turn it on if your amp drops out when switching between PCM and surround."));
        panel.Children.Add(_dtsNote);
        BuildHeadphones(panel);
        BuildSpeakers(panel);
        BuildUpmix(panel);
        BuildTone(panel);
        panel.Children.Add(Section("Visualiser"));
        var vis = new ToggleSwitch { Header = "Show visualiser for music", IsOn = model.VisualizerEnabled };
        vis.Toggled += (_, _) => _m.VisualizerEnabled = vis.IsOn;
        panel.Children.Add(vis);
        panel.Children.Add(Note(
            "A MilkDrop-style feedback visualiser that reacts to the audio actually leaving the speakers. When on, it also " +
            "replaces the picture of files with a video track. Keys: V toggle, ] / [ next / previous preset, L lock preset, " +
            "F full screen."));
        panel.Children.Add(Section("Album Art"));
        var artLabel = new TextBlock { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 64, TextAlignment = TextAlignment.Right };
        var artSlider = new Slider { Header = "Album art size", Minimum = 1, Maximum = 4, StepFrequency = 0.25, IsThumbToolTipEnabled = false,
                                     Value = _m.ArtworkScale };
        artLabel.Text = $"{_m.ArtworkScale:0.##}x";
        artSlider.ValueChanged += (_, e) => { _m.ArtworkScale = e.NewValue; artLabel.Text = $"{_m.ArtworkScale:0.##}x"; };
        var artRow = new Grid { ColumnSpacing = 8 };
        artRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        artRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        artRow.Children.Add(artSlider);
        Grid.SetColumn(artLabel, 1);
        artRow.Children.Add(artLabel);
        panel.Children.Add(artRow);
        panel.Children.Add(Note("How big the album cover is shown when there's no video or visualiser: 1x (the usual size) " +
                                "to 4x. It never grows past what fits in the window."));
        panel.Children.Add(Section("Sync"));
        var lat = new Grid { ColumnSpacing = 8 };
        lat.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        lat.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        lat.Children.Add(_latency);
        Grid.SetColumn(_latencyText, 1);
        lat.Children.Add(_latencyText);
        panel.Children.Add(lat);
        panel.Children.Add(Note("If sound arrives after the picture (the amp's decoding delay), raise this to delay the video by the same amount."));
        var syncTest = new Button { Content = "Test sync with a flash and a beep…" };
        syncTest.Click += (_, _) => SyncTestWindow.Open(_m, () =>
        {
            bool was = _loading;
            _loading = true;
            _latency.Value = _m.AvOffsetMs;
            _latencyText.Text = $"{(int)_m.AvOffsetMs} ms";
            _loading = was;
        });
        panel.Children.Add(syncTest);
        panel.Children.Add(Note("Like the Fire TV's AV Sync Tuning: a dot sweeps across and flashes as a beep plays through your amp. Adjust " +
                                "until the flash and the beep happen together, and that's the Audio latency for films. Turn the volume down first."));
        var v = typeof(SettingsDialog).Assembly.GetName().Version;
        var about = Note($"Surround Player {v?.ToString(3)}");
        about.Margin = new Thickness(0, 12, 0, 0);
        panel.Children.Add(about);
        var manual = new HyperlinkButton
        {
            Content = "Open the user manual",
            NavigateUri = new Uri("https://github.com/willpaulsmith-maker/SurroundPlayer/blob/releases/Surround_Player_Manual.pdf"),
            Padding = new Thickness(0),
        };
        panel.Children.Add(manual);
        Content = new ScrollViewer { Content = panel, MaxHeight = 640 };

        Load();
        _device.SelectionChanged += (_, _) =>
        {
            if (_loading || _device.SelectedIndex < 0) return;
            _m.DeviceUID = _device.SelectedIndex == 0 ? "" : _m.Devices[_device.SelectedIndex - 1].Uid;
            Load();
        };
        _codec.SelectionChanged += (_, _) =>
        {
            if (_loading || _codec.SelectedIndex < 0) return;
            _m.SetSurroundOutput(Math.Min(_codec.SelectedIndex, 5));   // one reopen (1.10.8)
            Load();
        };
        _ac3Rate.SelectionChanged += (_, _) => { if (!_loading) _m.Ac3Bitrate = new[] { 384, 448, 640 }[_ac3Rate.SelectedIndex]; };
        _dtsRate.SelectionChanged += (_, _) => { if (!_loading) _m.DtsBitrate = _dtsRate.SelectedIndex == 1 ? 754 : 1509; };
        _passthrough.Click += (_, _) => _m.Ac3Passthrough = _passthrough.IsChecked == true;
        _stereo.Click += (_, _) => _m.StereoAsAC3 = _stereo.IsChecked == true;
        _latency.ValueChanged += (_, e) =>
        {
            _latencyText.Text = $"{(int)e.NewValue} ms";
            if (!_loading) _m.AvOffsetMs = e.NewValue;
        };
    }

    private void Load()
    {
        _loading = true;
        _device.Items.Clear();
        _device.Items.Add("System Default");
        foreach (var d in _m.Devices) _device.Items.Add($"{d.Name}{(d.IsHdmi ? " (HDMI)" : "")} — {d.Channels} ch");
        int sel = _m.DeviceUID.Length == 0 ? 0 : _m.Devices.ToList().FindIndex(d => d.Uid == _m.DeviceUID) + 1;
        _device.SelectedIndex = sel;
        var dev = _m.SelectedDevice;
        _deviceNote.Text = dev == null ? "" : dev.CanBitstream
            ? $"{dev.Name} is a digital output: Dolby Digital / DTS bitstreaming is available."
            : $"{dev.Name} is not a digital output, so PCM is always used (bitstream would play as noise).";
        bool hp = _m.Headphones, spk = _m.HpSpeakers;
        bool mc = !hp && _m.MultichannelPcm, off = hp || (!mc && !_m.Ac3Enabled);
        _codec.SelectedIndex = spk ? 5 : hp ? 4 : mc ? 2 : off ? 3 : _m.BitstreamCodec == 1 ? 1 : 0;
        _hpPanel.Visibility = hp && !spk ? Visibility.Visible : Visibility.Collapsed;
        _spkPanel.Visibility = spk ? Visibility.Visible : Visibility.Collapsed;
        LoadHeadphones();
        LoadSpeakers();
        _ac3Rate.SelectedIndex = _m.Ac3Bitrate switch { 384 => 0, 448 => 1, _ => 2 };
        _dtsRate.SelectedIndex = _m.DtsBitrate < 1000 ? 1 : 0;
        bool dts = !mc && !off && _m.BitstreamCodec == 1, ac3 = !mc && !off && !dts;
        _mcNote.Visibility = mc ? Visibility.Visible : Visibility.Collapsed;
        _ac3Rate.Visibility = ac3 ? Visibility.Visible : Visibility.Collapsed;
        _dtsRate.Visibility = dts ? Visibility.Visible : Visibility.Collapsed;
        _dtsNote.Visibility = dts ? Visibility.Visible : Visibility.Collapsed;
        _stereo.Visibility = mc || off ? Visibility.Collapsed : Visibility.Visible;
        _passthrough.Visibility = off ? Visibility.Collapsed : Visibility.Visible;
        _passthrough.Content = ac3 ? "Pass native Dolby Digital tracks through untouched"
                                   : "Pass native Dolby Digital and DTS tracks through untouched";
        _passthrough.IsChecked = _m.Ac3Passthrough;
        _stereo.IsChecked = _m.StereoAsAC3;
        _latency.Value = _m.AvOffsetMs;
        _latencyText.Text = $"{(int)_m.AvOffsetMs} ms";
        LoadUpmix();
        LoadLoudness();
        _loading = false;
    }

    // ------------------------------------------------------------------ headphones (1.12.0)

    private readonly StackPanel _hpPanel = new() { Spacing = 10 };
    private readonly ComboBox _hpModel = new() { Header = "Virtual room", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly ComboBox _hpRoom = new() { Header = "Room size", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly Slider _hpRoomPct = new() { Header = "Room level", Minimum = 0, Maximum = 100, StepFrequency = 5, IsThumbToolTipEnabled = false };
    private readonly TextBlock _hpRoomPctText = new() { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
    private readonly Slider _hpBass = new() { Header = "Bass", Minimum = -12, Maximum = 12, StepFrequency = 0.5, IsThumbToolTipEnabled = false };
    private readonly TextBlock _hpBassText = new() { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
    private readonly TextBlock _hpBrirText = new() { TextWrapping = TextWrapping.Wrap };
    private readonly Button _hpBrirChoose = new() { Content = "Choose BRIR file…" };
    private readonly Button _hpBrirClear = new() { Content = "Clear" };
    private readonly CheckBox _hpBrirEq = new() { Content = "Equalise the BRIR (untick for sets already made for headphones)" };
    private readonly StackPanel _hpModelled = new() { Spacing = 10 }, _hpBrir = new() { Spacing = 10 };
    private readonly CheckBox _hpVirtual = new() { Content = "Virtual surround (untick for a plain stereo mix, to compare)" };

    private static Grid SliderRow(Slider s, TextBlock t)
    {
        var row = new Grid { ColumnSpacing = 8 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.Children.Add(s);
        Grid.SetColumn(t, 1);
        row.Children.Add(t);
        return row;
    }

    private void BuildHeadphones(StackPanel panel)
    {
        _hpModel.Items.Add("Modelled room (built in)");
        _hpModel.Items.Add("BRIR file (HeSuVi / Impulcifer)");
        foreach (var r in new[] { "Small", "Medium", "Large" }) _hpRoom.Items.Add(r);
        _hpPanel.Children.Add(Section("Headphones"));
        _hpPanel.Children.Add(_hpVirtual);
        _hpPanel.Children.Add(_hpModel);
        _hpModelled.Children.Add(_hpRoom);
        _hpModelled.Children.Add(SliderRow(_hpRoomPct, _hpRoomPctText));
        _hpPanel.Children.Add(_hpModelled);
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        buttons.Children.Add(_hpBrirChoose);
        buttons.Children.Add(_hpBrirClear);
        _hpBrir.Children.Add(_hpBrirText);
        _hpBrir.Children.Add(buttons);
        _hpBrir.Children.Add(_hpBrirEq);
        _hpPanel.Children.Add(_hpBrir);
        _hpPanel.Children.Add(SliderRow(_hpBass, _hpBassText));
        _hpPanel.Children.Add(Note(
            "Surround through headphones: each speaker of a 5.1 or 7.1 soundtrack is placed around you, the way the Headphone " +
            "Virtualiser app does it. Stereo music is upmixed to 5.1 first when Stereo Upmix is on (with \"Also for videos\" for " +
            "films with stereo sound); otherwise it plays as two speakers in front of you. Choose your headphones as the Audio " +
            "Device above. A BRIR file is a measurement of real speakers in a real room (HeSuVi 14-channel WAV, Impulcifer, or a " +
            "4-channel stereo pair). Lip sync allows for the extra delay by itself."));
        panel.Children.Add(_hpPanel);

        _hpModel.SelectionChanged += (_, _) => { if (!_loading && _hpModel.SelectedIndex >= 0) { _m.HpModel = _hpModel.SelectedIndex; LoadHeadphones(); } };
        _hpRoom.SelectionChanged += (_, _) => { if (!_loading && _hpRoom.SelectedIndex >= 0) _m.HpRoom = _hpRoom.SelectedIndex; };
        _hpRoomPct.ValueChanged += (_, e) => { if (!_loading) _m.HpRoomPct = e.NewValue; _hpRoomPctText.Text = e.NewValue < 1 ? "Head only" : $"{e.NewValue:0} %"; };
        _hpBass.ValueChanged += (_, e) => { if (!_loading) _m.HpBassDb = e.NewValue; _hpBassText.Text = Math.Abs(e.NewValue) < 0.25 ? "Flat" : $"{e.NewValue:+0.0;-0.0} dB"; };
        _hpBrirEq.Click += (_, _) => { if (!_loading) _m.HpBrirEq = _hpBrirEq.IsChecked == true; };
        _hpVirtual.Click += (_, _) => { if (!_loading) { _m.HpVirtual = _hpVirtual.IsChecked == true; LoadHeadphones(); } };
        _hpBrirChoose.Click += async (_, _) =>
        {
            List<string> paths;
            try { paths = FileDialogs.Open(_owner, "Choose a BRIR file", folders: false, multiple: false, new[] { ("BRIR (WAV)", "*.wav"), ("All files", "*.*") }); }
            catch (Exception ex) { _hpBrirText.Text = $"The file dialog didn't open ({ex.Message})"; return; }
            if (paths.Count == 0) return;
            _hpBrirText.Text = "Loading…";
            await _m.SetBrirFile(paths[0]);
            LoadHeadphones();
        };
        _hpBrirClear.Click += async (_, _) => { await _m.SetBrirFile(null); LoadHeadphones(); };
    }

    private void LoadHeadphones()
    {
        bool wasLoading = _loading;
        _loading = true;
        _hpModel.SelectedIndex = _m.HpModel;
        _hpRoom.SelectedIndex = _m.HpRoom;
        _hpRoomPct.Value = _m.HpRoomPct;
        _hpRoomPctText.Text = _m.HpRoomPct < 1 ? "Head only" : $"{_m.HpRoomPct:0} %";
        _hpBass.Value = _m.HpBassDb;
        _hpBassText.Text = Math.Abs(_m.HpBassDb) < 0.25 ? "Flat" : $"{_m.HpBassDb:+0.0;-0.0} dB";
        _hpBrirEq.IsChecked = _m.HpBrirEq;
        _hpVirtual.IsChecked = _m.HpVirtual;
        _hpModel.IsEnabled = _m.HpVirtual;
        _hpModelled.Opacity = _hpBrir.Opacity = _m.HpVirtual ? 1.0 : 0.5;
        bool brir = _m.HpModel == 1;
        _hpModelled.Visibility = brir ? Visibility.Collapsed : Visibility.Visible;
        _hpBrir.Visibility = brir ? Visibility.Visible : Visibility.Collapsed;
        string name = _m.HpBrirPath.Length == 0 ? "" : System.IO.Path.GetFileName(_m.HpBrirPath);
        _hpBrirText.Text = _m.HpBrirPath.Length == 0 ? "No BRIR file chosen: the modelled room plays until you choose one."
                         : _m.HpBrirStatus == "loaded" ? $"Using {name}."
                         : _m.HpBrirStatus.Length == 0 ? $"{name} (loading…)"
                         : $"{name} can't be used: {_m.HpBrirStatus}. The modelled room plays instead.";
        _hpBrirClear.IsEnabled = _m.HpBrirPath.Length > 0;
        _loading = wasLoading;
    }

    // ------------------------------------------------------------------ virtual surround speakers (1.13.0)

    private readonly StackPanel _spkPanel = new() { Spacing = 10 };
    private readonly CheckBox _spkVirtual = new() { Content = "Virtual surround (untick for a plain stereo mix, to compare)" };
    private readonly Slider _spkSpan = new() { Header = "Angle between the speakers (from where you sit)", Minimum = 20, Maximum = 120, StepFrequency = 1, IsThumbToolTipEnabled = false };
    private readonly TextBlock _spkSpanText = new() { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
    private readonly Slider _spkStrength = new() { Header = "Strength", Minimum = 0, Maximum = 100, StepFrequency = 5, IsThumbToolTipEnabled = false };
    private readonly TextBlock _spkStrengthText = new() { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
    private readonly Slider _spkRoom = new() { Header = "Room level", Minimum = 0, Maximum = 100, StepFrequency = 5, IsThumbToolTipEnabled = false };
    private readonly TextBlock _spkRoomText = new() { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
    private readonly NumberBox _spkSpacing = new() { Header = "Speakers apart", Minimum = 0.1, Maximum = 20, SmallChange = 0.1, Value = 2, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact, Width = 150 };
    private readonly NumberBox _spkDistance = new() { Header = "You from them", Minimum = 0.1, Maximum = 20, SmallChange = 0.1, Value = 2, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact, Width = 150 };
    private readonly Button _spkWork = new() { Content = "Work out the angle", VerticalAlignment = VerticalAlignment.Bottom };

    private static string SpanText(double v) => Math.Abs(v - 60) < 0.5 ? "60° (triangle)" : $"{v:0}°";

    private void BuildSpeakers(StackPanel panel)
    {
        _spkPanel.Children.Add(Section("Virtual Surround Speakers"));
        _spkPanel.Children.Add(_spkVirtual);
        _spkPanel.Children.Add(SliderRow(_spkSpan, _spkSpanText));
        var calc = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
        calc.Children.Add(_spkSpacing);
        calc.Children.Add(_spkDistance);
        calc.Children.Add(_spkWork);
        _spkPanel.Children.Add(calc);
        _spkPanel.Children.Add(SliderRow(_spkStrength, _spkStrengthText));
        _spkPanel.Children.Add(SliderRow(_spkRoom, _spkRoomText));
        _spkPanel.Children.Add(Note(
            "Surround from two ordinary speakers: the sound is made for headphones (each speaker of a 5.1 or 7.1 soundtrack " +
            "placed around you), then each speaker also plays a cancelling copy of the other, so your left ear hears mainly " +
            "the left speaker and your right ear the right one. Sit centred between the speakers and face them: the effect " +
            "narrows if you move more than a little to one side. Set the angle the speakers make from your seat (measure " +
            "their spacing and your distance, in metres or feet, and press Work out the angle). Strength sets how much is " +
            "cancelled: more is wider but colours the sound more. Bass is left as it is. Your own room adds its echo, so the " +
            "virtual room is kept low. Choose your speakers' output as the Audio Device above."));
        panel.Children.Add(_spkPanel);

        _spkVirtual.Click += (_, _) => { if (!_loading) { _m.HpVirtual = _spkVirtual.IsChecked == true; LoadSpeakers(); } };
        _spkSpan.ValueChanged += (_, e) => { if (!_loading) _m.SpkSpan = e.NewValue; _spkSpanText.Text = SpanText(e.NewValue); };
        _spkStrength.ValueChanged += (_, e) => { if (!_loading) _m.SpkStrength = e.NewValue; _spkStrengthText.Text = e.NewValue < 1 ? "None" : $"{e.NewValue:0} %"; };
        _spkRoom.ValueChanged += (_, e) => { if (!_loading) _m.SpkRoomPct = e.NewValue; _spkRoomText.Text = e.NewValue < 1 ? "Head only" : $"{e.NewValue:0} %"; };
        _spkWork.Click += (_, _) =>
        {
            if (double.IsNaN(_spkSpacing.Value) || double.IsNaN(_spkDistance.Value)) return;
            _spkSpan.Value = PlayerModel.SpanFromDistances(_spkSpacing.Value, _spkDistance.Value);   // ValueChanged saves it
        };
    }

    private void LoadSpeakers()
    {
        bool wasLoading = _loading;
        _loading = true;
        _spkVirtual.IsChecked = _m.HpVirtual;
        _spkSpan.Value = _m.SpkSpan;
        _spkSpanText.Text = SpanText(_m.SpkSpan);
        _spkStrength.Value = _m.SpkStrength;
        _spkStrengthText.Text = _m.SpkStrength < 1 ? "None" : $"{_m.SpkStrength:0} %";
        _spkRoom.Value = _m.SpkRoomPct;
        _spkRoomText.Text = _m.SpkRoomPct < 1 ? "Head only" : $"{_m.SpkRoomPct:0} %";
        foreach (var c in new FrameworkElement[] { _spkSpan, _spkStrength, _spkRoom, _spkSpacing, _spkDistance, _spkWork })
            c.Opacity = _m.HpVirtual ? 1.0 : 0.5;
        _loading = wasLoading;
    }

    // ------------------------------------------------------------------ stereo upmix

    private void BuildUpmix(StackPanel panel)
    {
        panel.Children.Add(Section("Stereo Upmix"));
        foreach (var t in PlayerModel.UpmixModeTitles) _upmixMode.Items.Add(t);
        panel.Children.Add(_upmixMode);
        panel.Children.Add(_upmixBlurb);
        _upmixControls.Children.Add(_upmixVideo);
        // dB sliders: the left end (-20) means off (-40 in the engine)
        AddSlider("Surround level", -20, 6, 0.5, () => Math.Max(-20, _m.UpmixSurroundDb), v => _m.UpmixSurroundDb = v <= -20 ? -40 : v,
                  v => v <= -20 ? "Off" : $"{v:+0.0;-0.0} dB");
        AddSlider("Centre focus", 0, 1, 0.05, () => _m.UpmixCenter, v => _m.UpmixCenter = v,
                  v => v < 0.05 ? "Phantom" : v > 0.95 ? "Locked" : $"{v * 100:0}%");
        AddSlider("Front width", 0, 1, 0.05, () => _m.UpmixWidth, v => _m.UpmixWidth = v,
                  v => Math.Abs(v - 0.5) < 0.01 ? "As recorded" : $"{v * 100:0}%");
        AddSlider("Subwoofer (LFE)", -20, 6, 0.5, () => Math.Max(-20, _m.UpmixLfeDb), v => _m.UpmixLfeDb = v <= -20 ? -40 : v,
                  v => v <= -20 ? "Off" : $"{v:+0.0;-0.0} dB");

        var adv = new StackPanel { Spacing = 10 };
        foreach (var hz in Crossovers) _upmixXover.Items.Add($"{hz} Hz");
        _upmixMove.Items.Add("Copy (main speakers keep it)");
        _upmixMove.Items.Add("Move (small main speakers)");
        foreach (var hz in Highcuts) _upmixHighcut.Items.Add(hz == 0 ? "Off" : $"{hz / 1000} kHz");
        adv.Children.Add(_upmixXover);
        adv.Children.Add(_upmixMove);
        AddSlider("Rear delay", 0, 30, 1, () => _m.UpmixRearDelayMs, v => _m.UpmixRearDelayMs = v,
                  v => v < 0.5 ? "Off" : $"{v:0} ms", adv);
        adv.Children.Add(_upmixHighcut);
        adv.Children.Add(Note(
            "Crossover: bass below it goes to the subwoofer channel (changing it causes a short dropout). Most AV receivers " +
            "already send the speakers' bass to the subwoofer, so a strong LFE level can double the bass. Rear delay keeps " +
            "sounds anchored at the front; the high-cut makes the rears read as room sound rather than as speakers you can point at."));
        // mono to surround: a room for mono recordings, which the upmix places in the surround speakers
        _monoMode.Items.Add("Off");
        _monoMode.Items.Add("Automatic (when the sound is mono)");
        _monoMode.Items.Add("Always (also for stereo)");
        _monoSize.Items.Add("Room");
        _monoSize.Items.Add("Small room");
        _upmixControls.Children.Add(_monoMode);
        var monoRow = new Grid { ColumnSpacing = 8 };
        monoRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        monoRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        monoRow.Children.Add(_monoAmount);
        Grid.SetColumn(_monoAmountLabel, 1);
        monoRow.Children.Add(_monoAmountLabel);
        _upmixControls.Children.Add(monoRow);
        _upmixControls.Children.Add(_monoSize);
        _upmixControls.Children.Add(Note(
            "A mono recording has no surround sound to find. With this on, the player gives it a quiet room (reflections " +
            "that differ left and right), which the upmix sends to the surround speakers; voices and bass stay where they were. " +
            "Automatic switches it on when the sound is mono (one channel, or left and right the same) and leaves stereo alone. " +
            "It adds atmosphere, not movement: nothing will travel around the room."));
        _monoMode.SelectionChanged += (_, _) => { if (!_loading && _monoMode.SelectedIndex >= 0) { _m.MonoMode = _monoMode.SelectedIndex; ShowMono(); } };
        _monoSize.SelectionChanged += (_, _) => { if (!_loading && _monoSize.SelectedIndex >= 0) _m.MonoSmall = _monoSize.SelectedIndex == 1; };
        _monoAmount.ValueChanged += (_, e) =>
        {
            if (!_loading) _m.MonoAmountPct = e.NewValue;
            _monoAmountLabel.Text = e.NewValue < 1 ? "Off" : $"{e.NewValue:0} %";
        };

        _upmixControls.Children.Add(new Expander
        {
            Header = "Advanced", Content = adv,
            HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch,
        });
        _upmixControls.Children.Add(Note("Changes apply while playing. U turns upmix on and off. The output badge shows UPMIX while it is active."));
        panel.Children.Add(_upmixControls);

        _upmixMode.SelectionChanged += (_, _) =>
        {
            if (_loading || _upmixMode.SelectedIndex < 0 || _m.UpmixBlocked) return;   // blocked: "Off" is only shown, not chosen
            _m.UpmixMode = (UpmixMode)_upmixMode.SelectedIndex;
            Load();
        };
        _upmixVideo.Click += (_, _) => _m.UpmixIncludeVideo = _upmixVideo.IsChecked == true;
        _upmixXover.SelectionChanged += (_, _) => { if (!_loading && _upmixXover.SelectedIndex >= 0) { _m.UpmixCrossoverHz = Crossovers[_upmixXover.SelectedIndex]; LoadUpmixMode(); } };
        _upmixMove.SelectionChanged += (_, _) => { if (!_loading && _upmixMove.SelectedIndex >= 0) { _m.UpmixLfeMove = _upmixMove.SelectedIndex == 1; LoadUpmixMode(); } };
        _upmixHighcut.SelectionChanged += (_, _) => { if (!_loading && _upmixHighcut.SelectedIndex >= 0) { _m.UpmixRearHighcutHz = Highcuts[_upmixHighcut.SelectedIndex]; LoadUpmixMode(); } };
    }

    // ------------------------------------------------------------------ loudness (ISO 226)

    private readonly StackPanel _loud = new() { Spacing = 10 };
    private readonly CheckBox _loudOn = new() { Content = "Loudness compensation (ISO 226)" };
    private readonly CheckBox _loudFollow = new() { Content = "Follow Windows volume" };
    private Slider? _listen;          // "Listening level", or "Level at full volume" while following
    private TextBlock? _listenLabel;
    private readonly CheckBox _loudExtrap = new() { Content = "Extrapolate beyond the standard's 20-90 phon range" };
    private readonly CheckBox _loudKeep = new() { Content = "Keep level (limit peaks instead of lowering the volume)" };
    private readonly ComboBox _loudTreble = new() { Header = "Above 12.5 kHz", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly CheckBox _vocalOn = new() { Content = "Vocal enhancement" };
    private readonly CheckBox _vocalDuck = new() { Content = "Turn other sounds down while someone speaks or sings" };
    private readonly TextBlock _vocalNow = new() { TextWrapping = TextWrapping.Wrap, MinHeight = 20 };   // what it is doing right now
    private readonly CheckBox _vinylOn = new() { Content = "Vinyl feel" };
    private readonly List<(Slider Slider, TextBlock Label, Func<double> Get, Func<double, string> Format)> _loudSliders = new();
    private LoudnessCurve? _curve;   // redrawn directly after every loudness change

    private void AddLoudSlider(string title, double min, double max, double step, Func<double> get, Action<double> set,
                               Func<double, string> format)
    {
        var slider = new Slider { Header = title, Minimum = min, Maximum = max, StepFrequency = step, IsThumbToolTipEnabled = false };
        var label = new TextBlock { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
        var row = new Grid { ColumnSpacing = 8 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.Children.Add(slider);
        Grid.SetColumn(label, 1);
        row.Children.Add(label);
        _loud.Children.Add(row);
        _loudSliders.Add((slider, label, get, format));
        slider.ValueChanged += (_, e) =>
        {
            if (!_loading) set(e.NewValue);   // first: the listening label shows a level worked out by the model
            label.Text = format(e.NewValue);
            if (!_loading) _curve?.Update();
        };
    }

    private void BuildTone(StackPanel panel)
    {
        // vocal enhancement (1.9.0): before the upmix and the loudness filter
        panel.Children.Add(Section("Vocals"));
        var voc = new StackPanel { Spacing = 10 };
        AddLoudSlider("Amount", 0, 200, 5, () => _m.VocalAmountPct, v => _m.VocalAmountPct = v, v => v == 0 ? "off" : $"{v:0} %");
        var vocRow = _loud.Children[^1];   // AddLoudSlider adds to _loud: move it here
        _loud.Children.RemoveAt(_loud.Children.Count - 1);
        voc.Children.Add(_vocalOn);
        voc.Children.Add(vocRow);
        voc.Children.Add(_vocalDuck);
        voc.Children.Add(_vocalNow);
        _vocalOn.Click += (_, _) => { if (!_loading) _m.Vocal = _vocalOn.IsChecked == true; };
        _vocalDuck.Click += (_, _) => { if (!_loading) _m.VocalDuck = _vocalDuck.IsChecked == true; };
        ToolTipService.SetToolTip(_vocalDuck, "Off: voices are only lifted, and the music and effects around them stay as they are.");
        voc.Children.Add(Note(
            "Brings voices forward: lifts them, and (if ticked) turns the rest down in the same range while someone speaks or sings. 0% does nothing. " +
            "It looks for the voice in the centre channel, where films put the dialogue, and in the middle between the front speakers, where most " +
            "music has the singer; a snare or a solo there comes up too. While it's on, Dolby Digital and DTS tracks are decoded and re-encoded instead of " +
            "passing through untouched. If loud passages sound squeezed, lower Pre-gain under Loudness."));
        panel.Children.Add(voc);

        panel.Children.Add(Section("Loudness"));
        _loud.Children.Add(_loudOn);
        _loud.Children.Add(_loudFollow);
        ToolTipService.SetToolTip(_loudFollow, "Links loudness to the Windows volume slider of the output: set the level you hear at 100% below, and turning Windows " +
            "down then adds more correction. Dolby Digital, DTS and multichannel PCM made by the player, which Windows can't turn down, are turned down to match.");
        AddLoudSlider("Listening level", 10, 120, 1, () => _m.LoudListenDb, v => _m.LoudListenDb = v, ListenText);
        (_listen, _listenLabel) = (_loudSliders[^1].Slider, _loudSliders[^1].Label);
        _loudFollow.Click += (_, _) => { if (!_loading) { _m.LoudFollowVolume = _loudFollow.IsChecked == true; ShowFollow(); } };
        _m.VolumeChanged += ShowFollow;
        // while the dialog is open: what the vocal effect is doing, and upmix locked while a 5.1 track plays
        var now = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(250) };
        now.Tick += (_, _) => ShowNow();
        HostShown += () => now.Start();
        HostHidden += () => now.Stop();
        HostHidden += () => _m.VolumeChanged -= ShowFollow;
        AddLoudSlider("Reference level", 10, 120, 1, () => _m.LoudRefDb, v => _m.LoudRefDb = v, v => $"{v:0} dB SPL");
        AddLoudSlider("Strength", 0, 100, 5, () => _m.LoudStrengthPct, v => _m.LoudStrengthPct = v, v => $"{v:0} %");
        AddLoudSlider("Max boost / cut", 3, 30, 1, () => _m.LoudLimitDb, v => _m.LoudLimitDb = v, v => $"{v:0} dB");
        // pre-gain (headroom): before everything decoded (the upmix, loudness, Vinyl, the encoder); works with loudness off too
        AddLoudSlider("Pre-gain (headroom, before everything)", -12, 0, 1, () => _m.PreGainDb, v => _m.PreGainDb = v, v => v == 0 ? "0 dB (off)" : $"{v:0} dB");
        _loud.Children.Add(_loudExtrap);
        _loud.Children.Add(_loudKeep);
        foreach (var t in new[] { "Fade the boost to flat (ISO 226 has no data there)", "Hold the 12.5 kHz boost up to 20 kHz",
                                  "Continue the slope, up to the bass boost" })
            _loudTreble.Items.Add(t);
        ToolTipService.SetToolTip(_loudTreble, "ISO 226 has no data above 12.5 kHz: fade the treble boost to flat, hold it, or carry on its slope (never past the bass boost).");
        _loudTreble.SelectionChanged += (_, _) => { if (!_loading && _loudTreble.SelectedIndex >= 0) { _m.LoudTrebleMode = _loudTreble.SelectedIndex; _curve?.Update(); } };
        _loud.Children.Add(_loudTreble);
        _curve = new LoudnessCurve(_m);   // what the filter does with these settings
        _loud.Children.Add(_curve);
        _loudOn.Click += (_, _) => { if (!_loading) { _m.LoudEnabled = _loudOn.IsChecked == true; _curve?.Update(); } };
        _loudExtrap.Click += (_, _) => { if (!_loading) { _m.LoudExtrapolate = _loudExtrap.IsChecked == true; _curve?.Update(); } };
        _loudKeep.Click += (_, _) => { if (!_loading) { _m.LoudKeepLevel = _loudKeep.IsChecked == true; _curve?.Update(); } };
        _loud.Children.Add(Note(
            "Quiet sound loses bass first, and treble to a lesser extent, to the ear (the ISO 226 equal-loudness " +
            "contours). Set the listening level to roughly how loud it is at your ears and the reference level to the " +
            "level the material was balanced at (about 83 dB for cinema; lower for much music); the filter puts back what " +
            "the ear is missing. Listening = reference does nothing. Works on everything the player decodes: stereo, " +
            "upmixed stereo and native 5.1/7.1, whatever the output. Tracks passed through untouched as Dolby Digital or " +
            "DTS can't be changed; turn pass-through off above to apply it to them too. Changes apply while playing."));
        _loud.Children.Add(Note(
            "Follow Windows volume: set Level at full volume to how loud it is with the Windows slider at 100% and your amplifier " +
            "at its usual setting (its own volume can't be seen). The slider then also works for Dolby Digital, DTS and " +
            "multichannel PCM, up to half a second late, even with loudness off. Passed-through tracks ignore it and play at full level."));
        panel.Children.Add(_loud);

        // Vinyl feel (1.6.0): the same stage as the ISO 226 Loudness program, before the loudness filter
        panel.Children.Add(Section("Vinyl Feel"));
        var vin = new StackPanel { Spacing = 10 };
        var into = _loud;   // AddLoudSlider adds to _loud: build the vinyl rows there, then move them
        int first = _loud.Children.Count;
        AddLoudSlider("Vinyl amount", 0, 300, 5, () => _m.VinylAmountPct, v => _m.VinylAmountPct = v, v => $"{v:0} %");
        AddLoudSlider("Mono bass below", 0, 300, 10, () => _m.VinylMonoHz, v => _m.VinylMonoHz = v, v => v < 40 ? "off" : $"{v:0} Hz");
        AddLoudSlider("Warmth", 0, 300, 5, () => _m.VinylWarmthPct, v => _m.VinylWarmthPct = v, v => $"{v:0} %");
        AddLoudSlider("Surface noise", 0, 100, 5, () => _m.VinylNoisePct, v => _m.VinylNoisePct = v, v => v == 0 ? "off" : $"{v:0} %");
        AddLoudSlider("Wow & flutter", 0, 100, 5, () => _m.VinylWowPct, v => _m.VinylWowPct = v, v => v == 0 ? "off" : $"{v:0} %");
        var rows = new List<UIElement>();
        while (into.Children.Count > first) { rows.Add(into.Children[first]); into.Children.RemoveAt(first); }
        vin.Children.Add(_vinylOn);
        foreach (var r in rows) vin.Children.Add(r);
        _vinylOn.Click += (_, _) => { if (!_loading) { _m.Vinyl = _vinylOn.IsChecked == true; _curve?.Update(); } };
        vin.Children.Add(Note(
            "Sounds like a record on a turntable: warmth around 200 Hz, softer mids and top and narrower stereo (100% is " +
            "subtle; the top-end cut and mid dip reach full depth only at 300%), bass made mono below the set frequency, " +
            "phono-stage harmonics, surface noise only while something plays, and a slow pitch wobble (about 2 ms of delay " +
            "while on). Every channel but the subwoofer, before the loudness filter. Its tone shows on the Loudness graph as a dashed line."));
        panel.Children.Add(vin);
    }

    private string ListenText(double v) => _m.LoudFollowVolume ? $"{v:0} (now {_m.LoudListenNowDb})" : $"{v:0} dB SPL";

    /// The listening slider's title and value, and the graph, for the followed volume.
    private void ShowFollow()
    {
        if (_listen == null || _listenLabel == null) return;
        _listen.Header = _m.LoudFollowVolume ? "Level at full volume" : "Listening level";
        _listenLabel.Text = ListenText(_listen.Value);
        _curve?.Update();
    }

    private bool _wasBlocked;

    private void ShowNow()
    {
        string text = !_m.Vocal ? "" : _m.VocalAmountPct == 0 ? "Now: off (0 %)" : _m.VocalState switch
        {
            1 => "Now: lifting a voice in the centre channel",
            2 => "Now: lifting a voice in the middle of the front speakers",
            0 => "Now: on, no voice at this moment",
            _ => "Now: waiting for something to play",
        };
        if (_vocalNow.Text != text) _vocalNow.Text = text;
        if (_m.UpmixBlocked != _wasBlocked) LoadUpmixMode();
    }

    private void LoadLoudness()
    {
        bool wasLoading = _loading;
        _loading = true;
        _loudOn.IsChecked = _m.LoudEnabled;
        _loudFollow.IsChecked = _m.LoudFollowVolume;
        _loudExtrap.IsChecked = _m.LoudExtrapolate;
        _loudKeep.IsChecked = _m.LoudKeepLevel;
        _loudTreble.SelectedIndex = _m.LoudTrebleMode;
        _vinylOn.IsChecked = _m.Vinyl;
        _vocalOn.IsChecked = _m.Vocal;
        _vocalDuck.IsChecked = _m.VocalDuck;
        foreach (var (slider, label, get, format) in _loudSliders)
        {
            slider.Value = get();
            label.Text = format(slider.Value);
        }
        _loading = wasLoading;
        ShowFollow();   // (redraws the graph)
        ShowNow();
    }

    private void AddSlider(string title, double min, double max, double step, Func<double> get, Action<double> set,
                           Func<double, string> format, StackPanel? into = null)
    {
        var slider = new Slider { Header = title, Minimum = min, Maximum = max, StepFrequency = step, IsThumbToolTipEnabled = false };
        var label = new TextBlock { VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 8), Width = 84, TextAlignment = TextAlignment.Right };
        var row = new Grid { ColumnSpacing = 8 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.Children.Add(slider);
        Grid.SetColumn(label, 1);
        row.Children.Add(label);
        (into ?? _upmixControls).Children.Add(row);
        _upmixSliders.Add((slider, label, get, format));
        slider.ValueChanged += (_, e) =>
        {
            label.Text = format(e.NewValue);
            if (_loading) return;
            set(e.NewValue);
            LoadUpmixMode();   // moving a slider turns a preset into Custom
        };
    }

    private void ShowMono()
    {
        _monoAmount.IsEnabled = _m.MonoMode != 0;
        _monoSize.IsEnabled = _m.MonoMode != 0;
    }

    private void LoadUpmix()
    {
        LoadUpmixMode();
        bool wasLoading = _loading;
        _loading = true;
        _upmixVideo.IsChecked = _m.UpmixIncludeVideo;
        _monoMode.SelectedIndex = _m.MonoMode;
        _monoSize.SelectedIndex = _m.MonoSmall ? 1 : 0;
        _monoAmount.Value = _m.MonoAmountPct;
        _monoAmountLabel.Text = _m.MonoAmountPct < 1 ? "Off" : $"{_m.MonoAmountPct:0} %";
        ShowMono();
        foreach (var (slider, label, get, format) in _upmixSliders)
        {
            slider.Value = get();
            label.Text = format(slider.Value);
        }
        _upmixXover.SelectedIndex = Math.Max(0, Array.IndexOf(Crossovers, _m.UpmixCrossoverHz));
        _upmixMove.SelectedIndex = _m.UpmixLfeMove ? 1 : 0;
        _upmixHighcut.SelectedIndex = Math.Max(0, Array.IndexOf(Highcuts, _m.UpmixRearHighcutHz));
        _loading = wasLoading;
    }

    /// The mode box and what depends on it (a slider change can turn a preset into Custom).
    private void LoadUpmixMode()
    {
        bool wasLoading = _loading;
        _loading = true;
        // a 5.1 / 7.1 track isn't upmixed: show Off, and keep the saved choice for the next stereo track
        bool blocked = _wasBlocked = _m.UpmixBlocked, on = _m.UpmixMode != UpmixMode.Off;
        _upmixMode.SelectedIndex = blocked ? 0 : (int)_m.UpmixMode;
        _upmixMode.IsEnabled = !blocked;
        _upmixBlurb.Text = blocked ? "This track already has surround sound, so there is nothing to upmix." +
                (on ? $" {PlayerModel.UpmixModeTitles[(int)_m.UpmixMode]} comes back with the next stereo track." : "")
            : PlayerModel.UpmixModeBlurbs[(int)_m.UpmixMode] + (_m.UpmixAvailable ? ""
            : " Needs a surround output above (Dolby Digital, DTS or Multichannel PCM).");
        _upmixControls.Visibility = on && !blocked ? Visibility.Visible : Visibility.Collapsed;
        _upmixControls.IsHitTestVisible = _m.UpmixAvailable;
        _upmixControls.Opacity = _m.UpmixAvailable ? 1 : 0.5;
        // with upmix on, stereo is always encoded as 5.1, so "Also encode stereo sources" is moot
        _stereo.IsEnabled = !on;
        _loading = wasLoading;
    }

    private static TextBlock Section(string text) =>
        new() { Text = text, Style = (Style)Application.Current.Resources["BodyStrongTextBlockStyle"], Margin = new Thickness(0, 8, 0, 0) };

    private static TextBlock Note(string text) =>
        new()
        {
            Text = text, TextWrapping = TextWrapping.Wrap, FontSize = 12,
            Foreground = (Brush)Application.Current.Resources["TextFillColorSecondaryBrush"],
        };
}
