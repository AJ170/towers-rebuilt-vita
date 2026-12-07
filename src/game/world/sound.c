/* Sound effects, the game side - see sound.h.
 *
 * Arithmetic as on the Xbox: distances and dot products are SSE single precision ((x*x + y*y)
 * + z*z, sqrtss), the rest x87 (double here), rounded to a float only where the Xbox stores one.
 * Levels are 1/100 dB: log10(gain) x 2000 by fldlg2 / fyl2x, cut towards zero (__ftol2);
 * a gain of 1e-5 or less is -6400.
 *
 * Quirks kept: a voice whose wave is not in the bank is put back in the pool at once, but
 * playSfx still gives it a handle (so isSfxPlaying says yes until the next tick); a hardware
 * status of 2 (DirectSound's "playing" with flags 0x444) counts as finished in the tick's check;
 * the free-voice list is only good once per frame: each playSfx takes the next pool entry,
 * whether or not something has played on it since, until the tick puts the finished ones back.
 */
#include "sound.h"
#include "blast.h"
#include "gameobj.h"
#include "machine.h"
#include "music.h"
#include "actor.h"
#include "collision.h"
#include "service.h"
#include "platform.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef double D;

Sound sound;
SoundHooks sound_hooks;
SoundOut sound_out = { plat_sfx_play, plat_sfx_set_level, plat_sfx_stop, plat_sfx_status, plat_sfx_pause, plat_sound_echo };
int32_t bard_state[4];
int sound_last_id;

/* ---- maths ---------------------------------------------------------------------------- */

static float sse_dot3(const float a[4], const float b[4])
{
    volatile float x = a[0] * b[0], y = a[1] * b[1], z = a[2] * b[2];
    volatile float s = x + y;
    s = s + z;
    return s;
}

/* 0x61fb0 */
static float dist3(const float a[4], const float b[4])
{
    float d[4];
    for (int i = 0; i < 4; i++) d[i] = (float)((D)b[i] - a[i]);
    return sqrtf(sse_dot3(d, d));
}

/* (port) How far a sound is from the player: with more heroes than one (Versus, co-op) from the nearest of them - the game
   fades a sound by its distance from the one player, and a match is all over the arena. */
float sound_ears[3][4];
int sound_ears_n;
static float ear_dist(const float pos[4])
{
    float d = dist3(pos, sound.player_pos);
    for (int i = 0; i < sound_ears_n && i < 3; i++) {
        const float e = dist3(pos, sound_ears[i]);
        if (e < d) d = e;
    }
    return d;
}

/* ClVector::normalize 0xff0c2 (xyz; left alone when its length is within 1e-5 of 1) */
static void normalize3(float v[4])
{
    float l2 = sse_dot3(v, v);
    D diff = (D)l2 - 1.0;
    if ((D)-1e-5f <= diff && diff <= (D)1e-5f) return;
    if ((D)l2 > (D)1e-10f) {
        float r0 = (float)sqrt((D)l2);
        D r = 1.0 / (D)r0;
        float rf = (float)r;
        float z = (float)(r * v[2]);    /* the z lane keeps the unrounded reciprocal */
        float y = (float)((D)rf * v[1]);
        float x = (float)((D)rf * v[0]);
        v[0] = x;
        v[1] = y;
        v[2] = z;
    } else {
        v[0] = v[1] = v[2] = 0.0f;
    }
}

/* the level of a gain: 0xe9840 (and the same steps inside 0xe9870) */
static int32_t level_of(float x)
{
    if (!((D)x > (D)1e-5f)) return -6400;
    D v = 0.30102999566398119521 * log2((D)x) * (D)sound.mb_per_decade;
    return (int32_t)(int64_t)v;
}

/* ---- calc3dParams, the speaker levels ------------------------------------------------- */

void sound_calc3d(const float pos[4], float volume, float dropoff, float *gain, float *pan_x,
                  float *pan_y)                                              /* 0xe9660 */
{
    Sound *s = &sound;
    float d = ear_dist(pos);
    *gain = volume;
    if ((D)d > (D)dropoff) {
        D e = (D)d / (D)dropoff - 1.0;
        D p = pow(2.0, e);
        *gain = (float)(1.0 / p * (D)volume);
    }
    float rel[4] = { (float)((D)pos[0] - s->listener_pos[0]), (float)((D)pos[1] - s->listener_pos[1]),
                     0.0f, (float)((D)pos[3] - s->listener_pos[3]) };
    normalize3(rel);
    float right[4] = { s->listener_dir[1], -s->listener_dir[0], 0.0f, 1.0f };
    normalize3(right);
    *pan_x = sse_dot3(right, rel);
    *pan_y = sse_dot3(s->listener_dir, rel);
    float a[4] = { s->listener_pos[0], s->listener_pos[1], 0.0f, s->listener_pos[3] };
    float b[4] = { pos[0], pos[1], 0.0f, pos[3] };
    float d2 = dist3(a, b);
    if ((D)d2 < (D)50.0f) {              /* close by: towards the middle */
        D k = 1.0 - (D)d2 / 50.0;
        *pan_x = (float)(-(k * *pan_x) + *pan_x);
        *pan_y = (float)(-(k * *pan_y) + *pan_y);
    }
}

/* 0xe95c0: the four gains, equal-power in both directions */
static void speaker_gains(float g, float pan_x, float pan_y, int mono_rear, float out[4])
{
    D a = (D)pan_x * 0.5;
    float b = (float)((D)pan_y * 0.5);
    float s1 = (float)sqrt(0.5 - a);
    D s2 = sqrt(a + 0.5);
    D s3 = sqrt(0.5 - (D)b);
    D s4 = sqrt((D)b + 0.5);
    if (!mono_rear && sound.rear_quiet) s3 = s4 = 1.0;
    out[0] = (float)((D)s1 * s4 * g);    /* front left */
    out[1] = (float)(s4 * s2 * g);       /* front right */
    out[2] = (float)((D)s1 * s3 * g);    /* rear left */
    out[3] = (float)(s3 * s2 * g);       /* rear right */
}

