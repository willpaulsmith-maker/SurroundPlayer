// Headphone virtualiser (see hp_virt.h for the chain and the model).
#include "hp_virt.h"
#include "hp_upmix.h"
#include "hp_brir.h"
#include "pc_vocal.h"

#include <math.h>
#include "hp_thread.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define NIMG 6            // first-order image sources per speaker
#define NTAP (1 + NIMG)   // direct + images
#define NFDN 8
#define MAXSPK 8          // input channels (7.1)
#define FADE 4096         // crossfade between designs (samples; ~85 ms at 48 kHz)
#define SUB 256           // sub-block for parameter ramps
#define NEQ 17            // centre-flattening bands, half an octave apart from 50 Hz

static const double HEAD_A = 0.0875;   // head radius (m)
static const double SOUND_C = 343.0;   // speed of sound (m/s)

// ------------------------------------------------------------------ rooms
typedef struct {
    double W, L, H;        // width (x, left-right), length (y, front-back), height (m)
    double dist;           // listener to each speaker (m)
    double ypos;           // listener's y as a fraction of L
    double absorb;         // wall energy absorption (0..1), same for every surface
    double rt60;           // late reverb decay time (s)
    double wall_lp;        // reflections lose their top above this (Hz, one-pole)
    double damp;           // reverb loop damping (one-pole coefficient: the top decays faster)
    double drr_db;         // late reverb energy against the direct sound at room_pct 100
} Room;

static const Room ROOMS[3] = {
    {4.0, 3.6, 2.5, 1.4, 0.35, 0.30, 0.30, 7000.0, 0.20, -14.0},   // small: a study
    {6.0, 5.0, 2.7, 2.0, 0.35, 0.25, 0.50, 6000.0, 0.25, -11.0},   // medium: a living room
    {14.0, 10.0, 5.0, 3.0, 0.35, 0.18, 1.00, 5000.0, 0.30, -8.0},  // large: a hall
};

// ------------------------------------------------------------------ head model (Brown & Duda 1998)
// theta = angle between the source and the ear's axis (0 = straight at the ear, pi = the far side).
static double head_alpha(double theta) {
    const double amin = 0.1, tmin = 150.0 * M_PI / 180.0;
    return (1.0 + amin / 2.0) + (1.0 - amin / 2.0) * cos(theta / tmin * M_PI);
}
static double head_delay_s(double theta) {   // >= 0: a/c is added so the nearest ear isn't negative
    double t = theta < M_PI / 2 ? -(HEAD_A / SOUND_C) * cos(theta) : (HEAD_A / SOUND_C) * (theta - M_PI / 2);
    return t + HEAD_A / SOUND_C;
}

typedef struct {
    float delay;            // samples (fractional)
    float gain;
    float b0, b1, a1;       // head shadow, first order
    float x1, y1;           // state
} Tap;

typedef struct { double b0, b1, b2, a1, a2; } BQ;

static BQ peak(double f, double fs, double dB, double Q) {
    double A = pow(10.0, dB / 40.0), w0 = 2.0 * M_PI * f / fs, al = sin(w0) / (2.0 * Q), c = cos(w0);
    double a0 = 1.0 + al / A;
    BQ q = {(1.0 + al * A) / a0, (-2.0 * c) / a0, (1.0 - al * A) / a0, (-2.0 * c) / a0, (1.0 - al / A) / a0};
    return q;
}

