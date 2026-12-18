/* The pad, seen by the game as the keyboard it was written for: the arrow keys, space, comma and full stop. */
#include "game.h"
#include "plat.h"
#include <string.h>

static uint8_t now[256], before[256];
static int menu_mode;

void input_reset(void) {                          /* a new game: nothing is held, nothing was */
    memset(now, 0, sizeof now); memset(before, 0, sizeof before);
}

void input_set_menu(int on) { menu_mode = on; }

void input_update(unsigned pad) {
    memcpy(before, now, sizeof now);
    memset(now, 0, sizeof now);
    if (pad & B_LEFT) now[0x25] = 1;
    if (pad & B_UP) now[0x26] = 1;
    if (pad & B_RIGHT) now[0x27] = 1;
    if (pad & B_DOWN) now[0x28] = 1;
    if (pad & (B_A | B_B)) now[0x20] = 1;            /* space: hit the ball, choose, next tutorial line */
    if (pad & B_L1) now[0xbc] = 1;                   /* , and . : the power a little at a time */
    if (pad & B_R1) now[0xbe] = 1;
    if (menu_mode && (pad & B_START)) now[0x20] = 1;  /* on the title START chooses too (in a hole it pauses) */
}

int key_down(int vk) { return vk >= 0 && vk < 256 && now[vk]; }
int key_pressed(int vk) { return vk >= 0 && vk < 256 && now[vk] && !before[vk]; }
