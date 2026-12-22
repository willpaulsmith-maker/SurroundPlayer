// Stereo upmix to 5.1 (port of the Mac app's Upmix.swift): presets, the user's settings
// (settings.json "upmix*" keys, same names as the Mac's UserDefaults) and pushing them to the
// engine (pc_upmix.c does the work). Sliders apply live; on/off and "include video" reopen.
// The ISO 226 loudness filter (replaced the bass/treble tone in 1.5.0; the old struct fields stay,
// always 0) is its own engine call below. It applies to everything that's decoded (upmixed, native
// multichannel, stereo), and not to tracks passed through as Dolby Digital / DTS.
using System;

namespace SurroundPlayer;

public sealed partial class PlayerModel
{
    public static readonly string[] UpmixModeTitles = { "Off", "Music", "Movies & TV", "Wide", "Custom" };
    public static readonly string[] UpmixModeBlurbs =
    {
        "Stereo stays stereo.",
        "Gentle room sound in the rears; vocals stay between the front speakers.",
        "Dialogue locked to the centre speaker, ambience behind you.",
        "Bigger, more enveloping sound with stronger rears and a wider front.",
        "Your own settings.",
    };

    private bool _upmixActive;
    /// The open file is being upmixed right now (stereo source, surround output, upmix on).
    public bool UpmixActive { get => _upmixActive; private set => Set(ref _upmixActive, value); }

    /// Upmix only acts when the output is surround (Dolby Digital, DTS or multichannel PCM).
    public bool UpmixAvailable => MultichannelPcm || Ac3Enabled;

    /// The open track has more than two channels: upmix (stereo to 5.1) has nothing to do, so its controls are disabled.
    public bool UpmixBlocked => _isOpen && Native.pc_player_source_channels(_player) > 2;

    public UpmixMode UpmixMode
    {
        get => (UpmixMode)Math.Clamp(_settings.upmixMode, 0, 4);
        set
        {
            if (value == UpmixMode) return;
            bool wasOn = UpmixMode != UpmixMode.Off;
            UpmixProfiles.SetMode(_settings, value);   // presets set the sliders; Custom keeps its own
            UpmixChanged(reopen: wasOn != (value != UpmixMode.Off));
        }
    }

    public bool UpmixIncludeVideo
    {
        get => _settings.upmixVideo;
        set { if (value != _settings.upmixVideo) { _settings.upmixVideo = value; UpmixChanged(reopen: UpmixMode != UpmixMode.Off); } }
    }

    public double UpmixSurroundDb { get => _settings.upmixSurroundDb; set => SetUpmixValue(() => _settings.upmixSurroundDb = value, _settings.upmixSurroundDb != value); }
    public double UpmixCenter { get => _settings.upmixCenter; set => SetUpmixValue(() => _settings.upmixCenter = value, _settings.upmixCenter != value); }
    public double UpmixWidth { get => _settings.upmixWidth; set => SetUpmixValue(() => _settings.upmixWidth = value, _settings.upmixWidth != value); }
    public double UpmixLfeDb { get => _settings.upmixLfeDb; set => SetUpmixValue(() => _settings.upmixLfeDb = value, _settings.upmixLfeDb != value); }
    public int UpmixCrossoverHz { get => _settings.upmixCrossoverHz; set => SetUpmixValue(() => _settings.upmixCrossoverHz = value, _settings.upmixCrossoverHz != value); }
    public bool UpmixLfeMove { get => _settings.upmixLfeMove; set => SetUpmixValue(() => _settings.upmixLfeMove = value, _settings.upmixLfeMove != value); }
    public double UpmixRearDelayMs { get => _settings.upmixRearDelayMs; set => SetUpmixValue(() => _settings.upmixRearDelayMs = value, _settings.upmixRearDelayMs != value); }
    public int UpmixRearHighcutHz { get => _settings.upmixRearHighcutHz; set => SetUpmixValue(() => _settings.upmixRearHighcutHz = value, _settings.upmixRearHighcutHz != value); }

