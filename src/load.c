/* Loader for the player's copy of the game (minigolf_installer.exe, or the extracted Mini Golf.exe and .xm files).
 * File format knowledge from the public MMF 1.5 notes of KlikBack and from Anaconda's mmfparser (both GPL-3). */
#include "mmf.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#include "../third_party/stb_image.h"
#include "../third_party/bzip2/bzlib.h"

App A;

static char* g_err;
static size_t g_errlen;
static int fail(const char* msg) {
    snprintf(g_err, g_errlen, "%s", msg);
    return -1;
}

static void* xalloc(size_t n) {
    void* p = calloc(1, n ? n : 1);
    if (!p) { fprintf(stderr, "minigolf: out of memory (%zu bytes)\n", n); exit(1); }
    return p;
}

static unsigned rd16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static int rds16(const uint8_t* p) { return (int16_t)rd16(p); }

/* ------------------------------------------------------------------ a bounded view of a buffer */
typedef struct { const uint8_t* p; long n; } Span;
static int g_bad;      /* set when the data runs out: the file is damaged or not the expected one */
static const uint8_t zeros[256];
static const uint8_t* at(Span s, long off, long len) {
    if (off < 0 || len < 0 || off + len > s.n || off > s.n) { g_bad = 1; return zeros; }
    return s.p + off;
}
static unsigned u8_(Span s, long o) { return at(s, o, 1)[0]; }
static unsigned u16_(Span s, long o) { return rd16(at(s, o, 2)); }
static int s16_(Span s, long o) { return rds16(at(s, o, 2)); }
static uint32_t u32_(Span s, long o) { return rd32(at(s, o, 4)); }
static Span sub(Span s, long off, long len) {
    Span r = { zeros, 0 };
    if (off < 0 || len < 0 || off + len > s.n) { g_bad = 1; return r; }
    r.p = s.p + off; r.n = len;
    return r;
}
static Span from(Span s, long off) { return sub(s, off, s.n - off); }
static const char* str_at(Span s, long off) {
    long e = off;
    char* r;
    if (off < 0 || off > s.n) { g_bad = 1; return ""; }
    while (e < s.n && s.p[e]) e++;
    r = xalloc((size_t)(e - off) + 1);
    memcpy(r, s.p + off, (size_t)(e - off));
    return r;
}

/* ------------------------------------------------------------------ Clickteam's deflate variant */
typedef struct { uint16_t count[16]; uint16_t sym[320]; } Tree;
typedef struct { const uint8_t* src; long len, pos; uint32_t bits; int nbits; int bad; } Bits;

