// Crosstalk cancellation for virtual surround on two loudspeakers (Surround Player 1.13.0). Portable C, no FFmpeg.
//
// With headphones each ear hears only its own channel, so a binaural mix works as it is. With loudspeakers each ear also
// hears the far speaker, a little later and duller (the head is in the way), and that crosstalk spoils the illusion.
// This stage cancels it, for the head model the headphone engine (hp/hp_virt.c) uses: Brown & Duda's spherical head
// shadow and Woodworth's delay for speakers at +-span/2.
// - Mid/side: the mid (L+R: dialogue, centre images) is not cancelled, so it keeps its level; the side S = (L-R)/2
//   gets S' = S (1 + X) / (1 - X) with X = a R(z) z^-d (d = the far ear's extra delay, R = the far ear's head shadow over
//   the near ear's). That is exact crosstalk cancellation for a symmetrical pair, normalised by the mid's response.
//   The loop gain |X| <= a < 1, so it is stable.
// - Below XTC_HP (200 Hz) the ears hear both speakers alike and cancelling would only boost the bass, so the side is
//   split there by a Linkwitz-Riley crossover (the halves sum to an allpass: nothing leaks into the cancelled band,
//   which is why the split is not done with band filters inside the loop); the mid gets the same allpass.
// - Strength 0..1 scales a up to XTC_MAX (0.9). Simulated with that head at the set angle: the far ear hears a sound
//   meant for the near one 19-33 dB down from 250 Hz up (2-12 dB without); with the seat 10 degrees off, 10-19 dB.
//   The cost: the side is up to +5.5 dB at 250-500 Hz and -7.5 dB at 1-2 kHz.
// - A linked peak limiter (instant attack, 30 ms hold, 250 ms release, -1 dBFS) follows.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PCXtc PCXtc;

PCXtc *pc_xtc_create(int sample_rate);
void pc_xtc_free(PCXtc **x);
void pc_xtc_reset(PCXtc *x);
// span_deg: the angle between the two speakers as seen from the listening seat (20..120; 60 = a standard stereo
// triangle). strength 0..1 (0 = off, bit-exact). Live; the strength ramps.
void pc_xtc_set(PCXtc *x, double span_deg, double strength);
// Stereo interleaved float, in place.
void pc_xtc_process(PCXtc *x, float *lr, int frames);
// The far-ear delay in samples for a span (for tests).
double pc_xtc_delay(int sample_rate, double span_deg);

#ifdef __cplusplus
}
#endif
