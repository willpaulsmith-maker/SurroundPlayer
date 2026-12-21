// DVD-Video and Blu-ray titles as one byte stream. See pc_disc.h.
#include "pc_disc.h"

#include <libavformat/avio.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pc_platform.h"
#include "pc_trace.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

#define SECTOR 2048
#define MAXSEG 4096
#define MAXLANG 64
#define MAXCHAP 999

typedef struct { int file; int64_t off, len, vstart; } Piece;   // bytes [off, off+len) of files[file] at vstart

typedef struct {
    int64_t vstart, vlen;   // in the title's byte stream
    double t0, dur;         // title time of its start, its length
    int64_t pts0;           // the stream's timestamp (90 kHz) at t0
    // where it comes from, for seeking: DVD sectors [first, last] of the title VOBs; Blu-ray a byte range of a clip
    int64_t first, last;
    int file;
} Seg;

typedef struct { int id; char lang[4]; } Lang;

typedef struct {
    double duration;
    int number, angles, n_audio, n_subs;
    int n_seg;
    Seg *seg;
    int n_chap;
    double *chap;
    Lang lang[MAXLANG];
    int n_lang;
    int sub_ids[32], n_sub_ids;
    uint32_t palette[16];
    int has_palette;
    int sub_w, sub_h;       // DVD: the picture the subpictures are drawn on
    int video_pid;          // Blu-ray
    char clip_key[512];     // Blu-ray: clips + in/out, to drop duplicate playlists
} Title;

struct PCDisc {
    int bluray;
    char **files;
    int64_t *file_size;
    int n_files;
    Piece *pc;
    int n_pc;
    int64_t size, pos;
    AVIOContext *io;        // the file being read
    int io_file;
    Title t;
    char sub_extradata[512];
};

// ---------------------------------------------------------------- small helpers

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static unsigned be16(const uint8_t *p) { return (unsigned)(p[0] << 8 | p[1]); }

static char *join(const char *a, const char *b) {
    if (!a || !b) return NULL;   // 1.10.2 crashed here: a disc folder that wasn't found any more (drive not ready)
    size_t n = strlen(a);
    int sep = n > 0 && a[n - 1] != '/' && a[n - 1] != '\\';
    char *s = av_malloc(n + strlen(b) + 2);
    if (s) sprintf(s, "%s%s%s", a, sep ? "/" : "", b);
    return s;
}

static int exists(const char *path) { return avio_check(path, AVIO_FLAG_READ) >= 0; }

static int64_t file_size(const char *path) {
    AVIOContext *io = NULL;
    if (avio_open2(&io, path, AVIO_FLAG_READ, NULL, NULL) < 0) return -1;
    int64_t n = avio_size(io);
    avio_closep(&io);
    return n;
}

// Whole small file (IFO, MPLS); *len set. NULL if missing or larger than max.
static uint8_t *slurp(const char *path, int max, int *len) {
    AVIOContext *io = NULL;
    *len = 0;
    if (avio_open2(&io, path, AVIO_FLAG_READ, NULL, NULL) < 0) return NULL;
    int64_t n = avio_size(io);
    uint8_t *b = NULL;
    if (n > 0 && n <= max && (b = av_malloc((size_t)n + 16))) {
        memset(b + n, 0, 16);
        if (avio_read(io, b, (int)n) != n) av_freep(&b);
        else *len = (int)n;
    }
    avio_closep(&io);
    return b;
}

static int read_at(const char *path, int64_t off, uint8_t *buf, int n) {
    AVIOContext *io = NULL;
    if (avio_open2(&io, path, AVIO_FLAG_READ, NULL, NULL) < 0) return -1;
    int r = avio_seek(io, off, SEEK_SET) < 0 ? -1 : avio_read(io, buf, n);
    avio_closep(&io);
    return r;
}

// Names in a folder ending in `ext` (case-insensitive), sorted. Returns the count; *out av_free'd by the caller
// (each name and the array).
static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static int list_dir(const char *dir, const char *ext, char ***out) {
    char **v = NULL;
    int n = 0, cap = 0;
    size_t el = strlen(ext);
#ifdef _WIN32
    char *pat = join(dir, "*");
    wchar_t wpat[1024];
    if (!pat || !MultiByteToWideChar(CP_UTF8, 0, pat, -1, wpat, 1024)) { av_free(pat); *out = NULL; return 0; }
    av_free(pat);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(wpat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            char name[1024];
            if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, sizeof(name), NULL, NULL)) continue;
#else
    DIR *dh = opendir(dir);
    struct dirent *e;
    if (dh) {
        while ((e = readdir(dh))) {
            const char *name = e->d_name;
#endif
            size_t nl = strlen(name);
            if (nl < el) continue;
            int match = 1;
            for (size_t i = 0; i < el; i++) {
                char c = name[nl - el + i];
                if (c >= 'A' && c <= 'Z') c += 32;
                if (c != ext[i]) { match = 0; break; }
            }
            if (!match) continue;
            if (n == cap) {
                cap = cap ? cap * 2 : 64;
                char **nv = av_realloc_array(v, cap, sizeof(*v));
                if (!nv) break;
                v = nv;
            }
            v[n++] = av_strdup(name);
#ifdef _WIN32
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
#else
        }
        closedir(dh);
    }
#endif
    if (n) qsort(v, (size_t)n, sizeof(*v), cmp_str);
    *out = v;
    return n;
}
static void free_list(char **v, int n) { for (int i = 0; i < n; i++) av_free(v[i]); av_free(v); }

static void lang_from(char out[4], const uint8_t *p, int n) {
    int k = 0;
    for (int i = 0; i < n && k < 3; i++) {
        char c = (char)p[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c >= 'a' && c <= 'z') out[k++] = c;
    }
    out[k] = 0;
    if (k < 2) out[0] = 0;
}

static void add_lang(Title *t, int id, const char *lang) {
    if (t->n_lang < MAXLANG && lang[0]) {
        t->lang[t->n_lang].id = id;
        memcpy(t->lang[t->n_lang].lang, lang, 4);
        t->n_lang++;
    }
}

static void free_title(Title *t) {
    av_freep(&t->seg);
    av_freep(&t->chap);
    memset(t, 0, sizeof(*t));
}

