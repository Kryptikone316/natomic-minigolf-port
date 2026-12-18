/* Object instances: creation, animation, movement, collisions, scrolling.
 * Lines marked "FUSION:" are runtime behaviour that the file does not describe; they follow how Multimedia Fusion
 * is understood to behave and are to be checked against the original. */
#include "game.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Game G;

int rnd(int n) { return n > 0 ? rand() % n : 0; }

static void list_add(InstList* l, Inst* in) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 8;
        l->v = realloc(l->v, (size_t)l->cap * sizeof(Inst*));
        if (!l->v) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
    }
    l->v[l->n++] = in;
}

/* ------------------------------------------------------------------ animation */
static const Anim* find_anim(const Object* o, int n) {
    int i;
    if (!o->anims) return NULL;
    if (n >= 0 && n < o->nanims && o->anims[n]) return o->anims[n];
    if (o->nanims && o->anims[0]) return o->anims[0];            /* "stopped" */
    for (i = 0; i < o->nanims; i++) if (o->anims[i]) return o->anims[i];
    return NULL;
}

static const AnimDir* find_dir(const Anim* a, int dir) {
    int k;
    if (!a) return NULL;
    for (k = 0; k <= 16; k++) {                                   /* the nearest direction that has pictures */
        if (a->dir[(dir + k) & 31]) return a->dir[(dir + k) & 31];
        if (a->dir[(dir - k) & 31]) return a->dir[(dir - k) & 31];
    }
    return NULL;
}

static int wanted_anim(const Inst* in) {
    if (in->forced_anim >= 0) return in->forced_anim;
    return (in->moving && in->speed > 0) ? 1 : 0;                  /* walking : stopped */
}

static const AnimDir* cur_dir(const Inst* in) { return find_dir(find_anim(in->o, in->cur_anim), in->dir); }

void inst_update_box(Inst* in) {
    const Image* im = in->image >= 0 ? &A.img[in->image] : NULL;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (im && im->w) {
        x0 = ifloor(in->x) - im->hx; y0 = ifloor(in->y) - im->hy;
        x1 = x0 + im->w; y1 = y0 + im->h;
    }
    if (x0 != in->bx0 || y0 != in->by0 || x1 != in->bx1 || y1 != in->by1) {
        in->bx0 = x0; in->by0 = y0; in->bx1 = x1; in->by1 = y1;
        G.box_changes[in->o->id]++;
    }
}

void inst_refresh_image(Inst* in) {
    const AnimDir* d = cur_dir(in);
    int f;
    if (!d) { in->image = -1; inst_update_box(in); return; }
    f = in->forced_frame >= 0 ? in->forced_frame : in->frame;
    if (f >= d->nframes) f = d->nframes - 1;
    if (f < 0) f = 0;
    f = d->frames[f] < MAX_IMAGES ? d->frames[f] : -1;
    if (f != in->image) { in->image = f; inst_update_box(in); }
}

static void anim_restart(Inst* in) {
    in->frame = 0; in->loops_done = 0; in->finished = 0;           /* not in->counter: see anim_step */
}

static void anim_select(Inst* in) {
    int want = wanted_anim(in);
    if (want != in->cur_anim) { in->cur_anim = want; anim_restart(in); }
}

void inst_force_anim(Inst* in, int anim) {
    in->forced_anim = anim;
    in->released = 0;
    anim_select(in);                          /* FUSION: forcing the animation already running does not restart it */
    inst_refresh_image(in);
}

void inst_force_frame(Inst* in, int frame) {
    const AnimDir* d = cur_dir(in);
    if (frame < 0) frame = 0;
    in->forced_frame = frame;
    /* FUSION: forcing a picture also moves the animation there, so after "restore" it carries on from that picture.
     * The game relies on it: forcing picture 0 and restoring at once rewinds the death animation so it keeps going
     * until the countdown restarts the game. */
    if (d && d->nframes > 0) in->frame = frame < d->nframes ? frame : d->nframes - 1;
    inst_refresh_image(in);
}
void inst_restore_frame(Inst* in) { in->forced_frame = -1; inst_refresh_image(in); }

