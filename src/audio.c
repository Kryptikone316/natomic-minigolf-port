/* Sound effects (the game's own PCM samples, resampled once to 48 kHz stereo) and its MIDI tunes, played by
 * TinySoundFont (MIT) with the General MIDI SoundFont soundfont.sf2 that lies beside the program. */
#include "game.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define TSF_IMPLEMENTATION
#define TSF_NO_STDIO
#include "../third_party/tsf.h"
#define TML_IMPLEMENTATION
#define TML_NO_STDIO
#include "../third_party/tml.h"

#define RATE 48000
#define MUSIC_GAIN 1.0f      /* the tunes peak about 2 dB under full scale with the synth at -9 dB */
#define MUSIC_RATE 32000
#define MUSIC_VOICES 40
#define SFX_GAIN 0.9f

static short* pcm[MAX_SOUNDS];
static int sounds_on = 1, music_on = 1;
static float volume = 1.0f;
static int audible;                                          /* the tune is being mixed */

static void soundfont_load(void);
static void stream_update(void);
void audio_set(int sounds, int music, int percent) {
    sounds_on = sounds; music_on = music;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    volume = (float)(percent * percent) / 10000.0f;     /* squared: the steps then sound about evenly spaced */
    stream_update();
}

char audio_music_dir[900] = "gamedata";

void audio_init(void) {
    int i;
    soundfont_load();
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

static tsf* synth;
static tml_message* song;                    /* the parsed tune */
static const tml_message* cursor;            /* next event, read by the audio thread */
static unsigned long long at_frame;          /* rendered so far */
static int plays_left, current = -1;

static void midi_event(const tml_message* m) {
    switch (m->type) {
    case TML_PROGRAM_CHANGE: tsf_channel_set_presetnumber(synth, m->channel, m->program, m->channel == 9); break;
    case TML_NOTE_ON: tsf_channel_note_on(synth, m->channel, m->key, m->velocity / 127.0f); break;
    case TML_NOTE_OFF: tsf_channel_note_off(synth, m->channel, m->key); break;
    case TML_PITCH_BEND: tsf_channel_set_pitchwheel(synth, m->channel, m->pitch_bend); break;
    case TML_CONTROL_CHANGE: tsf_channel_midi_control(synth, m->channel, m->control, m->control_value); break;
    default: break;
    }
}

static void synth_reset(void) {
    int c;
    tsf_reset(synth);
    for (c = 0; c < 16; c++) { tsf_channel_set_presetnumber(synth, c, 0, c == 9); tsf_channel_midi_control(synth, c, 7, 100); }
}

/* runs on the audio thread */
static int music_fill(void* ud, short* dst, int frames) {
    unsigned long long t0 = plat_thread_us();
    int done = 0;
    (void)ud;
    while (done < frames) {
        int n = frames - done;
        unsigned msec = (unsigned)(at_frame * 1000 / MUSIC_RATE);
        while (cursor && cursor->time <= msec) { midi_event(cursor); cursor = cursor->next; }
        if (!cursor) {
            if (--plays_left > 0) { synth_reset(); cursor = song; at_frame = 0; continue; }
            break;                                     /* the tune is over */
        }
        if (n > 256) n = 256;
        tsf_render_short(synth, dst + done * 2, n, 0);
        done += n; at_frame += n;
    }
    plat_perf_music((unsigned)(plat_thread_us() - t0));
    return done;
}

static void soundfont_load(void) {
    const char* path = "soundfont.sf2";
    FILE* f;
    long n;
    void* b = NULL;
#ifdef MINIGOLF_TEST
    if (getenv("MINIGOLF_SF2")) path = getenv("MINIGOLF_SF2");
#endif
    f = fopen(path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n > 0 && (b = malloc((size_t)n)) && fread(b, 1, (size_t)n, f) == (size_t)n) synth = tsf_load_memory(b, (int)n);
        free(b); fclose(f);
    }
    if (!synth) { fprintf(stderr, "minigolf: %s is missing or unreadable: no music\n", path); return; }
    tsf_set_output(synth, TSF_STEREO_INTERLEAVED, MUSIC_RATE, -9.0f);
    tsf_set_max_voices(synth, MUSIC_VOICES);          /* so that the audio thread never allocates for a voice */
}

static float music_gain(void) { return MUSIC_GAIN * volume; }

void music_stop(void) {
    plat_stream_stop();
    audible = 0;
    if (song) { tml_free(song); song = NULL; cursor = NULL; }
    current = -1;
}

/* A tune is kept while the music is switched off (and not mixed then), so that switching it on brings it back. */
static void stream_update(void) {
    int want = song && synth && music_on && volume > 0 && plat_stream_ok();
    if (want && !audible) audible = plat_stream_start(music_fill, NULL, MUSIC_RATE, music_gain());
    else if (!want && audible) { plat_stream_stop(); audible = 0; }
    else if (audible) plat_stream_gain(music_gain());
}

static void start(const void* data, long len, int loops, int id) {
    music_stop();
    song = tml_load_memory(data, (int)len);
    if (!song) { fprintf(stderr, "minigolf: a tune could not be read\n"); return; }
    if (synth) synth_reset();
    cursor = song; at_frame = 0; plays_left = loops > 0 ? loops : 1;
    current = id;
    stream_update();
}

void music_play(int handle, int loops) {
    if (handle < 0 || handle >= MAX_MUSIC || !A.mus[handle].data) return;
    start(A.mus[handle].data, A.mus[handle].len, loops, handle);
}

void music_play_file(const char* path) {
    FILE* f;
    long n;
    void* b = NULL;
    const char* base = strrchr(path, '\\');
    char name[1024];
    snprintf(name, sizeof name, "%s/%.100s", audio_music_dir, base ? base + 1 : path);
    f = fopen(name, "rb");
    if (!f) return;                                  /* the game's download does not come with it */
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n > 0 && n < (4 << 20) && (b = malloc((size_t)n)) && fread(b, 1, (size_t)n, f) == (size_t)n) start(b, n, 1000000, MAX_MUSIC);
    free(b); fclose(f);
}