static int getbit(Bits* b) {
    int v;
    if (!b->nbits) {
        if (b->pos >= b->len) { b->bad = 1; return 0; }
        b->bits = b->src[b->pos++]; b->nbits = 8;
    }
    v = b->bits & 1; b->bits >>= 1; b->nbits--;
    return v;
}
static unsigned getbits(Bits* b, int n) {
    unsigned v = 0; int i;
    for (i = 0; i < n; i++) v |= (unsigned)getbit(b) << i;
    return v;
}
static void build_tree(Tree* t, const uint8_t* lengths, int n) {
    int off[16], i, sum = 0;
    memset(t->count, 0, sizeof t->count);
    for (i = 0; i < n; i++) t->count[lengths[i]]++;
    t->count[0] = 0;
    for (i = 0; i < 16; i++) { off[i] = sum; sum += t->count[i]; }
    for (i = 0; i < n; i++) if (lengths[i]) t->sym[off[lengths[i]]++] = (uint16_t)i;
}
static int decode(Bits* b, const Tree* t) {
    int sum = 0, cur = 0, len = 0;
    do {
        cur = 2 * cur + getbit(b);
        if (++len > 15 || b->bad) { b->bad = 1; return 256; }
        sum += t->count[len];
        cur -= t->count[len];
    } while (cur >= 0);
    return t->sym[sum + cur];
}
/* Decodes one stream into dst (capacity cap). Returns bytes written, or -1. *used = input bytes consumed. */
static long ct_inflate(const uint8_t* src, long len, uint8_t* dst, long cap, long* used) {
    static const uint16_t lbase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const uint8_t lext[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const uint16_t dbase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const uint8_t dext[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    static const uint8_t order[19] = {18,17,16,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    Bits b = { src, len, 0, 0, 0, 0 };
    long out = 0;
    int final;
    do {
        int kind = (int)getbits(&b, 3);
        final = getbit(&b);
        if (kind == 7) {                       /* stored, no inverted length */
            long n;
            b.nbits = 0;
            if (b.pos + 2 > len) return -1;
            n = rd16(src + b.pos); b.pos += 2;
            if (b.pos + n > len || out + n > cap) return -1;
            memcpy(dst + out, src + b.pos, (size_t)n); b.pos += n; out += n;
        } else if (kind == 5 || kind == 6) {
            static Tree lt, dt;
            uint8_t L[320];
            int i;
            if (kind == 5) {
                for (i = 0; i < 288; i++) L[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                build_tree(&lt, L, 288);
                for (i = 0; i < 32; i++) L[i] = 5;
                build_tree(&dt, L, 32);
            } else {
                int hl = (int)getbits(&b, 5) + 257, hd = (int)getbits(&b, 5) + 1, hc = (int)getbits(&b, 4) + 4, n = 0;
                uint8_t cl[19] = {0};
                static Tree ct;
                for (i = 0; i < hc; i++) cl[order[i]] = (uint8_t)getbits(&b, 3);
                build_tree(&ct, cl, 19);
                if (hl + hd > 320) return -1;
                while (n < hl + hd) {
                    int s = decode(&b, &ct), rep = 0, val = 0;
                    if (b.bad) return -1;
                    if (s < 16) { L[n++] = (uint8_t)s; continue; }
                    if (s == 16) { if (!n) return -1; val = L[n - 1]; rep = (int)getbits(&b, 2) + 3; }
                    else if (s == 17) rep = (int)getbits(&b, 3) + 3;
                    else rep = (int)getbits(&b, 7) + 11;
                    if (n + rep > hl + hd) return -1;
                    while (rep--) L[n++] = (uint8_t)val;
                }
                build_tree(&lt, L, hl);
                build_tree(&dt, L + hl, hd);
            }
            for (;;) {
                int s = decode(&b, &lt);
                if (b.bad) return -1;
                if (s == 256) break;
                if (s < 256) { if (out >= cap) return -1; dst[out++] = (uint8_t)s; }
                else {
                    long n, off, k; int d;
                    s -= 257;
                    if (s >= 29) return -1;
                    n = lbase[s] + (long)getbits(&b, lext[s]);
                    d = decode(&b, &dt);
                    if (d >= 30) return -1;
                    off = dbase[d] + (long)getbits(&b, dext[d]);
                    if (off > out || out + n > cap) return -1;
                    for (k = 0; k < n; k++, out++) dst[out] = dst[out - off];
                }
            }
        } else return -1;
        if (b.bad) return -1;
    } while (!final);
    if (used) *used = b.pos;
    return out;
}

/* ------------------------------------------------------------------ chunk streams */
typedef struct { int id; Span body; } Chunk;
/* Reads the chunk at *o; decompresses if needed (the buffer is kept for the program's life). */
static int next_chunk(Span s, long* o, Chunk* c) {
    unsigned flags;
    uint32_t size;
    Span body;
    if (*o + 8 > s.n) return 0;
    c->id = (int)u16_(s, *o); flags = u16_(s, *o + 2); size = u32_(s, *o + 4);
    if (size > (uint32_t)(s.n - *o - 8)) { g_bad = 1; return 0; }
    body = sub(s, *o + 8, (long)size);
    *o += 8 + (long)size;
    if ((flags & 1) && body.n >= 4) {
        uint32_t want = u32_(body, 0);
        long p = 4, have = 0;
        uint8_t* buf;
        if (want > 16u * 1024 * 1024) { g_bad = 1; return 0; }
        buf = xalloc(want);
        while (have < (long)want && p < body.n) {
            long used = 0, got = ct_inflate(body.p + p, body.n - p, buf + have, (long)want - have, &used);
            if (got <= 0) break;
            have += got; p += used;
        }
        if (have != (long)want) { g_bad = 1; return 0; }
        body.p = buf; body.n = (long)want;
    }
    c->body = body;
    return 1;
}

typedef void (*RecordFn)(int handle, Span data);
static void read_bank(Span b, RecordFn fn) {
    uint32_t n = u32_(b, 0), i;
    long o = 4;
    for (i = 0; i < n && !g_bad; i++) {
        uint32_t handle = u32_(b, o), size = u32_(b, o + 4);
        long used = 0;
        uint8_t* buf;
        Span d;
        o += 8;
        if (size > 16u * 1024 * 1024) { g_bad = 1; return; }
        buf = xalloc(size);
        if (o > b.n || ct_inflate(b.p + o, b.n - o, buf, (long)size, &used) != (long)size) { g_bad = 1; free(buf); return; }
        o += used;
        d.p = buf; d.n = (long)size;
        fn((int)handle, d);
        free(buf);
    }
}

/* ------------------------------------------------------------------ media */
static uint16_t to565(unsigned r, unsigned g, unsigned b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)); }

/* 24-bit BGR, run-length packed, rows padded to an even number of bytes */
static void shape_index(Image* im) {
    int x, y, n = 0;
    im->bits = xalloc((size_t)BITWORDS(im->w) * im->h * 4);                 /* xalloc zeroes */
    for (y = 0; y < im->h; y++) {
        const uint8_t* m = im->mask + (size_t)y * im->w;
        for (x = 0; x < im->w; x++)
            if (m[x]) {
                im->bits[(size_t)y * BITWORDS(im->w) + (x >> 5)] |= 1u << (x & 31);
                if (!x || !m[x - 1]) n++;
            }
    }
    if (im->opaque) return;
    im->run_row = xalloc((size_t)(im->h + 1) * sizeof *im->run_row);
    im->runs = xalloc((size_t)(n ? n : 1) * sizeof *im->runs);
    for (y = n = 0; y < im->h; y++) {
        const uint8_t* m = im->mask + (size_t)y * im->w;
        im->run_row[y] = (uint32_t)n;
        for (x = 0; x < im->w; x++) {
            int from = x;
            if (!m[x]) continue;
            while (x + 1 < im->w && m[x + 1]) x++;
            im->runs[n].x = (uint16_t)from;
            im->runs[n].len = (uint16_t)(x + 1 - from);
            n++;
        }
    }
    im->run_row[im->h] = (uint32_t)n;
}

static void on_image(int h, Span d) {
    Image* im;
    int w, ht, row, pos = 0;
    long p = 24;
    if (h < 0 || h >= MAX_IMAGES) return;
    im = &A.img[h];
    w = (int)u16_(d, 10); ht = (int)u16_(d, 12);
    if (w > 8192 || ht > 8192) { g_bad = 1; return; }
    if (w <= 0 || ht <= 0) return;      /* some slots hold empty images */
    im->w = w; im->h = ht;
    im->hx = s16_(d, 16); im->hy = s16_(d, 18); im->ax = s16_(d, 20); im->ay = s16_(d, 22);
    im->px = xalloc((size_t)w * ht * 2);
    im->mask = xalloc((size_t)w * ht);
    if (d.n - p == (long)(w + (w & 1)) * 3 * ht) {
        /* plain 24-bit BGR, rows padded to an even number of pixels (what this game's pictures are) */
        int x, y, stride = (w + (w & 1)) * 3;
        for (y = 0; y < ht; y++) {
            const uint8_t* q = at(d, p + (long)y * stride, stride);
            for (x = 0; x < w; x++, q += 3) {
                im->px[y * w + x] = to565(q[2], q[1], q[0]);
                im->mask[y * w + x] = (q[0] | q[1] | q[2]) != 0;
            }
        }
    } else {
    /* 24-bit BGR, run-length packed, rows padded to an even number of bytes */
    row = w + ((w * 3) & 1);
    while (p < d.n) {
        unsigned c = u8_(d, p++);
        int lit, k;
        if (!c) break;
        lit = c > 128;
        if (lit) c -= 128;
        for (k = 0; k < (int)c; k++) {
            const uint8_t* q = at(d, p, 3);
            int x = pos % row, y = pos / row;
            if (x < w && y < ht) {
                im->px[y * w + x] = to565(q[2], q[1], q[0]);
                im->mask[y * w + x] = (q[0] | q[1] | q[2]) != 0;
            }
            pos++;
            if (lit) p += 3;
        }
        if (!lit) p += 3;
    }
    }
    im->opaque = !memchr(im->mask, 0, (size_t)w * ht);
    shape_index(im);
}

/* Microsoft ADPCM (wave format 2): blocks of blockalign bytes, each opening with the predictor choice, step and the
 * last two samples of every channel, then 4 bit codes, channels alternating. */
static long ms_adpcm(Span data, int ch, int block, int spb, const int16_t coef[7][2], int ncoef, int16_t* out, long maxframes) {
    static const int adapt[16] = { 230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230 };
    long pos, frames = 0;
    if (block < 7 * ch || spb < 2) return 0;
    for (pos = 0; pos + 7 * ch <= data.n && frames < maxframes; pos += block) {
        long blen = data.n - pos < block ? data.n - pos : block;
        int pred[2], delta[2], s1[2], s2[2], c, n, k;
        const uint8_t* b = data.p + pos;
        long o = 0;
        if (blen < 7 * ch) break;
        for (c = 0; c < ch; c++) pred[c] = b[o++] < ncoef ? b[o - 1] : 0;
        for (c = 0; c < ch; c++) { delta[c] = (int16_t)rd16(b + o); o += 2; }
        for (c = 0; c < ch; c++) { s1[c] = (int16_t)rd16(b + o); o += 2; }
        for (c = 0; c < ch; c++) { s2[c] = (int16_t)rd16(b + o); o += 2; }
        for (c = 0; c < ch; c++) out[(frames) * ch + c] = (int16_t)s2[c];
        for (c = 0; c < ch; c++) out[(frames + 1) * ch + c] = (int16_t)s1[c];
        n = 2;
        for (k = 0; o < blen && frames + n < maxframes && n < spb; ) {
            int nib2 = 2;
            while (nib2--) {
                int code = nib2 == 1 ? b[o] >> 4 : b[o] & 15, sc = k % ch, p, v, sg = code & 8 ? code - 16 : code;
                p = (s1[sc] * coef[pred[sc]][0] + s2[sc] * coef[pred[sc]][1]) / 256;
                v = p + sg * delta[sc];
                if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
                s2[sc] = s1[sc]; s1[sc] = v;
                delta[sc] = adapt[code] * delta[sc] / 256;
                if (delta[sc] < 16) delta[sc] = 16;
                out[(frames + n) * ch + sc] = (int16_t)v;
                k++;
                if (k % ch == 0) { n++; if (n >= spb || frames + n >= maxframes) break; }
            }
            o++;
        }
        frames += n;
    }
    return frames;
}

static void on_sound(int h, Span d) {
    Sound* s;
    long namelen, w, dlen, i, nframes, dpos, cb;
    int tag, ch, bits;
    Span data;
    if (h < 0 || h >= MAX_SOUNDS) return;
    s = &A.snd[h];
    namelen = (long)u32_(d, 18);
    w = 22 + namelen;
    snprintf(s->name, sizeof s->name, "%.*s", (int)(namelen < 23 ? namelen : 23), (const char*)at(d, 22, namelen));
    tag = (int)u16_(d, w); ch = (int)u16_(d, w + 2); s->rate = (int)u32_(d, w + 4); bits = (int)u16_(d, w + 14);
    cb = (long)u16_(d, w + 16);
    dpos = w + 18 + cb;
    dlen = (long)u32_(d, dpos);
    if ((tag != 1 && tag != 2) || (ch != 1 && ch != 2) || (tag == 1 && bits != 8 && bits != 16) || (tag == 2 && bits != 4) || s->rate <= 0) {
        fprintf(stderr, "minigolf: sound %d has an unsupported format (tag %d, %d bit)\n", h, tag, bits);
        return;
    }
    if (dlen > d.n - (dpos + 4)) dlen = d.n - (dpos + 4);
    data = sub(d, dpos + 4, dlen);
    if (tag == 2) {
        int block = (int)u16_(d, w + 12), spb = (int)u16_(d, w + 18), ncoef = (int)u16_(d, w + 20);
        int16_t coef[7][2] = {{0}};
        long maxf = (data.n / (block ? block : 1) + 1) * spb;
        if (ncoef > 7 || spb <= 0 || spb > 8192 || maxf > 16 * 1024 * 1024) { g_bad = 1; return; }
        for (i = 0; i < ncoef; i++) { coef[i][0] = (int16_t)u16_(d, w + 22 + 4 * i); coef[i][1] = (int16_t)u16_(d, w + 24 + 4 * i); }
        s->pcm = xalloc((size_t)maxf * ch * 2);
        nframes = ms_adpcm(data, ch, block, spb, coef, ncoef, s->pcm, maxf);
        s->channels = ch; s->frames = (int)nframes;
#ifdef MINIGOLF_TEST
        if (getenv("MINIGOLF_DUMPSND")) {                    /* test: the sample as a WAV file, and the decoded PCM, to compare with ffmpeg */
            char p[1024];
            FILE* fo;
            uint32_t fl = (uint32_t)(18 + cb), rl = 4 + 8 + fl + 8 + (uint32_t)data.n;
            snprintf(p, sizeof p, "%s/%02ld.wav", getenv("MINIGOLF_DUMPSND"), (long)h);
            fo = fopen(p, "wb");
            if (fo) {
                fwrite("RIFF", 1, 4, fo); fwrite(&rl, 4, 1, fo); fwrite("WAVEfmt ", 1, 8, fo); fwrite(&fl, 4, 1, fo);
                fwrite(d.p + w, 1, (size_t)fl, fo);
                fwrite("data", 1, 4, fo); { uint32_t dl2 = (uint32_t)data.n; fwrite(&dl2, 4, 1, fo); }
                fwrite(data.p, 1, (size_t)data.n, fo); fclose(fo);
            }
            snprintf(p, sizeof p, "%s/%02ld.pcm", getenv("MINIGOLF_DUMPSND"), (long)h);
            fo = fopen(p, "wb");
            if (fo) { fwrite(s->pcm, 2, (size_t)nframes * ch, fo); fclose(fo); }
        }
#endif
        return;
    }
    nframes = data.n / (ch * bits / 8);
    s->channels = ch; s->frames = (int)nframes;
    s->pcm = xalloc((size_t)nframes * ch * 2);
    for (i = 0; i < nframes * ch; i++)
        s->pcm[i] = bits == 16 ? (int16_t)u16_(data, i * 2) : (int16_t)(((int)u8_(data, i) - 128) * 256);
}

/* a Windows font description: what matters here is bold (weight 700) or not, and whether it is Arial */
static void on_font(int h, Span d) {
    int bold, arial = 0;
    long i;
    if (h < 0 || h >= MAX_FONTS) return;
    bold = u16_(d, 22) >= 600;
    for (i = 24; i + 5 <= d.n; i++) if (!memcmp(d.p + i, "Arial", 5) && !d.p[i + 5 < d.n ? i + 5 : i]) { arial = 1; break; }
    A.font_face[h] = s16_(d, 14) <= -14 ? 1 : 0;
}

/* ------------------------------------------------------------------ objects */
static void read_movement(Object* o, Span b, long m) {
    Movement* mv = &o->mv;
    long p = m + 12;
    mv->present = 1;
    mv->player = (int)u16_(b, m); mv->type = (int)u16_(b, m + 2); mv->moving = (int)u8_(b, m + 4);
    mv->dirs = u32_(b, m + 8);
    if (mv->type == 3 || mv->type == 4) mv->speed = (int)u16_(b, p);
    if (mv->type == 5) {
        int n = (int)u16_(b, p), i;
        long q = p + 10;
        mv->path_min = (int)u16_(b, p + 2); mv->path_max = (int)u16_(b, p + 4);
        mv->loop = (int)u8_(b, p + 6); mv->reposition = (int)u8_(b, p + 7); mv->reverse = (int)u8_(b, p + 8);
        if (n > 256) { g_bad = 1; return; }
        mv->nsteps = n; mv->steps = xalloc((size_t)n * sizeof(PathStep));
        for (i = 0; i < n; i++) {
            PathStep* s = &mv->steps[i];
            int size = (int)u8_(b, q + 1);
            s->speed = (int)u8_(b, q + 2); s->dir = (int)u8_(b, q + 3);
            s->dx = s16_(b, q + 4); s->dy = s16_(b, q + 6); s->cs = s16_(b, q + 8); s->sn = s16_(b, q + 10);
            s->length = s16_(b, q + 12); s->pause = s16_(b, q + 14);
            q += size;
        }
    }
}

static void read_anims(Object* o, Span b, long a) {
    int n = (int)u16_(b, a + 2), i, d, k;
    if (n > 128) { g_bad = 1; return; }
    o->nanims = n;
    o->anims = xalloc((size_t)n * sizeof(Anim*));
    for (i = 0; i < n; i++) {
        long ao = (long)u16_(b, a + 4 + 2 * i);
        if (!ao) continue;
        o->anims[i] = xalloc(sizeof(Anim));
        for (d = 0; d < 32; d++) {
            long off = (long)u16_(b, a + ao + 2 * d), q;
            AnimDir* ad;
            uint16_t* fr;
            if (!off) continue;
            q = a + ao + off;
            ad = xalloc(sizeof(AnimDir));
            ad->min = (int)u8_(b, q); ad->max = (int)u8_(b, q + 1);
            ad->repeat = s16_(b, q + 2); ad->back = (int)u16_(b, q + 4); ad->nframes = (int)u16_(b, q + 6);
            if (ad->nframes > 1024) { g_bad = 1; return; }
            fr = xalloc((size_t)ad->nframes * 2);
            for (k = 0; k < ad->nframes; k++) fr[k] = (uint16_t)u16_(b, q + 8 + 2 * k);
            ad->frames = fr;
            if (ad->nframes > 0) o->anims[i]->dir[d] = ad;
        }
    }
}

static void read_definition(Object* o, Span b) {
    long mv, an, cnt, sys, ext, values;
    int i;
    char tag[5] = {0};
    if (o->type == OT_QUICKBACK) {
        o->obstacle = (int)u16_(b, 4); o->colmode = (int)u16_(b, 6);
        o->w = (int)u16_(b, 8); o->h = (int)u16_(b, 10);
        o->shape = (int)u16_(b, 18); o->fill = (int)u16_(b, 20);
        o->image = -1;
        if (o->fill == 3) o->image = (int)u16_(b, 22);
        else if (b.n >= 26) o->color1 = u32_(b, 22);
        return;
    }
    if (o->type == OT_BACKDROP) {
        o->obstacle = (int)u16_(b, 4); o->colmode = (int)u16_(b, 6); o->image = (int)u16_(b, 8);
        return;
    }
    mv = (long)u16_(b, 4); an = (long)u16_(b, 6); cnt = (long)u16_(b, 10); sys = (long)u16_(b, 12);
    o->oeflags = (int)u16_(b, 0x12);
    for (i = 0; i < 8; i++) {
        unsigned q = u16_(b, 0x14 + 2 * i);
        if (q == 0xFFFF) break;
        o->qual[o->nqual++] = (int)q;
    }
    ext = (long)u16_(b, 0x24); values = (long)u16_(b, 0x26);
    (void)values;                       /* initial alterable values: this game's objects have none */
    o->flags = (int)u16_(b, 0x28);
    memcpy(tag, at(b, 0x2C, 4), 4);
    if (mv) read_movement(o, b, mv);
    if (an) read_anims(o, b, an);
    if (o->type == OT_COUNTER && cnt) {
        o->initial = (int)u32_(b, cnt + 2); o->minimum = (int)u32_(b, cnt + 6); o->maximum = (int)u32_(b, cnt + 10);
    }
    if ((o->type == OT_COUNTER || o->type == OT_LIVES) && sys) {
        o->w = (int)u16_(b, sys + 4); o->h = (int)u16_(b, sys + 6); o->display = (int)u16_(b, sys + 10);
        if (o->display == 2 || o->display == 3) {       /* vertical or horizontal bar: a filled shape */
            o->bar_reverse = (u16_(b, sys + 12) & 0x100) != 0;
            o->bar_color = u32_(b, sys + 24);
        }
        if (o->display == 1 || o->display == 4) {
            int n = (int)u16_(b, sys + 14);
            if (n > 16) n = 16;
            o->ndigits = n;
            for (i = 0; i < n; i++) o->digits[i] = (uint16_t)u16_(b, sys + 16 + 2 * i);
        }
    }
    if (o->type == OT_STRING && sys) {
        o->w = (int)u16_(b, sys + 4); o->h = (int)u16_(b, sys + 6);
        if (u16_(b, sys + 8)) {
            long p = sys + (long)u16_(b, sys + 10);
            o->text_font = (int)u16_(b, p + 2);
            o->text_color = u32_(b, p + 4);
            o->text_flags = (int)u16_(b, p + 8);
            o->text = str_at(b, p + 10);
        }
    }
    if (o->type >= OT_EXT) {
        if (!memcmp(tag, "BSYS", 4)) o->ext = EXT_BOX;
        else if (!memcmp(tag, "ELIF", 4)) o->ext = EXT_FILE;
        else if (!memcmp(tag, "3BOM", 4)) o->ext = EXT_ARRAY;
        else if (!memcmp(tag, "LTCW", 4)) o->ext = EXT_WINCTRL;
        else if (!memcmp(tag, "0MAS", 4)) o->ext = EXT_DMC;   /* shared by two extensions; told apart by name below */
        if (o->ext == EXT_DMC && strstr(o->name, "Direction")) o->ext = EXT_DIRCALC;
        if (o->ext == EXT_DMC && strstr(o->name, "Browser")) o->ext = EXT_BROWSER;
        if (o->ext == EXT_BOX && ext) {
            o->box_w = (int)u16_(b, ext + 8); o->box_h = (int)u16_(b, ext + 10);
            o->box_mode = (int)(u32_(b, ext + 12) >> 16);
            o->box_image = (int)u16_(b, ext + 28);
        }
    }
}

static void read_object_bank(Span b) {
    uint32_t n = u32_(b, 0), done = 0;
    long o = 4;
    Object* cur = NULL;
    Chunk c;
    while (done < n && !g_bad && next_chunk(b, &o, &c)) {
        if (c.id == 0x4444) {
            unsigned id = u16_(c.body, 0);
            if (id >= MAX_OBJECTS) { g_bad = 1; return; }
            cur = &A.obj[id];
            cur->used = 1; cur->id = (int)id; cur->type = (int)u16_(c.body, 2);
            cur->global = (u16_(c.body, 4) & 4) != 0;
            cur->ink = (int)u16_(c.body, 8); cur->inkflags = (int)u16_(c.body, 10); cur->inkamount = (int)u32_(c.body, 12);
        } else if (c.id == 0x4445 && cur) {
            snprintf(cur->name, sizeof cur->name, "%.*s", (int)(c.body.n < 39 ? c.body.n : 39), (const char*)c.body.p);
        } else if (c.id == 0x4446 && cur) {
            read_definition(cur, c.body);
        } else if (c.id == 0x7F7F) { done++; cur = NULL; }
    }
}

/* ------------------------------------------------------------------ events */
static int precedence(int op) {
    switch (op) {
        case 12: return 4;                       /* power */
        case 6: case 8: case 10: return 3;       /* * / mod */
        case 2: case 4: return 2;                /* + - */
        case 14: return 1;                       /* and */
        default: return 0;                       /* or, xor */
    }
}

/* infix tokens -> postfix. Functions open their own parenthesis; ")" closes either kind. */
static void read_expression(Expr* e, Span d, long o) {
    XOp out[256], stack[64];
    int nout = 0, nst = 0;
    for (;;) {
        int t = (int8_t)u8_(d, o), n = (int)u8_(d, o + 1);
        long size;
        XOp x;
        if ((t == 0 && n == 0) || g_bad) break;
        size = (long)u16_(d, o + 2);
        if (size < 4 || nout > 250 || nst > 60) { g_bad = 1; break; }
        memset(&x, 0, sizeof x);
        x.t = (int8_t)t; x.n = (uint8_t)n;
        if (t == 0) {                                   /* binary operator */
            x.kind = X_OP;
            while (nst && stack[nst - 1].kind == X_OP && stack[nst - 1].t == 0 && precedence(stack[nst - 1].n) >= precedence(n))
                out[nout++] = stack[--nst];
            stack[nst++] = x;
        } else if (t == -1 && n == 0) { x.kind = X_INT; x.i = (int)u32_(d, o + 4); out[nout++] = x; }
        else if (t == -1 && n == 3) { x.kind = X_STR; x.s = str_at(sub(d, o + 4, size - 4), 0); out[nout++] = x; }
        else if (t == -1 && n == 47) { x.kind = X_STR; x.s = "\n"; out[nout++] = x; }   /* new line */
        else if (t == -1 && n == 23) {
            /* a decimal constant is stored twice, in double and then single precision; the original computes with
             * the single one (checked on the parallax skies: 978 / 1.2 gives 814, 902 / 1.1 gives 820) */
            union { uint32_t u; float f; } v;
            v.u = u32_(d, o + 12);
            x.kind = X_DBL; x.d = v.f; out[nout++] = x;
        } else if (t == -1 && n == 255) { x.kind = X_OP; x.t = 1; stack[nst++] = x; }     /* "(" */
        else if (t == -1 && (n == 254 || n == 253)) {                                    /* ")" or "," */
            while (nst && !(stack[nst - 1].t != 0)) out[nout++] = stack[--nst];
            if (n == 254 && nst) {
                XOp top = stack[--nst];
                if (top.kind != X_OP) out[nout++] = top;                                 /* a function call */
            }
        } else if (t == -1 && (n == 28 || n == 29 || n == 30 || n == 31 || n == 40 || n == 41)) {
            x.kind = X_FN; x.t = 2;                                                      /* Int( Abs( Ceil( Floor( Min( Max( */
            stack[nst++] = x;
        } else if (t == -1 && (n == 1 || n == 4 || n == 10 || n == 11)) {                /* functions with arguments */
            x.kind = n == 1 ? X_RANDOM : n == 4 ? X_TOSTR : n == 10 ? X_SIN : X_COS;
            x.t = 2;                                                                     /* marks an open call */
            stack[nst++] = x;
        } else if (t >= 2 || t == -7) {
            x.kind = X_OBJ;
            x.obj = (uint16_t)u16_(d, o + 4);
            if (size >= 10) x.extra = (uint16_t)u16_(d, o + 8);
            if ((t == 34 && n == 48) || (t == 2 && n == 13)) { x.t = (int8_t)t; stack[nst++] = x; }  /* GetValue(key), Flag(n) */
            else out[nout++] = x;
        } else { x.kind = X_SYS; out[nout++] = x; }
        o += size;
    }
    while (nst) { XOp top = stack[--nst]; if (!(top.kind == X_OP && top.t == 1)) out[nout++] = top; }
    e->n = nout; e->simple = -1;
    e->op = xalloc((size_t)nout * sizeof(XOp));
    memcpy(e->op, out, (size_t)nout * sizeof(XOp));
}

static void read_param(Param* q, Span r) {
    int t = (int)u16_(r, 2);
    Span d = sub(r, 4, r.n - 4);
    q->type = t;
    switch (t) {
        case 1: q->obj = (int)u16_(d, 2); q->otype = (int)u16_(d, 4); break;
        case 2: q->value = (int)u32_(d, 0); break;
        case 3: case 4: case 10: case 11: case 12: q->value = s16_(d, 0); break;
        case 5: q->value = (int)u32_(d, 0); break;
        case 6: case 7: q->value = (int)u16_(d, 0); break;
        case 9: case 16: case 18: case 21:
            q->pos.parent = (int)u16_(d, 0); q->pos.pflags = (int)u16_(d, 2);
            q->pos.x = s16_(d, 4); q->pos.y = s16_(d, 6);
            q->pos.dir = (int)u32_(d, 12); q->pos.ptype = s16_(d, 16);
            if (t == 9 || t == 18) q->obj = (int)u16_(d, 24);
            break;
        case 13: q->value = (int)u32_(d, 0); break;           /* "every": the interval in ms (then a counter) */
        case 35: q->value = s16_(d, 0); break;                    /* a sample: its handle (then flags and the name) */
        case 14: case 44: q->value = (int)u16_(d, 0); break;
        case 15: case 22: case 23: case 27: case 45: case 46: case 52: case 53: case 54:
            q->cmp = s16_(d, 0); read_expression(&q->expr, d, 2); break;
        case 19: q->zone[0] = s16_(d, 0); q->zone[1] = s16_(d, 2); q->zone[2] = s16_(d, 4); q->zone[3] = s16_(d, 6); break;
        case 24: q->value = (int)u32_(d, 0); break;
        case 26: q->value = (int)u16_(d, 0); break;
        case 29: q->mask = u32_(d, 0); break;
        case 38: q->gflags = (int)u16_(d, 0); q->gid = (int)u16_(d, 2); break;
        case 39: q->gid = (int)u16_(d, 4); break;
        case 47: q->ink = (int)u16_(d, 0); q->inkarg = (int)u16_(d, 2); break;
        case 49: case 50: q->value = (int)u16_(d, 0); break;
        default: break;
    }
}

static long read_ace(Ace* a, Span rec, long o, int is_cond) {
    long size = (long)u16_(rec, o), p;
    Span r = sub(rec, o, size);
    int i;
    a->t = (int8_t)u8_(r, 2); a->n = (int8_t)u8_(r, 3); a->obj = (uint16_t)u16_(r, 4); a->shared = -1;
    a->flags = (int)u8_(r, 8); a->flags2 = (int)u8_(r, 9); a->np = (int)u8_(r, 10);
    /* "upon collision" with another object / with the background: the rows that use them only run once per contact
     * (the "not always" flag, or a flag the row sets), so they are tested like the plain overlap conditions */
    if (is_cond && a->t >= 0 && a->n == -14) a->n = -4;
    if (is_cond && a->t >= 0 && a->n == -13) a->n = -23;
    p = is_cond ? 14 : 12;
    a->p = xalloc((size_t)a->np * sizeof(Param));
    for (i = 0; i < a->np && !g_bad; i++) {
        long ps = (long)u16_(r, p);
        if (ps < 4) { g_bad = 1; break; }
        read_param(&a->p[i], sub(r, p, ps));
        p += ps;
    }
    return size > 0 ? size : (g_bad = 1, 0);
}

static void read_events(Frame* f, Span ev) {
    long o, pass, base;
    int count = 0, program = 0;
    if (ev.n < 0x36) return;
    base = 0x2e + 4 * (long)u16_(ev, 0x2c);
    if (memcmp(at(ev, base, 4), "ERes", 4)) { g_bad = 1; return; }
    for (pass = 0; pass < 2; pass++) {
        if (pass == 1) f->rows = xalloc((size_t)count * sizeof(Row));
        o = base + 8; program = 0; count = 0;
        while (!g_bad && o + 8 <= ev.n && !memcmp(ev.p + o, "ERev", 4)) {
            long size = (long)u32_(ev, o + 4), end;
            o += 8; end = o + size;
            while (o < end && !g_bad) {
                long rs = -(long)s16_(ev, o);
                Span rec;
                if (rs < 14) { g_bad = 1; break; }
                rec = sub(ev, o, rs);
                o += rs;
                if (pass == 1) {
                    Row* row = &f->rows[count];
                    long q = 14;
                    int i, j;
                    row->program = program;
                    row->line = (int)u16_(rec, 10);
                    row->ncond = (int)u8_(rec, 2); row->nact = (int)u8_(rec, 3);
                    row->cond = xalloc((size_t)row->ncond * sizeof(Ace));
                    row->act = xalloc((size_t)row->nact * sizeof(Ace));
                    for (i = 0; i < row->ncond && !g_bad; i++) q += read_ace(&row->cond[i], rec, q, 1);
                    for (i = 0; i < row->nact && !g_bad; i++) q += read_ace(&row->act[i], rec, q, 0);
                    row->group_id = -1; row->group_end = -1; row->parent_group = -1;
                    for (j = 0; j < row->ncond; j++) {
                        Ace* c = &row->cond[j];
                        if (c->t == -1 && c->n == -7) row->notalways = 1;
                        if (c->t == -3 && c->n == -1) row->start = 1;
                        if (c->t == -1 && c->n == -16 && c->np && c->p[0].expr.n && c->p[0].expr.op[0].kind == X_STR)
                            row->loop = c->p[0].expr.op[0].s;
                        if (c->t == -1 && c->n == -10 && c->np) {
                            row->group_id = c->p[0].gid;
                            row->group_inactive = c->p[0].gflags & 1;
                        }
                    }
                }
                count++;
            }
            program++;
        }
    }
    f->nrows = count;
    {   /* nest the groups */
        int stack[32], depth = 0, i;
        for (i = 0; i < f->nrows; i++) {
            Row* r = &f->rows[i];
            int j, is_end = 0;
            if (i && r->program != f->rows[i - 1].program) {
                while (depth) f->rows[stack[--depth]].group_end = i - 1;
            }
            r->parent_group = depth ? stack[depth - 1] : -1;
            for (j = 0; j < r->ncond; j++) if (r->cond[j].t == -1 && r->cond[j].n == -11) is_end = 1;
            if (r->group_id >= 0 && depth < 32) stack[depth++] = i;
            else if (is_end && depth) f->rows[stack[--depth]].group_end = i;
        }
        while (depth) f->rows[stack[--depth]].group_end = f->nrows - 1;
    }
}

static void read_frame(Span b) {
    Frame* f;
    long o = 0;
    Chunk c;
    if (A.nframes >= MAX_FRAMES) return;
    f = &A.frame[A.nframes++];
    while (!g_bad && next_chunk(b, &o, &c)) {
        if (c.id == 0x3334) {
            f->w = (int)u16_(c.body, 0); f->h = (int)u16_(c.body, 2);
            f->bg = u32_(c.body, 4); f->flags = (int)u16_(c.body, 8);
        } else if (c.id == 0x3335) {
            snprintf(f->name, sizeof f->name, "%.*s", (int)(c.body.n < 47 ? c.body.n : 47), (const char*)c.body.p);
        } else if (c.id == 0x3338) {
            uint32_t n = u32_(c.body, 0), i;
            if (n > 20000) { g_bad = 1; return; }
            f->nplaced = (int)n;
            f->placed = xalloc((size_t)n * sizeof(Placed));
            for (i = 0; i < n; i++) {
                long p = 4 + 12L * i;
                f->placed[i].iid = (int)u16_(c.body, p);
                f->placed[i].obj = (int)u16_(c.body, p + 2);
                f->placed[i].x = s16_(c.body, p + 4);
                f->placed[i].y = s16_(c.body, p + 6);
                f->placed[i].link = (int)u32_(c.body, p + 8);
                if (f->placed[i].obj >= MAX_OBJECTS) f->placed[i].obj = 0;
            }
        } else if (c.id == 0x333D) read_events(f, c.body);
        if (c.id == 0x7F7F) break;
    }
}

static int load_package(const uint8_t* d, long n) {
    Span file = { d, n };
    long p, o = -1;
    Chunk c;
    for (p = 0; p + 18 <= n; p++)
        if (!memcmp(d + p, "PAME", 4) && rd16(d + p + 16) == 0x2223) { o = p + 16; break; }
    if (o < 0) return fail("This game file has no game data.\nPlease use the original download.");
    if (rd16(d + o - 12) != 0x0301) return fail("This is not the expected\nversion of the game.");
    while (!g_bad && next_chunk(file, &o, &c)) {
        if (c.id == 0x2223 && c.body.n >= 20) {
            A.win_w = (int)u16_(c.body, 8); A.win_h = (int)u16_(c.body, 10);
            A.lives = (int)(u32_(c.body, 16) ^ 0xffffffffu);
        } else if (c.id == 0x2229) read_object_bank(c.body);
        else if (c.id == 0x222B) {
            int i;
            A.nitems = (int)(c.body.n / 2);
            if (A.nitems > 64) A.nitems = 64;
            for (i = 0; i < A.nitems; i++) A.item_frame[i] = (uint16_t)u16_(c.body, 2L * i);
        } else if (c.id == 0x3333) read_frame(c.body);
        else if (c.id == 0x6666) read_bank(c.body, on_image);
        else if (c.id == 0x6667) read_bank(c.body, on_font);
        else if (c.id == 0x6668) read_bank(c.body, on_sound);
        if (c.id == 0x7F7F) break;
    }
    if (g_bad || !A.nframes) return fail("The game data could not be read.\nThe download may be damaged.");
    if (A.win_w <= 0 || A.win_w > 1024) A.win_w = 640;
    if (A.win_h <= 0 || A.win_h > 480) A.win_h = 200;
    if (A.lives < 0 || A.lives > 99) A.lives = 3;
    return 0;
}

/* ------------------------------------------------------------------ finding the files */
/* The player may give us any of: the installer (minigolf_installer.exe), the zip it is downloaded in, or the two
 * game programs (Mini Golf.exe, Mini Golf_smallres.exe) with xm-orng.xm. All three are handled alike: every piece that
 * turns up is classified by what it is, not by its name. */
typedef struct { uint8_t* d; long n; } Blob;
typedef struct { Blob big, small, xm; } Sources;

static uint8_t* slurp(const char* path, long* len) {
    FILE* f = fopen(path, "rb");
    uint8_t* d;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64L * 1024 * 1024) { fclose(f); return NULL; }
    d = xalloc((size_t)n);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(d); return NULL; }
    fclose(f);
    *len = n;
    return d;
}

