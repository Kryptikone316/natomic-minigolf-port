/* Data model of a Multimedia Fusion 1.5 application, loaded from the player's own files.
 * Nothing of the game is compiled into this program: objects, levels and events are all read at start-up. */
#ifndef MMF_H
#define MMF_H

#include <stddef.h>
#include <stdint.h>

#define MAX_OBJECTS 1024
#define MAX_IMAGES 2048
#define MAX_FRAMES 40
#define MAX_FONTS 16
#define MAX_SOUNDS 64
#define MAX_GLOBALS 32
#define MAX_MUSIC 8
#define MAX_PARAS 4
#define NALT 26

enum { OT_QUICKBACK = 0, OT_BACKDROP = 1, OT_ACTIVE = 2, OT_STRING = 3, OT_LIVES = 6, OT_COUNTER = 7, OT_RTF = 8,
       OT_EXT = 32 };
/* extension kinds, found by the 4-byte tag in the object definition */
enum { EXT_NONE, EXT_PARSER, EXT_MIXER, EXT_STORE, EXT_DMC, EXT_INI, EXT_PLUGIN, EXT_BUTTON, EXT_EDIT };

typedef struct {
    int w, h, hx, hy, ax, ay;
    int opaque;        /* no see-through pixel: rows can be copied whole */
    uint16_t* px;      /* RGB565, w*h */
    uint8_t* mask;     /* 1 = not the transparent colour (black) */
    /* the same shape in two quicker forms, made when the image is read */
    uint32_t* bits;    /* one bit per pixel, BITWORDS(w) words per row: for collision tests */
    uint32_t* run_row; /* unless opaque: row y's solid stretches are runs[run_row[y] .. run_row[y + 1]) */
    struct Run { uint16_t x, len; }* runs;                              /* for drawing */
} Image;

#define BITWORDS(w) (((w) + 31) >> 5)

typedef struct { int min, max, repeat, back, nframes; const uint16_t* frames; } AnimDir;
typedef struct { AnimDir* dir[32]; } Anim;

typedef struct { int speed, dir, dx, dy, cs, sn, length, pause; } PathStep;
typedef struct {
    int present, player, type, moving;
    uint32_t dirs;
    int speed;
    int path_min, path_max, loop, reposition, reverse, nsteps;
    PathStep* steps;
} Movement;

typedef struct {
    int used, id, type, ext;
    char name[40];
    int ink, inkflags, inkamount;
    /* backdrops and quick backdrops */
    int obstacle, colmode, w, h, shape, fill, image;
    uint32_t color1;
    /* common objects */
    int oeflags, flags;
    int global;                             /* a counter that keeps its value from frame to frame */
    int nqual, qual[8];
    int nanims;
    Anim** anims;
    Movement mv;
    int initial, minimum, maximum, display;
    int ndigits;
    uint16_t digits[16];
    uint32_t text_color;
    int text_font;                          /* font bank handle of that paragraph */
    int text_flags;                         /* 1 centred, 2 right, 4 middle, 8 bottom */
    const char* text;                       /* first paragraph of a String object */
    uint32_t bar_color;
    int bar_reverse;                        /* bar counters: shrink towards the right/bottom instead */
    int nparas;                             /* a String object's paragraphs */
    const char* para[MAX_PARAS];
    uint32_t para_color[MAX_PARAS];
} Object;

/* expression compiled to postfix */
enum { X_INT, X_DBL, X_STR, X_OP, X_RANDOM, X_TOSTR, X_SIN, X_COS, X_SYS, X_OBJ, X_FN };   /* X_FN: Int, Abs, Ceil, Floor, Min, Max (n = its number) */
typedef struct {
    uint8_t kind;
    int8_t t;          /* ACE family / object type */
    uint8_t n;         /* expression number (or operator) */
    uint16_t obj;
    uint16_t extra;
    int i;
    double d;
    const char* s;
} XOp;
typedef struct { int n; XOp* op; int8_t simple; } Expr;      /* simple: only whole numbers, + - * / mod and object values (-1: not worked out yet) */

typedef struct {
    int parent, pflags, x, y, dir, ptype;
} Position;

typedef struct {
    int type;
    int cmp;
    Expr expr;
    int value;          /* short / key / index / frame item / time ms / sample handle */
    uint32_t mask;      /* direction bits */
    int obj, otype;     /* object reference or created object */
    Position pos;
    int zone[4];
    int ink, inkarg;
    int gflags, gid;
} Param;

typedef struct {
    int8_t t, n;
    int8_t edge;                /* "upon collision": true only on the tick the contact starts */
    int8_t shared;              /* "overlaps another object": do both sides name a common type? -1 = not worked out yet */
    uint16_t obj;
    int flags, flags2;
    int np;
    Param* p;
    unsigned timer_serial; int timer_left;   /* "every N ms": the frame it belongs to and the time still to count */
} Ace;

typedef struct Row {
    int program;
    int line;                  /* the event's number in the editor, for finding it in the listing */
    int ncond, nact;
    Ace* cond;
    Ace* act;
    int notalways;
    int start;                 /* a "start of frame" row: runs before all other rows on the first tick */
    const char* loop;          /* "On loop" rows only run when that loop runs */
    int group_id;              /* >= 0 on a group-start row */
    int group_inactive;        /* starts disabled */
    int group_end;             /* index of the matching group-end row */
    int parent_group;          /* index of the enclosing group-start row, -1 = none */
} Row;

typedef struct { int iid, obj, x, y, link; } Placed;

typedef struct {
    char name[48];
    int w, h, flags;
    uint32_t bg;
    int nplaced;
    Placed* placed;
    int nrows;
    Row* rows;
} Frame;

typedef struct { int rate, channels, frames; int16_t* pcm; char name[24]; } Sound;

typedef struct { uint8_t* data; long len; } Music;      /* a MIDI file */

typedef struct {
    int win_w, win_h, lives;
    int font_face[MAX_FONTS];               /* which baked face stands for each of the game's fonts */
    int nframes;
    Frame frame[MAX_FRAMES];
    Object obj[MAX_OBJECTS];
    Image img[MAX_IMAGES];
    Sound snd[MAX_SOUNDS];
    int nitems;
    uint16_t item_frame[64];
    Music mus[MAX_MUSIC];
} App;

extern App A;

/* load.c: reads minigolf.zip, the installer in it, or the installed golf.exe in <dir>. Returns 0, or -1 with a message. */
int app_load(const char* dir, char* err, size_t errlen);

#endif