void inst_set_dir_mask(Inst* in, uint32_t mask) {
    int bits[32], n = 0, i;
    for (i = 0; i < 32; i++) if (mask & (1u << i)) bits[n++] = i;
    if (n) { in->dir = bits[rnd(n)]; inst_refresh_image(in); }
}

int inst_anim_playing(const Inst* in, int anim) { return in->cur_anim == anim && !in->finished; }

/* An object whose one animation sits in the "disappearing" slot is a one-off effect: it goes when that has played.
 * FUSION: to be checked against the original. */
static int only_disappears(const Object* o) {
    int i;
    if (!o->anims || o->nanims <= 4 || !o->anims[4]) return 0;
    for (i = 0; i < o->nanims; i++) if (i != 4 && o->anims[i]) return 0;
    return 1;
}

static void anim_step(Inst* in) {
    const AnimDir* d;
    int speed;
    if (in->released) {
        /* Measured against the original (the Thorney enemy after its attack): the tick that changes back to the
         * normal animation does not count time, and the counter is still past 100, so the next one moves on. */
        in->released = 0;
        anim_select(in);
        inst_refresh_image(in);
        return;
    }
    anim_select(in);
    d = cur_dir(in);
    if (!d || in->finished) { inst_refresh_image(in); return; }
    speed = d->min;
    if (d->max > d->min) {
        /* Measured against the original: the ball ("bouncing ball" movement, type 4) has no speed range, so its
         * animations run half way between the two settings however fast it goes: sinking takes 0.8 s. Things that
         * never move run at the minimum (the water). */
        if (in->o->mv.type == 4) speed = d->min + (d->max - d->min) / 2;
        else if (in->speed > 0) speed = d->min + (d->max - d->min) * (in->speed > 100 ? 100 : in->speed) / 100;
    }
    in->counter += speed;
    /* Measured against the original: the counter runs on from one animation to the next, and a picture changes
     * when it goes past 100 (not on reaching it). */
    while (in->counter > 100) {
        if (in->frame + 1 >= d->nframes) {                          /* the last picture's time is up */
            in->loops_done++;
            if (d->repeat <= 0 || in->loops_done < d->repeat) {     /* repeat 0 = for ever */
                in->counter -= 100;
                in->frame = d->back < d->nframes ? d->back : 0;
                continue;
            }
            in->fin_anim = in->cur_anim; in->fin_tick = (int)G.tick;
            if (in->destroying || only_disappears(in->o)) { in->dead = 1; return; }
            if (in->forced_anim >= 0) {
                /* FUSION: a forced animation with a fixed repeat count is released when it ends */
                int ended = in->cur_anim;
                in->forced_anim = -1;
                in->finished = 1;
                if (wanted_anim(in) != ended) in->released = 1;
            } else if (in->cur_anim == 3) {                         /* "appearing" is over */
                in->counter -= 100;
                anim_select(in);
            } else { in->finished = 1; in->counter -= 100; }
            break;
        }
        in->counter -= 100;
        in->frame++;
    }
    inst_refresh_image(in);
}

/* ------------------------------------------------------------------ movement */
static void path_begin_step(Inst* in) {
    const Movement* mv = &in->o->mv;
    in->step_x = in->x; in->step_y = in->y; in->step_done = 0;
    if (in->step < mv->nsteps) {
        in->speed = mv->steps[in->step].speed;
        in->dir = mv->steps[in->step].dir & 31;
        in->step_wait = mv->steps[in->step].pause * TICK_HZ / 50;
    }
}

