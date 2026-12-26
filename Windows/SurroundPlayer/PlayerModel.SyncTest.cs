// AV sync test (1.14.0), like the Fire TV's AV Sync Tuning: a short beep every second plays through the real output path
// (bitstream, upmix, headphones: whatever is set), and SyncTestWindow flashes in time with it on the picture's clock
// (what's heard minus the Audio latency setting), the same clock video frames are shown against. Moving the slider until
// the flash and the beep come together sets Audio latency for films.
using System;
using System.IO;

namespace SurroundPlayer;

public sealed partial class PlayerModel
{
    public const double SyncBeepPeriod = 1.0;   // seconds between beeps
    public const double SyncBeepAt = 0.5;       // where in each second the beep starts
    private const double SyncBeepLen = 0.04;

    private Track? _syncTrack;
    private (Track? Track, double Pos, bool Playing) _syncReturn;
    public bool SyncTestActive => _syncTrack != null;

    /// The time the picture is at now (seconds into the test file), or NaN while the output's clock isn't running.
    public double SyncVisualTime
    {
        get
        {
            if (_syncTrack == null || !_isOpen || Current != _syncTrack) return double.NaN;
            double heard = Native.pc_player_position(_player);
            return double.IsNaN(heard) ? double.NaN : heard - AvOffsetMs / 1000;
        }
    }

    public void StartSyncTest()
    {
        if (_syncTrack != null) return;
        string path = Path.Combine(Path.GetTempPath(), "SurroundPlayer", "av-sync-test.wav");
        try { WriteSyncWav(path); }
        catch (Exception ex) { ErrorMessage = $"AV sync test: {ex.Message}"; return; }
        _syncReturn = (Current, _isOpen ? Position : 0, IsPlaying);
        _syncTrack = new Track(path);
        Play(_syncTrack, 0);
        Raise(nameof(SyncTestActive));
    }

    /// Back to what was playing before, where it was (paused if it was paused).
    public void StopSyncTest()
    {
        if (_syncTrack == null) return;
        _syncTrack = null;
        var (t, pos, playing) = _syncReturn;
        _syncReturn = default;
        if (t != null) Play(t, pos, paused: !playing);
        else Stop();
        Raise(nameof(SyncTestActive));
    }

    /// The test file ended: start it again (TrackFinished calls this first).
    private bool SyncTestLoop()
    {
        if (_syncTrack == null || Current != _syncTrack) return false;
        Play(_syncTrack, 0);
        return true;
    }

    /// 2 minutes of 48 kHz stereo 16-bit silence with a 1 kHz beep (40 ms, -6 dBFS, 2 ms edges) at x.5 s of every second.
    private static void WriteSyncWav(string path)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        const int rate = 48000, seconds = 120, ch = 2;
        int frames = rate * seconds;
        using var w = new BinaryWriter(File.Create(path));
        int data = frames * ch * 2;
        w.Write("RIFF"u8); w.Write(36 + data); w.Write("WAVE"u8);
        w.Write("fmt "u8); w.Write(16); w.Write((short)1); w.Write((short)ch); w.Write(rate); w.Write(rate * ch * 2);
        w.Write((short)(ch * 2)); w.Write((short)16);
        w.Write("data"u8); w.Write(data);
        int beep = (int)(SyncBeepLen * rate), edge = rate / 500, start = (int)(SyncBeepAt * rate), period = (int)(SyncBeepPeriod * rate);
        var buf = new byte[frames * ch * 2];
        for (int f = 0; f < frames; f++)
        {
            int k = (f - start) % period;
            if (f < start || k >= beep) continue;
            double g = k < edge ? 0.5 - 0.5 * Math.Cos(Math.PI * k / edge)
                     : k > beep - edge ? 0.5 - 0.5 * Math.Cos(Math.PI * (beep - k) / edge) : 1.0;
            short v = (short)Math.Round(0.5 * g * Math.Sin(2 * Math.PI * 1000.0 * k / rate) * 32767);
            for (int c = 0; c < ch; c++) { buf[(f * ch + c) * 2] = (byte)v; buf[(f * ch + c) * 2 + 1] = (byte)(v >> 8); }
        }
        w.Write(buf);
    }
}