    // ISO 226 loudness: kept out of the presets and applies live, to everything decoded
    public bool LoudEnabled { get => _settings.loudEnabled; set => SetLoud(() => _settings.loudEnabled = value, _settings.loudEnabled != value); }
    public double LoudListenDb { get => _settings.loudListenDb; set => SetLoud(() => _settings.loudListenDb = (int)Math.Round(value), _settings.loudListenDb != (int)Math.Round(value)); }
    public double LoudRefDb { get => _settings.loudRefDb; set => SetLoud(() => _settings.loudRefDb = (int)Math.Round(value), _settings.loudRefDb != (int)Math.Round(value)); }
    public double LoudStrengthPct { get => _settings.loudStrengthPct; set => SetLoud(() => _settings.loudStrengthPct = (int)Math.Round(value), _settings.loudStrengthPct != (int)Math.Round(value)); }
    public double LoudLimitDb { get => _settings.loudLimitDb; set => SetLoud(() => _settings.loudLimitDb = (int)Math.Round(value), _settings.loudLimitDb != (int)Math.Round(value)); }
    public bool LoudExtrapolate { get => _settings.loudExtrapolate; set => SetLoud(() => _settings.loudExtrapolate = value, _settings.loudExtrapolate != value); }
    public bool LoudKeepLevel { get => _settings.loudKeepLevel; set => SetLoud(() => _settings.loudKeepLevel = value, _settings.loudKeepLevel != value); }
    public int LoudTrebleMode { get => _settings.loudTrebleMode; set { var v = Math.Clamp(value, 0, 2); SetLoud(() => _settings.loudTrebleMode = v, _settings.loudTrebleMode != v); } }
    public bool Vinyl { get => _settings.vinylEnabled; set => SetLoud(() => _settings.vinylEnabled = value, _settings.vinylEnabled != value); }
    public double VinylAmountPct { get => _settings.vinylAmountPct; set => SetLoud(() => _settings.vinylAmountPct = (int)Math.Round(value), _settings.vinylAmountPct != (int)Math.Round(value)); }
    public double VinylMonoHz { get => _settings.vinylMonoHz; set => SetLoud(() => _settings.vinylMonoHz = (int)Math.Round(value), _settings.vinylMonoHz != (int)Math.Round(value)); }
    public double VinylWarmthPct { get => _settings.vinylWarmthPct; set => SetLoud(() => _settings.vinylWarmthPct = (int)Math.Round(value), _settings.vinylWarmthPct != (int)Math.Round(value)); }
    public double VinylNoisePct { get => _settings.vinylNoisePct; set => SetLoud(() => _settings.vinylNoisePct = (int)Math.Round(value), _settings.vinylNoisePct != (int)Math.Round(value)); }
    public double VinylWowPct { get => _settings.vinylWowPct; set => SetLoud(() => _settings.vinylWowPct = (int)Math.Round(value), _settings.vinylWowPct != (int)Math.Round(value)); }
    // pre-gain (headroom, 1.6.1): decoded audio turned down before everything; independent of the loudness switch
    public double PreGainDb { get => _settings.preGainDb; set { var v = Math.Clamp((int)Math.Round(value), -12, 0); SetLoud(() => _settings.preGainDb = v, _settings.preGainDb != v); } }

