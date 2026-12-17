/* The "associative array" extension (the game keeps health, money and abilities in it), its save files and the
 * file-exists test. Saves are written in this port's own plain-text format into the save folder; the files in
 * gamedata are never touched. */
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_KEYS 512
typedef struct { char key[64]; Value v; } Entry;
static Entry tab[MAX_KEYS];
static int nkeys;
static char savedir[900] = ".";

static Entry* find(const char* key, int add) {
    int i;
    for (i = 0; i < nkeys; i++) if (!strcmp(tab[i].key, key)) return &tab[i];
    if (!add || nkeys >= MAX_KEYS) return NULL;
    memset(&tab[nkeys], 0, sizeof(Entry));
    snprintf(tab[nkeys].key, sizeof tab[nkeys].key, "%s", key);
    return &tab[nkeys++];
}

void arr_set(const char* key, const Value* v) {
    Entry* e;
    e = find(key, 1);
    if (e) e->v = *v;
}

Value arr_get(const char* key) {
    Value zero;
    Entry* e = find(key, 0);
    if (e) return e->v;
    memset(&zero, 0, sizeof zero);
    return zero;
}

void arr_add(const char* key, int n) {
    Entry* e;
    e = find(key, 1);
    if (!e) return;
    if (e->v.is_str) { e->v.i = atoi(e->v.s); e->v.is_str = 0; }
    e->v.i += n;
}

void arr_clear(void) { nkeys = 0; }

void save_set_dir(const char* dir) {
    snprintf(savedir, sizeof savedir, "%s", dir);
    mkdir(savedir, 0777);
}

/* the game names its files itself; only plain names are accepted */
static int save_path(const char* name, char* out, size_t n) {
    if (!name[0] || strchr(name, '/') || strchr(name, '\\') || name[0] == '.') return 0;
    snprintf(out, n, "%s/%.40s.sav", savedir, name);
    return 1;
}

int save_exists(const char* name) {
    char p[1024];
    struct stat st;
    return save_path(name, p, sizeof p) && stat(p, &st) == 0;
}

int arr_save(const char* name) {
    char p[1024], tmp[1040];
    FILE* f;
    int i, ok;
    if (!save_path(name, p, sizeof p)) return -1;
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    f = fopen(tmp, "wb");
    if (!f) { fprintf(stderr, "minigolf: cannot write %s\n", tmp); return -1; }
    fprintf(f, "minigolfsave 1\n");
    for (i = 0; i < nkeys; i++) {
        if (tab[i].v.is_str) fprintf(f, "s\t%s\t%s\n", tab[i].key, tab[i].v.s);
        else fprintf(f, "i\t%s\t%d\n", tab[i].key, tab[i].v.i);
    }
    ok = fflush(f) == 0;
    if (ok) fsync(fileno(f));                   /* the handheld may be switched off right after saving */
    ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(tmp, p) == 0;
    fprintf(stderr, "minigolf: save %s %s\n", p, ok ? "written" : "FAILED");
    return ok ? 0 : -1;
}

int arr_load(const char* name) {
    char p[1024], line[200];
    FILE* f;
    if (!save_path(name, p, sizeof p)) return -1;
    f = fopen(p, "rb");
    if (!f) return -1;
    if (!fgets(line, sizeof line, f) || strncmp(line, "minigolfsave 1", 11)) { fclose(f); return -1; }
    arr_clear();
    while (fgets(line, sizeof line, f)) {
        char *key, *val;
        Value v;
        line[strcspn(line, "\r\n")] = 0;
        if (strlen(line) < 3 || line[1] != '\t') continue;
        key = line + 2;
        val = strchr(key, '\t');
        if (!val) continue;
        *val++ = 0;
        memset(&v, 0, sizeof v);
        if (line[0] == 's') { v.is_str = 1; snprintf(v.s, sizeof v.s, "%.63s", val); }
        else v.i = atoi(val);
        arr_set(key, &v);
    }
    fclose(f);
    return 0;
}
