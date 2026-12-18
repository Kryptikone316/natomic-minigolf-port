/* The event interpreter.
 *
 * Each row starts with every object "selected". A condition on an object narrows that object's selection to the
 * instances that satisfy it; if none are left the row stops. Actions then apply to what is left. */
#include "game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned g_unknown_ops;

#define MAX_DEPTH 6
typedef struct {
    unsigned gen;
    unsigned stamp[MAX_OBJECTS];
    InstList sel[MAX_OBJECTS];
    int pair;                   /* which of an action's copies is being worked on, counted from the newest */
} Ctx;

static Ctx* ctxs[MAX_DEPTH];
static int depth;
static const char* cur_loop;
static int last_true[8192];
static int* loop_rows;
static int nloop_rows;

static void unknown(const char* what, int t, int n) {
    static uint8_t seen[3][256][256];
    int k = what[0] == 'c' ? 0 : what[0] == 'a' ? 1 : 2;
    g_unknown_ops++;
    if (!seen[k][(uint8_t)t][(uint8_t)n]) {
        seen[k][(uint8_t)t][(uint8_t)n] = 1;
        fprintf(stderr, "minigolf: unsupported %s %d,%d\n", what, t, n);
    }
}

/* ------------------------------------------------------------------ selection */
static void push_inst(InstList* l, Inst* in) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 8;
        l->v = realloc(l->v, (size_t)l->cap * sizeof(Inst*));
        if (!l->v) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
    }
    l->v[l->n++] = in;
}

static InstList* selection(Ctx* c, int obj) {
    InstList* s = &c->sel[obj];
    if (c->stamp[obj] != c->gen) {
        const InstList* all = &G.by_obj[obj];
        c->stamp[obj] = c->gen;
        /* a destroyed object goes away only after the event pass: later rows of the same tick still see it
         * (this game's title screen depends on that) */
        if (all->n > s->cap) {
            s->cap = all->n * 2;
            s->v = realloc(s->v, (size_t)s->cap * sizeof(Inst*));
            if (!s->v) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
        }
        if (all->n <= 8) { int q; for (q = 0; q < all->n; q++) s->v[q] = all->v[q]; }
        else memcpy(s->v, all->v, (size_t)all->n * sizeof(Inst*));
        s->n = all->n;
    }
    return s;
}

/* An object reference is one object, or (bit 15) a qualifier: every object of that kind carrying it. */
typedef struct { int key, n; uint16_t* v; } QualList;
static QualList quals[256];
static int nquals;
static uint16_t single_ids[MAX_OBJECTS];

#define QUAL_WORDS 256
#define QUAL_TYPES 64
static int16_t qual_slot[QUAL_WORDS * QUAL_TYPES];       /* where each group's list is, by group and kind: -1 = not made yet */
static unsigned char possible[MAX_OBJECTS];          /* the kinds of object that can exist in this level: placed in it, or made by one of its events */

static int members(int word, int type, const uint16_t** out) {
    int key, i, j, n = 0;
    uint16_t tmp[MAX_OBJECTS];
    if (!(word & 0x8000)) {
        int id = word < MAX_OBJECTS ? word : 0;
        single_ids[id] = (uint16_t)id;
        *out = &single_ids[id];
        return A.obj[id].used ? 1 : 0;
    }
    key = (word & 0x7FFF) << 8 | (type & 0xFF);
    if ((word & 0x7FFF) < QUAL_WORDS && (type & 0xFF) < QUAL_TYPES) {
        int16_t* slot = &qual_slot[(word & 0x7FFF) * QUAL_TYPES + (type & 0xFF)];
        if (*slot >= 0) { *out = quals[*slot].v; return quals[*slot].n; }
    } else for (i = 0; i < nquals; i++) if (quals[i].key == key) { *out = quals[i].v; return quals[i].n; }
    for (i = 0; i < MAX_OBJECTS; i++) {
        const Object* o = &A.obj[i];
        if (!o->used || o->type != type || !possible[i]) continue;      /* (a kind that cannot be here has nothing to select) */
        for (j = 0; j < o->nqual; j++) if (o->qual[j] == (word & 0x7FFF)) { tmp[n++] = (uint16_t)i; break; }
    }
    if (nquals >= 256) { *out = NULL; return 0; }
    quals[nquals].key = key; quals[nquals].n = n;
    quals[nquals].v = malloc((size_t)(n ? n : 1) * 2);
    memcpy(quals[nquals].v, tmp, (size_t)n * 2);
    *out = quals[nquals].v;
    if ((word & 0x7FFF) < QUAL_WORDS && (type & 0xFF) < QUAL_TYPES) qual_slot[(word & 0x7FFF) * QUAL_TYPES + (type & 0xFF)] = (int16_t)nquals;
    nquals++;
    return n;
}

/* ------------------------------------------------------------------ expressions */
enum { V_INT, V_DBL, V_STR };
typedef struct { int type; int i; double d; const char* s; } V;

static char strbuf[16][400];
static int strbuf_at;
static const char* keep(const char* s) {
    char* b = strbuf[strbuf_at++ & 15];
    snprintf(b, 400, "%s", s);
    return b;
}

static V vint(int i) { V v = { V_INT, i, 0, "" }; return v; }
static V vdbl(double d) { V v = { V_DBL, 0, d, "" }; return v; }
static V vstr(const char* s) { V v = { V_STR, 0, 0, s }; return v; }
static double num(V v) { return v.type == V_INT ? v.i : v.type == V_DBL ? v.d : atof(v.s); }
static int inum(V v) {
    double d;
    if (v.type == V_INT) return v.i;
    d = num(v);
    if (!(d > -2147483000.0 && d < 2147483000.0)) return 0;
    /* narrowed to single precision, then cut off, as the original does (checked on the parallax skies:
     * 902 / 1.1 must give 820, and values ending in .667 must go down) */
    return (int)(float)d;
}

static V apply(int op, V a, V b) {
    if (a.type == V_STR && b.type == V_STR && op == 2) {
        char t[400];
        snprintf(t, sizeof t, "%.199s%.199s", a.s, b.s);
        return vstr(keep(t));
    }
    if (a.type == V_DBL || b.type == V_DBL) {
        double x = num(a), y = num(b);
        switch (op) {
            case 2: return vdbl(x + y);
            case 4: return vdbl(x - y);
            case 6: return vdbl(x * y);
            case 8: return vdbl(y != 0 ? x / y : 0);
            case 12: return vdbl(pow(x, y));
            default: break;
        }
    }
    {
        int x = inum(a), y = inum(b);
        switch (op) {
            case 2: return vint((int)((unsigned)x + (unsigned)y));
            case 4: return vint((int)((unsigned)x - (unsigned)y));
            case 6: return vint((int)((unsigned)x * (unsigned)y));
            case 8: return vint(y && !(y == -1 && x == (-2147483647 - 1)) ? x / y : 0);
            case 10: return vint(y && y != -1 ? x % y : 0);
            case 12: return vint((int)pow(x, y));
            case 14: return vint(x & y);
            case 16: return vint(x | y);
            case 18: return vint(x ^ y);
            default: unknown("operator", 0, op); return vint(0);
        }
    }
}

/* The instance an expression or a relative position means: the one being processed if it is that object, else one
 * of the selected. The original counts copies from the NEWEST, and pairs them off with the copies an action is working
 * through: its first (newest) takes the newest, its second the next, and so on round. So one player sent to "the other
 * door" gets the newest copy - the levels keep older spares far outside the frame - and each chain's middle piece goes
 * between that chain's own two ends. Outside an action's loop it is simply the newest. */