static int ends_with(const char* s, const char* suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && !strcasecmp(s + a - b, suffix);
}

static void add_file(const char* name, uint8_t* data, long len) {
    NamedFile* f;
    if (A.nfiles >= 24 || !data) { free(data); return; }
    f = &A.file[A.nfiles++];
    snprintf(f->name, sizeof f->name, "%s", name);
    f->data = data; f->len = len;
}

const NamedFile* app_file(const char* name) {
    int i;
    for (i = 0; i < A.nfiles; i++) if (!strcasecmp(A.file[i].name, name)) return &A.file[i];
    return NULL;
}

/* The width of the program's window if this is a Fusion program with its game appended, else 0. */
static int exe_window(const uint8_t* d, long n) {
    long p;
    if (n < 1024 || d[0] != 'M' || d[1] != 'Z') return 0;
    for (p = 0; p + 26 <= n; p++)
        if (d[p] == 'P' && !memcmp(d + p, "PAME", 4) && rd16(d + p + 16) == 0x2223) {
            /* the header chunk is usually compressed: read it the way the loader does */
            Span s = { d, n };
            long o = p + 16;
            Chunk c;
            int w = 0, bad = g_bad;
            if (next_chunk(s, &o, &c)) {
                if (c.body.n >= 12) w = (int)u16_(c.body, 8);
                if (c.body.p < d || c.body.p >= d + n) free((void*)c.body.p);
            }
            g_bad = bad;
            return w;
        }
    return 0;
}

