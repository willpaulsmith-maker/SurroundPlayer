// See hp_upmix.h.
#include "hp_upmix.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAXN 4096
#define MAXDELAY 4096   // rear delay line (30 ms at up to 136 kHz)

typedef struct { float re, im; } cpx;

typedef HPUpmixParams Preset;   // rear (surround) dB, centre, width, rear delay, rear high-cut, crossover

// Surround Player's presets (UpmixProfiles.cs): surround level, centre, width, rear delay, rear high-cut, crossover.
static const Preset PRESETS[4] = {
    {0, 0, 0.5f, 0, 0, 100},
    {-3, 0.40f, 0.55f, 10, 7000, 100},    // Music
    {-4, 0.90f, 0.50f, 15, 7000, 120},    // Movies & TV
    {0, 0.50f, 0.80f, 5, 12000, 100},     // Wide
};

struct HPUpmix {
    int fs, N, H, count, mode;
    Preset cur;                    // what frame() uses: the mode's values (or Custom's) with the surround trim
    float win[MAXN];
    float hist[2 * MAXN];          // last N stereo input samples, interleaved
    float acc[6][MAXN];            // overlap-add accumulators
    float ready[6][MAXN / 2];      // finished output for the current hop
    float pll[MAXN / 2 + 1], prr[MAXN / 2 + 1], cre[MAXN / 2 + 1];   // smoothed powers and cross-correlation
    float avg;                     // smoothing factor per frame
    cpx z[MAXN], tw[MAXN / 2];
    int rev[MAXN];
    cpx o[3][MAXN];
    float dl[2][MAXDELAY];         // rear delay lines
    int dpos;
};

static void fft_init(HPUpmix *u) {
    int N = u->N, bits = 0;
    while ((1 << bits) < N) bits++;
    for (int i = 0; i < N; i++) {
        int r = 0;
        for (int b = 0; b < bits; b++) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        u->rev[i] = r;
    }
    for (int i = 0; i < N / 2; i++) {
        u->tw[i].re = (float)cos(-2 * M_PI * i / N);
        u->tw[i].im = (float)sin(-2 * M_PI * i / N);
    }
}

// In place; inverse = conjugate twiddles (no 1/N: the windows are scaled for it).
static void fft(const HPUpmix *u, cpx *a, int inverse) {
    int N = u->N;
    for (int i = 0; i < N; i++) {
        int r = u->rev[i];
        if (r > i) { cpx t = a[i]; a[i] = a[r]; a[r] = t; }
    }
    for (int len = 2; len <= N; len <<= 1) {
        int half = len >> 1, step = N / len;
        for (int s = 0; s < N; s += len)
            for (int j = 0; j < half; j++) {
                cpx w = u->tw[j * step];
                if (inverse) w.im = -w.im;
                cpx x = a[s + j], y = a[s + j + half];
                cpx t = {y.re * w.re - y.im * w.im, y.re * w.im + y.im * w.re};
                a[s + j].re = x.re + t.re;
                a[s + j].im = x.im + t.im;
                a[s + j + half].re = x.re - t.re;
                a[s + j + half].im = x.im - t.im;
            }
    }
}

HPUpmix *hp_upmix_create(int rate) {
    HPUpmix *u = calloc(1, sizeof(HPUpmix));
    if (!u) return NULL;
    u->fs = rate > 8000 ? rate : 48000;
    u->N = u->fs > 50000 ? 4096 : 2048;
    u->H = u->N / 2;
    // sqrt-Hann (periodic) analysis and synthesis: the product is a Hann window, whose half-overlapped copies sum to
    // 1; the 1/N of the inverse transform is folded in here.
    for (int i = 0; i < u->N; i++) u->win[i] = (float)sqrt(0.5 - 0.5 * cos(2 * M_PI * i / u->N));
    u->avg = (float)exp(-(double)u->H / (0.15 * u->fs));   // 150 ms
    u->mode = HP_UPMIX_MUSIC;
    u->cur = PRESETS[HP_UPMIX_MUSIC];
    fft_init(u);
    return u;
}

void hp_upmix_free(HPUpmix *u) { free(u); }

void hp_upmix_mode(HPUpmix *u, int mode) {
    if (u && mode >= HP_UPMIX_MUSIC && mode <= HP_UPMIX_WIDE) hp_upmix_set(u, mode, 0, NULL);
}

