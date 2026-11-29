// PORTABLE: ISO 226:2003 loudness compensation. See pc_loudness.h.
#include "pc_loudness.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NB 29
#define MAXCH 16
#define PI 3.14159265358979323846

// ISO 226:2003 table 1: frequency, exponent of loudness perception, threshold-related offset,
// and hearing threshold, at the 29 third-octave frequencies 20 Hz .. 12.5 kHz
static const double FREQ[NB] = {20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500,
                                630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000,
                                10000, 12500};
static const double AF[NB] = {0.532, 0.506, 0.480, 0.455, 0.432, 0.409, 0.387, 0.367, 0.349, 0.330,
                              0.315, 0.301, 0.288, 0.276, 0.267, 0.259, 0.253, 0.250, 0.246, 0.244,
                              0.243, 0.243, 0.243, 0.242, 0.242, 0.245, 0.254, 0.271, 0.301};
static const double LU[NB] = {-31.6, -27.2, -23.0, -19.1, -15.9, -13.0, -10.3, -8.1, -6.2, -4.5,
                              -3.1, -2.0, -1.1, -0.4, 0.0, 0.3, 0.5, 0.0, -2.7, -4.1,
                              -1.0, 1.7, 2.5, 1.2, -2.1, -7.1, -11.2, -10.7, -3.1};
static const double TF[NB] = {78.5, 68.7, 59.5, 51.1, 44.0, 37.5, 31.5, 26.5, 22.1, 17.9,
                              14.4, 11.4, 8.6, 6.2, 4.4, 3.0, 2.2, 2.4, 3.5, 1.7,
                              -1.3, -4.2, -6.0, -5.4, 1.5, 6.0, 12.6, 13.9, 12.3};

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void pc_loudness_sanitize(PCLoudness *l) {
    l->enabled = l->enabled != 0;
    l->listen_db = clampi(l->listen_db, 10, 120);
    l->ref_db = clampi(l->ref_db, 10, 120);
    l->strength_pct = clampi(l->strength_pct, 0, 100);
    l->limit_db = clampi(l->limit_db, 3, 30);
    l->extrapolate = l->extrapolate != 0;
    l->keep_level = l->keep_level != 0;
}

int pc_loudness_active(const PCLoudness *l) { return l->enabled && l->strength_pct > 0; }

// ---- the standard's maths

static double spl_at_phon(int i, double phon) {
    double a = 4.47e-3 * (pow(10.0, 0.025 * phon) - 1.15) + pow(0.4 * pow(10.0, (TF[i] + LU[i]) / 10.0 - 9.0), AF[i]);
    return (10.0 / AF[i]) * log10(a > 1e-12 ? a : 1e-12) - LU[i] + 94.0;
}
static double deviation(int i, double phon) { return spl_at_phon(i, phon) - phon; }

// Smoothly-varying parameters (doubles, so a ramp can pass through fractional dB).
typedef struct { double listen, ref, strength, limit; int extrapolate, keep; } Par;

static void target_gains(const Par *p, double *t) {
    double listen = p->listen, ref = p->ref;
    if (!p->extrapolate) {
        listen = fmin(fmax(listen, 20.0), 90.0);
        ref = fmin(fmax(ref, 20.0), 90.0);
    }
    double s = p->strength / 100.0;
    for (int i = 0; i < NB; i++) {
        double g = s * (deviation(i, listen) - deviation(i, ref));
        t[i] = fmin(p->limit, fmax(-p->limit, g));
    }
}

typedef struct { double b0, b1, b2, a1, a2; } Biquad;

static Biquad peaking(double f, double fs, double dB, double Q) {
    double A = pow(10.0, dB / 40.0), w0 = 2.0 * PI * f / fs, alpha = sin(w0) / (2.0 * Q), c = cos(w0);
    double a0 = 1.0 + alpha / A;
    Biquad q = { (1.0 + alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha / A) / a0 };
    return q;
}

// |H(e^jw)| in dB from cos(w), cos(2w): |b0 + b1 z^-1 + b2 z^-2|^2 expanded
static double mag_db(const Biquad *q, double cw, double c2w) {
    double num = q->b0 * q->b0 + q->b1 * q->b1 + q->b2 * q->b2 + 2.0 * (q->b0 * q->b1 + q->b1 * q->b2) * cw + 2.0 * q->b0 * q->b2 * c2w;
    double den = 1.0 + q->a1 * q->a1 + q->a2 * q->a2 + 2.0 * (q->a1 + q->a1 * q->a2) * cw + 2.0 * q->a2 * c2w;
    return 10.0 * log10(fmax(num, 1e-30) / fmax(den, 1e-30));
}

