/* ClNoamFigure playback (see figure.h). Written from the PS2 functions and checked
 * against the Xbox ones.
 *
 * Quirks kept:
 * - A non-looping animation that runs off either end stops at its last tick, also when it
 *   ran off the start (reverse play clamps to 0 first, then to the last tick only if past
 *   it).
 * - The blended-in animation (state 1) never wraps below 0 when reversed: its time can go
 *   negative until the blend completes.
 * - With an end time of 0 a looping animation would loop forever (the original too).
 */
#include "world/level_heap.h"
#include "anim/figure.h"
#include "anim/keys.h"
#include "anim/bones.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The Xbox's float -> int cut (MSVC __ftol, 0xff7bc): toward zero through a 64-bit
 * integer, keeping its low 32 bits; out of range or not a number gives 0. The products
 * fed to it are worked out in x87 precision (double here): 20 x 1.3 gives 25 ticks, where
 * the PS2's single-precision product gives 26. */
static int32_t cut_to_int(double x)
{
    if (!(x > -9.2e18 && x < 9.2e18)) return 0;
    return (int32_t)(uint32_t)(uint64_t)(int64_t)x;
}

static uint32_t rd32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

uint32_t anim_set_bone_count(const uint8_t *set)
{
    return rd32(set + rd32(set + 8) + 8);
}

static const uint8_t *anim_of(const uint8_t *set, int slot)
{
    uint32_t o = rd32(set + rd32(set + 0x10) + 4 * (uint32_t)slot);
    return o ? set + o : NULL;
}

int anim_set_recoil(const uint8_t *set, int slot)
{
    const uint8_t *a = anim_of(set, slot);
    return a && a[0x3e] != 0;
}

int anim_set_loops(const uint8_t *set, int slot)
{
    const uint8_t *a = anim_of(set, slot);
    return a && a[0x12] != 0;
}

int anim_set_end_time(const uint8_t *set, int slot)
{
    const uint8_t *a = anim_of(set, slot);
    return a ? (int)rd32(a + 8) : -1;
}

const uint8_t *anim_set_bone_header(const uint8_t *set, int slot, int bone)
{
    const uint8_t *a = anim_of(set, slot);
    if (!a) return NULL;
    uint32_t h = rd32(a + rd32(a + 0x20) + 4 * (uint32_t)bone);
    return h ? a + h : NULL;
}

const uint32_t *anim_set_bone_index(const uint8_t *set, int kind, uint32_t *count)
{
    const uint8_t *p = set + rd32(set + 8);
    p += rd32(p + 0x14);
    p += rd32(p + 0xc);
    uint32_t o = rd32(p + 4 * (uint32_t)kind);
    if (!o) {
        *count = 0;
        return NULL;
    }
    *count = rd32(p + o);
    return (const uint32_t *)(p + o + 4);
}

/* bit 15 of a slot number picks the figure's second animation set */
static const uint8_t *set_of(const struct AnimFigure *f, int anim, int *slot)
{
    *slot = anim & 0x7fff;
    return (anim & 0x8000) ? f->alt_set : f->set;
}

static int figure_end_time(const struct AnimFigure *f, int anim)
{
    int slot;
    const uint8_t *set = set_of(f, anim, &slot);
    return set ? anim_set_end_time(set, slot) : -1;
}

/* Root bone (bone 0) translation at a tick (Xbox 0x27f50), moving the given key cursor. */
static void root_translation_at(const struct AnimFigure *f, float out[4], int anim, int time,
                                int loop, uint8_t *cursor, int reverse)
{
    int slot;
    const uint8_t *set = set_of(f, anim, &slot);
    const uint8_t *h = anim_set_bone_header(set, slot, 0);
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    if (!h) return;
    const uint16_t *keys = (const uint16_t *)(h + 4) + 4 * h[0];
    anim_sample_trans(out, (uint16_t)time, anim_set_end_time(set, slot), keys, h[1], loop,
                      cursor, reverse);
    out[3] = 1.0f;
}

