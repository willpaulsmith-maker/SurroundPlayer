// P/Invoke bindings for playercore.dll (Sources/PlayerCore/include/playercore.h).
// Struct layouts must match the C header exactly.
using System;
using System.Runtime.InteropServices;
using System.Text;

namespace SurroundPlayer;

internal static unsafe class Native
{
    private const string Dll = "playercore.dll";

    public const int PC_MODE_PCM = 0, PC_MODE_TRANSCODE = 1, PC_MODE_PASSTHROUGH = 2;
    public const int PC_CODEC_AC3 = 0, PC_CODEC_DTS = 1;
    public const int PC_EVENT_EOF = 1, PC_EVENT_ERROR = 2, PC_EVENT_NEXT = 3;
    public const int PC_FRAME_D3D11 = 1, PC_FRAME_BGRA = 2;

    [StructLayout(LayoutKind.Sequential)]
    public struct PCConfig
    {
        public IntPtr device_uid;       // UTF-8, NULL = default (the engine copies it)
        public int bitstream_enabled;
        public int bitstream_codec;
        public int ac3_bitrate_kbps;
        public int dts_bitrate_kbps;
        public int stereo_bitstream;
        public int passthrough;
        public int audio_track;
        public double start_position;
        public double av_offset;
        public IntPtr dump_path;
        public int multichannel_pcm;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct PCInfo
    {
        public fixed byte title[256];
        public fixed byte artist[256];
        public fixed byte album[256];
        public fixed byte source_audio[256];
        public fixed byte output[512];
        public fixed byte video[256];
        public double duration;
        public int has_video;
        public int mode;
        public fixed byte bitstream_codec[32];
        public int video_width, video_height;
        public int source_rate, source_bits, source_bitrate;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct PCDevice
    {
        public fixed byte uid[256];
        public fixed byte name[256];
        public int output_channels;
        public int is_hdmi;
        public int is_digital;
        public int has_compressed_formats;
        public int is_default;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct PCFrameInfo
    {
        public int kind;
        public int width, height;
        public int sar_num, sar_den;
        public int color_space, color_primaries, color_trc, color_range;
        public IntPtr texture;
        public int array_index;
        public int dxgi_format;
        public int shader_resource;
        public IntPtr bgra;
        public int stride;
        public int interlaced;         // 1: interlaced picture (the renderer blends the fields)
    }

    // DVD and Blu-ray (pc_disc.c)
    public const int PC_DISC_DVD = 1, PC_DISC_BLURAY = 2;
    public const int PC_DISC_CSS = 1, PC_DISC_AACS = 2, PC_DISC_BDPLUS = 3;

    [StructLayout(LayoutKind.Sequential)]
    public struct PCDiscInfo { public int type, protection, titles, main_title; }

    [StructLayout(LayoutKind.Sequential)]
    public struct PCDiscTitle
    {
        public double duration;
        public int chapters, angles, number, audio_tracks, subtitle_tracks;
    }

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int pc_disc_probe([MarshalAs(UnmanagedType.LPUTF8Str)] string root, out PCDiscInfo info);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int pc_disc_title([MarshalAs(UnmanagedType.LPUTF8Str)] string root, int index, out PCDiscTitle title);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void VideoCallback(IntPtr ctx, IntPtr frame, double pts);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void EventCallback(IntPtr ctx, int ev, IntPtr message);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void DeviceChangeCallback(IntPtr ctx);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern IntPtr pc_player_create();
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_destroy(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern void pc_player_set_callbacks(IntPtr p, VideoCallback? vcb, EventCallback? ecb, IntPtr ctx);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int pc_player_open(IntPtr p, [MarshalAs(UnmanagedType.LPUTF8Str)] string path, ref PCConfig cfg,
                                            int paused, byte* err, int errlen);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_close(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_paused(IntPtr p, int paused);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_seek(IntPtr p, double seconds);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern double pc_player_position(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_av_offset(IntPtr p, double seconds);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_get_info(IntPtr p, out PCInfo info);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_audio_track_count(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_audio_track_name(IntPtr p, int index, byte* buf, int len);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_current_audio_track(IntPtr p);

    /// playercore.h PCHeadphones (1.12.0)
    [StructLayout(LayoutKind.Sequential)]
    public struct PCHeadphones
    {
        public int enabled, model, room, room_pct;
        public float bass_db;
        public int brir_eq, bypass;
        public int speakers, spk_span, spk_pct;   // 1.13.0
    }

    // stereo upmix (mirrors PCUpmix in playercore.h)
    [StructLayout(LayoutKind.Sequential)]
    public struct PCUpmix
    {
        public int enabled, include_video;
        public float surround_db, center, width, lfe_db;
        public int crossover_hz, lfe_move;
        public float bass_db /* unused since 1.5.0 */, rear_delay_ms;
        public int rear_highcut_hz;
        public float treble_db; // unused since 1.5.0
    }
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_upmix(IntPtr p, ref PCUpmix u);

    // ISO 226 loudness compensation (mirrors PCLoudness in playercore.h)
    [StructLayout(LayoutKind.Sequential)]
    public struct PCLoudness
    {
        public int enabled, listen_db, ref_db, strength_pct, limit_db, extrapolate, keep_level;
        // appended 2026-12-14 (1.6.0, from the ISO 226 Loudness APO)
        public int treble_mode;          // above 12.5 kHz: 0 fade, 1 hold, 2 continue the slope
        public int follow_volume;        // 1: listen_db is the level at full volume, volume_db is added to it
        public float volume_db;          // the Windows volume of the output (0 = full)
        public int vinyl, vinyl_amount_pct, vinyl_mono_hz, vinyl_warmth_pct, vinyl_noise_pct, vinyl_wow_pct;
    }
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_loudness(IntPtr p, ref PCLoudness l);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_pregain(IntPtr p, float db);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_vocal(IntPtr p, float percent);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_vocal_duck(IntPtr p, int on);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_mono(IntPtr p, int mode, int amountPct, int hall);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_mono_state(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_headphones(IntPtr p, ref PCHeadphones h);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_headphones_state(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    private static extern int pc_player_load_brir(IntPtr p, byte[]? path, byte[] err, int errlen);
    /// Loads a BRIR set (null or "" clears it). Null on success, else the reason.
    public static string? LoadBrir(IntPtr p, string? path)
    {
        var err = new byte[256];
        byte[]? utf8 = string.IsNullOrEmpty(path) ? null : System.Text.Encoding.UTF8.GetBytes(path + "\0");
        if (pc_player_load_brir(p, utf8, err, err.Length) == 0) return null;
        int n = Array.IndexOf(err, (byte)0);
        return System.Text.Encoding.UTF8.GetString(err, 0, n < 0 ? err.Length : n);
    }
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_volume(IntPtr p, float db, int pcmHw);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern int pc_win_device_volume([MarshalAs(UnmanagedType.LPUTF8Str)] string uid, out float db, out int muted, out int hardware);
    /// An output's Windows volume ("" = the default output), or null if it can't be read.
    public static WinVolume? DeviceVolume(string uid) =>
        pc_win_device_volume(uid, out var db, out var muted, out var hw) == 0 ? new WinVolume(db, muted != 0, hw != 0) : null;
    /// Db: 0 = full. Muted: muted, or the slider at 0. Hardware: the device applies it itself, to exclusive PCM too.
    public readonly record struct WinVolume(float Db, bool Muted, bool Hardware);
    /// The loudness filter's response for these settings (pc_loudness.h), for the curve in Settings.
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int pc_loudness_curve(ref PCLoudness l, int rate, int n, [Out] double[] freqHz, [Out] double[] gainDb);
    /// The Vinyl feel's tone for these settings, drawn beside the loudness curve.
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    public static extern int pc_vinyl_curve(ref PCLoudness l, int rate, int n, [Out] double[] freqHz, [Out] double[] gainDb);

    // gapless playback
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_next(IntPtr p,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? path);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_next_pending(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_upmix_active(IntPtr p);

    // subtitles
    public const int PC_SUB_NONE = 0, PC_SUB_TEXT = 1, PC_SUB_BITMAP = 2;
    [StructLayout(LayoutKind.Sequential)]
    public struct PCSubtitleState
    {
        public int serial, kind, text_len;
        public int x, y, w, h;
        public int ref_w, ref_h;
    }
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_source_channels(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_vocal_state(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_chapter_count(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_chapter(IntPtr p, int index, out double start, byte* title, int len);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_subtitle_track_count(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_subtitle_track_name(IntPtr p, int index, byte* buf, int len);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_subtitle_track_language(IntPtr p, int index, byte* buf, int len);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_current_subtitle_track(IntPtr p);
    public const int PC_SUBFLAG_DEFAULT = 1, PC_SUBFLAG_FORCED = 2, PC_SUBFLAG_EXTERNAL = 4;
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_subtitle_track_flags(IntPtr p, int index);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_subtitle_track(IntPtr p, int index);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_add_subtitle_file(IntPtr p,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string path, [MarshalAs(UnmanagedType.LPUTF8Str)] string? name);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_subtitle_state(IntPtr p, out PCSubtitleState st);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_subtitle_text(IntPtr p, byte* buf, int len);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_subtitle_bitmap(IntPtr p, byte* bgra, int len);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern IntPtr pc_player_cover_art(IntPtr p, out int size);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_list_output_devices([Out] PCDevice[] devs, int max);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_set_device_change_callback(DeviceChangeCallback? cb, IntPtr ctx);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_output_lost(IntPtr p);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_player_set_vis_enabled(IntPtr p, int enabled);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_player_vis_samples(IntPtr p, float* lr, int frames);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_set_d3d11_device(IntPtr device);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern int pc_frame_info(IntPtr frame, out PCFrameInfo info);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_frame_retain(IntPtr frame);
    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)] public static extern void pc_frame_release(IntPtr frame);

    // Win32 helpers
    [DllImport("winmm.dll")] public static extern uint timeBeginPeriod(uint ms);
    [DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint flags);
    public const uint ES_CONTINUOUS = 0x80000000, ES_SYSTEM_REQUIRED = 0x1, ES_DISPLAY_REQUIRED = 0x2;
    [DllImport("shlwapi.dll", CharSet = CharSet.Unicode)] public static extern int StrCmpLogicalW(string a, string b);
    [DllImport("user32.dll")] public static extern int ShowCursor(bool show);

    public static string Str(byte* p, int max)
    {
        int n = 0;
        while (n < max && p[n] != 0) n++;
        return Encoding.UTF8.GetString(p, n);
    }
}