static void move_step(Inst* in) {
    const Movement* mv = &in->o->mv;
    in->prev_x = in->x; in->prev_y = in->y;
    if (in->bullet) {
        double a = in->dir * 3.14159265358979 / 16.0, v = in->speed / 8.0;
        in->x += v * cos(a);
        in->y -= v * sin(a);
        {   /* a shot that has left the level is gone */
            const Frame* f = &A.frame[G.frame];
            if (in->x < -64 || in->y < -64 || in->x > f->w + 64 || in->y > f->h + 64) in->dead = 1;
        }
        return;
    }
    if (!mv->present || !in->moving) return;
    if (mv->type == 4) {                                            /* ball: speed/8 pixels per tick */
        double a = in->dir * 3.14159265358979 / 16.0, v = in->speed / 8.0;
        in->x += v * cos(a);
        in->y -= v * sin(a);
    } else if (mv->type == 5 && mv->nsteps) {                       /* path */
        const PathStep* s;
        double left;
        if (in->step_wait > 0) { in->step_wait--; return; }
        if (in->step >= mv->nsteps) return;
        s = &mv->steps[in->step];
        left = s->length - in->step_done;
        in->step_done += s->speed / 8.0 < left ? s->speed / 8.0 : left;
        if (s->length > 0) {
            in->x = in->step_x + s->dx * in->step_done / s->length;
            in->y = in->step_y + s->dy * in->step_done / s->length;
        }
        if (in->step_done >= s->length) {
            in->x = in->step_x + s->dx; in->y = in->step_y + s->dy;
            in->node_tick = G.tick + 1;
            if (++in->step >= mv->nsteps) {
                if (mv->loop) in->step = 0;
                else { in->moving = 0; in->speed = 0; return; }
            }
            path_begin_step(in);
        }
    }
}

void inst_set_pos(Inst* in, double x, double y) {
    in->step_x += x - in->x; in->step_y += y - in->y;               /* a path moves along with its object */
    in->x = x; in->y = y;
    inst_update_box(in);
}

void inst_shoot(Inst* in, double tx, double ty, int speed) {
    double ang = atan2(in->y - ty, tx - in->x);
    in->dir = ifloor(ang * 16.0 / 3.14159265358979 + 0.5) & 31;
    in->speed = speed; in->moving = 1; in->bullet = 1;
    inst_refresh_image(in);
}

/* Is the object, at x,y instead of where it is, on something solid? */
static int solid_at(Inst* in, double x, double y) {
    double ox = in->x, oy = in->y;
    int r;
    in->x = x; in->y = y; inst_update_box(in);
    r = inst_overlap_backdrop(in);
    in->x = ox; in->y = oy; inst_update_box(in);
    return r;
}

/* The ball movement's "bounce": back to the last free place on the way, then the direction mirrored off whatever
 * side was hit (the walls are square blocks). Against the window's edge (the title's stars) the edge is the wall.
 * Matches a recording of the original within a few pixels over five walls. */
void inst_bounce(Inst* in) {
    int horiz = 0, vert = 0;
    if (inst_overlap_backdrop(in)) {
        double fx = in->prev_x, fy = in->prev_y, dx = in->x - fx, dy = in->y - fy;
        if (!solid_at(in, fx, fy)) {
            double lo = 0, hi = 1;
            int k;
            for (k = 0; k < 8; k++) {
                double mid = (lo + hi) / 2;
                if (solid_at(in, fx + dx * mid, fy + dy * mid)) hi = mid; else lo = mid;
            }
            {
                double ax = fx + dx * lo, ay = fy + dy * lo, bx = fx + dx * hi, by = fy + dy * hi;
                horiz = solid_at(in, bx, ay);
                vert = solid_at(in, ax, by);
                in->x = ax; in->y = ay;
            }
        } else { in->x = fx; in->y = fy; }
    } else {
        int x, y, w, h;
        if (!inst_box(in, &x, &y, &w, &h)) return;
        x -= G.view_x; y -= G.view_y;
        horiz = x <= 16 || x + w >= A.win_w - 16;
        vert = y <= 16 || y + h >= A.win_h - 16;
    }
    if (horiz && !vert) in->dir = (16 - in->dir) & 31;
    else if (vert && !horiz) in->dir = (32 - in->dir) & 31;
    else in->dir = (in->dir + 16) & 31;
    inst_update_box(in);
    /* In a corner the second wall can be one step further on. The game's rule bounces only once for an unbroken touch,
     * so it would be missed and the ball would leave the course: turn away from that wall too, now. */
    if (in->speed > 0) {
        double a = in->dir * 3.14159265358979 / 16.0, v = in->speed / 8.0;
        double nx = in->x + v * cos(a), ny = in->y - v * sin(a);
        if (solid_at(in, nx, ny)) {
            int side = solid_at(in, nx, in->y), top = solid_at(in, in->x, ny);
            if (side && !top) in->dir = (16 - in->dir) & 31;
            else if (top && !side) in->dir = (32 - in->dir) & 31;
            else in->dir = (in->dir + 16) & 31;
            inst_update_box(in);
        }
    }
    inst_refresh_image(in);
}

