// Plain-C engine driver (no Swift, no OS media APIs when built with the stub
// back-ends). Built twice on Windows: pcdump.exe (stub back-ends, what regress.sh uses)
// and pctest.exe (real audio back-end).
//   pcdump <media> <out> [--pcm] [--dts] [--stereo] [--mc-pcm] [--track N]
//                                                          write the output stream to a file
//   pcdump devices                                         list output devices
//   pcdump play <media> [--device UID] [--pcm] [--dts] [--stereo] [--mc-pcm] [--track N] [--seconds N] [--debug]
//   --mc-pcm: multichannel sources as untranscoded PCM (dump: f32le in the source's channels/rate)
//   --track N: audio track index (0-based)
//                                                          headless playback to a device
// First thing to get running on a new OS; see scripts/check_portable.sh.
// TESTING RULE: only play SILENT media to real devices (ffmpeg -f lavfi -i anullsrc ...).
#include "playercore.h"
#include "../Sources/PlayerCore/pc_platform.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Atomic int done;
static _Atomic int next_started;   // gapless: PC_EVENT_NEXT seen (printed by the main loop)

static void on_event(void *ctx, int event, const char *msg) {
    (void)ctx;
    if (event == PC_EVENT_EOF) atomic_store(&done, 1);
    if (event == PC_EVENT_NEXT) atomic_fetch_add(&next_started, 1);
    if (event == PC_EVENT_ERROR) { fprintf(stderr, "error: %s\n", msg ? msg : "?"); atomic_store(&done, 1); }
}

static void on_frame(void *ctx, PCNativeFrame frame, double pts) {
    if (getenv("PC_FRAME_DEBUG")) fprintf(stderr, "[frame] %.3f\n", pts);
    (void)frame; (void)pts;
    int n = ++(*(int *)ctx);
#ifdef PCTEST_FRAME_INFO
    // pctest: describe the first frame the presenter hands to the UI
    PCFrameInfo fi;
    if (n == 1 && pc_frame_info(frame, &fi) == 0)
        printf("first frame @ %.3f s: %s %dx%d sar %d:%d, %s, csp %d trc %d range %d\n", pts,
               fi.kind == PC_FRAME_D3D11 ? "D3D11 texture" : "BGRA CPU", fi.width, fi.height, fi.sar_num, fi.sar_den,
               fi.kind == PC_FRAME_D3D11 ? (fi.dxgi_format == 103 ? "NV12" : fi.dxgi_format == 104 ? "P010" : "other format")
                                         : "-",
               fi.color_space, fi.color_trc, fi.color_range);
    if (n == 1 && fi.kind == PC_FRAME_D3D11)
        printf("  slice %d, shader resource %s\n", fi.array_index, fi.shader_resource ? "yes" : "NO (copy needed)");
#else
    (void)n;
#endif
}

static int list_devices(void) {
    PCDevice devs[32];
    int n = pc_list_output_devices(devs, 32);
    for (int i = 0; i < n; i++)
        printf("%s%s\n    uid=%s\n    channels=%d hdmi=%d digital=%d ac3fmt=%d\n", devs[i].is_default ? "* " : "  ",
               devs[i].name, devs[i].uid, devs[i].output_channels, devs[i].is_hdmi, devs[i].is_digital,
               devs[i].has_compressed_formats);
    if (n == 0) printf("no output devices\n");
    return 0;
}

// device hot-plug: the callback runs on an OS thread, so it only raises a flag
static _Atomic int devices_changed;
static void on_devices_changed(void *ctx) { (void)ctx; atomic_store(&devices_changed, 1); }

static double elapsed_s(int64_t since) { return (double)(pc_now_ns() - since) * 1e-9; }

// pcdump watch [--seconds N]: print the device list whenever it changes (plays nothing)
static int watch_devices(double seconds) {
    setvbuf(stdout, NULL, _IONBF, 0);
    pc_set_device_change_callback(on_devices_changed, NULL);
    int64_t start = pc_now_ns();
    printf("[%.1f s] devices:\n", 0.0);
    list_devices();
    while (seconds <= 0 || elapsed_s(start) < seconds) {
        pc_sleep_us(100000);
        if (atomic_exchange(&devices_changed, 0)) {
            pc_sleep_us(300000);                  // let a burst of notifications settle
            atomic_store(&devices_changed, 0);
            printf("[%.1f s] devices changed:\n", elapsed_s(start));
            list_devices();
        }
    }
    pc_set_device_change_callback(NULL, NULL);
    return 0;
}