void sound_levels(float gain, float pan_x, float pan_y, int mono_rear, int32_t level[4]) /* 0xe9870 */
{
    float g[4];
    speaker_gains(gain, pan_x, pan_y, mono_rear, g);
    if (sound.output_mode != 2) {        /* stereo: the rear speakers are off */
        level[0] = level_of(g[0]);
        level[1] = level_of(g[1]);
        level[2] = level[3] = -6400;
        return;
    }
    if (!mono_rear && sound.rear_quiet && (D)pan_y < 0.0) {
        for (int i = 0; i < 4; i++) level[i] = level_of((float)((D)sound.rear_factor * g[i]));
        return;
    }
    for (int i = 0; i < 4; i++) level[i] = level_of(g[i]);
}

/* ---- the echo ---------------------------------------------------------------------------- */

PlatEcho sound_echoes[SND_ECHOES];

void sound_set_dfx(int index, float level)                                /* 0xeafe0 */
{
    Sound *s = &sound;
    s->echo_level = level;
    s->echo = (D)s->master <= (D)0.12f ? 0.0f : level;
    s->echo_index = index;
    /* (an index past the list: the Xbox reads the next table and crashes) */
    if (index >= 0 && index < SND_ECHOES && sound_out.echo) sound_out.echo(&sound_echoes[index]);
}

/* the fifth speaker level (DirectSound's mix bin 10, the I3DL2 effect): the quieter of the two
 * front levels, down by master x the echo's level */
void sound_echo_send(int32_t lv[5])
{
    D x = (D)sound.master * sound.echo;
    int32_t e = -6400;
    if (x > (D)1e-5f) e = (int32_t)(int64_t)(0.30102999566398119521 * log2(x) * (D)sound.mb_per_decade);
    e += lv[1] < lv[0] ? lv[1] : lv[0];
    lv[4] = e < -10000 ? -10000 : e;
}

/* ---- the voice pool, the distance list -------------------------------------------------- */

static void pool_release(SndHw *h)                                     /* 0xeb630 / 0xec880 */
{
    Sound *s = &sound;
    if (!h || !s->busy) return;
    s->busy--;
    SndHw *last = s->pool[s->busy];
    if (h != last) {
        s->pool[h->slot] = last;
        last->slot = h->slot;
        s->pool[s->busy] = h;
        h->slot = s->busy;
    }
}

static SndHw *hw_of(int voice)
{
    for (int i = 0; i < SND_VOICES; i++)
        if (sound.pool[i]->index == voice) return sound.pool[i];
    return NULL;
}

/* ClLinkedList::removeElement 0xd0ab0 */
static void list_remove(SndVoice *e)
{
    Sound *s = &sound;
    SndVoice *n = e->next, *p = e->prev;
    if (!n) {
        if (p) { p->next = NULL; s->list.tail = p; }
        else s->list.tail = s->list.head = NULL;
    } else if (p) {
        n->prev = p;
        p->next = n;
    } else {
        n->prev = NULL;
        s->list.head = n;
    }
    s->list.count--;
    e->next = e->prev = NULL;
    e->in_list = 0;
}

static void list_push_back(SndVoice *e)                                   /* 0xd09d0 */
{
    Sound *s = &sound;
    e->in_list = 1;
    e->next = NULL;
    if (s->list.count++) {
        e->prev = s->list.tail;
        s->list.tail->next = e;
        s->list.tail = e;
    } else {
        e->prev = NULL;
        s->list.head = s->list.tail = e;
    }
}

static void list_push_front(SndVoice *e)                                  /* 0xd0a10 */
{
    Sound *s = &sound;
    e->in_list = 1;
    e->prev = NULL;
    if (s->list.count++) {
        e->next = s->list.head;
        s->list.head->prev = e;
        s->list.head = e;
    } else {
        e->next = NULL;
        s->list.tail = s->list.head = e;
    }
}

static void list_insert_before(SndVoice *e, SndVoice *at)                 /* 0xd0a50 */
{
    Sound *s = &sound;
    e->in_list = 1;
    if (s->list.head != at) {
        SndVoice *p = at->prev;
        p->next = e;
        e->prev = p;
        e->next = at;
        at->prev = e;
        s->list.count++;
        return;
    }
    list_push_front(e);
}

/* 0xec5e0: the voice's wave stops */
static int sound_log = -1;              /* (tests: LOTR_SOUND_LOG=1: every effect's start, and the stop of those that loop) */
static int looping[64];
static void log_stop(int voice) { if (sound_log > 0 && voice >= 0 && voice < 64 && looping[voice]) { plat_log(PLAT_LOG_INFO, "SOUND stop %d (voice %d)", looping[voice] - 1, voice); looping[voice] = 0; } }
static void hw_stop(int voice)
{
    SndHw *h = hw_of(voice);
    if (!h) return;
    log_stop(voice);
    h->wave = -1;
    if (sound_out.stop) sound_out.stop(voice);
}

static int hw_status(int voice)
{
    return sound_out.status ? sound_out.status(voice) : 0;
}

/* 0xec520 */
static int hw_sounding(int voice)
{
    if (!hw_of(voice)) return 0;
    int st = hw_status(voice);
    return (st & 4) ? 1 : (st & 1);
}

int sound_free_voice(const float pos[4])                                 /* 0xecae0 */
{
    Sound *s = &sound;
    if (s->busy < s->total) {
        SndHw *h = s->pool[s->busy++];
        if (h && h->index >= 0) return h->index;
    }
    float d = ear_dist(pos);
    for (SndVoice *e = s->list.head; e; e = e->next)
        if ((D)d < (D)e->dist) {          /* the farthest voice that is farther than this */
            list_remove(e);
            hw_stop(e->index);
            e->uid = 0;
            return e->index;
        }
    return -1;
}

