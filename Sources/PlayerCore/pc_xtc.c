// Crosstalk cancellation for virtual surround on two loudspeakers: see pc_xtc.h.
#include "pc_xtc.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DL 512           // delay-line length (power of two; the longest delay at 192 kHz is ~150 samples)
#ifndef XTC_MAX
#define XTC_MAX 0.9      // the cancellation gain at full strength (1 = the model's exact crosstalk)
#endif
#ifndef XTC_HP
#define XTC_HP 200.0     // the crossover below which the side stays plain
#endif

typedef struct { double b0, b1, b2, a1, a2; } Bq;
typedef struct { double z1, z2; } BqState;

static void bq_hp(Bq *q, double fs, double f) {
    double w = 2 * M_PI * f / fs, c = cos(w), s = sin(w), al = s / (2 * 0.7071), a0 = 1 + al;
    q->b0 = (1 + c) / 2 / a0; q->b1 = -(1 + c) / a0; q->b2 = q->b0; q->a1 = -2 * c / a0; q->a2 = (1 - al) / a0;
}
static void bq_lp(Bq *q, double fs, double f) {
    double w = 2 * M_PI * f / fs, c = cos(w), s = sin(w), al = s / (2 * 0.7071), a0 = 1 + al;
    q->b0 = (1 - c) / 2 / a0; q->b1 = (1 - c) / a0; q->b2 = q->b0; q->a1 = -2 * c / a0; q->a2 = (1 - al) / a0;
}
typedef struct { double b0, b1, a1; } Fo;     // first order
typedef struct { double z; } FoState;
static inline double fo_run(const Fo *f, FoState *st, double x) { double y = f->b0 * x + st->z; st->z = f->b1 * x - f->a1 * y; return y; }
static double head_alpha(double theta) {   // Brown & Duda, as in hp/hp_virt.c
    const double amin = 0.1, tmin = 150.0 * M_PI / 180.0;
    return (1.0 + amin / 2.0) + (1.0 - amin / 2.0) * cos(theta / tmin * M_PI);
}
// H(s) = (2w0 + num s) / (2w0 + den s), bilinear
static void fo_make(Fo *f, double fs, double num, double den) {
    double w0 = 343.0 / 0.0875, K = 2.0 * fs, d = 2 * w0 + den * K;
    f->b0 = (2 * w0 + num * K) / d; f->b1 = (2 * w0 - num * K) / d; f->a1 = (2 * w0 - den * K) / d;
}
static void bq_ap(Bq *q, double fs, double f) {   // 2nd-order allpass with the Butterworth poles: what LR4 low + high sum to
    double w = 2 * M_PI * f / fs, c = cos(w), s = sin(w), al = s / (2 * 0.7071), a0 = 1 + al;
    q->b0 = (1 - al) / a0; q->b1 = -2 * c / a0; q->b2 = 1; q->a1 = -2 * c / a0; q->a2 = (1 - al) / a0;
}
static inline double bq_run(const Bq *q, BqState *st, double x) {   // transposed direct form II
    double y = q->b0 * x + st->z1;
    st->z1 = q->b1 * x - q->a1 * y + st->z2;
    st->z2 = q->b2 * x - q->a2 * y;
    return y;
}

struct PCXtc {
    double fs;
    double span, delay;           // degrees; samples (fractional)
    double a_target, a_now, a_step;
    Bq hp, lp, ap;                // Linkwitz-Riley split of the side at XTC_HP (each section twice), and its allpass for the mid
    BqState s_lp[2], s_hp[2], s_ap;
    FoState xs_c, xs_i, ys_c, ys_i;
    Fo shc, shi;                  // far-ear head shadow divided by the near ear's, on the input and output taps
    int running;                  // set once switched on; until a reset it keeps running (an allpass at strength 0)
    float xd[DL], yd[DL];
    int pos;
    float lim_g; int lim_hold, hold_n; float lim_rel;
};

double pc_xtc_delay(int sample_rate, double span_deg) {
    if (span_deg < 10) span_deg = 10;
    if (span_deg > 160) span_deg = 160;
    const double t = span_deg / 2 * M_PI / 180, r = 0.0875, c = 343.0;
    return (r / c) * (t + sin(t)) * sample_rate;   // Woodworth: the far ear's extra path, in samples
}

PCXtc *pc_xtc_create(int sample_rate) {
    PCXtc *x = calloc(1, sizeof(*x));
    if (!x) return NULL;
    x->fs = sample_rate > 8000 ? sample_rate : 48000;
    bq_hp(&x->hp, x->fs, XTC_HP);
    bq_lp(&x->lp, x->fs, XTC_HP);
    bq_ap(&x->ap, x->fs, XTC_HP);
    x->span = 0;
    pc_xtc_set(x, 60, 0);
    x->a_step = 1.0 / (0.3 * x->fs);   // the strength moves at most from 0 to 1 in 0.3 s
    x->lim_g = 1;
    x->hold_n = (int)(0.03 * x->fs);
    x->lim_rel = (float)(1 - exp(-1.0 / (0.25 * x->fs)));
    return x;
}

