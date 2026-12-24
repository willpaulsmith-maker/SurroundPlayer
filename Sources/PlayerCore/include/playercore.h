// PlayerCore: FFmpeg-based media engine with a CoreAudio HAL output that can
// bitstream Dolby Digital (AC3) or DTS as IEC 61937 in exclusive (hog) mode, the
// macOS equivalent of Kodi's WASAPI exclusive passthrough on Windows.
#ifndef PLAYERCORE_H
#define PLAYERCORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Windows: build the engine as playercore.dll with -DPC_BUILD_DLL (exports), consumers
// get imports. Elsewhere it's a plain static library.
#if defined(_WIN32) && defined(PC_BUILD_DLL)
#define PC_API __declspec(dllexport)
#elif defined(_WIN32) && defined(PC_USE_DLL)
#define PC_API __declspec(dllimport)
#else
#define PC_API
#endif

typedef struct PCPlayer PCPlayer;

typedef enum {
    PC_MODE_PCM = 0,             // decoded PCM, shared (mixable) device access
    PC_MODE_TRANSCODE = 1,       // decode -> AC3/DTS encode -> IEC 61937, exclusive
    PC_MODE_PASSTHROUGH = 2,     // source AC3/DTS packets -> IEC 61937, exclusive
} PCOutputMode;

typedef enum {
    PC_CODEC_AC3 = 0,
    PC_CODEC_DTS = 1,
} PCBitstreamCodec;

typedef enum {
    PC_EVENT_EOF = 1,
    PC_EVENT_ERROR = 2,    // reading the file keeps failing (drive / share gone): message says why;
                           // playback stops once the read-ahead runs out (no PC_EVENT_EOF follows)
    PC_EVENT_NEXT = 3,     // gapless: playback has crossed into the file given to pc_player_set_next
} PCEvent;

typedef struct {
    const char *device_uid;     // CoreAudio device UID, NULL/"" = system default output
    int bitstream_enabled;      // compressed (IEC 61937) output allowed on digital devices
    int bitstream_codec;        // PC_CODEC_AC3 or PC_CODEC_DTS: what surround is transcoded to
    int ac3_bitrate_kbps;       // 384 / 448 / 640
    int dts_bitrate_kbps;       // 1509 (full rate) / 754 (half rate)
    int stereo_bitstream;       // also encode stereo sources (keeps the receiver locked)
    int passthrough;            // pass native AC3 (and, in DTS mode, DTS core) tracks through untouched
    int audio_track;            // index into the file's audio tracks, -1 = best
    double start_position;      // seconds
    double av_offset;           // seconds; >0 delays video (compensates receiver decode latency)
    const char *dump_path;      // testing: write output stream to this file instead of a device
    int multichannel_pcm;       // don't transcode: multichannel sources go out as decoded PCM in
                                // their own layout and rate, exclusive and bit-exact (HDMI to an AVR).
                                // Native AC3/DTS still pass through if `passthrough`; stereo stays shared PCM.
} PCConfig;

typedef struct {
    char title[256];
    char artist[256];
    char album[256];
    char source_audio[256];     // e.g. "E-AC3 5.1(side) 48000 Hz"
    char output[512];           // e.g. "Dolby Digital 5.1 640 kb/s, IEC 61937 bitstream -> LG TV (HDMI), exclusive"
    char video[256];
    double duration;
    int has_video;
    int mode;                   // PCOutputMode
    char bitstream_codec[32];   // "Dolby Digital" / "DTS" when bitstreaming
    int video_width, video_height;
    int source_rate;            // Hz of the playing audio track; 0 if none
    int source_bits;            // bits per sample of the source (PCM, lossless, or what a DTS/
                                // MLP header declares); 0 for lossy formats that have none
    int source_bitrate;         // bit/s of the playing audio track (the stream's, or the file
                                // average for audio-only files); 0 if unknown
} PCInfo;

typedef struct {
    char uid[256];
    char name[256];
    int output_channels;
    int is_hdmi;
    int is_digital;             // HDMI / DisplayPort / optical
    int has_compressed_formats; // device advertises an AC3 physical format
    int is_default;
} PCDevice;

