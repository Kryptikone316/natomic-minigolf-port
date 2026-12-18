/* Mini Golf - port runtime.
 * Usage: minigolf [gamedata folder] [save folder] */
/* the profile and verify builds (MINIGOLF_TRAIN) need the test hooks of this file, but not the rest of the test build */
#if defined(MINIGOLF_TRAIN) && !defined(MINIGOLF_TEST)
#define MINIGOLF_TEST
#endif
#include "game.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

static void show_error(const char* msg) {
    unsigned armed = 0, b;
    int i;
    fprintf(stderr, "minigolf: %s\n", msg);
    for (i = 0; i < TICK_HZ * 120; i++) {
        b = plat_buttons();
        if (!b) armed = 1;
        else if (armed) break;
        render_message(plat_fb(), SCR_W, SCR_H, SCR_W, msg);
        plat_present();
    }
}

/* The game's screens: 0 the title, 1 the tutorial, 2 to 11 the ten holes, 12 the final results. */
enum { F_TITLE, F_TUTORIAL, F_END = 12 };
static int in_play(int f) { return f >= F_TUTORIAL && f < F_END; }

static int results_due;                 /* the final results have just come up: the score table is still to be offered */

/* Sounds and music carry on into the next screen: the game is built with "play sounds over frames". */
static void enter_frame(int n) {
    frame_start(n);
    results_due = n == F_END;
}

static void new_game(void) {
    memset(G.global, 0, sizeof G.global);
    G.lives = A.lives;
    globals_reset();
    music_stop();
    sound_stop_all();
    enter_frame(F_TITLE);
}

/* The final results offered to send the score to the makers' web site. The button, the name box and the text about it
 * are hidden; the port's own table takes over once the screen has worked the score out. A failed course keeps the
 * game's "please try again" text. */
static void end_screen(void) {
    int i, failed = counter_value("BONUS 2") == 60;
    for (i = 0; i < G.ndraw; i++) {
        const char* nm = G.draw[i]->o->name;
        if (!strncmp(nm, "Button", 6) || !strcmp(nm, "Edit Object")
            || (!failed && (!strcmp(nm, "1") || !strcmp(nm, "2") || !strcmp(nm, "3")))) G.draw[i]->visible = 0;
    }
}