// The disc's kind and the folder holding VIDEO_TS / BDMV. *top: av_free'd by the caller.
static int find_root(const char *root, char **top) {
    *top = NULL;
    if (!root || !*root) return PC_DISC_NONE;
    char *a = join(root, "VIDEO_TS/VIDEO_TS.IFO"), *b = join(root, "BDMV/index.bdmv");
    char *c = join(root, "VIDEO_TS.IFO"), *d = join(root, "index.bdmv");
    int type = PC_DISC_NONE;
    if (a && exists(a)) { type = PC_DISC_DVD; *top = av_strdup(root); }
    else if (b && exists(b)) { type = PC_DISC_BLURAY; *top = av_strdup(root); }
    else if ((c && exists(c)) || (d && exists(d))) {   // the VIDEO_TS / BDMV folder itself: its parent
        type = c && exists(c) ? PC_DISC_DVD : PC_DISC_BLURAY;
        char *p = av_strdup(root);
        size_t n = strlen(p);
        while (n > 0 && (p[n - 1] == '/' || p[n - 1] == '\\')) p[--n] = 0;
        while (n > 0 && p[n - 1] != '/' && p[n - 1] != '\\') p[--n] = 0;
        if (n == 0) { av_free(p); p = av_strdup("."); }
        *top = p;
    }
    av_free(a); av_free(b); av_free(c); av_free(d);
    return type;
}

// find_root, retried for up to 8 s while nothing is found: an optical drive that has spun down (or just been given a
// disc) answers "not ready" at first instead of waiting. A folder or an ISO answers at once either way.
static int find_root_patient(const char *root, char **top) {
    int type = find_root(root, top);
    for (int k = 0; type == PC_DISC_NONE && k < 16; k++) {
        pc_sleep_us(500000);
        type = find_root(root, top);
    }
    return type;
}

// ---------------------------------------------------------------- DVD

static double bcd(uint8_t x) { return (x >> 4) * 10 + (x & 15); }
static double dvd_time(const uint8_t *p) {
    double fps = (p[3] >> 6) == 3 ? 30000.0 / 1001 : 25;
    return bcd(p[0]) * 3600 + bcd(p[1]) * 60 + bcd(p[2]) + bcd(p[3] & 0x3F) / fps;
}

typedef struct {
    char top[1024];
    uint8_t *vmg; int vmg_len;
    int n_titles;
} Dvd;

static int dvd_load(Dvd *v, const char *top) {
    memset(v, 0, sizeof(*v));
    if (!top) return -1;
    snprintf(v->top, sizeof(v->top), "%s", top);
    char *p = join(top, "VIDEO_TS/VIDEO_TS.IFO");
    v->vmg = p ? slurp(p, 4 << 20, &v->vmg_len) : NULL;
    av_free(p);
    if (!v->vmg || v->vmg_len < 0x100 || memcmp(v->vmg, "DVDVIDEO-VMG", 12)) return -1;
    int64_t tt = (int64_t)be32(v->vmg + 0xC4) * SECTOR;
    if (tt <= 0 || tt + 8 > v->vmg_len) return -1;
    v->n_titles = be16(v->vmg + tt);
    if (tt + 8 + 12 * v->n_titles > v->vmg_len) v->n_titles = (int)((v->vmg_len - tt - 8) / 12);
    return v->n_titles > 0 ? 0 : -1;
}

static char *vts_name(const Dvd *v, int vts, int part) {
    char name[64];
    snprintf(name, sizeof(name), part == 0 ? "VIDEO_TS/VTS_%02d_0.IFO" : "VIDEO_TS/VTS_%02d_%d.VOB", vts, part);
    return join(v->top, name);
}

// YCrCb (BT.601, video range) -> "rrggbb"
static uint32_t ycc_rgb(uint32_t e) {
    double y = ((e >> 16) & 255) - 16, cr = ((e >> 8) & 255) - 128, cb = (e & 255) - 128;
    double r = 1.164 * y + 1.596 * cr, g = 1.164 * y - 0.813 * cr - 0.391 * cb, b = 1.164 * y + 2.018 * cb;
    int R = (int)fmax(0, fmin(255, r + 0.5)), G = (int)fmax(0, fmin(255, g + 0.5)), B = (int)fmax(0, fmin(255, b + 0.5));
    return (uint32_t)(R << 16 | G << 8 | B);
}

