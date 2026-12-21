// Vocal enhancement. It works mostly by contrast, since loud material leaves no room for a plain boost (1.9.0 only
// boosted, and on loud masters its limiter took nearly all of it back):
//  - The lift: two bells on the voice, a broad one (800 Hz) and one on presence / consonants (2.3 kHz). At 100% a
//    plateau of +7 to +10 dB from about 500 Hz to 2 kHz, +7.6 dB at 3 kHz, half that by 4.5 kHz, little in the bass.
//    (Up to 1.10.4 it peaked at +11.5 dB at 3 kHz, which the user found bright; 1.10.5 spreads it wider and lower.) The amount goes to 200% (twice the dB:
//    the duck to 28 dB), asked for by the user (Player 1.10.4).
//  - The duck: while there is a voice, everything else is turned down in the same range, by up to 14 dB at 100%.
//    It can be switched off (pc_vocal_set_duck, Player 1.10.5): then only the lift; the switch ramps like the amount.
//  - Where the voice is: the front centre if there is one (film dialogue), and what front left and right have in common,
//    (L+R)/2. Multichannel music often has the singer there, with little or nothing in the centre (1.9.1 only looked at the
//    centre, and did nothing on such mixes). With a centre, (L+R)/2 counts as voice when the centre is much weaker, or
//    when both carry the same sound; otherwise (a film's music under the dialogue) it is ducked like the rest.
//  - Stereo steering: a sound at one side is in (L+R)/2 as well, so it's scaled by how much of the voice band is common
//    to the two sides: all of it = full effect, one-sided or out of phase = not a voice.
//  - A limiter, linked across channels (as in pc_loudness.c), so the lift can't clip.
#include "pc_vocal.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define BODY_HZ 800.0
#define BODY_Q 0.35
#define BODY_DB 7.0
#define PRES_HZ 2300.0
#define PRES_Q 0.7
#define PRES_DB 5.5
#define DUCK_HZ 1200.0
#define DUCK_Q 0.3
#define DUCK_DB 14.0
#define DUCK_S 0.120         // the duck follows the voice this smoothly
#define MAX_CH 8
#define RAMP_S 0.25          // 0 to 100% takes this long
#define BLOCK 128            // the filters follow the ramp in steps of this many samples
#define LIM_T 0.891          // -1 dBFS
#define LIM_HOLD_S 0.030
#define LIM_RELEASE_S 0.250
#define STEER_S 0.030
#define SAME_S 0.250          // "do the centre and the fronts carry the same sound" is judged over this long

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
    State sc[4], sm[4];      // the centre and the mid: lift (2), band (2)
    State dm, so[MAX_CH][3]; // the mid's duck; the rest (side = 0, other channels): duck, band
    double ec, em, es, eo, steer;   // smoothed band energy: centre, mid, side, other channels
    double lc, lm, cm, same; // slower: centre, mid, and their product
    double wm, wd, duck_k;   // smoothed: how much the mid is a voice, how much to duck the rest
    int where;               // pc_vocal_where
    double env, rel;
    int hold, hold_n;
    int ch; unsigned long long mask;
    int duck_off;            // pc_vocal_set_duck(v, 0)
    double dk;               // the duck's share reached, 0..1 (< 0 = start at the target)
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
    v->same = 1 - exp(-1.0 / (SAME_S * v->rate));
    v->duck_k = 1 - exp(-1.0 / (DUCK_S * v->rate));
    v->hold_n = (int)(LIM_HOLD_S * v->rate);
    pc_vocal_reset(v);
    return v;
}

void pc_vocal_free(PCVocal **v) { if (v && *v) { free(*v); *v = NULL; } }

static void clear(PCVocal *v) {
    memset(v->sc, 0, sizeof(v->sc)); memset(v->sm, 0, sizeof(v->sm));
    memset(&v->dm, 0, sizeof(v->dm)); memset(v->so, 0, sizeof(v->so));
    v->ec = v->em = v->es = v->eo = v->lc = v->lm = v->cm = v->wm = v->wd = v->env = 0;
    v->where = PC_VOCAL_NONE;
    v->hold = 0;
}

void pc_vocal_reset(PCVocal *v) { clear(v); v->now = -1; v->coef_for = -1; v->dk = -1; }

void pc_vocal_set_duck(PCVocal *v, int on) { if (v) v->duck_off = !on; }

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

int pc_vocal_where(const PCVocal *v) { return v ? v->where : PC_VOCAL_NONE; }

static inline double unit(double x) { return x > 1 ? 1 : x > 0 ? x : 0; }
static inline double voice_band(PCVocal *v, State *s, double x) { return run(&v->band[1], &s[1], run(&v->band[0], &s[0], x)); }