static uint32_t new_uid(int voice, int second)                           /* 0xe9ae0 */
{
    Sound *s = &sound;
    if ((uint32_t)voice >= 0x30 || (second != 0x3f && (uint32_t)second >= 0x30)) return 0;
    uint32_t c = s->uid_next++;
    if (s->uid_next > 0xfffff) s->uid_next = s->uid_start;
    return (c << 6 | (uint32_t)second) << 6 | (uint32_t)voice;
}

int sound_bank_find(int id)                                               /* 0xeaa30 */
{
    Sound *s = &sound;
    if (id < 0) return -1;
    for (int32_t k = 0; (uint32_t)k < (uint32_t)s->bank_count; k++)
        if (s->bank_ids[2 * k] == id) return (uint32_t)k < (uint32_t)s->bank_waves ? k : -1;
    return -1;
}

int sound_bank_set(const uint8_t *tbl, uint32_t len, int waves)
{
    Sound *s = &sound;
    uint32_t magic, n;
    if (!tbl || len < 8) return 0;
    memcpy(&magic, tbl, 4);
    memcpy(&n, tbl + 4, 4);
    if (magic != 0xdeadbeefu || 8 + 8ull * n > len) return 0;
    s->bank_ids = (const int32_t *)(const void *)(tbl + 8);
    s->bank_count = (int32_t)n;
    s->bank_waves = waves;
    return 1;
}

/* 0xec620: start the wave on the voice. Not in the bank: the voice goes back to the pool.
 * The levels go to the platform clamped to -10000..0 as DirectSound wants them. */
int (*sound_swap)(int id, float *pitch);
static void hw_start(int id, int voice, const int32_t lv[4], float pitch, int loop)
{
    Sound *s = &sound;
    SndHw *h = hw_of(voice);
    if (!h) return;                       /* (the Xbox would read the entry before the pool) */
    int wave = sound_swap ? sound_swap(id, &pitch) : -1;   /* (the port's: an extra hero's voice) */
    if (wave < 0) wave = sound_bank_find(id);
    if (wave < 0) {
        s->voice[h->index].uid = 0;
        pool_release(h);
        return;
    }
    h->wave = wave;
    if (sound_log < 0) sound_log = getenv("LOTR_SOUND_LOG") != NULL;
    if (sound_log) {
        plat_log(PLAT_LOG_INFO, "SOUND %s %d (voice %d, wave %d, level %d %d, pitch %.2f)%s", loop ? "LOOP" : "play", id, voice, wave, (int)lv[0], (int)lv[1], (double)pitch, sound_skipping ? " while skipping" : "");
        if (voice >= 0 && voice < 64) looping[voice] = loop ? id + 1 : 0;
    }
    int32_t c[5];
    for (int i = 0; i < 4; i++) c[i] = lv[i] > 0 ? 0 : lv[i] < -10000 ? -10000 : lv[i];
    sound_echo_send(c);
    if (sound_out.play) sound_out.play(voice, wave, c, pitch, loop);
}

/* 0xec590: the voice stops and goes back to the pool */
static void hw_release(int voice)
{
    SndHw *h = hw_of(voice);
    if (!h) return;                       /* (the Xbox would use the entry before the pool) */
    log_stop(voice);
    h->wave = -1;
    if (sound_out.stop) sound_out.stop(voice);
    pool_release(h);
}

/* ---- playSfx, isSfxPlaying, the tick ---------------------------------------------------- */

int sound_skipping;

/* playSfx 0xed2f0; loop: playSfxLoop 0xed4e0 (called with the effects' volume) */
static uint32_t play3d(int id, float volume, float pitch, const float pos[4], float dropoff,
                       int mono_rear, int voice_group, int loop)
{
    Sound *s = &sound;
    sound_last_id = id;
    if (id == s->no_sound || s->disabled || (sound_skipping && !loop)) return 0;
    float drop = dropoff < 0.0f ? s->default_dropoff : dropoff;
    float g3, px, py;
    sound_calc3d(pos, volume, drop, &g3, &px, &py);
    int vi = sound_free_voice(pos);
    if (vi == -1) return 0;
    SndVoice *v = &s->voice[vi];
    float g = g3 < 0.0f ? 0.0f : g3 > 1.0f ? 1.0f : g3;
    v->gain = g;
    v->pan_x = px;
    v->pan_y = py;
    v->volume = volume;
    v->is3d = 1;
    v->mono_rear = (uint8_t)mono_rear;
    memcpy(v->pos, pos, sizeof v->pos);
    v->dropoff = drop;
    v->voice_group = (uint8_t)voice_group;
    D m = voice_group ? (D)s->voices : (D)s->ingame * s->sfx;
    m *= s->master;
    int32_t lv[4];
    sound_levels((float)(m * g), px, py, mono_rear, lv);
    hw_start(id, vi, lv, pitch, loop);
    uint32_t uid = new_uid(vi, 0x3f);
    v->uid = uid;
    return uid;
}

uint32_t sound_play_3d(int id, float volume, float pitch, const float pos[4], float dropoff,
                       int mono_rear, int voice_group)                    /* 0xed2f0 */
{
    return play3d(id, volume, pitch, pos, dropoff, mono_rear, voice_group, 0);
}

uint32_t sound_play_sfx(int id, float volume, float pitch, const float pos[4], float dropoff,
                        int mono_rear, int voice_group)                   /* 0xc3b90 */
{
    if (sound.game_off) return 0;
    return play3d(id, volume, pitch, pos, dropoff, mono_rear, voice_group, 0);
}