// Title `i` (0-based). files/sizes: the title set's VOBs, filled when `files` is given (for playing).
static int dvd_title(Dvd *v, int i, Title *t, char ***files, int64_t **sizes, int *n_files) {
    memset(t, 0, sizeof(*t));
    if (i < 0 || i >= v->n_titles) return -1;
    const uint8_t *e = v->vmg + be32(v->vmg + 0xC4) * SECTOR + 8 + 12 * i;
    t->number = i + 1;
    t->angles = e[1] ? e[1] : 1;
    int vts = e[6], ttn = e[7];
    char *ip = vts_name(v, vts, 0);
    int len = 0;
    uint8_t *ifo = ip ? slurp(ip, 16 << 20, &len) : NULL;
    av_free(ip);
    if (!ifo || len < 0x400 || memcmp(ifo, "DVDVIDEO-VTS", 12)) { av_free(ifo); return -1; }
    int ret = -1;
    int64_t ptt = (int64_t)be32(ifo + 0xC8) * SECTOR, pgcit = (int64_t)be32(ifo + 0xCC) * SECTOR;
    if (ptt <= 0 || pgcit <= 0 || ptt + 8 > len || pgcit + 8 > len) goto done;
    int wide = ((be16(ifo + 0x200) >> 10) & 3) == 3;
    t->sub_w = 720;
    t->sub_h = ((be16(ifo + 0x200) >> 12) & 3) == 1 ? 576 : 480;   // PAL : NTSC
    // the title's chapters (part of title: program chain + program)
    int n_srpt = be16(ifo + ptt);
    if (ttn < 1 || ttn > n_srpt || ptt + 8 + 4 * (int64_t)n_srpt > len) goto done;
    uint32_t a = be32(ifo + ptt + 8 + 4 * (ttn - 1));
    uint32_t b = ttn < n_srpt ? be32(ifo + ptt + 8 + 4 * ttn) : be32(ifo + ptt + 4) + 1;
    int n_ptt = b > a ? (int)((b - a) / 4) : 0;
    if (n_ptt <= 0 || a < 8 || ptt + (int64_t)b > len) goto done;
    const uint8_t *pt = ifo + ptt + a;
    // program chains in the order the chapters first use them
    int pgcs[64], n_pgc = 0;
    for (int k = 0; k < n_ptt; k++) {
        int pg = be16(pt + 4 * k), seen = 0;
        for (int j = 0; j < n_pgc; j++) seen |= pgcs[j] == pg;
        if (!seen && n_pgc < 64) pgcs[n_pgc++] = pg;
    }
    t->seg = av_calloc(MAXSEG, sizeof(Seg));
    t->chap = av_calloc(n_ptt + 1, sizeof(double));
    if (!t->seg || !t->chap) goto done;
    int n_pgci = be16(ifo + pgcit);
    if (pgcit + 8 + 8 * (int64_t)n_pgci > len) n_pgci = (int)((len - pgcit - 8) / 8);
    double tt = 0;
    double pgc_t0[64];
    for (int j = 0; j < n_pgc; j++) {
        pgc_t0[j] = tt;
        if (pgcs[j] < 1 || pgcs[j] > n_pgci) continue;
        int64_t po = pgcit + be32(ifo + pgcit + 8 + 8 * (pgcs[j] - 1) + 4);
        if (po + 0xEC > len) continue;
        const uint8_t *pgc = ifo + po;
        int n_cells = pgc[3];
        int cpo = be16(pgc + 0xE8);
        if (j == 0) {
            // audio and subpicture streams: logical number -> physical stream id, with languages
            t->n_audio = 0;
            for (int k = 0; k < 8 && k < (int)be16(ifo + 0x202); k++) {
                unsigned ctl = be16(pgc + 0x0C + 2 * k);
                if (!(ctl & 0x8000)) continue;
                int phys = (ctl >> 8) & 7;
                const uint8_t *at = ifo + 0x204 + 8 * k;
                int mode = at[0] >> 5;
                int id = mode == 0 ? 0x80 + phys : mode == 6 ? 0x88 + phys : mode == 4 ? 0xA0 + phys : 0x1C0 + phys;
                char l[4];
                lang_from(l, at + 2, 2);
                add_lang(t, id, l);
                t->n_audio++;
            }
            for (int k = 0; k < 32 && k < (int)be16(ifo + 0x254); k++) {
                uint32_t ctl = be32(pgc + 0x1C + 4 * k);
                if (!(ctl & 0x80000000u)) continue;
                int phys = wide ? (ctl >> 16) & 31 : (ctl >> 24) & 31;
                int id = 0x20 + phys, dup = 0;
                for (int q = 0; q < t->n_sub_ids; q++) dup |= t->sub_ids[q] == id;
                if (dup) continue;
                t->sub_ids[t->n_sub_ids++] = id;
                char l[4];
                lang_from(l, ifo + 0x256 + 6 * k + 2, 2);
                add_lang(t, id, l);
            }
            t->n_subs = t->n_sub_ids;
            for (int k = 0; k < 16; k++) t->palette[k] = ycc_rgb(be32(pgc + 0xA4 + 4 * k));
            t->has_palette = 1;
        }
        if (!cpo || po + cpo + 24 * (int64_t)n_cells > len) continue;
        for (int c = 0; c < n_cells && t->n_seg < MAXSEG; c++) {
            const uint8_t *cell = pgc + cpo + 24 * c;
            int mode = cell[0] >> 6, type = (cell[0] >> 4) & 3;
            if (type == 1 && mode > 1) continue;   // angle block: the first angle only
            Seg *s = &t->seg[t->n_seg++];
            s->first = be32(cell + 8);
            s->last = be32(cell + 20);
            s->dur = dvd_time(cell + 4);
            s->t0 = tt;
            tt += s->dur;
        }
    }
    t->duration = tt;
    // chapter k starts at its program's entry cell
    for (int k = 0; k < n_ptt; k++) {
        int pg = be16(pt + 4 * k), pgn = be16(pt + 4 * k + 2), j = 0;
        while (j < n_pgc && pgcs[j] != pg) j++;
        if (j == n_pgc || pg < 1 || pg > n_pgci) continue;
        int64_t po = pgcit + be32(ifo + pgcit + 8 + 8 * (pg - 1) + 4);
        if (po + 0xEC > len) continue;
        const uint8_t *pgc = ifo + po;
        int pmo = be16(pgc + 0xE6), cpo = be16(pgc + 0xE8);
        if (!pmo || pgn < 1 || pgn > pgc[2] || po + pmo + pgn > len) continue;
        int entry = pgc[pmo + pgn - 1];
        double ct = pgc_t0[j];
        for (int c = 0; c < entry - 1 && c < pgc[3] && po + cpo + 24 * (int64_t)(c + 1) <= len; c++) {
            const uint8_t *cell = pgc + cpo + 24 * c;
            if (((cell[0] >> 4) & 3) == 1 && (cell[0] >> 6) > 1) continue;
            ct += dvd_time(cell + 4);
        }
        t->chap[t->n_chap++] = ct;
    }
    if (files) {
        // the title set's VOBs 1..9, as one sector space
        *n_files = 0;
        *files = av_calloc(10, sizeof(char *));
        *sizes = av_calloc(10, sizeof(int64_t));
        if (!*files || !*sizes) goto done;
        for (int part = 1; part <= 9; part++) {
            char *f = vts_name(v, vts, part);
            int64_t sz = f ? file_size(f) : -1;
            if (sz <= 0) { av_free(f); break; }
            (*files)[*n_files] = f;
            (*sizes)[*n_files] = sz;
            (*n_files)++;
        }
        if (!*n_files) goto done;
    }
    ret = 0;
done:
    av_free(ifo);
    if (ret < 0) free_title(t);
    return ret;
}

// ---------------------------------------------------------------- Blu-ray

typedef struct { char clip[6]; uint32_t in, out; } Item;