typedef struct {
    double pre;          // linear preamp (headroom for boosts), 1 with keep_level
    int n, softclip;     // n: active bands (0 = flat, bypass)
    int slot[NB];        // band index of each active biquad: its filter state stays put as bands come and go
    Biquad bq[NB];
} Coeffs;

// Fit the cascade (1/3-octave, Q = 4.32) to the target. `g` holds the band gains: warm-started
// when `iters` is small. Returns the worst error (dB) at the table frequencies via *err if given.
static void design(const Par *p, double fs, Coeffs *out, double *g, int iters, double *err) {
    memset(out, 0, sizeof(*out));
    out->pre = 1.0;
    if (err) *err = 0;
    double t[NB];
    target_gains(p, t);
    int idx[NB], m = 0;
    for (int i = 0; i < NB; i++) if (FREQ[i] < 0.45 * fs) idx[m++] = i;

    double cw[NB], c2w[NB];
    for (int k = 0; k < m; k++) {
        double w = 2.0 * PI * FREQ[idx[k]] / fs;
        cw[k] = cos(w);
        c2w[k] = cos(2.0 * w);
    }
    const double Q = 4.32, lim = p->limit * 2.0 + 6.0;
    Biquad tmp[NB];
    for (int it = 0; it < iters; it++) {
        for (int k = 0; k < m; k++) tmp[k] = peaking(FREQ[idx[k]], fs, g[k], Q);
        double step[NB];
        for (int k = 0; k < m; k++) {
            double R = 0;
            for (int j = 0; j < m; j++) R += mag_db(&tmp[j], cw[k], c2w[k]);
            step[k] = 0.5 * (t[idx[k]] - R);
        }
        for (int k = 0; k < m; k++) g[k] = fmin(lim, fmax(-lim, g[k] + step[k]));
    }
    for (int k = 0; k < m; k++) tmp[k] = peaking(FREQ[idx[k]], fs, g[k], Q);

    if (err) {
        double worst = 0;
        for (int k = 0; k < m; k++) {
            double R = 0;
            for (int j = 0; j < m; j++) R += mag_db(&tmp[j], cw[k], c2w[k]);
            worst = fmax(worst, fabs(t[idx[k]] - R));
        }
        *err = worst;
    }
    // headroom: the cascade's peak on a log grid
    double peak = 0, fhi = fmin(20000.0, 0.45 * fs);
    for (int s = 0; s < 128; s++) {
        double w = 2.0 * PI * 20.0 * pow(fhi / 20.0, s / 127.0) / fs, c1 = cos(w), c2 = cos(2.0 * w), R = 0;
        for (int j = 0; j < m; j++) R += mag_db(&tmp[j], c1, c2);
        peak = fmax(peak, R);
    }
    for (int k = 0; k < m; k++)
        if (fabs(g[k]) >= 0.02) { out->slot[out->n] = k; out->bq[out->n++] = tmp[k]; }
    if (out->n == 0) return;                      // flat: bit-exact bypass
    if (p->keep) out->softclip = 1;
    else out->pre = pow(10.0, -peak / 20.0);
}

// ---- the stage

struct PCLoud {
    int rate;
    PCLoudness want;        // target settings
    int have_want;
    Par cur;                // what the filters have (ramps toward want)
    int fresh;              // next process call starts at the targets
    double gains[NB];       // warm start for the fit
    int gains_valid;
    Coeffs c;
    int ch;                 // channel count the state is for
    double z1[MAXCH][NB], z2[MAXCH][NB];
};

PCLoud *pc_loud_create(int rate) {
    PCLoud *l = calloc(1, sizeof(*l));
    if (!l) return NULL;
    l->rate = rate;
    l->fresh = 1;
    l->c.pre = 1.0;
    return l;
}

void pc_loud_free(PCLoud **l) {
    if (l && *l) { free(*l); *l = NULL; }
}

void pc_loud_set(PCLoud *l, const PCLoudness *want) {
    l->want = *want;
    pc_loudness_sanitize(&l->want);
    l->have_want = 1;
}

void pc_loud_reset(PCLoud *l) {
    l->fresh = 1;
    l->gains_valid = 0;
    l->ch = 0;
}

static Par par_from(const PCLoudness *w) {
    Par p = { w->listen_db, w->ref_db, w->enabled ? w->strength_pct : 0, w->limit_db, w->extrapolate, w->keep_level };
    return p;
}

static double stepto(double now, double want, double step) {
    return fabs(want - now) <= step ? want : now + (want > now ? step : -step);
}

// Ramp `cur` toward `want`: returns 1 if it moved.
static int ramp(Par *cur, const Par *want) {
    Par n = *cur;
    n.listen = stepto(cur->listen, want->listen, 2.0);
    n.ref = stepto(cur->ref, want->ref, 2.0);
    n.strength = stepto(cur->strength, want->strength, 5.0);
    n.limit = stepto(cur->limit, want->limit, 2.0);
    n.extrapolate = want->extrapolate;
    n.keep = want->keep;
    int moved = n.listen != cur->listen || n.ref != cur->ref || n.strength != cur->strength || n.limit != cur->limit ||
                n.extrapolate != cur->extrapolate || n.keep != cur->keep;
    *cur = n;
    return moved;
}

