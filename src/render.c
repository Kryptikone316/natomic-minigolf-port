/* Draws the level at the game's own resolution into an RGB565 buffer, and puts that into the display frame. */
#include "game.h"
#include "plat.h"
#include "font.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint16_t* px; int w, h, pitch; } Surf;

static uint16_t rgb_ref(uint32_t c) {            /* Windows colour value: red in the lowest byte */
    unsigned r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}

static void fill(Surf* s, int x, int y, int w, int h, uint16_t c) {
    int i, j;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    if (w <= 0 || h <= 0) return;
    {
        const uint16_t* first = NULL;
        for (j = 0; j < h; j++) {
            uint16_t* d = s->px + (size_t)(y + j) * s->pitch + x;
            if (first && w >= 8) { memcpy(d, first, (size_t)w * 2); continue; }      /* the rows are all alike: copy the first */
            for (i = 0; i < w; i++) d[i] = c;
            first = d;
        }
    }
}

static uint16_t mix(uint16_t a, uint16_t b, int t) {              /* t: 0 = all a, 128 = all b */
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
    int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)((ar + (br - ar) * t / 128) << 11 | (ag + (bg - ag) * t / 128) << 5 | (ab + (bb - ab) * t / 128));
}

static uint16_t mix(uint16_t a, uint16_t b, int t);

/* a see-through solid colour (the drop shadows on the world map are such boxes) */
static void fill_semi(Surf* s, int x, int y, int w, int h, uint16_t c, int semi) {
    int i, j;
    if (semi <= 0) { fill(s, x, y, w, h, c); return; }
    if (semi >= 128) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    for (j = 0; j < h; j++) {
        uint16_t* d = s->px + (size_t)(y + j) * s->pitch + x;
        for (i = 0; i < w; i++) d[i] = mix(c, d[i], semi);
    }
}

#ifdef MINIGOLF_TEST
unsigned long g_pixels;       /* picture area handled, for the load report */
#endif

/* the part of an image from (0,0) to (cw,ch) at x,y; masked = black is see-through; semi 0..128 */
static void blit_ink(Surf* s, const Image* im, int x, int y, int cw, int ch, int masked, int semi, uint16_t flip) {
    int x0 = x < 0 ? -x : 0, y0 = y < 0 ? -y : 0, x1, y1, i, j;
    if (!im->w || semi >= 128) return;
    if (cw > im->w) cw = im->w;
    if (ch > im->h) ch = im->h;
    x1 = x + cw > s->w ? s->w - x : cw;
    y1 = y + ch > s->h ? s->h - y : ch;
#ifdef MINIGOLF_TEST
    if (x1 > x0 && y1 > y0) g_pixels += (unsigned long)(x1 - x0) * (unsigned long)(y1 - y0);
#endif
    for (j = y0; j < y1; j++) {
        const uint16_t* p = im->px + (size_t)j * im->w;
        const uint8_t* m = im->mask + (size_t)j * im->w;
        uint16_t* d = s->px + (size_t)(y + j) * s->pitch + x;
        if (!semi && !flip) {                      /* plain pixels: copied a stretch at a time */
            uint32_t k;
            if (!masked || im->opaque) { if (x1 > x0) memcpy(d + x0, p + x0, (size_t)(x1 - x0) * 2); continue; }
            for (k = im->run_row[j]; k < im->run_row[j + 1]; k++) {
                int a = im->runs[k].x, b = a + im->runs[k].len;
                if (a >= x1) break;
                if (a < x0) a = x0;
                if (b > x1) b = x1;
                if (b - a >= 8) memcpy(d + a, p + a, (size_t)(b - a) * 2);
                else for (; a < b; a++) d[a] = p[a];
            }
            continue;
        }
        for (i = x0; i < x1; i++)
            if (!masked || m[i]) d[i] = semi ? mix(p[i] ^ flip, d[i], semi) : p[i] ^ flip;
    }
}

static void blit(Surf* s, const Image* im, int x, int y, int cw, int ch, int masked, int semi) {
    blit_ink(s, im, x, y, cw, ch, masked, semi, 0);
}

