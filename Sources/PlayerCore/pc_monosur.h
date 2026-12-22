// Mono to surround (Surround Player 1.11.0): gives a mono recording a room to sit in, so the stereo upmix that
// follows has something to send to the surround speakers. Portable C, no FFmpeg types.
//
// A mono track has nothing for the upmix to place behind you: the surround filter sends what differs between left
// and right to the rears, and in mono nothing differs. This stage adds a quiet, diffuse room sound (early reflections
// and a short late tail) that is different on the left and the right, on top of the untouched direct sound. The upmix
// then hears the direct sound as centred (front and centre speakers) and the room as uncorrelated (the surrounds).
// The room's input is high-passed so the bass stays dry and the subwoofer isn't muddied.
//
// Detection (mode AUTO): a block of 0.5 s counts as mono when it has sound and its side signal (L-R) is 50 dB or more
// under its mid (L+R); as stereo when the side is within 35 dB. Two mono blocks in a row switch it on (the first
// block with sound decides at once), six stereo blocks in a row (3 s) switch it off; silence and in-between blocks
// change nothing, so pauses don't flip it. A track that starts mono and turns stereo keeps the room for the first 3 s
// of the stereo (under its own surround sound by then). The room fades in and out over about 0.5 s.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PC_MONO_OFF = 0, PC_MONO_AUTO = 1, PC_MONO_ALWAYS = 2 };
enum { PC_MONO_ROOM = 0, PC_MONO_SMALL = 1 };   // (1.12.0: a small room replaced the hall, which was too much)

typedef struct PCMonoSur PCMonoSur;

PCMonoSur *pc_monosur_create(int sample_rate);
void pc_monosur_free(PCMonoSur **m);
void pc_monosur_reset(PCMonoSur *m);   // a seek or a new track: tails cleared, detection starts again
// mode PC_MONO_*, amount 0..1 (the room's level; 1 = about as loud as a well-placed hall, still under the direct
// sound), size PC_MONO_ROOM / PC_MONO_SMALL. Live; the room ramps.
void pc_monosur_set(PCMonoSur *m, int mode, double amount, int size);
// Stereo float planar, in place. Off, or nothing to do: untouched (bit-exact).
void pc_monosur_process(PCMonoSur *m, float *l, float *r, int n);
// 1 while it is adding the room (mono detected, or mode ALWAYS), else 0.
int pc_monosur_active(const PCMonoSur *m);

#ifdef __cplusplus
}
#endif