// --loudness listen=40,ref=83,strength=100,limit=15,extrap=1,keep=1,treble=0..2,follow=1,vol=-10,
//   vinyl=1,vamount=100,vmono=150,vwarmth=30,vnoise=0,vwow=0 (setting any key turns loudness on; on=0 for vinyl alone)
static void parse_loudness(const char *spec, PCLoudness *l) {
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", spec);
    l->enabled = 1;
    for (char *kv = strtok(buf, ","); kv; kv = strtok(NULL, ",")) {
        char *eq = strchr(kv, '=');
        if (!eq) continue;
        *eq = 0;
        int v = (int)atof(eq + 1);
        if (!strcmp(kv, "listen")) l->listen_db = v;
        else if (!strcmp(kv, "ref")) l->ref_db = v;
        else if (!strcmp(kv, "strength")) l->strength_pct = v;
        else if (!strcmp(kv, "limit")) l->limit_db = v;
        else if (!strcmp(kv, "extrap")) l->extrapolate = v;
        else if (!strcmp(kv, "keep")) l->keep_level = v;
        else if (!strcmp(kv, "on")) l->enabled = v;
        else if (!strcmp(kv, "treble")) l->treble_mode = v;          // 0 fade, 1 hold, 2 slope (above 12.5 kHz)
        else if (!strcmp(kv, "follow")) l->follow_volume = v;
        else if (!strcmp(kv, "vol")) l->volume_db = (float)atof(eq + 1);   // the followed volume, dB
        else if (!strcmp(kv, "vinyl")) l->vinyl = v;
        else if (!strcmp(kv, "vamount")) l->vinyl_amount_pct = v;
        else if (!strcmp(kv, "vmono")) l->vinyl_mono_hz = v;
        else if (!strcmp(kv, "vwarmth")) l->vinyl_warmth_pct = v;
        else if (!strcmp(kv, "vnoise")) l->vinyl_noise_pct = v;
        else if (!strcmp(kv, "vwow")) l->vinyl_wow_pct = v;
        else fprintf(stderr, "unknown loudness key %s\n", kv);
    }
}

static void print_chapters(PCPlayer *p) {
    int n = pc_player_chapter_count(p);
    for (int i = 0; i < n; i++) {
        double t = 0;
        char title[256];
        if (pc_player_chapter(p, i, &t, title, sizeof(title)) == 0) printf("chapter %d %.3f [%s]\n", i + 1, t, title);
    }
}