/* ------------------------------------------------------------------ creation */
static void draw_add(Inst* in) { if (G.ndraw < MAX_INST) G.draw[G.ndraw++] = in; }

/* counters flagged "global" keep their value from one frame to the next */
static int g_gset[MAX_OBJECTS], g_gval[MAX_OBJECTS];
void globals_reset(void) { memset(g_gset, 0, sizeof g_gset); }
int counter_value(const char* name) {
    int i;
    for (i = 0; i < G.ndraw; i++)
        if (G.draw[i]->o->type == OT_COUNTER && !strcmp(G.draw[i]->o->name, name)) return G.draw[i]->value;
    for (i = 0; i < MAX_OBJECTS; i++)
        if (A.obj[i].used && A.obj[i].global && !strcmp(A.obj[i].name, name)) return g_gset[i] ? g_gval[i] : A.obj[i].initial;
    return 0;
}

Inst* inst_create(int obj, double x, double y) {
    Object* o = &A.obj[obj];
    Inst* in;
    int i;
    if (!o->used || G.ndraw >= MAX_INST) return NULL;
    in = calloc(1, sizeof(Inst));
    if (!in) return NULL;
    in->o = o; in->uid = (int)++G.uid; in->placed = -1; in->x = x; in->y = y;
    in->visible = o->type < OT_ACTIVE ? 1 : (o->type == OT_ACTIVE || o->type == OT_STRING || o->type == OT_COUNTER) ? (o->flags & 8) != 0 : 1;
    in->prev_x = x; in->prev_y = y;
    in->forced_anim = -1; in->forced_frame = -1; in->image = -1; in->fin_tick = -1; in->drawn_image = -1;
    in->semi = 0; in->ink = o->ink;
    if (o->ink == 1) in->semi = o->inkamount > 128 ? 128 : o->inkamount;
    if (o->mv.present) {
        in->moving = o->mv.moving;
        in->speed = o->mv.moving ? o->mv.speed : 0;      /* not moving at start: it reads as stopped */
        for (i = 0; i < 32; i++) if (o->mv.dirs & (1u << i)) break;
        if (o->mv.dirs == 0xffffffffu) in->dir = rnd(32); else if (i < 32) in->dir = i;
    }
    if (o->type == OT_COUNTER) {
        in->value = o->global && g_gset[obj] ? g_gval[obj] : o->initial;
        in->minv = o->minimum; in->maxv = o->maximum;
    }
    if (o->type == OT_STRING && o->text) { snprintf(in->text, sizeof in->text, "%s", o->text); in->text_shown = (o->flags & 8) != 0; }
    in->cur_anim = -1;
    if (o->anims) {
        if (o->nanims > 3 && o->anims[3]) in->forced_anim = -1, in->cur_anim = 3;   /* appearing */
        if (in->cur_anim < 0) anim_select(in);
        else anim_restart(in);
        /* Measured against the original: an object whose first animation has several pictures is already one step
         * into it when it is made (enemies and the save point bell change a tick earlier than they otherwise
         * would). Objects starting on a single picture (the runner) are not. */
        { const AnimDir* d = cur_dir(in); if (d && d->nframes > 1) in->counter = d->min; }
        inst_refresh_image(in);
    }
    if (o->mv.present && o->mv.type == 5) { in->step = 0; path_begin_step(in); }
    inst_update_box(in);
    list_add(&G.by_obj[obj], in);
    G.box_changes[obj]++;
    draw_add(in);
    return in;
}

void inst_destroy(Inst* in) {
    if (in->dead || in->destroying) return;
    if (in->o->anims && in->o->nanims > 4 && in->o->anims[4]) {      /* plays "disappearing" first */
        in->destroying = 1;
        in->forced_anim = 4; anim_select(in); inst_refresh_image(in);
    } else in->dead = 1;
}