uint32_t sound_play_sfx_loop(int id, float volume, float pitch, const float pos[4], float dropoff,
                             int mono_rear)                               /* 0xc3bf0 */
{
    if (sound.game_off) return 0;
    return play3d(id, volume, pitch, pos, dropoff, mono_rear, 0, 1);
}

/* the 2D sounds: 0xed0e0 (loop: 0xeced0). No stealing: the pool's next voice or nothing (the
 * entry is used up either way). force && keep_level: the master volume only (the loop: 1). The
 * levels come from the pans as given; the voice keeps them clamped to -1..1. */
static uint32_t play2d(int id, float volume, float pitch, float pan_x, float pan_y, int voice_group,
                       int force, int keep_level, int loop)
{
    Sound *s = &sound;
    if (id == s->no_sound || (sound_skipping && !loop)) return 0;
    float g = volume < 0.0f ? 0.0f : volume > 1.0f ? 1.0f : volume;
    float px = pan_x < -1.0f ? -1.0f : pan_x > 1.0f ? 1.0f : pan_x;
    float py = pan_y < -1.0f ? -1.0f : pan_y > 1.0f ? 1.0f : pan_y;
    if (s->busy >= s->total) return 0;
    SndHw *h = s->pool[s->busy++];
    if (!h || h->index < 0) return 0;
    int vi = h->index;
    SndVoice *v = &s->voice[vi];
    v->pan_x = px;
    v->gain = g;
    v->pan_y = py;
    v->volume = 1.0f;
    v->is3d = 0;
    v->mono_rear = 0;
    v->pos[0] = v->pos[1] = v->pos[2] = 0.0f;
    v->pos[3] = 1.0f;
    v->voice_group = (uint8_t)voice_group;
    D m;
    if (force && keep_level) {
        m = loop ? 1.0 : (D)s->master;
    } else {
        m = voice_group ? (D)s->voices : (D)s->ingame * s->sfx;
        m *= s->master;
    }
    int32_t lv[4];
    sound_levels((float)(m * g), pan_x, pan_y, 0, lv);
    hw_start(id, vi, lv, pitch, loop);
    uint32_t uid = new_uid(vi, 0x3f);
    v->uid = uid;
    return uid;
}

uint32_t sound_play_2d(int id, float volume, float pitch, float pan_x, float pan_y,
                       int voice_group)                                   /* 0xc3640 */
{
    if (sound.game_off) return 0;
    return play2d(id, volume, pitch, pan_x, pan_y, voice_group, 0, 0, 0);
}

uint32_t sound_force_2d(int id, float volume, float pitch, float pan_x, float pan_y,
                        int voice_group, int keep_level)                  /* 0xc3680 */
{
    return play2d(id, volume, pitch, pan_x, pan_y, voice_group, 1, keep_level, 0);
}

uint32_t sound_force_2d_loop(int id, float volume, float pitch, float pan_x, float pan_y,
                             int voice_group, int keep_level)             /* 0xc36b0 */
{
    return play2d(id, volume, pitch, pan_x, pan_y, voice_group, 1, keep_level, 1);
}

void sound_stop(uint32_t uid)                                    /* 0xc36e0 -> 0xed6a0 */
{
    Sound *s = &sound;
    if (!uid) return;
    uint32_t a = uid & 0x3f, b = uid >> 6 & 0x3f;
    if (a >= 0x30 || s->voice[a].uid != uid) return;
    if (b != 0x3f && (b >= 0x30 || s->voice[b].uid != uid)) return;
    hw_release((int)a);
    s->voice[a].uid = 0;
    if (b != 0x3f) {
        hw_release((int)b);
        s->voice[b].uid = 0;
    }
}

int sound_is_playing(uint32_t uid)                                        /* 0xea390 */
{
    if (!uid) return 0;
    uint32_t a = uid & 0x3f, b = uid >> 6 & 0x3f;
    if (a >= 0x30 || sound.voice[a].uid != uid) return 0;
    return b == 0x3f || (b < 0x30 && sound.voice[b].uid == uid);
}

void sound_set_listener(const float pos[4], const float dir[4], const float player[4]) /* 0xea620 */
{
    memcpy(sound.listener_pos, pos, sizeof sound.listener_pos);
    memcpy(sound.listener_dir, dir, sizeof sound.listener_dir);
    memcpy(sound.player_pos, player, sizeof sound.player_pos);
}

/* 0xed800: a 3D voice's new gain and levels (both channels the same) */
static void update3d(int a, int b, float g3, float px, float py)
{
    Sound *s = &sound;
    SndVoice *v = &s->voice[a];
    D x = (D)g3 * v->volume;
    D m = v->voice_group ? (D)s->voices : (D)s->ingame * s->sfx;
    m *= s->master;
    float g = (float)(x * m);
    v->pan_y = py;
    v->gain = g;
    v->pan_x = px;
    int32_t lv[5];
    sound_levels(g, px, py, v->mono_rear, lv);
    for (int i = 0; i < 4; i++) lv[i] = lv[i] > 0 ? 0 : lv[i] < -10000 ? -10000 : lv[i];
    sound_echo_send(lv);
    if (hw_of(a) && sound_out.set_level) sound_out.set_level(a, lv);
    if (b != 0x3f) {
        s->voice[b].gain = v->gain;
        if (hw_of(b) && sound_out.set_level) sound_out.set_level(b, lv);
    }
}

void sound_set_ingame_volume(float target, float rate)                    /* 0xea550 */
{
    Sound *s = &sound;
    s->ingame_target = target > 1.0f ? 1.0f : target < 0.0f ? 0.0f : target;
    if (rate >= 0.0f) s->ingame_rate = rate;
    else s->ingame = s->ingame_target;
}

void sound_set_default_dropoff(float d) { sound.default_dropoff = d; }   /* 0xea5c0 */