static void clear_state(PCLoud *l) { memset(l->z1, 0, sizeof(l->z1)); memset(l->z2, 0, sizeof(l->z2)); }

static inline double softclip(double x) {
    const double T = 0.95;
    double a = fabs(x);
    if (a <= T) return x;
    double y = T + (1.0 - T) * tanh((a - T) / (1.0 - T));
    return x < 0 ? -y : y;
}

// One channel's worth of samples (as doubles in/out through accessor-free loops below).
static inline double run_cascade(const Coeffs *c, double *z1, double *z2, double x) {
    x *= c->pre;
    for (int k = 0; k < c->n; k++) {   // transposed direct form II
        const Biquad *q = &c->bq[k];
        double *a = &z1[c->slot[k]], *b = &z2[c->slot[k]];
        double y = q->b0 * x + *a;
        *a = q->b1 * x - q->a1 * y + *b;
        *b = q->b2 * x - q->a2 * y;
        x = y;
    }
    return c->softclip ? softclip(x) : x;
}

void pc_loud_process(PCLoud *l, void **data, int n, int ch, int fmt) {
    if (!l->have_want || n <= 0 || ch < 1) return;
    if (ch > MAXCH) ch = MAXCH;
    Par want = par_from(&l->want);
    int redesign = 0;
    if (l->fresh) {
        l->cur = want;
        l->fresh = 0;
        redesign = 1;
    } else if (ramp(&l->cur, &want)) {
        redesign = 1;
    }
    if (redesign || (l->c.n == 0 && l->cur.strength > 0 && !l->gains_valid)) {
        int cold = !l->gains_valid;
        if (cold) memset(l->gains, 0, sizeof(l->gains));
        int was_flat = l->c.n == 0;
        design(&l->cur, l->rate, &l->c, l->gains, cold ? 80 : 16, NULL);
        l->gains_valid = 1;
        if (was_flat) clear_state(l);   // starting from flat: nothing to continue
        else {                          // bands that dropped out start from silence if they come back
            int on[NB] = {0};
            for (int k = 0; k < l->c.n; k++) on[l->c.slot[k]] = 1;
            for (int s = 0; s < NB; s++)
                if (!on[s]) for (int c = 0; c < MAXCH; c++) l->z1[c][s] = l->z2[c][s] = 0;
        }
    }
    if (ch != l->ch) { clear_state(l); l->ch = ch; }
    if (l->c.n == 0) return;            // flat: untouched

    for (int c = 0; c < ch; c++) {
        double *z1 = l->z1[c], *z2 = l->z2[c];
        if (fmt == PC_LOUD_FLTP) {
            float *d = ((float **)data)[c];
            for (int i = 0; i < n; i++) d[i] = (float)run_cascade(&l->c, z1, z2, d[i]);
        } else if (fmt == PC_LOUD_FLT) {
            float *d = ((float **)data)[0] + c;
            for (int i = 0; i < n; i++) d[(size_t)i * ch] = (float)run_cascade(&l->c, z1, z2, d[(size_t)i * ch]);
        } else {
            int32_t *d = ((int32_t **)data)[0] + c;
            for (int i = 0; i < n; i++) {
                double y = run_cascade(&l->c, z1, z2, d[(size_t)i * ch] / 2147483648.0);
                y = fmax(-1.0, fmin(1.0, y)) * 2147483647.0;
                d[(size_t)i * ch] = (int32_t)lrint(y);
            }
        }
    }
}

// ---- for tests and the UI's curve preview

double pc_loudness_response_db(const PCLoudness *in, int rate, double freq_hz) {
    PCLoudness s = *in;
    pc_loudness_sanitize(&s);
    Par p = par_from(&s);
    Coeffs c;
    double g[NB] = {0};
    design(&p, rate, &c, g, 80, NULL);
    double w = 2.0 * PI * freq_hz / rate, r = 0, cw = cos(w), c2w = cos(2.0 * w);
    for (int k = 0; k < c.n; k++) r += mag_db(&c.bq[k], cw, c2w);
    return r + 20.0 * log10(c.pre);
}

int pc_loudness_target(const PCLoudness *in, double *freq_hz, double *gain_db) {
    PCLoudness s = *in;
    pc_loudness_sanitize(&s);
    Par p = par_from(&s);
    double t[NB];
    target_gains(&p, t);
    for (int i = 0; i < NB; i++) { freq_hz[i] = FREQ[i]; gain_db[i] = t[i]; }
    return NB;
}
