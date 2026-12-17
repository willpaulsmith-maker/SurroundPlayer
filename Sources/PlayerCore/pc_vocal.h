// Vocal enhancement: lifts voices on decoded audio, in place, with no latency. Portable, no FFmpeg types.
#ifndef PC_VOCAL_H
#define PC_VOCAL_H

typedef struct PCVocal PCVocal;

enum { PC_VOCAL_FLTP = 0, PC_VOCAL_FLT = 1, PC_VOCAL_S32 = 2 };

PCVocal *pc_vocal_create(int rate);
void pc_vocal_free(PCVocal **v);
void pc_vocal_reset(PCVocal *v);               // a seek / new stream: filters cleared, starts at the set amount
// amount 0..1. ch_mask: WAVE speaker bits, channels in that order. With a front centre that channel is lifted and
// the others are ducked under it; otherwise what front left and right have in common, and their difference. 0 once it has ramped down: untouched (bit-exact).
void pc_vocal_process(PCVocal *v, void **d, int n, int ch, int fmt, unsigned long long ch_mask, double amount);

#endif