static float clampf(float v, float lo, float hi, float def) {
    return v == v ? (v < lo ? lo : v > hi ? hi : v) : def;
}

HPUpmixParams hp_upmix_preset(int mode) {
    return PRESETS[mode >= HP_UPMIX_MUSIC && mode <= HP_UPMIX_WIDE ? mode : HP_UPMIX_MUSIC];
}

void hp_upmix_set(HPUpmix *u, int mode, float trim_db, const HPUpmixParams *custom) {
    if (!u || mode < HP_UPMIX_MUSIC || mode > HP_UPMIX_CUSTOM) return;
    Preset p = mode == HP_UPMIX_CUSTOM && custom ? *custom : hp_upmix_preset(mode);
    const Preset d = PRESETS[HP_UPMIX_MUSIC];
    p.surround_db = clampf(p.surround_db, -20, 10, d.surround_db) + clampf(trim_db, -20, 10, 0);
    p.center = clampf(p.center, 0, 1, d.center);
    p.width = clampf(p.width, 0, 1, d.width);
    p.delay_ms = clampf(p.delay_ms, 0, 30, d.delay_ms);
    p.highcut_hz = p.highcut_hz >= 0.45f * u->fs ? 0 : clampf(p.highcut_hz, 0, 0.45f * u->fs, d.highcut_hz);
    if (p.highcut_hz > 0 && p.highcut_hz < 1000) p.highcut_hz = 1000;
    p.crossover_hz = clampf(p.crossover_hz, 20, 300, d.crossover_hz);
    u->mode = mode;
    u->cur = p;
}

void hp_upmix_reset(HPUpmix *u) {
    if (!u) return;
    memset(u->hist, 0, sizeof u->hist);
    memset(u->acc, 0, sizeof u->acc);
    memset(u->ready, 0, sizeof u->ready);
    memset(u->pll, 0, sizeof u->pll);
    memset(u->prr, 0, sizeof u->prr);
    memset(u->cre, 0, sizeof u->cre);
    memset(u->dl, 0, sizeof u->dl);
    u->count = 0;
}

int hp_upmix_latency(const HPUpmix *u) { return u ? u->N : 0; }

static float smoothstep(float a, float b, float x) {
    if (x <= a) return 0;
    if (x >= b) return 1;
    float t = (x - a) / (b - a);
    return t * t * (3 - 2 * t);
}