    // vocal enhancement (1.9.0): after the pre-gain, before the upmix; independent of the loudness switch
    // A Dolby Digital / DTS track that passes through can't be changed, so while this is on those are decoded instead.
    public bool Vocal
    {
        get => _settings.vocalEnabled;
        set
        {
            if (_settings.vocalEnabled == value) return;
            SetLoud(() => _settings.vocalEnabled = value, true);
            // only a track that passes through, or would without this, has to be reopened
            bool passes = OutputMode == Native.PC_MODE_PASSTHROUGH
                || (Ac3Passthrough && (SourceAudio.StartsWith("ac3 ", StringComparison.OrdinalIgnoreCase) || SourceAudio.StartsWith("dts", StringComparison.OrdinalIgnoreCase)));
            if (passes && _isOpen && Current != null) Play(Current, Position, !IsPlaying, CurrentAudioTrack);
            Raise(nameof(VocalActive));
        }
    }
    /// pc_player_vocal_state: -1 not running, 0 no voice right now, 1 voice in the centre channel, 2 in the front pair.
    public int VocalState => _isOpen ? Native.pc_player_vocal_state(_player) : -1;
    /// Decoded sound with the effect on: the output badge says so.
    public bool VocalActive => Vocal && _settings.vocalAmountPct > 0 && _isOpen && OutputMode >= 0 && OutputMode != Native.PC_MODE_PASSTHROUGH;
    /// Mono to surround (1.11.0): 0 off, 1 automatic (mono recordings), 2 always. Works on the upmix's input.
    public int MonoMode { get => _settings.monoMode; set { var v = Math.Clamp(value, 0, 2); SetLoud(() => _settings.monoMode = v, _settings.monoMode != v); } }
    public double MonoAmountPct { get => _settings.monoAmountPct; set { var v = Math.Clamp((int)Math.Round(value), 0, 100); SetLoud(() => _settings.monoAmountPct = v, _settings.monoAmountPct != v); } }
    public bool MonoSmall { get => _settings.monoSize == 1; set => SetLoud(() => _settings.monoSize = value ? 1 : 0, (_settings.monoSize == 1) != value); }
    /// pc_player_mono_state: -1 not running, 0 stereo found (nothing added), 1 adding the room.
    public int MonoState => _isOpen ? Native.pc_player_mono_state(_player) : -1;
    /// Turn the rest down while there is a voice (on), or only lift the voice (off).
    public bool VocalDuck { get => _settings.vocalDuck; set => SetLoud(() => _settings.vocalDuck = value, _settings.vocalDuck != value); }
    public double VocalAmountPct { get => _settings.vocalAmountPct; set { var v = Math.Clamp((int)Math.Round(value), 0, 200); SetLoud(() => _settings.vocalAmountPct = v, _settings.vocalAmountPct != v); Raise(nameof(VocalActive)); } }

    // Follow Windows volume (1.7.0): LoudListenDb is the level at full volume and the output's Windows volume moves it.
    // Where Windows' volume doesn't reach (AC3/DTS, exclusive PCM) the engine turns the sound down to match.
    public bool LoudFollowVolume
    {
        get => _settings.loudFollowVolume;
        set
        {
            if (value == _settings.loudFollowVolume) return;
            _settings.loudFollowVolume = value;
            if (value && Native.DeviceVolume(VolumeUid) is { } v) _volume = v;
            SetLoud(() => { }, true);
        }
    }
    /// The level at the ears now: at full volume, less what the Windows volume takes off.
    public int LoudListenNowDb => Math.Max(0, (int)Math.Round(_settings.loudListenDb + _volume.Db));
    /// Raised on the UI thread when the followed volume changes.
    public event Action? VolumeChanged;

    private Native.WinVolume _volume;   // the last one read
    private string VolumeUid => _isOpen ? _openDeviceUid ?? "" : EffectiveDeviceUID;
    private System.Threading.Timer? _volumeTimer;
    private int _volumeBusy;
    private volatile bool _volumeStop;

    /// Read off the UI thread five times a second while the option is on.
    private void StartVolumeWatch()
    {
        _volumeTimer = new System.Threading.Timer(_ =>
        {
            if (_volumeStop || !_settings.loudFollowVolume || System.Threading.Interlocked.Exchange(ref _volumeBusy, 1) == 1) return;
            try
            {
                if (Native.DeviceVolume(VolumeUid) is { } v && v != _volume) _ui.TryEnqueue(() => TakeVolume(v));
            }
            finally { System.Threading.Volatile.Write(ref _volumeBusy, 0); }
        }, null, 300, 200);
    }

    private void StopVolumeWatch() { _volumeStop = true; _volumeTimer?.Dispose(); }

    /// Before a file opens on `uid`: its volume must be known by the first sample, or it would start at full level.
    private void ReadVolumeNow(string uid)
    {
        if (_settings.loudFollowVolume && Native.DeviceVolume(uid) is { } v) TakeVolume(v);
    }

    private void TakeVolume(Native.WinVolume v)
    {
        if (_volumeStop || v == _volume) return;
        _volume = v;
        PushLoudness();
        VolumeChanged?.Invoke();
    }

    private void SetLoud(Action assign, bool changed)
    {
        if (!changed) return;
        assign();
        _settings.Save();
        PushLoudness();
        LoudnessChanged?.Invoke();
    }

    /// Raised on the UI thread after any loudness setting changes (the settings' curve redraws).
    public event Action? LoudnessChanged;