static void tile(Surf* s, const Image* im, int x, int y, int w, int h, int masked, int semi) {
    int ox, oy, sx = 0, sy = 0;
    if (!im->w || !im->h) return;
    if (x + w <= 0 || y + h <= 0 || x >= s->w || y >= s->h) return;
    if (x < 0) sx = (-x / im->w) * im->w;
    if (y < 0) sy = (-y / im->h) * im->h;
    for (oy = sy; oy < h && y + oy < s->h; oy += im->h)
        for (ox = sx; ox < w && x + ox < s->w; ox += im->w)
            blit(s, im, x + ox, y + oy, w - ox, h - oy, masked, semi);
}

static void draw_backdrop(Surf* s, const Object* o, int x, int y) {
    int masked = (o->inkflags & 0x1000) != 0;
    int semi = o->ink == 1 ? (o->inkamount > 128 ? 128 : o->inkamount) : 0;
    if (o->type == OT_BACKDROP) {
        if (o->image >= 0 && o->image < MAX_IMAGES) {
            const Image* im = &A.img[o->image];
            blit(s, im, x, y, im->w, im->h, masked, semi);
        }
        return;
    }
    if (o->fill == 3) {
        if (o->image >= 0 && o->image < MAX_IMAGES) tile(s, &A.img[o->image], x, y, o->w, o->h, masked, semi);
    } else if (o->fill == 1) fill_semi(s, x, y, o->w, o->h, rgb_ref(o->color1), semi);
}


/* ------------------------------------------------------------------ text */
static const Face* face_of(int f) { return faces[f < 0 ? 0 : f > 5 ? 5 : f]; }

static void put_cov(Surf* s, int x, int y, uint8_t cov, uint16_t c) {
    uint16_t* d;
    if (x < 0 || y < 0 || x >= s->w || y >= s->h || !cov) return;
    d = &s->px[(size_t)y * s->pitch + x];
    *d = cov >= 250 ? c : mix(*d, c, (cov * 128 + 127) / 255);        /* mix(a, b, t): t = 128 is all b */
}

static const Glyph* glyph_of(const Face* f, unsigned ch) { return &f->g[ch >= 32 && ch < 127 ? ch - 32 : '?' - 32]; }

static int text_width(int face, const char* t, int n) {
    const Face* f = face_of(face);
    int i, w = 0;
    for (i = 0; i < n; i++) w += glyph_of(f, (unsigned char)t[i])->adv;
    return w;
}

#define MAXCOMPOSE_W 640
#define MAXCOMPOSE_H 360
typedef struct { const char* p; int n, w; } Line;

/* A text object: lines are broken between words so that each word stays inside the box (and at every line break),
 * then placed by the object's alignment flags (1 centred, 2 right, 4 middle, 8 bottom) and cut off at the box. */
static void draw_text(Surf* s, int x, int y, int w, int h, const char* t, int face, uint16_t color, int flags, int* top_out, int* bot_out) {
    const Face* f = face_of(face);
    Line line[48];
    int nl = 0, i, total, oy;
    while (*t && nl < 48) {
        const char* start = t;
        int width = 0, last_break = -1, last_w = 0, n = 0;
        for (;; n++) {
            unsigned char ch = (unsigned char)t[n];
            int adv;
            if (!ch || ch == '\n' || ch == '\r') break;
            adv = glyph_of(f, ch)->adv;
            if (ch == ' ') { last_break = n; last_w = width; }
            if (width + adv > w && n > 0) {
                if (last_break > 0) { n = last_break; width = last_w; }
                break;
            }
            width += adv;
        }
        line[nl].p = start; line[nl].n = n; line[nl].w = width; nl++;
        t += n;
        if (*t == ' ') t++;
        else if (*t == '\r') { t++; if (*t == '\n') t++; }
        else if (*t == '\n') t++;
    }
    total = nl * f->line_h;
    oy = (flags & 8) ? h - total : (flags & 4) ? (h - total) / 2 : 0;
    if (top_out) { *top_out = y + oy; *bot_out = y + oy + total; }
    if (!s) return;
    for (i = 0; i < nl; i++) {
        int cx = (flags & 1) ? (w - line[i].w) / 2 : (flags & 2) ? w - line[i].w : 0, k, ly = oy + i * f->line_h;
        for (k = 0; k < line[i].n; k++) {
            const Glyph* g = glyph_of(f, (unsigned char)line[i].p[k]);
            const unsigned char* cv = f->cov + g->off;
            int px, py;
            for (py = 0; py < g->h; py++)
                for (px = 0; px < g->w; px++) {
                    int rx = cx + g->bx + px;
                    if (rx < 0 || rx >= w) continue;
                    put_cov(s, x + rx, y + ly + g->top + py, cv[py * g->w + px], color);
                }
            cx += g->adv;
        }
    }
}