// A decoded video frame, ready to display. Its type depends on the platform's video
// back-end: macOS: CVPixelBufferRef; Windows: opaque, read it with pc_frame_info;
// stub back-end: refcounted AVFrame. Only valid for the duration of the callback;
// retain it with the platform's own mechanism (macOS: CVPixelBufferRetain; Windows:
// pc_frame_retain / pc_frame_release) to keep it.
typedef void *PCNativeFrame;

#ifdef _WIN32
typedef enum {
    PC_FRAME_D3D11 = 1,         // GPU: slice `array_index` of `texture` (NV12 / P010)
    PC_FRAME_BGRA = 2,          // CPU: `bgra` rows of `stride` bytes, full-range BT.709
} PCFrameKind;

typedef struct {
    int kind;                   // PCFrameKind
    int width, height;          // visible size (the texture can be larger: decoder alignment)
    int sar_num, sar_den;       // sample aspect ratio (1:1 if unknown)
    int color_space, color_primaries, color_trc, color_range;   // FFmpeg AVColor* values
    void *texture;              // ID3D11Texture2D* (texture array), PC_FRAME_D3D11 only
    int array_index;
    int dxgi_format;            // DXGI_FORMAT of the texture (103 NV12, 104 P010)
    int shader_resource;        // 1: the slice can be bound as an SRV directly; 0: copy it first
    const uint8_t *bgra;        // PC_FRAME_BGRA only
    int stride;
    int interlaced;             // 1: an interlaced picture (DVD, 1080i): the UI blends its fields
} PCFrameInfo;

// The device the UI renders with. Decoded textures live on it, so the UI can sample
// them without copies. Call before pc_player_open (affects players opened later); NULL
// = each player creates its own device. The engine takes a reference.
PC_API void pc_set_d3d11_device(void *id3d11device);
PC_API int pc_frame_info(PCNativeFrame frame, PCFrameInfo *out);
PC_API void pc_frame_retain(PCNativeFrame frame);
PC_API void pc_frame_release(PCNativeFrame frame);
#endif
typedef void (*PCVideoCallback)(void *ctx, PCNativeFrame frame, double pts);
typedef void (*PCEventCallback)(void *ctx, int event, const char *message);

PC_API PCPlayer *pc_player_create(void);
PC_API void pc_player_destroy(PCPlayer *p);
PC_API void pc_player_set_callbacks(PCPlayer *p, PCVideoCallback vcb, PCEventCallback ecb, void *ctx);

// Opens and starts playback (paused if `paused`). Returns 0 on success.
PC_API int pc_player_open(PCPlayer *p, const char *path, const PCConfig *cfg, int paused, char *err, int errlen);
PC_API void pc_player_close(PCPlayer *p);

PC_API void pc_player_set_paused(PCPlayer *p, int paused);
PC_API int pc_player_is_paused(PCPlayer *p);
PC_API void pc_player_seek(PCPlayer *p, double seconds);
PC_API double pc_player_position(PCPlayer *p);
PC_API void pc_player_set_av_offset(PCPlayer *p, double seconds);
PC_API void pc_player_get_info(PCPlayer *p, PCInfo *info);

PC_API int pc_player_audio_track_count(PCPlayer *p);
PC_API void pc_player_audio_track_name(PCPlayer *p, int index, char *buf, int len);
PC_API int pc_player_current_audio_track(PCPlayer *p);

// Chapters of the file being heard (MP4/M4B, MKV...), in time order. `start` is in seconds on the same timeline as
// pc_player_position; the title (UTF-8, under 256 bytes) is "" for an unnamed chapter. 0 on success.
PC_API int pc_player_chapter_count(PCPlayer *p);
PC_API int pc_player_chapter(PCPlayer *p, int index, double *start, char *title, int len);