static BQ highpass2(double f, double fs) {
    double w = 2.0 * M_PI * f / fs, c = cos(w), al = sin(w) / (2.0 * 0.7071), a0 = 1.0 + al;
    BQ q = {(1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0, -2.0 * c / a0, (1 - al) / a0};
    return q;
}

static BQ shelf(int high, double f, double fs, double dB) {   // RBJ shelves, S = 1
    double A = pow(10.0, dB / 40.0), w = 2.0 * M_PI * f / fs, c = cos(w);
    double al = sin(w) / sqrt(2.0), sA = 2.0 * sqrt(A) * al;
    BQ q;
    if (high) {
        double a0 = (A + 1) - (A - 1) * c + sA;
        q.b0 = A * ((A + 1) + (A - 1) * c + sA) / a0;
        q.b1 = -2.0 * A * ((A - 1) + (A + 1) * c) / a0;
        q.b2 = A * ((A + 1) + (A - 1) * c - sA) / a0;
        q.a1 = 2.0 * ((A - 1) - (A + 1) * c) / a0;
        q.a2 = ((A + 1) - (A - 1) * c - sA) / a0;
    } else {
        double a0 = (A + 1) + (A - 1) * c + sA;
        q.b0 = A * ((A + 1) - (A - 1) * c + sA) / a0;
        q.b1 = 2.0 * A * ((A - 1) - (A + 1) * c) / a0;
        q.b2 = A * ((A + 1) - (A - 1) * c - sA) / a0;
        q.a1 = -2.0 * ((A - 1) + (A + 1) * c) / a0;
        q.a2 = ((A + 1) + (A - 1) * c - sA) / a0;
    }
    return q;
}

static inline double bq_run(const BQ *q, double *z, double x) {   // transposed direct form II
    double y = q->b0 * x + z[0];
    z[0] = q->b1 * x - q->a1 * y + z[1];
    z[1] = q->b2 * x - q->a2 * y;
    return y;
}

static double bq_mag_db(const BQ *q, double f, double fs) {
    double w = 2.0 * M_PI * f / fs;
    double c1 = cos(w), s1 = -sin(w), c2 = cos(2 * w), s2 = -sin(2 * w);
    double nr = q->b0 + q->b1 * c1 + q->b2 * c2, ni = q->b1 * s1 + q->b2 * s2;
    double dr = 1 + q->a1 * c1 + q->a2 * c2, di = q->a1 * s1 + q->a2 * s2;
    return 10.0 * log10((nr * nr + ni * ni) / (dr * dr + di * di));
}

// ------------------------------------------------------------------ one design of the virtualiser
// ------------------------------------------------------------------ speakers from the channel layout
// Channel bits as WAVE / FFmpeg: FL 0x1, FR 0x2, FC 0x4, LFE 0x8, BL 0x10, BR 0x20, FLC 0x40, FRC 0x80,
// BC 0x100, SL 0x200, SR 0x400. Channels are interleaved in bit order.
uint64_t hp_default_mask(int ch) {
    switch (ch) {
    case 1: return 0x4;
    case 2: return 0x3;
    case 3: return 0x7;
    case 4: return 0x33;
    case 5: return 0x37;
    case 6: return 0x3F;          // 5.1 (back surrounds, as Android's CHANNEL_OUT_5POINT1)
    case 7: return 0x13F;
    case 8: return 0x63F;         // 7.1
    default: return 0x3;
    }
}

typedef struct {
    int n;                  // speakers (LFE excluded)
    int chan[MAXSPK];       // input channel of each speaker
    double az[MAXSPK];      // azimuth (degrees, + right)
    int lfe;                // input channel of the LFE, -1 if none
    int fl, fr;             // speaker index of front left / right, -1 if none
} Layout;

static Layout layout_of(uint64_t mask, int ch) {
    Layout L;
    memset(&L, 0, sizeof L);
    L.lfe = L.fl = L.fr = -1;
    if (!mask) mask = hp_default_mask(ch);
    int sides = (mask & 0x600) == 0x600, backs = (mask & 0x30) == 0x30;
    int idx = 0;
    for (int b = 0; b < 64 && idx < ch; b++) {
        uint64_t bit = 1ULL << b;
        if (!(mask & bit)) continue;
        int c = idx++;
        double az;
        switch (bit) {
        case 0x1: az = -30; break;
        case 0x2: az = 30; break;
        case 0x4: az = 0; break;
        case 0x8: L.lfe = c; continue;
        case 0x10: az = sides ? -135 : -110; break;
        case 0x20: az = sides ? 135 : 110; break;
        case 0x40: az = -15; break;
        case 0x80: az = 15; break;
        case 0x100: az = 180; break;
        case 0x200: az = backs ? -90 : -110; break;
        case 0x400: az = backs ? 90 : 110; break;
        default: continue;   // heights etc.: not placed
        }
        if (L.n >= MAXSPK) continue;
        if (bit == 0x1) L.fl = L.n;
        if (bit == 0x2) L.fr = L.n;
        L.chan[L.n] = c;
        L.az[L.n] = az;
        L.n++;
    }
    return L;
}

// ------------------------------------------------------------------ one design of the virtualiser
typedef struct {
    int on;                 // 0: no virtualisation (identity for stereo, a standard downmix for more)
    int identity;
    double fs;
    int nch;                // input channels this design expects
    Layout lay;
    float dmL[MAXSPK + 1], dmR[MAXSPK + 1];   // downmix (off) per input channel
    float lfe_gain;
    int mask, wp;
    float *raw[MAXSPK], *lp[MAXSPK];  // per speaker: the input, and a copy with the walls' top-end loss
    float lpz[MAXSPK], lpa;
    Tap tap[MAXSPK][NTAP][2];         // [speaker][direct, images][ear]
    int ntap;                         // 1 = direct only (room level 0)
    // per speaker: an equaliser so every speaker has the front speakers' tone (not for the front pair)
    int pre_on[MAXSPK];
    BQ pre[MAXSPK][NEQ];
    double prez[MAXSPK][NEQ][2];
    float pre_g[MAXSPK];
    float side[MAXSPK];               // into the reverb: -1 left lines, +1 right, 0 both
    // late reverb
    int rev;
    float *fd[NFDN];
    int flen[NFDN], fpos[NFDN];
    float fg[NFDN], fdz[NFDN], fdp;
    int predelay;
    float rev_gain;
    // flatten a centred mono signal (direct + early), and level it
    int neq;
    BQ eq[NEQ];
    double ez[2][NEQ][2];
    BQ rev_hp;              // keeps the reverb out of the deep bass
    double rhz[2][2];
    float out_gain;
    // BRIR model: the set's speakers that are fed, each from a mix of the input channels
    BrirConv *conv;
    int nin;
    float route[BS_SLOTS][MAXSPK + 1];
    float *lfe_buf;         // the LFE, delayed by the convolution's latency
    int lfe_len, lfe_pos;
    int prime;              // samples still to come before the output is real (the convolution's latency)
} Virt;

static void virt_free(Virt *v) {
    if (!v) return;
    for (int s = 0; s < MAXSPK; s++) { free(v->raw[s]); free(v->lp[s]); }
    for (int k = 0; k < NFDN; k++) free(v->fd[k]);
    bconv_free(v->conv);
    free(v->lfe_buf);
    free(v);
}

static void set_tap(Tap *t, double fs, double delay_s, double gain, double theta) {
    double alpha = head_alpha(theta), w0 = SOUND_C / HEAD_A, K = 2.0 * fs;
    // H(s) = (2 w0 + alpha s) / (2 w0 + s), bilinear
    double d = 2 * w0 + K;
    t->b0 = (float)((2 * w0 + alpha * K) / d);
    t->b1 = (float)((2 * w0 - alpha * K) / d);
    t->a1 = (float)((2 * w0 - K) / d);
    t->delay = (float)((delay_s + head_delay_s(theta)) * fs);
    t->gain = (float)gain;
    t->x1 = t->y1 = 0;
}

static double ear_theta(double az, int ear) {   // az: source azimuth (rad, + right); ear 0 left, 1 right
    double e = ear ? M_PI / 2 : -M_PI / 2, d = fabs(az - e);
    while (d > M_PI) d = fabs(d - 2 * M_PI);
    return d;
}

static const signed char HAD8[8][8] = {
    {1, 1, 1, 1, 1, 1, 1, 1},   {1, -1, 1, -1, 1, -1, 1, -1}, {1, 1, -1, -1, 1, 1, -1, -1}, {1, -1, -1, 1, 1, -1, -1, 1},
    {1, 1, 1, 1, -1, -1, -1, -1}, {1, -1, 1, -1, -1, 1, -1, 1}, {1, 1, -1, -1, -1, -1, 1, 1}, {1, -1, -1, 1, -1, 1, 1, -1}};

static inline void fdn_step(Virt *v, float inL, float inR, float *oL, float *oR) {
    float y[NFDN], d[NFDN];
    for (int k = 0; k < NFDN; k++) {
        y[k] = v->fd[k][v->fpos[k]];
        v->fdz[k] = (1.0f - v->fdp) * y[k] + v->fdp * v->fdz[k];
        d[k] = v->fdz[k];
    }
    // fast Hadamard (8): three butterfly stages, then 1/sqrt(8)
    for (int h = 1; h < NFDN; h <<= 1)
        for (int i = 0; i < NFDN; i += h << 1)
            for (int j = i; j < i + h; j++) {
                float a = d[j], b = d[j + h];
                d[j] = a + b;
                d[j + h] = a - b;
            }
    const float nrm = 0.35355339f;
    float l = 0, r = 0;
    for (int k = 0; k < NFDN; k++) {
        v->fd[k][v->fpos[k]] = v->fg[k] * d[k] * nrm + (k < NFDN / 2 ? inL : inR);
        if (++v->fpos[k] >= v->flen[k]) v->fpos[k] = 0;
        l += HAD8[1][k] * y[k];
        r += HAD8[2][k] * y[k];
    }
    *oL = l * nrm;
    *oR = r * nrm;
}

// The complex response (direct + early) of speaker sp at an ear, at angular frequency w.
static void ear_resp(const Virt *v, int sp, int ear, double w, double *ore, double *oim) {
    double pr = 1 - (1 - v->lpa) * cos(w), pi = (1 - v->lpa) * sin(w);
    double lpr = v->lpa * pr / (pr * pr + pi * pi), lpi = -v->lpa * pi / (pr * pr + pi * pi);
    double re = 0, im = 0;
    for (int i = 0; i < v->ntap; i++) {
        const Tap *t = &v->tap[sp][i][ear];
        double nr = t->b0 + t->b1 * cos(w), ni = -t->b1 * sin(w);
        double dr = 1 + t->a1 * cos(w), di = -t->a1 * sin(w);
        double hr = (nr * dr + ni * di) / (dr * dr + di * di), hi = (ni * dr - nr * di) / (dr * dr + di * di);
        if (i > 0) { double a = hr * lpr - hi * lpi; hi = hr * lpi + hi * lpr; hr = a; }
        double ph = -w * t->delay;
        re += t->gain * (hr * cos(ph) - hi * sin(ph));
        im += t->gain * (hr * sin(ph) + hi * cos(ph));
    }
    *ore = re;
    *oim = im;
}

// The fitting grid: 40 Hz up, 1/36 octave; the equaliser bands, half an octave apart from 50 Hz.
enum { NG = 360 };
static double grid_f(int g) { return 40.0 * pow(2.0, g / 36.0); }

static void smooth_third(const double *db, double *out, double fs, double *mid) {
    double m = 0;
    int nm = 0;
    for (int g = 0; g < NG; g++) {
        double e = 0;
        int k = 0;
        for (int h = g - 6; h <= g + 6; h++)
            if (h >= 0 && h < NG && grid_f(h) < 0.45 * fs) { e += pow(10.0, db[h] / 10.0); k++; }
        out[g] = k ? 10 * log10(e / k) : 0;
        if (grid_f(g) >= 200 && grid_f(g) <= 800) { m += out[g]; nm++; }
    }
    *mid = m / nm;
}

// NEQ peaking bands whose sum follows want_db (dB on the grid; 0 = no change), by rounds of correction.
static void fit_bands(const double *want_db, double fs, BQ *eq) {
    double eg[NEQ], ef[NEQ];
    int eidx[NEQ];
    for (int k = 0; k < NEQ; k++) {
        ef[k] = 50.0 * pow(2.0, k / 2.0);
        eg[k] = 0;
        eidx[k] = (int)lround(36.0 * log2(ef[k] / 40.0));
        if (ef[k] >= 0.42 * fs) ef[k] = 0;   // above what this rate can carry: unused
    }
    for (int round = 0; round < 8; round++)
        for (int k = 0; k < NEQ; k++) {
            if (ef[k] == 0) continue;
            double tot = -want_db[eidx[k]];
            for (int j = 0; j < NEQ; j++)
                if (ef[j] > 0) { BQ q = peak(ef[j], fs, eg[j], 2.13); tot += bq_mag_db(&q, ef[k], fs); }
            eg[k] -= 0.7 * tot;
            if (eg[k] > 8) eg[k] = 8;
            if (eg[k] < -8) eg[k] = -8;
        }
    for (int k = 0; k < NEQ; k++) eq[k] = ef[k] > 0 ? peak(ef[k], fs, eg[k], 2.13) : peak(1000.0, fs, 0.0, 1.0);
}

static double az_dist(double a, double b) {
    double d = fabs(a - b);
    while (d > 180) d = fabs(d - 360);
    return d;
}

// The BRIR design: route each speaker of the layout to the set's nearest speaker(s), cut the room to room_pct, level
// (and maybe equalise) the result for a centred mono signal, and build the convolution.
static int virt_design_brir(Virt *v, double fs, const HPSettings *s, const BrirSet *bs) {
    int used[BS_SLOTS] = {0}, slot_in[BS_SLOTS];
    float g[BS_SLOTS][MAXSPK + 1];
    memset(g, 0, sizeof g);
    for (int sp = 0; sp < v->lay.n; sp++) {
        double az = v->lay.az[sp];
        int c = v->lay.chan[sp];
        if (fabs(az) < 1 && !bs->have[BS_FC]) {   // no centre speaker in the set: a phantom centre
            g[BS_FL][c] += 0.7071f;
            g[BS_FR][c] += 0.7071f;
            continue;
        }
        double best = 1e9;
        for (int k = 0; k < BS_SLOTS; k++)
            if (k != BS_LFE && bs->have[k] && az_dist(az, BS_AZ[k]) < best) best = az_dist(az, BS_AZ[k]);
        int nrst[BS_SLOTS], nn = 0;
        for (int k = 0; k < BS_SLOTS; k++)
            if (k != BS_LFE && bs->have[k] && az_dist(az, BS_AZ[k]) <= best + 1) nrst[nn++] = k;
        for (int i = 0; i < nn; i++) g[nrst[i]][c] += (float)(1.0 / sqrt((double)nn));
    }
    int nin = 0;
    for (int k = 0; k < BS_SLOTS; k++) {
        float e = 0;
        for (int c = 0; c <= MAXSPK; c++) e += fabsf(g[k][c]);
        if (e > 0) { used[k] = 1; slot_in[k] = nin; memcpy(v->route[nin], g[k], sizeof g[k]); nin++; }
    }
    if (!nin) return 0;
    v->nin = nin;
    // the room: everything after the first 2.5 ms of each speaker (from its earlier ear's onset), scaled
    double lvl = (s->room_pct < 0 ? 0 : s->room_pct > 100 ? 100 : s->room_pct) / 100.0;
    int len = bs->len;
    float *irs[2 * BS_SLOTS];
    memset(irs, 0, sizeof irs);
    float *cen[2] = {calloc(len, sizeof(float)), calloc(len, sizeof(float))};
    int ok = cen[0] && cen[1];
    for (int k = 0; k < BS_SLOTS && ok; k++) {
        if (!used[k] && k != BS_FL && k != BS_FR) continue;
        float pk = 0;
        for (int e = 0; e < 2; e++)
            for (int i = 0; i < len; i++) if (fabsf(bs->ir[k][e][i]) > pk) pk = fabsf(bs->ir[k][e][i]);
        int on = len;
        for (int e = 0; e < 2; e++)
            for (int i = 0; i < len; i++) if (fabsf(bs->ir[k][e][i]) > 0.1f * pk) { if (i < on) on = i; break; }
        int d0 = on + (int)(0.0025 * fs), d1 = d0 + (int)(0.001 * fs);
        for (int e = 0; e < 2; e++) {
            float *h = malloc(sizeof(float) * len);
            if (!h) { ok = 0; break; }
            for (int i = 0; i < len; i++) {
                double w = i < d0 ? 1.0 : i >= d1 ? 0.0 : 0.5 + 0.5 * cos(M_PI * (i - d0) / (double)(d1 - d0));
                h[i] = (float)(bs->ir[k][e][i] * (w + lvl * (1.0 - w)));
            }
            if (k == BS_FL || k == BS_FR)
                for (int i = 0; i < len; i++) cen[e][i] += h[i];
            if (used[k]) irs[2 * slot_in[k] + e] = h;
            else free(h);
        }
    }
    // level (and the equaliser): the front pair together, power over the two ears, on the fitting grid
    if (ok) {
        int nf = 1;
        while (nf < len || nf < (int)(fs / 0.8)) nf <<= 1;
        RFFT *f = rfft_create(nf);
        float *x = calloc(nf, sizeof(float)), *re = malloc(sizeof(float) * (nf / 2 + 1)),
              *im = malloc(sizeof(float) * (nf / 2 + 1));
        double *pw = calloc(nf / 2 + 1, sizeof(double));
        ok = f && x && re && im && pw;
        for (int e = 0; e < 2 && ok; e++) {
            memcpy(x, cen[e], sizeof(float) * len);
            rfft_fwd(f, x, re, im);
            for (int k = 0; k <= nf / 2; k++) pw[k] += 0.5 * ((double)re[k] * re[k] + (double)im[k] * im[k]);
        }
        if (ok) {
            static double raw_db[NG], sm[NG], want[NG];
            double bin = fs / nf;
            for (int gi = 0; gi < NG; gi++) {
                double fr = grid_f(gi);
                if (fr >= 0.45 * fs) { raw_db[gi] = raw_db[gi > 0 ? gi - 1 : 0]; continue; }
                int a = (int)floor(fr * pow(2.0, -1.0 / 72) / bin), b = (int)ceil(fr * pow(2.0, 1.0 / 72) / bin);
                if (b > nf / 2) b = nf / 2;
                double e = 0;
                int n = 0;
                for (int k = a; k <= b; k++) { e += pw[k]; n++; }
                raw_db[gi] = 10 * log10((n ? e / n : pw[(int)lround(fr / bin)]) + 1e-20);
            }
            double mid;
            smooth_third(raw_db, sm, fs, &mid);
            v->out_gain = (float)pow(10.0, -mid / 20.0);
            if (s->brir_eq) {
                for (int gi = 0; gi < NG; gi++) want[gi] = mid - sm[gi];
                fit_bands(want, fs, v->eq);
                v->neq = NEQ;
            }
        }
        rfft_free(f);
        free(x); free(re); free(im); free(pw);
    }
    free(cen[0]);
    free(cen[1]);
    int block = fs > 50000 ? 2048 : 1024;
    if (ok) v->conv = bconv_create(nin, block, len, (const float *const *)irs);
    for (int k = 0; k < 2 * BS_SLOTS; k++) free(irs[k]);
    if (!ok || !v->conv) return 0;
    v->lfe_len = block;
    v->lfe_buf = calloc(block, sizeof(float));
    if (!v->lfe_buf) return 0;
    v->prime = block;
    return 1;
}

static Virt *virt_design(double fs, const HPSettings *s, uint64_t mask, int nch, const BrirSet *bs) {
    Virt *v = calloc(1, sizeof(Virt));
    if (!v) return NULL;
    v->fs = fs;
    v->nch = nch;
    v->lay = layout_of(mask, nch);
    v->lfe_gain = 0.7071f;
    v->on = s->virt != 0 && v->lay.n > 0;
    if (!v->on) {
        // no virtualisation: plain stereo, or a standard downmix (centre and surrounds at -3 dB)
        v->identity = nch == 2 && v->lay.fl == 0 && v->lay.fr == 1;
        for (int k = 0; k < v->lay.n; k++) {
            double az = v->lay.az[k];
            int c = v->lay.chan[k];
            if (az < -1) v->dmL[c] = k == v->lay.fl ? 1.0f : 0.7071f;
            else if (az > 1) v->dmR[c] = k == v->lay.fr ? 1.0f : 0.7071f;
            else { v->dmL[c] = v->dmR[c] = 0.7071f; }
            if (fabs(az) >= 179) v->dmL[c] = v->dmR[c] = 0.5f;
        }
        if (v->lay.lfe >= 0) v->dmL[v->lay.lfe] = v->dmR[v->lay.lfe] = v->lfe_gain;
        if (nch == 1 && v->lay.n == 1) v->dmL[0] = v->dmR[0] = 1.0f;   // mono: both ears
        return v;
    }
    if (s->model == 1 && bs) {
        if (virt_design_brir(v, fs, s, bs)) return v;
        // couldn't (memory): the modelled room
        bconv_free(v->conv);
        v->conv = NULL;
        free(v->lfe_buf);
        v->lfe_buf = NULL;
        v->neq = 0;
        v->prime = 0;
    }
    const Room *R = &ROOMS[s->room < 0 ? 0 : s->room > 2 ? 2 : s->room];
    double lvl = (s->room_pct < 0 ? 0 : s->room_pct > 100 ? 100 : s->room_pct) / 100.0;

    int size = 1;
    while (size < (int)(0.25 * fs)) size <<= 1;
    v->mask = size - 1;
    for (int k = 0; k < v->lay.n; k++) {
        v->raw[k] = calloc(size, sizeof(float));
        v->lp[k] = calloc(size, sizeof(float));
        if (!v->raw[k] || !v->lp[k]) { virt_free(v); return NULL; }
    }
    v->lpa = (float)(1.0 - exp(-2.0 * M_PI * R->wall_lp / fs));

    // geometry: the listener, and each speaker at the same distance, at ear height (1.2 m), kept inside the room
    double lx = R->W / 2, ly = R->L * R->ypos, lz = 1.2;
    double maxdel = 0;
    v->ntap = lvl > 0 ? NTAP : 1;
    double refl = sqrt(1.0 - R->absorb) * lvl;
    for (int sp = 0; sp < v->lay.n; sp++) {
        double az = v->lay.az[sp] * M_PI / 180.0;
        double d = R->dist;
        double maxd_y = sin(az) == 0 && cos(az) < 0 ? ly - 0.3 : 1e9;   // straight behind
        if (cos(az) < 0) maxd_y = (ly - 0.3) / -cos(az);
        double maxd_x = fabs(sin(az)) > 1e-6 ? (R->W / 2 - 0.3) / fabs(sin(az)) : 1e9;
        if (d > maxd_y) d = maxd_y;
        if (d > maxd_x) d = maxd_x;
        double sx = lx + d * sin(az), sy = ly + d * cos(az), sz = lz;
        double img[NTAP][3] = {{sx, sy, sz},
                               {-sx, sy, sz}, {2 * R->W - sx, sy, sz},
                               {sx, -sy, sz}, {sx, 2 * R->L - sy, sz},
                               {sx, sy, -sz}, {sx, sy, 2 * R->H - sz}};
        for (int i = 0; i < NTAP; i++) {
            double vx = img[i][0] - lx, vy = img[i][1] - ly, vz = img[i][2] - lz;
            double r = sqrt(vx * vx + vy * vy + vz * vz);
            double iaz = atan2(vx, vy);
            double del = (r - d) / SOUND_C;
            // every direct sound at the same level as the front speakers' (as if equally far away)
            double g = i == 0 ? 1.0 : (d / r) * refl;
            if (i > 0 && del > maxdel) maxdel = del;
            for (int e = 0; e < 2; e++) set_tap(&v->tap[sp][i][e], fs, del, g, ear_theta(iaz, e));
        }
        v->side[sp] = v->lay.az[sp] < -5 ? -1.0f : v->lay.az[sp] > 5 ? 1.0f : 0.0f;
    }

    // 1. the output equaliser: a centred mono signal from the front pair (or the only speaker) comes out flat
    static double raw_db[NG], sm[NG], want[NG];
    int a = v->lay.fl >= 0 && v->lay.fr >= 0 ? v->lay.fl : 0, b = v->lay.fl >= 0 && v->lay.fr >= 0 ? v->lay.fr : -1;
    for (int g = 0; g < NG; g++) {
        double f = grid_f(g);
        if (f >= 0.45 * fs) { raw_db[g] = raw_db[g > 0 ? g - 1 : 0]; continue; }
        double w = 2 * M_PI * f / fs, re, im, r2, i2;
        ear_resp(v, a, 0, w, &re, &im);
        if (b >= 0) { ear_resp(v, b, 0, w, &r2, &i2); re += r2; im += i2; }
        raw_db[g] = 10 * log10(re * re + im * im + 1e-20);
    }
    double mid;
    smooth_third(raw_db, sm, fs, &mid);
    for (int g = 0; g < NG; g++) want[g] = mid - sm[g];
    v->neq = NEQ;
    fit_bands(want, fs, v->eq);
    v->out_gain = (float)pow(10.0, -mid / 20.0);
    v->rev_hp = highpass2(160.0, fs);

    // 2. every other speaker's tone:
    //    * a centre speaker (straight ahead): at each ear, the front pair's phantom centre 3 dB down (in a 5.1
    //      mix a centre voice at X sounds like the pair at X/sqrt(2) each);
    //    * the others: the front left speaker's tone at the two ears together (power).
    static double ref[NG], ps[NG], tmp[NG];
    double refmid;
    int rs = v->lay.fl >= 0 ? v->lay.fl : 0, pair = v->lay.fl >= 0 && v->lay.fr >= 0;
    for (int pass = 0; pass <= v->lay.n; pass++) {
        int sp = pass == 0 ? rs : pass - 1;
        if (pass > 0 && (sp == v->lay.fl || sp == v->lay.fr || sp == rs)) continue;
        int centre = pass > 0 && pair && fabs(v->lay.az[sp]) < 1;
        for (int g = 0; g < NG; g++) {
            double f = grid_f(g);
            if (f >= 0.45 * fs) { tmp[g] = tmp[g > 0 ? g - 1 : 0]; continue; }
            double w = 2 * M_PI * f / fs, re, im, r2 = 0, i2 = 0;
            ear_resp(v, sp, 0, w, &re, &im);
            if (!centre) ear_resp(v, sp, 1, w, &r2, &i2);
            tmp[g] = 10 * log10(re * re + im * im + r2 * r2 + i2 * i2 + 1e-20);
        }
        if (pass == 0) { smooth_third(tmp, ref, fs, &refmid); continue; }
        double pm;
        smooth_third(tmp, ps, fs, &pm);
        const double *tgt = centre ? sm : ref;
        double tmid = centre ? mid - 3.0 : refmid, toff = centre ? -3.0 : 0.0;
        for (int g = 0; g < NG; g++) want[g] = (tgt[g] + toff - tmid) - (ps[g] - pm);
        fit_bands(want, fs, v->pre[sp]);
        v->pre_g[sp] = (float)pow(10.0, (tmid - pm) / 20.0);
        v->pre_on[sp] = 1;
    }

    // late reverb
    if (lvl > 0) {
        double V = R->W * R->L * R->H, S = 2 * (R->W * R->L + R->W * R->H + R->L * R->H);
        double mfp = 4 * V / S, base = 2.2 * mfp / SOUND_C * fs;
        static const double MULT[NFDN] = {1.00, 1.13, 1.27, 1.41, 1.55, 1.69, 1.83, 1.97};
        static const int ADD[NFDN] = {0, 7, 17, 29, 41, 53, 67, 79};
        for (int k = 0; k < NFDN; k++) {
            v->flen[k] = ((int)(base * MULT[k]) + ADD[k]) | 1;
            v->fd[k] = calloc(v->flen[k], sizeof(float));
            if (!v->fd[k]) { virt_free(v); return NULL; }
            v->fg[k] = (float)pow(10.0, -3.0 * v->flen[k] / (fs * R->rt60));
        }
        v->fdp = (float)R->damp;
        v->predelay = (int)(maxdel * fs);
        if (v->predelay > v->mask - 16) v->predelay = v->mask - 16;
        // calibrate: energy of the output for a unit impulse into the left inputs
        double e = 0;
        int n = (int)(1.5 * R->rt60 * fs);
        for (int i = 0; i < n; i++) {
            float l, r;
            fdn_step(v, i == 0 ? 1.0f : 0.0f, 0.0f, &l, &r);
            e += (double)l * l + (double)r * r;
        }
        for (int k = 0; k < NFDN; k++) { memset(v->fd[k], 0, v->flen[k] * sizeof(float)); v->fpos[k] = 0; v->fdz[k] = 0; }
        // direct energy of one speaker at the two ears (after levelling): ~2 out_gain^2 in the mids
        double direct = 2.0 * v->out_gain * v->out_gain;
        double want_e = pow(10.0, R->drr_db / 10.0) * lvl * lvl * direct;
        v->rev_gain = e > 0 ? (float)sqrt(want_e / e) : 0;
        v->rev = 1;
    }
    return v;
}

static inline float rd(const float *buf, int mask, int wp, float delay) {
    float p = (float)wp - delay;
    int i = (int)floorf(p);
    float f = p - (float)i;
    float a = buf[i & mask], b = buf[(i + 1) & mask];
    return a + f * (b - a);
}

// x: one frame of the input (nch channels, interleaved order)
static inline void virt_run(Virt *v, const float *x, int nch, float *ol, float *or_) {
    if (!v->on) {
        if (v->identity) { *ol = x[0]; *or_ = x[1]; return; }
        float l = 0, r = 0;
        for (int c = 0; c < nch && c < MAXSPK + 1; c++) { l += v->dmL[c] * x[c]; r += v->dmR[c] * x[c]; }
        *ol = l;
        *or_ = r;
        return;
    }
    if (v->conv) {
        float ins[BS_SLOTS], o2[2];
        int nc = nch < MAXSPK + 1 ? nch : MAXSPK + 1;
        for (int j = 0; j < v->nin; j++) {
            float a = 0;
            for (int c = 0; c < nc; c++) a += v->route[j][c] * x[c];
            ins[j] = a;
        }
        bconv_push(v->conv, ins, o2);
        for (int k = 0; k < v->neq; k++) {
            o2[0] = (float)bq_run(&v->eq[k], v->ez[0][k], o2[0]);
            o2[1] = (float)bq_run(&v->eq[k], v->ez[1][k], o2[1]);
        }
        float lfe = v->lfe_buf[v->lfe_pos];
        v->lfe_buf[v->lfe_pos] = v->lay.lfe >= 0 && v->lay.lfe < nch ? v->lfe_gain * x[v->lay.lfe] : 0.0f;
        if (++v->lfe_pos >= v->lfe_len) v->lfe_pos = 0;
        if (v->prime > 0) v->prime--;
        *ol = o2[0] * v->out_gain + lfe;
        *or_ = o2[1] * v->out_gain + lfe;
        return;
    }
    int wp = v->wp;
    for (int s = 0; s < v->lay.n; s++) {
        int c = v->lay.chan[s];
        float in = c < nch ? x[c] : 0.0f;
        if (v->pre_on[s]) {
            double y = in * v->pre_g[s];
            for (int k = 0; k < NEQ; k++) y = bq_run(&v->pre[s][k], v->prez[s][k], y);
            in = (float)y;
        }
        v->raw[s][wp] = in;
        v->lpz[s] += v->lpa * (in - v->lpz[s]);
        v->lp[s][wp] = v->lpz[s];
    }
    float out[2] = {0, 0};
    for (int s = 0; s < v->lay.n; s++)
        for (int i = 0; i < v->ntap; i++) {
            const float *buf = i ? v->lp[s] : v->raw[s];
            for (int e = 0; e < 2; e++) {
                Tap *t = &v->tap[s][i][e];
                float in = rd(buf, v->mask, wp, t->delay);
                float y = t->b0 * in + t->b1 * t->x1 - t->a1 * t->y1;
                t->x1 = in;
                t->y1 = y;
                out[e] += t->gain * y;
            }
        }
    if (v->rev) {
        float il = 0, ir = 0;
        int rp = (wp - v->predelay) & v->mask;
        for (int s = 0; s < v->lay.n; s++) {
            float q = v->lp[s][rp];
            if (v->side[s] < 0) il += q;
            else if (v->side[s] > 0) ir += q;
            else { il += 0.7071f * q; ir += 0.7071f * q; }
        }
        il = (float)bq_run(&v->rev_hp, v->rhz[0], il);
        ir = (float)bq_run(&v->rev_hp, v->rhz[1], ir);
        float rl, rr;
        fdn_step(v, il, ir, &rl, &rr);
        out[0] += v->rev_gain * rl / v->out_gain;   // the reverb is calibrated after levelling
        out[1] += v->rev_gain * rr / v->out_gain;
    }
    v->wp = (wp + 1) & v->mask;
    for (int k = 0; k < v->neq; k++) {
        out[0] = (float)bq_run(&v->eq[k], v->ez[0][k], out[0]);
        out[1] = (float)bq_run(&v->eq[k], v->ez[1][k], out[1]);
    }
    float lfe = v->lay.lfe >= 0 && v->lay.lfe < nch ? v->lfe_gain * x[v->lay.lfe] : 0.0f;
    *ol = out[0] * v->out_gain + lfe;
    *or_ = out[1] * v->out_gain + lfe;
}

// ------------------------------------------------------------------ the chain
struct HPChain {
    double fs;
    pthread_mutex_t lock;
    // pending (from hp_set)
    int have_pending;
    HPSettings pend;
    PCLoudness pend_loud;
    Virt *pend_virt;        // a new design, made by hp_set's thread
    // running
    HPSettings cur;
    int have_cur;
    uint64_t mask;          // the input layout the designs are for
    int nch;
    PCLoud *vinyl, *loud;   // two pc_loudness instances: Vinyl before the room, loudness after
    PCVocal *vocal;         // vocal enhancement, after the pre-gain
    float voc_amt;          // 0..2
    int voc_duck;           // turn the rest down under the voice
    Virt *v, *vnext;
    int fade;
    float bass_now, bass_want;
    float pre_now, pre_want;   // pre-gain (linear), ramped over each sub-block
    BQ bass;
    double bz[MAXSPK + 1][2];
    float scratch[SUB * 16];
    float lim_g;
    int lim_hold;
    float lim_rel;
    float peak;
    int limited;
    int surround_seen;      // sound on a channel other than front left / right since the last hp_surround_seen()
    // stereo upmix (hp_upmix.c)
    HPUpmix *up;
    int up_mode, up_virt;   // applied settings
    int up_on;              // the upmixer is running (reset when it stops)
    int up_state;           // for hp_upmix_state
    float up_w;             // weight of the upmix against the input (multichannel input carrying stereo), ramped
    long front_only;        // samples since anything sounded outside front left / right
    float stereo[SUB * 2], up6[SUB * 6], q[SUB * 16];
    BrirSet *brir;          // the BRIR set (under lock; designs hold a reference while they use it)
};

static BrirSet *get_brir(HPChain *c) {   // under c->lock
    brir_ref(c->brir);
    return c->brir;
}

HPChain *hp_create(int rate) {
    HPChain *c = calloc(1, sizeof(HPChain));
    if (!c) return NULL;
    c->fs = rate > 8000 ? rate : 48000;
    pthread_mutex_init(&c->lock, NULL);
    c->vinyl = pc_loud_create((int)c->fs);
    c->loud = pc_loud_create((int)c->fs);
    c->vocal = pc_vocal_create((int)c->fs);
    c->voc_duck = 1;
    c->up = hp_upmix_create((int)c->fs);
    c->front_only = (long)c->fs;          // stereo until something sounds outside the front pair
    HPSettings off = {0, 1, 70, 0, 0, 1};
    c->mask = 0x3;
    c->nch = 2;
    c->v = virt_design(c->fs, &off, c->mask, c->nch, NULL);
    c->cur = off;
    c->lim_g = 1.0f;
    c->pre_now = c->pre_want = 1.0f;
    c->lim_rel = (float)exp(-1.0 / (0.25 * c->fs));
    c->bass = shelf(0, 100.0, c->fs, 0.0);
    return c;
}

void hp_free(HPChain *c) {
    if (!c) return;
    pc_loud_free(&c->vinyl);
    pc_loud_free(&c->loud);
    pc_vocal_free(&c->vocal);
    hp_upmix_free(c->up);
    virt_free(c->v);
    virt_free(c->vnext);
    virt_free(c->pend_virt);
    brir_unref(c->brir);
    pthread_mutex_destroy(&c->lock);
    free(c);
}

void hp_set(HPChain *c, const HPSettings *s, const PCLoudness *l) {
    if (!c) return;
    HPSettings n = *s;
    if (n.room < 0) n.room = 0;
    if (n.room > 2) n.room = 2;
    if (n.room_pct < 0) n.room_pct = 0;
    if (n.room_pct > 100) n.room_pct = 100;
    if (!(n.bass_db >= -12)) n.bass_db = n.bass_db > 12 ? 12 : (n.bass_db == n.bass_db ? -12 : 0);
    if (n.bass_db > 12) n.bass_db = 12;
    n.model = n.model == 1;
    n.brir_eq = n.brir_eq != 0;
    pthread_mutex_lock(&c->lock);
    int redesign = !c->have_cur || n.virt != c->cur.virt ||
                   (n.virt && (n.room != c->cur.room || n.room_pct != c->cur.room_pct || n.model != c->cur.model ||
                               (n.model && n.brir_eq != c->cur.brir_eq)));
    uint64_t mask = c->mask;
    int nch = c->nch;
    BrirSet *bs = redesign ? get_brir(c) : NULL;
    pthread_mutex_unlock(&c->lock);
    Virt *nv = redesign ? virt_design(c->fs, &n, mask, nch, bs) : NULL;   // outside the lock: it takes a few ms
    brir_unref(bs);
    pthread_mutex_lock(&c->lock);
    c->pend = n;
    c->pend_loud = *l;
    if (nv) {
        if (nv->nch == c->nch) { virt_free(c->pend_virt); c->pend_virt = nv; }
        else virt_free(nv);   // the layout changed meanwhile: hp_process redesigns
    }
    c->cur = n;              // what hp_set compares against next time
    c->have_cur = 1;
    c->have_pending = 1;
    pthread_mutex_unlock(&c->lock);
}

static void apply_pending(HPChain *c) {
    if (pthread_mutex_trylock(&c->lock) != 0) return;
    if (c->have_pending) {
        c->have_pending = 0;
        PCLoudness a = c->pend_loud, b = c->pend_loud;
        // Vinyl instance: vinyl only; loudness instance: everything but vinyl
        a.enabled = 0;
        b.vinyl = 0;
        pc_loudness_sanitize(&a);
        pc_loudness_sanitize(&b);
        pc_loud_set(c->vinyl, &a);
        pc_loud_set(c->loud, &b);
        c->bass_want = c->pend.bass_db;
        float pd = c->pend.pre_db < -12 ? -12 : c->pend.pre_db > 0 ? 0 : c->pend.pre_db;
        c->pre_want = pd == pd ? powf(10.0f, pd / 20.0f) : 1.0f;
        int vp = c->pend.vocal_pct;
        c->voc_amt = vp <= 0 ? 0.0f : vp >= 200 ? 2.0f : vp / 100.0f;
        c->voc_duck = c->pend.vocal_duck != 0;
        int um = c->pend.upmix;
        c->up_mode = um >= HP_UPMIX_MUSIC && um <= HP_UPMIX_CUSTOM ? um : 0;
        c->up_virt = c->pend.virt != 0;
        if (c->up_mode) hp_upmix_set(c->up, c->up_mode, c->pend.up_trim_db, &c->pend.up_custom);
    }
    if (c->pend_virt && !c->vnext) {   // start a crossfade to the new design
        c->vnext = c->pend_virt;
        c->pend_virt = NULL;
        c->fade = 0;
    }
    pthread_mutex_unlock(&c->lock);
}

// A new input layout: design for it now (in this thread; it's rare) and crossfade to it.
static void relayout(HPChain *c, int nch, uint64_t mask) {
    pthread_mutex_lock(&c->lock);
    c->nch = nch;
    c->mask = mask;
    HPSettings s = c->cur;
    virt_free(c->pend_virt);
    c->pend_virt = NULL;
    BrirSet *bs = get_brir(c);
    pthread_mutex_unlock(&c->lock);
    Virt *nv = virt_design(c->fs, &s, mask, nch, bs);
    brir_unref(bs);
    if (!nv) return;
    // the running designs expect the old channel count: switch at once (a layout change comes with a new stream)
    virt_free(c->v);
    virt_free(c->vnext);
    c->v = nv;
    c->vnext = NULL;
    memset(c->bz, 0, sizeof c->bz);
    pc_loud_reset(c->vinyl);
    pc_vocal_reset(c->vocal);
}

void hp_process_mc(HPChain *c, const float *in, int nch, uint64_t mask, float *out, int frames) {
    if (!c || frames <= 0 || nch < 1 || nch > 16) return;
    if (!mask) mask = hp_default_mask(nch);
    apply_pending(c);
    // The upmix needs a 5.1 layout behind it: stereo (or mono) in becomes 5.1; 5.1 / 7.1 in keeps its layout and the
    // upmix replaces the stream's channels while it carries only front left / right.
    int want = c->up_mode && c->up_virt && c->up && (nch <= 2 || ((nch == 6 || nch == 8) && (mask & 0x3F) == 0x3F));
    int vn = want && nch <= 2 ? 6 : nch;
    uint64_t vmask = want && nch <= 2 ? hp_default_mask(6) : mask;
    if (vn != c->nch || vmask != c->mask) relayout(c, vn, vmask);
    if (!want && c->up_on) { hp_upmix_reset(c->up); c->up_on = 0; c->up_w = 0; }
    c->up_state = 0;
    for (int off = 0; off < frames; off += SUB) {
        int n = frames - off < SUB ? frames - off : SUB;
        float *p = c->scratch;
        memcpy(p, in + (size_t)nch * off, sizeof(float) * nch * n);
        // 0. pre-gain, a linear ramp across the sub-block when it changes
        if (c->pre_now != c->pre_want || c->pre_now != 1.0f) {
            float g0 = c->pre_now, dg = (c->pre_want - g0) / n;
            for (int i = 0; i < n; i++) {
                float g = g0 + dg * (i + 1);
                for (int k = 0; k < nch; k++) p[nch * i + k] *= g;
            }
            c->pre_now = c->pre_want;
        }
        // 0b. vocal enhancement (ramps itself in and out; a bit-exact bypass at 0)
        {
            void *d[1] = {p};
            pc_vocal_set_duck(c->vocal, c->voc_duck);
            pc_vocal_process(c->vocal, d, n, nch, PC_VOCAL_FLT, mask, c->voc_amt);
        }
        float *o = out + 2 * off;
        // surround content? (anything outside front left / right)
        int other = 0;
        if (nch > 2)
            for (int i = 0; i < n * nch && !other; i++)
                if (i % nch >= 2 && fabsf(p[i]) > 1e-4f) other = 1;
        if (other) c->surround_seen = 1;
        c->front_only = other ? 0 : c->front_only + n;
        // 0c. stereo upmix
        if (want) {
            float *st = c->stereo, *u6 = c->up6;
            for (int i = 0; i < n; i++) {
                st[2 * i] = p[nch * i];
                st[2 * i + 1] = nch == 1 ? p[i] : p[nch * i + 1];
            }
            hp_upmix_run(c->up, st, n, u6);
            c->up_on = 1;
            if (nch <= 2) {
                memcpy(c->q, u6, sizeof(float) * 6 * n);
                c->up_w = 1;
            } else {
                // a 5.1 / 7.1 stream: the upmix while it carries stereo (front left / right only for 1 s), the
                // stream itself once anything else sounds; crossfaded over 2048 samples
                float target = c->front_only >= (long)c->fs ? 1.0f : 0.0f, step = 1.0f / 2048;
                float *q = c->q;
                for (int i = 0; i < n; i++) {
                    c->up_w += c->up_w < target ? fminf(step, target - c->up_w) : -fminf(step, c->up_w - target);
                    float w = c->up_w;
                    for (int k = 0; k < nch; k++) {
                        float x = p[nch * i + k];
                        q[nch * i + k] = k < 6 ? x + w * (u6[6 * i + k] - x) : (1 - w) * x;
                    }
                }
            }
            p = c->q;
            c->up_state = c->up_w > 0.5f ? 1 : 2;
        }
        // 1. Vinyl feel (pc_loud ramps it in and out, and is a bit-exact bypass while off)
        {
            void *d[1] = {p};
            pc_loud_process(c->vinyl, d, n, vn, PC_LOUD_FLT, vmask);
        }
        // 2. bass shelf, ramped 0.1 dB per sub-block
        if (c->bass_now != c->bass_want) {
            float d = c->bass_want - c->bass_now;
            c->bass_now += d > 0.1f ? 0.1f : d < -0.1f ? -0.1f : d;
            c->bass = shelf(0, 100.0, c->fs, c->bass_now);
        }
        if (c->bass_now != 0.0f)
            for (int i = 0; i < n; i++)
                for (int k = 0; k < vn && k <= MAXSPK; k++) p[vn * i + k] = (float)bq_run(&c->bass, c->bz[k], p[vn * i + k]);
        // 3. virtualiser (or the downmix), crossfading to a new design
        for (int i = 0; i < n; i++) {
            float l, r;
            const float *x = p + vn * i;
            virt_run(c->v, x, vn, &l, &r);
            if (c->vnext) {
                float l2, r2, t = (float)c->fade / FADE;
                int ready = c->vnext->prime == 0;   // a convolution's first block is still silence
                virt_run(c->vnext, x, vn, &l2, &r2);
                l += t * (l2 - l);
                r += t * (r2 - r);
                if (ready && ++c->fade >= FADE) {
                    virt_free(c->v);
                    c->v = c->vnext;
                    c->vnext = NULL;
                }
            }
            o[2 * i] = l;
            o[2 * i + 1] = r;
        }
        // 4. ISO 226 loudness (and its own limiter)
        {
            void *d[1] = {o};
            pc_loud_process(c->loud, d, n, 2, PC_LOUD_FLT, 0x3);
        }
        // 5. limiter: linked, no latency, -1 dBFS, 30 ms hold, 250 ms release
        const float ceil = 0.8912509f;
        const int hold = (int)(0.03 * c->fs);
        for (int i = 0; i < n; i++) {
            float a = fabsf(o[2 * i]), b = fabsf(o[2 * i + 1]), pk = a > b ? a : b;
            if (!(pk == pk)) { o[2 * i] = o[2 * i + 1] = 0; continue; }   // NaN guard
            float need = pk > ceil ? ceil / pk : 1.0f;
            if (need < c->lim_g) {
                c->lim_g = need;
                c->lim_hold = hold;
                c->limited = 1;
            } else if (c->lim_hold > 0) {
                c->lim_hold--;
            } else {
                c->lim_g = 1.0f - (1.0f - c->lim_g) * c->lim_rel;
                if (c->lim_g > need) c->lim_g = need;   // never above what this sample allows
            }
            o[2 * i] *= c->lim_g;
            o[2 * i + 1] *= c->lim_g;
            float ov = pk * c->lim_g;
            if (ov > c->peak) c->peak = ov;
        }
    }
}

// The chain's delay in samples: a BRIR's convolution block (the modelled room has none). Call from the thread that
// runs hp_process / hp_process_mc. During a crossfade between designs, the new one's.
int hp_latency(HPChain *c) {
    if (!c) return 0;
    const Virt *v = c->vnext ? c->vnext : c->v;
    return v && v->conv ? v->lfe_len : 0;
}

int hp_set_brir(HPChain *c, const float *data, int nch, int frames, int rate, char *err, int errlen) {
    if (!c || !data) { snprintf(err, errlen, "no data"); return -1; }
    BrirSet *bs = brir_parse(data, nch, frames, rate, (int)c->fs, err, errlen);
    if (!bs) return -1;
    pthread_mutex_lock(&c->lock);
    BrirSet *old = c->brir;
    c->brir = bs;
    int redesign = c->have_cur && c->cur.virt && c->cur.model == 1;
    HPSettings s = c->cur;
    uint64_t mask = c->mask;
    int nch2 = c->nch;
    BrirSet *use = redesign ? get_brir(c) : NULL;
    pthread_mutex_unlock(&c->lock);
    brir_unref(old);
    if (redesign) {
        Virt *nv = virt_design(c->fs, &s, mask, nch2, use);
        brir_unref(use);
        pthread_mutex_lock(&c->lock);
        if (nv && nv->nch == c->nch) { virt_free(c->pend_virt); c->pend_virt = nv; }
        else virt_free(nv);
        pthread_mutex_unlock(&c->lock);
    }
    return 0;
}

void hp_process(HPChain *c, float *buf, int frames) { hp_process_mc(c, buf, 2, 0x3, buf, frames); }

float hp_peak(HPChain *c, int *limited) {
    float p = c->peak;
    if (limited) *limited = c->limited;
    c->peak = 0;
    c->limited = 0;
    return p;
}

int hp_upmix_state(HPChain *c) { return c ? c->up_state : 0; }

int hp_surround_seen(HPChain *c) {
    int s = c->surround_seen;
    c->surround_seen = 0;
    return s;
}

double hp_bass_db(float bass_db, int rate, double f) {
    if (bass_db == 0.0f) return 0.0;
    BQ q = shelf(0, 100.0, rate, bass_db);
    return bq_mag_db(&q, f, rate);
}
