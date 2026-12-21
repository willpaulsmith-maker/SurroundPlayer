// Vocal enhancement: lifts voices on decoded audio, in place, with no latency. Portable, no FFmpeg types.
#ifndef PC_VOCAL_H
#define PC_VOCAL_H

typedef struct PCVocal PCVocal;

enum { PC_VOCAL_FLTP = 0, PC_VOCAL_FLT = 1, PC_VOCAL_S32 = 2 };

PCVocal *pc_vocal_create(int rate);
void pc_vocal_free(PCVocal **v);
void pc_vocal_reset(PCVocal *v);               // a seek / new stream: filters cleared, starts at the set amount
// amount 0..2 (1 = the original strength, 2 = twice its dB). ch_mask: WAVE speaker bits, channels in that order. The voice (the front centre, and what front left and
// right have in common) is lifted, everything else ducked under it. 0 once it has ramped down: untouched (bit-exact).
void pc_vocal_process(PCVocal *v, void **d, int n, int ch, int fmt, unsigned long long ch_mask, double amount);
// Turn the rest down under the voice (default) or not (only the lift). Takes effect smoothly from the next call.
void pc_vocal_set_duck(PCVocal *v, int on);

// Where it has a voice right now.
enum { PC_VOCAL_NONE = 0, PC_VOCAL_CENTRE = 1, PC_VOCAL_FRONTS = 2 };
int pc_vocal_where(const PCVocal *v);

#endif