static void frame(HPUpmix *u) {
    const int N = u->N, H = u->H;
    const Preset *p = &u->cur;
    const float rear_g = powf(10.f, p->surround_db / 20.f);
    const float cgain = fminf(1.f, p->center * 1.5f);
    const float k_w = 0.5f + p->width;                 // side gain of the front pair: 1 = as recorded
    const float a = u->avg, eps = 1e-12f;
    // L + iR in one transform
    for (int i = 0; i < N; i++) {
        u->z[i].re = u->hist[2 * i] * u->win[i];
        u->z[i].im = u->hist[2 * i + 1] * u->win[i];
    }
    fft(u, u->z, 0);
    for (int k = 0; k <= N / 2; k++) {
        cpx zk = u->z[k], zn = u->z[(N - k) & (N - 1)];
        cpx L = {0.5f * (zk.re + zn.re), 0.5f * (zk.im - zn.im)};
        cpx R = {0.5f * (zk.im + zn.im), 0.5f * (zn.re - zk.re)};
        float ll = L.re * L.re + L.im * L.im, rr = R.re * R.re + R.im * R.im;
        float lr = L.re * R.re + L.im * R.im;                     // Re(L conj R)
        u->pll[k] = a * u->pll[k] + (1 - a) * ll;
        u->prr[k] = a * u->prr[k] + (1 - a) * rr;
        u->cre[k] = a * u->cre[k] + (1 - a) * lr;
        float pl = u->pll[k], pr = u->prr[k], tot = pl + pr + eps;
        float rho = u->cre[k] / sqrtf(pl * pr + eps);             // -1 (out of phase) .. 1 (identical)
        rho = rho < -1 ? -1 : rho > 1 ? 1 : rho;
        float x = (pr - pl) / tot;                                // -1 left .. 1 right
        float f = (float)k * u->fs / N;
        float hi = smoothstep(0.75f * p->crossover_hz, 1.25f * p->crossover_hz, f);   // 0 = bass, stays in front
        float amb = 0.5f * (1 - rho) * (1 - x * x) * hi;          // share of the energy that is ambience
        float rp = fmaxf(0.f, rho);
        float cen = cgain * rp * rp * fmaxf(0.f, 1 - fabsf(x) / 0.4f) * hi;   // share of the rest centred (clearly correlated only)
        float ga = sqrtf(amb), gp = sqrtf(1 - amb), gc = sqrtf(cen), gf = sqrtf(1 - cen);
        float hc = p->highcut_hz > 0 ? 1.f / sqrtf(1 + powf(f / p->highcut_hz, 4)) : 1;
        float gr = rear_g * ga * hc;
        cpx Lp = {gp * L.re, gp * L.im}, Rp = {gp * R.re, gp * R.im};
        cpx FL = {gf * Lp.re, gf * Lp.im}, FR = {gf * Rp.re, gf * Rp.im};
        cpx M = {0.5f * (FL.re + FR.re), 0.5f * (FL.im + FR.im)}, S = {0.5f * (FL.re - FR.re), 0.5f * (FL.im - FR.im)};
        // width acts on what isn't panned hard to one side (which it would only leak into the other) and not on the bass
        float kw = 1 + (k_w - 1) * (1 - x * x) * hi;
        FL.re = M.re + kw * S.re; FL.im = M.im + kw * S.im;
        FR.re = M.re - kw * S.re; FR.im = M.im - kw * S.im;
        cpx C = {gc * (Lp.re + Rp.re) * 0.70710678f, gc * (Lp.im + Rp.im) * 0.70710678f};
        cpx BL = {gr * L.re, gr * L.im}, BR = {gr * R.re, gr * R.im};
        cpx A[3] = {FL, C, BL}, B[3] = {FR, {0, 0}, BR};     // pairs packed as A + iB: FL/FR, FC/LFE, BL/BR
        for (int j = 0; j < 3; j++) {
            cpx *o = u->o[j];
            o[k].re = A[j].re - B[j].im;
            o[k].im = A[j].im + B[j].re;
            if (k > 0 && k < N / 2) {                         // Z(N-k) = conj(A) + i conj(B)
                o[N - k].re = A[j].re + B[j].im;
                o[N - k].im = -A[j].im + B[j].re;
            }
        }
    }
    for (int j = 0; j < 3; j++) {
        fft(u, u->o[j], 1);
        for (int i = 0; i < N; i++) {
            float w = u->win[i] / N;
            u->acc[2 * j][i] += u->o[j][i].re * w;
            u->acc[2 * j + 1][i] += u->o[j][i].im * w;
        }
    }
    for (int c = 0; c < 6; c++) {
        memcpy(u->ready[c], u->acc[c], sizeof(float) * H);
        memmove(u->acc[c], u->acc[c] + H, sizeof(float) * (N - H));
        memset(u->acc[c] + (N - H), 0, sizeof(float) * H);
    }
    memmove(u->hist, u->hist + 2 * H, sizeof(float) * 2 * (N - H));
}

void hp_upmix_run(HPUpmix *u, const float *in, int n, float *out) {
    if (!u) return;
    const int N = u->N, H = u->H;
    int d = (int)(u->cur.delay_ms * 0.001f * u->fs + 0.5f);
    if (d >= MAXDELAY) d = MAXDELAY - 1;
    for (int i = 0; i < n; i++) {
        int j = u->count;
        u->hist[2 * (N - H + j)] = in[2 * i];
        u->hist[2 * (N - H + j) + 1] = in[2 * i + 1];
        float *o = out + 6 * i;
        o[0] = u->ready[0][j];
        o[1] = u->ready[1][j];
        o[2] = u->ready[2][j];
        o[3] = 0;                                              // LFE: the bass stays in the fronts
        // rear delay
        u->dl[0][u->dpos] = u->ready[4][j];
        u->dl[1][u->dpos] = u->ready[5][j];
        int rd = (u->dpos - d + MAXDELAY) % MAXDELAY;
        o[4] = u->dl[0][rd];
        o[5] = u->dl[1][rd];
        u->dpos = (u->dpos + 1) % MAXDELAY;
        if (++u->count == H) {
            u->count = 0;
            frame(u);
        }
    }
}
