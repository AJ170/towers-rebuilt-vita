/* Animation triggers and ClNoamFigure::Update (see triggers.h). Written from the PS2
 * functions and checked against the Xbox. */
#include "anim/triggers.h"
#include "anim/figure.h"

#include <string.h>

#include "world/machine.h"   /* sf_rand_seed: the game's one random seed */

static uint32_t rd32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static uint16_t rd16(const uint8_t *p)
{
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}

/* SfRandf (Xbox 0xf8980), its result kept unrounded as the callers here use it */
static double randd(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (double)(sf_rand_seed & 0x7FFFFFFFu) * (double)4.656612873077393e-10f;
}

static void fire(struct AnimFigure *f, int anim, int type, const uint8_t *data, uint32_t value)
{
    struct AnimTrigger t;
    t.anim = anim;
    t.type = type;
    t.data = data;
    t.value = value;
    t.vec[0] = t.vec[1] = t.vec[2] = 0.0f;
    t.vec[3] = 1.0f;
    t.sound = -1;
    t.sound_word = 0;
    t.volume = 1.0f;
    if (f->trigger) f->trigger(f, &t);
}

static const uint8_t *anim_header(const uint8_t *set, int slot)
{
    if (!set) return NULL;
    uint32_t o = rd32(set + rd32(set + 0x10) + 4 * (uint32_t)slot);
    return o ? set + o : NULL;
}

/* Xbox 0x27e50: the data triggers whose tick lies in [prev, time) (wrapping round when
 * time < prev); played backwards the two ends swap. */
static void collect(struct AnimFigure *f, const struct AnimState *s, int reverse)
{
    int slot = s->anim & 0x7fff;
    const uint8_t *h = anim_header(f->set, slot);
    if (!h) return;
    uint16_t n = (uint16_t)rd32(h + 0x30);
    if (!n) return;
    const uint8_t *ticks = h + rd32(h + 0x34);
    const uint8_t *data = h + rd32(h + 0x38);
    uint16_t a = (uint16_t)s->prev_time, b = (uint16_t)s->time;
    if (reverse) {
        uint16_t t = a;
        a = b;
        b = t;
    }
    for (int i = 0; i < n; i++) {
        uint16_t t = rd16(ticks + 4 * i);
        int hit = b < a ? (a <= t || t < b) : (a <= t && t < b);
        if (!hit) continue;
        if (f->data_count < ANIM_DATA_TRIGGERS) {
            struct AnimDataTrigger *d = &f->data_trig[f->data_count++];
            d->anim = (uint16_t)s->anim;
            d->data = data + 0x18 * i;
            d->value = rd16(ticks + 4 * i + 2);
        }
    }
}

void anim_figure_update_triggers(struct AnimFigure *f)
{
    struct AnimState *a = &f->st[0], *b = &f->st[1];
    if (a->status == 1) fire(f, a->anim, ANIM_TRIG_END, NULL, 0);
    else if (a->status == 2) fire(f, a->anim, ANIM_TRIG_NEAR_END, NULL, 0);
    if (b->status == 1) fire(f, b->anim, ANIM_TRIG_END, NULL, 0);
    else if (b->status == 2) fire(f, b->anim, ANIM_TRIG_NEAR_END, NULL, 0);
    if (f->blend_done) fire(f, -1, ANIM_TRIG_BLEND_DONE, NULL, 0);
    if (f->states == 0) return;
    int reverse = f->speed < 0.0f;
    f->data_count = 0;
    if (!(a->anim & 0x8000)) collect(f, a, reverse);
    if (f->states == 2 && !(b->anim & 0x8000)) collect(f, b, reverse);
    for (int i = 0; i < f->data_count; i++)
        fire(f, f->data_trig[i].anim, ANIM_TRIG_DATA, f->data_trig[i].data, f->data_trig[i].value);
}

/* inside the window: [prev, time), or anything below time once it wrapped (sic: the ticks
 * between prev and the end are skipped then) */
static int in_window(uint32_t t, uint32_t prev, uint32_t time)
{
    return (prev <= t || time < prev) && t < time;
}

void anim_figure_sound_triggers(struct AnimFigure *f, int anim, uint32_t prev, uint32_t time)
{
    int slot = anim & 0x7fff;
    const uint8_t *set = (anim & 0x8000) ? f->alt_set : f->set;
    const uint8_t *h = anim_header(set, slot);
    if (!h) return;   /* the original would read the set's own header here */
    uint32_t n = rd32(h + 0x18);
    const uint8_t *tab = h + rd32(h + 0x1c);
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = tab + rd32(tab + 4 * i);   /* offsets from the table */
        if (!in_window(rd16(e), prev, time)) continue;
        /* a random one of the entry's sounds, at a random volume between its two limits */
        double r = randd() * (double)(int)rd16(e + 0xc);
        int k = (int)r;
        const uint8_t *snd = e + rd32(e + 0x10) + 12 * k;
        float lo, hi;
        memcpy(&lo, e + 4, 4);
        memcpy(&hi, e + 8, 4);
        float span = hi - lo;
        double r2 = randd();
        struct AnimTrigger t;
        t.anim = slot;
        t.type = ANIM_TRIG_SOUND;
        t.data = NULL;
        t.value = 0;
        t.vec[0] = t.vec[1] = t.vec[2] = 0.0f;
        t.vec[3] = 1.0f;
        t.sound = (int)(rd32(snd) & 0xffff);
        t.sound_word = rd32(snd + 4);
        t.volume = (float)(r2 * span + lo);
        if (f->trigger) f->trigger(f, &t);
    }
    if (in_window(rd16(h + 0x24), prev, time)) fire(f, slot, ANIM_TRIG_TICK, NULL, 0);
    uint16_t m = rd16(h + 0x26);
    if (m) {
        const uint8_t *ticks = h + rd32(h + 0x28);
        for (int i = 0; i < m; i++)
            if (in_window(rd16(ticks + 2 * i), prev, time)) fire(f, slot, ANIM_TRIG_TICKS, NULL, 0);
    }
}

void anim_figure_update(struct AnimFigure *f, uint32_t dt)
{
    f->st[0].status = 0;
    f->st[1].status = 0;
    f->blend_done = 0;
    f->matrices_done = 0;
    anim_figure_update_time(f, dt);
    anim_figure_update_blending(f);
    anim_figure_update_triggers(f);
    if (f->states == 1)
        anim_figure_sound_triggers(f, f->st[0].anim, (uint32_t)f->st[0].prev_time,
                                   (uint32_t)f->st[0].time);
    if (f->states > 1)
        anim_figure_sound_triggers(f, f->st[1].anim, (uint32_t)f->st[1].prev_time,
                                   (uint32_t)f->st[1].time);
    anim_figure_root_motion(f);
    uint32_t n6 = 0;
    anim_set_bone_index(f->set, 6, &n6);
    if (n6 && f->attack_rotation) {
        if (f->states != 0 && !(f->st[0].anim & 0x8000)) f->attack_rotation(f, f->st[0].anim);
        if (f->states > 1 && !(f->st[1].anim & 0x8000)) f->attack_rotation(f, f->st[1].anim);
    }
}