void inst_bring(Inst* in, int to_front) {
    int i;
    for (i = 0; i < G.ndraw && G.draw[i] != in; i++) {}
    if (i == G.ndraw) return;
    if (to_front) {
        memmove(G.draw + i, G.draw + i + 1, (size_t)(G.ndraw - 1 - i) * sizeof *G.draw);
        G.draw[G.ndraw - 1] = in;
    } else {
        memmove(G.draw + 1, G.draw, (size_t)i * sizeof *G.draw);
        G.draw[0] = in;
    }
}

void inst_bring_all(Inst** v, int n, int to_front) {
    static Inst* rest[MAX_INST];
    int i, j, nrest = 0;
    for (i = 0; i < n; i++) v[i]->picked = 1;
    for (i = 0; i < G.ndraw; i++) if (!G.draw[i]->picked) rest[nrest++] = G.draw[i];
    for (i = 0; i < n; i++) v[i]->picked = 0;
    if (nrest + n == G.ndraw) {
        if (to_front) {                                    /* ... others, v[0], v[1], ..., v[n - 1] */
            memcpy(G.draw, rest, (size_t)nrest * sizeof *rest);
            memcpy(G.draw + nrest, v, (size_t)n * sizeof *v);
        } else {                                           /* v[n - 1], ..., v[1], v[0], others ... */
            for (j = 0; j < n; j++) G.draw[j] = v[n - 1 - j];
            memcpy(G.draw + n, rest, (size_t)nrest * sizeof *rest);
        }
    } else for (i = 0; i < n; i++) inst_bring(v[i], to_front);      /* not expected: do it the plain way */
}

void frame_sweep(void) {
    int i, j, k, any = 0;
    for (i = 0; i < G.ndraw; i++) if (G.draw[i]->dead) { any = 1; break; }
    if (!any) return;
    for (k = 0; k < MAX_OBJECTS; k++) {
        InstList* l = &G.by_obj[k];
        for (i = j = 0; i < l->n; i++) if (!l->v[i]->dead) l->v[j++] = l->v[i];
        if (j != l->n) G.box_changes[k]++;
        l->n = j;
    }
    for (i = j = 0; i < G.ndraw; i++) {
        if (G.draw[i]->dead) free(G.draw[i]);
        else G.draw[j++] = G.draw[i];
    }
    G.ndraw = j;
}

void frame_snapshot(void) {
    int i;
    for (i = 0; i < G.ndraw; i++) {
        Inst* in = G.draw[i];
        int x = ifloor(in->x), y = ifloor(in->y);
        int picture = in->bx1 > in->bx0 ? in->image : -1;       /* the live rectangle is, now, the drawn one */
        if (!in->shown || x != in->shown_x || y != in->shown_y || in->image != in->shown_image || picture != in->drawn_image ||
            in->bx0 != in->drawn_x0 || in->by0 != in->drawn_y0) {
            in->shown = 1;
            in->shown_x = x; in->shown_y = y;
            in->shown_image = in->image;
            in->drawn_image = picture;
            in->drawn_x0 = in->bx0; in->drawn_y0 = in->by0; in->drawn_x1 = in->bx1; in->drawn_y1 = in->by1;
            G.box_changes[in->o->id]++;         /* overlap tests see other objects where they are drawn */
        }
    }
}

void frame_update(void) {
    int i, n = G.ndraw;
    for (i = 0; i < n; i++) {
        Inst* in = G.draw[i];
        if (in->dead) continue;
        if (in->moving) { move_step(in); inst_update_box(in); }
        if (in->o->anims && !in->anim_stopped) anim_step(in);
        if (in->flash_ms > 0) {
            in->flash_t += 1000 / TICK_HZ;
            if (in->flash_t >= in->flash_ms) { in->flash_t = 0; in->flash_on = !in->flash_on; }
        }
    }
}

/* ------------------------------------------------------------------ collisions */
int inst_box(const Inst* in, int* x, int* y, int* w, int* h) {
    if (in->bx1 <= in->bx0) return 0;
    *x = in->bx0; *y = in->by0; *w = in->bx1 - in->bx0; *h = in->by1 - in->by0;
    return 1;
}

static int is_fine(const Inst* in) { return !(in->o->flags & 4); }   /* flag 4 = box collisions only */

