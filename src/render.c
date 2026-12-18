/* Draws the level at the game's own resolution (640 x 480) into an RGB565 buffer. */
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

/* the "OR" ink (flashes and sparks): the picture's colours are added bit by bit to what is under them, which only ever
 * brightens; black is see-through of itself */
static void blit_or(Surf* s, const Image* im, int x, int y) {
    int x0 = x < 0 ? -x : 0, y0 = y < 0 ? -y : 0, x1 = x + im->w > s->w ? s->w - x : im->w, y1 = y + im->h > s->h ? s->h - y : im->h, i, j;
    for (j = y0; j < y1; j++) {
        const uint16_t* p = im->px + (size_t)j * im->w;
        uint16_t* d = s->px + (size_t)(y + j) * s->pitch + x;
        for (i = x0; i < x1; i++) d[i] |= p[i];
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
static const Face* face_of(int f) { return faces[f < 0 ? 0 : f > 6 ? 6 : f]; }
enum { FACE_UI16 = 4, FACE_UI32, FACE_UI48 };

static void put_cov(Surf* s, int x, int y, uint8_t cov, uint16_t c) {
    uint16_t* d;
    if (x < 0 || y < 0 || x >= s->w || y >= s->h || !cov) return;
    d = &s->px[(size_t)y * s->pitch + x];
    *d = cov >= 250 ? c : mix(*d, c, (cov * 128 + 127) / 255);        /* mix(a, b, t): t = 128 is all b */
}

static const Glyph* glyph_of(const Face* f, unsigned ch) { return &f->g[ch >= 32 && ch <= 255 ? ch - 32 : '?' - 32]; }

static int text_width(int face, const char* t, int n) {
    const Face* f = face_of(face);
    int i, w = 0;
    for (i = 0; i < n; i++) w += glyph_of(f, (unsigned char)t[i])->adv;
    return w;
}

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

static int g_ox, g_oy, g_cw = 640;      /* when a strip of the screen is drawn: its corner, and the whole picture's width */
static void draw_inst(Surf* s, const Inst* in) {
    const Object* o = in->o;
    int sx = in->shown_x - G.view_x - g_ox, sy = in->shown_y - G.view_y - g_oy;
    if (!in->shown) return;                      /* created during this tick's events: seen from the next one */
    if (!in->visible || (in->flash_ms > 0 && in->flash_on)) return;
    if (o->type == OT_ACTIVE) {
        if (in->shown_image >= 0) {
            const Image* im = &A.img[in->shown_image];
            if (in->ink == 5) blit_or(s, im, sx - im->hx, sy - im->hy);
            else blit_ink(s, im, sx - im->hx, sy - im->hy, im->w, im->h, 1, in->semi, in->ink == 2 ? 0xffff : 0);
        }
    } else if (o->type == OT_STRING) {
        if (in->text_shown) draw_text(s, sx, sy, o->w > 0 ? o->w : g_cw, o->h > 0 ? o->h : 20, in->text,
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
    }
}

/* The level's scenery (background colour, backdrop pieces, pasted pictures) does not move: it is painted once into its
 * own buffer and copied under the moving things each tick. */
static uint16_t scene[640 * 480];
static unsigned scene_serial;
static int scene_x, scene_y, scene_paste;

static void paint_scene(int w, int h) {
    Surf s = { scene, w, h, w };
    const Frame* f = &A.frame[G.frame];
    int i;
    fill(&s, 0, 0, w, h, rgb_ref(f->bg));
    for (i = 0; i < f->nplaced; i++) {
        const Placed* p = &f->placed[i];
        const Object* o = &A.obj[p->obj];
        if (!o->used || p->link || o->type > OT_BACKDROP) continue;
        draw_backdrop(&s, o, p->x - G.view_x, p->y - G.view_y);
    }
    for (i = 0; i < G.npaste; i++) {
        const Image* im = &A.img[G.paste[i].image];
        blit(&s, im, G.paste[i].x - im->hx - G.view_x, G.paste[i].y - im->hy - G.view_y, im->w, im->h, 1, 0);
    }
}

/* ---- drawing only what changed ----
 * The picture stays in the buffer from one tick to the next. Each object's look is boiled down to a small record; the
 * ones whose record differs from last tick's (or that came or went) mark the 32 x 32 blocks they covered or cover now.
 * Each run of marked blocks is rebuilt from the scenery and every object on top of it is drawn again in order, so the
 * result is the same pixels a full redraw makes (the test builds can check that every tick). */
typedef struct { int x0, y0, x1, y1; } Rect;
typedef struct { const Object* o; int drawn, sx, sy, image, ink, semi, value, minv, maxv; unsigned th; Rect r; } Sig;
static Sig sig_a[MAX_INST], sig_b[MAX_INST];
static Sig *sig_cur = sig_a, *sig_old = sig_b;
static int n_old, g_valid;
static uint16_t* last_fb; static int last_pitch;
#define BLK 32
static int strips[256][4], n_strips = -1;         /* what the last picture rebuilt (x, y, w, h); -1: all of it */

void render_invalidate(void) { g_valid = 0; }
int render_changed(int (**out)[4]) { if (!g_valid || n_strips < 0) return -1; *out = strips; return n_strips; }

static void sig_of(const Inst* in, Sig* g, int w) {
    const Object* o = in->o;
    int sx = in->shown_x - G.view_x, sy = in->shown_y - G.view_y;
    memset(g, 0, sizeof *g);
    g->o = o;
    if (!in->shown || !in->visible || in->dead || (in->flash_ms > 0 && in->flash_on)) return;       /* nothing is drawn */
    if (o->type == OT_ACTIVE) {
        if (in->shown_image < 0 || in->shown_image >= MAX_IMAGES) return;
        {
            const Image* im = &A.img[in->shown_image];
            g->drawn = 1; g->image = in->shown_image; g->ink = in->ink; g->semi = in->semi;
            g->r.x0 = sx - im->hx; g->r.y0 = sy - im->hy; g->r.x1 = g->r.x0 + im->w; g->r.y1 = g->r.y0 + im->h;
        }
    } else if (o->type == OT_STRING) {
        int top, bot, W = o->w > 0 ? o->w : w;
        unsigned hsh = 2166136261u;
        const char* t;
        if (!in->text_shown) return;
        draw_text(NULL, sx, sy, W, o->h > 0 ? o->h : 20, in->text, o->text_font >= 0 && o->text_font < MAX_FONTS ? A.font_face[o->text_font] : 0, 0, o->text_flags, &top, &bot);
        for (t = in->text; *t; t++) hsh = (hsh ^ (unsigned char)*t) * 16777619u;
        g->drawn = 1; g->sx = sx; g->sy = sy; g->th = hsh;
        g->r.x0 = sx - 2; g->r.x1 = sx + W + 2; g->r.y0 = top - 16; g->r.y1 = bot + 16;
    } else if (o->type == OT_COUNTER) {
        if (o->display == 1 && o->ndigits >= 10) {
            char num[16];
            int i, n = snprintf(num, sizeof num, "%d", in->value), tw = 0, mh = 0;
            for (i = 0; i < n; i++) {
                int d = num[i] == '-' ? 10 : num[i] - '0';
                if (d >= o->ndigits || o->digits[d] >= MAX_IMAGES) continue;
                tw += A.img[o->digits[d]].w; if (A.img[o->digits[d]].h > mh) mh = A.img[o->digits[d]].h;
            }
            g->drawn = 1; g->sx = sx; g->sy = sy; g->value = in->value; g->semi = in->semi;
            g->r.x0 = sx - tw; g->r.x1 = sx; g->r.y0 = sy - mh; g->r.y1 = sy;
        } else if ((o->display == 2 || o->display == 3) && in->maxv > in->minv) {
            g->drawn = 1; g->sx = sx; g->sy = sy; g->value = in->value; g->minv = in->minv; g->maxv = in->maxv;
            g->r.x0 = sx; g->r.y0 = sy; g->r.x1 = sx + o->w; g->r.y1 = sy + o->h;
        }
    }
}

static void mark(unsigned char* dirty, int bw, int bh, const Rect* r) {
    int x0 = r->x0 < 0 ? 0 : r->x0, y0 = r->y0 < 0 ? 0 : r->y0, x1 = r->x1, y1 = r->y1, bx, by;
    if (x1 > bw * BLK) x1 = bw * BLK;
    if (y1 > bh * BLK) y1 = bh * BLK;
    if (x1 <= x0 || y1 <= y0) return;
    for (by = y0 / BLK; by <= (y1 - 1) / BLK; by++)
        for (bx = x0 / BLK; bx <= (x1 - 1) / BLK; bx++) dirty[by * bw + bx] = 1;
}

static void full_draw(uint16_t* fb, int w, int h, int pitch, const Sig* sg, int n) {
    Surf s = { fb, w, h, pitch };
    int i, y;
    for (y = 0; y < h; y++) memcpy(fb + (size_t)y * pitch, scene + (size_t)y * w, (size_t)w * 2);
    g_ox = g_oy = 0; g_cw = w;
    for (i = 0; i < n; i++) if (sg[i].drawn) draw_inst(&s, G.draw[i]);
}

void render_frame(uint16_t* fb, int w, int h, int pitch) {
    int i, n = G.ndraw > MAX_INST ? MAX_INST : G.ndraw, full = 0;
    if (w > 640 || h > 480) return;
    if (scene_serial != G.serial || scene_x != G.view_x || scene_y != G.view_y || scene_paste != G.npaste) {
        paint_scene(w, h);
        scene_serial = G.serial; scene_x = G.view_x; scene_y = G.view_y; scene_paste = G.npaste;
        full = 1;
    }
    if (!g_valid || fb != last_fb || pitch != last_pitch) full = 1;
#ifdef MINIGOLF_TEST
    if (getenv("MINIGOLF_FULLDRAW")) full = 1;
#endif
    for (i = 0; i < n; i++) sig_of(G.draw[i], &sig_cur[i], w);
    if (full) {
        full_draw(fb, w, h, pitch, sig_cur, n);
        n_strips = -1;
    } else {
        enum { BW = 640 / BLK, BH = 480 / BLK };
        unsigned char dirty[BH * BW];
        int by, bx, m = n > n_old ? n : n_old;
        memset(dirty, 0, sizeof dirty);
        for (i = 0; i < m; i++) {
            const Sig* c = i < n ? &sig_cur[i] : NULL;
            const Sig* o = i < n_old ? &sig_old[i] : NULL;
            if (c && o && !memcmp(c, o, sizeof *c)) continue;
            if (c && c->drawn) mark(dirty, BW, BH, &c->r);
            if (o && o->drawn) mark(dirty, BW, BH, &o->r);
        }
        n_strips = 0;
        for (by = 0; by < BH; by++) {
            for (bx = 0; bx < BW; ) {
                int run, x, y, sw, sh, k;
                Surf v;
                if (!dirty[by * BW + bx]) { bx++; continue; }
                for (run = 1; bx + run < BW && dirty[by * BW + bx + run]; run++) {}
                x = bx * BLK; y = by * BLK; sw = run * BLK; sh = BLK;
                if (x + sw > w) sw = w - x;
                if (y + sh > h) sh = h - y;
                if (sw > 0 && sh > 0) {
                    v.px = fb + (size_t)y * pitch + x; v.w = sw; v.h = sh; v.pitch = pitch;
                    for (k = 0; k < sh; k++) memcpy(v.px + (size_t)k * pitch, scene + (size_t)(y + k) * w + x, (size_t)sw * 2);
                    g_ox = x; g_oy = y; g_cw = w;
                    for (k = 0; k < n; k++) {
                        const Rect* r = &sig_cur[k].r;
                        if (sig_cur[k].drawn && r->x1 > x && r->x0 < x + sw && r->y1 > y && r->y0 < y + sh) draw_inst(&v, G.draw[k]);
                    }
                    if (n_strips < 256) { strips[n_strips][0] = x; strips[n_strips][1] = y; strips[n_strips][2] = sw; strips[n_strips][3] = sh; n_strips++; }
                    else n_strips = 1000;
                }
                bx += run;
            }
        }
        if (n_strips > 256) n_strips = -1;
#ifdef MINIGOLF_TEST
        if (getenv("MINIGOLF_INCCHECK")) {
            static uint16_t chk[640 * 480];
            int y;
            static unsigned long cnt, area;
            { int k; cnt++; for (k = 0; k < n_strips; k++) area += (unsigned long)strips[k][2] * strips[k][3]; }
            if (cnt % 500 == 0) fprintf(stderr, "incstat: %lu incremental pictures, avg %.0f px rebuilt of 307200\n", cnt, (double)area / cnt);
            full_draw(chk, w, h, w, sig_cur, n);
            for (y = 0; y < h; y++)
                if (memcmp(chk + (size_t)y * w, fb + (size_t)y * pitch, (size_t)w * 2)) {
                    fprintf(stderr, "minigolf: INCREMENTAL DRAW DIFFERS from the full draw at tick %u, row %d (frame %d)\n", G.tick, y, G.frame);
                    exit(3);
                }
        }
#endif
    }
    { Sig* t = sig_old; sig_old = sig_cur; sig_cur = t; n_old = n; }
    last_fb = fb; last_pitch = pitch; g_valid = 1;
}

static void centered(Surf* s, const char* line, int len, int y, uint16_t color) {
    char buf[96];
    snprintf(buf, sizeof buf, "%.*s", len, line);
    draw_text(s, (s->w - text_width(FACE_UI16, buf, (int)strlen(buf))) / 2, y, 4 * s->w, 20, buf, FACE_UI16, color, 0, NULL, NULL);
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
static int ui_face(int scale) { return scale == 1 ? FACE_UI16 : scale == 2 ? FACE_UI32 : FACE_UI48; }
int render_text_w(const char* t, int scale) { return text_width(ui_face(scale), t, (int)strlen(t)); }

/* One line of text in one of the port's faces (scale 1, 2, 3 = 16, 32, 48 pixels); y is the top of the line. */
void render_text(uint16_t* fb, int w, int h, int pitch, int x, int y, const char* t, int scale, uint16_t color) {
    Surf s = { fb, w, h, pitch };
    const Face* f = face_of(ui_face(scale));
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
