// BRIR sets and partitioned convolution (see hp_brir.h).
#include "hp_brir.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

const double BS_AZ[BS_SLOTS] = {-30, 30, 0, -150, 150, -90, 90, 0};

// ------------------------------------------------------------------ real FFT
struct RFFT {
    int n, h;            // real size, complex size (n/2)
    int *rev;            // bit reversal for h
    float *tr, *ti;      // exp(-2 pi i k / h), k < h/2
    float *wr, *wi;      // exp(-2 pi i k / n), k <= h
    float *zr, *zi;      // work, h
};

RFFT *rfft_create(int n) {
    if (n < 4 || (n & (n - 1))) return NULL;
    RFFT *f = calloc(1, sizeof(RFFT));
    if (!f) return NULL;
    f->n = n;
    f->h = n / 2;
    int h = f->h;
    f->rev = malloc(sizeof(int) * h);
    f->tr = malloc(sizeof(float) * (h / 2 + 1));
    f->ti = malloc(sizeof(float) * (h / 2 + 1));
    f->wr = malloc(sizeof(float) * (h + 1));
    f->wi = malloc(sizeof(float) * (h + 1));
    f->zr = malloc(sizeof(float) * h);
    f->zi = malloc(sizeof(float) * h);
    if (!f->rev || !f->tr || !f->ti || !f->wr || !f->wi || !f->zr || !f->zi) { rfft_free(f); return NULL; }
    int bits = 0;
    while ((1 << bits) < h) bits++;
    for (int i = 0; i < h; i++) {
        int r = 0;
        for (int b = 0; b < bits; b++) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        f->rev[i] = r;
    }
    for (int k = 0; k <= h / 2; k++) {
        f->tr[k] = (float)cos(2 * M_PI * k / h);
        f->ti[k] = (float)-sin(2 * M_PI * k / h);
    }
    for (int k = 0; k <= h; k++) {
        f->wr[k] = (float)cos(2 * M_PI * k / n);
        f->wi[k] = (float)-sin(2 * M_PI * k / n);
    }
    return f;
}

void rfft_free(RFFT *f) {
    if (!f) return;
    free(f->rev); free(f->tr); free(f->ti); free(f->wr); free(f->wi); free(f->zr); free(f->zi);
    free(f);
}

// In-place complex FFT of size h on (zr, zi), already in bit-reversed order. inv: conjugate twiddles.
static void cfft(RFFT *f, int inv) {
    int h = f->h;
    float *re = f->zr, *im = f->zi;
    for (int len = 2; len <= h; len <<= 1) {
        int half = len >> 1, step = h / len;
        for (int i = 0; i < h; i += len)
            for (int j = 0; j < half; j++) {
                float wr = f->tr[j * step], wi = inv ? -f->ti[j * step] : f->ti[j * step];
                int a = i + j, b = a + half;
                float xr = re[b] * wr - im[b] * wi, xi = re[b] * wi + im[b] * wr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
            }
    }
}

void rfft_fwd(RFFT *f, const float *x, float *re, float *im) {
    int h = f->h;
    for (int i = 0; i < h; i++) {
        int r = f->rev[i];
        f->zr[r] = x[2 * i];
        f->zi[r] = x[2 * i + 1];
    }
    cfft(f, 0);
    for (int k = 0; k <= h; k++) {
        int a = k % h, b = (h - k) % h;
        float zr = f->zr[a], zi = f->zi[a], cr = f->zr[b], ci = -f->zi[b];   // Z[k], conj(Z[h-k])
        float er = 0.5f * (zr + cr), ei = 0.5f * (zi + ci);                  // even samples' spectrum
        float dr = zr - cr, di = zi - ci;                                     // (Z - conj Z') = 2i O
        float orr = 0.5f * di, oi = -0.5f * dr;                               // O = (Z - conj Z') / 2i
        float wr = f->wr[k], wi = f->wi[k];
        re[k] = er + wr * orr - wi * oi;
        im[k] = ei + wr * oi + wi * orr;
    }
}

