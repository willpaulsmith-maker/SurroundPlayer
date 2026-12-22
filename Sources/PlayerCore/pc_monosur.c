// Mono to surround: see pc_monosur.h for what it does and why.
#include "pc_monosur.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NER 6        // early reflections per side
#define NFDN 4       // late tail: a 4-line feedback delay network
#define BLOCK_S 0.5  // detection block

struct PCMonoSur {
    int fs;
    int mode, size;
    double amount;
    // the room's send: high-passed (bass stays dry), gently low-passed, then delayed
    float hp1, hp2, hpx1, hpx2, lp;   // filter states
    float a_hp, a_lp;
    float *dl; int dl_len, dl_pos;    // send delay line (pre-delay + early reflections)
    int er_l[NER], er_r[NER]; float erg_l[NER], erg_r[NER];
    int pre;                          // pre-delay into the late tail
    float *fd[NFDN]; int fd_cap[NFDN], fd_len[NFDN], fd_pos[NFDN]; float fd_g[NFDN], fd_lp[NFDN], damp;
    float g_now, g_step;              // the room's level, ramped
    // detection
    double e_mid, e_side; int blk_n, blk_len;
    int mono_run, stereo_run, decided, active;
    int built_size;
};

static const float er_ms_l[NER] = { 7, 13, 19, 29, 37, 47 }, er_gl[NER] = { 0.50f, 0.38f, 0.30f, 0.26f, 0.20f, 0.16f };
static const float er_ms_r[NER] = { 9, 15, 23, 31, 41, 53 }, er_gr[NER] = { 0.48f, 0.36f, 0.30f, 0.24f, 0.20f, 0.15f };
static const float fdn_ms[NFDN] = { 31.3f, 37.9f, 43.1f, 49.7f };

static void build(PCMonoSur *m) {
    const int little = m->size == PC_MONO_SMALL;
    const float scale = little ? 0.6f : 1.0f, rt60 = little ? 0.4f : 0.7f, pre_ms = little ? 5.0f : 10.0f;
    const float fs = (float)m->fs;
    for (int i = 0; i < NER; i++) {
        m->er_l[i] = (int)((pre_ms + er_ms_l[i] * scale) * fs / 1000.0f);
        m->er_r[i] = (int)((pre_ms + er_ms_r[i] * scale) * fs / 1000.0f);
        m->erg_l[i] = er_gl[i]; m->erg_r[i] = er_gr[i];
    }
    m->pre = (int)((pre_ms + 20.0f * scale) * fs / 1000.0f);   // the tail starts among the later reflections
    for (int i = 0; i < NFDN; i++) {
        int len = (int)(fdn_ms[i] * scale * fs / 1000.0f);
        if (len >= m->fd_cap[i]) len = m->fd_cap[i] - 1;   // (the buffers are sized for the hall)
        m->fd_len[i] = len;
        m->fd_g[i] = powf(10.0f, -3.0f * len / (rt60 * fs));   // -60 dB after rt60 seconds
        m->fd_pos[i] = 0;
    }
    m->damp = little ? 0.45f : 0.40f;           // one-pole low-pass in the loop: a darker, more natural tail
    m->built_size = m->size;
}

PCMonoSur *pc_monosur_create(int sample_rate) {
    if (sample_rate < 8000) sample_rate = 48000;
    PCMonoSur *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->fs = sample_rate;
    m->dl_len = (int)(0.2 * sample_rate) + 1;  // room: pre-delay + last reflection ~ 0.07 s (room to spare)
    m->dl = calloc((size_t)m->dl_len, sizeof(float));
    for (int i = 0; i < NFDN; i++) {
        int cap = (int)(fdn_ms[i] * 1.8f * sample_rate / 1000.0f) + 2;
        m->fd[i] = calloc((size_t)cap, sizeof(float));
        m->fd_cap[i] = cap;
        if (!m->fd[i]) { pc_monosur_free(&m); return NULL; }
    }
    if (!m->dl) { pc_monosur_free(&m); return NULL; }
    m->a_hp = expf(-2.0f * 3.14159265f * 180.0f / sample_rate);    // high-pass corner ~180 Hz (two one-poles)
    m->a_lp = 1.0f - expf(-2.0f * 3.14159265f * 7000.0f / sample_rate);
    m->g_step = 1.0f / (0.5f * sample_rate);   // full fade in 0.5 s
    m->blk_len = (int)(BLOCK_S * sample_rate);
    m->mode = PC_MONO_OFF; m->amount = 0.5; m->size = PC_MONO_ROOM;
    build(m);
    return m;
}

void pc_monosur_free(PCMonoSur **pm) {
    if (!pm || !*pm) return;
    PCMonoSur *m = *pm;
    free(m->dl);
    for (int i = 0; i < NFDN; i++) free(m->fd[i]);
    free(m);
    *pm = NULL;
}

static void clear_tails(PCMonoSur *m) {
    memset(m->dl, 0, sizeof(float) * (size_t)m->dl_len);
    for (int i = 0; i < NFDN; i++) {
        memset(m->fd[i], 0, sizeof(float) * (size_t)m->fd_cap[i]);
        m->fd_pos[i] = 0; m->fd_lp[i] = 0;
    }
    m->dl_pos = 0;
    m->hp1 = m->hp2 = m->hpx1 = m->hpx2 = m->lp = 0;
}