static Inst* ref_inst(Ctx* c, Inst* self, int word, int type) {
    const uint16_t* ids;
    int n, i, k;
    n = members(word, type, &ids);
    if (self) for (i = 0; i < n; i++) if (ids[i] == self->o->id) return self;
    for (k = 0; k < 2; k++) {
        for (i = 0; i < n; i++) {
            InstList* s;
            if (k == 0 && c->stamp[ids[i]] != c->gen) continue;      /* first prefer objects the row has narrowed */
            s = selection(c, ids[i]);
            if (s->n) return s->v[s->n - 1 - c->pair % s->n];
        }
    }
    return NULL;
}

static V obj_expr(Ctx* c, Inst* self, const XOp* x) {
    Inst* in = ref_inst(c, self, x->obj, x->t);
    if (!in) return vint(0);
    if (x->t == OT_STRING && x->n == 49) return vstr(keep(in->text));                /* the text it shows */
    if (in->o->ext == EXT_PARSER && x->n == 54) return vint((int)strlen(in->source));  /* the parsed string's length */
    if (in->o->ext == EXT_INI || in->o->ext == EXT_EDIT) return vstr("");           /* the online form's name */
    if (x->t == OT_COUNTER && x->n == 48) return vint(in->value);                     /* a counter's value */
    switch (x->n) {
        case 1: return vint(ifloor(in->y));
        case 2: return vint(in->forced_frame >= 0 ? in->forced_frame : in->frame);
        case 3: return vint(in->speed);
        case 6: return vint(in->dir);
        case 11: return vint(ifloor(in->x));
        case 14: return vint(in->cur_anim);
        case 15: return vint(G.by_obj[in->o->id].n);                                    /* how many there are */
        case 16: return vint(x->extra < NALT ? in->alt[x->extra] : 0);
        case 7: case 8: case 9: case 10: {
            int bx, by, bw, bh;
            if (!inst_box(in, &bx, &by, &bw, &bh)) return vint(0);
            return vint(x->n == 7 ? bx : x->n == 8 ? bx + bw : x->n == 9 ? by : by + bh);
        }
        default: break;
    }
    unknown("object expression", x->t, x->n);
    return vint(0);
}

static V sys_expr(const XOp* x) {
    const Frame* f = &A.frame[G.frame];
    if (x->t == -3) {
        switch (x->n) {
            case 2: return vint(G.view_x);
            case 3: return vint(G.view_x + A.win_w);
            case 4: return vint(G.view_y);
            case 5: return vint(G.view_y + A.win_h);
            case 6: return vint(f->w);
            case 7: return vint(f->h);
            case 8: return vint(G.frame + 1);
            default: break;
        }
    }
    if (x->t == -5 && x->n == 0) return vint(G.ndraw);
    if (x->t == -6) return vint(0);                                   /* there is no mouse */
    if (x->t == -7 && x->n == 1) return vint(G.lives);
    if (x->t == -1 && (x->n == 6 || x->n == 7)) return vstr("");        /* the game's drive and folder: only ever in front of a file name */
    unknown("expression", x->t, x->n);
    return vint(0);
}

/* An expression of whole numbers only (constants, object values, + - * / mod and or xor) needs no type tags: the same
 * answers, found with plain integers. Most of the game's expressions are like that ("X + 2", "AltA - 1"). */
static int expr_is_simple(const Expr* e) {
    int i;
    for (i = 0; i < e->n; i++) {
        const XOp* x = &e->op[i];
        switch (x->kind) {
            case X_INT: break;
            case X_OBJ: if (!((x->t == 2 || x->t >= OT_EXT) && x->n != 13 && x->n != 48)) return 0; if (x->t >= OT_EXT && x->n != 82) return 0; break;
            case X_OP: if (x->n != 2 && x->n != 4 && x->n != 6 && x->n != 8 && x->n != 10 && x->n != 14 && x->n != 16 && x->n != 18) return 0; break;
            default: return 0;
        }
    }
    return e->n > 0;
}

static V eval(Ctx* c, Inst* self, const Expr* e) {
    V st[48];
    int n = 0, i;
    if (e->simple < 0) ((Expr*)e)->simple = (int8_t)expr_is_simple(e);
    if (e->simple) {
        int si[48];
        for (i = 0; i < e->n; i++) {
            const XOp* x = &e->op[i];
            int r;
            if (x->kind == X_INT) r = x->i;
            else if (x->kind == X_OBJ) r = obj_expr(c, self, x).i;
            else {
                if (n < 2) { if (n == 1 && x->n == 4) si[0] = (int)(0u - (unsigned)si[0]); continue; }    /* unary minus */
                {
                    int a2 = si[n - 2], b2 = si[n - 1];
                    switch (x->n) {
                        case 2: r = (int)((unsigned)a2 + (unsigned)b2); break;
                        case 4: r = (int)((unsigned)a2 - (unsigned)b2); break;
                        case 6: r = (int)((unsigned)a2 * (unsigned)b2); break;
                        case 8: r = b2 && !(b2 == -1 && a2 == (-2147483647 - 1)) ? a2 / b2 : 0; break;
                        case 10: r = b2 && b2 != -1 ? a2 % b2 : 0; break;
                        case 14: r = a2 & b2; break;
                        case 16: r = a2 | b2; break;
                        default: r = a2 ^ b2; break;
                    }
                    n -= 2;
                }
            }
            if (n < 48) si[n++] = r;
        }
        return vint(n ? si[n - 1] : 0);
    }
    for (i = 0; i < e->n; i++) {
        const XOp* x = &e->op[i];
        V r;
        switch (x->kind) {
            case X_INT: r = vint(x->i); break;
            case X_DBL: r = vdbl(x->d); break;
            case X_STR: r = vstr(x->s); break;
            case X_OP:
                if (n < 2) { if (n == 1 && x->n == 4) { st[0] = apply(4, vint(0), st[0]); } continue; }   /* unary minus */
                r = apply(x->n, st[n - 2], st[n - 1]); n -= 2; break;
            case X_RANDOM: r = vint(rnd(n ? inum(st[--n]) : 0)); break;
            case X_TOSTR: {
                char t[64];
                V v = n ? st[--n] : vint(0);
                if (v.type == V_DBL) snprintf(t, sizeof t, "%g", v.d);
                else if (v.type == V_INT) snprintf(t, sizeof t, "%d", v.i);
                else snprintf(t, sizeof t, "%.60s", v.s);
                r = vstr(keep(t)); break;
            }
            case X_FN: {
                V a = n ? st[--n] : vint(0), b;
                switch (x->n) {
                    case 29: r = a.type == V_DBL ? vdbl(fabs(a.d)) : vint(abs(inum(a))); break;
                    case 28: r = vint((int)num(a)); break;
                    case 30: r = vint((int)ceil(num(a))); break;
                    case 31: r = vint((int)floor(num(a))); break;
                    default:
                        b = n ? st[--n] : vint(0);                                  /* Min(a, b) / Max(a, b): b is the first argument */
                        { double lo = num(a) < num(b) ? num(a) : num(b), hi = num(a) < num(b) ? num(b) : num(a); r = x->n == 40 ? vdbl(lo) : vdbl(hi); }
                        if (a.type != V_DBL && b.type != V_DBL) r = vint((int)r.d);
                        break;
                }
                break;
            }
            case X_SIN: r = vdbl(sin((n ? num(st[--n]) : 0) * 3.14159265358979 / 180.0)); break;
            case X_COS: r = vdbl(cos((n ? num(st[--n]) : 0) * 3.14159265358979 / 180.0)); break;
            case X_SYS: r = sys_expr(x); break;
            case X_OBJ:
                if (x->t == 32 && x->n == 51) {                                        /* the first n characters */
                    int len = n ? inum(st[--n]) : 0;
                    Inst* in = ref_inst(c, self, x->obj, x->t);
                    char t[400];
                    snprintf(t, sizeof t, "%.*s", len < 0 ? 0 : len > 399 ? 399 : len, in ? in->source : "");
                    r = vstr(keep(t));
                } else if (x->t == 2 && x->n == 13) {
                    int bit = n ? inum(st[--n]) : 0;
                    Inst* in = ref_inst(c, self, x->obj, x->t);
                    r = vint(in ? (int)((in->flags >> (bit & 31)) & 1) : 0);
                } else r = obj_expr(c, self, x);
                break;
            default: r = vint(0); break;
        }
        if (n < 48) st[n++] = r;
    }
    return n ? st[n - 1] : vint(0);
}