// One playlist. files/sizes as for DVD (one per play item, which may repeat a clip).
static int bd_playlist(const char *top, const char *name, Title *t, Item **items_out, int *n_items_out) {
    memset(t, 0, sizeof(*t));
    char rel[64];
    snprintf(rel, sizeof(rel), "BDMV/PLAYLIST/%s", name);
    char *p = join(top, rel);
    int len = 0;
    uint8_t *b = p ? slurp(p, 4 << 20, &len) : NULL;
    av_free(p);
    if (!b || len < 40 || memcmp(b, "MPLS", 4)) { av_free(b); return -1; }
    int ret = -1;
    t->number = atoi(name);
    t->angles = 1;
    uint32_t pl = be32(b + 8), mk = be32(b + 12);
    if ((int64_t)pl + 10 > len) goto done;
    int n = be16(b + pl + 6);
    if (n <= 0 || n > MAXSEG) goto done;
    Item *it = av_calloc(n, sizeof(Item));
    t->seg = av_calloc(n, sizeof(Seg));
    if (!it || !t->seg) { av_free(it); goto done; }
    uint32_t o = pl + 10;
    int kl = 0;
    for (int i = 0; i < n; i++) {
        if (o + 36 > (uint32_t)len) { av_free(it); goto done; }
        unsigned ilen = be16(b + o);
        if (ilen < 34 || o + 2 + ilen > (uint32_t)len) { av_free(it); goto done; }   // an item past the file's end
        const uint32_t end = o + 2 + ilen;
        memcpy(it[i].clip, b + o + 2, 5);
        it[i].in = be32(b + o + 14);
        it[i].out = be32(b + o + 18);
        if (i == 0) {
            // the stream table: video PID, audio and subtitle PIDs with languages
            uint32_t q = o + 34;
            if (b[o + 12] & 0x10) q += 2 + 10 * (b[o + 34] > 0 ? b[o + 34] - 1 : 0);   // multi-angle
            if (q + 16 <= end) {
                int nv = b[q + 4], na = b[q + 5], npg = b[q + 6], nig = b[q + 7];
                uint32_t e = q + 16;
                for (int k = 0; k < nv + na + npg + nig && e + 2 < end; k++) {
                    int el = b[e], type = b[e + 1];
                    uint32_t a = e + 1 + el;
                    // the entry (at least 6 bytes for its PID) and its attributes (at least 6 for a language) inside the item
                    if (el < 5 || a + 1 >= end || a + 1 + b[a] > end || b[a] < 1) break;
                    int pid = type == 1 ? (int)be16(b + e + 2) : type == 2 ? (int)be16(b + e + 4) : (int)be16(b + e + 3);
                    int al = b[a], coding = b[a + 1];
                    if (al < 5 && ((k >= nv && k < nv + na) || (k >= nv + na && k < nv + na + npg))) { e = a + 1 + al; continue; }
                    char l[4] = "";
                    if (k >= nv && k < nv + na) { lang_from(l, b + a + 3, 3); t->n_audio++; }
                    else if (k >= nv + na && k < nv + na + npg) { lang_from(l, b + a + (coding == 0x92 ? 3 : 2), 3); t->n_subs++; }
                    if (k < nv && !t->video_pid && type == 1) t->video_pid = pid;
                    if (type == 1) add_lang(t, pid, l);
                    e = a + 1 + al;
                }
            }
        }
        Seg *s = &t->seg[i];
        s->dur = (it[i].out > it[i].in ? it[i].out - it[i].in : 0) / 45000.0;
        s->t0 = t->duration;
        s->pts0 = (int64_t)it[i].in * 2;
        t->duration += s->dur;
        kl += snprintf(t->clip_key + kl, kl < (int)sizeof(t->clip_key) ? sizeof(t->clip_key) - kl : 0, "%.5s:%u-%u;",
                       it[i].clip, it[i].in, it[i].out);
        if (kl >= (int)sizeof(t->clip_key)) kl = sizeof(t->clip_key) - 1;
        o += 2 + ilen;
    }
    t->n_seg = n;
    // chapters: entry marks
    if (mk && (int64_t)mk + 6 <= len) {
        int nm = be16(b + mk + 4);
        t->chap = av_calloc(nm + 1, sizeof(double));
        for (int k = 0; t->chap && k < nm && (int64_t)mk + 6 + 14 * (k + 1) <= len; k++) {
            const uint8_t *m = b + mk + 6 + 14 * k;
            int item = be16(m + 2);
            if (m[1] != 1 || item >= n) continue;
            double ct = t->seg[item].t0 + ((double)be32(m + 4) - it[item].in) / 45000.0;
            if (ct >= 0 && ct < t->duration && t->n_chap < MAXCHAP) t->chap[t->n_chap++] = ct;
        }
    }
    *items_out = it;
    *n_items_out = n;
    ret = 0;
done:
    av_free(b);
    if (ret < 0) free_title(t);
    return ret;
}

typedef struct { char name[16]; double dur; int chapters; } BdEntry;

// The listed playlists: a minute or more, no repeats of the same clips, in number order. Returns the count.
static int bd_list(const char *top, BdEntry **out) {
    *out = NULL;
    char *dir = join(top, "BDMV/PLAYLIST");
    char **names = NULL;
    int n = dir ? list_dir(dir, ".mpls", &names) : 0;
    av_free(dir);
    BdEntry *v = n ? av_calloc(n, sizeof(BdEntry)) : NULL;
    char (*keys)[512] = n ? av_calloc(n, 512) : NULL;
    int m = 0;
    for (int i = 0; v && keys && i < n; i++) {
        Title t;
        Item *it = NULL;
        int ni = 0;
        if (bd_playlist(top, names[i], &t, &it, &ni) < 0) continue;
        int dup = 0;
        for (int j = 0; j < m; j++) dup |= !strcmp(keys[j], t.clip_key);
        if (!dup && t.duration >= 60) {
            snprintf(v[m].name, sizeof(v[m].name), "%s", names[i]);
            v[m].dur = t.duration;
            v[m].chapters = t.n_chap;
            snprintf(keys[m], 512, "%s", t.clip_key);
            m++;
        }
        av_free(it);
        free_title(&t);
    }
    free_list(names, n);
    av_free(keys);
    if (!m) av_freep(&v);
    *out = v;
    return m;
}