/* ... with a fresh cursor */
static void root_translation(const struct AnimFigure *f, float out[4], int anim, int time,
                             int loop, int reverse)
{
    uint8_t cursor = 1;
    root_translation_at(f, out, anim, time, loop, &cursor, reverse);
}

/* Point a state's stream table at an animation's bone headers. Forward play starts the
 * cursors at key 1, reverse play at the key count. */
static void fill_streams(struct AnimState *s, const uint8_t *set, int slot, uint32_t bones,
                         int reverse)
{
    for (uint32_t i = 0; i < bones; i++) {
        const uint8_t *h = anim_set_bone_header(set, slot, (int)i);
        struct AnimStream *st = &s->streams[i];
        st->rot_keys = h ? (const uint16_t *)(h + 4) : NULL;
        if (!reverse) {
            st->rot_cursor = st->trans_cursor = 1;
        } else {
            st->rot_cursor = h ? h[0] : 0;
            st->trans_cursor = h ? h[1] : 0;
        }
        st->rot_count = h ? h[0] : 0;
        st->trans_count = h ? h[1] : 0;
    }
}

static void changed(struct AnimFigure *f)
{
    if (f->changed) f->changed(f);
}

void anim_figure_start(struct AnimFigure *f, int anim, float speed, int loop)
{
    struct AnimState *a = &f->st[0];
    int slot;
    const uint8_t *set = set_of(f, anim, &slot);
    if (anim == -1 || !set || anim_set_end_time(set, slot) < 1) {
        f->states = 0;
        changed(f);
        return;
    }
    int reverse = speed < 0.0f;
    f->speed = speed;
    f->states = 1;
    a->anim = anim;
    if (reverse) {
        a->prev_time = figure_end_time(f, anim) - 1;
        a->time = figure_end_time(f, anim) - 1;
    } else {
        a->prev_time = a->time = 0;
    }
    a->end_time = anim_set_end_time(set, slot);
    a->stopped = 0;
    a->loop = loop & 0xff;
    a->status = 0;
    root_translation(f, a->root_start, anim, 0, (loop & 0xff) != 0, reverse);
    root_translation(f, a->root_end, anim, anim_set_end_time(set, slot) - 1, a->loop != 0,
                     f->speed < 0.0f);
    fill_streams(a, set, slot, anim_set_bone_count(set), f->speed < 0.0f);
    changed(f);
}

/* State 1 becomes state 0; the stream tables swap. */
static void promote(struct AnimFigure *f)
{
    struct AnimStream *old = f->st[0].streams;
    f->st[0] = f->st[1];
    f->st[1].streams = old;
}

void anim_figure_blend(struct AnimFigure *f, int anim, uint32_t length, int sync, float speed,
                       int loop, int start_time)
{
    if (f->states == 0) {
        anim_figure_start(f, anim, speed, loop);
        return;
    }
    if (f->states == 2) promote(f);
    if (anim == -1) {
        f->states = 1;
        changed(f);
        return;
    }
    struct AnimState *a = &f->st[0], *b = &f->st[1];
    f->states = 2;
    b->anim = anim;
    switch (sync & 0xff) {
    case ANIM_SYNC_SCALED: {
        float ea = (float)figure_end_time(f, a->anim);   /* kept as a float, as in the original */
        double eb = (double)figure_end_time(f, b->anim);
        b->prev_time = b->time = cut_to_int((double)a->time / (double)ea * eb);
        break;
    }
    case ANIM_SYNC_MIRROR: {
        float ea = (float)figure_end_time(f, a->anim);
        double eb = (double)figure_end_time(f, b->anim);
        b->prev_time = b->time = cut_to_int((1.0 - (double)a->time / (double)ea) * eb);
        break;
    }
    case ANIM_SYNC_SAME:
        b->prev_time = b->time = a->time;
        break;
    default:
        if (speed < 0.0f) {
            b->prev_time = figure_end_time(f, anim) - 1;
            b->time = figure_end_time(f, b->anim) - 1;
        } else {
            b->prev_time = b->time = start_time;
        }
        break;
    }
    f->speed = speed;
    f->blend_length = length;
    f->blend_time = 0;
    int slot;
    const uint8_t *set = set_of(f, anim, &slot);
    int reverse = f->speed < 0.0f;
    b->end_time = set ? anim_set_end_time(set, slot) : -1;
    b->stopped = 0;
    b->loop = loop & 0xff;
    b->status = 0;
    root_translation(f, b->root_start, b->anim, b->time, (loop & 0xff) != 0, reverse);
    root_translation(f, b->root_end, b->anim, figure_end_time(f, b->anim) - 1, b->loop != 0,
                     f->speed < 0.0f);
    fill_streams(b, set, slot, anim_set_bone_count(set), reverse);
    changed(f);
}