void pc_monosur_reset(PCMonoSur *m) {
    if (!m) return;
    clear_tails(m);
    m->e_mid = m->e_side = 0; m->blk_n = 0;
    m->mono_run = m->stereo_run = 0; m->decided = 0;
    if (m->mode != PC_MONO_ALWAYS) { m->active = 0; m->g_now = 0; }
}

void pc_monosur_set(PCMonoSur *m, int mode, double amount, int size) {
    if (!m) return;
    m->mode = mode < PC_MONO_OFF ? PC_MONO_OFF : mode > PC_MONO_ALWAYS ? PC_MONO_ALWAYS : mode;
    m->amount = amount < 0 ? 0 : amount > 1 ? 1 : amount;
    m->size = size == PC_MONO_SMALL ? PC_MONO_SMALL : PC_MONO_ROOM;
    if (m->mode == PC_MONO_ALWAYS) m->active = 1;
    if (m->mode == PC_MONO_OFF) m->active = 0;
}

int pc_monosur_active(const PCMonoSur *m) { return m && m->active && m->mode != PC_MONO_OFF; }

// One detection block done: decide.
static void detect_block(PCMonoSur *m) {
    const double n = m->blk_n > 0 ? m->blk_n : 1;
    const double mid = m->e_mid / n, side = m->e_side / n;
    m->e_mid = m->e_side = 0; m->blk_n = 0;
    if (m->mode != PC_MONO_AUTO) return;
    if (mid < 1e-7) return;                    // silence (under about -70 dBFS): changes nothing
    if (side < mid * 1e-5) {                   // side 50 dB under the mid: mono
        m->stereo_run = 0;
        if (++m->mono_run >= 2 || !m->decided) m->active = 1;
        m->decided = 1;
    } else if (side > mid * 3.2e-4) {          // side within 35 dB: stereo
        m->mono_run = 0;
        if (++m->stereo_run >= 6 || !m->decided) m->active = 0;
        m->decided = 1;
    }
}

void pc_monosur_process(PCMonoSur *m, float *l, float *r, int n) {
    if (!m || !l || !r || n <= 0) return;
    if (m->built_size != m->size) { clear_tails(m); build(m); }
    const float target = (m->active && m->mode != PC_MONO_OFF) ? (float)m->amount : 0.0f;
    // the room's overall level, tuned on the upmix: at 50 % the surrounds sit about 12 dB under the fronts, at 100 % about 6
    const float W = 2.0f;
    for (int i = 0; i < n; i++) {
        const float x = 0.5f * (l[i] + r[i]), s = 0.5f * (l[i] - r[i]);
        m->e_mid += (double)x * x; m->e_side += (double)s * s;
        if (++m->blk_n >= m->blk_len) detect_block(m);
        if (m->g_now != target) {
            if (m->g_now < target) { m->g_now += m->g_step; if (m->g_now > target) m->g_now = target; }
            else { m->g_now -= m->g_step; if (m->g_now < target) m->g_now = target; }
        }
        if (m->g_now <= 0.0f && target <= 0.0f) continue;   // nothing to add: the sample stays exactly as it was
        // send: two one-pole high-passes (bass stays dry), one low-pass
        m->hp1 = m->a_hp * (m->hp1 + x - m->hpx1); m->hpx1 = x;
        m->hp2 = m->a_hp * (m->hp2 + m->hp1 - m->hpx2); m->hpx2 = m->hp1;
        m->lp += m->a_lp * (m->hp2 - m->lp);
        m->dl[m->dl_pos] = m->lp;
        float el = 0, er = 0;
        for (int k = 0; k < NER; k++) {
            int il = m->dl_pos - m->er_l[k]; if (il < 0) il += m->dl_len;
            int ir = m->dl_pos - m->er_r[k]; if (ir < 0) ir += m->dl_len;
            el += m->erg_l[k] * m->dl[il];
            er += m->erg_r[k] * m->dl[ir];
        }
        int ip = m->dl_pos - m->pre; if (ip < 0) ip += m->dl_len;
        const float tin = 0.35f * m->dl[ip];
        if (++m->dl_pos >= m->dl_len) m->dl_pos = 0;
        // late tail: 4 lines, Householder feedback (energy preserving), damped
        float y[NFDN], sum = 0;
        for (int k = 0; k < NFDN; k++) {
            y[k] = m->fd[k][m->fd_pos[k]];
            m->fd_lp[k] += (1.0f - m->damp) * (y[k] - m->fd_lp[k]);
            y[k] = m->fd_lp[k];
            sum += y[k];
        }
        sum *= 0.5f;   // Householder: y - 2/N * sum
        for (int k = 0; k < NFDN; k++) {
            m->fd[k][m->fd_pos[k]] = m->fd_g[k] * (y[k] - sum) + tin;
            if (++m->fd_pos[k] >= m->fd_len[k]) m->fd_pos[k] = 0;
        }
        const float tl = 0.5f * (y[0] - y[1] + y[2] - y[3]), tr = 0.5f * (y[0] + y[1] - y[2] - y[3]);
        const float g = W * m->g_now;
        l[i] += g * (el + 0.8f * tl);
        r[i] += g * (er + 0.8f * tr);
    }
}
