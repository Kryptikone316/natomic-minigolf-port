/* Running state of the game: object instances, the current frame, globals. */
#ifndef GAME_H
#define GAME_H

#include "mmf.h"

#define TICK_HZ 50
#define MAX_INST 6000

typedef struct Inst {
    Object* o;
    int uid;                    /* never reused: creation number */
    int placed;                 /* index in the level's placement list, -1 for objects created while playing */
    double x, y;                /* hotspot position in the level */
    int alt[NALT];
    uint32_t flags;
    int visible, dead, destroying;
    int flash_ms, flash_t, flash_on;
    int ink, semi;              /* semi: 0 opaque .. 128 invisible */
    /* animation */
    int forced_anim;            /* -1 = follow movement */
    int cur_anim, dir;
    int frame, counter, loops_done, finished;
    int forced_frame;           /* -1 = none */
    int fin_anim, fin_tick;     /* "animation finished" is true during that tick */
    int released;               /* a forced animation ended: the next tick changes over to the normal one */
    int anim_stopped;           /* the animation is stopped (action "stop animation") */
    int image;                  /* current image handle, -1 = none */
    int bx0, by0, bx1, by1;     /* the picture's rectangle in the level (empty without a picture) */
    /* what gets drawn: taken after movement and animation, before the events, as the original does. What an
     * event does to a sprite (move it, change its picture) shows on the next tick; collisions use the live values. */
    int shown, shown_x, shown_y, shown_image;
    int drawn_image, drawn_x0, drawn_y0, drawn_x1, drawn_y1;   /* the drawn rectangle; drawn_image -1 = none yet */
    /* movement */
    int speed, moving;
    int step, step_wait;
    double step_x, step_y, step_done;
    /* counter, string, box */
    int value, minv, maxv;
    char text[400];
    int text_shown;
    int picked;                 /* scratch mark for inst_bring_all */
    /* the last wall test's answer: it only changes with the picture or the rectangle (the level's mask is fixed) */
    int wall_image, wall_x, wall_y, wall_hit;   /* wall_image is the image handle + 1; 0 = nothing remembered */
} Inst;

typedef struct { int n, cap; Inst** v; } InstList;
typedef struct { int image, x, y; } Paste;      /* a picture pasted into the level's background */

typedef struct {
    int frame;                  /* current frame, 0 based */
    int next_frame;             /* -1 = stay */
    int restart_app, quit;
    int ui_request;             /* 1 = the title asked for the high-score table */
    unsigned tick;              /* ticks since the frame started */
    unsigned serial;            /* counts frame starts */
    unsigned uid;
    int global[MAX_GLOBALS];
    int lives;
    int view_x, view_y;
    int ndraw;
    Inst* draw[MAX_INST];       /* drawing order, back to front (actives and other non-backdrop objects) */
    InstList by_obj[MAX_OBJECTS];
    Paste* paste; int npaste, paste_cap;   /* "paste into background", in order; reset with each frame */
    uint8_t* mask;              /* level collision map, 1 = solid, 2 = ladder */
    int mask_w, mask_h;
    int mask_x, mask_y;         /* the level position of the map's first pixel: 0 or negative (walls past the edges) */
    uint32_t* solid;            /* the solid part of the mask, one bit per pixel */
    uint32_t* blocks;           /* running totals of the 16 x 16 blocks that hold any solid pixel: a quick "nothing here" answer */
    int blocks_w, blocks_h;
    uint8_t group_on[8192];     /* by row index of the group-start row */
    unsigned box_changes[MAX_OBJECTS];   /* per type: goes up when a rectangle changes (live or as drawn), or by_obj
                                          * gains or loses */
} Game;

extern Game G;

/* ui.c: the high-score table and the name entry */
enum { UI_NONE, UI_SCORES, UI_ENTRY, UI_OVER, UI_PAUSE, UI_PAUSE_OPT };
void ui_init(const char* savedir);
int ui_mode(void);
void ui_open_scores(void);
void ui_open_scores_resettable(void);     /* the launcher's table: X wipes it, after asking */
void ui_open_gameover(int score, int level);
void ui_open_pause(const uint16_t* fb);   /* the frame on screen is kept, dimmed, behind the menu */
int ui_frozen(void);                      /* the game stands still behind this screen and is not drawn */
int ui_update(unsigned pad);            /* 1 on the tick the screen closes */
void ui_draw(uint16_t* fb);
void render_set_native_text(int on);              /* leave the text objects out of the picture (they are drawn by render_compose) */
void render_compose_reset(void);                 /* the display frame was drawn on by someone else: scale everything again */
void render_text(uint16_t* fb, int w, int h, int pitch, int x, int y, const char* t, int scale, uint16_t color);
int render_text_w(const char* t, int scale);
void render_clear(uint16_t* fb, int w, int h, int pitch, int y0, int y1, uint16_t color);

