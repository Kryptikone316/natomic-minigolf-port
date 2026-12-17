/* The screens the original had online: the high-score table and the name entry that follows a game. Scores are kept
 * in the save folder (scores.txt), best first, ten of them. */
#include "game.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NSCORES 10
#define NAMELEN 10
#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))

typedef struct { int score, level; char name[NAMELEN + 1]; } Entry;

static Entry tab[NSCORES];
static int ntab;
static char path[960], lastname[NAMELEN + 1] = "";
static int mode, new_row = -1, goto_title;
static int pend_score, pend_level;
static char name[NAMELEN + 1];
static int pos;
static unsigned prev, hold_ms, tick_n;

static const char CHARS[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.";

static void load(void) {
    FILE* f = fopen(path, "r");
    char line[128];
    ntab = 0;
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        Entry e;
        char* t1;
        char* t2;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "name\t", 5)) { snprintf(lastname, sizeof lastname, "%s", line + 5); continue; }
        t1 = strchr(line, '\t');
        if (!t1) continue;
        t2 = strchr(t1 + 1, '\t');
        if (!t2) continue;
        *t1 = *t2 = 0;
        memset(&e, 0, sizeof e);
        e.score = atoi(line); e.level = atoi(t1 + 1);
        snprintf(e.name, sizeof e.name, "%s", t2 + 1);
        if (ntab < NSCORES) tab[ntab++] = e;
    }
    fclose(f);
}

static void save(void) {
    char tmp[980];
    FILE* f;
    int i;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "name\t%s\n", lastname);
    for (i = 0; i < ntab; i++) fprintf(f, "%d\t%d\t%s\n", tab[i].score, tab[i].level, tab[i].name);
    fclose(f);
    rename(tmp, path);
}

void ui_init(const char* savedir) {
    snprintf(path, sizeof path, "%.900s/scores.txt", savedir);
    load();
}

int ui_mode(void) { return mode; }
int ui_frozen(void) { return mode == UI_PAUSE || mode == UI_PAUSE_OPT; }

/* ------------------------------------------------------------------ pause */
static Config* cfg;
static const char* cfg_path;
static uint16_t pausebuf[SCR_W * SCR_H];
static int psel, posel;

void ui_set_config(Config* c, const char* config_path) { cfg = c; cfg_path = config_path; }

void ui_open_pause(const uint16_t* fb) {
    int i;
    for (i = 0; i < SCR_W * SCR_H; i++) pausebuf[i] = (uint16_t)((fb[i] >> 2) & 0x39E7);     /* a quarter as bright */
    mode = UI_PAUSE; psel = 0; goto_title = 0; prev = ~0u;
}

static int can_reset, confirm_reset;      /* the launcher's table can be wiped (asking first) */

void ui_open_scores(void) { mode = UI_SCORES; goto_title = 0; new_row = -1; load(); prev = ~0u; can_reset = 0; confirm_reset = 0; }
void ui_open_scores_resettable(void) { ui_open_scores(); can_reset = 1; }

static int qualifies(int score) { return score > 0 && (ntab < NSCORES || score > tab[ntab - 1].score); }

void ui_open_gameover(int score, int level) {
    load();
    goto_title = 1; new_row = -1; prev = ~0u; hold_ms = 0;
    pend_score = score; pend_level = level;
    if (qualifies(score)) {
        mode = UI_ENTRY;
        memset(name, 0, sizeof name);
        snprintf(name, sizeof name, "%s", lastname[0] ? lastname : "A");
        pos = (int)strlen(name) - 1;
    } else mode = UI_OVER;
}

static void insert_score(void) {
    Entry e;
    int i, at;
    memset(&e, 0, sizeof e);
    e.score = pend_score; e.level = pend_level;
    for (i = (int)strlen(name); i > 0 && name[i - 1] == ' '; i--) name[i - 1] = 0;
    snprintf(e.name, sizeof e.name, "%s", name[0] ? name : "PLAYER");
    snprintf(lastname, sizeof lastname, "%s", e.name);
    for (at = 0; at < ntab && tab[at].score >= e.score; at++) {}
    if (ntab < NSCORES) ntab++;
    for (i = ntab - 1; i > at; i--) tab[i] = tab[i - 1];
    tab[at] = e;
    new_row = at;
    save();
}

static int cidx(char c) {
    const char* p = strchr(CHARS, c);
    return p ? (int)(p - CHARS) : 1;
}

static void option_change(Config* c, int item, int dir);
enum { O_VIDEO, O_SOUNDS, O_MUSIC, O_VOLUME, O_MIX, O_FPS, O_BACK, O_COUNT };