static V pval(Ctx* c, Inst* self, const Param* p) { return eval(c, self, &p->expr); }

/* Most numbers in the events are plain constants. They skip the evaluator: it is far too much work for them on the
 * handheld, which runs several thousand of these tests a tick. */
static inline int is_constant(const Param* p) { return p->expr.n == 1 && p->expr.op[0].kind == X_INT; }
static int pint(Ctx* c, Inst* self, const Param* p) { return is_constant(p) ? p->expr.op[0].i : inum(eval(c, self, &p->expr)); }
static const char* pstr(Ctx* c, Inst* self, const Param* p) {
    V v = eval(c, self, &p->expr);
    return v.type == V_STR ? v.s : "";
}

static int compare(V a, int cmp, V b) {
    int r;
    if (a.type == V_STR && b.type == V_STR) r = strcmp(a.s, b.s);
    else { double x = num(a), y = num(b); r = x < y ? -1 : x > y ? 1 : 0; }
    switch (cmp) {
        case 0: return r == 0;
        case 1: return r != 0;
        case 2: return r <= 0;
        case 3: return r < 0;
        case 4: return r >= 0;
        default: return r > 0;
    }
}

/* is "value <cmp> the parameter" true? */
static inline int test_value(Ctx* c, Inst* self, int value, int cmp, const Param* p) {
    int b;
    if (!is_constant(p)) return compare(vint(value), cmp, pval(c, self, p));
    b = p->expr.op[0].i;
    switch (cmp) {
        case 0: return value == b;
        case 1: return value != b;
        case 2: return value <= b;
        case 3: return value < b;
        case 4: return value >= b;
        default: return value > b;
    }
}

/* ------------------------------------------------------------------ positions */
static int resolve_pos(Ctx* c, Inst* self, const Position* p, double* x, double* y) {
    double ox = p->x, oy = p->y;
    if (p->parent == 0xFFFF) { *x = ox; *y = oy; return 1; }
    {
        Inst* par = ref_inst(c, self, p->parent, p->ptype);
        double bx, by;
        if (!par) return 0;
        bx = par->x; by = par->y;
        if ((p->pflags & 2) && par->image >= 0) { bx += A.img[par->image].ax - A.img[par->image].hx; by += A.img[par->image].ay - A.img[par->image].hy; }
        if (p->pflags & 1) {                                     /* offset turned with the parent's direction */
            double a = par->dir * 3.14159265358979 / 16.0, cs = cos(a), sn = sin(a), rx = ox * cs + oy * sn, ry = -ox * sn + oy * cs;
            ox = ifloor(rx + 0.5); oy = ifloor(ry + 0.5);
        }
        *x = bx + ox; *y = by + oy;
        return 1;
    }
}

/* ------------------------------------------------------------------ conditions */
static int object_test(Ctx* c, Inst* in, const Ace* a) {
    const Param* p = a->p;
    switch (a->n) {
        case -1: return test_value(c, in, in->forced_frame >= 0 ? in->forced_frame : in->frame, p[0].cmp, &p[0]);
        case -2: return in->fin_anim == p[0].value && in->fin_tick == (int)G.tick;
        case -3: return inst_anim_playing(in, p[0].value);
        case -8: return (p[0].mask >> in->dir) & 1;
        case -7: return !in->moving || in->speed == 0;                                  /* stopped */
        case -20: return in->node_tick == G.tick + 1;                                   /* reached a path node */
        case -22: {                                                                     /* within n pixels of the window's edge */
            int m = pint(c, in, &p[0]), x, y, w, h;
            if (!inst_box(in, &x, &y, &w, &h)) return 0;
            x -= G.view_x; y -= G.view_y;
            return x <= m || y <= m || x + w >= A.win_w - m || y + h >= A.win_h - m;
        }
        case -28: return in->visible;
        case -10: {
            int x, y, w, h;
            const Frame* f = &A.frame[G.frame];
            if (!inst_box(in, &x, &y, &w, &h)) { x = (int)in->x; y = (int)in->y; w = h = 1; }
            return x + w <= 0 || y + h <= 0 || x >= f->w || y >= f->h;
        }
        case -15: return test_value(c, in, in->speed, p[0].cmp, &p[0]);
        case -16: return test_value(c, in, ifloor(in->y), p[0].cmp, &p[0]);
        case -17: return test_value(c, in, ifloor(in->x), p[0].cmp, &p[0]);
        case -23: return inst_overlap_backdrop(in);
        case -24: return !((in->flags >> (pint(c, in, &p[0]) & 31)) & 1);
        case -25: return (in->flags >> (pint(c, in, &p[0]) & 31)) & 1;
        case -27: return test_value(c, in, p[0].value < NALT ? in->alt[p[0].value] : 0, p[1].cmp, &p[1]);
        case -49: return test_value(c, in, in->value, p[0].cmp, &p[0]);                 /* counter value */
        default: unknown("condition", a->t, a->n); return 0;
    }
}

/* The other side of "object overlaps object": the rectangles of a whole object or group, side by side, with the
 * rectangle around them all. These tests are the busy levels' main cost (32,000 pairs a tick in the first cave).
 * Many rows test against the same few groups, mostly ones that stand still, so a list is kept until one of its
 * own types has a rectangle change (live or as drawn), or an instance appear or go. */
typedef struct { int x0, y0, x1, y1, image; Inst* in; } Box;
typedef struct { int key, n, cap, x0, y0, x1, y1; unsigned stamp; Box* v; } Boxes;

/* In "A overlaps B", A is where it is now, but B is where it was drawn: the place and picture it had before this
 * pass of the events (and again after a scroll repaints). So what this tick's events have done to B does not count
 * yet. Measured against the original: the game's push rule nudges a block by a pixel just before asking whether the
 * player touches it, and only works because the nudge is not seen. An instance made during this pass has not been
 * drawn, and counts where it is. */
static void other_rect(const Inst* o, Box* v) {
    if (o->drawn_image >= 0) { v->x0 = o->drawn_x0; v->y0 = o->drawn_y0; v->x1 = o->drawn_x1; v->y1 = o->drawn_y1; v->image = o->drawn_image; }
    else { v->x0 = o->bx0; v->y0 = o->by0; v->x1 = o->bx1; v->y1 = o->by1; v->image = o->image; }
}