int inst_overlap_at(const Inst* a, const Inst* b, int bx, int by, int bx1, int by1, int bimage) {
    int ax = a->bx0, ay = a->by0, aw = a->bx1 - a->bx0, bw = bx1 - bx, x0, y0, x1, y1, x, y;
    const Image *ia, *ib;
    int fa, fb;
    if (a == b || a->destroying || b->destroying) return 0;
    x0 = a->bx0 > bx ? a->bx0 : bx; y0 = a->by0 > by ? a->by0 : by;
    x1 = a->bx1 < bx1 ? a->bx1 : bx1; y1 = a->by1 < by1 ? a->by1 : by1;
    if (x0 >= x1 || y0 >= y1) return 0;
    fa = is_fine(a); fb = is_fine(b);
    /* pixels are compared only when BOTH objects collide "finely"; if either uses boxes, the rectangles decide */
    if (!fa || !fb) return 1;
    ia = &A.img[a->image]; ib = &A.img[bimage];
    for (y = y0; y < y1; y++) {
        const uint8_t* ra = ia->mask + (size_t)(y - ay) * aw;
        const uint8_t* rb = ib->mask + (size_t)(y - by) * bw;
        for (x = x0; x < x1; x++)
            if ((!fa || ra[x - ax]) && (!fb || rb[x - bx])) return 1;
    }
    return 0;
}

int mask_at(int x, int y) {
    x -= G.mask_x; y -= G.mask_y;
    if (x < 0 || y < 0 || x >= G.mask_w || y >= G.mask_h) return 0;
    return G.mask[(size_t)y * G.mask_w + x];
}

/* the 32 bits of a bit row that start at bit x (zeros past its end) */
static uint32_t bits_at(const uint32_t* row, int words, int x) {
    int w = x >> 5, s = x & 31;
    uint32_t v = row[w] >> s;
    if (s && w + 1 < words) v |= row[w + 1] << (32 - s);
    return v;
}

#ifdef MINIGOLF_TEST
unsigned long g_backdrop_checks;
#endif

/* Is any of the object (its rectangle, or with fine collision its pixels) on something solid? This runs hundreds
 * of times a tick in the busier levels, so it compares 32 pixels at a time. */
static int wall_test(const Inst* in) {
    int ax, ay, aw, ah, x, y, x0, y0, x1, y1, fine, words, iwords;
    const Image* im;
    if (!inst_box(in, &ax, &ay, &aw, &ah)) return 0;
    im = &A.img[in->image];
    fine = is_fine(in);
    ax -= G.mask_x; ay -= G.mask_y;                       /* from here on, positions in the map */
    x0 = ax < 0 ? 0 : ax; y0 = ay < 0 ? 0 : ay;
    x1 = ax + aw > G.mask_w ? G.mask_w : ax + aw; y1 = ay + ah > G.mask_h ? G.mask_h : ay + ah;
    if (x0 >= x1 || y0 >= y1) return 0;
    {   /* nothing solid in any block the box touches: no need to look at pixels */
        int bw = G.blocks_w + 1, bx0 = x0 >> 4, bx1 = ((x1 - 1) >> 4) + 1, by0 = y0 >> 4, by1 = ((y1 - 1) >> 4) + 1;
        const uint32_t* t = G.blocks;
        if (t[by1 * bw + bx1] - t[by0 * bw + bx1] - t[by1 * bw + bx0] + t[by0 * bw + bx0] == 0) return 0;
    }
    words = BITWORDS(G.mask_w); iwords = BITWORDS(im->w);
    for (y = y0; y < y1; y++) {
        const uint32_t* m = G.solid + (size_t)y * words;
        const uint32_t* s = im->bits + (size_t)(y - ay) * iwords;
        for (x = x0; x < x1; x += 32) {
            uint32_t v = bits_at(m, words, x);
            if (!v) continue;
            if (fine) v &= bits_at(s, iwords, x - ax);
            if (x1 - x < 32) v &= (1u << (x1 - x)) - 1;
            if (v) return 1;
        }
    }
    return 0;
}

/* The events ask this about the same object many times a tick, usually without it having moved. */
int inst_overlap_backdrop(Inst* in) {
#ifdef MINIGOLF_TEST
    g_backdrop_checks++;
#endif
    if (in->wall_image != in->image + 1 || in->wall_x != in->bx0 || in->wall_y != in->by0) {
        in->wall_hit = wall_test(in);
        in->wall_image = in->image + 1; in->wall_x = in->bx0; in->wall_y = in->by0;
    }
    return in->wall_hit;
}

