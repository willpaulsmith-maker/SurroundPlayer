// PORTABLE: ISO 226:2003 loudness compensation (equal-loudness / Fletcher-Munson), Surround Bridge's and Surround Player's
// replacement for the old bass/treble tone shelves. The correction at each of the standard's 29
// frequencies is the difference between the ear's deviation from flat at the listening level and
// at a reference level; a cascade of peaking biquads at the standard's 1/3-octave frequencies is
// least-squares fitted to it (between those frequencies too) and run on the finished output (every
// channel alike), just before the encoder / PCM output. No dependencies
// beyond libm; the same maths as the Windows APO in github.com/willpaulsmith-maker/iso226-loudness-eq.
#ifndef PC_LOUDNESS_H
#define PC_LOUDNESS_H

#include "playercore.h"   // PCLoudness

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PCLoud PCLoud;

PC_API void pc_loudness_sanitize(PCLoudness *l);
// 1 if these settings change the sound at all (else the stage is a bit-exact bypass).
int pc_loudness_active(const PCLoudness *l);

// `sample_fmt`: 0 = planar float (AV_SAMPLE_FMT_FLTP), 1 = packed float, 2 = packed int32.
enum { PC_LOUD_FLTP = 0, PC_LOUD_FLT = 1, PC_LOUD_S32 = 2 };

PCLoud *pc_loud_create(int rate);
void pc_loud_free(PCLoud **l);
// New target settings. The first process call after create (or reset) starts at them; later
// changes are ramped over a few hundred ms so nothing clicks.
void pc_loud_set(PCLoud *l, const PCLoudness *want);
// Restart from the targets, filters cleared (stream start, channel layout change).
void pc_loud_reset(PCLoud *l);
// In place: `n` frames, `ch` channels, in the given format. `ch_mask`: their speakers (AV_CH_* bits,
// the same as WAVE SPEAKER_*; 0 = unknown), for the vinyl stage (the LFE is left alone, the front
// pair gets the mono bass and the narrower stereo).
void pc_loud_process(PCLoud *l, void **data, int n, int ch, int sample_fmt, uint64_t ch_mask);

// Design only (tests): the gain in dB the fitted cascade has at `freq_hz` for these settings.
double pc_loudness_response_db(const PCLoudness *l, int rate, double freq_hz);
// For the settings' curve preview: the filter's actual response in dB (preamp included) at `n`
// log-spaced frequencies from 20 Hz to 20 kHz, as it would run at `rate` (0 = 48 kHz) with these
// settings. Off, or listen = ref: all 0. Returns n (0 on bad arguments).
PC_API int pc_loudness_curve(const PCLoudness *l, int rate, int n, double *freq_hz, double *gain_db);
// The vinyl stage's tone (and rumble filter) in dB at `n` log-spaced frequencies from 20 Hz to 20 kHz,
// for the settings' graph; all 0 when it's off. Mono bass, crosstalk, warmth, noise and wow aren't in it.
PC_API int pc_vinyl_curve(const PCLoudness *l, int rate, int n, double *freq_hz, double *gain_db);
// The target curve (no fitting) at the 29 table frequencies; returns 29.
int pc_loudness_target(const PCLoudness *l, double *freq_hz, double *gain_db);

#ifdef __cplusplus
}
#endif
#endif