static int overlaps_other(const Inst* a, const Inst* o) {
    Box b;
    other_rect(o, &b);
    return a->bx0 < b.x1 && b.x0 < a->bx1 && a->by0 < b.y1 && b.y0 < a->by1 && inst_overlap_at(a, o, b.x0, b.y0, b.x1, b.y1, b.image);
}

static void boxes_add(Boxes* b, Inst* in) {
    Box* v;
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 16;
        b->v = realloc(b->v, (size_t)b->cap * sizeof(Box));
        if (!b->v) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
    }
    v = &b->v[b->n++];
    other_rect(in, v); v->in = in;
    if (v->x0 < b->x0) b->x0 = v->x0;
    if (v->y0 < b->y0) b->y0 = v->y0;
    if (v->x1 > b->x1) b->x1 = v->x1;
    if (v->y1 > b->y1) b->y1 = v->y1;
}

static void boxes_empty(Boxes* b) { b->n = 0; b->x0 = b->y0 = 0x7fffffff; b->x1 = b->y1 = -0x7fffffff; }

/* The boxes of what this row means by the other side. A row that has already narrowed one of those types gets its
 * own list; otherwise it means every instance, and the shared list serves. */
static const Boxes* other_boxes(Ctx* c, int key, const uint16_t* oids, int no) {
    static Boxes cache[64], own;
    Boxes* b;
    unsigned stamp = 0;
    int k, j, fresh = 1;
    for (k = 0; k < no; k++) if (c->stamp[oids[k]] == c->gen) { fresh = 0; break; }
    if (!fresh) {
        boxes_empty(&own);
        for (k = 0; k < no; k++) {
            const InstList* t = selection(c, oids[k]);
            for (j = 0; j < t->n; j++) boxes_add(&own, t->v[j]);
        }
        return &own;
    }
    b = &cache[((unsigned)key ^ ((unsigned)key >> 8)) & 63];
    for (k = 0; k < no; k++) stamp += G.box_changes[oids[k]];            /* only ever goes up */
    if (b->key != key + 1 || b->stamp != stamp) {
        b->key = key + 1; b->stamp = stamp;
        boxes_empty(b);
        for (k = 0; k < no; k++) {
            const InstList* t = &G.by_obj[oids[k]];
            for (j = 0; j < t->n; j++) boxes_add(b, t->v[j]);
        }
    }
    return b;
}

/* "Upon collision" is true once for each contact: not again while the same object stays in touch, even with a
 * different partner. Returns whether this contact is a new one, and notes that it is going on. */
static int new_contact(Inst* in, const Ace* a) {
    const int n = (int)(sizeof in->touch / sizeof in->touch[0]);
    int i, spare = 0;
    for (i = 0; i < n; i++) {
        if (in->touch[i].cond == a) {
            int fresh = in->touch[i].tick + 1 < G.tick;
            in->touch[i].tick = G.tick;
            return fresh;
        }
        if (in->touch[i].tick < in->touch[spare].tick) spare = i;
    }
    in->touch[spare].cond = a; in->touch[spare].tick = G.tick;
    return 1;
}

static int object_condition(Ctx* c, const Ace* a) {
    const uint16_t* ids;
    int nm = members(a->obj, a->t, &ids), m, i, j, negate = a->flags2 & 1, total = 0;

    if (nm && A.obj[ids[0]].ext == EXT_BUTTON) return 0;          /* the online score form: the port has its own */
    if (a->n == -33) {                                                            /* there are none of them left */
        for (m = 0; m < nm; m++) { InstList* s = selection(c, ids[m]); total += s->n; }
        return (total == 0) ^ negate;
    }
    if (a->n == -32) {                                                            /* number of objects */
        for (m = 0; m < nm; m++) { InstList* s = selection(c, ids[m]); total += s->n; }
        return test_value(c, NULL, total, a->p[0].cmp, &a->p[0]) ^ negate;
    }
    if (a->n == -34) {                                                            /* pick one at random */
        int pick;
        Inst* chosen = NULL;
        for (m = 0; m < nm; m++) total += selection(c, ids[m])->n;
        if (!total) return 0;
        pick = rnd(total);
        for (m = 0; m < nm; m++) {
            InstList* s = selection(c, ids[m]);
            if (pick >= 0 && pick < s->n) { chosen = s->v[pick]; pick = -1; s->v[0] = chosen; s->n = 1; }
            else { if (pick >= 0) pick -= s->n; s->n = 0; }
        }
        return chosen != NULL;
    }
    if (a->n == -4) {                                                             /* overlapping another object */
        const uint16_t* other;
        static Inst* hit[MAX_INST];
        const uint16_t* oids;
        int no = members(a->p[0].obj, a->p[0].otype, &other), nhit = 0, shared = a->shared, k2;
        const Boxes* them = NULL;
        oids = other;
        if (shared < 0) {                                  /* (the same for every tick of the level) */
            shared = 0;
            for (m = 0; m < nm; m++) for (k2 = 0; k2 < no; k2++) if (ids[m] == oids[k2]) shared = 1;
            ((Ace*)a)->shared = (int8_t)shared;
        }
        for (m = 0; m < nm; m++) {
            InstList* s;
            int w = 0;
            if (!G.by_obj[ids[m]].n && c->stamp[ids[m]] != c->gen) continue;      /* none of this kind exist: nothing to test or narrow */
            s = selection(c, ids[m]);
            /* (when the two sides share a type, the list being narrowed is also being read: the plain loop below) */
            if (!shared && s->n && !them) them = other_boxes(c, a->p[0].obj << 8 | (a->p[0].otype & 0xFF), oids, no);
            for (i = 0; i < s->n; i++) {
                Inst* in = s->v[i];
                int found = 0, k;
                if (!shared) {
                    int x0 = in->bx0, y0 = in->by0, x1 = in->bx1, y1 = in->by1;
                    if (x0 < them->x1 && them->x0 < x1 && y0 < them->y1 && them->y0 < y1)
                        for (j = 0; j < them->n; j++) {
                            const Box* b = &them->v[j];
                            int h;
                            if (x0 >= b->x1 || b->x0 >= x1 || y0 >= b->y1 || b->y0 >= y1 || !inst_overlap_at(in, b->in, b->x0, b->y0, b->x1, b->y1, b->image)) continue;
                            found = 1;
                            if (negate) break;
                            for (h = 0; h < nhit && hit[h] != b->in; h++) {}
                            if (h == nhit && nhit < MAX_INST) hit[nhit++] = b->in;
                        }
                } else for (k = 0; k < no; k++) {
                    InstList* t = selection(c, oids[k]);
                    for (j = 0; j < t->n; j++)
                        if (overlaps_other(in, t->v[j])) {
                            int h;
                            found = 1;
                            if (negate) break;
                            for (h = 0; h < nhit && hit[h] != t->v[j]; h++) {}
                            if (h == nhit && nhit < MAX_INST) hit[nhit++] = t->v[j];
                        }
                    if (found && negate) break;
                }
                if (a->edge && found && !negate) found = new_contact(in, a);
                if (found != negate) s->v[w++] = in;
            }
            s->n = w; total += w;
        }
        if (them && total) for (k2 = 0; k2 < no; k2++) selection(c, oids[k2]);   /* the row now "has" the other side */
        if (!negate && total) {                                                   /* narrow the other side too */
            int k;
            for (k = 0; k < no; k++) {
                InstList* t;
                int w = 0, self = 0;
                for (m = 0; m < nm; m++) if (ids[m] == oids[k]) self = 1;
                if (self) continue;
                t = selection(c, oids[k]);
                for (j = 0; j < t->n; j++) {
                    int h;
                    for (h = 0; h < nhit && hit[h] != t->v[j]; h++) {}
                    if (h < nhit) t->v[w++] = t->v[j];
                }
                t->n = w;
            }
        }
        return total > 0;
    }
    if (a->n == -30) {                                                            /* how many are in a zone */
        for (m = 0; m < nm; m++) {
            InstList* s = selection(c, ids[m]);
            const int* z = a->p[0].zone;
            for (i = 0; i < s->n; i++)
                total += s->v[i]->x >= z[0] && s->v[i]->x < z[2] && s->v[i]->y >= z[1] && s->v[i]->y < z[3];
        }
        return test_value(c, NULL, total, a->p[1].cmp, &a->p[1]) ^ negate;
    }
    for (m = 0; m < nm; m++) {
        InstList* s = selection(c, ids[m]);
        int w = 0;
        for (i = 0; i < s->n; i++)
            if ((!!object_test(c, s->v[i], a)) != negate) s->v[w++] = s->v[i];
        s->n = w; total += w;
    }
    return total > 0;
}