// The PTS (90 kHz) of the first PES start of `pid` at or after byte `pos` of an M2TS file, and that packet's
// position. -1 if none within 4 MB.
static int64_t m2ts_pts_at(AVIOContext *io, int64_t pos, int pid, int64_t *at) {
    uint8_t buf[192 * 64];
    pos -= pos % 192;
    for (int64_t scanned = 0; scanned < (4 << 20); scanned += sizeof(buf)) {
        if (avio_seek(io, pos + scanned, SEEK_SET) < 0) return -1;
        int r = avio_read(io, buf, sizeof(buf));
        if (r < 192) return -1;
        for (int k = 0; k + 192 <= r; k += 192) {
            const uint8_t *p = buf + k + 4;
            if (p[0] != 0x47 || !(p[1] & 0x40) || ((p[1] & 0x1F) << 8 | p[2]) != pid) continue;
            int off = 4;
            if (p[3] & 0x20) off += 1 + p[4];
            if (!(p[3] & 0x10) || off + 14 > 188) continue;
            const uint8_t *h = p + off;
            if (h[0] || h[1] || h[2] != 1 || !(h[7] & 0x80)) continue;
            const uint8_t *q = h + 9;
            *at = pos + scanned + k;
            return ((int64_t)(q[0] & 0x0E) << 29) | (q[1] << 22) | ((q[2] & 0xFE) << 14) | (q[3] << 7) | (q[4] >> 1);
        }
        if (r < (int)sizeof(buf)) return -1;
    }
    return -1;
}

// Largest packet position in [lo, hi) whose PES (of pid) has PTS <= target: binary search.
static int64_t m2ts_find(AVIOContext *io, int64_t lo, int64_t hi, int pid, int64_t target) {
    int64_t best = lo, at;
    lo -= lo % 192;
    while (hi - lo > 192 * 512) {
        int64_t mid = lo + ((hi - lo) / 2 / 192) * 192;
        int64_t pts = m2ts_pts_at(io, mid, pid, &at);
        if (pts < 0 || at >= hi) { hi = mid; continue; }
        if (pts <= target) { best = at; lo = at + 192; }
        else hi = mid;
    }
    // the last stretch: scan PES starts in order
    for (int64_t p = lo; p < hi;) {
        int64_t pts = m2ts_pts_at(io, p, pid, &at);
        if (pts < 0 || at >= hi || pts > target) break;
        best = at;
        p = at + 192;
    }
    return best;
}

// ---------------------------------------------------------------- probing (with a one-disc cache)

typedef struct {
    char root[1024];
    int type, protection, n;
    double *dur;
    int *chap, *number, *angles, *audio, *subs;
    char (*bdname)[16];
} Cache;

static pc_mutex cache_lock;
static int cache_init;
static Cache cache;

static void cache_clear(void) {
    av_freep(&cache.dur); av_freep(&cache.chap); av_freep(&cache.number); av_freep(&cache.angles);
    av_freep(&cache.audio); av_freep(&cache.subs); av_freep(&cache.bdname);
    memset(&cache, 0, sizeof(cache));
}

static int check_protection(const char *root, int index);

static int cache_fill(const char *root) {
    if (cache.root[0] && !strcmp(cache.root, root)) return cache.type ? 0 : -1;
    cache_clear();
    snprintf(cache.root, sizeof(cache.root), "%s", root);
    char *top = NULL;
    int type = find_root_patient(root, &top);
    if (type == PC_DISC_DVD) {
        Dvd v;
        if (dvd_load(&v, top) == 0) {
            int n = v.n_titles;
            cache.dur = av_calloc(n, sizeof(double)); cache.chap = av_calloc(n, sizeof(int));
            cache.number = av_calloc(n, sizeof(int)); cache.angles = av_calloc(n, sizeof(int));
            cache.audio = av_calloc(n, sizeof(int)); cache.subs = av_calloc(n, sizeof(int));
            for (int i = 0; cache.subs && i < n; i++) {
                Title t;
                if (dvd_title(&v, i, &t, NULL, NULL, NULL) < 0) { cache.number[i] = i + 1; continue; }
                cache.dur[i] = t.duration; cache.chap[i] = t.n_chap; cache.number[i] = t.number;
                cache.angles[i] = t.angles; cache.audio[i] = t.n_audio; cache.subs[i] = t.n_subs;
                free_title(&t);
            }
            cache.n = cache.subs ? n : 0;
        }
        av_free(v.vmg);
    } else if (type == PC_DISC_BLURAY) {
        BdEntry *e = NULL;
        int n = bd_list(top, &e);
        if (n > 0) {
            cache.dur = av_calloc(n, sizeof(double)); cache.chap = av_calloc(n, sizeof(int));
            cache.number = av_calloc(n, sizeof(int)); cache.angles = av_calloc(n, sizeof(int));
            cache.audio = av_calloc(n, sizeof(int)); cache.subs = av_calloc(n, sizeof(int));
            cache.bdname = av_calloc(n, 16);
            for (int i = 0; cache.bdname && i < n; i++) {
                Title t;
                Item *it = NULL;
                int ni = 0;
                snprintf(cache.bdname[i], 16, "%s", e[i].name);
                cache.dur[i] = e[i].dur; cache.chap[i] = e[i].chapters; cache.number[i] = atoi(e[i].name);
                cache.angles[i] = 1;
                if (bd_playlist(top, e[i].name, &t, &it, &ni) == 0) { cache.audio[i] = t.n_audio; cache.subs[i] = t.n_subs; }
                av_free(it);
                free_title(&t);
            }
            cache.n = cache.bdname ? n : 0;
        }
        av_free(e);
    }
    av_free(top);
    cache.type = cache.n > 0 ? type : PC_DISC_NONE;
    if (cache.type) {
        int main = 0;
        for (int i = 1; i < cache.n; i++)
            if (cache.dur[i] > cache.dur[main] + 1 || (fabs(cache.dur[i] - cache.dur[main]) <= 1 && cache.chap[i] > cache.chap[main]))
                main = i;
        cache.protection = check_protection(root, main);
    }
    return cache.type ? 0 : -1;
}

static int main_index(void) {
    int main = 0;
    for (int i = 1; i < cache.n; i++)
        if (cache.dur[i] > cache.dur[main] + 1 || (fabs(cache.dur[i] - cache.dur[main]) <= 1 && cache.chap[i] > cache.chap[main]))
            main = i;
    return main;
}

int pc_disc_probe(const char *root, PCDiscInfo *out) {
    memset(out, 0, sizeof(*out));
    if (!cache_init) { pc_mutex_init(&cache_lock); cache_init = 1; }
    pc_mutex_lock(&cache_lock);
    int r = cache_fill(root);
    if (r == 0) {
        out->type = cache.type;
        out->protection = cache.protection;
        out->titles = cache.n;
        out->main_title = main_index();
    }
    pc_mutex_unlock(&cache_lock);
    return r;
}