void rfft_inv(RFFT *f, const float *re, const float *im, float *x) {
    int h = f->h;
    for (int k = 0; k < h; k++) {
        float ar = re[k], ai = im[k], br = re[h - k], bi = -im[h - k];   // X[k], conj(X[h-k])
        float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi);
        float dr = 0.5f * (ar - br), di = 0.5f * (ai - bi);
        float wr = f->wr[k], wi = -f->wi[k];                             // exp(+2 pi i k / n)
        float orr = dr * wr - di * wi, oi = dr * wi + di * wr;           // odd samples' spectrum
        int r = f->rev[k];
        f->zr[r] = er - oi;                                              // Z = E + i O
        f->zi[r] = ei + orr;
    }
    cfft(f, 1);
    for (int i = 0; i < h; i++) {
        x[2 * i] = f->zr[i];
        x[2 * i + 1] = f->zi[i];
    }
}

// ------------------------------------------------------------------ sets
void brir_ref(BrirSet *s) {
    if (s) __atomic_add_fetch(&s->refs, 1, __ATOMIC_ACQ_REL);
}

void brir_unref(BrirSet *s) {
    if (!s || __atomic_sub_fetch(&s->refs, 1, __ATOMIC_ACQ_REL) > 0) return;
    for (int k = 0; k < BS_SLOTS; k++) { free(s->ir[k][0]); free(s->ir[k][1]); }
    free(s);
}

// Windowed-sinc resampling (offline) of all nch channels at once, Blackman window, 48 zero crossings each side (scaled
// when lowering the rate). The kernel is tabulated (TAB points per input sample, linear in between) and each output
// sample's weights are worked out once for every channel. out[c] gets m samples each (malloc'd).
#define TAB 512
static int resample_all(const float *x, int nch, int n, int rin, int rout, float **out, int *nout) {
    double ratio = (double)rout / rin, fc = ratio < 1 ? ratio * 0.97 : 0.97;
    int m = (int)ceil(n * ratio);
    int W = (int)ceil(48.0 / fc);
    int nt = W * TAB + 2;
    float *tab = malloc(sizeof(float) * nt), *w = malloc(sizeof(float) * (2 * W + 2)),
          *xc = malloc(sizeof(float) * (size_t)nch * n);
    int ok = tab && w && xc;
    for (int c = 0; c < nch; c++) { out[c] = ok ? calloc(m > 0 ? m : 1, sizeof(float)) : NULL; if (!out[c]) ok = 0; }
    if (!ok) {
        free(tab); free(w); free(xc);
        for (int c = 0; c < nch; c++) { free(out[c]); out[c] = NULL; }
        return -1;
    }
    for (int i = 0; i < nt; i++) {
        double u = (double)i / TAB, a = fc * u, wpos = u / W;
        double sn = a < 1e-9 ? 1.0 : sin(M_PI * a) / (M_PI * a);
        tab[i] = wpos >= 1 ? 0.0f : (float)(fc * sn * (0.42 + 0.5 * cos(M_PI * wpos) + 0.08 * cos(2 * M_PI * wpos)));
    }
    for (int c = 0; c < nch; c++)
        for (int k = 0; k < n; k++) xc[(size_t)c * n + k] = x[(size_t)k * nch + c];
    for (int i = 0; i < m; i++) {
        double t = i / ratio;
        int c0 = (int)floor(t);
        int k0 = c0 - W + 1 < 0 ? 0 : c0 - W + 1, k1 = c0 + W > n - 1 ? n - 1 : c0 + W, nk = k1 - k0 + 1;
        for (int k = 0; k < nk; k++) {
            double p = fabs(t - (k0 + k)) * TAB;
            int j = (int)p;
            float f = (float)(p - j);
            w[k] = j >= nt - 1 ? 0.0f : tab[j] + f * (tab[j + 1] - tab[j]);
        }
        for (int c = 0; c < nch; c++) {
            const float *xi = xc + (size_t)c * n + k0;
            float acc = 0;
            for (int k = 0; k < nk; k++) acc += xi[k] * w[k];
            out[c][i] = acc;
        }
    }
    free(tab); free(w); free(xc);
    *nout = m;
    return 0;
}

