/* The player's settings: config.txt beside the program. One "name = value" a line, "#" starts a comment, anything not
 * understood is ignored, and without the file everything is as normal. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "game.h"

static void defaults(Config* c) {
    c->sounds = 1; c->music = 1; c->volume = 100;
}

static void bad_value(const char* name, const char* value, const char* wanted) {
    fprintf(stderr, "minigolf: config.txt: %s is %s, not \"%s\"\n", name, wanted, value);
}

static int on_off(const char* name, const char* value, int* out) {
    if (!strcmp(value, "on")) *out = 1;
    else if (!strcmp(value, "off")) *out = 0;
    else { bad_value(name, value, "on or off"); return 0; }
    return 1;
}

static int number(const char* name, const char* value, int lo, int hi, int* out) {
    char* end;
    long v = strtol(value, &end, 10);
    if (end == value || (*end && strcmp(end, "%"))) { bad_value(name, value, "a number"); return 0; }
    *out = v < lo ? lo : v > hi ? hi : (int)v;
    return 1;
}

void config_load(const char* path, Config* c) {
    FILE* f = fopen(path, "r");
    char line[256];
    defaults(c);
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        char name[64], value[64];
        char* p;
        if ((p = strchr(line, '#')) != NULL) *p = 0;
        for (p = line; *p; p++) *p = (char)(*p == '=' ? ' ' : tolower((unsigned char)*p));
        if (sscanf(line, "%63s %63s", name, value) != 2) continue;
        if (!strcmp(name, "sounds")) on_off(name, value, &c->sounds);
        else if (!strcmp(name, "music")) on_off(name, value, &c->music);
        else if (!strcmp(name, "volume")) number(name, value, 0, 100, &c->volume);
    }
    fclose(f);
}

int config_save(const char* path, const Config* c) {
    char tmp[1100];
    FILE* f;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "# Mini Golf: settings. The Options screen changes these (and rewrites this file); they can also be edited by hand.\n"
               "# Delete the file to get the normal settings back.\n\n"
               "sounds = %s\nmusic = %s\nvolume = %d\n",
            c->sounds ? "on" : "off", c->music ? "on" : "off", c->volume);
    if (fclose(f)) { remove(tmp); return -1; }
    return rename(tmp, path);
}