int pc_disc_title(const char *root, int index, PCDiscTitle *out) {
    memset(out, 0, sizeof(*out));
    if (!cache_init) { pc_mutex_init(&cache_lock); cache_init = 1; }
    pc_mutex_lock(&cache_lock);
    int r = cache_fill(root);
    if (r == 0 && index >= 0 && index < cache.n) {
        out->duration = cache.dur[index];
        out->chapters = cache.chap[index];
        out->angles = cache.angles[index];
        out->number = cache.number[index];
        out->audio_tracks = cache.audio[index];
        out->subtitle_tracks = cache.subs[index];
    } else r = -1;
    pc_mutex_unlock(&cache_lock);
    return r;
}

// ---------------------------------------------------------------- opening a title

static void build_pieces(PCDisc *d) {
    // segments -> pieces of files, laid end to end
    // a cell can span any number of the title's VOB files (a whole film in one cell spans them all)
    int cap = d->t.n_seg * (d->bluray ? 1 : d->n_files + 1) + 8;
    d->pc = av_calloc(cap, sizeof(Piece));
    int64_t v = 0;
    for (int k = 0; d->pc && k < d->t.n_seg; k++) {
        Seg *s = &d->t.seg[k];
        s->vstart = v;
        if (d->bluray) {
            if (d->n_pc < cap) d->pc[d->n_pc++] = (Piece){s->file, s->first, s->last - s->first, v};
            v += s->last - s->first;
        } else {
            // sectors [first, last] across VTS_nn_1..9.VOB
            int64_t from = s->first * SECTOR, to = (s->last + 1) * SECTOR, base = 0;
            for (int f = 0; f < d->n_files && from < to; f++) {
                int64_t fe = base + d->file_size[f];
                if (from < fe) {
                    int64_t e = to < fe ? to : fe;
                    if (d->n_pc < cap) d->pc[d->n_pc++] = (Piece){f, from - base, e - from, v};
                    v += e - from;
                    from = e;
                }
                base = fe;
            }
        }
        s->vlen = v - s->vstart;
    }
    d->size = v;
}

// The title VOB sector space: read one sector.
static int dvd_sector(PCDisc *d, int64_t sector, uint8_t *buf) {
    int64_t off = sector * SECTOR, base = 0;
    for (int f = 0; f < d->n_files; f++) {
        if (off < base + d->file_size[f]) return read_at(d->files[f], off - base, buf, SECTOR) == SECTOR ? 0 : -1;
        base += d->file_size[f];
    }
    return -1;
}

// The start time (vobu_s_ptm) of the navigation pack at or after `sector`, within `limit` sectors; *at its sector.
static int64_t dvd_nav_pts(PCDisc *d, int64_t sector, int64_t limit, int64_t *at) {
    uint8_t b[SECTOR];
    for (int64_t s = sector; s < sector + 64 && s <= limit; s++) {
        if (dvd_sector(d, s, b) < 0) return -1;
        if (!b[0x26] && !b[0x27] && b[0x28] == 1 && b[0x29] == 0xBF && b[0x2C] == 0) {
            *at = s;
            return be32(b + 0x39);
        }
    }
    return -1;
}

// One sector, retried for up to 4 s: a drive that has just been given a disc, or has spun down, can report
// "not ready" instead of waiting (1.10.0 took that for copy protection).
static int dvd_sector_patient(PCDisc *d, int64_t sector, uint8_t *buf) {
    for (int k = 0; k < 8; k++) {
        if (dvd_sector(d, sector, buf) == 0) return 0;
        pc_sleep_us(500000);
    }
    return -1;
}

// DVD CSS: scrambled sound / picture packets among the first sectors of the title. 1 scrambled, 0 not, -1 the
// sectors can't be read (a dirty or damaged disc, or a drive refusing a protected one: not called CSS any more,
// since that told owners of unprotected discs theirs were encrypted).
static int dvd_scrambled(PCDisc *d) {
    uint8_t b[SECTOR];
    const Seg *s = &d->t.seg[0];
    int scrambled = 0, clear = 0;
    for (int64_t sec = s->first; sec < s->first + 128 && sec <= s->last; sec++) {
        if (dvd_sector_patient(d, sec, b) < 0) return scrambled ? 1 : -1;
        if (b[0] || b[1] || b[2] != 1 || b[3] != 0xBA) continue;
        int o = 14 + (b[13] & 7);
        while (o + 9 < SECTOR && !b[o] && !b[o + 1] && b[o + 2] == 1) {
            int id = b[o + 3];
            if ((id >= 0xC0 && id <= 0xEF) || id == 0xBD) {
                if (b[o + 6] & 0x30) scrambled++; else clear++;
            }
            o += 6 + be16(b + o + 4);
        }
        if (scrambled >= 2) return 1;
    }
    return scrambled && !clear;   // one flagged packet among clear ones is a bad bit, not CSS
}

// Blu-ray AACS: an aligned unit (32 packets) that is encrypted (its copy-permission bits set, or the packets
// after its first 16 bytes don't line up).
static int m2ts_encrypted(const char *path, int64_t off) {
    uint8_t b[6144];
    if (read_at(path, off - off % 6144, b, sizeof(b)) != (int)sizeof(b)) return 0;
    if (b[0] & 0xC0) return 1;
    for (int k = 1; k < 32; k++) if (b[192 * k + 4] != 0x47) return 1;
    return 0;
}