/* Returns 1 on the tick the screen closes. */
int ui_update(unsigned pad) {
    unsigned edge = pad & ~prev;
    int nc = (int)sizeof CHARS - 1, step = 0, done = 0;
    prev = pad;
    tick_n++;
    if (mode == UI_ENTRY) {
        if (edge & B_UP) { step = 1; hold_ms = 0; }
        if (edge & B_DOWN) { step = -1; hold_ms = 0; }
        if (pad & (B_UP | B_DOWN)) {                       /* holding a direction repeats it */
            hold_ms += 1000 / TICK_HZ;
            if (hold_ms > 400 && (hold_ms / (1000 / TICK_HZ)) % 3 == 0) step = (pad & B_UP) ? 1 : -1;
        } else hold_ms = 0;
        if (step) {
            int i = cidx(name[pos]);
            i = ((i + step) % nc + nc) % nc;
            if (i == 0) i = step > 0 ? 1 : nc - 1;         /* the blank is only reached by moving on */
            name[pos] = CHARS[i];
        }
        if ((edge & (B_RIGHT | B_A)) && pos < NAMELEN - 1) {
            pos++;
            if (!name[pos]) name[pos] = name[pos - 1];
        }
        if ((edge & (B_LEFT | B_B)) && pos > 0) { name[pos] = 0; pos--; }
        if (edge & B_START) { insert_score(); mode = UI_SCORES; }
    } else if (mode == UI_OVER) {
        if (edge & (B_START | B_A)) { mode = UI_SCORES; if (!ntab) done = 1; }
    } else if (mode == UI_SCORES) {
        if (confirm_reset) {
            if (edge & (B_A | B_START)) { ntab = 0; lastname[0] = 0; new_row = -1; save(); confirm_reset = 0; }
            else if (edge & (B_B | B_SELECT)) confirm_reset = 0;
        } else if (can_reset && ntab && (edge & (B_X | B_Y))) confirm_reset = 1;
        else if (edge & (B_START | B_A | B_B | B_SELECT)) done = 1;
    } else if (mode == UI_PAUSE) {
        if (edge & B_UP) psel = (psel + 2) % 3;
        if (edge & B_DOWN) psel = (psel + 1) % 3;
        if (edge & (B_START | B_B | B_SELECT)) { mode = UI_NONE; return 1; }              /* START again, or back: play on */
        if (edge & B_A) {
            if (psel == 0) { mode = UI_NONE; return 1; }
            if (psel == 1) { mode = UI_PAUSE_OPT; posel = 0; }
            else { mode = UI_NONE; G.next_frame = 1; return 1; }                         /* the game's own title menu */
        }
    } else if (mode == UI_PAUSE_OPT) {
        static const int shown[4] = { O_SOUNDS, O_MUSIC, O_VOLUME, O_BACK };
        int item = shown[posel];
        if (edge & B_UP) posel = (posel + 3) % 4;
        if (edge & B_DOWN) posel = (posel + 1) % 4;
        item = shown[posel];
        if (edge & B_LEFT) option_change(cfg, item, -1);
        if (edge & (B_RIGHT | (item == O_BACK ? 0u : B_A))) option_change(cfg, item, 1);
        audio_set(cfg->sounds, cfg->music, cfg->volume);
        if (((edge & (B_A | B_START)) && item == O_BACK) || (edge & (B_B | B_SELECT))) { config_save(cfg_path, cfg); mode = UI_PAUSE; }
    }
    if (done) {
        mode = UI_NONE;
        if (goto_title) G.next_frame = 1;
    }
    return done;
}

static void centred(uint16_t* fb, int y, const char* t, int scale, uint16_t c) {
    render_text(fb, SCR_W, SCR_H, SCR_W, (SCR_W - render_text_w(t, scale)) / 2, y, t, scale, c);
}