/* The size of a backdrop piece that goes into the obstacle map (0 = it does not). */
static int wall_piece(const Placed* p, int* w, int* h, const Image** im) {
    const Object* o = &A.obj[p->obj];
    *im = NULL;
    if (!o->used || o->type > OT_BACKDROP || o->obstacle > 3 || p->link) return 0;
    if (o->type == OT_BACKDROP) {
        if (o->image >= MAX_IMAGES) return 0;
        *im = &A.img[o->image]; *w = (*im)->w; *h = (*im)->h;
    } else {
        *w = o->w; *h = o->h;
        if (o->fill == 3 && o->image >= 0 && o->image < MAX_IMAGES) *im = &A.img[o->image];
    }
    return 1;
}

/* The level's obstacle map, painted from the backdrop objects in their order: kinds 1 (obstacle) and 2 (platform)
 * are solid, 3 is a ladder, and a backdrop that is "not an obstacle" clears what an earlier one put there.
 * The map reaches past the level's edges wherever the level's makers put solid pieces there. They do count in the
 * original: beside the first areas' way out stands a wall just outside the left edge, with a gap for the way out,
 * and without it a high jump sails past the exit and falls for ever. */
#define MASK_REACH 640                       /* how far past an edge a piece is still taken in */
static void build_mask(const Frame* f) {
    int i, left = 0, top = 0, right = f->w, bottom = f->h;
    const Image* im;
    int w, h;
    for (i = 0; i < f->nplaced; i++) {
        const Placed* p = &f->placed[i];
        if (!wall_piece(p, &w, &h, &im) || !A.obj[p->obj].obstacle) continue;
        if (p->x < left) left = p->x;
        if (p->y < top) top = p->y;
        if (p->x + w > right) right = p->x + w;
        if (p->y + h > bottom) bottom = p->y + h;
    }
    if (left < -MASK_REACH) left = -MASK_REACH;
    if (top < -MASK_REACH) top = -MASK_REACH;
    if (right > f->w + MASK_REACH) right = f->w + MASK_REACH;
    if (bottom > f->h + MASK_REACH) bottom = f->h + MASK_REACH;
    free(G.mask);
    G.mask_x = left; G.mask_y = top; G.mask_w = right - left; G.mask_h = bottom - top;
    G.mask = calloc((size_t)G.mask_w, (size_t)G.mask_h);
    if (!G.mask) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
    for (i = 0; i < f->nplaced; i++) {
        const Placed* p = &f->placed[i];
        const Object* o = &A.obj[p->obj];
        int x, y, kind, usemask;
        if (!wall_piece(p, &w, &h, &im)) continue;
        kind = o->obstacle == 3 ? 2 : o->obstacle ? 1 : 0;
        usemask = o->colmode == 0 && (o->inkflags & 0x1000) && im && im->w;
        for (y = 0; y < h; y++) {
            int my = p->y + y - top;
            if (my < 0 || my >= G.mask_h) continue;
            for (x = 0; x < w; x++) {
                int mx = p->x + x - left;
                if (mx < 0 || mx >= G.mask_w) continue;
                if (usemask && !im->mask[(y % im->h) * im->w + (x % im->w)]) continue;
                G.mask[(size_t)my * G.mask_w + mx] = (uint8_t)kind;
            }
        }
    }
}