// Subtitles. Tracks are the file's subtitle streams (text: SubRip, ASS/SSA, WebVTT, mov_text...;
// bitmap: PGS, DVD, DVB), then any files added with pc_player_add_subtitle_file. None is shown
// until one is selected. The selected track is decoded as the file plays, and
// pc_player_subtitle_state says what belongs on screen now, timed like the video
// (clock - av_offset). Poll it (e.g. every 50 ms); when `serial` changes, fetch the content.
enum { PC_SUB_NONE = 0, PC_SUB_TEXT = 1, PC_SUB_BITMAP = 2 };
typedef struct {
    int serial;                 // changes whenever what should be shown changes
    int kind;                   // PC_SUB_*
    int text_len;               // PC_SUB_TEXT: bytes of UTF-8 (lines separated by '\n')
    int x, y, w, h;             // PC_SUB_BITMAP: placement on a ref_w x ref_h canvas
    int ref_w, ref_h;           // (0 = the video's size)
} PCSubtitleState;

PC_API int pc_player_subtitle_track_count(PCPlayer *p);
PC_API void pc_player_subtitle_track_name(PCPlayer *p, int index, char *buf, int len);
// PC_SUBFLAG_*: the file marks the track as default / forced; an added file.
enum { PC_SUBFLAG_DEFAULT = 1, PC_SUBFLAG_FORCED = 2, PC_SUBFLAG_EXTERNAL = 4 };
PC_API int pc_player_subtitle_track_flags(PCPlayer *p, int index);
// ISO 639-2 language tag of a track ("eng"), or "" if unknown.
PC_API void pc_player_subtitle_track_language(PCPlayer *p, int index, char *buf, int len);
PC_API int pc_player_current_subtitle_track(PCPlayer *p);   // -1 = off
// -1 turns subtitles off. Embedded tracks start with the next subtitle the demuxer reads.
PC_API void pc_player_set_subtitle_track(PCPlayer *p, int index);
// Adds a subtitle file (UTF-8 text formats, or any format FFmpeg reads) as a track named
// `name` (NULL: the file name). Returns its track index, or -1. Call after open.
PC_API int pc_player_add_subtitle_file(PCPlayer *p, const char *path, const char *name);
PC_API void pc_player_subtitle_state(PCPlayer *p, PCSubtitleState *st);
// Copy what pc_player_subtitle_state described; both return the serial of what they copied,
// which can differ from the state's if it changed in between (fetch again next poll).
PC_API int pc_player_subtitle_text(PCPlayer *p, char *buf, int len);
PC_API int pc_player_subtitle_bitmap(PCPlayer *p, uint8_t *bgra, int len);   // premultiplied BGRA, w*h*4

// Stereo upmix: mono/stereo sources become 5.1 (FFmpeg's "surround" filter: frequency-domain
// ambience extraction; centred sound to the front/centre, out-of-phase ambience to the rears)
// before they are encoded to Dolby Digital / DTS or sent as multichannel PCM. Only applies when
// the output is surround (bitstream transcode or multichannel PCM). Player-wide setting:
// `enabled` and `include_video` take effect at the next pc_player_open (reopen to apply);
// everything else is applied live (the bass crossover rebuilds the filter: a ~40 ms dropout).
typedef struct {
    int enabled;
    int include_video;      // also files with a video track (else music only)
    float surround_db;      // rear level, -40..+6 dB; -40 = rears silent
    float center;           // 0..1 dialogue/centre focus: 0 phantom centre (no centre speaker),
                            // 0.5 balanced, 1 centred sound locked to the centre speaker
    float width;            // 0..1 front stage width, 0.5 = as recorded
    float lfe_db;           // subwoofer (LFE) level, -40..+6 dB; -40 = no LFE
    int crossover_hz;       // 40..250: bass below this goes to the LFE channel
    int lfe_move;           // 0: copy bass to LFE (mains keep it), 1: move it (small speakers)
    float bass_db;          // unused since 1.5.0 (kept so the struct layout stays; forced to 0)
    float rear_delay_ms;    // 0..30: rears slightly late keeps sounds anchored at the front
    int rear_highcut_hz;    // 0 = off, else 2000..20000: rolls treble off the rears
    float treble_db;        // unused since 1.5.0 (kept so the struct layout stays; forced to 0)
} PCUpmix;

PC_API void pc_player_set_upmix(PCPlayer *p, const PCUpmix *u);