PCDisc *pc_disc_open(const char *root, int index, char *err, int errlen) {
    if (!cache_init) { pc_mutex_init(&cache_lock); cache_init = 1; }
    PCDiscInfo info;
    if (pc_disc_probe(root, &info) < 0) { snprintf(err, errlen, "Not a DVD or Blu-ray disc"); return NULL; }
    if (index < 0 || index >= info.titles) { snprintf(err, errlen, "No such title"); return NULL; }
    PCDisc *d = av_mallocz(sizeof(PCDisc));
    if (!d) return NULL;
    char *top = NULL;
    // looked up again (the probe's answer may be from a while ago): the drive may have spun down since
    int now = find_root_patient(root, &top);
    int ok = 0;
    if (now != info.type || !top) {
        pc_trace("disc: %s not found again (type %d)", root, now);
        snprintf(err, errlen, "The disc can't be read just now: wait for the drive to settle and try again, or "
                              "check that the disc is clean");
        av_free(top);
        av_free(d);
        return NULL;
    }
    pc_trace("disc: open %s title %d (%s, %d titles, protection %d)", root, index,
             info.type == PC_DISC_DVD ? "DVD" : "Blu-ray", info.titles, info.protection);
    if (info.type == PC_DISC_DVD) {
        Dvd v;
        if (dvd_load(&v, top) == 0 && dvd_title(&v, index, &d->t, &d->files, &d->file_size, &d->n_files) == 0 && d->t.n_seg > 0) {
            pc_trace("disc: %d cells, %d VOB files, %.0f s", d->t.n_seg, d->n_files, d->t.duration);
            for (int f = 0; f < d->n_files; f++) pc_trace("disc:   %s %lld bytes", d->files[f], (long long)d->file_size[f]);
            build_pieces(d);
            pc_trace("disc: %d pieces, %lld bytes", d->n_pc, (long long)d->size);
            // each cell's starting timestamp, from its first navigation pack
            for (int k = 0; k < d->t.n_seg; k++) {
                Seg *s = &d->t.seg[k];
                int64_t at = 0, pts = dvd_nav_pts(d, s->first, s->last, &at);
                s->pts0 = pts >= 0 ? pts : (k > 0 ? d->t.seg[k - 1].pts0 + (int64_t)(d->t.seg[k - 1].dur * 90000) : 0);
            }
            pc_trace("disc: cell timestamps read");
            int scr = dvd_scrambled(d);
            pc_trace("disc: scrambled %d", scr);
            if (scr > 0) snprintf(err, errlen, "This DVD is copy-protected (CSS). Copy it with MakeMKV first.");
            else if (scr < 0) snprintf(err, errlen, "Could not read the start of this title: the disc may be dirty or "
                                                    "scratched. Clean it and try again, or try another title.");
            else ok = 1;
        } else snprintf(err, errlen, "Could not read the DVD's title");
        av_free(v.vmg);
    } else {
        d->bluray = 1;
        pc_mutex_lock(&cache_lock);
        char name[16];
        snprintf(name, sizeof(name), "%s", cache.bdname && index < cache.n ? cache.bdname[index] : "");
        pc_mutex_unlock(&cache_lock);
        Item *it = NULL;
        int ni = 0;
        if (name[0] && bd_playlist(top, name, &d->t, &it, &ni) == 0 && ni > 0) {
            d->files = av_calloc(ni, sizeof(char *));
            d->file_size = av_calloc(ni, sizeof(int64_t));
            ok = d->files && d->file_size;
            for (int i = 0; ok && i < ni; i++) {
                char rel[64];
                snprintf(rel, sizeof(rel), "BDMV/STREAM/%.5s.m2ts", it[i].clip);
                d->files[i] = join(top, rel);
                d->file_size[i] = d->files[i] ? file_size(d->files[i]) : -1;
                if (d->file_size[i] <= 0) { snprintf(err, errlen, "Missing %s", rel); ok = 0; break; }
                d->n_files++;
                // cut the clip to the play item's in / out times
                Seg *s = &d->t.seg[i];
                s->file = i;
                s->first = 0;
                s->last = d->file_size[i] - d->file_size[i] % 192;
                AVIOContext *io = NULL;
                if (d->t.video_pid && avio_open2(&io, d->files[i], AVIO_FLAG_READ, NULL, NULL) >= 0) {
                    int64_t at;
                    int64_t p0 = m2ts_pts_at(io, 0, d->t.video_pid, &at);
                    if (p0 >= 0 && p0 + 9000 < s->pts0) s->first = m2ts_find(io, 0, s->last, d->t.video_pid, s->pts0);
                    int64_t endpts = (int64_t)it[i].out * 2;
                    int64_t e = m2ts_find(io, s->first, s->last, d->t.video_pid, endpts);
                    int64_t pe = m2ts_pts_at(io, e, d->t.video_pid, &at);
                    if (pe >= 0 && pe >= endpts - 9000) {   // a cut before the clip's end: stop at the next PES after out
                        int64_t nx, pn = m2ts_pts_at(io, e + 192, d->t.video_pid, &nx);
                        if (pn > endpts) s->last = nx;
                    }
                    avio_closep(&io);
                }
            }
            if (ok) {
                build_pieces(d);
                if (m2ts_encrypted(d->files[0], d->t.seg[0].first)) {
                    char *bdsvm = join(top, "BDSVM");
                    char *bdsvm_f = bdsvm ? join(bdsvm, "00000.svm") : NULL;
                    int plus = bdsvm_f && exists(bdsvm_f);
                    av_free(bdsvm); av_free(bdsvm_f);
                    snprintf(err, errlen, "This Blu-ray is copy-protected (%s). Copy it with MakeMKV first.", plus ? "AACS and BD+" : "AACS");
                    ok = 0;
                }
            }
        } else snprintf(err, errlen, "Could not read the Blu-ray's playlist");
        av_free(it);
    }
    av_free(top);
    if (!ok) { pc_disc_close(d); return NULL; }
    if (d->t.has_palette) {
        int n = snprintf(d->sub_extradata, sizeof(d->sub_extradata), "size: %dx%d\npalette: ", d->t.sub_w, d->t.sub_h);
        for (int k = 0; k < 16; k++)
            n += snprintf(d->sub_extradata + n, sizeof(d->sub_extradata) - n, "%06x%s", d->t.palette[k], k < 15 ? ", " : "\n");
    }
    d->io_file = -1;
    return d;
}