static int native_text;                      /* the text objects are left out of the picture: drawn later at the display's own size */
void render_set_native_text(int on) { native_text = on; }

static void draw_inst(Surf* s, const Inst* in) {
    const Object* o = in->o;
    int sx = in->shown_x - G.view_x, sy = in->shown_y - G.view_y;
    if (!in->shown) return;                      /* created during this tick's events: seen from the next one */
    if (!in->visible || (in->flash_ms > 0 && in->flash_on)) return;
    if (o->type == OT_ACTIVE) {
        if (in->shown_image >= 0) {
            const Image* im = &A.img[in->shown_image];
            blit_ink(s, im, sx - im->hx, sy - im->hy, im->w, im->h, 1, in->semi, in->ink == 2 ? 0xffff : 0);
        }
    } else if (o->type == OT_STRING) {
        if (in->text_shown && !native_text) draw_text(s, sx, sy, o->w > 0 ? o->w : s->w, o->h > 0 ? o->h : 20, in->text,
                                      o->text_font >= 0 && o->text_font < MAX_FONTS ? A.font_face[o->text_font] : 0, rgb_ref(o->text_color), o->text_flags, NULL, NULL);
    } else if (o->type == OT_COUNTER) {
        /* digit pictures 0-9, minus; the object's position is the bottom right corner */
        if (o->display == 1 && o->ndigits >= 10) {
            char num[16];
            int i, n = snprintf(num, sizeof num, "%d", in->value), x = sx;
            for (i = n - 1; i >= 0; i--) {
                int g = num[i] == '-' ? 10 : num[i] - '0';
                const Image* im;
                if (g >= o->ndigits || o->digits[g] >= MAX_IMAGES) continue;
                im = &A.img[o->digits[g]];
                x -= im->w;
                blit(s, im, x, sy - im->h, im->w, im->h, 1, in->semi);
            }
        } else if ((o->display == 2 || o->display == 3) && in->maxv > in->minv) {
            /* a bar: its position is the top left corner */
            int len = o->display == 3 ? o->w : o->h;
            int fill_len = (int)((long long)len * (in->value - in->minv) / (in->maxv - in->minv));
            if (o->display == 3) fill(s, sx + (o->bar_reverse ? len - fill_len : 0), sy, fill_len, o->h, rgb_ref(o->bar_color));
            else fill(s, sx, sy + (o->bar_reverse ? 0 : len - fill_len), o->w, fill_len, rgb_ref(o->bar_color));
        }
    } else if (o->type == OT_LIVES) {
        if (o->display == 4 && o->ndigits >= 1 && o->digits[0] < MAX_IMAGES) {
            const Image* im = &A.img[o->digits[0]];
            int i, n = G.lives > 20 ? 20 : G.lives;
            for (i = 0; i < n; i++) blit(s, im, sx + i * im->w, sy, im->w, im->h, 1, in->semi);
        }
    }
}

/* The level's backdrop pieces (and the scrolling sky boxes) in drawing order, each with its rectangle in the level:
 * worked out once for a level, so that a picture only has to look at a short list of numbers. */
typedef struct { int idx, x0, y0, x1, y1; int box; } Piece;
static Piece* pieces;
static int npieces, pieces_frame = -1, pieces_cap;

static void pieces_build(const Frame* f) {
    int i;
    npieces = 0; pieces_frame = G.frame;
    if (pieces_cap < f->nplaced) { pieces = realloc(pieces, (size_t)f->nplaced * sizeof(Piece)); pieces_cap = f->nplaced; }
    if (!pieces) { pieces_cap = 0; pieces_frame = -1; return; }
    for (i = 0; i < f->nplaced && i < 20000; i++) {
        const Placed* p = &f->placed[i];
        const Object* o = &A.obj[p->obj];
        int bw, bh;
        Piece* q;
        if (!o->used || p->link) continue;
        q = &pieces[npieces];
        q->idx = i; q->box = o->ext == EXT_BOX;
        if (!q->box) {
            if (o->type > OT_BACKDROP) continue;
            if (o->type == OT_QUICKBACK) { bw = o->w; bh = o->h; }
            else { bw = o->image < MAX_IMAGES ? A.img[o->image].w : 0; bh = o->image < MAX_IMAGES ? A.img[o->image].h : 0; }
            q->x0 = p->x; q->y0 = p->y; q->x1 = p->x + bw; q->y1 = p->y + bh;
        }
        npieces++;
    }
}