// ISO 226 loudness compensation (replaces the old bass/treble tone controls). Quiet sound loses
// bass, and treble to a lesser extent, to the ear; given roughly how loud you listen and the
// level the material was balanced at, the filter puts back what the ear is missing. Runs on every
// decoded path (upmix, native multichannel, stereo; PCM and AC3/DTS), just before the output;
// pass-through is untouched. Live and ramped; off, or listen = ref, is a bit-exact bypass.
typedef struct {
    int enabled;        // 0 = off (bit-exact bypass)
    int listen_db;      // 10..120 dB SPL: how loud it is at your ears
    int ref_db;         // 10..120 dB SPL: the level at which no correction is needed (83 = cinema)
    int strength_pct;   // 0..100: scales the whole correction
    int limit_db;       // 3..30: largest boost or cut at any frequency
    int extrapolate;    // evaluate the formula outside the standard's 20..90 phon range
    int keep_level;     // 1: no headroom cut (peaks go through a limiter), 0: volume lowered by the largest boost
    // 2026-12-14, from the ISO 226 Loudness APO (v19-v25); appended, so older field offsets stay put:
    int treble_mode;      // above 12.5 kHz (no ISO 226 data): 0 fade to flat, 1 hold the 12.5 kHz gain,
                          // 2 continue the 10 -> 12.5 kHz slope, never past the bass boost (the 20 Hz gain)
    int follow_volume;    // 1: listen_db is the level at full volume, and volume_db is added to it
    float volume_db;      // the followed volume in dB (0 = full, negative below); the app reads it
    int vinyl;            // the Vinyl feel stage, before the loudness filters
    int vinyl_amount_pct; // 0..300: tone and narrower stereo (100 = subtle; the top-end cut and the mid dip
                          // reach their full -2.5 / -1 dB only at 300)
    int vinyl_mono_hz;    // bass below this is mono (< 40 = off), up to 300
    int vinyl_warmth_pct; // 0..300: 2nd (and a little 3rd) harmonic, more on loud passages
    int vinyl_noise_pct;  // 0..100: surface noise (hiss, ticks, pops), only while there's sound
    int vinyl_wow_pct;    // 0..100: wow and flutter (adds about 2.4 ms of delay while on)
} PCLoudness;

PC_API void pc_player_set_loudness(PCPlayer *p, const PCLoudness *l);
// Pre-gain (headroom), -12..0 dB: decoded audio turned down before everything (the upmix, loudness, Vinyl, the
// encoder), so their boosts have room and the limiters rarely act. Live, ramped; 0 = bit-exact; passthrough untouched.
PC_API void pc_player_set_pregain(PCPlayer *p, float db);
// Vocal enhancement, 0 (off, bit-exact) to 100 %: lifts voices by up to about 9 dB, in the centre channel when there
// is one, else in what left and right have in common, and turns the rest down by up to 8 dB in the same range. After the pre-gain, before the upmix; passthrough is untouched.
// Live, ramped, no latency; a limiter keeps the peaks under -1 dBFS. (pc_vocal.c)
PC_API void pc_player_set_vocal(PCPlayer *p, float percent);
// Vocal enhancement: also turn the rest down while there is a voice (1, the default), or only lift the voice (0). Live.
PC_API void pc_player_set_vocal_duck(PCPlayer *p, int on);
// What it is doing: -1 not running (off, 0 %, nothing open, or passthrough), 0 no voice found right now, 1 a voice in the
// centre channel, 2 a voice in the middle of front left and right. (As decoded: up to ~0.5 s ahead of what is heard.)
PC_API int pc_player_vocal_state(PCPlayer *p);
// Mono to surround (1.11.0): while the stereo upmix runs, give a mono recording a quiet room (early reflections and a
// short tail, different left and right) that the upmix places in the surround speakers; the direct sound and the bass
// stay as they were. mode 0 off, 1 auto (switched on for mono: one channel, or left and right the same), 2 always;
// amount 0..100 % (the room's level); small_room 0 a room, 1 a small room (1.12.0; was a hall). Live, ramped. (pc_monosur.c)
PC_API void pc_player_set_mono(PCPlayer *p, int mode, int amount_pct, int small_room);
// -1 not running (mode off, nothing open, or not upmixing), 0 not adding (stereo found), 1 adding the room.
PC_API int pc_player_mono_state(PCPlayer *p);