static void reset_cursors(struct AnimState *s, uint32_t bones, int to_end)
{
    for (uint32_t i = 0; i < bones; i++) {
        struct AnimStream *st = &s->streams[i];
        st->rot_cursor = to_end ? st->rot_count : 1;
        st->trans_cursor = to_end ? st->trans_count : 1;
    }
}

void anim_figure_update_time(struct AnimFigure *f, uint32_t dt)
{
    int ticks = cut_to_int((double)dt * (double)f->speed);
    f->frame_ticks = ticks;

    if (f->lip.on) {
        f->lip.prev_time = f->lip.time;
        f->lip.time += ticks;
        if (f->lip.time >= f->lip.end) {
            if (!f->lip.fade_out) {
                f->lip.fade_out = 1;
                f->lip.blend = 0;
            }
            f->lip.done = 1;
            if (f->lip.time > f->lip.end - 1) f->lip.time = f->lip.end - 1;
        }
    }
    if (f->states == 0) return;

    struct AnimState *a = &f->st[0];
    a->prev_time = a->time;
    if (!a->stopped) {
        a->time += ticks;
        if (a->time < 0 || a->time >= a->end_time) {
            a->status = 1;
            if (!a->loop) {
                if (a->time < 0) a->time = 0;
                if (a->time > a->end_time - 1) a->time = a->end_time - 1;
                a->stopped = 1;
            } else {
                if (a->time >= a->end_time) {
                    do a->time -= a->end_time; while (a->time >= a->end_time);
                    reset_cursors(a, f->bone_count, 0);
                }
                if (a->time < 0) {
                    do a->time += a->end_time; while (a->time < 0);
                    reset_cursors(a, f->bone_count, 1);
                }
            }
        } else if (a->time + 50 >= a->end_time) {
            a->status = 2;
        }
    }

    if (f->states < 2) return;
    struct AnimState *b = &f->st[1];
    b->prev_time = b->time;
    if (b->stopped) return;
    b->time += f->frame_ticks;
    if (b->time < b->end_time) {
        if (b->time + 50 >= b->end_time) b->status = 2;
        return;
    }
    b->status = 1;
    if (!b->loop) {
        if (b->time < 0) b->time = 0;
        if (b->time > b->end_time - 1) b->time = b->end_time - 1;
        b->stopped = 1;
        return;
    }
    do b->time -= b->end_time; while (b->time >= b->end_time);
    reset_cursors(b, f->bone_count, 0);
    if (b->time < 0) {
        do b->time += b->end_time; while (b->time < 0);
        reset_cursors(b, f->bone_count, 1);
    }
}

void anim_figure_update_blending(struct AnimFigure *f)
{
    if (f->lip.on) {
        f->lip.blend += (uint32_t)f->frame_ticks;
        if (f->lip.fade_in && f->lip.length <= f->lip.blend) {
            f->lip.blend = f->lip.length;
            f->lip.fade_in = 0;
        }
        if (f->lip.fade_out && f->lip.length <= f->lip.blend) {
            f->lip.blend = f->lip.length;
            f->lip.fade_out = 0;
            f->lip.on = 0;
        }
    }
    if (f->states > 1) {
        f->blend_time += (uint32_t)f->frame_ticks;
        if (f->blend_length <= f->blend_time) {
            f->blend_done = 1;
            f->states = 1;
            promote(f);
            changed(f);
        }
    }
}

