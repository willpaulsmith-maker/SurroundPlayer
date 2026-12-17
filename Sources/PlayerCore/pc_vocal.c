// Vocal enhancement. It works mostly by contrast, since loud material leaves no room for a plain boost (1.9.0 only
// boosted, and on loud masters its limiter took nearly all of it back):
//  - The lift: two bells on the voice, a broad one (1.1 kHz) and a narrower one on presence / consonants (3 kHz). At
//    100% about +9 dB around 3 kHz, +6.5 dB at 1 kHz, next to nothing in the bass.
//  - The duck: while there is a voice, everything else is turned down in the same range, by up to 8 dB.
//  - Where the voice is: with a front centre, that channel (film dialogue); the others but the LFE are ducked. In
//    stereo, (L+R)/2 is lifted and (L-R)/2 ducked.
//  - Stereo steering: a sound at one side is in (L+R)/2 as well, so both are scaled by how much of the voice band is
//    common to the two sides: all of it = full effect, one-sided or out of phase = untouched.
//  - A limiter, linked across channels (as in pc_loudness.c), so the lift can't clip.
#include "pc_vocal.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define BODY_HZ 1100.0
#define BODY_Q 0.55
#define BODY_DB 5.5
#define PRES_HZ 3000.0
#define PRES_Q 0.9
#define PRES_DB 7.0
#define DUCK_HZ 1500.0
#define DUCK_Q 0.45
#define DUCK_DB 8.0
#define DUCK_S 0.120         // the duck follows the voice this smoothly
#define MAX_CH 8
#define RAMP_S 0.25          // 0 to 100% takes this long
#define BLOCK 128            // the filters follow the ramp in steps of this many samples
#define LIM_T 0.891          // -1 dBFS
#define LIM_HOLD_S 0.030
#define LIM_RELEASE_S 0.250
#define STEER_S 0.030

#define SP_FL 0x1ULL
#define SP_FR 0x2ULL
#define SP_FC 0x4ULL
#define SP_LFE 0x8ULL

typedef struct { double b0, b1, b2, a1, a2; } Coef;
typedef struct { double z1, z2; } State;

struct PCVocal {
    double rate, now;        // now: the amount reached, < 0 = start at the target
    double coef_for;         // the amount the coefficients were made for
    Coef c[2], duck, band[2];   // the lift, the duck; the steering's voice band (high-pass 250 Hz, low-pass 5 kHz)
    State s[2], sv[2];       // the voice (centre or mid): lift, band
    State so[MAX_CH][3];     // the rest (other channels, or side): duck, band
    double ev, eo, steer;    // smoothed band energy of the voice and of the rest
    double w, duck_k;        // the duck's smoothed weight
    double env, rel;
    int hold, hold_n;
    int ch; unsigned long long mask;
};

static void bell(Coef *c, double rate, double hz, double q, double db) {
    double A = pow(10, db / 40), w = 2 * M_PI * hz / rate, al = sin(w) / (2 * q), a0 = 1 + al / A;
    c->b0 = (1 + al * A) / a0; c->b1 = c->a1 = -2 * cos(w) / a0;
    c->b2 = (1 - al * A) / a0; c->a2 = (1 - al / A) / a0;
}

static void pass(Coef *c, double rate, double hz, int high) {
    double w = 2 * M_PI * hz / rate, cs = cos(w), al = sin(w) / (2 * 0.7071), a0 = 1 + al;
    double k = high ? (1 + cs) / 2 : (1 - cs) / 2;
    c->b0 = c->b2 = k / a0; c->b1 = (high ? -2 : 2) * k / a0;
    c->a1 = -2 * cs / a0; c->a2 = (1 - al) / a0;
}

static inline double run(const Coef *c, State *s, double x) {
    double y = c->b0 * x + s->z1;
    s->z1 = c->b1 * x - c->a1 * y + s->z2;
    s->z2 = c->b2 * x - c->a2 * y;
    return y;
}

PCVocal *pc_vocal_create(int rate) {
    PCVocal *v = calloc(1, sizeof(*v));
    if (!v) return NULL;
    v->rate = rate > 0 ? rate : 48000;
    pass(&v->band[0], v->rate, 250, 1);
    pass(&v->band[1], v->rate, v->rate > 12000 ? 5000 : v->rate * 0.4, 0);
    v->rel = exp(-1.0 / (LIM_RELEASE_S * v->rate));
    v->steer = 1 - exp(-1.0 / (STEER_S * v->rate));
    v->duck_k = 1 - exp(-1.0 / (DUCK_S * v->rate));
    v->hold_n = (int)(LIM_HOLD_S * v->rate);
    pc_vocal_reset(v);
    return v;
}

void pc_vocal_free(PCVocal **v) { if (v && *v) { free(*v); *v = NULL; } }

static void clear(PCVocal *v) {
    memset(v->s, 0, sizeof(v->s)); memset(v->sv, 0, sizeof(v->sv)); memset(v->so, 0, sizeof(v->so));
    v->ev = v->eo = v->env = v->w = 0;
    v->hold = 0;
}

void pc_vocal_reset(PCVocal *v) { clear(v); v->now = -1; v->coef_for = -1; }

static int index_of(unsigned long long mask, unsigned long long bit) {
    int i = 0;
    for (unsigned long long b = 1; b < bit; b <<= 1) i += (mask & b) != 0;
    return i;
}

static inline double get(void **d, int fmt, int ch, int c, int i) {
    if (fmt == PC_VOCAL_FLTP) return ((float *)d[c])[i];
    if (fmt == PC_VOCAL_FLT) return ((float *)d[0])[(size_t)i * ch + c];
    return ((int32_t *)d[0])[(size_t)i * ch + c] / 2147483648.0;
}