// Headphones (1.12.0): the output becomes binaural stereo for headphones, made from the decoded speaker channels by the
// Headphone Virtualiser's engine (hp/hp_virt.c): a source's own 5.1 / 7.1, or 5.1 from the stereo upmix when it is on,
// or stereo as two speakers in front. Always decoded and shared PCM (no bitstream, no exclusive mode). The clock allows
// for the virtualiser's delay (a BRIR's convolution block, ~21 ms at 48 kHz; none for the modelled room).
typedef struct {
    int enabled;     // 1: headphones. Takes effect at the next open (the app reopens)
    int model;       // 0 the modelled room (head model + reflections + reverb), 1 the BRIR set (pc_player_load_brir)
    int room;        // modelled room: 0 small, 1 medium, 2 large
    int room_pct;    // 0..100: the modelled room's level (0 = head model only)
    float bass_db;   // -12..+12: a low shelf at 100 Hz
    int brir_eq;     // BRIR: equalise so a centred sound comes out flat (off for sets already made for headphones)
    int bypass;      // 1: no virtual surround: a plain stereo mix (centre and surrounds at -3 dB), to compare (1.12.1)
    // Virtual surround speakers (1.13.0): the same binaural mix played on two loudspeakers, with crosstalk cancellation
    // (pc_xtc.h) so each ear hears mainly its own side. Always the modelled room (a BRIR would add a second room). Live.
    int speakers;    // 1: loudspeakers instead of headphones
    int spk_span;    // 20..120: the angle between the two speakers as seen from the seat (60 = an equilateral triangle)
    int spk_pct;     // 0..100: the cancellation's strength (0 = none: the binaural mix as it is)
} PCHeadphones;
// Settings: live (except enabled), any thread.
PC_API void pc_player_set_headphones(PCPlayer *p, const PCHeadphones *h);
// Load a BRIR set (HeSuVi 14-channel WAV, Impulcifer's 16 channels, or a 4-channel stereo pair; any rate). NULL or "" clears
// it. 0 on success; otherwise -1 and the reason in err. Checked and kept for every later open; used when model is 1.
PC_API int pc_player_load_brir(PCPlayer *p, const char *path, char *err, int errlen);
// -1 headphones not running, 0 the modelled room, 1 the BRIR set, 2 virtual surround speakers.
PC_API int pc_player_headphones_state(PCPlayer *p);
// The system volume the app follows (dB, 0 = full, <= -96 = silent). Applied last, and only where the system's own
// volume doesn't act: AC3/DTS made by the player and exclusive PCM (not if pcm_hw: the device's own hardware volume
// does it). Shared PCM and passthrough are never touched. Live, ramped; 0 (the default) = bit-exact. A change is
// heard once the audio already queued has played (under half a second).
PC_API void pc_player_set_volume(PCPlayer *p, float db, int pcm_hw);
#ifdef _WIN32
// A device's Windows volume (uid NULL or "" = the default output): dB (0 = full), muted (or the slider at 0), and
// whether it's a hardware volume, which also acts on exclusive PCM. 0 on success. (endpoint_volume.c)
PC_API int pc_win_device_volume(const char *uid, float *db, int *muted, int *hardware);
#endif
// The loudness filter's response in dB (preamp included) at `n` log-spaced frequencies from 20 Hz to
// 20 kHz, as it would run at `rate` (0 = 48 kHz) with these settings: for the curve in Settings.
// Off, or listen = ref: all 0. Returns n (0 on bad arguments). (pc_loudness.c)
PC_API int pc_loudness_curve(const PCLoudness *l, int rate, int n, double *freq_hz, double *gain_db);
// The vinyl stage's tone in dB at n log-spaced frequencies, 20 Hz - 20 kHz (0 when it's off).
PC_API int pc_vinyl_curve(const PCLoudness *l, int rate, int n, double *freq_hz, double *gain_db);