#if defined(MINIGOLF_TEST) && defined(__x86_64__)
/* test hook MINIGOLF_ROWPROF=1 also reports which kinds of condition take the time */
#include <x86intrin.h>
static int rowprof_on = -1;
static int condition_inner(Ctx* c, const Ace* a);
static struct { unsigned long long calls, cyc; } condprof[128 * 256];
static void condprof_report(void) {
    unsigned long long total = 0;
    int i, k, best[24];
    for (i = 0; i < 128 * 256; i++) total += condprof[i].cyc;
    fprintf(stderr, "condprof: %.0f thousand cycles a tick in conditions\n", (double)total / (G.tick ? G.tick : 1) / 1e3);
    for (k = 0; k < 24; k++) {
        int m = -1, j, seen;
        for (i = 0; i < 128 * 256; i++) { seen = 0; for (j = 0; j < k; j++) if (best[j] == i) seen = 1; if (!seen && (m < 0 || condprof[i].cyc > condprof[m].cyc)) m = i; }
        best[k] = m;
        if (m < 0 || !condprof[m].cyc) break;
        fprintf(stderr, "condprof: %2d. %s family %3d number %3d  %5.1f%%  %9llu calls  %6.0f cycles a call\n", k + 1, m / 256 >= 100 ? "object" : "system", m / 256 >= 100 ? m / 256 - 100 : -(m / 256), -((m % 256) > 127 ? (m % 256) - 256 : (m % 256)),
                100.0 * condprof[m].cyc / total, condprof[m].calls, (double)condprof[m].cyc / condprof[m].calls);
    }
}
static int condition(Ctx* c, const Ace* a) {
    unsigned long long t0;
    int r, key;
    if (rowprof_on <= 0) return condition_inner(c, a);
    { static int hooked; if (!hooked) { hooked = 1; atexit(condprof_report); } }
    t0 = __rdtsc();
    r = condition_inner(c, a);
    key = (a->t >= 0 ? 100 + (a->t & 27) : -a->t) * 256 + (a->n & 255);
    condprof[key].calls++; condprof[key].cyc += __rdtsc() - t0;
    return r;
}
static int condition_inner(Ctx* c, const Ace* a) {
#else
static int condition(Ctx* c, const Ace* a) {
#endif
    int r = 0, negate = a->flags2 & 1;
    const Param* p = a->p;
    if (a->t >= 0) return object_condition(c, a);
    switch (a->t * 256 - a->n) {
        case -1 * 256 + 1: r = 1; break;                                           /* always */
        case -1 * 256 + 2: r = 0; break;                                           /* never */
        case -1 * 256 + 3: { V left = pval(c, NULL, &p[0]); r = compare(left, p[1].cmp, pval(c, NULL, &p[1])); break; }
        case -1 * 256 + 7: return 1;                                               /* "only once": handled by the row */
        case -1 * 256 + 8: r = test_value(c, NULL, p[0].value < MAX_GLOBALS ? G.global[p[0].value] : 0, p[1].cmp, &p[1]); break;
        case -1 * 256 + 10: case -1 * 256 + 11: return 1;                          /* group markers */
        case -1 * 256 + 16: r = cur_loop && !strcmp(pstr(c, NULL, &p[0]), cur_loop); break;
        case -2 * 256 + 1: r = !sound_playing(p[0].value); break;                  /* a given sample is not playing */
        case -6 * 256 + 4: r = 0; break;                                           /* mouse: an object is clicked (there is no mouse) */
        case -2 * 256 + 5: r = 0; break;                                           /* "specific music finished" (unused MIDI) */
        case -3 * 256 + 1: r = G.tick == 0; break;                                 /* start of frame */
        case -3 * 256 + 2: r = 0; break;                                           /* end of frame: nothing is left to do when it comes */
        case -3 * 256 + 4: r = 0; break;                                           /* end of application */
        case -3 * 256 + 6: { int x = pint(c, NULL, &p[0]); r = mask_at(x, pint(c, NULL, &p[1])) == 2; break; }
        case -4 * 256 + 1: r = (int)(G.tick * (1000 / TICK_HZ)) > p[0].value; break;           /* timer greater than */
        case -4 * 256 + 2: r = (int)(G.tick * (1000 / TICK_HZ)) < p[0].value; break;
        case -4 * 256 + 3: { int t = (int)(G.tick * (1000 / TICK_HZ)); r = t >= p[0].value && t < p[0].value + 1000 / TICK_HZ; break; }   /* timer equals */
        case -4 * 256 + 4: {                                                                  /* every N ms */
            /* a countdown that runs only while the row gets this far (behind "key is down" it counts time held);
             * the remainder is kept, so that "every 50 ms" averages 50 on 20 ms ticks */
            Ace* w = (Ace*)a;
            int period = p[0].value > 0 ? p[0].value : 1;
            if (w->timer_serial != G.serial) { w->timer_serial = G.serial; w->timer_left = period; }
            w->timer_left -= 1000 / TICK_HZ;
            r = w->timer_left <= 0;
            if (r) { w->timer_left += period; if (w->timer_left < 0) w->timer_left = 0; }
            break;
        }
        case -6 * 256 + 1: r = key_pressed(p[0].value); break;
        case -6 * 256 + 2: r = key_down(p[0].value); break;
        case -6 * 256 + 8: r = 0; break;                                           /* mouse (developer cheat) */
        case -7 * 256 + 3: r = test_value(c, NULL, G.lives, p[0].cmp, &p[0]); break;
        default: unknown("condition", a->t, a->n); return 0;
    }
    return r ^ negate;
}

/* ------------------------------------------------------------------ actions */
static void run_row(int index);

static int groups_on(const Frame* f, int i) {
    int g = f->rows[i].parent_group;
    while (g >= 0) {
        if (!G.group_on[g]) return 0;
        g = f->rows[g].parent_group;
    }
    return 1;
}

#define GROUP_IDS 64
#define GROUP_PROGRAMS 512
static int16_t group_row[GROUP_PROGRAMS][GROUP_IDS], group_any[GROUP_IDS];     /* a group's start row, by program and number; -1 = none */
static void set_group(int program, int gid, int on) {
    const Frame* f = &A.frame[G.frame];
    int i, any = -1;
    if (gid >= 0 && gid < GROUP_IDS && program >= 0 && program < GROUP_PROGRAMS) {
        int row = group_row[program][gid];
        if (row < 0) row = group_any[gid];
        if (row >= 0) G.group_on[row] = (uint8_t)on;
        return;
    }
    for (i = 0; i < f->nrows; i++) {
        if (f->rows[i].group_id != gid) continue;
        if (f->rows[i].program == program) { G.group_on[i] = (uint8_t)on; return; }
        if (any < 0) any = i;
    }
    if (any >= 0) G.group_on[any] = (uint8_t)on;
}

static void start_loop(const char* name, int count) {
    const Frame* f = &A.frame[G.frame];
    const char* before = cur_loop;
    char key[64];
    int k, i;
    if (depth >= MAX_DEPTH - 1) return;
    snprintf(key, sizeof key, "%s", name);
    if (count > 1000) count = 1000;
    for (k = 0; k < count; k++) {
        for (i = 0; i < nloop_rows; i++) {
            int r = loop_rows[i];
            if (strcmp(f->rows[r].loop, key) || !groups_on(f, r)) continue;
            cur_loop = key;
            run_row(r);
        }
    }
    cur_loop = before;
}

static void clamp_counter(Inst* in) {
    if (in->value < in->minv) in->value = in->minv;
    if (in->value > in->maxv) in->value = in->maxv;
}

static void create_object(Ctx* c, const Param* p);

static void object_action(Ctx* c, Inst* in, const Ace* a, int index) {
    const Param* p = a->p;
    double x, y;
    int v;
    if (a->t == OT_COUNTER && a->n >= 48) {
        if (a->n == 48) in->value = pint(c, in, &p[0]);
        else if (a->n == 49) in->value += pint(c, in, &p[0]);
        else if (a->n == 50) in->value -= pint(c, in, &p[0]);
        else unknown("action", a->t, a->n);
        clamp_counter(in);
        return;
    }
    if (a->t == OT_STRING && a->n >= 48) {
        if (a->n == 55) in->text_shown = 1;                                       /* display the alterable string */
        else if (a->n == 52) {                                                    /* show a paragraph */
            v = p[0].value;
            if (v >= 0 && v < in->o->nparas) { snprintf(in->text, sizeof in->text, "%s", in->o->para[v]); in->text_shown = 1; }
        }
        else if (a->n == 56) snprintf(in->text, sizeof in->text, "%s", pstr(c, in, &p[0]));
        else unknown("action", a->t, a->n);
        return;
    }
    if (a->t == OT_ACTIVE && a->n >= 48) {
        if (a->n == 49) inst_bring(in, 1);
        else if (a->n == 50) inst_bring(in, 0);
        else if (a->n == 48) {                                                      /* paste into background */
            if (in->image >= 0) {
                if (G.npaste == G.paste_cap) { G.paste_cap = G.paste_cap ? G.paste_cap * 2 : 256; G.paste = realloc(G.paste, (size_t)G.paste_cap * sizeof(Paste)); }
                if (G.paste) { Paste* ps = &G.paste[G.npaste++]; ps->image = in->image; ps->x = ifloor(in->x); ps->y = ifloor(in->y); }
            }
        }
        else unknown("action", a->t, a->n);
        return;
    }
    if (in->o->ext == EXT_PARSER && a->n == 48) { snprintf(in->source, sizeof in->source, "%s", pstr(c, in, &p[0])); return; }
    switch (a->n) {
        case 1: if (resolve_pos(c, in, &p[0].pos, &x, &y)) inst_set_pos(in, x, y); break;
        case 2: inst_set_pos(in, pint(c, in, &p[0]), in->y); break;
        case 3: inst_set_pos(in, in->x, pint(c, in, &p[0])); break;
        case 4: in->moving = 0; in->speed = 0; break;
        case 5:                                                  /* start */
            in->moving = 1;
            if (!in->speed && in->o->mv.present)                 /* a path's speed belongs to the leg it is on */
                in->speed = in->o->mv.type == 5 && in->step < in->o->mv.nsteps ? in->o->mv.steps[in->step].speed : in->o->mv.speed;
            break;
        case 6: in->speed = pint(c, in, &p[0]); if (in->speed < 0) in->speed = 0; break;
        case 7: v = pint(c, in, &p[0]); if (in->speed > v) in->speed = v; break;
        case 14:
            if (resolve_pos(c, in, &p[0].pos, &x, &y) && (x != in->x || y != in->y)) {
                double ang = atan2(in->y - y, x - in->x);
                in->dir = (ifloor(ang * 16.0 / 3.14159265358979 + 0.5)) & 31;
                inst_refresh_image(in);
            }
            break;
        case 17: inst_force_anim(in, p[0].value); break;
        case 23: if (p[0].type == 29) inst_set_dir_mask(in, p[0].mask); else { in->dir = pint(c, in, &p[0]) & 31; inst_refresh_image(in); } break;
        case 24: inst_destroy(in); break;
        case 26: in->visible = 0; break;
        case 27: in->visible = 1; in->flash_ms = 0; break;
        case 28: if (!in->flash_ms) { in->flash_t = 0; in->flash_on = 0; } in->flash_ms = p[0].value; break;
        case 31: v = pint(c, in, &p[1]); if (p[0].value < NALT) in->alt[p[0].value] = v; break;
        case 32: v = pint(c, in, &p[1]); if (p[0].value < NALT) in->alt[p[0].value] += v; break;
        case 33: v = pint(c, in, &p[1]); if (p[0].value < NALT) in->alt[p[0].value] -= v; break;
        case 34: v = pint(c, in, &p[1]); if (p[0].value < NALT) in->alt[p[0].value] = v + index; break;
        case 35: in->flags |= 1u << (pint(c, in, &p[0]) & 31); break;
        case 36: in->flags &= ~(1u << (pint(c, in, &p[0]) & 31)); break;
        case 37: in->flags ^= 1u << (pint(c, in, &p[0]) & 31); break;
        case 38: in->ink = p[0].ink & 0xfff; in->semi = in->ink == 1 ? (p[0].inkarg > 128 ? 128 : p[0].inkarg) : 0; break;
        case 39: v = pint(c, in, &p[0]); in->semi = v < 0 ? 0 : v > 128 ? 128 : v; in->ink = 1; break;
        case 40: inst_force_frame(in, pint(c, in, &p[0])); break;
        case 41: inst_restore_frame(in); break;
        case 9: inst_bounce(in); break;
        case 18: in->dir = pint(c, in, &p[0]) & 31; inst_refresh_image(in); break;    /* force a direction */
        case 30: {                                                                  /* shoot an object at a position */
            double tx, ty;
            Inst* shot;
            create_object(c, &p[0]);
            shot = ref_inst(c, NULL, p[0].obj, OT_ACTIVE);
            if (shot && a->np > 1 && resolve_pos(c, in, &p[1].pos, &tx, &ty)) inst_shoot(shot, tx, ty, p[0].value);
            break;
        }
        case 15: in->anim_stopped = 1; break;                                       /* stop the animation */
        case 16: in->anim_stopped = 0; break;                                       /* start it again */
        case 29: create_object(c, &p[0]); break;                                   /* shoot: make an object at a position round this one */
        default: unknown("action", a->t, a->n); break;
    }
}

/* "Create X at (offset from Y)" makes one X for every Y the row has selected (checked on the Thorney enemies,
 * which each get their own three spikes). What the rest of the row calls X is then the newly made ones. */
static void create_object(Ctx* c, const Param* p) {
    static Inst* parents[MAX_DEPTH][MAX_INST];
    Inst** par = parents[depth];
    int obj = p->obj, n = 0, i, k, made = 0;
    InstList* s;
    if (obj >= MAX_OBJECTS || !A.obj[obj].used) return;
    if (p->pos.parent != 0xFFFF) {
        const uint16_t* ids;
        int nm = members(p->pos.parent, p->pos.ptype, &ids);
        for (k = 0; k < nm; k++) {
            InstList* l = selection(c, ids[k]);
            for (i = 0; i < l->n && n < MAX_INST; i++) par[n++] = l->v[i];
        }
        if (!n) return;
    } else par[n++] = NULL;
    for (k = 0; k < n; k++) {
        double x, y;
        Inst* in;
        if (!resolve_pos(c, par[k], &p->pos, &x, &y)) continue;
        in = inst_create(obj, ifloor(x), ifloor(y));
        if (!in) break;
        if (par[k] && (p->pos.pflags & 1)) in->dir = par[k]->dir;
        else if (!(p->pos.pflags & 8) && p->pos.dir) inst_set_dir_mask(in, (uint32_t)p->pos.dir);
        inst_refresh_image(in);
        if (!made++) { c->stamp[obj] = c->gen; c->sel[obj].n = 0; }
        s = &c->sel[obj];
        push_inst(s, in);
    }
}

static void action(Ctx* c, const Ace* a, int program) {
    const Param* p = a->p;
    if (a->t >= 0) {
        const uint16_t* ids;
        int nm, m, i, index = 0;
        static Inst* targets[MAX_DEPTH][MAX_INST];
        Inst** t = targets[depth];
        int nt = 0;
        const Object* first;
        nm = members(a->obj, a->t, &ids);
        if (!nm) return;
        first = &A.obj[ids[0]];
        if (a->t >= OT_EXT && a->n != 24) {                         /* 24: destroy, the same as for any object */
            switch (first->ext) {
                case EXT_DMC:                       /* the holes' tune is a file the installer never shipped */
                    if (a->n == 49) music_play_file(pstr(c, NULL, &p[0]));
                    else if (a->n != 50 && a->n != 56) unknown("music action", a->t, a->n);
                    return;
                /* The mixer's volume calls are left out: in a recording of the original neither its effects nor its
                 * music get any quieter on the holes, where the game asks for 20 of one of them. */
                case EXT_MIXER: case EXT_STORE: case EXT_INI: case EXT_PLUGIN: case EXT_BUTTON: case EXT_EDIT:
                    return;     /* save data nothing reads, and the online score form (the port keeps its own table) */
                default: break;                     /* the String Parser is handled object by object */
            }
        }
        for (m = 0; m < nm; m++) {
            InstList* s;
            if (!G.by_obj[ids[m]].n && c->stamp[ids[m]] != c->gen) continue;      /* none of this kind exist */
            s = selection(c, ids[m]);
            for (i = 0; i < s->n && nt < MAX_INST; i++) t[nt++] = s->v[i];
        }
        if (a->t == OT_ACTIVE && (a->n == 49 || a->n == 50) && nt > 1) { inst_bring_all(t, nt, a->n == 49); return; }
        /* (the list runs oldest first, so the newest of it is pair 0) */
        for (i = 0; i < nt; i++) { c->pair = nt - 1 - i; object_action(c, t[i], a, index++); }
        c->pair = 0;
        return;
    }
    switch (a->t * 256 - a->n) {
        case -1 * 256 - 0: break;                                                    /* skip */
        case -1 * 256 - 3: case -1 * 256 - 4: {
            int g = p[0].value, v = pint(c, NULL, &p[1]);
            if (g < MAX_GLOBALS) G.global[g] = a->n == 3 ? v : G.global[g] - v;      /* set, subtract */
            break;
        }
        case -1 * 256 - 6: set_group(program, p[0].gid, 1); break;
        case -1 * 256 - 7: set_group(program, p[0].gid, 0); break;
        case -1 * 256 - 14: {
            char name[64];
            snprintf(name, sizeof name, "%s", pstr(c, NULL, &p[0]));
            depth++;
            start_loop(name, pint(c, NULL, &p[1]));
            depth--;
            break;
        }
        case -2 * 256 - 0: sound_play(p[0].value); break;
        case -2 * 256 - 1: sound_stop_all(); break;                                  /* stop all samples */
        case -2 * 256 - 3: music_stop(); break;
        case -2 * 256 - 2: music_play(p[0].value, 1); break;
        case -2 * 256 - 5: music_play(p[0].value, a->np > 1 ? pint(c, NULL, &p[1]) : 1); break;
        case -7 * 256 - 0: break;                                                    /* the player's score: nothing reads it */
        case -3 * 256 - 0:                                                           /* the next screen */
            if (G.frame + 1 < A.nframes) G.next_frame = G.frame + 1;
            break;
        case -3 * 256 - 2:
            if (p[0].type == 26) { if (p[0].value < A.nitems) G.next_frame = A.item_frame[p[0].value]; }
            else G.next_frame = pint(c, NULL, &p[0]) - 1;
            /* a screen number past the end goes to the last one: "out of strokes" jumps to screen 14 of 13, and the
             * results screen has the words for it */
            if (G.next_frame >= A.nframes) G.next_frame = A.nframes - 1;
            if (G.next_frame < 0) G.next_frame = 0;
            break;
        case -3 * 256 - 4: G.quit = 1; break;
        case -3 * 256 - 5: G.restart_app = 1; break;
        case -3 * 256 - 6: G.next_frame = G.frame; break;                            /* restart the frame */
        case -3 * 256 - 7: { double x, y; if (resolve_pos(c, NULL, &p[0].pos, &x, &y)) { view_center_x((int)x); view_center_y((int)y); } break; }
        case -3 * 256 - 8: view_center_x(pint(c, NULL, &p[0])); break;
        case -3 * 256 - 9: view_center_y(pint(c, NULL, &p[0])); break;
        case -5 * 256 - 0: create_object(c, &p[0]); break;
        case -6 * 256 - 0: case -6 * 256 - 1: break;                                 /* mouse pointer */
        case -7 * 256 - 1: {
            int nl = pint(c, NULL, &p[0]);
            G.lives = nl < 0 ? 0 : nl;
            break;
        }
        default: unknown("action", a->t, a->n); break;
    }
}

#if defined(MINIGOLF_TEST) && defined(__x86_64__)
/* test hook MINIGOLF_ROWPROF=1: where the event rows spend their time (processor cycles, rows inside loops counted apart),
 * reported when the program ends */
static struct { unsigned long long calls, self; } rowprof[8192];
static unsigned long long rowprof_child;
static void run_row_inner(int index);
static void rowprof_report(void) {
    const Frame* f = &A.frame[G.frame];
    unsigned long long total = 0;
    int i, k, best[40];
    for (i = 0; i < f->nrows && i < 8192; i++) total += rowprof[i].self;
    fprintf(stderr, "rowprof: frame %d \"%s\": %llu ticks, %.0f thousand cycles a tick in rows\n", G.frame, f->name, (unsigned long long)G.tick, (double)total / (G.tick ? G.tick : 1) / 1e3);
    for (k = 0; k < 40; k++) {
        int m = -1;
        for (i = 0; i < f->nrows && i < 8192; i++) { int j, seen = 0; for (j = 0; j < k; j++) if (best[j] == i) seen = 1; if (!seen && (m < 0 || rowprof[i].self > rowprof[m].self)) m = i; }
        best[k] = m;
        if (m < 0 || !rowprof[m].self) break;
        fprintf(stderr, "rowprof: %2d. line %4d  %5.1f%%  %8llu calls  %7.0f cycles a call  (%d conditions, %d actions)\n", k + 1, f->rows[m].line, 100.0 * rowprof[m].self / total, rowprof[m].calls,
                (double)rowprof[m].self / (rowprof[m].calls ? rowprof[m].calls : 1), f->rows[m].ncond, f->rows[m].nact);
    }
}
static void run_row(int index) {
    unsigned long long t0, t, saved;
    if (rowprof_on < 0) { rowprof_on = getenv("MINIGOLF_ROWPROF") != NULL; if (rowprof_on) atexit(rowprof_report); }
    if (!rowprof_on || index >= 8192) { run_row_inner(index); return; }
    t0 = __rdtsc(); saved = rowprof_child; rowprof_child = 0;
    run_row_inner(index);
    t = __rdtsc() - t0;
    rowprof[index].calls++; rowprof[index].self += t - rowprof_child;
    rowprof_child = saved + t;
}
#else
#define run_row_inner run_row
#endif

static void run_row_inner(int index) {
    const Frame* f = &A.frame[G.frame];
    const Row* r = &f->rows[index];
    Ctx* c;
    int i;
    if (!ctxs[depth]) {
        ctxs[depth] = calloc(1, sizeof(Ctx));
        if (!ctxs[depth]) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
    }
    c = ctxs[depth];
    c->gen++;
#ifdef MINIGOLF_TEST
    {   /* test hook MINIGOLF_ROW="program:line,from,to": how far that event gets on those ticks */
        static const char* want; static int asked;
        int wp, wl, from, to;
        if (!asked) { want = getenv("MINIGOLF_ROW"); asked = 1; }
        if (want && sscanf(want, "%d:%d,%d,%d", &wp, &wl, &from, &to) == 4 && r->program == wp && r->line == wl && (int)G.tick + 1 >= from && (int)G.tick + 1 <= to) {
            for (i = 0; i < r->ncond; i++) if (!condition(c, &r->cond[i])) break;
            fprintf(stderr, "row %d:%d tick %u: %s at condition %d (family %d number %d)\n", wp, wl, G.tick + 1,
                    i == r->ncond ? "all true" : "FAILS", i, i < r->ncond ? r->cond[i].t : 0, i < r->ncond ? r->cond[i].n : 0);
            if (i < r->ncond && r->cond[i].n == -4) {
                const uint16_t* ids; int nm = members(r->cond[i].p[0].obj, r->cond[i].p[0].otype, &ids), m, k, j;
                const InstList* s = &G.by_obj[r->cond[i].obj & 0x7fff];
                for (j = 0; j < s->n; j++) fprintf(stderr, "   subject %s at %.2f,%.2f box x %d..%d y %d..%d anim %d fine %d\n", s->v[j]->o->name, s->v[j]->x, s->v[j]->y, s->v[j]->bx0, s->v[j]->bx1 - 1, s->v[j]->by0, s->v[j]->by1 - 1, s->v[j]->cur_anim, !(s->v[j]->o->flags & 4));
                for (m = 0; m < nm; m++) for (k = 0; k < G.by_obj[ids[m]].n; k++) { const Inst* q = G.by_obj[ids[m]].v[k]; if (s->n && abs((int)(q->x - s->v[0]->x)) < 90 && abs((int)(q->y - s->v[0]->y)) < 90) fprintf(stderr, "   other %d %s at %.2f,%.2f box x %d..%d y %d..%d fine %d\n", ids[m], q->o->name, q->x, q->y, q->bx0, q->bx1 - 1, q->by0, q->by1 - 1, !(q->o->flags & 4)); }
            }
            c->gen++;
        }
    }
#endif
    for (i = 0; i < r->ncond; i++) if (!condition(c, &r->cond[i])) return;
    if (r->notalways && index < 8192) {              /* "only one action when event loops" */
        int was = last_true[index];
        last_true[index] = (int)G.tick;
        if (was >= (int)G.tick - 1) return;
    }
    for (i = 0; i < r->nact; i++) action(c, &r->act[i], r->program);
}

void events_frame_start(void) {
    const Frame* f = &A.frame[G.frame];
    int i;
    nloop_rows = 0;
    free(loop_rows);
    loop_rows = malloc((size_t)(f->nrows ? f->nrows : 1) * sizeof(int));
    memset(G.group_on, 0, sizeof G.group_on);
    for (i = 0; i < 8192; i++) last_true[i] = -10;
    {   /* which kinds of object can exist here; the lists of a group (qualifier) are rebuilt from that */
        int r, a, q;
        memset(possible, 0, sizeof possible);
        for (r = 0; r < f->nplaced; r++) if (!f->placed[r].link && f->placed[r].obj < MAX_OBJECTS) possible[f->placed[r].obj] = 1;
        for (r = 0; r < f->nrows; r++)
            for (a = 0; a < f->rows[r].nact; a++)
                for (q = 0; q < f->rows[r].act[a].np; q++)
                    if (f->rows[r].act[a].p[q].type == 9 && f->rows[r].act[a].p[q].obj >= 0 && f->rows[r].act[a].p[q].obj < MAX_OBJECTS) possible[f->rows[r].act[a].p[q].obj] = 1;
        for (r = 0; r < nquals; r++) free(quals[r].v);
        nquals = 0;
        for (r = 0; r < QUAL_WORDS * QUAL_TYPES; r++) qual_slot[r] = -1;
        memset(group_row, 0xff, sizeof group_row); memset(group_any, 0xff, sizeof group_any);
        for (r = 0; r < f->nrows && r < 8192; r++) {
            int gid = f->rows[r].group_id, pg = f->rows[r].program;
            if (gid < 0 || gid >= GROUP_IDS) continue;
            if (pg >= 0 && pg < GROUP_PROGRAMS && group_row[pg][gid] < 0) group_row[pg][gid] = (int16_t)r;
            if (group_any[gid] < 0) group_any[gid] = (int16_t)r;
        }
    }
    for (i = 0; i < f->nrows && i < 8192; i++) {
        if (f->rows[i].group_id >= 0) G.group_on[i] = !f->rows[i].group_inactive;
        if (f->rows[i].loop) loop_rows[nloop_rows++] = i;
    }
    depth = 0; cur_loop = NULL;
}

void events_run(void) {
    const Frame* f = &A.frame[G.frame];
    int i;
    if (G.tick == 0)                                     /* the "start of frame" rows come first */
        for (i = 0; i < f->nrows && i < 8192; i++)
            if (f->rows[i].start && !f->rows[i].loop && groups_on(f, i)) run_row(i);
    i = 0;
    while (i < f->nrows && i < 8192) {
        const Row* r = &f->rows[i];
        if (r->group_id >= 0 && !G.group_on[i]) { i = r->group_end >= i ? r->group_end + 1 : i + 1; continue; }
        if (!r->loop && !r->start) run_row(i);
        i++;
        if (G.quit || G.restart_app) break;
    }
}