void render_frame(uint16_t* fb, int w, int h, int pitch) {
    Surf s = { fb, w, h, pitch };
    const Frame* f = &A.frame[G.frame];
    int i;
    fill(&s, 0, 0, w, h, rgb_ref(f->bg));
    if (pieces_frame != G.frame) pieces_build(f);
    for (i = 0; i < npieces; i++) {
        const Piece* q = &pieces[i];
        const Placed* p = &f->placed[q->idx];
        if (q->x0 - G.view_x >= w || q->y0 - G.view_y >= h || q->x1 - G.view_x <= 0 || q->y1 - G.view_y <= 0) continue;
        draw_backdrop(&s, &A.obj[p->obj], q->x0 - G.view_x, q->y0 - G.view_y);
    }
    for (i = 0; i < G.npaste; i++) {
        const Image* im = &A.img[G.paste[i].image];
        blit(&s, im, G.paste[i].x - im->hx - G.view_x, G.paste[i].y - im->hy - G.view_y, im->w, im->h, 1, 0);
    }
    for (i = 0; i < G.ndraw; i++) if (!G.draw[i]->dead) draw_inst(&s, G.draw[i]);
}

/* The game's picture into the display frame, centred on black. The 1024 pixel wide program is scaled to 640 (5/8) by
 * averaging exactly the source area each destination pixel covers (weights in whole units: 8 source pixels are 5
 * destination pixels, so the weights of one pixel add up to 8 on each axis); the 640 wide one is copied. */
typedef struct { int first, n; int w[3]; } Tap;

static int gcd_(int a, int b) { while (b) { int t = a % b; a = b; b = t; } return a; }

static int make_taps(Tap* t, int out, int in, int* total) {
    int g = gcd_(in, out), a = in / g, b = out / g, k;       /* an output pixel is a units wide, a source pixel b units */
    for (k = 0; k < out; k++) {
        int lo = k * a, hi = lo + a, i, first = lo / b, last = (hi - 1) / b;
        if (last - first > 2) return 0;
        t[k].first = first; t[k].n = last - first + 1;
        for (i = first; i <= last; i++) {
            int l = i * b > lo ? i * b : lo, h = (i + 1) * b < hi ? (i + 1) * b : hi;
            t[k].w[i - first] = h - l;
        }
    }
    *total = a;
    return 1;
}

/* The picture is checked against the one before it in tiles of 32 x 40 source pixels (4 x 5 destination pixels' worth of
 * eight: a tile is exactly 20 x 25 destination pixels), and only the tiles that changed are scaled again. Most of a
 * level stands still while the runner moves. */
#define TILE_W 32
#define TILE_H 40
static uint16_t prev_src[1024 * 480];
static int prev_valid, prev_sw, prev_sh, prev_small;

void render_compose_reset(void) { prev_valid = 0; }

static int d_y0, d_y1;                       /* the rows of the display frame written by this picture */
static void mark(int a, int b) { if (a < d_y0) d_y0 = a; if (b > d_y1) d_y1 = b; }