/* How far the root bone moved in one state this frame (the first half of Xbox 0x286b0).
 * root_start holds the root's position at the last frame; a looping animation that
 * wrapped round this frame adds the stretch to its end (or start, played backwards). */
static void root_delta(const struct AnimFigure *f, struct AnimState *s, int reverse, float d[4])
{
    float cur[4];
    root_translation_at(f, cur, s->anim, s->time, s->loop != 0, &s->streams[0].trans_cursor,
                        reverse);
    float *last = s->root_start;
    if (!s->loop || s->status != 1) {
        for (int i = 0; i < 4; i++) d[i] = cur[i] - last[i];
    } else {
        float start[4];
        root_translation_at(f, start, s->anim, 0, 1, &s->streams[0].trans_cursor, reverse);
        for (int i = 0; i < 4; i++) {
            float x;
            if (s->time < s->prev_time) x = (s->root_end[i] - last[i]) + cur[i];   /* forward */
            else x = (s->root_end[i] - cur[i]) + last[i];   /* sic, the original's order */
            d[i] = x - start[i];
        }
    }
    memcpy(last, cur, sizeof cur);
}

void anim_figure_root_motion(struct AnimFigure *f)
{
    if (f->states == 0) return;
    int reverse = f->speed < 0.0f;
    float da[4], db[4];
    root_delta(f, &f->st[0], reverse, da);
    if (f->states == 1) {
        for (int i = 0; i < 4; i++) f->root_motion[i] = da[i] * f->root_scale + f->root_motion[i];
        return;
    }
    root_delta(f, &f->st[1], reverse, db);
    float w = (float)((double)f->blend_time / (double)f->blend_length);
    for (int i = 0; i < 4; i++) {
        float x = (db[i] - da[i]) * w + da[i];
        f->root_motion[i] = x * f->root_scale + f->root_motion[i];
    }
}

void anim_figure_construct(struct AnimFigure *f, void *owner, const uint8_t *set,
                           const uint8_t *mesh, const void *a454, const void *a458,
                           const void *a45c)
{
    memset(f, 0, sizeof *f);
    /* the base constructor (0x29ca0) and ClNoamFigureXbox's (0x2b9a0) */
    f->speed = 1.0f;
    f->root_scale = 1.0f;
    for (int i = 0; i < 3; i++) {
        f->bbox_min[i] = FLT_MAX;
        f->bbox_max[i] = -FLT_MAX;
    }
    f->bbox_min[3] = f->bbox_max[3] = 1.0f;
    f->owner = owner;
    f->set = set;
    f->mesh = mesh;
    f->f5f0 = 1.0f;
    f->assets[0] = a454;
    f->assets[1] = a458;
    f->assets[2] = a45c;
    f->root_motion[3] = 1.0f;
    /* the set-up step (0x28030) */
    if (!set) return;
    uint32_t nb = anim_set_bone_count(set);
    f->st[0].streams = level_alloc((nb ? nb : 1) * sizeof *f->st[0].streams);
    f->st[1].streams = level_alloc((nb ? nb : 1) * sizeof *f->st[1].streams);
    f->bone_fn = level_alloc((nb ? nb : 1) * sizeof *f->bone_fn);
    for (int i = 0; i < 3; i++) {
        f->bbox_min[i] = FLT_MAX;
        f->bbox_max[i] = -FLT_MAX;
    }
    f->bbox_min[3] = f->bbox_max[3] = 1.0f;
    f->lip.on = 0;
    f->lip.streams = level_alloc(2 * sizeof *f->lip.streams);
    memset(f->head_pos, 0, sizeof f->head_pos);
    f->head_pos[3] = 1.0f;
    memset(f->head_prev, 0, sizeof f->head_prev);
    f->head_prev[3] = 1.0f;
    f->simplified = 0;
    f->bone_count = nb;
    f->changed = anim_figure_configure_bones;
    f->changed(f);
    f->matrices_done = 0;
}