/* the in-game volume's fade (in ClSound::tick) */
static void ingame_fade(void)
{
    Sound *s = &sound;
    D diff = (D)s->ingame_target - s->ingame;
    if (diff == 0.0) return;
    float df = (float)diff;
    D step = (D)s->dt * s->ingame_rate;
    if ((D)fabsf(df) < step) s->ingame = s->ingame_target;
    else if (df > 0.0f) s->ingame = (float)((D)s->ingame + step);
    else s->ingame = (float)((D)s->ingame - step);
}

void sound_tick(void)                                                     /* 0xeec60 */
{
    Sound *s = &sound;
    music_tick(s->disabled ? 0 : s->frame_ms);   /* the streams (0xeeac0 / 0xeea00 / 0xed960) */
    ingame_fade();
    s->list.count = 0;
    s->list.head = s->list.tail = NULL;
    for (int i = 0; i < SND_VOICES; i++) {
        s->voice[i].in_list = 0;
        s->voice[i].next = s->voice[i].prev = NULL;
    }
    for (int i = 0; i < SND_VOICES; i++) {
        SndVoice *v = &s->voice[i];
        uint32_t uid = v->uid;
        if (!uid) continue;
        uint32_t a = uid & 0x3f, b = uid >> 6 & 0x3f;
        int ok = a < 0x30 && s->voice[a].uid == uid &&
                 (b == 0x3f || (b < 0x30 && s->voice[b].uid == uid)) &&
                 hw_sounding((int)a) && (b == 0x3f || hw_sounding((int)b));
        if (!ok) {                        /* finished: off the voice */
            list_push_front(v);
            if (a < 0x30) s->voice[a].uid = 0;
            if (b != 0x3f && b < 0x30) s->voice[b].uid = 0;
            continue;
        }
        if ((uint32_t)i != a) { list_push_front(v); continue; }
        if (!v->is3d) continue;
        v->dist = ear_dist(v->pos);
        float lo[4] = { (float)((D)v->pos[0] - 1.0), (float)((D)v->pos[1] - 1.0),
                        (float)((D)v->pos[2] - 1.0), (float)((D)v->pos[3] + 1.0) };
        float hi[4] = { (float)((D)v->pos[0] + 1.0), (float)((D)v->pos[1] + 1.0),
                        (float)((D)v->pos[2] + 1.0), (float)((D)v->pos[3] + 1.0) };
        v->visible = (uint8_t)(sound_hooks.box_visible && sound_hooks.box_visible(lo, hi) != 0);
        SndVoice *at = NULL;              /* (the flag is only kept: it does not change the order) */
        for (SndVoice *e = s->list.head; e; e = e->next)
            if (e->uid && (D)e->dist < (D)v->dist) { at = e; break; }
        if (at) list_insert_before(v, at);
        else list_push_back(v);
        float g3, px, py;
        sound_calc3d(v->pos, v->volume, v->dropoff, &g3, &px, &py);
        update3d((int)a, (int)b, g3, px, py);
    }
    /* 0xec880: the voices that have finished go back to the pool */
    SndHw *done[SND_VOICES];
    int n = 0;
    for (int i = 0; i < s->busy; i++)
        if ((hw_status(s->pool[i]->index) & 3) == 0) done[n++] = s->pool[i];
    for (int i = 0; i < n; i++) pool_release(done[i]);
    music_check_ended();                  /* XACT's notifications */
}

void sound_init(void)
{
    Sound *s = &sound;
    memset(s, 0, sizeof *s);
    for (int i = 0; i < SND_VOICES; i++) {
        s->voice[i].index = i;
        s->hw[i].index = i;
        s->hw[i].wave = -1;
        s->hw[i].slot = i;
        s->pool[i] = &s->hw[i];
    }
    s->total = SND_VOICES;
    s->listener_pos[3] = 1.0f;
    s->listener_dir[1] = -1.0f;
    s->listener_dir[3] = 1.0f;
    s->player_pos[3] = 1.0f;
    s->master = s->music = s->sfx = s->ingame = s->voices = 1.0f;
    s->output_mode = 1;
    s->rear_quiet = 1;
    s->rear_factor = 0.65f;
    s->mb_per_decade = 2000.0f;
    s->no_sound = 3000;
    s->uid_start = 1;
    s->footstep_volume = 0.5f;
    s->ingame_target = 1.0f;
    s->ingame_rate = 0.5f;
    s->player_at[3] = 1.0f;
    s->cam_last[3] = 1.0f;
    s->master_now = s->master_target = s->master_saved = 1.0f;
    music_init();
}

/* ---- ClGameSound: the tick, the sword charge, wading, the emitters ---------------------------- */

void sound_charge_start(void)                                             /* 0xc3f20 */
{
    Sound *s = &sound;
    if (s->game_off) return;
    if (s->charge_uid) {
        sound_stop(s->charge_uid);
        s->charge_uid = 0;
    }
    s->charge_stopping = 0;
    s->charge_level = 0.0f;
    s->charge_uid = play3d(0x12a, 0.0f, 1.0f, s->player_at, -1.0f, 0, 0, 1);
}

void sound_charge_stop(void)                                              /* 0xc3700 */
{
    if (sound.charge_uid) sound.charge_stopping = 1;
}

void sound_wade_start(void)                                               /* 0xc3fa0 */
{
    Sound *s = &sound;
    if (s->game_off) return;
    s->wade_stopping = 0;
    if (s->wade_uid) return;
    s->wade_level = 0.0f;
    s->wade_uid = play3d(0x83, 0.0f, 0.0f, s->player_at, -1.0f, 0, 0, 1);
}

void sound_wade_stop(void)                                                /* 0xc3720 */
{
    if (sound.wade_uid) sound.wade_stopping = 1;
}