static inline void put(void **d, int fmt, int ch, int c, int i, double x) {
    if (fmt == PC_VOCAL_FLTP) ((float *)d[c])[i] = (float)x;
    else if (fmt == PC_VOCAL_FLT) ((float *)d[0])[(size_t)i * ch + c] = (float)x;
    else ((int32_t *)d[0])[(size_t)i * ch + c] = (int32_t)llrint(x * 2147483648.0);   // |x| <= LIM_T
}

void pc_vocal_process(PCVocal *v, void **d, int n, int ch, int fmt, unsigned long long mask, double amount) {
    if (n <= 0 || ch <= 0) return;
    if (!(amount > 0)) amount = 0;
    if (amount > 1) amount = 1;
    if (ch != v->ch || mask != v->mask) { pc_vocal_reset(v); v->ch = ch; v->mask = mask; }
    if (v->now < 0) v->now = amount;
    if (amount == 0 && v->now == 0 && v->env == 0) {     // off: untouched; filters start clean next time
        if (v->coef_for != 0) { clear(v); v->coef_for = 0; }
        return;
    }
    int centre = (mask & SP_FC) ? index_of(mask, SP_FC) : ch == 1 ? 0 : -1;
    if (centre >= ch) centre = -1;
    if (centre < 0 && (ch < 2 || (mask && (mask & (SP_FL | SP_FR)) != (SP_FL | SP_FR)))) return;   // nowhere to look for a voice

    int lfe = (mask & SP_LFE) ? index_of(mask, SP_LFE) : -1;
    for (int at = 0; at < n; at += BLOCK) {
        int end = at + BLOCK < n ? at + BLOCK : n;
        double step = (end - at) / (RAMP_S * v->rate);
        if (v->now < amount) v->now = v->now + step < amount ? v->now + step : amount;
        else if (v->now > amount) v->now = v->now - step > amount ? v->now - step : amount;
        if (v->now != v->coef_for) {
            bell(&v->c[0], v->rate, BODY_HZ, BODY_Q, BODY_DB * v->now);
            bell(&v->c[1], v->rate, v->rate > 7500 ? PRES_HZ : v->rate * 0.4, PRES_Q, PRES_DB * v->now);
            bell(&v->duck, v->rate, v->rate > 4000 ? DUCK_HZ : v->rate * 0.3, DUCK_Q, -DUCK_DB * v->now);
            v->coef_for = v->now;
        }
        for (int i = at; i < end; i++) {
            double y[MAX_CH], pk = 0;
            int m = ch < MAX_CH ? ch : MAX_CH;       // (no output has more)
            for (int c = 0; c < m; c++) y[c] = get(d, fmt, ch, c, i);
            // the voice, and how much of the voice band it has
            double l = y[0], r = m > 1 ? y[1] : 0, x = centre >= 0 ? y[centre] : 0.5 * (l + r);
            double b = run(&v->band[1], &v->sv[1], run(&v->band[0], &v->sv[0], x)), o2 = 0, lift, want;
            v->ev += v->steer * (b * b - v->ev);
            double add = run(&v->c[1], &v->s[1], run(&v->c[0], &v->s[0], x)) - x;
            if (centre >= 0) {
                double cut[MAX_CH] = { 0 };
                for (int c = 0; c < m; c++) {
                    if (c == centre || c == lfe) continue;
                    b = run(&v->band[1], &v->so[c][2], run(&v->band[0], &v->so[c][1], y[c]));
                    o2 += b * b;
                    cut[c] = run(&v->duck, &v->so[c][0], y[c]) - y[c];
                }
                v->eo += v->steer * (o2 - v->eo);
                lift = 1;
                want = 4 * v->ev / (v->ev + v->eo + 1e-12);      // the centre has a quarter of it or more: fully
                v->w += v->duck_k * ((want < 1 ? want : 1) - v->w);
                for (int c = 0; c < m; c++) y[c] += v->w * cut[c];
                y[centre] = x + add;
            } else {
                double sd = 0.5 * (l - r), cut = run(&v->duck, &v->so[0][0], sd) - sd;
                b = run(&v->band[1], &v->so[0][2], run(&v->band[0], &v->so[0][1], sd));
                v->eo += v->steer * (b * b - v->eo);
                want = v->ev > v->eo ? 1.8 * (v->ev - v->eo) / (v->ev + v->eo + 1e-12) : 0;
                lift = want < 1 ? want : 1;
                v->w += v->duck_k * (lift - v->w);
                y[0] = l + lift * add + v->w * cut;
                y[1] = r + lift * add - v->w * cut;
            }
            // the peak of all channels, then one gain for all of them
            for (int c = 0; c < m; c++) if (fabs(y[c]) > pk) pk = fabs(y[c]);
            double g = 1;
            if (pk > LIM_T && pk >= v->env) { v->env = pk; v->hold = v->hold_n; }
            else if (v->env > 0) {
                if (v->hold > 0) v->hold--;
                else {
                    v->env = LIM_T + (v->env - LIM_T) * v->rel;
                    if (v->env < LIM_T * 1.0001) v->env = 0;     // back to unity gain
                }
                if (pk > LIM_T && pk > v->env) { v->env = pk; v->hold = v->hold_n; }
            }
            if (v->env > 0) g = LIM_T / v->env;
            for (int c = 0; c < m; c++) put(d, fmt, ch, c, i, y[c] * g);
        }
    }
}