static void tile_big(uint16_t* dst, int dpitch, int oy, const uint16_t* src, int spitch, const Tap* xt, const Tap* yt,
                     unsigned recip, int ox0, int ox1, int oy0, int oy1) {
    static uint16_t hb[(MAXCOMPOSE_H + 4) * 3 * MAXCOMPOSE_W];
    int r0 = yt[oy0].first, r1 = yt[oy1 - 1].first + yt[oy1 - 1].n - 1, w = ox1 - ox0, r, x, y, k;
    for (r = r0; r <= r1; r++) {
        const uint16_t* p = src + (size_t)r * spitch;
        uint16_t* h = hb + (size_t)(r - r0) * 3 * w;
        for (x = ox0; x < ox1; x++) {
            const Tap* t = &xt[x];
            const uint16_t* q = p + t->first;
            unsigned cr = 0, cg = 0, cb = 0;
            int j;
            for (j = 0; j < t->n; j++) {
                unsigned c = q[j], wt = (unsigned)t->w[j];
                cr += (c >> 11) * wt; cg += ((c >> 5) & 63) * wt; cb += (c & 31) * wt;
            }
            h[0] = (uint16_t)cr; h[1] = (uint16_t)cg; h[2] = (uint16_t)cb; h += 3;
        }
    }
    for (y = oy0; y < oy1; y++) {
        uint16_t* d = dst + (size_t)(oy + y) * dpitch + ox0;
        const Tap* t = &yt[y];
        for (x = 0; x < w; x++) {
            unsigned cr = 0, cg = 0, cb = 0;
            for (k = 0; k < t->n; k++) {
                const uint16_t* h = hb + ((size_t)(t->first + k - r0) * w + x) * 3;
                unsigned wt = (unsigned)t->w[k];
                cr += h[0] * wt; cg += h[1] * wt; cb += h[2] * wt;
            }
            d[x] = (uint16_t)((((cr * recip + 32768) >> 16) << 11) | (((cg * recip + 32768) >> 16) << 5) | ((cb * recip + 32768) >> 16));
        }
    }
}

/* The title and the text screens keep everything in the middle of the 1024 wide picture, and their small text is hard to
 * read at 5/8: that middle (426 pixels) is shown 1.4 times (7/5) larger instead, each destination pixel blended from the
 * 2 x 2 source pixels around its place. Only the part that changed since the last picture is worked out again. */
#define CROP_X0 274
#define CROP_W 457
#define UP_N 7                      /* destination pixels ... */
#define UP_D 5                      /* ... for this many source pixels */
static void upscale32(uint16_t* dst, int dpitch, const uint16_t* src, int spitch, int ch, int i0, int i1, int j0, int j1) {
    int i, j;
    for (j = j0; j < j1; j++) {
        int sy = (j * UP_D) / UP_N, fy = (j * UP_D) % UP_N, sy1 = sy + 1 < ch ? sy + 1 : sy;
        const uint16_t* p0 = src + (size_t)sy * spitch;
        const uint16_t* p1 = src + (size_t)sy1 * spitch;
        uint16_t* d = dst + (size_t)j * dpitch;
        for (i = i0; i < i1; i++) {
            int sx = (i * UP_D) / UP_N, fx = (i * UP_D) % UP_N, sx1 = sx + 1 < CROP_W ? sx + 1 : sx;
            unsigned a = p0[sx], b = p0[sx1], c = p1[sx], e = p1[sx1];
            unsigned w00 = (unsigned)((UP_N - fx) * (UP_N - fy)), w01 = (unsigned)(fx * (UP_N - fy)), w10 = (unsigned)((UP_N - fx) * fy), w11 = (unsigned)(fx * fy);
            unsigned r = (a >> 11) * w00 + (b >> 11) * w01 + (c >> 11) * w10 + (e >> 11) * w11;
            unsigned g = ((a >> 5) & 63) * w00 + ((b >> 5) & 63) * w01 + ((c >> 5) & 63) * w10 + ((e >> 5) & 63) * w11;
            unsigned bl = (a & 31) * w00 + (b & 31) * w01 + (c & 31) * w10 + (e & 31) * w11;
            d[i] = (uint16_t)((((r + 24) / (UP_N * UP_N)) << 11) | (((g + 24) / (UP_N * UP_N)) << 5) | ((bl + 24) / (UP_N * UP_N)));
        }
    }
}