/* The game's words speak of the PC's keys; say the handheld's buttons instead. */
static void reword(void) {
    static const struct { const char* from; const char* to; } r[] = {
        { "Press SPACE to advance.", "Press A to advance." },
        { "Or the < and > keys.", "Or L and R." },
    };
    static char text[8][400];
    int n = 0, f, i, a, q, x, k;
    for (f = 0; f < A.nframes; f++)
        for (i = 0; i < A.frame[f].nrows; i++)
            for (a = 0; a < A.frame[f].rows[i].nact; a++) {
                Ace* ace = &A.frame[f].rows[i].act[a];
                for (q = 0; q < ace->np; q++)
                    for (x = 0; x < ace->p[q].expr.n; x++) {
                        XOp* op = &ace->p[q].expr.op[x];
                        if (op->kind != X_STR || !op->s) continue;
                        for (k = 0; k < (int)(sizeof r / sizeof *r) && n < 8; k++) {
                            const char* at = strstr(op->s, r[k].from);
                            if (!at) continue;
                            snprintf(text[n], sizeof text[n], "%.*s%s%s", (int)(at - op->s), op->s, r[k].to, at + strlen(r[k].from));
                            op->s = text[n++];
                        }
                    }
            }
    if (n < 2) fprintf(stderr, "minigolf: %d of 2 key names found in the tutorial\n", n);
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : "gamedata";
    char savedir[900], err[256];
    Config config;
    const char* config_path = "config.txt";
    int leave = 0;
    unsigned swallow = 0, prev_raw = 0;
    if (argc > 2) snprintf(savedir, sizeof savedir, "%s", argv[2]);
    else snprintf(savedir, sizeof savedir, "%.880s/save", dir);
    srand((unsigned)time(NULL));
#if defined(MINIGOLF_TEST)
    if (getenv("MINIGOLF_SEED")) srand((unsigned)atoi(getenv("MINIGOLF_SEED")));
    if (getenv("MINIGOLF_CONFIG")) config_path = getenv("MINIGOLF_CONFIG");
#endif
    config_load(config_path, &config);
    if (plat_init()) return 1;
    plat_set_fps(TICK_HZ);
    mkdir(savedir, 0777);
    ui_init(savedir);
    ui_set_config(&config, config_path);
    if (!plat_headless() || getenv("MINIGOLF_LAUNCHER")) {
        if (!launcher(&config, config_path)) plat_quit(0);
    }
    if (app_load(dir, err, sizeof err)) { show_error(err); plat_quit(1); }
    fprintf(stderr, "minigolf: window %dx%d, %d frames\n", A.win_w, A.win_h, A.nframes);
    reword();
    snprintf(audio_music_dir, sizeof audio_music_dir, "%.880s", dir);
    audio_init();
    audio_set(config.sounds, config.music, config.volume);
    G.quit = 0; G.restart_app = 0;
    input_reset();
    new_game();
#ifdef MINIGOLF_TEST
    if (getenv("MINIGOLF_FRAME")) enter_frame(atoi(getenv("MINIGOLF_FRAME")));
#endif
    while (!leave) {
        unsigned raw = plat_buttons(), pad = raw & ~swallow, edge = pad & ~prev_raw;
        double t0 = plat_now_ms();
        swallow &= raw;
        prev_raw = raw;
        if (plat_quit_combo(raw)) break;
        if (!ui_mode() && (edge & B_START) && !(raw & B_SELECT) && in_play(G.frame)) ui_open_pause(plat_fb());
        if (ui_frozen()) {                               /* the game stands still; its last picture is under the menu */
            int closed = ui_update(pad);
            ui_draw(plat_fb());
            plat_present();
            if (closed) {
                swallow = raw;                           /* the buttons held now must not act in the game */
                if (G.next_frame == F_TITLE) new_game(); /* "Exit to Main Menu": everything starts afresh */
            }
            continue;
        }
        if (ui_mode()) {                                 /* name entry or score table */
            int closed = ui_update(pad);
            input_set_menu(1);
            input_update(0);
            if (closed) {
                swallow = raw;
                if (G.next_frame == F_TITLE) { new_game(); continue; }
            }
        } else {
            input_set_menu(!in_play(G.frame));
            input_update(G.frame == F_END ? 0 : pad);
        }
        if (ui_mode() == UI_SCORES) goto draw;           /* the table stops the game */
        /* one tick, in the original's order: objects move and animate, the picture's sprites are fixed, then the
         * events run; the view scrolls and removed objects go at the end */
        frame_update();
        frame_snapshot();
        {
            int vx = G.view_x, vy = G.view_y;
            events_run();
            /* when the view has moved, the original repaints everything, with the sprites where the events left them */
            if (G.view_x != vx || G.view_y != vy) frame_snapshot();
        }
        if (G.quit) break;
        if (G.restart_app) { G.restart_app = 0; new_game(); continue; }
        if (G.next_frame >= 0) { enter_frame(G.next_frame); continue; }
        if (G.frame == F_END) {
            end_screen();
            if (!ui_mode()) {
                if (results_due && G.tick >= TICK_HZ * 5) {          /* after the fanfare */
                    results_due = 0;
                    if (counter_value("BONUS 2") != 60) {
                        int score = counter_value("Counter");
#ifdef MINIGOLF_TEST
                        if (getenv("MINIGOLF_SCORE")) score = atoi(getenv("MINIGOLF_SCORE"));
#endif
                        ui_open_gameover(score);
                    }
                } else if (!results_due && (edge & (B_A | B_START))) {   /* a failed course: back to the title */
                    swallow = raw;
                    new_game();
                    continue;
                }
            }
        }
        frame_sweep();
        G.tick++;
#ifdef MINIGOLF_TEST
        if (getenv("MINIGOLF_TRACE") && G.tick % (unsigned)atoi(getenv("MINIGOLF_TRACE")) == 0) {
            const char* names = getenv("MINIGOLF_TRACEOBJ");
            fprintf(stderr, "t %u view %d %d\n", G.tick, G.view_x, G.view_y);
            int i;
            for (i = 0; i < G.ndraw; i++) {
                const Inst* in = G.draw[i];
                char key[16];
                snprintf(key, sizeof key, ",%d,", in->o->id);
                if (names && strstr(names, key))
                    fprintf(stderr, "t %u f %u obj %d \"%s\" x %.0f y %.0f anim %d frame %d img %d vis %d flags %x alt %d %d %d dir %d view %d %d forced %d speed %d moving %d shown %d at %d %d img %d z %d dead %d value %d\n", plat_frame(), G.tick, in->o->id, in->o->name, in->x, in->y, in->cur_anim, in->frame, in->image, in->visible, in->flags, in->alt[0], in->alt[1], in->alt[2], in->dir, G.view_x, G.view_y, in->forced_anim, in->speed, in->moving, in->shown, in->shown_x, in->shown_y, in->shown_image, i, in->dead, in->value);
            }
        }
#endif
draw:
        if (!plat_behind()) {
            double t1 = plat_now_ms();
            render_frame(plat_fb_game(), SCR_W, SCR_H, SCR_W);
            if (ui_mode()) ui_draw(plat_fb());
            else if (G.frame == F_END && !results_due)
                render_text(plat_fb(), SCR_W, SCR_H, SCR_W, (SCR_W - render_text_w("A: back to the title", 1)) / 2, 400,
                            "A: back to the title", 1, 0);
            plat_perf_work(t1 - t0, plat_now_ms() - t1);
            plat_present();
        } else {
            plat_perf_work(plat_now_ms() - t0, -1);
            plat_skip_frame();
        }
    }
    music_stop();
    if (g_unknown_ops) fprintf(stderr, "minigolf: %u uses of unsupported operations\n", g_unknown_ops);
    plat_quit(0);
}