void pc_xtc_free(PCXtc **px) {
    if (px && *px) { free(*px); *px = NULL; }
}

void pc_xtc_reset(PCXtc *x) {
    if (!x) return;
    memset(x->xd, 0, sizeof(x->xd));
    memset(x->yd, 0, sizeof(x->yd));
    memset(x->s_lp, 0, sizeof(x->s_lp)); memset(x->s_hp, 0, sizeof(x->s_hp)); x->s_ap = (BqState){ 0, 0 };
    x->xs_c = x->xs_i = x->ys_c = x->ys_i = (FoState){ 0 };
    x->lim_g = 1; x->lim_hold = 0;
    x->a_now = x->a_target;
    x->running = 0;
}

void pc_xtc_set(PCXtc *x, double span_deg, double strength) {
    if (!x) return;
    if (span_deg < 20) span_deg = 20;
    if (span_deg > 120) span_deg = 120;
    if (strength < 0) strength = 0;
    if (strength > 1) strength = 1;
    if (span_deg != x->span) {
        x->span = span_deg;
        x->delay = pc_xtc_delay((int)x->fs, span_deg);
        const double h = span_deg / 2 * M_PI / 180;
        fo_make(&x->shc, x->fs, head_alpha(M_PI / 2 + h), 1.0);   // the far ear's shadow
        fo_make(&x->shi, x->fs, 1.0, head_alpha(M_PI / 2 - h));   // divided by the near ear's
    }
    x->a_target = XTC_MAX * strength;
}

static inline float tap(const float *d, int pos, double delay) {   // d[pos - delay], linear interpolation
    int i = (int)delay;
    float f = (float)(delay - i);
    float a = d[(pos - i) & (DL - 1)], b = d[(pos - i - 1) & (DL - 1)];
    return a + f * (b - a);
}

void pc_xtc_process(PCXtc *x, float *lr, int frames) {
    if (!x || !lr || frames <= 0) return;
    if (x->a_target > 0) x->running = 1;
    if (!x->running) return;   // never switched on since the last reset: untouched (bit-exact)
    const float ceil = 0.8913f;   // -1 dBFS
    for (int i = 0; i < frames; i++) {
        if (x->a_now != x->a_target) {
            if (x->a_now < x->a_target) { x->a_now += x->a_step; if (x->a_now > x->a_target) x->a_now = x->a_target; }
            else { x->a_now -= x->a_step; if (x->a_now < x->a_target) x->a_now = x->a_target; }
        }
        const float L = lr[2 * i], R = lr[2 * i + 1];
        const float m = 0.5f * (L + R), s = 0.5f * (L - R);
        // The side is split at XTC_HP by a Linkwitz-Riley crossover (24 dB/octave, the halves sum to an allpass, so
        // nothing leaks between them): the bass stays plain, and the rest goes whole through the canceller, whose loop
        // is the model's own crosstalk path X = a R(z) z^-delay (R = far-ear head shadow over the near ear's), matched
        // in phase: band' = band (1 + X) / (1 - X). The mid gets the crossover's allpass, so L and R stay aligned.
        const double bass = bq_run(&x->lp, &x->s_lp[1], bq_run(&x->lp, &x->s_lp[0], s));
        const double band = bq_run(&x->hp, &x->s_hp[1], bq_run(&x->hp, &x->s_hp[0], s));
        x->xd[x->pos] = (float)band;
        const double dx = fo_run(&x->shi, &x->xs_i, fo_run(&x->shc, &x->xs_c, tap(x->xd, x->pos, x->delay)));
        const double dy = fo_run(&x->shi, &x->ys_i, fo_run(&x->shc, &x->ys_c, tap(x->yd, x->pos, x->delay)));
        const double yb = band + x->a_now * (dx + dy);
        x->yd[x->pos] = (float)yb;
        x->pos = (x->pos + 1) & (DL - 1);
        const float y = (float)(bass + yb);
        const float m2 = (float)bq_run(&x->ap, &x->s_ap, m);
        float oL = m2 + y, oR = m2 - y;
        // linked peak limiter: instant attack, 30 ms hold, 250 ms release
        const float pk = fabsf(oL) > fabsf(oR) ? fabsf(oL) : fabsf(oR);
        if (pk * x->lim_g > ceil) { x->lim_g = ceil / pk; x->lim_hold = x->hold_n; }
        else if (x->lim_hold > 0) x->lim_hold--;
        else x->lim_g += (1 - x->lim_g) * x->lim_rel;
        lr[2 * i] = oL * x->lim_g;
        lr[2 * i + 1] = oR * x->lim_g;
    }
}