/* run.c */
void frame_start(int n);
int global_value(const char* name);   /* the kept value of a global counter, by object name */
void globals_reset(void);           /* a new game: the global counters start over */
void frame_update(void);            /* animations and movements, once per tick */
void frame_sweep(void);             /* removes destroyed objects */
void frame_snapshot(void);          /* fixes what this tick's picture shows of each sprite */
Inst* inst_create(int obj, double x, double y);
void inst_destroy(Inst* in);
void inst_set_pos(Inst* in, double x, double y);
void inst_force_anim(Inst* in, int anim);
void inst_force_frame(Inst* in, int frame);
void inst_restore_frame(Inst* in);
void inst_set_dir_mask(Inst* in, uint32_t mask);
int inst_anim_playing(const Inst* in, int anim);
void inst_refresh_image(Inst* in);
void inst_update_box(Inst* in);     /* after the position or the picture changed */
void inst_bring(Inst* in, int to_front);
void inst_bring_all(Inst** v, int n, int to_front);   /* the same as bringing each in turn (no instance twice) */
int inst_box(const Inst* in, int* x, int* y, int* w, int* h);      /* current picture rectangle, 0 if none */
/* does a, where it is now, overlap b taken to be at the given rectangle with the given picture? */
int inst_overlap_at(const Inst* a, const Inst* b, int bx0, int by0, int bx1, int by1, int bimage);
/* floor() as a whole number, for positions (well inside int's range). The handheld's FPU does the cut-off itself;
 * the library floor() is a software routine there, and a busy step wants several thousand of these. */
static inline int ifloor(double v) { int i = (int)v; return i - (i > v); }

int inst_overlap_backdrop(Inst* in);
#ifdef MINIGOLF_TEST
extern unsigned long g_backdrop_checks, g_pixels;
#endif
int mask_at(int x, int y);
void view_center_x(int x);
void view_center_y(int y);
int rnd(int n);

/* events.c */
void events_frame_start(void);
void events_run(void);
extern unsigned g_unknown_ops;

/* ext.c: the array extension, save files, file test */
typedef struct { int is_str; int i; char s[64]; } Value;
void arr_set(const char* key, const Value* v);
Value arr_get(const char* key);
void arr_clear(void);
void arr_add(const char* key, int n);
int arr_save(const char* name);
int arr_load(const char* name);
int save_exists(const char* name);
void save_set_dir(const char* dir);

/* audio.c */
void audio_init(void);
void sound_play(int handle);
void sound_stop_all(void);
int sound_playing(int handle);      /* still sounding (by its length) */
void music_load(const char* name);
void music_play(void);
void music_set_light(int on);
void audio_set(int sounds_on, int music_on, int volume);       /* before the game starts */
void music_stop(void);

/* input.c: keys are Windows virtual-key codes as used by the game's events */
void input_update(unsigned pad);
void input_reset(void);
int key_down(int vk);
int key_pressed(int vk);
void input_set_menu(int on);                  /* A and B confirm too (the menus) */

/* render.c */
void render_frame(uint16_t* fb, int w, int h, int pitch);
void render_message(uint16_t* fb, int w, int h, int pitch, const char* msg);
void render_pause(uint16_t* fb, int w, int h, int pitch);
/* config.c: the player's settings, from config.txt */
#define FPS_MIN 25
#define FPS_MAX TICK_HZ                      /* the original's own speed: the settings only go down */
#define FPS_STEP 5
typedef struct {
    int video;                  /* 0 the whole level scaled down (1024 wide), 1 the 640 wide program (scrolls, 1:1) */
    int light_music;            /* music mixed at half rate */
    int sounds, music;          /* on or off */
    int volume;                 /* 0..100, sounds and music together */
    int fps;                    /* game steps (and pictures) a second; the original runs 50 */
} Config;
void config_load(const char* path, Config* c);
void ui_set_config(Config* c, const char* config_path);   /* ui.c: where the pause menu's options are kept */
int launcher(Config* c, const char* config_path);   /* ui.c: the first screen; 1 = play, 0 = leave */
int config_save(const char* path, const Config* c);            /* 0 = written */

/* render.c: the picture. render_frame draws the game at its own size (A.win_w x A.win_h); render_compose puts it
 * into the display frame (scaled down for the wide program) */
void render_compose(uint16_t* dst, int dw, int dh, int dpitch, const uint16_t* src, int sw, int sh, int spitch, int small_view, int crop);

#endif