SndEmitter *sound_emitter_add(int id, const float pos[4], int on, float volume, float dropoff) /* 0xc3970 */
{
    Sound *s = &sound;
    if (s->emitters >= SND_EMITTERS) return NULL;   /* "out of emitters" */
    SndEmitter *e = &s->emitter[s->emitters++];
    e->id = id;
    memcpy(e->pos, pos, sizeof e->pos);
    e->volume = volume;
    e->dropoff = dropoff;
    if (on) e->on = 1;              /* (an off one keeps the slot's old flag) */
    return e;
}

void sound_emitter_on(SndEmitter *e, int on) { if (e) e->on = (uint8_t)(on != 0); }
int sound_emitter_is_on(const SndEmitter *e) { return e ? e->on : 0; }
void sound_emitter_move(SndEmitter *e, const float pos[4]) { if (e) memcpy(e->pos, pos, sizeof e->pos); }

void sound_emitters_clear(void)                                           /* 0xc3a10 */
{
    Sound *s = &sound;
    for (int i = 0; i < s->emitters; i++) {
        SndEmitter *e = &s->emitter[i];
        e->pos[0] = e->pos[1] = e->pos[2] = 0.0f;
        e->pos[3] = 1.0f;
        e->id = 0;
        e->on = 0;
        e->held = 0;
        if (e->uid) {
            sound_stop(e->uid);
            e->uid = 0;
        }
    }
    s->emitters = 0;
}

void sound_reset(void)                                                    /* 0xc4010 */
{
    Sound *s = &sound;
    sound_emitters_clear();
    for (int i = 0; i < SND_VOICES; i++) {                                /* 0xeec00 */
        s->voice[i].uid = 0;
        s->pool[i]->wave = -1;
        if (sound_out.stop) sound_out.stop(s->pool[i]->index);
    }
    while (s->busy) pool_release(s->pool[0]);
    s->charge_uid = s->wade_uid = 0;      /* (port: their sounds are gone; the Xbox keeps the dead handles) */
    s->music_enemies = s->music_allies = 0;
    sound_set_ingame_volume(1.0f, -1.0f);
    s->game_off = 0;
    s->paused = s->pausing = 0;
    s->disabled = 0;
}

static int uid_valid(uint32_t uid, uint32_t *a, uint32_t *b);

void sound_emitters_hold(void)                                            /* 0xc3520 */
{
    Sound *s = &sound;
    for (int i = 0; i < s->emitters; i++) {
        SndEmitter *e = &s->emitter[i];
        e->held = 1;
        if (e->uid) {
            sound_stop(e->uid);
            e->uid = 0;
        }
    }
}

void sound_pause(void)                                                    /* 0xc35b0 */
{
    sound_emitters_hold();
    sound.disabled = 1;
    if (sound_out.pause)
        for (int i = 0; i < SND_VOICES; i++) sound_out.pause(sound.pool[i]->index, 1);
}

void sound_resume(void)                                                   /* 0xc35c0 */
{
    Sound *s = &sound;
    for (int i = 0; i < s->emitters; i++) s->emitter[i].held = 0;
    s->disabled = 0;
    if (sound_out.pause)
        for (int i = 0; i < SND_VOICES; i++) sound_out.pause(s->pool[i]->index, 0);
}

void sound_fade_to_pause(void)                                            /* 0xc35e0 */
{
    Sound *s = &sound;
    if (s->pausing) return;
    s->pausing = 1;
    s->master_saved = s->master;
    s->master_target = 0.0f;
}

void sound_fade_to_resume(void)                                           /* 0xc3610 */
{
    Sound *s = &sound;
    s->pausing = 0;
    s->master_target = s->master_saved;
    s->master_now = s->master_saved;
    float m = s->master_saved;
    s->master = m > 1.0f ? 1.0f : m < 0.0f ? 0.0f : m;      /* setMasterVolume 0xedcd0 */
}

void sound_pause_sfx(uint32_t uid)                                        /* 0xed720 */
{
    uint32_t a, b;
    if (!uid_valid(uid, &a, &b) || !sound_out.pause) return;
    if (hw_of((int)a)) sound_out.pause((int)a, 1);
    if (b != 0x3f && hw_of((int)b)) sound_out.pause((int)b, 1);
}

void sound_resume_sfx(uint32_t uid)                                       /* 0xed790 */
{
    uint32_t a, b;
    if (!uid_valid(uid, &a, &b) || !sound_out.pause) return;
    if (hw_of((int)a)) sound_out.pause((int)a, 0);
    if (b != 0x3f && hw_of((int)b)) sound_out.pause((int)b, 0);
}

static void emitter_tick(SndEmitter *e)                                   /* 0xc37a0 */
{
    if (e->held) return;
    float d = dist3(sound.cam_last, e->pos);
    if ((D)d < (D)e->dropoff * 7.0f && e->on) {
        if (!e->uid) e->uid = play3d(e->id, e->volume, 0.0f, e->pos, e->dropoff, 1, 0, 1);
    } else if (e->uid) {
        sound_stop(e->uid);
        e->uid = 0;
    }
}

/* a loop's fade in / out: 1 = carry on, 0 = it has stopped */
static int fade_loop(uint32_t *uid, uint8_t stopping, float *level, float in, float out)
{
    Sound *s = &sound;
    if (!stopping) {
        D v = (D)s->dt * in + *level;
        *level = (float)v;
        if (v > 1.0) *level = 1.0f;
    } else {
        D v = (D)*level - (D)s->dt * out;
        *level = (float)v;
        if (!(v > 0.0)) {
            sound_stop(*uid);
            *uid = 0;
            return 0;
        }
    }
    sound_set_volume(*uid, *level);
    return 1;
}

