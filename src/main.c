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

#define MAX_GW 1024
#define MAX_GH 480
static uint16_t gsurf[MAX_GW * MAX_GH];          /* the game's own picture, before it is put into the display frame */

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

static void enter_frame(int n);

static void new_game(void) {
    memset(G.global, 0, sizeof G.global);
    G.lives = A.lives;
    arr_clear();
    music_stop();
    globals_reset();
    /* Frame 0 is only the wrapper that starts the title music (the music object lives there); the game's own screens
     * follow at once and the music plays on. */
    frame_start(0);
    events_run();
    frame_sweep();
    enter_frame(1);
}

static int is_level(int f) { return f >= 5 && f <= 34; }

/* Frame 3 (Game Over) was where the score went online: its name boxes and buttons are hidden and the port's own name
 * entry takes their place. */
static void enter_frame(int n) {
    frame_start(n);
    if (n == 3) {
        static const char* const gone[] = { "String", "String 2", "String 3", "Submit", "Submit NO", "Edit Name", "Edit Comment", "Browser Object 2" };
        int i, k;
        for (i = 0; i < G.ndraw; i++)
            for (k = 0; k < (int)(sizeof gone / sizeof *gone); k++)
                if (!strcmp(G.draw[i]->o->name, gone[k])) G.draw[i]->visible = 0;
        int score = global_value("Score Global");
#ifdef MINIGOLF_TEST
        if (getenv("MINIGOLF_SCORE")) score = atoi(getenv("MINIGOLF_SCORE"));
#endif
        ui_open_gameover(score, global_value("Level Global"));
    }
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
#ifdef MINIGOLF_TEST
    if (getenv("MINIGOLF_VIDEO")) config.video = atoi(getenv("MINIGOLF_VIDEO"));
#endif
    if (plat_init()) return 1;
    plat_set_fps(TICK_HZ);
    save_set_dir(savedir);
    ui_init(savedir);
    ui_set_config(&config, config_path);
    if (!plat_headless() || getenv("MINIGOLF_LAUNCHER")) {
        if (!launcher(&config, config_path)) plat_quit(0);
    }
    if (app_load(dir, config.video, err, sizeof err)) { show_error(err); plat_quit(1); }
    fprintf(stderr, "minigolf: %s program, window %dx%d, %d frames\n", A.small_view ? "640 wide" : "1024 wide", A.win_w, A.win_h, A.nframes);
    audio_init();
    plat_set_fps(config.fps);
    audio_set(config.sounds, config.music, config.volume);
    music_set_light(config.light_music);
    G.quit = 0; G.restart_app = 0;
    input_reset();
    new_game();
#ifdef MINIGOLF_TEST
    if (getenv("MINIGOLF_FRAME")) {
        int n = atoi(getenv("MINIGOLF_FRAME"));
        if (getenv("MINIGOLF_LEVEL")) { /* the intro frame reads these, so a level can be started directly */ }
        enter_frame(n);
    }
#endif
    while (!leave) {
        unsigned raw = plat_buttons(), pad = raw & ~swallow, start_edge = (pad & B_START) && !(prev_raw & B_START) && !(raw & B_SELECT);
        double t0 = plat_now_ms();
        swallow &= raw;
        prev_raw = raw;
        if (plat_quit_combo(raw)) break;
        if (!ui_mode() && start_edge && is_level(G.frame)) ui_open_pause(plat_fb());      /* START in a level: the pause menu */
        if (ui_frozen()) {                               /* the game stands still; its last picture is under the menu */
            int closed = ui_update(pad);
            ui_draw(plat_fb());
            plat_present();
            if (closed) {
                render_compose_reset();
                swallow = raw;                           /* the buttons held now must not act in the game */
                if (G.next_frame >= 0) { enter_frame(G.next_frame); }
            }
            continue;
        }
        if (ui_mode()) {
            int closed = ui_update(pad);
            input_set_menu(1);
            input_update(0);
            if (closed) swallow = raw;                   /* the button that closed it must not also press in the game */
            if (closed && G.next_frame >= 0) { enter_frame(G.next_frame); continue; }
        } else {
            input_set_menu(!is_level(G.frame));
            input_update(pad);
        }
        if (ui_mode() == UI_SCORES) goto draw;           /* the table stops the game; the other screens sit on its picture */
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
        if (G.ui_request) { G.ui_request = 0; ui_open_scores(); }
        if (G.next_frame >= 0 && ui_mode() != UI_SCORES) { enter_frame(G.next_frame); continue; }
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
            render_set_native_text(!A.small_view && A.win_w > SCR_W);
            render_frame(gsurf, A.win_w, A.win_h, MAX_GW);
#ifdef MINIGOLF_TEST
            if (getenv("MINIGOLF_FULLCOMPOSE")) render_compose_reset();      /* test: scale everything every picture, to compare with the tiles */
#endif
            render_compose(plat_fb(), SCR_W, SCR_H, SCR_W, gsurf, A.win_w, A.win_h, MAX_GW, A.small_view, is_level(G.frame));
            if (ui_mode()) { ui_draw(plat_fb()); render_compose_reset(); }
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
