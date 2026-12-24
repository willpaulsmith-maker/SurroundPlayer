using System;
using System.Threading.Tasks;

namespace SurroundPlayer;

// Headphones (1.12.0): the "Headphones" Surround output. The engine turns the decoded speaker channels (a film's 5.1,
// or the upmix's 5.1 from stereo) into binaural stereo with the Headphone Virtualiser's engine, for the chosen output
// device (shared mode). The clock allows for its delay, so lip sync needs no change to Audio latency.
public sealed partial class PlayerModel
{
    public bool Headphones => _settings.headphones;
    public int HpModel { get => _settings.hpModel; set => SetHp(() => _settings.hpModel = Math.Clamp(value, 0, 1), _settings.hpModel != value); }
    public int HpRoom { get => _settings.hpRoom; set => SetHp(() => _settings.hpRoom = Math.Clamp(value, 0, 2), _settings.hpRoom != value); }
    public double HpRoomPct { get => _settings.hpRoomPct; set { var v = Math.Clamp((int)Math.Round(value), 0, 100); SetHp(() => _settings.hpRoomPct = v, _settings.hpRoomPct != v); } }
    public double HpBassDb { get => _settings.hpBassDb; set { var v = Math.Clamp(Math.Round(value * 2) / 2, -12, 12); SetHp(() => _settings.hpBassDb = v, _settings.hpBassDb != v); } }
    public bool HpBrirEq { get => _settings.hpBrirEq; set => SetHp(() => _settings.hpBrirEq = value, _settings.hpBrirEq != value); }
    /// Virtual surround on (the default) or off: a plain stereo mix of the same sound, to compare (1.12.1).
    public bool HpVirtual { get => _settings.hpVirtual; set => SetHp(() => _settings.hpVirtual = value, _settings.hpVirtual != value); }
    /// Virtual surround speakers (1.13.0): the same binaural mix on two loudspeakers, with crosstalk cancellation.
    public bool HpSpeakers => _settings.headphones && _settings.hpSpeakers;
    public double SpkSpan { get => _settings.spkSpan; set { var v = Math.Clamp((int)Math.Round(value), 20, 120); SetHp(() => _settings.spkSpan = v, _settings.spkSpan != v); } }
    public double SpkStrength { get => _settings.spkStrength; set { var v = Math.Clamp((int)Math.Round(value), 0, 100); SetHp(() => _settings.spkStrength = v, _settings.spkStrength != v); } }
    public double SpkRoomPct { get => _settings.spkRoomPct; set { var v = Math.Clamp((int)Math.Round(value), 0, 100); SetHp(() => _settings.spkRoomPct = v, _settings.spkRoomPct != v); } }
    /// The speakers' angle from their spacing and the listening distance (both in the same unit).
    public static int SpanFromDistances(double spacing, double distance) =>
        distance <= 0 ? 60 : Math.Clamp((int)Math.Round(2 * Math.Atan(spacing / 2 / distance) * 180 / Math.PI), 20, 120);
    public string HpBrirPath => _settings.hpBrirPath;
    /// What happened to the BRIR file: "" (none chosen), "loaded", or the reason it was refused.
    public string HpBrirStatus { get; private set; } = "";
    /// pc_player_headphones_state: -1 not running, 0 the modelled room, 1 the BRIR set, 2 virtual surround speakers.
    public int HeadphonesState => _isOpen ? Native.pc_player_headphones_state(_player) : -1;
    public event Action? HeadphonesChanged;

    private void SetHp(Action assign, bool changed)
    {
        if (!changed) return;
        assign();
        _settings.Save();
        PushHeadphones();
        HeadphonesChanged?.Invoke();
    }

    private void PushHeadphones()
    {
        bool spk = _settings.hpSpeakers;
        var h = new Native.PCHeadphones
        {
            enabled = _settings.headphones ? 1 : 0,
            model = spk ? 0 : _settings.hpModel,
            room = _settings.hpRoom,
            room_pct = spk ? _settings.spkRoomPct : _settings.hpRoomPct,
            bass_db = spk ? 0 : (float)_settings.hpBassDb,
            brir_eq = _settings.hpBrirEq ? 1 : 0,
            bypass = _settings.hpVirtual ? 0 : 1,
            speakers = spk ? 1 : 0,
            spk_span = _settings.spkSpan,
            spk_pct = _settings.spkStrength,
        };
        Native.pc_player_set_headphones(_player, ref h);
    }

    /// Choose (or with null, clear) the BRIR file, and use it. Loading takes a moment, so it runs off the UI thread.
    public async Task SetBrirFile(string? path)
    {
        string? err = await Task.Run(() => Native.LoadBrir(_player, path));
        if (err == null)
        {
            _settings.hpBrirPath = path ?? "";
            if (!string.IsNullOrEmpty(path)) _settings.hpModel = 1;   // a file just chosen: use it
            HpBrirStatus = string.IsNullOrEmpty(path) ? "" : "loaded";
        }
        else HpBrirStatus = err;
        _settings.Save();
        PushHeadphones();
        HeadphonesChanged?.Invoke();
    }

    /// At start: the settings, and the remembered BRIR file (in the background).
    private void InitHeadphones()
    {
        PushHeadphones();
        var path = _settings.hpBrirPath;
        if (string.IsNullOrEmpty(path)) return;
        Task.Run(() =>
        {
            string? err = System.IO.File.Exists(path) ? Native.LoadBrir(_player, path) : "the file isn't there any more";
            _ui.TryEnqueue(() => { HpBrirStatus = err ?? "loaded"; HeadphonesChanged?.Invoke(); });
        });
    }
}
