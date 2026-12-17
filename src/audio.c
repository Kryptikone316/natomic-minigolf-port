/* Sound effects (the game's own PCM samples, resampled once to 48 kHz stereo) and its XM soundtrack through
 * jar_xm (WTFPL, derived from libxm). */
#include "game.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdbool.h>
#include <math.h>
#define JAR_XM_IMPLEMENTATION
#include "../third_party/jar_xm.h"

#define RATE 48000
#define MUSIC_GAIN 0.7f
#define SFX_GAIN 0.9f

static short* pcm[MAX_SOUNDS];
static int sounds_on = 1, music_on = 1;
static float volume = 1.0f;

void audio_set(int sounds, int music, int percent) {
    sounds_on = sounds; music_on = music;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    volume = (float)(percent * percent) / 10000.0f;     /* squared: the steps then sound about evenly spaced */
}

void audio_init(void) {
    int i;
    for (i = 0; i < MAX_SOUNDS && i < PLAT_NSND; i++) {
        const Sound* s = &A.snd[i];
        long n, k;
        if (!s->pcm || s->frames <= 0) continue;
        n = (long)((long long)s->frames * RATE / s->rate);
        if (n < 1) continue;
        pcm[i] = malloc((size_t)n * 4);
        if (!pcm[i]) continue;
        for (k = 0; k < n; k++) {
            double pos = (double)k * s->rate / RATE, f;
            long i0 = (long)pos, i1;
            int c;
            if (i0 >= s->frames) i0 = s->frames - 1;
            i1 = i0 + 1 < s->frames ? i0 + 1 : i0;
            f = pos - (double)i0;
            for (c = 0; c < 2; c++) {
                int ch = s->channels == 1 ? 0 : c;
                double a = s->pcm[i0 * s->channels + ch], b = s->pcm[i1 * s->channels + ch];
                pcm[i][k * 2 + c] = (short)(a + (b - a) * f);
            }
        }
        plat_snd_set(i, pcm[i], (int)n);
    }
}

static unsigned long long play_end[MAX_SOUNDS];          /* game time (ms) at which each sample stops */
static unsigned long long game_ms(void) { return (unsigned long long)plat_frame() * (1000 / TICK_HZ); }

void sound_play(int id) {
    if (id >= 0 && id < MAX_SOUNDS && id < PLAT_NSND && pcm[id]) {
        /* "playing" is a matter of the game's clock, so that it reads the same with the sound off */
        play_end[id] = game_ms() + (unsigned long long)A.snd[id].frames * 1000 / (A.snd[id].rate > 0 ? A.snd[id].rate : 1);
        if (sounds_on && volume > 0) plat_snd_play(id, SFX_GAIN * volume);
    }
}

void sound_stop_all(void) {
    memset(play_end, 0, sizeof play_end);
    plat_snd_stop_all();
}

int sound_playing(int id) { return id >= 0 && id < MAX_SOUNDS && play_end[id] > game_ms(); }

static jar_xm_context_t* ctx;
static const NamedFile* loaded;
static int playing;

/* The handheld has one processor core, so mixing the music takes its time straight from the game. "Light" mixes at
 * half the rate (half the work) and fills in every other sample half way between its neighbours; only the music
 * loses some of its highest notes. */
static int mix_step = 1;                 /* 1 = mixed at the output rate, 2 = light */
static short last_left, last_right;      /* light: the newest mixed sample, which the next in-between needs */
static short spare[2];                   /* light: a sample made but not yet asked for */
static int have_spare;

void music_set_light(int on) { mix_step = on ? 2 : 1; }

static short to_s16(float x) {
    float v = x * MUSIC_GAIN * 32767.0f;
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32768.0f) v = -32768.0f;
    return (short)v;
}

static void mix(short* dst, int frames) {
    static float buf[1024 * 2];
    int done = 0, i;
    if (mix_step == 2 && have_spare && frames > 0) { dst[0] = spare[0]; dst[1] = spare[1]; have_spare = 0; done = 1; }
    while (done < frames) {
        int want = frames - done, n = (want + mix_step - 1) / mix_step;
        if (n > 1024) n = 1024;
        jar_xm_generate_samples(ctx, buf, (size_t)n);
        for (i = 0; i < n; i++) {
            short l = to_s16(buf[2 * i]), r = to_s16(buf[2 * i + 1]);
            if (mix_step == 2) {
                dst[done * 2] = (short)((last_left + l) / 2); dst[done * 2 + 1] = (short)((last_right + r) / 2);
                done++;
                last_left = l; last_right = r;
                if (done == frames) { spare[0] = l; spare[1] = r; have_spare = 1; break; }
            }
            dst[done * 2] = l; dst[done * 2 + 1] = r;
            done++;
        }
    }
}

static int music_fill(void* ud, short* dst, int frames) {
    unsigned long long t0 = plat_thread_us();
    (void)ud;
    mix(dst, frames);
    plat_perf_music((unsigned)(plat_thread_us() - t0));
    return frames;
}

void music_stop(void) {
    plat_stream_stop();
    if (ctx) { jar_xm_free_context(ctx); ctx = NULL; }
    playing = 0;
}

void music_load(const char* name) {
    const NamedFile* f = app_file(name);
    if (f && f == loaded) return;
    music_stop();
    loaded = f;
    if (!f) fprintf(stderr, "minigolf: music file \"%s\" is missing\n", name);
}

void music_play(void) {
    if (!music_on || volume <= 0 || playing || !loaded || !plat_stream_ok()) return;   /* silent music is not mixed */
    if (jar_xm_create_context_safe(&ctx, (const char*)loaded->data, (size_t)loaded->len, RATE / mix_step) != 0) {
        ctx = NULL;
        fprintf(stderr, "minigolf: music \"%s\" could not be read\n", loaded->name);
        return;
    }
    last_left = last_right = 0; have_spare = 0;
    playing = plat_stream_start(music_fill, NULL, RATE, volume);
    if (!playing) { jar_xm_free_context(ctx); ctx = NULL; }
}