int main(int argc, char **argv) {
    if (argc >= 2 && !strcmp(argv[1], "devices")) return list_devices();
    if (argc >= 2 && !strcmp(argv[1], "watch"))
        return watch_devices(argc >= 4 && !strcmp(argv[2], "--seconds") ? atof(argv[3]) : 0);
    int play = argc >= 2 && !strcmp(argv[1], "play");
    if (argc < 3) {
        fprintf(stderr, "usage: pcdump <media> <out> [--pcm] [--dts] [--stereo] [--mc-pcm] [--track N]\n"
                        "         [--upmix] [--upmix-set k=v,...]  (stereo upmix; keys: surround center width lfe\n"
                        "          xover move delay highcut video, see PCUpmix in playercore.h; --no-upmix keeps the\n"
                        "          values with the upmix off)\n"
                        "         [--loudness listen=N,ref=N,strength=N,limit=N,extrap=0|1,keep=0|1] [--loud-toggle-ms N]\n"
                        "       pcdump devices\n"
                        "       pcdump watch [--seconds N]\n"
                        "       pcdump play <media> [--device UID] [--pcm] [--dts] [--stereo] [--mc-pcm] [--track N] [--seconds N] [--debug]\n"
                        "         [--then <media2>]  (gapless: continue into media2; also for dumps)\n"
                        "         [--sub N] [--sub-file F]  (select a subtitle track / add a file; prints changes)\n"
                    "         [--seek S]  (seek to S seconds right after opening; also for dumps)\n"
                        "         (play reopens at the same position when the output is lost)\n");
        return 1;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    PCConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.bitstream_enabled = 1;
    cfg.bitstream_codec = PC_CODEC_AC3;
    cfg.ac3_bitrate_kbps = 640;
    cfg.dts_bitrate_kbps = 1509;
    cfg.passthrough = 1;
    cfg.audio_track = -1;
    const char *media = argv[play ? 2 : 1];
    if (!play) cfg.dump_path = argv[2];
    double seconds = 0, seek_to = 0;
    float pregain = 0, volume = 0, vocal = 0;
    int volume_hw = 0, vocal_toggle_ms = 0, vocal_on = 1, vocal_duck = 1;
    int mono_mode = 0, mono_amt = 50, mono_hall = 0;
    PCHeadphones hp = { .enabled = 0, .model = 0, .room = 1, .room_pct = 50, .bass_db = 0, .brir_eq = 1, .spk_span = 60, .spk_pct = 80 };
    const char *brir = NULL;
    int64_t next_vocal = 0;
    int vocal_seen = 0;   // bits: pc_player_vocal_state values seen
    int debug = 0, sub_track = -2;
    // stereo upmix: the apps' "Music" preset unless --upmix-set changes it
    PCUpmix up = { .enabled = 0, .include_video = 1, .surround_db = -3, .center = 0.5f, .width = 0.5f, .lfe_db = -6,
                   .crossover_hz = 100, .lfe_move = 0, .bass_db = 0, .rear_delay_ms = 10, .rear_highcut_hz = 7000 };
    const char *sub_file = NULL;
    const char *then_media = NULL;   // gapless: continue into this file
    int no_upmix = 0;                // --no-upmix: the --upmix-set values (tone) with the upmix off
    int loud_toggle_ms = 0;          // test: switch the loudness filter on and off this often
    PCLoudness loud = { .enabled = 0, .listen_db = 60, .ref_db = 83, .strength_pct = 100, .limit_db = 15,
                        .extrapolate = 1, .keep_level = 1 };
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--pcm")) cfg.bitstream_enabled = 0;
        else if (!strcmp(argv[i], "--dts")) cfg.bitstream_codec = PC_CODEC_DTS;
        else if (!strcmp(argv[i], "--stereo")) cfg.stereo_bitstream = 1;
        else if (!strcmp(argv[i], "--mc-pcm")) cfg.multichannel_pcm = 1;
        else if (!strcmp(argv[i], "--track") && i + 1 < argc) cfg.audio_track = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seek") && i + 1 < argc) seek_to = atof(argv[++i]);
        else if (!strcmp(argv[i], "--debug")) debug = 1;
        else if (!strcmp(argv[i], "--device") && i + 1 < argc) cfg.device_uid = argv[++i];
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--sub") && i + 1 < argc) sub_track = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--sub-file") && i + 1 < argc) sub_file = argv[++i];
        else if (!strcmp(argv[i], "--then") && i + 1 < argc) then_media = argv[++i];
        else if (!strcmp(argv[i], "--upmix")) up.enabled = 1;
        else if (!strcmp(argv[i], "--no-upmix")) no_upmix = 1;
        else if (!strcmp(argv[i], "--loud-toggle-ms") && i + 1 < argc) loud_toggle_ms = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--loudness") && i + 1 < argc) parse_loudness(argv[++i], &loud);
        else if (!strcmp(argv[i], "--pregain") && i + 1 < argc) pregain = (float)atof(argv[++i]);   // dB, -12..0
        else if (!strcmp(argv[i], "--vocal") && i + 1 < argc) vocal = (float)atof(argv[++i]);       // %, 0..200
        else if (!strcmp(argv[i], "--vocal-no-duck")) vocal_duck = 0;                                 // only the lift
        else if (!strcmp(argv[i], "--headphones") && i + 1 < argc)   // MODEL[,ROOM[,ROOMPCT[,BASS]]]: 0 modelled, 1 BRIR
            { hp.enabled = 1; sscanf(argv[++i], "%d,%d,%d,%f", &hp.model, &hp.room, &hp.room_pct, &hp.bass_db); }
        else if (!strcmp(argv[i], "--brir") && i + 1 < argc) brir = argv[++i];
        else if (!strcmp(argv[i], "--hp-bypass")) hp.bypass = 1;   // headphones without the virtual surround
        else if (!strcmp(argv[i], "--speakers") && i + 1 < argc)   // SPAN[,PCT[,ROOMPCT]]: virtual surround speakers
            { hp.enabled = 1; hp.speakers = 1; sscanf(argv[++i], "%d,%d,%d", &hp.spk_span, &hp.spk_pct, &hp.room_pct); }
        else if (!strcmp(argv[i], "--mono") && i + 1 < argc)   // MODE[,AMOUNT[,SMALL]]: 0 off, 1 auto, 2 always; % ; 1 = small room
            sscanf(argv[++i], "%d,%d,%d", &mono_mode, &mono_amt, &mono_hall);
        else if (!strcmp(argv[i], "--vocal-toggle-ms") && i + 1 < argc) vocal_toggle_ms = atoi(argv[++i]);   // live: --vocal on and off
        else if (!strcmp(argv[i], "--volume") && i + 1 < argc) volume = (float)atof(argv[++i]);     // dB, 0..-96 (= silent)
        else if (!strcmp(argv[i], "--volume-hw")) volume_hw = 1;
        else if (!strcmp(argv[i], "--upmix-set") && i + 1 < argc) {
            up.enabled = 1;
            char buf[512];
            snprintf(buf, sizeof(buf), "%s", argv[++i]);
            for (char *kv = strtok(buf, ","); kv; kv = strtok(NULL, ",")) {
                char *eq = strchr(kv, '=');
                if (!eq) continue;
                *eq = 0;
                double v = atof(eq + 1);
                if (!strcmp(kv, "surround")) up.surround_db = (float)v;
                else if (!strcmp(kv, "center")) up.center = (float)v;
                else if (!strcmp(kv, "width")) up.width = (float)v;
                else if (!strcmp(kv, "lfe")) up.lfe_db = (float)v;
                else if (!strcmp(kv, "xover")) up.crossover_hz = (int)v;
                else if (!strcmp(kv, "move")) up.lfe_move = (int)v;
                else if (!strcmp(kv, "delay")) up.rear_delay_ms = (float)v;
                else if (!strcmp(kv, "highcut")) up.rear_highcut_hz = (int)v;
                else if (!strcmp(kv, "video")) up.include_video = (int)v;
                else fprintf(stderr, "unknown upmix key %s\n", kv);
            }
        }
    }
    if (no_upmix) up.enabled = 0;
    int frames = 0;
    PCPlayer *p = pc_player_create();
    pc_player_set_callbacks(p, on_frame, on_event, &frames);
    pc_player_set_upmix(p, &up);
    pc_player_set_loudness(p, &loud);
    pc_player_set_pregain(p, pregain);
    pc_player_set_vocal(p, vocal);
    pc_player_set_vocal_duck(p, vocal_duck);
    pc_player_set_mono(p, mono_mode, mono_amt, mono_hall);
    pc_player_set_headphones(p, &hp);
    if (brir) {
        char be[200] = "";
        if (pc_player_load_brir(p, brir, be, sizeof(be)) == 0) printf("brir: loaded %s\n", brir);
        else printf("brir: %s\n", be);
    }
    pc_player_set_volume(p, volume, volume_hw);
    char err[512];
    if (pc_player_open(p, media, &cfg, 0, err, sizeof(err)) != 0) { fprintf(stderr, "open failed: %s\n", err); return 2; }
    if (then_media) pc_player_set_next(p, then_media);
    if (seek_to > 0) pc_player_seek(p, seek_to);
    PCInfo info;
    pc_player_get_info(p, &info);
    printf("source: %s\noutput: %s\n", info.source_audio, info.output);
    int art_size = 0;
    const uint8_t *art = pc_player_cover_art(p, &art_size);
    if (art && art_size > 0)
        printf("cover art: %d bytes (%s)\n", art_size,
               art_size > 3 && art[0] == 0xFF && art[1] == 0xD8 ? "JPEG" :
               art_size > 3 && art[0] == 0x89 && art[1] == 'P' ? "PNG" : "other");
    print_chapters(p);
    int ntracks = pc_player_audio_track_count(p);
    for (int i = 0; ntracks > 1 && i < ntracks; i++) {
        char name[256];
        pc_player_audio_track_name(p, i, name, sizeof(name));
        printf("track %s%s\n", name, i == pc_player_current_audio_track(p) ? "  (playing)" : "");
    }
    if (sub_file) {
        int idx = pc_player_add_subtitle_file(p, sub_file, NULL);
        if (sub_track == -2) sub_track = idx;
    }
    int nsubs = pc_player_subtitle_track_count(p);
    for (int i = 0; i < nsubs; i++) {
        char name[256];
        pc_player_subtitle_track_name(p, i, name, sizeof(name));
        int fl = pc_player_subtitle_track_flags(p, i);
        printf("subtitle track %s%s%s%s\n", name, fl & PC_SUBFLAG_DEFAULT ? " [default]" : "",
               fl & PC_SUBFLAG_FORCED ? " [forced]" : "", fl & PC_SUBFLAG_EXTERNAL ? " [file]" : "");
    }
    if (sub_track >= 0) pc_player_set_subtitle_track(p, sub_track);
    int sub_serial = 0;
    if (play) pc_set_device_change_callback(on_devices_changed, NULL);
    int64_t start = pc_now_ns(), next_report = start + 1000000000LL;
    int is_open = 1;
    double resume_at = 0;
    int loud_off = 0, toggles = 0;
    int64_t next_toggle = start + (int64_t)loud_toggle_ms * 1000000;
    while (!atomic_load(&done)) {
        pc_sleep_us(loud_toggle_ms > 0 && loud_toggle_ms < 20 ? loud_toggle_ms * 1000 : 20000);
        int64_t now = pc_now_ns();
        if (loud_toggle_ms > 0 && now >= next_toggle) {
            loud_off = !loud_off;
            PCLoudness l = loud;
            if (loud_off) l.enabled = 0;
            pc_player_set_loudness(p, &l);
            toggles++;
            next_toggle = now + (int64_t)loud_toggle_ms * 1000000;
        }
        if (pc_player_vocal_state(p) >= 0) vocal_seen |= 1 << pc_player_vocal_state(p);
        if (vocal_toggle_ms > 0 && pc_now_ns() >= next_vocal) {
            if (next_vocal) pc_player_set_vocal(p, (vocal_on = !vocal_on) ? vocal : 0);
            next_vocal = pc_now_ns() + (int64_t)vocal_toggle_ms * 1000000;
        }
        if (atomic_exchange(&next_started, 0)) {
            PCInfo ni;
            pc_player_get_info(p, &ni);
            printf("next started: %s (position %.2f s)\n", ni.source_audio, pc_player_position(p));
            print_chapters(p);
        }
        if (sub_track >= 0 && is_open) {   // print what a subtitle overlay would show, when it changes
            PCSubtitleState ss;
            pc_player_subtitle_state(p, &ss);
            if (ss.serial != sub_serial) {
                sub_serial = ss.serial;
                double pos = pc_player_position(p);
                if (ss.kind == PC_SUB_TEXT) {
                    char text[1024];
                    pc_player_subtitle_text(p, text, sizeof(text));
                    for (char *c = text; *c; c++) if (*c == '\n') *c = '|';
                    printf("  sub @%.2f: %s\n", pos, text);
                } else if (ss.kind == PC_SUB_BITMAP) {
                    printf("  sub @%.2f: bitmap %dx%d at %d,%d on %dx%d\n", pos, ss.w, ss.h, ss.x, ss.y, ss.ref_w, ss.ref_h);
                } else {
                    printf("  sub @%.2f: -\n", pos);
                }
            }
        }
        if (play && atomic_exchange(&devices_changed, 0)) {
            printf("[%.1f s] devices changed%s\n", elapsed_s(start),
                   is_open && pc_player_output_lost(p) ? ": output lost" : "");
            if (is_open && pc_player_output_lost(p)) {
                // what the app does: close, then reopen the same file at the same position
                resume_at = pc_player_position(p);
                pc_player_close(p);
                is_open = 0;
            }
            if (!is_open) {
                cfg.start_position = resume_at;
                if (pc_player_open(p, media, &cfg, 0, err, sizeof(err)) == 0) {
                    is_open = 1;
                    pc_player_get_info(p, &info);
                    printf("[%.1f s] reopened at %.2f s: %s\n", elapsed_s(start), resume_at, info.output);
                } else {
                    printf("[%.1f s] reopen failed (%s), waiting for the device\n", elapsed_s(start), err);
                }
            }
        }
        if (play && now >= next_report) {
            if (is_open) printf("  %.2f s\n", pc_player_position(p));
            if (is_open && debug) pc_player_debug(p);
            next_report += 1000000000LL;
        }
        if (seconds > 0 && (double)(now - start) * 1e-9 >= seconds) break;
    }
    if (play) pc_set_device_change_callback(NULL, NULL);
    if (!is_open) { pc_player_destroy(p); return 3; }
    pc_player_get_info(p, &info);
    printf("video: %s, frames: %d\n", info.video, frames);
    if (loud_toggle_ms > 0) printf("loudness toggles: %d\n", toggles);
    if (vocal > 0) printf("vocal: %s\n", vocal_seen & 4 ? "voice in the middle of the fronts" : vocal_seen & 2 ? "voice in the centre" :
                          vocal_seen & 1 ? "no voice" : "not running");
    pc_player_close(p);
    pc_player_destroy(p);
    return 0;
}