/* one bit per level pixel: is it solid (kind 1)? */
static void build_solid(void) {
    int x, y, words = BITWORDS(G.mask_w);
    free(G.solid);
    G.solid = calloc((size_t)words * G.mask_h, 4);
    if (!G.solid) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
    for (y = 0; y < G.mask_h; y++)
        for (x = 0; x < G.mask_w; x++)
            if (G.mask[(size_t)y * G.mask_w + x] == 1) G.solid[(size_t)y * words + (x >> 5)] |= 1u << (x & 31);
    {   /* which 16 x 16 blocks hold a solid pixel, as running totals (a block is 1 if any pixel in it is solid) */
        int bw = (G.mask_w + 15) >> 4, bh = (G.mask_h + 15) >> 4, bx, by, wi;
        uint8_t* any = calloc((size_t)bw * bh, 1);
        free(G.blocks);
        G.blocks = calloc((size_t)(bw + 1) * (bh + 1), 4);
        if (!any || !G.blocks) { fprintf(stderr, "minigolf: out of memory\n"); exit(1); }
        G.blocks_w = bw; G.blocks_h = bh;
        for (y = 0; y < G.mask_h; y++)
            for (wi = 0; wi < words; wi++) {
                uint32_t v = G.solid[(size_t)y * words + wi];
                if (!v) continue;
                if ((v & 0xffffu) && wi * 2 < bw) any[(size_t)(y >> 4) * bw + wi * 2] = 1;
                if ((v >> 16) && wi * 2 + 1 < bw) any[(size_t)(y >> 4) * bw + wi * 2 + 1] = 1;
            }
        for (by = 0; by < bh; by++)
            for (bx = 0; bx < bw; bx++)
                G.blocks[(size_t)(by + 1) * (bw + 1) + bx + 1] = (uint32_t)any[(size_t)by * bw + bx] + G.blocks[(size_t)by * (bw + 1) + bx + 1] + G.blocks[(size_t)(by + 1) * (bw + 1) + bx] - G.blocks[(size_t)by * (bw + 1) + bx];
        free(any);
    }
}

/* ------------------------------------------------------------------ the view */
/* All positions are level coordinates. Objects with "follow the frame" switched off (the status bar, the text
 * boxes) are carried along when the view scrolls, so they stay where they are on the screen. */
static void carry(int dx, int dy) {
    int i;
    if (!dx && !dy) return;
    for (i = 0; i < G.ndraw; i++) {
        Inst* in = G.draw[i];
        if (in->o->type >= OT_ACTIVE && (in->o->oeflags & 0x0800)) {
            inst_set_pos(in, in->x + dx, in->y + dy);
            in->shown_x += dx; in->shown_y += dy;
            in->drawn_x0 += dx; in->drawn_x1 += dx; in->drawn_y0 += dy; in->drawn_y1 += dy;
            G.box_changes[in->o->id]++;
        }
    }
}

/* The view moves at once: events later in the same tick already see the new XLeftFrame (measured against the
 * original on the parallax skies). */
void view_center_x(int x) {
    const Frame* f = &A.frame[G.frame];
    int v = x - A.win_w / 2;
    if (v > f->w - A.win_w) v = f->w - A.win_w;
    if (v < 0) v = 0;
    carry(v - G.view_x, 0);
    G.view_x = v;
}
void view_center_y(int y) {
    const Frame* f = &A.frame[G.frame];
    int v = y - A.win_h / 2;
    if (v > f->h - A.win_h) v = f->h - A.win_h;
    if (v < 0) v = 0;
    carry(0, v - G.view_y);
    G.view_y = v;
}

void frame_start(int n) {
    const Frame* f;
    int i;
    for (i = 0; i < G.ndraw; i++) {
        const Inst* in = G.draw[i];
        if (in->o->global && in->o->type == OT_COUNTER && !in->dead) { g_gval[in->o->id] = in->value; g_gset[in->o->id] = 1; }
    }
    for (i = 0; i < G.ndraw; i++) free(G.draw[i]);
    G.ndraw = 0;
    for (i = 0; i < MAX_OBJECTS; i++) { G.by_obj[i].n = 0; G.box_changes[i]++; }
    if (n < 0 || n >= A.nframes) n = 0;
    G.npaste = 0;
    G.frame = n; G.next_frame = -1; G.tick = 0; G.view_x = G.view_y = 0; G.serial++;
    f = &A.frame[n];
    build_mask(f);
    build_solid();
    for (i = 0; i < f->nplaced; i++) {
        const Placed* p = &f->placed[i];
        if (p->link) continue;                          /* only a pattern for "create object" */
        if (A.obj[p->obj].type > OT_BACKDROP) {
            Inst* in = inst_create(p->obj, p->x, p->y);
            if (in) in->placed = i;
        }
    }
    events_frame_start();
    fprintf(stderr, "minigolf: frame %d \"%s\" (%d objects)\n", n, f->name, G.ndraw);
}