BrirSet *brir_parse(const float *data, int nch, int frames, int rate, int out_rate, char *err, int errlen) {
    // per file channel: speaker slot, ear
    static const signed char HESUVI[14][2] = {{BS_FL, 0}, {BS_FL, 1}, {BS_SL, 0}, {BS_SL, 1}, {BS_BL, 0},
                                              {BS_BL, 1}, {BS_FC, 0}, {BS_FR, 1}, {BS_FR, 0}, {BS_SR, 1},
                                              {BS_SR, 0}, {BS_BR, 1}, {BS_BR, 0}, {BS_FC, 1}};
    static const signed char HEX[16][2] = {{BS_FL, 0}, {BS_FL, 1}, {BS_FR, 0}, {BS_FR, 1}, {BS_FC, 0}, {BS_FC, 1},
                                           {BS_LFE, 0}, {BS_LFE, 1}, {BS_BL, 0}, {BS_BL, 1}, {BS_BR, 0},
                                           {BS_BR, 1}, {BS_SL, 0}, {BS_SL, 1}, {BS_SR, 0}, {BS_SR, 1}};
    static const signed char STEREO[4][2] = {{BS_FL, 0}, {BS_FL, 1}, {BS_FR, 0}, {BS_FR, 1}};
    const signed char(*map)[2] = nch == 14 ? HESUVI : nch == 16 ? HEX : nch == 4 ? STEREO : NULL;
    if (!map) {
        snprintf(err, errlen, "%d channels: a BRIR file needs 14 (HeSuVi / Impulcifer hesuvi.wav), 16 (Impulcifer "
                 "hrir.wav) or 4 (a stereo pair)", nch);
        return NULL;
    }
    if (rate < 8000 || rate > 768000 || frames < 16) {
        snprintf(err, errlen, "the file is too short or its sample rate (%d Hz) is unusable", rate);
        return NULL;
    }
    // trim: where every channel's tail is 100 dB under the overall peak, at most 1.2 s
    float pk = 0;
    for (size_t i = 0; i < (size_t)nch * frames; i++) {
        float a = fabsf(data[i]);
        if (a == a && a > pk) pk = a;
    }
    if (pk <= 0) { snprintf(err, errlen, "the file is silent"); return NULL; }
    int used = 0;
    float floor_ = pk * 1e-5f;
    for (int i = frames - 1; i >= 0 && !used; i--)
        for (int c = 0; c < nch; c++)
            if (fabsf(data[(size_t)i * nch + c]) > floor_) { used = i + 1; break; }
    int cap = (int)(1.2 * rate);
    if (used > cap) used = cap;
    BrirSet *s = calloc(1, sizeof(BrirSet));
    if (!s) { snprintf(err, errlen, "out of memory"); return NULL; }
    s->refs = 1;
    s->rate = out_rate;
    int len = 0;
    float *rs[16] = {0};
    int rn = 0;
    if (rate != out_rate) {
        // (NaNs out first: they'd spread through the filter)
        float *clean = malloc(sizeof(float) * (size_t)nch * used);
        if (!clean) { brir_unref(s); snprintf(err, errlen, "out of memory"); return NULL; }
        for (size_t i = 0; i < (size_t)nch * used; i++) clean[i] = data[i] == data[i] ? data[i] : 0.0f;
        int r = resample_all(clean, nch, used, rate, out_rate, rs, &rn);
        free(clean);
        if (r) { brir_unref(s); snprintf(err, errlen, "out of memory"); return NULL; }
    }
    for (int c = 0; c < nch; c++) {
        int sp = map[c][0], ear = map[c][1], n;
        float *y;
        if (rate == out_rate) {
            n = used;
            y = malloc(sizeof(float) * n);
            if (y) for (int i = 0; i < n; i++) { float v = data[(size_t)i * nch + c]; y[i] = v == v ? v : 0.0f; }
        } else {
            y = rs[c];
            rs[c] = NULL;
            n = rn;
        }
        if (!y) { for (int k = c; k < nch; k++) free(rs[k]); brir_unref(s); snprintf(err, errlen, "out of memory"); return NULL; }
        free(s->ir[sp][ear]);
        s->ir[sp][ear] = y;
        if (n > len) len = n;
    }
    // pad every response to the same length; a speaker counts if both ears are present and not silent
    for (int sp = 0; sp < BS_SLOTS; sp++) {
        if (!s->ir[sp][0] || !s->ir[sp][1]) continue;
        float e = 0;
        for (int ear = 0; ear < 2; ear++) {
            float *y = realloc(s->ir[sp][ear], sizeof(float) * len);
            if (!y) { brir_unref(s); snprintf(err, errlen, "out of memory"); return NULL; }
            s->ir[sp][ear] = y;
        }
        int n0 = rate == out_rate ? used : (int)ceil(used * (double)out_rate / rate);
        if (n0 > len) n0 = len;
        for (int ear = 0; ear < 2; ear++) {
            for (int i = n0; i < len; i++) s->ir[sp][ear][i] = 0;
            for (int i = 0; i < len; i++) e += fabsf(s->ir[sp][ear][i]);
        }
        s->have[sp] = e > 0;
    }
    s->len = len;
    if (!s->have[BS_FL] || !s->have[BS_FR]) {
        brir_unref(s);
        snprintf(err, errlen, "the file has no front left and right speakers");
        return NULL;
    }
    return s;
}