static void compose_crop(uint16_t* dst, int dw, int dh, int dpitch, const uint16_t* src, int sw, int sh, int spitch) {
    int ow = CROP_W * UP_N / UP_D, oh = sh * UP_N / UP_D, ox = (dw - ow) / 2, oy = (dh - oh) / 2, y, minx = CROP_W, maxx = -1, miny = sh, maxy = -1;
    const uint16_t* win = src + CROP_X0;
    if (!prev_valid || prev_sw != sw || prev_sh != sh || prev_small != 2) {
        for (y = 0; y < dh; y++) memset(dst + (size_t)y * dpitch, 0, (size_t)dw * 2);
        prev_valid = 0; prev_sw = sw; prev_sh = sh; prev_small = 2;
        minx = 0; maxx = CROP_W - 1; miny = 0; maxy = sh - 1;
        mark(0, dh);
    }
    if (maxx < 0) {
        for (y = 0; y < sh; y++) {
            const uint16_t* a = win + (size_t)y * spitch;
            const uint16_t* b = prev_src + (size_t)y * sw + CROP_X0;
            int x;
            if (!memcmp(a, b, CROP_W * 2)) continue;
            for (x = 0; a[x] == b[x]; x++) {}
            if (x < minx) minx = x;
            for (x = CROP_W - 1; a[x] == b[x]; x--) {}
            if (x > maxx) maxx = x;
            if (y < miny) miny = y;
            maxy = y;
        }
        if (maxx < 0) { prev_valid = 1; return; }
    }
    for (y = miny; y <= maxy; y++) memcpy(prev_src + (size_t)y * sw + CROP_X0 + minx, win + (size_t)y * spitch + minx, (size_t)(maxx - minx + 1) * 2);
    {
        int i0 = ((minx - 1) * UP_N) / UP_D - 1, i1 = (maxx * UP_N) / UP_D + 3, j0 = ((miny - 1) * UP_N) / UP_D - 1, j1 = (maxy * UP_N) / UP_D + 3;
        if (i0 < 0) i0 = 0; if (i1 > ow) i1 = ow; if (j0 < 0) j0 = 0; if (j1 > oh) j1 = oh;
        upscale32(dst + (size_t)oy * dpitch + ox, dpitch, win, spitch, sh, i0, i1, j0, j1);
        mark(oy + j0, oy + j1);
    }
    prev_valid = 1;
}

static void compose_inner(uint16_t* dst, int dw, int dh, int dpitch, const uint16_t* src, int sw, int sh, int spitch, int small_view, int crop) {
    static Tap xt[MAXCOMPOSE_W], yt[MAXCOMPOSE_H];
    static int made_sw, made_sh, made_dw, made_oh, ax, ay, ok;
    int big = !(small_view || sw <= dw), ow, oh, ox, oy, tw = TILE_W, th = TILE_H, tx, ty, y;
    unsigned recip = 0;
    if (sw > 1024 || sh > 480) return;
    if (crop && big) { compose_crop(dst, dw, dh, dpitch, src, sw, sh, spitch); return; }
    if (big) {
        ow = dw; oh = (int)((long long)sh * dw / sw); ox = 0; oy = (dh - oh) / 2;
        if (ow > MAXCOMPOSE_W || oh > MAXCOMPOSE_H) return;
        if (sw != made_sw || sh != made_sh || dw != made_dw || oh != made_oh) {
            ok = make_taps(xt, ow, sw, &ax) && make_taps(yt, oh, sh, &ay);
            made_sw = sw; made_sh = sh; made_dw = dw; made_oh = oh;
        }
        if (!ok) return;
        recip = 65536u / (unsigned)(ax * ay);
        /* tiles only when each is a whole number of destination pixels */
        if ((tw * ow) % sw || (th * oh) % sh) { tw = sw; th = sh; }
    } else {
        ow = sw < dw ? sw : dw; oh = sh < dh ? sh : dh; ox = (dw - ow) / 2; oy = (dh - oh) / 2;
    }
    if (!prev_valid || sw != prev_sw || sh != prev_sh || small_view != prev_small) {
        for (y = 0; y < dh; y++) memset(dst + (size_t)y * dpitch, 0, (size_t)dw * 2);
        prev_valid = 0; prev_sw = sw; prev_sh = sh; prev_small = small_view;
        mark(0, dh);
    }
    for (ty = 0; ty * th < sh; ty++)
        for (tx = 0; tx * tw < sw; tx++) {
            int x0 = tx * tw, y0 = ty * th, x1 = x0 + tw > sw ? sw : x0 + tw, y1 = y0 + th > sh ? sh : y0 + th, same = prev_valid, yy;
            for (yy = y0; same && yy < y1; yy++)
                same = !memcmp(src + (size_t)yy * spitch + x0, prev_src + (size_t)yy * sw + x0, (size_t)(x1 - x0) * 2);
            if (same) continue;
            for (yy = y0; yy < y1; yy++) memcpy(prev_src + (size_t)yy * sw + x0, src + (size_t)yy * spitch + x0, (size_t)(x1 - x0) * 2);
            if (big) {
                tile_big(dst, dpitch, oy, src, spitch, xt, yt, recip, (int)((long long)x0 * ow / sw), (int)((long long)x1 * ow / sw),
                         (int)((long long)y0 * oh / sh), (int)((long long)y1 * oh / sh));
                mark(oy + (int)((long long)y0 * oh / sh), oy + (int)((long long)y1 * oh / sh));
            } else {
                mark(oy + y0, oy + (y1 < oh ? y1 : oh));
                for (yy = y0; yy < y1 && yy < oh; yy++) {
                    int cx1 = x1 < ow ? x1 : ow;
                    if (cx1 > x0) memcpy(dst + (size_t)(oy + yy) * dpitch + ox + x0, src + (size_t)yy * spitch + x0, (size_t)(cx1 - x0) * 2);
                }
            }
        }
    prev_valid = 1;
}

