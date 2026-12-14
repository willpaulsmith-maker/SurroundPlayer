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
    l->treble_mode = clampi(l->treble_mode, 0, 2);
    l->follow_volume = l->follow_volume != 0;
    if (!(l->volume_db == l->volume_db)) l->volume_db = 0;   // NaN
    l->volume_db = l->volume_db > 0 ? 0 : l->volume_db < -96 ? -96 : l->volume_db;
    l->vinyl = l->vinyl != 0;
    l->vinyl_amount_pct = clampi(l->vinyl_amount_pct, 0, 300);
    l->vinyl_mono_hz = clampi(l->vinyl_mono_hz, 0, 300);
    l->vinyl_warmth_pct = clampi(l->vinyl_warmth_pct, 0, 300);
    l->vinyl_noise_pct = clampi(l->vinyl_noise_pct, 0, 100);
    l->vinyl_wow_pct = clampi(l->vinyl_wow_pct, 0, 100);
}

int pc_loudness_active(const PCLoudness *l) { return (l->enabled && l->strength_pct > 0) || l->vinyl; }

// ---- the standard's maths

static double spl_at_phon(int i, double phon) {
    double a = 4.47e-3 * (pow(10.0, 0.025 * phon) - 1.15) + pow(0.4 * pow(10.0, (TF[i] + LU[i]) / 10.0 - 9.0), AF[i]);
    return (10.0 / AF[i]) * log10(a > 1e-12 ? a : 1e-12) - LU[i] + 94.0;
}
static double deviation(int i, double phon) { return spl_at_phon(i, phon) - phon; }

// Smoothly-varying parameters (doubles, so a ramp can pass through fractional dB).
typedef struct { double listen, ref, strength, limit; int extrapolate, keep, treble; } Par;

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

// Above 12.5 kHz, where ISO 226 has no data (treble_mode 1 and 2, from the ISO 226 Loudness APO v21/v22):
// hold the 12.5 kHz gain, or carry on the slope of the last step (10 -> 12.5 kHz, in dB per octave),
// capped in size at the larger of the bass boost (t[0], the 20 Hz gain) and the 12.5 kHz gain itself,
// and at the limit.
static double treble_above(const Par *p, const double *t, double f) {
    double t12 = t[NB - 1];
    if (p->treble != 2) return t12;
    double slope = (t12 - t[NB - 2]) / log2(FREQ[NB - 1] / FREQ[NB - 2]);
    double v = t12 + slope * log2(f / FREQ[NB - 1]);
    double cap = fmin(fmax(fabs(t[0]), fabs(t12)), p->limit);
    return fmin(cap, fmax(-cap, v));
}

typedef struct { double b0, b1, b2, a1, a2; } Biquad;

static Biquad peaking(double f, double fs, double dB, double Q) {
    double A = pow(10.0, dB / 40.0), w0 = 2.0 * PI * f / fs, alpha = sin(w0) / (2.0 * Q), c = cos(w0);
    double a0 = 1.0 + alpha / A;
    Biquad q = { (1.0 + alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha / A) / a0 };
    return q;
}