// ------------------------------------------------------------------ partitioned convolution
struct BrirConv {
    int nin, B, N, P, K;     // inputs, block, FFT size (2B), partitions, bins (B + 1)
    RFFT *f;
    float *in;               // nin x N: the previous block and the one filling
    int pos, head;
    float *Xr, *Xi;          // nin x P x K: input spectra, newest at head
    unsigned char *zero;     // nin x P: that spectrum is all zero
    float *Hr, *Hi;          // nin x 2 x P x K (NULL rows: silent)
    unsigned char *hnz;      // nin x 2: response present
    float *out;              // 2 x B: the block being played
    float *ar, *ai, *tmp;
};

void bconv_free(BrirConv *c) {
    if (!c) return;
    rfft_free(c->f);
    free(c->in); free(c->Xr); free(c->Xi); free(c->zero); free(c->Hr); free(c->Hi); free(c->hnz);
    free(c->out); free(c->ar); free(c->ai); free(c->tmp);
    free(c);
}

BrirConv *bconv_create(int nin, int block, int len, const float *const *irs) {
    if (nin < 1 || block < 16 || len < 1) return NULL;
    BrirConv *c = calloc(1, sizeof(BrirConv));
    if (!c) return NULL;
    c->nin = nin;
    c->B = block;
    c->N = 2 * block;
    c->K = block + 1;
    c->P = (len + block - 1) / block;
    c->f = rfft_create(c->N);
    size_t xs = (size_t)nin * c->P * c->K, hs = 2 * xs;
    c->in = calloc((size_t)nin * c->N, sizeof(float));
    c->Xr = calloc(xs, sizeof(float));
    c->Xi = calloc(xs, sizeof(float));
    c->zero = malloc((size_t)nin * c->P);
    c->Hr = calloc(hs, sizeof(float));
    c->Hi = calloc(hs, sizeof(float));
    c->hnz = calloc((size_t)nin * 2, 1);
    c->out = calloc(2 * (size_t)block, sizeof(float));
    c->ar = malloc(sizeof(float) * c->K);
    c->ai = malloc(sizeof(float) * c->K);
    c->tmp = calloc(c->N, sizeof(float));
    if (!c->f || !c->in || !c->Xr || !c->Xi || !c->zero || !c->Hr || !c->Hi || !c->hnz || !c->out || !c->ar ||
        !c->ai || !c->tmp) {
        bconv_free(c);
        return NULL;
    }
    memset(c->zero, 1, (size_t)nin * c->P);
    const float scale = 1.0f / (float)(c->N / 2);   // the unscaled inverse gives N/2 x
    for (int j = 0; j < nin; j++)
        for (int e = 0; e < 2; e++) {
            const float *h = irs[2 * j + e];
            if (!h) continue;
            c->hnz[2 * j + e] = 1;
            for (int p = 0; p < c->P; p++) {
                memset(c->tmp, 0, sizeof(float) * c->N);
                int n = len - p * block < block ? len - p * block : block;
                for (int i = 0; i < n; i++) c->tmp[i] = h[p * block + i] * scale;
                size_t o = (((size_t)j * 2 + e) * c->P + p) * c->K;
                rfft_fwd(c->f, c->tmp, c->Hr + o, c->Hi + o);
            }
        }
    return c;
}