static void take(Blob* slot, uint8_t* d, long n) {
    if (slot->d) { free(d); return; }
    slot->d = d; slot->n = n;
}

static void take_exe(Sources* s, uint8_t* d, long n) {
    int w = exe_window(d, n);
    if (!w) { free(d); return; }
    take(w > 640 ? &s->big : &s->small, d, n);
}

static int is_xm(const uint8_t* d, long n) { return n > 400 && !memcmp(d, "Extended Module:", 16); }

/* The installer's data (Clickteam Install Creator): the files are zlib streams, each one right after a 0x01 byte; the
 * last one is a bzip2 stream. Candidates are tried and kept if what comes out is one of ours. */
static void scan_installer(Sources* s, const uint8_t* z, long n) {
    long i;
    for (i = 8; i + 8 < n; i++) {
        if (z[i] == 1 && z[i + 1] == 0x78 && (z[i + 2] == 0xda || z[i + 2] == 0x9c)) {
            int outlen = 0;
            char* out;
            if (s->big.d && s->small.d) continue;
            out = stbi_zlib_decode_malloc_guesssize_headerflag((const char*)z + i + 1, (int)(n - i - 1), 1 << 20, &outlen, 1);
            if (!out) continue;
            if (outlen > 100000 && exe_window((const uint8_t*)out, outlen)) take_exe(s, (uint8_t*)out, outlen);
            else free(out);
        } else if (z[i] == 'B' && z[i + 1] == 'Z' && z[i + 2] == 'h' && z[i + 3] >= '1' && z[i + 3] <= '9' && !s->xm.d &&
                   !memcmp(z + i + 4, "\x31\x41\x59\x26\x53\x59", 6)) {
            unsigned cap = 6u << 20;
            uint8_t* out = xalloc(cap);
            if (BZ2_bzBuffToBuffDecompress((char*)out, &cap, (char*)z + i, (unsigned)(n - i), 0, 0) == BZ_OK && is_xm(out, (long)cap)) {
                s->xm.d = out; s->xm.n = (long)cap;
            } else free(out);
        }
    }
}

