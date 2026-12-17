// Vocal enhancement.
//  - The lift: two bells, a broad one over the voice (1.1 kHz) and a narrower one on presence / consonants
//    (3 kHz). At 100% about +9 dB around 3 kHz, +6 dB at 1 kHz, under 1.5 dB at 100 Hz.
//  - Where: film sound has its dialogue in the centre channel, so with a front centre only that is lifted. In
//    stereo a voice is normally in the middle: the lift works on (L+R)/2 and is added to both sides equally.
//  - Stereo steering: a sound at one side is in (L+R)/2 as well, and lifting it would smear it across. So the
//    added part is scaled by how much of the voice band is common to both sides: 1 = all in the middle,
//    0 = one-sided or out of phase.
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
#define RAMP_S 0.25          // 0 to 100% takes this long
#define BLOCK 128            // the filters follow the ramp in steps of this many samples
#define LIM_T 0.891          // -1 dBFS
#define LIM_HOLD_S 0.030
#define LIM_RELEASE_S 0.250
#define STEER_S 0.030

#define SP_FL 0x1ULL
#define SP_FR 0x2ULL
#define SP_FC 0x4ULL

typedef struct { double b0, b1, b2, a1, a2; } Coef;
typedef struct { double z1, z2; } State;

struct PCVocal {
    double rate, now;        // now: the amount reached, < 0 = start at the target
    double coef_for;         // the amount the coefficients were made for
    Coef c[2], band[2];      // the bells; the steering's voice band (high-pass 250 Hz, low-pass 5 kHz)
    State s[2], sm[2], ss[2];
    double em, es, steer;    // smoothed band energy of mid and side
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
    v->hold_n = (int)(LIM_HOLD_S * v->rate);
    pc_vocal_reset(v);
    return v;
}

void pc_vocal_free(PCVocal **v) { if (v && *v) { free(*v); *v = NULL; } }

static void clear(PCVocal *v) {
    memset(v->s, 0, sizeof(v->s)); memset(v->sm, 0, sizeof(v->sm)); memset(v->ss, 0, sizeof(v->ss));
    v->em = v->es = v->env = 0;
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

    for (int at = 0; at < n; at += BLOCK) {
        int end = at + BLOCK < n ? at + BLOCK : n;
        double step = (end - at) / (RAMP_S * v->rate);
        if (v->now < amount) v->now = v->now + step < amount ? v->now + step : amount;
        else if (v->now > amount) v->now = v->now - step > amount ? v->now - step : amount;
        if (v->now != v->coef_for) {
            bell(&v->c[0], v->rate, BODY_HZ, BODY_Q, BODY_DB * v->now);
            bell(&v->c[1], v->rate, v->rate > 7500 ? PRES_HZ : v->rate * 0.4, PRES_Q, PRES_DB * v->now);
            v->coef_for = v->now;
        }
        for (int i = at; i < end; i++) {
            double l = 0, r = 0, x, add;
            if (centre >= 0) x = get(d, fmt, ch, centre, i);
            else {
                l = get(d, fmt, ch, 0, i); r = get(d, fmt, ch, 1, i);
                x = 0.5 * (l + r);
            }
            add = run(&v->c[1], &v->s[1], run(&v->c[0], &v->s[0], x)) - x;
            if (centre < 0) {
                double m = run(&v->band[1], &v->sm[1], run(&v->band[0], &v->sm[0], x));
                double s = run(&v->band[1], &v->ss[1], run(&v->band[0], &v->ss[0], 0.5 * (l - r)));
                v->em += v->steer * (m * m - v->em);
                v->es += v->steer * (s * s - v->es);
                add *= v->em > v->es ? (v->em - v->es) / (v->em + v->es + 1e-12) : 0;
            }
            // every channel's peak after the lift, then one gain for all of them
            double pk = 0;
            for (int c = 0; c < ch; c++) {
                double y = centre >= 0 ? (c == centre ? x + add : get(d, fmt, ch, c, i))
                                       : c == 0 ? l + add : c == 1 ? r + add : get(d, fmt, ch, c, i);
                if (fabs(y) > pk) pk = fabs(y);
            }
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
            if (centre >= 0) put(d, fmt, ch, centre, i, (x + add) * g);
            else { put(d, fmt, ch, 0, i, (l + add) * g); put(d, fmt, ch, 1, i, (r + add) * g); }
            if (g != 1)
                for (int c = 0; c < ch; c++)
                    if (centre >= 0 ? c != centre : c > 1) put(d, fmt, ch, c, i, get(d, fmt, ch, c, i) * g);
        }
    }
}