int bconv_latency(const BrirConv *c) { return c ? c->B : 0; }

void bconv_reset(BrirConv *c) {
    if (!c) return;
    memset(c->in, 0, sizeof(float) * c->nin * c->N);
    memset(c->zero, 1, (size_t)c->nin * c->P);
    memset(c->out, 0, sizeof(float) * 2 * c->B);
    c->pos = 0;
}

static void bconv_block(BrirConv *c) {
    int B = c->B, N = c->N, K = c->K, P = c->P;
    c->head = (c->head + 1) % P;
    for (int j = 0; j < c->nin; j++) {
        float *x = c->in + (size_t)j * N;
        int nz = 0;
        for (int i = 0; i < N && !nz; i++) nz = x[i] != 0.0f;
        size_t o = ((size_t)j * P + c->head) * K;
        c->zero[j * P + c->head] = !nz;
        if (nz) rfft_fwd(c->f, x, c->Xr + o, c->Xi + o);
        memmove(x, x + B, sizeof(float) * B);
    }
    for (int e = 0; e < 2; e++) {
        float *ar = c->ar, *ai = c->ai;
        memset(ar, 0, sizeof(float) * K);
        memset(ai, 0, sizeof(float) * K);
        for (int j = 0; j < c->nin; j++) {
            if (!c->hnz[2 * j + e]) continue;
            for (int p = 0; p < P; p++) {
                int slot = c->head - p;
                if (slot < 0) slot += P;
                if (c->zero[j * P + slot]) continue;
                const float *xr = c->Xr + ((size_t)j * P + slot) * K, *xi = c->Xi + ((size_t)j * P + slot) * K;
                size_t ho = (((size_t)j * 2 + e) * P + p) * K;
                const float *hr = c->Hr + ho, *hi = c->Hi + ho;
                for (int k = 0; k < K; k++) {
                    ar[k] += xr[k] * hr[k] - xi[k] * hi[k];
                    ai[k] += xr[k] * hi[k] + xi[k] * hr[k];
                }
            }
        }
        rfft_inv(c->f, ar, ai, c->tmp);
        memcpy(c->out + (size_t)e * B, c->tmp + B, sizeof(float) * B);   // overlap-save: the second half
    }
}

void bconv_push(BrirConv *c, const float *in, float *out2) {
    int B = c->B, pos = c->pos;
    for (int j = 0; j < c->nin; j++) c->in[(size_t)j * c->N + B + pos] = in[j];
    out2[0] = c->out[pos];
    out2[1] = c->out[B + pos];
    if (++c->pos == B) {
        c->pos = 0;
        bconv_block(c);
    }
}