/* The text objects of the scaled screens are drawn on the finished frame, in a face of the display's own size, so they
 * stay sharp: the picture is kept in cbuf and only the rows that changed (or hold text that changed) are put on the
 * display frame again, and the text drawn over them. */
typedef struct { int x, y, w, h, face, flags; uint16_t color; const char* text; } TItem;

static int text_items(TItem* it, int max, int mode, int oy) {
    int i, n = 0;
    for (i = 0; i < G.ndraw && n < max; i++) {
        const Inst* in = G.draw[i];
        const Object* o = in->o;
        int bx, by, bw, bh, face, extra = mode == 1 ? 40 : 0, line;      /* (the scaled level's small boxes get some room; the text screens keep their own width) */
        if (o->type != OT_STRING || in->dead || !in->shown || !in->visible || !in->text_shown || !in->text[0]) continue;
        if (in->flash_ms > 0 && in->flash_on) continue;
        bx = in->shown_x - G.view_x; by = in->shown_y - G.view_y;
        bw = o->w > 0 ? o->w : 200; bh = o->h > 0 ? o->h : 20;
        face = o->text_font >= 0 && o->text_font < MAX_FONTS ? A.font_face[o->text_font] : 0;
        if (mode == 1) {
            bx = bx * 5 / 8; by = oy + by * 5 / 8; bw = bw * 5 / 8; bh = bh * 5 / 8; face = 1;
            if (!strcmp(o->name, "x") || !strcmp(o->name, "Lives")) bx += 14;       /* clear of the runner picture beside the lives */
        }
        else { bx = (bx - CROP_X0) * UP_N / UP_D; by = oy + by * UP_N / UP_D; bw = bw * UP_N / UP_D; bh = bh * UP_N / UP_D; face = face ? 5 : 4; }
        line = face_of(face)->line_h;
        if (bh < line) { if (o->text_flags & 4) by -= (line - bh) / 2; bh = line; }
        if (o->text_flags & 1) bx -= extra / 2; else if (o->text_flags & 2) bx -= extra;
        bw += extra;
        it[n].x = bx; it[n].y = by; it[n].w = bw; it[n].h = bh; it[n].face = face; it[n].flags = o->text_flags;
        it[n].color = rgb_ref(o->text_color); it[n].text = in->text; n++;
    }
    return n;
}