/* Entries of the zip (stored or deflated, found via the central directory): the programs, the music, or an
 * installer inside. */
static void from_zip(const uint8_t* z, long n, Sources* src) {
    long e, p;
    int count, i;
    for (e = n - 22; e >= 0 && e >= n - 22 - 65535; e--) if (rd32(z + e) == 0x06054b50u) break;
    if (e < 0 || e < n - 22 - 65535) return;
    count = (int)rd16(z + e + 10);
    p = (long)rd32(z + e + 16);
    for (i = 0; i < count && p >= 0 && p + 46 <= n; i++) {
        int method, nl, xl, cl;
        long csize, usize, local, data;
        char name[128];
        const char* base;
        uint8_t* out;
        if (rd32(z + p) != 0x02014b50u) break;
        method = (int)rd16(z + p + 10); csize = (long)rd32(z + p + 20); usize = (long)rd32(z + p + 24);
        nl = (int)rd16(z + p + 28); xl = (int)rd16(z + p + 30); cl = (int)rd16(z + p + 32); local = (long)rd32(z + p + 42);
        snprintf(name, sizeof name, "%.*s", (p + 46 + nl <= n) ? nl : 0, (const char*)z + p + 46);
        p += 46 + nl + xl + cl;
        base = strrchr(name, '/');
        base = base ? base + 1 : name;
        if (!ends_with(base, ".exe") && !ends_with(base, ".xm")) continue;
        if (local < 0 || local + 30 > n || rd32(z + local) != 0x04034b50u) continue;
        data = local + 30 + (long)rd16(z + local + 26) + (long)rd16(z + local + 28);
        if (csize < 0 || usize < 0 || usize > 32L * 1024 * 1024 || data + csize > n) continue;
        out = xalloc((size_t)usize);
        if (method == 0 && csize == usize) memcpy(out, z + data, (size_t)usize);
        else if (method != 8 || stbi_zlib_decode_noheader_buffer((char*)out, (int)usize, (const char*)z + data, (int)csize) != (int)usize) {
            free(out); continue;
        }
        if (ends_with(base, ".xm")) { if (is_xm(out, usize)) take(&src->xm, out, usize); else free(out); }
        else if (exe_window(out, usize)) take_exe(src, out, usize);
        else { scan_installer(src, out, usize); free(out); }
    }
}