static int check_protection(const char *root, int index) {
    // called with cache_lock held: open the title directly
    char *top = NULL;
    int type = find_root(root, &top), prot = PC_DISC_UNPROTECTED;
    if (type == PC_DISC_DVD) {
        Dvd v;
        PCDisc d;
        memset(&d, 0, sizeof(d));
        if (dvd_load(&v, top) == 0 && dvd_title(&v, index, &d.t, &d.files, &d.file_size, &d.n_files) == 0 && d.t.n_seg)
            prot = dvd_scrambled(&d) > 0 ? PC_DISC_CSS : PC_DISC_UNPROTECTED;   // unreadable: opening says so
        av_free(v.vmg);
        for (int i = 0; i < d.n_files; i++) av_free(d.files[i]);
        av_free(d.files); av_free(d.file_size);
        free_title(&d.t);
    } else if (type == PC_DISC_BLURAY && cache.bdname) {
        Title t;
        Item *it = NULL;
        int ni = 0;
        if (bd_playlist(top, cache.bdname[index], &t, &it, &ni) == 0 && ni > 0) {
            char rel[64];
            snprintf(rel, sizeof(rel), "BDMV/STREAM/%.5s.m2ts", it[0].clip);
            char *f = join(top, rel), *svm = join(top, "BDSVM/00000.svm");
            if (f && m2ts_encrypted(f, 0)) prot = svm && exists(svm) ? PC_DISC_BDPLUS : PC_DISC_AACS;
            av_free(f); av_free(svm);
        }
        av_free(it);
        free_title(&t);
    }
    av_free(top);
    return prot;
}

void pc_disc_close(PCDisc *d) {
    if (!d) return;
    if (d->io) avio_closep(&d->io);
    for (int i = 0; i < d->n_files; i++) av_free(d->files[i]);
    av_free(d->files);
    av_free(d->file_size);
    av_free(d->pc);
    free_title(&d->t);
    av_free(d);
}

int pc_disc_is_bluray(const PCDisc *d) { return d->bluray; }
double pc_disc_duration(const PCDisc *d) { return d->t.duration; }
int pc_disc_chapter_count(const PCDisc *d) { return d->t.n_chap; }
double pc_disc_chapter(const PCDisc *d, int i) { return i >= 0 && i < d->t.n_chap ? d->t.chap[i] : 0; }
double pc_disc_base(const PCDisc *d, int k) {
    if (k < 0 || k >= d->t.n_seg) k = 0;
    return d->t.seg[k].t0 - d->t.seg[k].pts0 / 90000.0;
}

const char *pc_disc_language(const PCDisc *d, int id) {
    for (int i = 0; i < d->t.n_lang; i++) if (d->t.lang[i].id == id) return d->t.lang[i].lang;
    return "";
}
int pc_disc_sub_count(const PCDisc *d) { return d->bluray ? 0 : d->t.n_sub_ids; }
int pc_disc_sub_id(const PCDisc *d, int i) { return d->t.sub_ids[i]; }
const char *pc_disc_sub_extradata(const PCDisc *d) { return d->sub_extradata[0] ? d->sub_extradata : NULL; }

// ---------------------------------------------------------------- the byte stream

static int piece_at(const PCDisc *d, int64_t pos) {
    int lo = 0, hi = d->n_pc - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (d->pc[mid].vstart <= pos) lo = mid; else hi = mid - 1;
    }
    return lo;
}

int pc_disc_read(void *opaque, uint8_t *buf, int n) {
    PCDisc *d = opaque;
    int done = 0;
    while (done < n && d->pos < d->size && d->n_pc > 0) {
        const Piece *p = &d->pc[piece_at(d, d->pos)];
        int64_t in = d->pos - p->vstart, left = p->len - in;
        if (in < 0) break;                       // can't happen: pieces start at 0 and are laid end to end
        if (left <= 0) {                         // a gap after this piece: on to the next one, or the end
            int64_t next = p - d->pc + 1 < d->n_pc ? p[1].vstart : d->size;
            if (next <= d->pos) break;
            d->pos = next;
            continue;
        }
        if (d->io_file != p->file) {
            if (d->io) avio_closep(&d->io);
            if (avio_open2(&d->io, d->files[p->file], AVIO_FLAG_READ, NULL, NULL) < 0) { d->io_file = -1; break; }
            d->io_file = p->file;
        }
        if (avio_tell(d->io) != p->off + in && avio_seek(d->io, p->off + in, SEEK_SET) < 0) break;
        int want = (int)(n - done < left ? n - done : left);
        int r = avio_read(d->io, buf + done, want);
        if (r <= 0) { if (!done) return r < 0 ? r : AVERROR_EOF; break; }
        done += r;
        d->pos += r;
    }
    return done ? done : AVERROR_EOF;
}

int64_t pc_disc_seek(void *opaque, int64_t pos, int whence) {
    PCDisc *d = opaque;
    if (whence == AVSEEK_SIZE) return d->size;
    whence &= ~AVSEEK_FORCE;
    if (whence == SEEK_CUR) pos += d->pos;
    else if (whence == SEEK_END) pos += d->size;
    if (pos < 0) return -1;
    d->pos = pos > d->size ? d->size : pos;
    return d->pos;
}

int64_t pc_disc_locate(PCDisc *d, double t, int *seg) {
    if (t < 0) t = 0;
    int k = 0;
    while (k + 1 < d->t.n_seg && d->t.seg[k + 1].t0 <= t) k++;
    Seg *s = &d->t.seg[k];
    *seg = k;
    int64_t target = s->pts0 + (int64_t)((t - s->t0) * 90000);
    if (d->bluray) {
        if (!d->t.video_pid) return s->vstart;
        AVIOContext *io = NULL;
        if (avio_open2(&io, d->files[s->file], AVIO_FLAG_READ, NULL, NULL) < 0) return s->vstart;
        int64_t at = m2ts_find(io, s->first, s->last, d->t.video_pid, target);
        avio_closep(&io);
        return s->vstart + (at - s->first);
    }
    // DVD: the last navigation pack at or before the target, by binary search over the cell's sectors
    int64_t lo = s->first, hi = s->last + 1, best = s->first, at;
    while (hi - lo > 64) {
        int64_t mid = lo + (hi - lo) / 2;
        int64_t pts = dvd_nav_pts(d, mid, s->last, &at);
        if (pts < 0) { hi = mid; continue; }
        if (pts <= target) { best = at; lo = at + 1; }
        else hi = mid;
    }
    for (int64_t sct = lo; sct < hi;) {
        int64_t pts = dvd_nav_pts(d, sct, hi - 1, &at);
        if (pts < 0 || pts > target) break;
        best = at;
        sct = at + 1;
    }
    // bytes before this cell's sector in the stream (cells can span VOB files: pieces are contiguous per cell)
    return s->vstart + (best - s->first) * SECTOR;
}