void ui_draw(uint16_t* fb) {
    char buf[96];
    const uint16_t gold = RGB(255, 208, 64), grey = RGB(170, 170, 170), white = 0xffff;
    int i;
    if (mode == UI_SCORES) {
        render_clear(fb, SCR_W, SCR_H, SCR_W, 0, SCR_H, 0);
        centred(fb, 4, "HIGH SCORES", 2, gold);
        if (!ntab) centred(fb, 150, "No scores yet", 2, grey);
        for (i = 0; i < ntab; i++) {
            snprintf(buf, sizeof buf, "%2d %-*s %7d  L%-2d", i + 1, NAMELEN, tab[i].name, tab[i].score, tab[i].level);
            render_text(fb, SCR_W, SCR_H, SCR_W, (SCR_W - render_text_w(buf, 2)) / 2, 48 + i * 27, buf,
                        2, i == new_row ? gold : white);
        }
        if (confirm_reset) {
            render_clear(fb, SCR_W, SCR_H, SCR_W, 120, 240, 0);
            centred(fb, 130, "Reset all scores?", 2, gold);
            centred(fb, 180, "They cannot be brought back.", 1, grey);
            centred(fb, 205, "A: reset   B: keep them", 1, white);
        } else centred(fb, 338, can_reset && ntab ? "X: reset scores   START: back" : "START: back", 1, grey);
        return;
    }
    if (mode == UI_PAUSE || mode == UI_PAUSE_OPT) {
        memcpy(fb, pausebuf, sizeof pausebuf);
        if (mode == UI_PAUSE) {
            static const char* const item[3] = { "Resume Play", "Options", "Exit to Main Menu" };
            centred(fb, 70, "PAUSED", 2, gold);
            for (i = 0; i < 3; i++) {
                uint16_t col = i == psel ? gold : white;
                int y = 140 + i * 44;
                centred(fb, y, item[i], 2, col);
                if (i == psel) render_text(fb, SCR_W, SCR_H, SCR_W, (SCR_W - render_text_w(item[i], 2)) / 2 - 34, y, ">", 2, col);
            }
            centred(fb, 330, "START: resume", 1, grey);
        } else {
            static const char* const label[4] = { "Sound effects", "Music", "Volume", "Back" };
            char val[4][16];
            snprintf(val[0], 16, "%s", cfg->sounds ? "On" : "Off");
            snprintf(val[1], 16, "%s", cfg->music ? "On" : "Off");
            snprintf(val[2], 16, "%d%%", cfg->volume);
            val[3][0] = 0;
            centred(fb, 70, "OPTIONS", 2, gold);
            for (i = 0; i < 4; i++) {
                uint16_t col = i == posel ? gold : white;
                int y = 140 + i * 44;
                if (i == posel) render_text(fb, SCR_W, SCR_H, SCR_W, 120, y, ">", 2, col);
                render_text(fb, SCR_W, SCR_H, SCR_W, 150, y, label[i], 2, col);
                if (val[i][0]) render_text(fb, SCR_W, SCR_H, SCR_W, 420, y, val[i], 2, col);
            }
            centred(fb, 330, "Left/Right: change   A on Back or B: leave", 1, grey);
        }
        return;
    }
    render_clear(fb, SCR_W, SCR_H, SCR_W, 196, SCR_H, 0);
    if (mode == UI_ENTRY) {
        char field[NAMELEN + 1];
        int x0, k;
        centred(fb, 200, "NEW HIGH SCORE!", 2, gold);
        for (k = 0; k < NAMELEN; k++) field[k] = name[k] ? name[k] : ' ';
        field[NAMELEN] = 0;
        x0 = (SCR_W - render_text_w(field, 2)) / 2;
        render_text(fb, SCR_W, SCR_H, SCR_W, x0, 250, field, 2, white);
        for (k = 0; k < NAMELEN; k++) {                      /* a bar under each place, the current one bright */
            int x = x0 + k * render_text_w("W", 2), w = render_text_w("W", 2) - 4, y;
            for (y = 0; y < 3; y++) {
                int xx;
                for (xx = 0; xx < w; xx++) fb[(size_t)(292 + y) * SCR_W + x + 2 + xx] = k == pos ? gold : RGB(90, 90, 90);
            }
        }
        centred(fb, 318, "Up/Down: letter   Right/A: next   Left/B: back", 1, grey);
        centred(fb, 336, "START: done", 1, grey);
    } else if (mode == UI_OVER) {
        centred(fb, 240, "START: continue", 2, white);
    }
}

/* ------------------------------------------------------------------ launcher */
static void text_at(uint16_t* fb, int x, int y, const char* t, int scale, uint16_t c) { render_text(fb, SCR_W, SCR_H, SCR_W, x, y, t, scale, c); }

static void option_change(Config* c, int item, int dir) {
    switch (item) {
        case O_VIDEO: c->video = !c->video; break;
        case O_SOUNDS: c->sounds = !c->sounds; break;
        case O_MUSIC: c->music = !c->music; break;
        case O_VOLUME: c->volume += dir * 10; if (c->volume < 0) c->volume = 0; if (c->volume > 100) c->volume = 100; break;
        case O_MIX: c->light_music = !c->light_music; break;
        case O_FPS: c->fps += dir * FPS_STEP; if (c->fps < FPS_MIN) c->fps = FPS_MIN; if (c->fps > FPS_MAX) c->fps = FPS_MAX; break;
        default: break;
    }
}