void pc_vocal_process(PCVocal *v, void **d, int n, int ch, int fmt, unsigned long long mask, double amount) {
    if (n <= 0 || ch <= 0) return;
    if (!(amount > 0)) amount = 0;
    if (amount > 2) amount = 2;
    if (ch != v->ch || mask != v->mask) { pc_vocal_reset(v); v->ch = ch; v->mask = mask; }
    if (v->now < 0) v->now = amount;
    if (amount == 0 && v->now == 0 && v->env == 0) {     // off: untouched; filters start clean next time
        if (v->coef_for != 0) { clear(v); v->coef_for = 0; }
        return;
    }
    int centre = (mask & SP_FC) ? index_of(mask, SP_FC) : ch == 1 ? 0 : -1;
    if (centre >= ch) centre = -1;
    int fronts = ch >= 2 && (!mask || (mask & (SP_FL | SP_FR)) == (SP_FL | SP_FR)) && centre != 0 && centre != 1;
    if (centre < 0 && !fronts) return;   // nowhere to look for a voice

    int lfe = (mask & SP_LFE) ? index_of(mask, SP_LFE) : -1;
    double dk_want = v->duck_off ? 0 : 1;
    if (v->dk < 0) v->dk = dk_want;
    for (int at = 0; at < n; at += BLOCK) {
        int end = at + BLOCK < n ? at + BLOCK : n;
        double step = (end - at) / (RAMP_S * v->rate);
        if (v->dk < dk_want) v->dk = v->dk + step < dk_want ? v->dk + step : dk_want;
        else if (v->dk > dk_want) v->dk = v->dk - step > dk_want ? v->dk - step : dk_want;
        const double dk = v->dk;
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
            double c = centre >= 0 ? y[centre] : 0, bc = 0, bm = 0, o2 = 0, cut[MAX_CH] = { 0 };
            double add_c = 0, add_m = 0, cut_m = 0, cut_s = 0, pc = 0, pm = 0;
            if (centre >= 0) {
                bc = voice_band(v, &v->sc[2], c);
                v->ec += v->steer * (bc * bc - v->ec);
                add_c = run(&v->c[1], &v->sc[1], run(&v->c[0], &v->sc[0], c)) - c;
            }
            if (fronts) {
                double mid = 0.5 * (y[0] + y[1]), side = 0.5 * (y[0] - y[1]), b;
                bm = voice_band(v, &v->sm[2], mid);
                b = voice_band(v, &v->so[0][1], side);
                v->em += v->steer * (bm * bm - v->em);
                v->es += v->steer * (b * b - v->es);
                add_m = run(&v->c[1], &v->sm[1], run(&v->c[0], &v->sm[0], mid)) - mid;
                cut_m = run(&v->duck, &v->dm, mid) - mid;
                cut_s = run(&v->duck, &v->so[0][0], side) - side;
                pm = unit(1.8 * (v->em - v->es) / (v->em + v->es + 1e-12));
            }
            for (int k = 0; k < m; k++) {
                if (k == centre || k == lfe || (fronts && k < 2)) continue;
                double b = voice_band(v, &v->so[k][1], y[k]);
                o2 += b * b;
                cut[k] = run(&v->duck, &v->so[k][0], y[k]) - y[k];
            }
            v->eo += v->steer * (o2 - v->eo);
            if (centre >= 0 && fronts) {
                v->lc += v->same * (bc * bc - v->lc);
                v->lm += v->same * (bm * bm - v->lm);
                v->cm += v->same * (bc * bm - v->cm);
                // the centre 12 dB or more under the mid: no voice there; 3 dB: it has one
                double weak = unit(1.33 - 2.67 * v->lc / (v->lm + 1e-12));
                double alike = v->cm > 0 ? unit(2.5 * v->cm * v->cm / (v->lc * v->lm + 1e-18) - 0.5) : 0;
                pm *= weak > alike ? weak : alike;
            }
            if (centre >= 0) pc = unit(4 * v->ec / (v->ec + 2 * (v->em + v->es) + v->eo + 1e-12));   // a quarter of it all: fully
            v->wm += v->duck_k * (pm - v->wm);
            v->wd += v->duck_k * ((pc > pm ? pc : pm) - v->wd);
            if (centre >= 0) y[centre] = c + add_c;
            if (fronts) {
                // (in stereo the lift follows the steering at once; beside a centre, smoothly)
                double dm = (centre >= 0 ? v->wm : pm) * add_m + (v->wd > v->wm ? v->wd - v->wm : 0) * dk * cut_m, ds = v->wd * dk * cut_s;
                y[0] += dm + ds;
                y[1] += dm - ds;
            }
            for (int k = 0; k < m; k++) y[k] += v->wd * dk * cut[k];
            // the peak of all channels, then one gain for all of them
            for (int k = 0; k < m; k++) if (fabs(y[k]) > pk) pk = fabs(y[k]);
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
            for (int k = 0; k < m; k++) put(d, fmt, ch, k, i, y[k] * g);
        }
    }
    // for the settings' "now" line: -60 dBFS of voice band and a clear share of it
    double ec = v->ec, em = 2 * v->em * v->wm;
    v->where = ec + em < 1e-6 || v->wd < 0.3 ? PC_VOCAL_NONE : ec >= em ? PC_VOCAL_CENTRE : PC_VOCAL_FRONTS;
}