    /// The loudness settings as the engine takes them.
    internal Native.PCLoudness LoudnessEngine => new()
    {
        enabled = _settings.loudEnabled ? 1 : 0,
        listen_db = _settings.loudListenDb,
        ref_db = _settings.loudRefDb,
        strength_pct = _settings.loudStrengthPct,
        limit_db = _settings.loudLimitDb,
        extrapolate = _settings.loudExtrapolate ? 1 : 0,
        keep_level = _settings.loudKeepLevel ? 1 : 0,
        treble_mode = _settings.loudTrebleMode,
        follow_volume = _settings.loudFollowVolume ? 1 : 0,
        volume_db = _volume.Db,
        vinyl = _settings.vinylEnabled ? 1 : 0,
        vinyl_amount_pct = _settings.vinylAmountPct,
        vinyl_mono_hz = _settings.vinylMonoHz,
        vinyl_warmth_pct = _settings.vinylWarmthPct,
        vinyl_noise_pct = _settings.vinylNoisePct,
        vinyl_wow_pct = _settings.vinylWowPct,
    };

    private void PushLoudness()
    {
        var l = LoudnessEngine;
        Native.pc_player_set_loudness(_player, ref l);
        Native.pc_player_set_pregain(_player, Math.Clamp(_settings.preGainDb, -12, 0));
        Native.pc_player_set_vocal(_player, _settings.vocalEnabled ? Math.Clamp(_settings.vocalAmountPct, 0, 200) : 0);
        Native.pc_player_set_vocal_duck(_player, _settings.vocalDuck ? 1 : 0);
        Native.pc_player_set_mono(_player, Math.Clamp(_settings.monoMode, 0, 2), Math.Clamp(_settings.monoAmountPct, 0, 100), _settings.monoSize == 1 ? 1 : 0);
        bool follow = _settings.loudFollowVolume;
        Native.pc_player_set_volume(_player, !follow ? 0 : _volume.Muted ? -96 : _volume.Db, follow && _volume.Hardware ? 1 : 0);
    }

    /// Moving a setting turns a preset into Custom (the Mac does the same).
    private void SetUpmixValue(Action assign, bool changed)
    {
        if (!changed) return;
        assign();
        UpmixProfiles.ValueChanged(_settings);   // a preset becomes Custom; Custom remembers the values
        UpmixChanged(reopen: false);
    }

    private void UpmixChanged(bool reopen)
    {
        _settings.Save();
        PushUpmix();
        Raise(nameof(UpmixMode));
        Raise(nameof(UpmixSettings));
        // on/off changes the output format: reopen the current item at the same position
        // (a multichannel track isn't upmixed, so there it changes nothing and playback goes on undisturbed)
        if (reopen && _isOpen && Current != null && Native.pc_player_source_channels(_player) <= 2) Play(Current, Position, !IsPlaying, CurrentAudioTrack);
    }

    /// Raised for any slider change (the settings dialog refreshes its labels).
    public object? UpmixSettings => null;

    private void PushUpmix()
    {
        var u = new Native.PCUpmix
        {
            enabled = UpmixMode != UpmixMode.Off ? 1 : 0,
            include_video = _settings.upmixVideo ? 1 : 0,
            surround_db = (float)_settings.upmixSurroundDb,
            center = (float)_settings.upmixCenter,
            width = (float)_settings.upmixWidth,
            lfe_db = (float)_settings.upmixLfeDb,
            crossover_hz = _settings.upmixCrossoverHz,
            lfe_move = _settings.upmixLfeMove ? 1 : 0,
            bass_db = 0,
            rear_delay_ms = (float)_settings.upmixRearDelayMs,
            rear_highcut_hz = _settings.upmixRearHighcutHz,
            treble_db = 0,
        };
        Native.pc_player_set_upmix(_player, ref u);
    }

    /// U key: upmix on (the last mode used) or off.
    public void ToggleUpmix()
    {
        if (UpmixBlocked) return;
        if (UpmixMode != UpmixMode.Off)
        {
            _settings.upmixLastMode = (int)UpmixMode;
            UpmixMode = UpmixMode.Off;   // leaving Custom saves its values
        }
        else
        {
            // back on in the last mode (Custom comes back with its saved values)
            var last = (UpmixMode)Math.Clamp(_settings.upmixLastMode, 0, 4);
            UpmixMode = last == UpmixMode.Off ? UpmixMode.Music : last;
        }
    }
}