// Gapless playback. Tell the player which file comes after the open one (NULL: none); call it
// after each open and after each PC_EVENT_NEXT. When the current file ends, the next one's audio
// continues in the same output stream with no gap, provided it would play the same way (audio
// only, no subtitles, same output mode, codec, upmix and multichannel layout; not passthrough);
// otherwise playback ends as usual (PC_EVENT_EOF). The demuxer reads ahead, so the switch is
// prepared up to ~10 s before it is heard; PC_EVENT_NEXT fires when the join is heard, and from
// then pc_player_get_info, pc_player_position (relative to the new file), cover art and the
// audio track list describe the new file. While a switch is prepared but not yet heard,
// pc_player_next_pending returns 1: a seek then applies to the next file, so to seek in the
// current one, reopen it instead.
PC_API void pc_player_set_next(PCPlayer *p, const char *path);
PC_API int pc_player_next_pending(PCPlayer *p);
// 1 while the open file is being upmixed (the output description also says so).
// Channels of the playing audio track (the upmix only applies to 1 and 2); 0 without one.
PC_API int pc_player_source_channels(PCPlayer *p);
PC_API int pc_player_upmix_active(PCPlayer *p);

// Embedded cover art (JPEG/PNG bytes), valid until close. NULL if none.
PC_API const uint8_t *pc_player_cover_art(PCPlayer *p, int *size);

PC_API int pc_list_output_devices(PCDevice *out, int max);

// Device hot-plug. `cb` runs on an OS thread whenever output devices appear, disappear,
// change state or the default changes, and when an open output stream is invalidated
// (e.g. the TV changed input). Don't block or call the engine from it: post to your own
// thread, then re-list devices and check pc_player_output_lost. NULL unregisters.
// Windows (IMMNotificationClient). macOS: not implemented (the app listens to CoreAudio itself).
typedef void (*PCDeviceChangeCallback)(void *ctx);
PC_API void pc_set_device_change_callback(PCDeviceChangeCallback cb, void *ctx);
// 1 when the open audio output was invalidated and must be reopened (same file, same position).
PC_API int pc_player_output_lost(PCPlayer *p);

// Visualiser tap. When enabled, decoded audio is also kept as stereo float @ 48 kHz.
// pc_player_vis_samples copies the `frames` L/R frames that are leaving the speakers
// right now (interleaved, so lr must hold frames*2 floats). Returns frames, or 0.
PC_API void pc_player_set_vis_enabled(PCPlayer *p, int enabled);
PC_API int pc_player_vis_samples(PCPlayer *p, float *lr, int frames);
PC_API void pc_player_debug(PCPlayer *p); // dumps internal state to stderr

// DVD-Video and Blu-ray (pc_disc.c). `root` is a disc's top folder: a drive ("D:\\"), a mounted ISO, a folder holding
// VIDEO_TS or BDMV, or the VIDEO_TS / BDMV folder itself. A title is opened with pc_player_open as
// "pcdisc:<index>:<root>" (index 0-based, as listed here); chapters, audio and subtitle tracks then work as for
// files. No disc menus. Copy-protected discs (CSS, AACS, BD+) are recognised and not played.
typedef enum { PC_DISC_NONE = 0, PC_DISC_DVD = 1, PC_DISC_BLURAY = 2 } PCDiscType;
typedef enum { PC_DISC_UNPROTECTED = 0, PC_DISC_CSS = 1, PC_DISC_AACS = 2, PC_DISC_BDPLUS = 3 } PCDiscProtection;
typedef struct {
    int type;           // PCDiscType
    int protection;     // PCDiscProtection (checked on the main title)
    int titles;         // DVD: every title; Blu-ray: playlists of a minute or more, duplicates dropped
    int main_title;     // index of the longest
} PCDiscInfo;
typedef struct {
    double duration;    // seconds
    int chapters;
    int angles;         // DVD; 1 on Blu-ray (the first angle is played)
    int number;         // DVD title number, or the Blu-ray playlist's number (00800.mpls = 800)
    int audio_tracks, subtitle_tracks;
} PCDiscTitle;
// 0 and *out filled if `root` is a disc, else -1.
PC_API int pc_disc_probe(const char *root, PCDiscInfo *out);
PC_API int pc_disc_title(const char *root, int index, PCDiscTitle *out);

#ifdef __cplusplus
}
#endif
#endif
