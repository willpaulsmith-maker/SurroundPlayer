// Headphone virtualiser: stereo in, binaural stereo out, as if from two loudspeakers at +-30 degrees in a room.
//
// The chain (hp_process, interleaved float stereo, in place):
//   [pre-gain -> vocal enhancement (pc_vocal.c)] -> Vinyl feel (pc_loudness.c, before everything: it shapes the "record") -> bass shelf (100 Hz)
//   -> virtualiser (head model + early reflections + late reverb) -> ISO 226 loudness (pc_loudness.c)
//   -> limiter (linked, no latency, -1 dBFS)
//
// The virtualiser:
//   * Head: Brown & Duda's spherical-head model (1998): a first-order head-shadow filter and the
//     interaural time delay for each ear, from the angle between the source and the ear.
//   * Direct sound from two speakers at -30 / +30 degrees.
//   * Early reflections: the six first-order image sources of each speaker in a shoebox room, each
//     with its own delay, 1/r level, wall loss (level and a top-end roll-off) and direction at the ears.
//   * Late reverb: an 8-line feedback delay network (Hadamard), decay time and line lengths from the
//     room, decorrelated left and right ear outputs.
//   * The direct + early mix is levelled so a centred mono signal comes out at 0 dB in the mids, and a
//     high shelf evens out the head model's top-end loss for it.
// BRIR model (HPSettings.model 1): each speaker is convolved with a measured (or any) binaural room impulse
// response pair from the set given to hp_set_brir (hp_brir.h for the file layouts); room_pct scales everything
// after the first 2.5 ms (the direct sound), and the set is levelled (and optionally equalised) so a centred mono
// signal comes out at 0 dB. It adds 1024 samples of latency (2048 above 50 kHz). Without a set, the modelled room.
// Room sizes: 0 small (study), 1 medium (living room), 2 large (hall). Changing a setting crossfades
// from the old design to the new one over ~85 ms.
#ifndef HP_VIRT_H
#define HP_VIRT_H

#include "pc_loudness.h"
#include "hp_upmix.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int virt;            // 0 = no virtualisation (plain stereo), 1 = on
    int room;            // 0 small, 1 medium, 2 large
    int room_pct;        // 0..100: level of the room (reflections + reverb); 0 = head model only
    float bass_db;       // -12..+12: low shelf at 100 Hz
    int model;           // room model: 0 modelled (head model + reflections + reverb), 1 BRIR (hp_set_brir's set)
    int brir_eq;         // BRIR: equalise so a centred mono signal comes out flat (off for sets already made
                         // for your own headphones, e.g. Impulcifer's with headphone compensation)
    float pre_db;        // pre-gain, -12..0 dB: the input turned down before everything else (headroom for the
                         // boosts that follow, so the final limiter rarely has to act)
    int vocal_pct;       // vocal enhancement, 0..200 % (0 = off; 200 = twice 100 %'s dB): voices lifted, the rest ducked under them, right after
                         // the pre-gain (pc_vocal.c, Surround Player's)
    int upmix;           // stereo upmix with virtualisation on: 0 off, 1 Music, 2 Movies & TV, 3 Wide (hp_upmix.h). Stereo
                         // in, or a 5.1 / 7.1 stream carrying only front left / right for 1 s, becomes 5.1 (faded in
                         // and out over 43 ms when real surround comes and goes). Adds 2048 samples of latency (4096
                         // above 50 kHz) while it runs. 4 = Custom (up_custom's values).
    float up_trim_db;    // surround level for every upmix mode: dB added to the mode's own (-20..+10; 0 = as the preset)
    HPUpmixParams up_custom;   // the Custom mode's values (hp_upmix.h); the presets ignore them
    int vocal_duck;      // vocal enhancement also turns the rest down under the voice (1, the usual) or only lifts it (0)
} HPSettings;

typedef struct HPChain HPChain;

HPChain *hp_create(int rate);
void hp_free(HPChain *c);
// Thread-safe against hp_process (applied at the start of the next block).
void hp_set(HPChain *c, const HPSettings *s, const PCLoudness *l);
// The BRIR set (interleaved float, nch 14 / 16 / 4, see hp_brir.h), resampled to the chain's rate. Returns 0, or -1
// with a message in err (the previous set stays). Thread-safe; a running BRIR design crossfades to the new set.
int hp_set_brir(HPChain *c, const float *data, int nch, int frames, int rate, char *err, int errlen);
// The chain's delay in samples (a BRIR's convolution block; 0 for the modelled room). From the processing thread.
int hp_latency(HPChain *c);
// Interleaved float stereo, in place.
void hp_process(HPChain *c, float *buf, int frames);
// Any layout in (nch interleaved channels, WAVE channel bits in `mask`, 0 = the usual layout for nch: 6 = 5.1,
// 8 = 7.1), interleaved stereo out (may be the same buffer only for stereo in). Each channel is a virtual speaker:
// front pair +-30, centre 0, surrounds +-110 (5.1) or sides +-90 and backs +-135 (7.1); the LFE goes to both
// ears. With virtualisation off, more than two channels are downmixed (centre and surrounds at -3 dB).
void hp_process_mc(HPChain *c, const float *in, int nch, uint64_t mask, float *out, int frames);
uint64_t hp_default_mask(int nch);
// Whether anything but the front pair carried sound since the last call (real surround content).
int hp_surround_seen(HPChain *c);
// The upmix now: 0 not running (off, or virtualisation off), 1 upmixing stereo, 2 on but the content is surround,
// which passes through as it is.
int hp_upmix_state(HPChain *c);
// Output peak since the last call (linear), and whether the limiter acted.
float hp_peak(HPChain *c, int *limited);

// For the settings graph: the bass shelf's response (dB) at f.
double hp_bass_db(float bass_db, int rate, double f);

#ifdef __cplusplus
}
#endif
#endif