static void options_draw(uint16_t* fb, const Config* c, int sel) {
    static const char* const label[O_COUNT] = { "Video", "Sound effects", "Music", "Volume", "Music mixing", "Game speed", "Back" };
    char val[O_COUNT][24];
    int i;
    snprintf(val[O_VIDEO], 24, "%s", c->video ? "Close up" : "Whole level");
    snprintf(val[O_SOUNDS], 24, "%s", c->sounds ? "On" : "Off");
    snprintf(val[O_MUSIC], 24, "%s", c->music ? "On" : "Off");
    snprintf(val[O_VOLUME], 24, "%d%%", c->volume);
    snprintf(val[O_MIX], 24, "%s", c->light_music ? "Light" : "Full");
    snprintf(val[O_FPS], 24, "%d%%", c->fps * 100 / TICK_HZ);
    val[O_BACK][0] = 0;
    render_clear(fb, SCR_W, SCR_H, SCR_W, 0, SCR_H, 0);
    centred(fb, 4, "OPTIONS", 2, RGB(255, 208, 64));
    for (i = 0; i < O_COUNT; i++) {
        uint16_t col = i == sel ? RGB(255, 208, 64) : 0xffff;
        int y = 56 + i * 36;
        if (i == sel) text_at(fb, 14, y, ">", 2, col);
        text_at(fb, 44, y, label[i], 2, col);
        if (val[i][0]) text_at(fb, 340, y, val[i], 2, col);
    }
    centred(fb, 322, "Left/Right: change   A on Back or B: leave", 1, RGB(170, 170, 170));
    centred(fb, 338, "Video takes effect when the game starts", 1, RGB(170, 170, 170));
}

/* The first screen. Returns 1 to play, 0 to leave. Settings are written to config_path when Options is left. */
int launcher(Config* c, const char* config_path) {
    static const char* const item[4] = { "Play", "High Scores", "Options", "Exit" };
    int sel = 0, screen = 0, osel = 0, i;
    unsigned before = ~0u;
    for (;;) {
        unsigned raw = plat_buttons(), edge = raw & ~before;
        uint16_t* fb = plat_fb();
        before = raw;
        if (plat_quit_combo(raw)) return 0;
        if (screen == 0) {
            if (edge & B_UP) sel = (sel + 3) % 4;
            if (edge & B_DOWN) sel = (sel + 1) % 4;
            if (edge & (B_START | B_A)) {
                if (sel == 0) return 1;
                if (sel == 3) return 0;
                if (sel == 1) { ui_open_scores_resettable(); screen = 1; }
                else { screen = 2; osel = 0; }
            }
            render_clear(fb, SCR_W, SCR_H, SCR_W, 0, SCR_H, 0);
            centred(fb, 30, "MINIGOLF", 3, RGB(120, 150, 255));
            centred(fb, 100, "by KNPMASTER and MasterRaichu", 1, RGB(170, 170, 170));
            for (i = 0; i < 4; i++) {
                uint16_t col = i == sel ? RGB(255, 208, 64) : 0xffff;
                const char* t = item[i];
                int y = 150 + i * 42;
                centred(fb, y, t, 2, col);
                if (i == sel) { text_at(fb, (SCR_W - render_text_w(t, 2)) / 2 - 34, y, ">", 2, col); }
            }
        } else if (screen == 1) {
            if (ui_update(edge)) screen = 0;                      /* (it works on the new presses) */
            if (screen == 1) ui_draw(fb); else { render_clear(fb, SCR_W, SCR_H, SCR_W, 0, SCR_H, 0); }
        } else {
            if (edge & B_UP) osel = (osel + O_COUNT - 1) % O_COUNT;
            if (edge & B_DOWN) osel = (osel + 1) % O_COUNT;
            if (edge & B_LEFT) option_change(c, osel, -1);
            if (edge & (B_RIGHT | B_A)) option_change(c, osel, 1);
            if ((edge & (B_START | B_A)) && osel == O_BACK) edge |= B_B;          /* "Back" is chosen like everything else */
            if (edge & (B_B | B_SELECT)) { config_save(config_path, c); screen = 0; }
            options_draw(fb, c, osel);
        }
        plat_present();
    }
}