static void read_one(const char* path, Sources* src) {
    long n = 0;
    uint8_t* d = slurp(path, &n);
    if (!d) return;
    if (ends_with(path, ".zip")) { from_zip(d, n, src); free(d); }
    else if (ends_with(path, ".xm")) { if (is_xm(d, n)) take(&src->xm, d, n); else free(d); }
    else if (exe_window(d, n)) take_exe(src, d, n);
    else { scan_installer(src, d, n); free(d); }
}

static void read_dir(const char* dir, Sources* src) {
    DIR* d = opendir(dir);
    struct dirent* e;
    while (d && (e = readdir(d))) {
        char p[1300];
        if (!ends_with(e->d_name, ".zip") && !ends_with(e->d_name, ".exe") && !ends_with(e->d_name, ".xm")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        read_one(p, src);
    }
    if (d) closedir(d);
}

/* variant: 0 = the 1024 pixel wide version, 1 = the 640 pixel one. If only one of them is there it is used. */
int app_load(const char* dir, int variant, char* err, size_t errlen) {
    Sources src;
    Blob* use;
    int rc;
    g_err = err; g_errlen = errlen;
    memset(&src, 0, sizeof src);
    read_dir(dir, &src);
    if (!src.big.d && !src.small.d)
        return fail("Game files not found.\nCopy minigolf_installer.zip (or the .exe)\ninto the gamedata folder.");
    use = variant == 1 ? (src.small.d ? &src.small : &src.big) : (src.big.d ? &src.big : &src.small);
    A.small_view = use == &src.small;
    A.have_big = src.big.d != NULL; A.have_small = src.small.d != NULL;
    if (src.xm.d) { add_file("xm-orng.xm", src.xm.d, src.xm.n); src.xm.d = NULL; }
    rc = load_package(use->d, use->n);
    free(src.big.d); free(src.small.d); free(src.xm.d);
    return rc;
}