void render_compose(uint16_t* dst, int dw, int dh, int dpitch, const uint16_t* src, int sw, int sh, int spitch, int small_view, int level) {
    static uint16_t cbuf[640 * 360];
    static TItem it[48];
    static unsigned last_sig;
    static int last_b0, last_b1, last_mode = -1;
    int native = !(small_view || sw <= dw), mode = native ? (level ? 1 : 2) : 0, n = 0, i, b0 = dh, b1 = 0, r0, r1;
    unsigned sig = 2166136261u;
    if (dw > 640 || dh > 360 || sw > 1024 || sh > 480) return;
    if (mode != last_mode) { last_mode = mode; prev_valid = 0; last_b0 = dh; last_b1 = 0; }
    d_y0 = dh; d_y1 = 0;
    compose_inner(cbuf, dw, dh, dw, src, sw, sh, spitch, small_view, mode == 2);
    if (mode) n = text_items(it, 48, mode, mode == 1 ? (dh - (int)((long long)sh * dw / sw)) / 2 : (dh - sh * UP_N / UP_D) / 2);
    for (i = 0; i < n; i++) {
        const char* c;
        int y0, y1, tt, tb;
        draw_text(NULL, it[i].x, it[i].y, it[i].w, it[i].h, it[i].text, it[i].face, 0, it[i].flags, &tt, &tb);
        y0 = (tt < it[i].y ? tt : it[i].y) - 4; y1 = (tb > it[i].y + it[i].h ? tb : it[i].y + it[i].h) + 4;
        sig = (sig ^ (unsigned)it[i].x) * 16777619u; sig = (sig ^ (unsigned)it[i].y) * 16777619u;
        sig = (sig ^ (unsigned)it[i].w) * 16777619u; sig = (sig ^ (unsigned)(it[i].face * 8 + it[i].flags)) * 16777619u;
        sig = (sig ^ it[i].color) * 16777619u;
        for (c = it[i].text; *c; c++) sig = (sig ^ (unsigned char)*c) * 16777619u;
        if (y0 < b0) b0 = y0 < 0 ? 0 : y0;
        if (y1 > b1) b1 = y1 > dh ? dh : y1;
    }
    if (d_y1 <= d_y0 && sig == last_sig && b0 == last_b0 && b1 == last_b1) return;
    r0 = d_y0; r1 = d_y1;
    if (b0 < b1) { if (b0 < r0) r0 = b0; if (b1 > r1) r1 = b1; }
    if (last_b0 < last_b1) { if (last_b0 < r0) r0 = last_b0; if (last_b1 > r1) r1 = last_b1; }
    if (r0 < 0) r0 = 0;
    if (r1 > dh) r1 = dh;
    for (i = r0; i < r1; i++) memcpy(dst + (size_t)i * dpitch, cbuf + (size_t)i * dw, (size_t)dw * 2);
    {
        Surf s = { dst, dw, dh, dpitch };
        for (i = 0; i < n; i++) draw_text(&s, it[i].x, it[i].y, it[i].w, it[i].h, it[i].text, it[i].face, it[i].color, it[i].flags, NULL, NULL);
    }
    last_sig = sig; last_b0 = b0; last_b1 = b1;
}

static void centered(Surf* s, const char* line, int len, int y, uint16_t color) {
    char buf[96];
    snprintf(buf, sizeof buf, "%.*s", len, line);
    draw_text(s, (s->w - text_width(1, buf, (int)strlen(buf))) / 2, y, 4 * s->w, 20, buf, 1, color, 0, NULL, NULL);
}

void render_message(uint16_t* fb, int w, int h, int pitch, const char* msg) {
    Surf s = { fb, w, h, pitch };
    int lines = 1, y;
    const char* p;
    for (p = msg; *p; p++) lines += *p == '\n';
    fill(&s, 0, 0, w, h, 0x0008);
    y = (h - (lines + 2) * 22) / 2;
    for (p = msg; *p; y += 22) {
        int n = (int)strcspn(p, "\n");
        centered(&s, p, n, y, 0xffff);
        p += n;
        if (*p == '\n') p++;
    }
    centered(&s, "Press any button to exit", 24, y + 10, 0xffe0);
}

/* ------------------------------------------------------------------ native screens (high scores, name entry) */
/* sizes of the port's own screens: 1 = the 16 pixel face, 2 = 32, 3 = 48 */
int render_text_w(const char* t, int scale) { return text_width(scale == 1 ? 1 : scale == 2 ? 2 : 3, t, (int)strlen(t)); }

/* One line of text in one of the port's faces (scale 1, 2, 3 = 16, 32, 48 pixels); y is the top of the line. */
void render_text(uint16_t* fb, int w, int h, int pitch, int x, int y, const char* t, int scale, uint16_t color) {
    Surf s = { fb, w, h, pitch };
    const Face* f = face_of(scale == 1 ? 1 : scale == 2 ? 2 : 3);
    for (; *t; t++) {
        const Glyph* g = glyph_of(f, (unsigned char)*t);
        const unsigned char* cv = f->cov + g->off;
        int px, py;
        for (py = 0; py < g->h; py++)
            for (px = 0; px < g->w; px++) {
                uint8_t c = cv[py * g->w + px];
                if (c) put_cov(&s, x + g->bx + px, y + g->top + py, c, color);
            }
        x += g->adv;
    }
}

void render_clear(uint16_t* fb, int w, int h, int pitch, int y0, int y1, uint16_t color) {
    Surf s = { fb, w, h, pitch };
    fill(&s, 0, y0, w, y1 - y0, color);
}
