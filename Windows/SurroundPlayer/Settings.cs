// Persisted settings, same keys and defaults as the macOS app's UserDefaults
// (domain local.surroundplayer), stored as JSON in %LOCALAPPDATA%\SurroundPlayer\settings.json.
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;

namespace SurroundPlayer;

public sealed class Settings
{
    public string deviceUID { get; set; } = "";
    public string deviceName { get; set; } = "";
    public bool ac3Enabled { get; set; } = true;          // bitstream on/off
    public int bitstreamCodec { get; set; } = 0;          // 0 AC3, 1 DTS
    public int ac3Bitrate { get; set; } = 640;
    public int dtsBitrate { get; set; } = 1509;
    public bool ac3Passthrough { get; set; } = true;
    public bool stereoAsAC3 { get; set; } = false;
    public bool multichannelPcm { get; set; } = false;    // don't transcode: multichannel PCM (HDMI to an AVR)
    public double avOffsetMs { get; set; } = 0;
    public bool visualizerEnabled { get; set; } = false;
    public double artworkScale { get; set; } = 1.0;        // album art size on the stage: 1..4 x 320 px
    public bool chaptersInPlaylist { get; set; } = true;   // list the playing file's chapters under it (1.8.0)
    public List<string> recentFiles { get; set; } = new();   // Open Recent, newest first (max 10)
    // stereo upmix (same keys and defaults as the Mac app's Upmix.swift)
    public int upmixMode { get; set; } = 0;              // 0 off, 1 music, 2 movies & TV, 3 wide, 4 custom
    public int upmixLastMode { get; set; } = 1;          // what U turns back on
    public bool upmixVideo { get; set; } = false;        // also files with a video track
    public int monoMode { get; set; } = 1;               // mono to surround (1.11.0): 0 off, 1 auto, 2 always
    public int monoAmountPct { get; set; } = 50;         // ...the room's level, 0..100
    // headphones (1.12.0): the "Headphones" Surround output, binaural from the speaker channels
    public bool headphones { get; set; } = false;
    public int hpModel { get; set; } = 0;                // 0 modelled room, 1 BRIR file
    public int hpRoom { get; set; } = 1;                 // modelled: 0 small, 1 medium, 2 large
    public int hpRoomPct { get; set; } = 50;             // modelled room level 0..100
    public double hpBassDb { get; set; } = 0;            // -12..12
    public string hpBrirPath { get; set; } = "";
    public bool hpBrirEq { get; set; } = true;           // equalise the BRIR so a centred sound is flat
    public bool hpVirtual { get; set; } = true;          // 1.12.1: off = a plain stereo mix, to compare
    // virtual surround speakers (1.13.0): the "Virtual surround speakers" Surround output (headphones = true as well)
    public bool hpSpeakers { get; set; } = false;
    public int spkSpan { get; set; } = 60;               // degrees between the speakers, seen from the seat (20..120)
    public int spkStrength { get; set; } = 80;           // crosstalk cancellation 0..100
    public int spkRoomPct { get; set; } = 20;            // the modelled room's level (the real room adds its own)
    public int monoSize { get; set; } = 0;               // ...0 a room, 1 a small room (1.12.0; replaced monoHall)
    public double upmixSurroundDb { get; set; } = -3;    // -40 = rears off
    public double upmixCenter { get; set; } = 0.4;       // 0 phantom .. 1 locked to the centre speaker
    public double upmixWidth { get; set; } = 0.55;       // 0.5 = as recorded
    public double upmixLfeDb { get; set; } = -6;         // -40 = no LFE
    public int upmixCrossoverHz { get; set; } = 100;
    public bool upmixLfeMove { get; set; } = false;      // false copy bass to the sub, true move it
    // ISO 226 loudness compensation (replaced the bass/treble tone boost in 1.5.0)
    public bool loudEnabled { get; set; } = false;
    public int loudListenDb { get; set; } = 60;          // 10..120 dB SPL at your ears
    public int loudRefDb { get; set; } = 83;             // 10..120: level at which no correction is needed
    public int loudStrengthPct { get; set; } = 100;
    public int loudLimitDb { get; set; } = 15;           // 3..30
    public bool loudExtrapolate { get; set; } = true;
    public bool loudKeepLevel { get; set; } = true;      // limit peaks instead of lowering the volume
    public int loudTrebleMode { get; set; } = 0;         // above 12.5 kHz: 0 fade to flat, 1 hold, 2 continue the slope (1.6.0)
    public bool loudFollowVolume { get; set; } = false;  // loudListenDb is the level at full Windows volume; the player obeys the slider in every mode it decodes (1.7.0)
    // Vinyl feel (1.6.0, from the ISO 226 Loudness APO): before the loudness filter
    public bool vinylEnabled { get; set; } = false;
    public int vinylAmountPct { get; set; } = 100;       // 0..300
    public int vinylMonoHz { get; set; } = 150;          // < 40 = off
    public int vinylWarmthPct { get; set; } = 30;        // 0..300
    public int vinylNoisePct { get; set; } = 0;          // 0..100
    public int vinylWowPct { get; set; } = 0;            // 0..100
    public int preGainDb { get; set; } = 0;              // -12..0: pre-gain (headroom) before everything (1.6.1)
    public bool vocalEnabled { get; set; } = false;       // vocal enhancement (1.9.0)
    public bool vocalDuck { get; set; } = true;           // ...also turn the rest down under the voice (1.10.5)
    public int vocalAmountPct { get; set; } = 50;        // 0..200 (100 = the strength before 1.10.4)
    public double upmixRearDelayMs { get; set; } = 10;
    public int upmixRearHighcutHz { get; set; } = 7000;  // 0 = off
    public UpmixValues? upmixCustom { get; set; }        // the Custom profile, kept while a preset is chosen
    public string subtitleLanguage { get; set; } = "";       // subtitles: "" follow the file's default track, "off", "*" any, else a 2-letter code (Windows only)
    // Windows only: last window size in DIPs (0 = default 1280x800)
    public double windowWidth { get; set; }
    public double windowHeight { get; set; }

    /// %LOCALAPPDATA%\SurroundPlayer, or SURROUND_DATA_DIR when set (tests use a scratch folder
    /// so they never touch the user's real settings and playlist).
    public static string DataDir =>
        Environment.GetEnvironmentVariable("SURROUND_DATA_DIR") is { Length: > 0 } d ? d
        : System.IO.Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "SurroundPlayer");

    private static string Path => System.IO.Path.Combine(DataDir, "settings.json");

    public static Settings Load()
    {
        try
        {
            if (File.Exists(Path)) return JsonSerializer.Deserialize<Settings>(File.ReadAllText(Path)) ?? new Settings();
        }
        catch { }
        return new Settings();
    }

    public void Save()
    {
        try
        {
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(Path)!);
            File.WriteAllText(Path, JsonSerializer.Serialize(this, new JsonSerializerOptions { WriteIndented = true }));
        }
        catch { }
    }
}