void sound_game_tick(float dt, const float player[4], const float cam_at[4], const float cam_pos[4]) /* 0xc4090 */
{
    Sound *s = &sound;
    s->dt = dt;
    s->frame_ms = (int32_t)(dt * 1000.0f);   /* (the Xbox: DirectSound's own clock) */
    /* the master volume's fade (to a pause and back) */
    s->master_now = s->master;
    D diff = (D)s->master_target - s->master_now;
    float df = (float)diff;
    D ad = fabs(diff);
    float adf = (float)ad;
    if ((!(ad < (D)0.01f) || (s->pausing && !s->paused)) && (D)dt <= (D)0.05f) {
        D step = (D)(s->pausing ? 10.0f : 100.0f) * dt;
        if ((D)adf < step) step = adf;
        s->master_now = (float)((D)df < 0.0 ? (D)s->master_now - step : (D)s->master_now + step);
        float m = s->master_now;
        s->master = m > 1.0f ? 1.0f : m < 0.0f ? 0.0f : m;   /* setMasterVolume 0xedcd0 */
        if (s->pausing && !((D)s->master_now > (D)0.01f)) s->paused = 1;  /* (the streams pause too) */
    }
    if (s->charge_uid) fade_loop(&s->charge_uid, s->charge_stopping, &s->charge_level, 0.8f, 3.0f);
    if (player) memcpy(s->player_at, player, sizeof s->player_at);
    if (s->wade_uid) {
        sound_set_position(s->wade_uid, s->player_at);
        fade_loop(&s->wade_uid, s->wade_stopping, &s->wade_level, 2.0f, 0.6f);
    }
    /* the listener: the camera, facing from its last position to its +0x40 point */
    float lpos[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, ldir[4] = { 0.0f, -1.0f, 0.0f, 1.0f };
    if (cam_pos && cam_at) {
        memcpy(lpos, cam_pos, sizeof lpos);
        ldir[0] = (float)((D)cam_at[0] - s->cam_last[0]);
        ldir[1] = (float)((D)cam_at[1] - s->cam_last[1]);
        ldir[2] = 0.0f;
        ldir[3] = (float)((D)cam_at[3] - s->cam_last[3]);
        normalize3(ldir);
        memcpy(s->cam_last, lpos, sizeof s->cam_last);
        memcpy(s->cam_dir, ldir, sizeof s->cam_dir);
    }
    sound_set_listener(lpos, ldir, s->player_at);
    sound_tick();
    for (int i = 0; i < s->emitters; i++) emitter_tick(&s->emitter[i]);
}

/* ---- a playing sound's volume and place ---------------------------------------------------- */

static int uid_valid(uint32_t uid, uint32_t *a, uint32_t *b)
{
    if (!uid) return 0;
    *a = uid & 0x3f;
    *b = uid >> 6 & 0x3f;
    if (*a >= 0x30 || sound.voice[*a].uid != uid) return 0;
    return *b == 0x3f || (*b < 0x30 && sound.voice[*b].uid == uid);
}

void sound_set_volume(uint32_t uid, float volume)                         /* 0xea6a0 */
{
    uint32_t a, b;
    if (!uid_valid(uid, &a, &b)) return;
    float v = volume < 0.0f ? 0.0f : volume > 1.0f ? 1.0f : volume;
    sound.voice[a].volume = v;
    if (b != 0x3f) sound.voice[b].volume = v;
}

void sound_set_position(uint32_t uid, const float pos[4])                 /* 0xea740 */
{
    uint32_t a, b;
    if (!uid_valid(uid, &a, &b) || !sound.voice[a].is3d) return;
    memcpy(sound.voice[a].pos, pos, sizeof sound.voice[a].pos);
    if (b != 0x3f) memcpy(sound.voice[b].pos, pos, sizeof sound.voice[b].pos);
}

/* ---- footsteps, shuffles, body falls (ClGameSound 0xc3c40 / 0xc3d80 / 0xc3e50) ------------ */

/* scSoundStartId (Xbox 0x17b0c8): each kind of character's first footstep, shuffle and body
 * fall sound */
static const int32_t start_id[9][3] = {
    { 21, 240, 141 }, { 360, 460, 490 }, { 595, 695, 720 }, { 595, 695, 720 },
    { 940, 1040, 1065 }, { 1125, 1225, 1250 }, { 1435, 1535, 1560 }, { 1940, 2040, 2065 },
    { 2130, 2230, 2255 },
};

/* 0xc2ed0: the character's ClEnemyDB id -> its kind of feet, -1 none */
static int foot_kind(int id)
{
    switch (id) {
    case 0: case 6: case 7: case 8: case 9: case 0x1f: case 0x4d: case 0x60: return 0;
    case 1: case 0x1e: return 1;
    case 2: case 3: case 0x1a: return 2;
    case 4: return 4;
    case 5: case 0xc: case 0x1d: return 3;
    case 10: case 0x21: return 8;
    case 0xb: return 5;
    default: return -1;
    }
}

/* getMaterialId 0xc2fa0: the ground's material -> the sound set */
static int material(int m)
{
    switch (m) {
    case 0: return 3;
    case 1: case 10: return 2;
    case 2: case 0xd: return 1;
    case 3: case 0xc: return 6;
    case 4: return 9;
    case 6: return 8;
    case 8: case 0xb: return 0;
    case 9: return 5;
    case 0xe: return 4;
    default: return 7;
    }
}

/* SfRandf 0xf8980, unrounded */
static D randd(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (D)(sf_rand_seed & 0x7FFFFFFFu) * (D)4.656612873077393e-10f;
}

static float pitch_between(float lo, float hi)
{
    D span = (D)hi - lo;
    return (float)(randd() * span + lo);
}

/* the gait of the last footstep (gaits other than 2 and 3 take whatever the Xbox had in that
 * stack slot, the PS2 in that register: here the previous one) */
static int last_step;

void sound_footstep(int char_id, int ground, int gait, const float pos[4])  /* 0xc3c40 */
{
    Sound *s = &sound;
    if (s->game_off) return;
    int k = foot_kind(char_id);
    if (k == -1) return;
    int m = material(ground);
    if (gait == 2) last_step = 1;
    else if (gait == 3) last_step = 0;
    D r = randd();
    int pick = (int32_t)(int64_t)(r + r);
    float lo = -0.2f, hi = 0.5f;          /* scFootstepPitchRange (0x17b0c0 / c4) */
    if (m == 5) {                          /* softer ground: a narrower range */
        lo = (float)((D)lo * 0.15f);
        hi = (float)((D)hi * 0.15f);
    } else if (m == 3) {
        lo = (float)((D)lo - 0.2f);
        hi = (float)((D)hi - 0.2f);
    }
    float pitch = pitch_between(lo, hi);
    int id = pick + start_id[k][0] + last_step * 4 + m * 10;
    play3d(id, s->footstep_volume, pitch, pos, -1.0f, 0, 0, 0);
}

void sound_shuffle(int char_id, int ground, const float pos[4])            /* 0xc3d80 */
{
    Sound *s = &sound;
    if (s->game_off) return;
    int k = foot_kind(char_id);
    if (k == -1) return;
    int m = material(ground);
    D r = randd();
    int id = start_id[k][1] + m * 2 + (int32_t)(int64_t)(r + r);
    float pitch = pitch_between(-0.2f, 0.5f);
    play3d(id, s->footstep_volume, pitch, pos, -1.0f, 0, 0, 0);
}

void sound_bodyfall(int char_id, int ground, const float pos[4])           /* 0xc3e50 */
{
    Sound *s = &sound;
    if (s->game_off) return;
    int k = foot_kind(char_id);
    if (k == -1) return;
    int m = material(ground);
    (void)randd();                         /* drawn and not used */
    int id = start_id[k][2] + (m == 8 ? 3 : 0);
    float pitch = pitch_between(-0.2f, 0.5f);
    play3d(id, 1.0f, pitch, pos, -1.0f, 0, 0, 0);
}

void sound_play_at(int id, const float pos[4])
{
    sound_play_sfx(id, 1.0f, 0.0f, pos, -1.0f, 0, 0);
}

void sound_anim_trigger(const Obj *actor, const Msg *m)                   /* 0x85b3e */
{
    float vol;
    memcpy(&vol, &m->trig.sound_word, 4);
    float pos[4] = { actor->pos.x, actor->pos.y, actor->pos.z, 1.0f };
    sound_play_sfx(m->trig.sound, vol, m->trig.volume, pos, -1.0f, 0, 0);
}

int bard_is_playing(void)                                                 /* 0x239370 */
{
    for (int i = 0; i < 4; i++)
        if (bard_state[i] == 3) return 1;
    return 0;
}

/* ---- CActor's sound triggers (CActor::HandleMessage 0x2d, Xbox 0x85340) ----------------------- */

/* the ground triangle's material: its 16-bit word at +0x4c >> 12 (PS2: the byte at +0x4d >> 4) */
static int ground_material(const struct CollTri *tri)
{
    uint32_t w;
    memcpy(&w, &tri->extra[3], 4);
    return (int)((w & 0xFFFFu) >> 12);
}

static void actor_pos(const Obj *o, float pos[4])
{
    pos[0] = o->pos.x;
    pos[1] = o->pos.y;
    pos[2] = o->pos.z;
    pos[3] = 1.0f;     /* (the Xbox passes the actor's +0xfc: 1 in the game) */
}

/* kind 6: playSfx(sound, the entry's second word as the volume, the trigger's "volume" as the
 * pitch, at the actor, default dropoff) - 0x85b3e */
static void actor_trigger_sound(Obj *o, int snd, uint32_t word, float pitch)
{
    float vol, pos[4];
    memcpy(&vol, &word, 4);
    actor_pos(o, pos);
    sound_play_sfx(snd, vol, pitch, pos, -1.0f, 0, 0);
}

void sound_actor_footstep(Obj *o, const struct CollTri *tri, uint32_t gait)
{
    float pos[4];
    if (!tri) return;
    actor_pos(o, pos);
    sound_footstep(o->enemy_id, ground_material(tri), (int)gait, pos);
}

/* kinds 4 / 5: the sound (the footstep particles 0x81120 are not ported) */
static void actor_footstep(Obj *o, const struct CollTri *tri, uint32_t value, int left, const float vec[4])
{
    (void)left; (void)vec;
    sound_actor_footstep(o, tri, value);
}

/* kind 7 is playBodyfall (Xbox 0xc3e50, PS2 0x1f0810), kind 8 playShuffle (0xc3d80, PS2
 * 0x1f0af0) - the PS2's CActor::HandleMessage names them. (actor.h's hooks are named the other
 * way round: .shuffle is called for kind 7, .bodyfall for kind 8.) */
static void actor_kind7_bodyfall(Obj *o, const struct CollTri *tri)
{
    float pos[4];
    actor_pos(o, pos);
    sound_bodyfall(o->enemy_id, ground_material(tri), pos);
}

static void actor_kind8_shuffle(Obj *o, const struct CollTri *tri)
{
    float pos[4];
    actor_pos(o, pos);
    sound_shuffle(o->enemy_id, ground_material(tri), pos);
}

void sound_connect_hooks(void)
{
    gameobj_hooks.sound = sound_play_at;
    blast_hooks.play_sfx = sound_play_at;
    damage_hooks.bard_playing = bard_is_playing;
    actor_hooks.trigger_sound = actor_trigger_sound;
    actor_hooks.footstep = actor_footstep;
    actor_hooks.shuffle = actor_kind7_bodyfall;     /* (called for kind 7) */
    actor_hooks.bodyfall = actor_kind8_shuffle;     /* (called for kind 8) */
}
