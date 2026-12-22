// Stereo -> 5.1 upmix for the headphone virtualiser (the Android counterpart of Surround Player's Stereo Upmix, which
// uses FFmpeg's "surround" filter; this is our own, with the same presets).
//
// How it works (hp_upmix.c): a short-time Fourier transform (2048-sample frames, half overlapped, sqrt-Hann windows,
// so it reconstructs exactly). For each frequency bin it keeps running averages of the left and right power and of
// their cross-correlation, and from them:
//   * how much of the bin is ambience (uncorrelated or out of phase between left and right) -> the rear pair,
//     keeping left in the left rear and right in the right rear; a source panned hard to one side is never taken
//     for ambience;
//   * how much of the rest is centred (correlated and evenly balanced) -> the centre speaker;
//   * what is left stays in the front pair, widened or narrowed by the preset.
// Below the crossover (100-120 Hz) everything stays in the front pair. The rears then get a delay and a high-cut.
// The LFE channel is left silent: the bass stays in the fronts, as it should for headphones.
//
// Latency: output sample k is input sample k - hp_upmix_latency() (2048 at up to 50 kHz, 4096 above).
#ifndef HP_UPMIX_H
#define HP_UPMIX_H

#ifdef __cplusplus
extern "C" {
#endif

enum { HP_UPMIX_OFF = 0, HP_UPMIX_MUSIC = 1, HP_UPMIX_MOVIES = 2, HP_UPMIX_WIDE = 3, HP_UPMIX_CUSTOM = 4 };

// The upmix's settings (what each preset fixes): surround level (dB), centre (0..1: how much of what is centred
// goes to the centre speaker), width (0..1, 0.5 = as recorded), rear delay (ms, 0..30), rear high-cut (Hz, 0 = none),
// crossover (Hz: below it everything stays in the front pair).
typedef struct {
    float surround_db, center, width, delay_ms, highcut_hz, crossover_hz;
} HPUpmixParams;

typedef struct HPUpmix HPUpmix;

HPUpmix *hp_upmix_create(int rate);
void hp_upmix_free(HPUpmix *u);
// One of HP_UPMIX_MUSIC / MOVIES / WIDE. Applies from the next frame (smoothly: frames overlap).
void hp_upmix_mode(HPUpmix *u, int mode);
// A mode (MUSIC .. CUSTOM; CUSTOM takes `custom`'s values, sanitised), plus a surround level trim (dB, -20..+10)
// added to the mode's own surround level. Applies from the next frame.
void hp_upmix_set(HPUpmix *u, int mode, float surround_trim_db, const HPUpmixParams *custom);
// A preset's values (MUSIC .. WIDE), e.g. to start Custom from.
HPUpmixParams hp_upmix_preset(int mode);
// n frames of interleaved stereo in, n frames of interleaved 5.1 out (FL FR FC LFE BL BR).
void hp_upmix_run(HPUpmix *u, const float *in, int n, float *out6);
void hp_upmix_reset(HPUpmix *u);
int hp_upmix_latency(const HPUpmix *u);

#ifdef __cplusplus
}
#endif
#endif