static Biquad highshelf(double f, double fs, double dB) {   // RBJ, slope S = 1
    double A = pow(10.0, dB / 40.0), w = 2.0 * PI * f / fs, c = cos(w);
    double al = sin(w) / sqrt(2.0), sA = 2.0 * sqrt(A) * al, a0 = (A + 1) - (A - 1) * c + sA;
    Biquad q = { A * ((A + 1) + (A - 1) * c + sA) / a0, -2.0 * A * ((A - 1) + (A + 1) * c) / a0,
                 A * ((A + 1) + (A - 1) * c - sA) / a0, 2.0 * ((A - 1) - (A + 1) * c) / a0,
                 ((A + 1) - (A - 1) * c - sA) / a0 };
    return q;
}
static Biquad lowpass(double f, double fs, double Q) {
    double w = 2.0 * PI * f / fs, c = cos(w), al = sin(w) / (2.0 * Q), a0 = 1.0 + al;
    Biquad q = { (1 - c) / 2 / a0, (1 - c) / a0, (1 - c) / 2 / a0, -2.0 * c / a0, (1 - al) / a0 };
    return q;
}
static Biquad highpass(double f, double fs, double Q) {
    double w = 2.0 * PI * f / fs, c = cos(w), al = sin(w) / (2.0 * Q), a0 = 1.0 + al;
    Biquad q = { (1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0, -2.0 * c / a0, (1 - al) / a0 };
    return q;
}
static Biquad bandpass(double f, double fs, double Q) {   // 0 dB peak
    double w = 2.0 * PI * f / fs, c = cos(w), al = sin(w) / (2.0 * Q), a0 = 1.0 + al;
    Biquad q = { al / a0, 0, -al / a0, -2.0 * c / a0, (1 - al) / a0 };
    return q;
}

// |H(e^jw)| in dB from cos(w), cos(2w): |b0 + b1 z^-1 + b2 z^-2|^2 expanded
static double mag_db(const Biquad *q, double cw, double c2w) {
    double num = q->b0 * q->b0 + q->b1 * q->b1 + q->b2 * q->b2 + 2.0 * (q->b0 * q->b1 + q->b1 * q->b2) * cw + 2.0 * q->b0 * q->b2 * c2w;
    double den = 1.0 + q->a1 * q->a1 + q->a2 * q->a2 + 2.0 * (q->a1 + q->a1 * q->a2) * cw + 2.0 * q->a2 * c2w;
    return 10.0 * log10(fmax(num, 1e-30) / fmax(den, 1e-30));
}

// Bands: one per table frequency, plus (treble_mode 1, 2) up to 7 more above 12.5 kHz that carry the
// treble on: shelves at 13 and 17.5 kHz and peaking bands at 15 and 17 kHz, and at 88.2 kHz and up
// peaks at 20 and 24 kHz and a shelf at 28 kHz (each only under 0.4 fs). Negative = a peaking band.
// One shelf left a dip of up to 0.7 dB just above 12.5 kHz when holding, and two couldn't follow a
// steep slope; this set stays within about 0.5 dB to 20 kHz (the ISO 226 APO's v22 sweep).
static const double XBAND[] = {13000.0, -15000.0, -17000.0, 17500.0, -20000.0, -24000.0, 28000.0};
#define NX ((int)(sizeof(XBAND) / sizeof(XBAND[0])))
#define MAXB (NB + NX)

typedef struct {
    double pre;          // linear preamp (headroom for boosts), 1 with keep_level
    int n;               // active bands (0 = flat, bypass)
    int slot[MAXB];      // band index of each active biquad: its filter state stays put as bands come and go
    Biquad bq[MAXB];
} Coeffs;

// The fit: peaking bands at the 29 table frequencies, Q 2.15 (about 2/3 octave, so neighbours
// overlap and the sum is smooth), gains chosen by least squares on a grid of 4 points per third
// octave from 20 Hz to 12.5 kHz. The target between table frequencies is interpolated (dB over
// log f). A peaking filter's dB response is close to proportional to its gain, so with a fixed
// unit-gain basis B the gains are g = P t, P = (B'B + lambda I)^-1 B', and one or two correction
// passes g += P (t - R(g)) take care of the non-linearity. (Until 2026-11-29 it was Q 4.32 fitted
// at the band centres only, which left dips of up to 2.8 dB between bands.)
#define BAND_Q 2.15
#define NG (4 * (NB - 1) + 1)
#define NGX (NG + 33)   // with the treble bands the grid goes on in 1/12-octave steps from 12.5 to 80 kHz
typedef struct {
    int m, mt, ng;              // bands (mt of them at table frequencies) and grid points in use
    int idx[NB];                // table index of each table band
    double xf[NX];              // the extra bands (XBAND entries) in use
    double cw[NGX], c2w[NGX];   // cos(w), cos(2w) at the grid points
    double tpos[NGX];           // grid point position in the table (fractional index), for the target;
    double gf[NGX];             // above 12.5 kHz (tpos < 0): its frequency
    double P[MAXB][NGX];
} Fit;

static Biquad band(const Fit *F, int j, double fs, double dB) {
    if (j < F->mt) return peaking(FREQ[F->idx[j]], fs, dB, BAND_Q);
    double f = F->xf[j - F->mt];
    return f < 0 ? peaking(-f, fs, dB, BAND_Q) : highshelf(f, fs, dB);
}

// `treble`: also the bands and the grid above 12.5 kHz (treble_mode 1 and 2).
static void fit_init(Fit *F, double fs, int treble) {
    memset(F, 0, sizeof(*F));
    for (int i = 0; i < NB; i++) if (FREQ[i] < 0.45 * fs) F->idx[F->m++] = i;
    F->mt = F->m;
    if (treble && F->m == NB)
        for (int j = 0; j < NX && fabs(XBAND[j]) < 0.4 * fs; j++) F->xf[F->m++ - NB] = XBAND[j];
    for (int k = 0; k < NG; k++) {
        double pos = k / 4.0, f = FREQ[0] * pow(FREQ[NB - 1] / FREQ[0], pos / (NB - 1));
        if (f >= 0.45 * fs) break;
        double w = 2.0 * PI * f / fs;
        F->cw[F->ng] = cos(w);
        F->c2w[F->ng] = cos(2.0 * w);
        F->tpos[F->ng] = pos;
        F->ng++;
    }
    if (F->m > F->mt)
        for (int k = 1; k <= NGX - NG; k++) {
            double f = FREQ[NB - 1] * pow(2.0, k / 12.0);
            if (f > 80000.0 || f >= 0.45 * fs) break;
            double w = 2.0 * PI * f / fs;
            F->cw[F->ng] = cos(w);
            F->c2w[F->ng] = cos(2.0 * w);
            F->tpos[F->ng] = -1;
            F->gf[F->ng] = f;
            F->ng++;
        }
    int m = F->m, ng = F->ng;
    double (*B)[MAXB] = malloc(sizeof(double[NGX][MAXB]));   // not static: create can run on any thread
    double (*M)[2 * MAXB] = malloc(sizeof(double[MAXB][2 * MAXB]));
    if (!B || !M) { free(B); free(M); F->m = F->mt = 0; return; }   // no bands: a flat (bypass) stage
    for (int j = 0; j < m; j++) {
        Biquad q = band(F, j, fs, 6.0);
        for (int k = 0; k < ng; k++) B[k][j] = mag_db(&q, F->cw[k], F->c2w[k]) / 6.0;
    }
    // [B'B + lambda I | I] -> [I | inverse] by Gauss-Jordan
    for (int a = 0; a < m; a++)
        for (int b = 0; b < 2 * m; b++) {
            double v = 0;
            if (b < m) { for (int k = 0; k < ng; k++) v += B[k][a] * B[k][b]; if (a == b) v += 0.01; }
            else v = (b - m == a);
            M[a][b] = v;
        }
    for (int c = 0; c < m; c++) {
        int piv = c;
        for (int a = c + 1; a < m; a++) if (fabs(M[a][c]) > fabs(M[piv][c])) piv = a;
        if (piv != c) for (int b = 0; b < 2 * m; b++) { double t = M[c][b]; M[c][b] = M[piv][b]; M[piv][b] = t; }
        double d = M[c][c];
        for (int b = 0; b < 2 * m; b++) M[c][b] /= d;
        for (int a = 0; a < m; a++)
            if (a != c && M[a][c] != 0) { double f = M[a][c]; for (int b = 0; b < 2 * m; b++) M[a][b] -= f * M[c][b]; }
    }
    for (int j = 0; j < m; j++)
        for (int k = 0; k < ng; k++) {
            double v = 0;
            for (int a = 0; a < m; a++) v += M[j][m + a] * B[k][a];
            F->P[j][k] = v;
        }
    free(B);
    free(M);
}

// The target (dB) at grid point k, from the 29 table gains.
static double target_at(const Fit *F, const Par *p, const double *t, int k) {
    double pos = F->tpos[k];
    if (pos < 0) return treble_above(p, t, F->gf[k]);
    int i = (int)pos;
    if (i >= NB - 1) return t[NB - 1];
    double x = pos - i;
    return t[i] + x * (t[i + 1] - t[i]);
}

// Fit the cascade to the target. `g` holds the band gains: warm-started when `iters` is small.
// Returns the worst error (dB) on the grid via *err if given.
static void design(const Par *p, const Fit *F, double fs, Coeffs *out, double *g, int iters, double *err) {
    memset(out, 0, sizeof(*out));
    out->pre = 1.0;
    if (err) *err = 0;
    double t[NB], tg[NGX], res[NGX];
    target_gains(p, t);
    int m = F->m, ng = F->ng;
    for (int k = 0; k < ng; k++) tg[k] = target_at(F, p, t, k);
    const double lim = p->limit * 2.0 + 6.0;
    Biquad tmp[MAXB];
    for (int it = 0; it <= iters; it++) {
        for (int j = 0; j < m; j++) tmp[j] = band(F, j, fs, g[j]);
        double worst = 0;
        for (int k = 0; k < ng; k++) {
            double R = 0;
            for (int j = 0; j < m; j++) R += mag_db(&tmp[j], F->cw[k], F->c2w[k]);
            res[k] = tg[k] - R;
            worst = fmax(worst, fabs(res[k]));
        }
        if (err) *err = worst;
        if (it == iters) break;
        for (int j = 0; j < m; j++) {
            double d = 0;
            for (int k = 0; k < ng; k++) d += F->P[j][k] * res[k];
            g[j] = fmin(lim, fmax(-lim, g[j] + d));
        }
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
    if (!p->keep) out->pre = pow(10.0, -peak / 20.0);
}

// ---- the Vinyl feel stage (a port of vinyl_dsp.h in the ISO 226 Loudness APO, as of its v25), run
// before the loudness filters. In signal order:
//   warmth: y = x + a v^2 - b v^3, v = x low-passed (4th order, <= 0.15 fs, so the harmonics stay
//     below Nyquist); a = 0.1, b = 0.015 per 100 %. Level-dependent, like the real thing.
//   rumble filter: 2nd-order Butterworth high-pass at 25 Hz (also takes out the DC the square adds).
//   front L/R only: the side signal (L-R)/2 high-passed (Linkwitz-Riley 4th order) at the mono-bass
//     frequency (mono bass, as on a cutting lathe), a -2 dB per 100 % shelf on it above 6 kHz and
//     0.9 per 100 % of it kept (cartridge crosstalk).
//   tone (all but the LFE): +1 dB per 100 % at 200 Hz; a 10 kHz shelf of -2.5 dB at 300 % (scaled
//     below); a 3.2 kHz dip of -1 dB at 300 % (scaled), made shallower if it would sink below the
//     curve's lowest point at 6-7 kHz.
//   wow and flutter: every channel through one moving delay (Hermite): 0.55 + 0.31 Hz wow, 6.3 Hz
//     flutter; 0.28 % peak at 100 %. A fixed delay of about 2.4 ms while it is on.
//   surface noise: hiss (300 Hz - 11 kHz, half shared by left and right), ticks (~3 kHz bursts) and
//     the odd pop (~900 Hz), on all but the LFE; -52 dBFS RMS, peaks near -14 dBFS at 100 %. Only
//     while there is sound: it stops 0.3 s after the input goes quiet (below -90 dBFS).
typedef struct {
    int on;
    double wa, wb;              // warmth
    Biquad wlp[2], rumble;
    int side_hp_on;
    Biquad side_hp, side_shelf;
    double side_gain;
    Biquad tone[3];
    int wow_on;
    double base, d_wow, d_wow2, d_flut, i_wow, i_wow2, i_flut;
    int noise_on;
    double hiss, tick_rate, tick_amp, pop_rate, pop_amp, tick_decay, pop_decay;
    Biquad hiss_hp, hiss_lp, tick_bp, pop_bp;
} VCoeffs;

static double vtone_db(const VCoeffs *c, double fs, double f) {
    double w = 2.0 * PI * f / fs, cw = cos(w), c2w = cos(2.0 * w), r = 0;
    for (int k = 0; k < 3; k++) r += mag_db(&c->tone[k], cw, c2w);
    return r;
}
static double vlowest(const VCoeffs *c, double fs, double f0, double f1, double step) {
    double m = 1e9;
    for (double f = f0; f <= f1; f *= step) m = fmin(m, vtone_db(c, fs, f));
    return m;
}

static void vinyl_design(const PCLoudness *s, double fs, VCoeffs *c) {
    memset(c, 0, sizeof(*c));
    if (!s->vinyl || fs < 8000) return;
    double amt = s->vinyl_amount_pct / 100.0;
    c->on = 1;
    c->wa = 0.1 * s->vinyl_warmth_pct / 100.0;
    c->wb = 0.015 * s->vinyl_warmth_pct / 100.0;
    double fw = fmin(8000.0, 0.15 * fs);
    c->wlp[0] = lowpass(fw, fs, 0.5412);
    c->wlp[1] = lowpass(fw, fs, 1.3066);
    c->rumble = highpass(25.0, fs, 0.7071);
    c->side_hp_on = s->vinyl_mono_hz >= 40;
    if (c->side_hp_on) c->side_hp = highpass(s->vinyl_mono_hz, fs, 0.7071);
    c->side_shelf = highshelf(6000.0, fs, -2.0 * amt);
    c->side_gain = 1.0 - 0.1 * amt;
    c->tone[0] = peaking(200.0, fs, 1.0 * amt, 0.7);
    c->tone[2] = highshelf(10000.0, fs, -2.5 * s->vinyl_amount_pct / 300.0);
    double gm = -1.0 * s->vinyl_amount_pct / 300.0;
    c->tone[1] = peaking(3200.0, fs, gm, 1.0);
    if (gm < 0 && vlowest(c, fs, 1000.0, 6000.0, 1.01) < vlowest(c, fs, 6000.0, 7000.0, 1.002)) {
        double lo = gm, hi = 0.0;
        for (int it = 0; it < 30; it++) {
            double mid = 0.5 * (lo + hi);
            c->tone[1] = peaking(3200.0, fs, mid, 1.0);
            if (vlowest(c, fs, 1000.0, 6000.0, 1.01) < vlowest(c, fs, 6000.0, 7000.0, 1.002)) lo = mid; else hi = mid;
        }
        c->tone[1] = peaking(3200.0, fs, hi, 1.0);
    }
    if (s->vinyl_wow_pct > 0) {
        double w = s->vinyl_wow_pct / 100.0;
        c->d_wow = 0.0018 * w / (2.0 * PI * 0.55) * fs;
        c->d_wow2 = 0.0007 * w / (2.0 * PI * 0.31) * fs;
        c->d_flut = 0.0004 * w / (2.0 * PI * 6.3) * fs;
        c->i_wow = 2.0 * PI * 0.55 / fs;
        c->i_wow2 = 2.0 * PI * 0.31 / fs;
        c->i_flut = 2.0 * PI * 6.3 / fs;
        c->base = 0.0015 * fs + c->d_wow + c->d_wow2 + c->d_flut;
        c->wow_on = 1;
    }
    if (s->vinyl_noise_pct > 0) {
        double n = s->vinyl_noise_pct / 100.0;
        c->noise_on = 1;
        c->hiss = pow(10.0, (-70.0 + 20.0 * n) / 20.0);
        c->tick_rate = (1.0 + 9.0 * n) / fs;
        c->tick_amp = pow(10.0, (-40.0 + 20.0 * n) / 20.0);
        c->pop_rate = 0.33 * n / fs;
        c->pop_amp = pow(10.0, (-32.0 + 18.0 * n) / 20.0);
        c->tick_decay = exp(-1.0 / (0.00025 * fs));
        c->pop_decay = exp(-1.0 / (0.0012 * fs));
        c->hiss_hp = highpass(300.0, fs, 0.7071);
        c->hiss_lp = lowpass(fmin(11000.0, 0.4 * fs), fs, 0.7071);
        c->tick_bp = bandpass(3000.0, fs, 0.9);
        c->pop_bp = bandpass(900.0, fs, 0.8);
    }
}

static inline double vrun(const Biquad *q, double *z, double x) {   // transposed direct form II
    double y = q->b0 * x + z[0];
    z[0] = q->b1 * x - q->a1 * y + z[1];
    z[1] = q->b2 * x - q->a2 * y;
    return y;
}

typedef struct {
    double z[MAXCH][12];        // per channel: warmth low-pass 2, rumble 1, tone 3
    double sz[6];               // side: high-pass 2, shelf 1
    int lfe;                    // LFE index, -1 if none
    int stereo;                 // channels 0/1 are front left/right
    double *dl;                 // wow delay lines, interleaved [pos * MAXCH + k]
    int dlen, wpos, wow_was_on;
    double ph1, ph2, ph3;
    unsigned long long rng;
    double hz[MAXCH][4], hzs[4];
    double tick, pop, tz[2], pz[2], tick_pan, pop_pan;
    long quiet;                 // samples since the input last had sound
} VState;

static void vstate_reset(VState *v) {
    memset(v->z, 0, sizeof(v->z));
    memset(v->sz, 0, sizeof(v->sz));
    if (v->dl) memset(v->dl, 0, sizeof(double) * (size_t)v->dlen * MAXCH);
    v->wpos = 0;
    v->wow_was_on = 0;
    memset(v->hz, 0, sizeof(v->hz));
    memset(v->hzs, 0, sizeof(v->hzs));
    v->tick = v->pop = 0;
    v->tz[0] = v->tz[1] = v->pz[0] = v->pz[1] = 0;
    v->quiet = 0x7fffffff;
}

static inline double vuni(VState *v) {   // xorshift64*: uniform in [-1, 1)
    v->rng ^= v->rng >> 12; v->rng ^= v->rng << 25; v->rng ^= v->rng >> 27;
    return (double)((v->rng * 2685821657736338717ull) >> 11) * (2.0 / 9007199254740992.0) - 1.0;
}

static double vtap(const VState *v, int k, double d) {   // the delay line at d samples, Hermite
    double rp = v->wpos - d;
    while (rp < 0) rp += v->dlen;
    int i1 = (int)rp;
    double t = rp - i1;
    int n = v->dlen;
#define AT(i) v->dl[(size_t)((((i) % n) + n) % n) * MAXCH + k]
    double y0 = AT(i1 - 1), y1 = AT(i1), y2 = AT(i1 + 1), y3 = AT(i1 + 2);
#undef AT
    double c1 = 0.5 * (y2 - y0), c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3, c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}

// One frame of `ch` samples, in place. `rate` for the quiet timer.
static void vinyl_frame(VState *v, const VCoeffs *c, double *f, int ch, int rate) {
    double in_pk = 0;
    for (int k = 0; k < ch; k++) in_pk = fmax(in_pk, fabs(f[k]));
    if (in_pk > 3.2e-5) v->quiet = 0; else if (v->quiet < 0x7fffffff) v->quiet++;
    for (int k = 0; k < ch; k++) {
        if (k == v->lfe) continue;
        double *z = v->z[k], x = f[k];
        if (c->wa > 0) {
            double u = vrun(&c->wlp[1], z + 2, vrun(&c->wlp[0], z, x));
            x += c->wa * u * u - c->wb * u * u * u;
        }
        f[k] = vrun(&c->rumble, z + 4, x);
    }
    if (v->stereo && ch >= 2) {
        double m = 0.5 * (f[0] + f[1]), sd = 0.5 * (f[0] - f[1]);
        if (c->side_hp_on) sd = vrun(&c->side_hp, v->sz + 2, vrun(&c->side_hp, v->sz, sd));
        sd = vrun(&c->side_shelf, v->sz + 4, sd) * c->side_gain;
        f[0] = m + sd;
        f[1] = m - sd;
    }
    for (int k = 0; k < ch; k++) {
        if (k == v->lfe) continue;
        double *z = v->z[k] + 6;
        f[k] = vrun(&c->tone[2], z + 4, vrun(&c->tone[1], z + 2, vrun(&c->tone[0], z, f[k])));
    }
    if (c->wow_on && v->dl) {
        if (!v->wow_was_on) { memset(v->dl, 0, sizeof(double) * (size_t)v->dlen * MAXCH); v->wow_was_on = 1; }
        for (int k = 0; k < ch; k++) v->dl[(size_t)v->wpos * MAXCH + k] = f[k];
        double d = c->base + c->d_wow * sin(v->ph1) + c->d_wow2 * sin(v->ph2) + c->d_flut * sin(v->ph3);
        d = fmin(fmax(d, 2.0), (double)v->dlen - 4);
        for (int k = 0; k < ch; k++) f[k] = vtap(v, k, d);
        if (++v->wpos >= v->dlen) v->wpos = 0;
        v->ph1 += c->i_wow; if (v->ph1 > 2 * PI) v->ph1 -= 2 * PI;
        v->ph2 += c->i_wow2; if (v->ph2 > 2 * PI) v->ph2 -= 2 * PI;
        v->ph3 += c->i_flut * (1.0 + 0.02 * sin(v->ph2)); if (v->ph3 > 2 * PI) v->ph3 -= 2 * PI;
    } else {
        v->wow_was_on = 0;
    }
    if (c->noise_on && v->quiet < (long)(0.3 * rate)) {
        if (vuni(v) * 0.5 + 0.5 < c->tick_rate) { v->tick = c->tick_amp * (0.15 + 0.85 * pow(vuni(v) * 0.5 + 0.5, 3)); v->tick_pan = vuni(v) * 0.5 + 0.5; }
        if (vuni(v) * 0.5 + 0.5 < c->pop_rate) { v->pop = c->pop_amp * (0.4 + 0.6 * (vuni(v) * 0.5 + 0.5)); v->pop_pan = vuni(v) * 0.5 + 0.5; }
        double tk = vrun(&c->tick_bp, v->tz, v->tick * vuni(v) * 3.0);
        double pp = vrun(&c->pop_bp, v->pz, v->pop * vuni(v) * 3.0);
        v->tick *= c->tick_decay;
        v->pop *= c->pop_decay;
        double shared = vrun(&c->hiss_lp, v->hzs + 2, vrun(&c->hiss_hp, v->hzs, vuni(v) + vuni(v) + vuni(v)));
        for (int k = 0; k < ch; k++) {
            if (k == v->lfe) continue;
            double own = vrun(&c->hiss_lp, v->hz[k] + 2, vrun(&c->hiss_hp, v->hz[k], vuni(v) + vuni(v) + vuni(v)));
            double side = 1.0, pside = 1.0;   // ticks and pops lean to one side of a stereo pair
            if (v->stereo && k < 2) {
                side = k == 0 ? 2 * (1 - v->tick_pan) : 2 * v->tick_pan;
                pside = k == 0 ? 2 * (1 - v->pop_pan) : 2 * v->pop_pan;
            }
            f[k] += c->hiss * 0.75 * (shared + own) + tk * side + pp * pside;
        }
    }
}

// ---- the stage

// The limiter behind keep_level (until 2026-11-30 a per-sample tanh soft clip above 0.95, which
// is a clipper: a +15 dB bass boost on loud music drove it 10 dB and more into saturation and it
// audibly distorted). Now a gain limiter linked across channels, with no added latency: the gain
// is LIM_T / envelope, the envelope follows the largest |sample| of any channel at once, holds
// for LIM_HOLD_S (longer than half a 20 Hz cycle, so the gain doesn't ripple with the waveform)
// and then falls with LIM_RELEASE_S. Only the first rise of a new peak is shaped; after that it
// is a smooth level change. Nothing leaves above LIM_T.
#define LIM_T 0.891          // -1 dBFS
#define LIM_HOLD_S 0.030
#define LIM_RELEASE_S 0.250

struct PCLoud {
    int rate;
    PCLoudness want;        // target settings
    int have_want;
    Par cur;                // what the filters have (ramps toward want)
    int fresh;              // next process call starts at the targets
    double gains[MAXB];     // warm start for the fit
    int gains_valid;
    Coeffs c;
    Fit fit[2];             // least-squares fits for this rate: table bands only, and with the treble bands
    int fit_used;           // which one c and gains belong to
    int ch;                 // channel count the state is for
    uint64_t mask;          // its speaker layout (AV_CH_* = WAVE SPEAKER_* bits), 0 = unknown
    double z1[MAXCH][MAXB], z2[MAXCH][MAXB];
    VCoeffs vc;             // the Vinyl feel stage
    PCLoudness vwant;       // what vc was designed for
    int vc_valid;
    VState vs;
    // the limiter (see pc_loud_process): peak envelope shared by all channels
    double env;             // >= LIM_T while it's reducing gain, 0 at rest
    int hold;               // samples left before the envelope may fall
    double rel;             // release coefficient per sample
    double *buf;            // the cascade's output for one call, interleaved doubles
    size_t buf_n;
};

PCLoud *pc_loud_create(int rate) {
    PCLoud *l = calloc(1, sizeof(*l));
    if (!l) return NULL;
    l->rate = rate;
    fit_init(&l->fit[0], rate, 0);
    fit_init(&l->fit[1], rate, 1);
    l->fresh = 1;
    // up to 1.5 ms + the widest wow swing (about 0.9 ms) + interpolation room: 4 ms is ample
    l->vs.dlen = (int)(0.004 * (rate > 8000 ? rate : 8000)) + 8;
    l->vs.dl = calloc((size_t)l->vs.dlen * MAXCH, sizeof(double));
    l->vs.rng = 0x9E3779B97F4A7C15ull;
    l->vs.ph2 = 1.3;
    l->vs.ph3 = 0.4;
    l->vs.lfe = -1;
    vstate_reset(&l->vs);
    l->c.pre = 1.0;
    l->rel = exp(-1.0 / (LIM_RELEASE_S * rate));
    return l;
}

void pc_loud_free(PCLoud **l) {
    if (l && *l) { free((*l)->buf); free((*l)->vs.dl); free(*l); *l = NULL; }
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
    l->env = 0;
    l->hold = 0;
    vstate_reset(&l->vs);
}

// follow_volume: listen_db is the level at full volume, and the volume (dB, <= 0) moves it.
static Par par_from(const PCLoudness *w) {
    double listen = w->listen_db + (w->follow_volume ? w->volume_db : 0.0);
    Par p = { listen < 0 ? 0 : listen, w->ref_db, w->enabled ? w->strength_pct : 0, w->limit_db, w->extrapolate,
              w->keep_level, w->treble_mode };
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
    n.treble = want->treble;
    int moved = n.listen != cur->listen || n.ref != cur->ref || n.strength != cur->strength || n.limit != cur->limit ||
                n.extrapolate != cur->extrapolate || n.keep != cur->keep || n.treble != cur->treble;
    *cur = n;
    return moved;
}

static void clear_state(PCLoud *l) { memset(l->z1, 0, sizeof(l->z1)); memset(l->z2, 0, sizeof(l->z2)); }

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
    return x;
}

// The vinyl stage's channel roles from the layout: LFE, and whether 0/1 are front left/right.
static void vinyl_layout(PCLoud *l, int ch, uint64_t mask) {
    l->vs.lfe = -1;
    if (mask & 0x8) {   // LOW_FREQUENCY: its index is the number of mask bits below it
        int i = 0;
        for (uint64_t b = 1; b < 0x8; b <<= 1) i += (mask & b) != 0;
        l->vs.lfe = i;
    }
    l->vs.stereo = ch >= 2 && (mask == 0 || (mask & 0x3) == 0x3);
}

void pc_loud_process(PCLoud *l, void **data, int n, int ch, int fmt, uint64_t ch_mask) {
    if (!l->have_want || n <= 0 || ch < 1) return;
    if (ch > MAXCH) ch = MAXCH;
    // the vinyl stage: redesigned whenever its settings change (they aren't ramped)
    if (!l->vc_valid || l->vwant.vinyl != l->want.vinyl || l->vwant.vinyl_amount_pct != l->want.vinyl_amount_pct ||
        l->vwant.vinyl_mono_hz != l->want.vinyl_mono_hz || l->vwant.vinyl_warmth_pct != l->want.vinyl_warmth_pct ||
        l->vwant.vinyl_noise_pct != l->want.vinyl_noise_pct || l->vwant.vinyl_wow_pct != l->want.vinyl_wow_pct) {
        int was_on = l->vc_valid && l->vc.on;
        vinyl_design(&l->want, l->rate, &l->vc);
        l->vwant = l->want;
        l->vc_valid = 1;
        if (l->vc.on && !was_on) vstate_reset(&l->vs);   // switched on: start clean
    }
    Par want = par_from(&l->want);
    int redesign = 0;
    if (l->fresh) {
        l->cur = want;
        l->fresh = 0;
        redesign = 1;
    } else if (ramp(&l->cur, &want)) {
        redesign = 1;
    }
    int fu = l->cur.treble ? 1 : 0;   // the fit with the treble bands, or without
    if (fu != l->fit_used) { l->fit_used = fu; l->gains_valid = 0; redesign = 1; }
    if (redesign || (l->c.n == 0 && l->cur.strength > 0 && !l->gains_valid)) {
        int cold = !l->gains_valid;
        if (cold) memset(l->gains, 0, sizeof(l->gains));
        int was_flat = l->c.n == 0;
        design(&l->cur, &l->fit[fu], l->rate, &l->c, l->gains, cold ? 3 : 2, NULL);
        l->gains_valid = 1;
        if (was_flat) clear_state(l);   // starting from flat: nothing to continue
        else {                          // bands that dropped out start from silence if they come back
            int on[MAXB] = {0};
            for (int k = 0; k < l->c.n; k++) on[l->c.slot[k]] = 1;
            for (int s = 0; s < MAXB; s++)
                if (!on[s]) for (int c = 0; c < MAXCH; c++) l->z1[c][s] = l->z2[c][s] = 0;
        }
    }
    if (ch != l->ch || ch_mask != l->mask) {
        clear_state(l); l->ch = ch; l->mask = ch_mask; l->env = 0; l->hold = 0;
        vstate_reset(&l->vs);
        vinyl_layout(l, ch, ch_mask);
    }
    const int vin = l->vc.on;
    if (l->c.n == 0 && l->env == 0 && !vin) return;   // flat, no vinyl and the limiter at rest: untouched (bit-exact)

    size_t need = (size_t)n * ch;
    if (need > l->buf_n) {
        double *nb = realloc(l->buf, need * sizeof(double));
        if (!nb) return;
        l->buf = nb;
        l->buf_n = need;
    }
    double *buf = l->buf;
    for (int c = 0; c < ch; c++) {
        if (fmt == PC_LOUD_FLTP) {
            const float *d = ((float **)data)[c];
            for (int i = 0; i < n; i++) buf[(size_t)i * ch + c] = d[i];
        } else if (fmt == PC_LOUD_FLT) {
            const float *d = ((float **)data)[0];
            for (int i = 0; i < n; i++) buf[(size_t)i * ch + c] = d[(size_t)i * ch + c];
        } else {
            const int32_t *d = ((int32_t **)data)[0];
            for (int i = 0; i < n; i++) buf[(size_t)i * ch + c] = d[(size_t)i * ch + c] / 2147483648.0;
        }
    }
    if (vin)   // the vinyl stage first, then the loudness filters
        for (int i = 0; i < n; i++) vinyl_frame(&l->vs, &l->vc, buf + (size_t)i * ch, ch, l->rate);
    if (l->c.n)
        for (int c = 0; c < ch; c++) {
            double *z1 = l->z1[c], *z2 = l->z2[c];
            for (int i = 0; i < n; i++) buf[(size_t)i * ch + c] = run_cascade(&l->c, z1, z2, buf[(size_t)i * ch + c]);
        }
    // the limiter (both keep_level settings: with the headroom cut it only catches the odd transient)
    const int hold_n = (int)(LIM_HOLD_S * l->rate);
    for (int i = 0; i < n; i++) {
        double *f = buf + (size_t)i * ch, pk = 0;
        for (int c = 0; c < ch; c++) pk = fmax(pk, fabs(f[c]));
        if (pk > LIM_T && pk >= l->env) { l->env = pk; l->hold = hold_n; }
        else if (l->env > 0) {
            if (l->hold > 0) l->hold--;
            else {
                l->env *= l->rel;
                if (l->env <= LIM_T) l->env = 0;    // back to unity gain
            }
            if (pk > LIM_T && pk > l->env) { l->env = pk; l->hold = hold_n; }
        }
        if (l->env > 0) {
            double gn = LIM_T / l->env;
            for (int c = 0; c < ch; c++) f[c] *= gn;
        }
    }
    for (int c = 0; c < ch; c++) {
        if (fmt == PC_LOUD_FLTP) {
            float *d = ((float **)data)[c];
            for (int i = 0; i < n; i++) d[i] = (float)buf[(size_t)i * ch + c];
        } else if (fmt == PC_LOUD_FLT) {
            float *d = ((float **)data)[0];
            for (int i = 0; i < n; i++) d[(size_t)i * ch + c] = (float)buf[(size_t)i * ch + c];
        } else {
            int32_t *d = ((int32_t **)data)[0];
            for (int i = 0; i < n; i++) {
                double y = fmax(-1.0, fmin(1.0, buf[(size_t)i * ch + c])) * 2147483647.0;
                d[(size_t)i * ch + c] = (int32_t)lrint(y);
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
    double g[MAXB] = {0};
    Fit *F = malloc(sizeof(Fit));
    if (!F) return 0;
    fit_init(F, rate, p.treble != 0);
    design(&p, F, rate, &c, g, 4, NULL);
    free(F);
    double w = 2.0 * PI * freq_hz / rate, r = 0, cw = cos(w), c2w = cos(2.0 * w);
    for (int k = 0; k < c.n; k++) r += mag_db(&c.bq[k], cw, c2w);
    return r + 20.0 * log10(c.pre);
}

int pc_loudness_curve(const PCLoudness *in, int rate, int n, double *freq_hz, double *gain_db) {
    if (n < 2 || !freq_hz || !gain_db) return 0;
    if (rate < 8000) rate = 48000;
    PCLoudness s = *in;
    pc_loudness_sanitize(&s);
    Par p = par_from(&s);
    Coeffs c;
    double g[MAXB] = {0};
    Fit *F = malloc(sizeof(Fit));
    if (!F) return 0;
    fit_init(F, rate, p.treble != 0);
    design(&p, F, rate, &c, g, 4, NULL);
    free(F);
    double fhi = fmin(20000.0, 0.49 * rate), pre = 20.0 * log10(c.pre);
    for (int i = 0; i < n; i++) {
        double f = 20.0 * pow(fhi / 20.0, (double)i / (n - 1)), w = 2.0 * PI * f / rate, r = pre;
        double cw = cos(w), c2w = cos(2.0 * w);
        for (int k = 0; k < c.n; k++) r += mag_db(&c.bq[k], cw, c2w);
        freq_hz[i] = f;
        gain_db[i] = c.n ? r : 0.0;
    }
    return n;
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

int pc_vinyl_curve(const PCLoudness *in, int rate, int n, double *freq_hz, double *gain_db) {
    if (n < 2 || !freq_hz || !gain_db) return 0;
    if (rate < 8000) rate = 48000;
    PCLoudness s = *in;
    pc_loudness_sanitize(&s);
    VCoeffs c;
    vinyl_design(&s, rate, &c);
    double fhi = fmin(20000.0, 0.49 * rate);
    for (int i = 0; i < n; i++) {
        double f = 20.0 * pow(fhi / 20.0, (double)i / (n - 1)), r = 0;
        if (c.on) {
            double w = 2.0 * PI * f / rate;
            r = vtone_db(&c, rate, f) + mag_db(&c.rumble, cos(w), cos(2.0 * w));
        }
        freq_hz[i] = f;
        gain_db[i] = r;
    }
    return n;
}
