/* ClBard::ClData: one playing cinematic - its instruction loop, the opcode handlers, the
 * per-tick update of its camera, screen effects, actors, particles, props and lights, and
 * stopCinematic. ClBrxActorControl (a cinematic actor's turning and walking) is here too.
 *
 * Written from the PS2 functions (names) and checked against the Xbox (bard.h). Xbox:
 * initialize 0x174d0, retrieveAsset 0x17800, ClScreenData::tick 0x17830, the handlers
 * 0x17910-0x18050 / 0x18f80-0x19620 / 0x1a2a0-0x1b4e0 (table 0x1701a8), ClActorData::tick
 * 0x18d80, the particle / prop / light ticks 0x18c40 / 0x197f0 / 0x18d00, stopCinematic
 * 0x199c0 (inlined in stopSpecificCinematic 0x1b540), tickObjects 0x19ff0, interpret 0x1b580;
 * ClBrxActorControl 0x1c490-0x1c840.
 */
#include "bard/bard.h"
#include "camera/camera.h"
#include "fx/pfx.h"
#include "world/object.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef double D;

BardHooks bard_hooks;
int bard_voice_cue;

static uint32_t ru(const uint8_t *p, int off)
{
    uint32_t v;
    memcpy(&v, p + off, 4);
    return v;
}

static float rf(const uint8_t *p, int off)
{
    float f;
    memcpy(&f, p + off, 4);
    return f;
}

static uint16_t ru16(const uint8_t *p, int off) { return (uint16_t)(p[off] | p[off + 1] << 8); }

#define DEG2RAD 0.0174532924f     /* (the Xbox's runtime 0x1e5dd4 / 0x1d9960 / 0x1e5dc4) */
#define RAD2DEG 57.2957802f
#define TWO_PI  6.28318548f

/* ---- ClBrxActorControl ------------------------------------------------------------------- */

void bard_ctl_set_actor(BardActorCtl *c, struct Obj *a)
{
    c->rot = 0.0f;
    c->target_rot = 0.0f;
    c->turning = 0;
    c->walking = 0;
    c->turn_speed = 270.0f;
    c->actor = a;
}

static void ctl_heading(BardActorCtl *c)
{
    if (bard_hooks.actor_heading && c->actor) bard_hooks.actor_heading(c->actor, DEG2RAD * c->rot + 3.14159274f);
}

void bard_ctl_set_rotation(BardActorCtl *c, float deg)
{
    c->target_rot = deg;
    c->rot = deg;
    c->turning = 0;
    if (bard_hooks.actor_heading && c->actor) bard_hooks.actor_heading(c->actor, DEG2RAD * deg + 3.14159274f);
}

/* setTargetRotation (0x1c600): the old goal brought within 360 of the new one; nothing when
 * that is the new one; else turning: the heading brought into (-360, 360), the goal into 180
 * of the heading (the x87 keeps the sums) */
void bard_ctl_set_target_rotation(BardActorCtl *c, float deg)
{
    D t = c->target_rot;
    while (fabs(t - deg) >= 360.0f) t = t >= deg ? t - 360.0f : t + 360.0f;
    if (deg == t) return;
    c->turning = 1;
    if (c->rot > 0.0f) {
        if (c->rot >= 360.0f) {
            D r = c->rot;
            do r = r - 360.0f; while (r >= 360.0f);
            c->rot = (float)r;
        }
    } else if (c->rot <= -360.0f) {
        D r = c->rot;
        do r = r + 360.0f; while (r <= -360.0f);
        c->rot = (float)r;
    }
    c->target_rot = deg;
    D a = c->rot, g = deg;
    if (fabs(a - g) > 180.0f) {
        do g = a <= g ? g - 360.0f : g + 360.0f; while (fabs(a - g) > 180.0f);
        c->target_rot = (float)g;
    }
}

/* setTargetPosition (0x1c5a0): walk (or run) there */
void bard_ctl_set_target_position(BardActorCtl *c, const float p[4], int run)
{
    c->walking = 1;
    memcpy(c->target, p, 16);
    if (bard_hooks.actor_anim && c->actor) bard_hooks.actor_anim(c->actor, run ? 2 : 0, 3, 300, 1.0f, 0);
}

/* doAnimation (0x1c7e0) */
static void ctl_do_animation(BardActorCtl *c, uint32_t anim, float rate, uint32_t start, uint32_t blend)
{
    c->walking = 0;
    if (bard_hooks.actor_anim && c->actor) bard_hooks.actor_anim(c->actor, anim, 3, blend, rate, start);
}

/* tick (0x1c840): a walking actor turns toward its goal (and stops, idle, within 1 of it);
 * the heading moves by the turn speed (0x1c770) */
void bard_ctl_tick(BardActorCtl *c, int ms)
{
    if (c->walking && c->actor) {
        float dx = c->target[0] - c->actor->pos.x, dy = c->target[1] - c->actor->pos.y;
        float len = sqrtf(dx * dx + dy * dy);
        if (len >= 1.0f) {
            float inv = 1.0f / len;
            dx = dx * inv;
            float cy = dx * 0.0f + dy * inv * 1.0f;
            if (cy < -1.0f) cy = -1.0f;
            else if (cy > 1.0f) cy = 1.0f;
            D a = acos(cy);
            if (dx > 0.0f) a = TWO_PI - a;
            bard_ctl_set_target_rotation(c, (float)(RAD2DEG * a));
        } else {
            c->walking = 0;
            if (bard_hooks.actor_anim) bard_hooks.actor_anim(c->actor, 0x21, 3, 300, 1.0f, 0);
        }
    }
    if (c->turning) bard_ctl_turn(c, ms);
    ctl_heading(c);
}

/* 0x1c770: the heading by the turn speed toward its goal (there once within one step) */
void bard_ctl_turn(BardActorCtl *c, int ms)
{
    if (!c->turning) return;
    D step = ((D)ms * 0.00100000005f) * c->turn_speed;   /* (kept on the x87) */
    D d = (D)c->target_rot - c->rot;
    if (fabs(d) < step) {
        c->rot = c->target_rot;
        c->turning = 0;
    } else if (d < 0.0)
        c->rot = (float)((D)c->rot - step);
    else
        c->rot = (float)(step + c->rot);
}

/* ---- the slot ---------------------------------------------------------------------------- */

void bard_slot_init(BardSlot *s, int camera_only)
{
    s->brx = NULL;
    s->flags = (uint32_t)(camera_only & 1) << 1 | (s->flags & ~7u);
    s->memory = 0;
    s->assets = NULL;
    s->asset_count = 0;
    s->state = 1;
    bard_interp_init(&s->cam_pos);
    bard_interp_init_quat(&s->cam_rot);
    bard_interp_init(&s->cam_fov);
    s->ip = NULL;
    s->n_lights = s->n_props = s->n_actors = s->n_particles = 0;
    s->cam_fov.v[0] = 45.0f;
    s->sector = -1;
}

/* retrieveAsset (0x17800): the asset hash of a cinematic's index */
uint32_t bard_asset(const BardSlot *s, uint32_t index)
{
    for (int i = 0; i < s->asset_count; i++)
        if (ru(s->assets, 8 * i) == index) return ru(s->assets, 8 * i + 4);
    return 0;
}

static BardActor *find_actor(BardSlot *s, uint32_t h)
{
    for (int i = 0; i < s->n_actors; i++)
        if (s->actor[i].handle == h) return &s->actor[i];
    return NULL;
}

static BardParticle *find_particle(BardSlot *s, uint32_t h)
{
    for (int i = 0; i < s->n_particles; i++)
        if (s->particle[i].handle == h) return &s->particle[i];
    return NULL;
}

static BardProp *find_prop(BardSlot *s, uint32_t h)
{
    for (int i = 0; i < s->n_props; i++)
        if (s->prop[i].handle == h) return &s->prop[i];
    return NULL;
}

static BardLight *find_light(BardSlot *s, uint32_t h)
{
    for (int i = 0; i < s->n_lights; i++)
        if (s->light[i].handle == h) return &s->light[i];
    return NULL;
}

/* (the Xbox looks the object up and goes on with whatever it found; a cinematic only names
 * objects it made, docs/formats.md 3f) */
#define NEED(p) do { if (!(p)) return; } while (0)

static int camera_follows(const BardSlot *s) { return (s->flags & BS_CAMERA_ONLY) || s->brx[0x18]; }

/* ---- the handlers (in the order of the table) -------------------------------------------- */

/* cameraTranslate 0x18f80: {u32 sector, u32 kind, u32 keys, [float path length,] keys}; a
 * B-spline track gets its spline from the pool */
static void op_camera_translate(BardSlot *s, const uint8_t *in)
{
    if (!camera_follows(s)) return;
    uint32_t count = ru(in, 0xc);
    const uint8_t *keys = in + 0x10;
    float path = 0.0f;
    if (ru16(in, 0) == count * 0x20 + 0x14) {
        path = rf(in, 0x10);
        keys = in + 0x14;
    }
    if (ru(in, 8) == 5 && !s->cam_pos.spline) {
        static BardSpline spl[BARD_SLOTS];
        s->cam_pos.spline = &spl[s - bard_slot];
        s->memory += 0x110;
        bard_mem_left -= 0x110;
        bard_mem_used = 0xa0000 - bard_mem_left;
    }
    s->sector = (int32_t)ru(in, 4);
    s->cam_pos.path_len = path;
    bard_interp_set3d(&s->cam_pos, (int)ru(in, 8), (int16_t)count, keys);
}

static void op_camera_rotate(BardSlot *s, const uint8_t *in)
{
    if (camera_follows(s)) bard_interp_set4d(&s->cam_rot, (int)ru(in, 4), (int16_t)ru(in, 8), in + 0xc);
}

static void op_camera_fov(BardSlot *s, const uint8_t *in)
{
    if (camera_follows(s)) bard_interp_set1d(&s->cam_fov, (int16_t)ru(in, 4), in + 8);
}

/* actorCreate 0x1a2a0: an actor made from the cinematic's model, animation set and textures,
 * or the level's own one with that name; {asset a, b, c, [d, [e, [scale]]], handle, hash,
 * position, rotation} */
static void op_actor_create(BardSlot *s, const uint8_t *in)
{
    if (s->n_actors == BARD_ACTORS) return;   /* "{rERROR}: Too many actors in Bard cinematic" */
    uint16_t sz = ru16(in, 0);
    int o = 0x10;
    BardActorSpec sp = { 0 };
    uint32_t ia = ru(in, 4), ib = ru(in, 8), ic = ru(in, 0xc), id = 0, ie = 0;
    sp.scale = 1.0f;
    if (sz == 0x38 || sz == 0x3c || sz == 0x40) { id = ru(in, o); o += 4; }
    if (sz == 0x3c || sz == 0x40) { ie = ru(in, o); o += 4; }
    if (sz == 0x40) { sp.scale = rf(in, o); o += 4; }
    BardActor *a = &s->actor[s->n_actors];
    a->handle = ru(in, o);
    uint32_t hash = ru(in, o + 4);
    a->flags = (a->flags & ~(uint32_t)0x1ff) | BA_USED | BA_RUN | 0x08 | 0x40;
    bard_interp_init(&a->pos);
    a->pos.v[0] = rf(in, o + 8); a->pos.v[1] = rf(in, o + 0xc); a->pos.v[2] = rf(in, o + 0x10);
    bard_interp_init_quat(&a->rot);
    for (int k = 0; k < 4; k++) a->rot.v[k] = rf(in, o + 0x14 + 4 * k);
    memset(a->held_prop, 0, sizeof a->held_prop);
    memset(a->held_x, 0, sizeof a->held_x);
    memset(a->held_fx, 0, sizeof a->held_fx);
    a->existing = NULL;
    a->actor = NULL;
    a->anim_set = NULL;
    a->trail_rgba = 0;
    struct Obj *o_ = bard_hooks.find_actor ? bard_hooks.find_actor(hash) : NULL;
    if (o_) {
        a->existing = o_;
    } else if (bard_hooks.create_actor) {
        sp.model = bard_asset(s, ia);
        sp.anim_set = bard_asset(s, ib);
        sp.texture = bard_asset(s, ic);
        sp.texture2 = id ? bard_asset(s, id) : 0;
        sp.texture3 = ie ? bard_asset(s, ie) : 0;
        sp.handle = a->handle;
        memcpy(sp.pos, a->pos.v, 12);
        o_ = bard_hooks.create_actor(&sp);
    }
    a->actor = o_;
    if (o_ && bard_hooks.actor_take)
        bard_hooks.actor_take(o_, 0, a->existing && !(s->flags & BS_KEEP_OTHERS), s->brx[0x13] & 1);
    bard_ctl_set_actor(&a->ctl, o_);
    s->n_actors++;
}

/* actorHeroCreate 0x1a7b0: {model, animation set, texture, [texture 2, [texture 3, [scale]]],
 * hero, always, handle, hash, position[3], rotation[4]}. Hero 1 is whoever is played; 2, 3, 4
 * a given Fellowship hero (2: Aragorn, or the fourth hero when that one is played). Without
 * `always` a scene with another hero than the one played keeps an unused entry; the one played
 * is the player's own actor (the bard-view hero in a camera-only cinematic); with `always`
 * the level's actor of that name, or a new one from the assets. */
static void op_actor_hero_create(BardSlot *s, const uint8_t *in)
{
    if (s->n_actors == BARD_ACTORS) return;
    uint16_t sz = ru16(in, 0);
    int p16 = 0xc, p19;
    uint32_t tex2 = 0, tex3 = 0;
    float scale = 1.0f;
    if (sz == 0x40 || sz == 0x44 || sz == 0x48) { p16 = 0x10; tex2 = ru(in, 0x10); }
    if (sz == 0x44 || sz == 0x48) { p16 += 4; tex3 = ru(in, p16); }
    p19 = p16 + 4;
    if (sz == 0x48) { scale = rf(in, p16 + 4); p19 = p16 + 8; p16 += 4; }
    uint32_t kind = ru(in, p16 + 4), always = ru(in, p16 + 8);
    int played = bard_hooks.hero ? bard_hooks.hero() : 1;
    struct Obj *player = bard_hooks.player ? bard_hooks.player() : NULL;
    int use = 1, create;
    if (kind == 1)
        create = player == NULL;
    else {
        int want = kind == 2 ? (played == 4 ? 4 : 1) : kind == 3 ? 2 : kind == 4 ? 3 : 1;
        if (!always && want != played)
            use = create = 0;
        else
            create = !(want == played && !(s->flags & BS_CAMERA_ONLY));
    }
    BardActor *a = &s->actor[s->n_actors];
    a->handle = ru(in, p16 + 0xc);
    a->flags = (a->flags & ~(uint32_t)0x1ff) | BA_RUN | 0x08 | 0x40;
    bard_interp_init(&a->pos);
    for (int k = 0; k < 3; k++) a->pos.v[k] = rf(in, p19 + 0x10 + 4 * k);
    bard_interp_init_quat(&a->rot);
    for (int k = 0; k < 4; k++) a->rot.v[k] = rf(in, p19 + 0x1c + 4 * k);
    memset(a->held_prop, 0, sizeof a->held_prop);
    memset(a->held_x, 0, sizeof a->held_x);
    memset(a->held_fx, 0, sizeof a->held_fx);
    a->existing = NULL;
    a->actor = NULL;
    a->trail_rgba = 0;
    a->anim_set = NULL;
    if (use) {
        a->flags |= BA_USED;
        struct Obj *o_ = NULL;
        if (!always && (s->flags & BS_CAMERA_ONLY) && create)
            a->existing = o_ = bard_view_hero;
        else {
            if (create && always && bard_hooks.find_actor && (o_ = bard_hooks.find_actor(ru(in, p16 + 0x10))))
                a->existing = o_;
            else if (!create)
                a->existing = o_ = player;
            else if (bard_hooks.create_actor) {
                BardActorSpec sp = { bard_asset(s, ru(in, 4)), bard_asset(s, ru(in, 8)), bard_asset(s, ru(in, 0xc)),
                                     tex2 ? bard_asset(s, tex2) : 0, tex3 ? bard_asset(s, tex3) : 0, a->handle,
                                     { a->pos.v[0], a->pos.v[1], a->pos.v[2] }, scale };
                o_ = bard_hooks.create_actor(&sp);
            }
        }
        a->actor = o_;
        if (o_ && bard_hooks.actor_take)
            bard_hooks.actor_take(o_, 1, a->existing && !(s->flags & BS_KEEP_OTHERS), s->brx[0x13] & 1);
        s->flags &= ~(uint32_t)BS_PLAYER_HELD;
        bard_ctl_set_actor(&a->ctl, o_);
    }
    s->n_actors++;
}

static void op_actor_register_animation(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if (!(a->flags & BA_USED)) return;
    a->anim_set = s->brx + ru(in, 8);
    if (bard_hooks.actor_anim_set && a->actor) bard_hooks.actor_anim_set(a->actor, a->anim_set);
}

static void op_actor_translate(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    bard_interp_set3d(&a->pos, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
    a->flags = (a->flags & ~0x28u) | 0x10;
}

static void op_actor_rotate(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    bard_interp_set4d(&a->rot, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
    a->flags = (a->flags & ~0x140u) | 0x80;
}

static void op_actor_target_position(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    a->flags = (a->flags & ~2u) | (ru(in, 8) << 1 & 2);
    bard_interp_set3d(&a->pos, 1, (int16_t)ru(in, 0xc), in + 0x10);
    a->flags = (a->flags & ~0x1a0u) | 0x58;
}

static void op_actor_target_rotation(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    bard_interp_set4d(&a->rot, 1, (int16_t)ru(in, 8), in + 0xc);
    a->flags = (a->flags & ~0x100u) | 0xc0;
}

static void op_actor_do_animation(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if (a->flags & BA_USED) ctl_do_animation(&a->ctl, ru(in, 8), rf(in, 0xc), ru(in, 0x10), ru(in, 0x14));
}

static void op_actor_mouth(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if ((a->flags & BA_USED) && bard_hooks.actor_mouth && a->actor) bard_hooks.actor_mouth(a->actor, ru(in, 8));
}

static void op_nothing(BardSlot *s, const uint8_t *in) { (void)s; (void)in; }   /* 0x9d3b0 */

/* actorHoldProp 0x1ae00 / actorHoldParticle 0x190e0: things in the actor's hands; the
 * engine side (props made from the cinematic's assets, effects on the hand bones) is a hook */
static void op_actor_hold_prop(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if (!(a->flags & BA_USED) || !bard_hooks.create_prop) return;
    static const uint8_t which[4] = { 1, 0, 2, 3 };     /* (0x1b2a0: 0 the left hand, 1 the right, whose place is the first) */
    uint32_t hand = which[ru(in, 0x18) & 3];
    if (a->held_prop[hand] && bard_hooks.prop_release) bard_hooks.prop_release(a->held_prop[hand], 1);
    a->held_prop[hand] = ru(in, 0x1c) ? bard_hooks.create_prop(in, s, a->actor) : NULL;
}

static void op_actor_hold_particle(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if (!(a->flags & BA_USED)) return;
    static const uint8_t which[4] = { 1, 0, 2, 3 };
    uint32_t k = ru(in, 0xc);
    if (k > 3) return;
    uint32_t *e = &a->held_fx[which[k]];
    if (*e) {
        if (bard_hooks.particle_stop) bard_hooks.particle_stop(*e, 0);
        *e = 0;
    }
    if (ru(in, 0x10) && bard_hooks.particle_start) {
        static const float p0[4] = { 0, 0, 0, 1 }, q0[4] = { 0, 0, 0, 1 };
        *e = bard_hooks.particle_start(ru(in, 8), p0, q0);
        if (*e && a->actor && bard_hooks.particle_hold) bard_hooks.particle_hold(*e, a->actor, (int)k);
    }
}

static void op_actor_sound(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if ((a->flags & BA_USED) && a->actor && bard_hooks.sfx_at) {
        float p[4] = { a->actor->pos.x, a->actor->pos.y, a->actor->pos.z, 1.0f };
        bard_hooks.sfx_at(ru(in, 8), p);
    }
}

static void op_actor_insta_death(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if (a->flags & BA_USED) a->flags |= BA_DIES;
}

enum { BFX_FIRE = 1, BFX_ELECTRIFY = 2, BFX_SHIMMER = 3 };

static void actor_fx(BardSlot *s, const uint8_t *in, int what)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if ((a->flags & BA_USED) && a->actor && bard_hooks.actor_effect) bard_hooks.actor_effect(a->actor, what, ru(in, 8) != 0);
}

static void op_actor_shimmer(BardSlot *s, const uint8_t *in) { actor_fx(s, in, BFX_SHIMMER); }
static void op_actor_on_fire(BardSlot *s, const uint8_t *in) { actor_fx(s, in, BFX_FIRE); }
static void op_actor_electrify(BardSlot *s, const uint8_t *in) { actor_fx(s, in, BFX_ELECTRIFY); }

/* actorWeaponTrail 0x19380: {actor, on, r, g, b, alpha (0..1, x 255 to bytes), length} */
static void op_actor_weapon_trail(BardSlot *s, const uint8_t *in)
{
    BardActor *a = find_actor(s, ru(in, 4));
    NEED(a);
    if (!(a->flags & BA_USED)) return;
    if (ru(in, 8)) {
        uint32_t c = 0;
        for (int k = 0; k < 4; k++) c |= (uint32_t)(uint8_t)(int32_t)((double)rf(in, 0xc + 4 * k) * 255.0) << (8 * k);
        a->trail_rgba = c;
        a->trail_len = rf(in, 0x1c);
    } else
        a->trail_rgba = 0;
}

/* particleCreate 0x19440: {effect, handle, position[3], rotation[4]} */
static void op_particle_create(BardSlot *s, const uint8_t *in)
{
    if (s->n_particles == BARD_PARTICLES) return;   /* "Too many particles in Bard cinematic" */
    BardParticle *p = &s->particle[s->n_particles];
    p->handle = ru(in, 8);
    p->effect = ru(in, 4);
    bard_interp_init(&p->pos);
    for (int k = 0; k < 3; k++) p->pos.v[k] = rf(in, 0xc + 4 * k);
    bard_interp_init_quat(&p->rot);
    for (int k = 0; k < 4; k++) p->rot.v[k] = rf(in, 0x18 + 4 * k);
    p->element = 0;
    s->n_particles++;
}

static void op_particle_on_off(BardSlot *s, const uint8_t *in)
{
    BardParticle *p = find_particle(s, ru(in, 4));
    NEED(p);
    if (!ru(in, 8)) {
        if (p->element) {
            if (bard_hooks.particle_stop) bard_hooks.particle_stop(p->element, 1);
            p->element = 0;
        }
    } else if (!p->element && bard_hooks.particle_start)
        p->element = bard_hooks.particle_start(p->effect, p->pos.v, p->rot.v);
}

static void op_particle_translate(BardSlot *s, const uint8_t *in)
{
    BardParticle *p = find_particle(s, ru(in, 4));
    NEED(p);
    bard_interp_set3d(&p->pos, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
}

static void op_particle_rotate(BardSlot *s, const uint8_t *in)
{
    BardParticle *p = find_particle(s, ru(in, 4));
    NEED(p);
    bard_interp_set4d(&p->rot, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
}

/* propCreate 0x1b2b0: {asset a, asset b, a, handle, hash, position[3], rotation[3], b}: the
 * level's prop with that name or one made from the assets (a hook) */
static void op_prop_create(BardSlot *s, const uint8_t *in)
{
    if (s->n_props == BARD_PROPS) return;   /* "{rERROR}: Too many Props in Bard cinematic" */
    BardProp *p = &s->prop[s->n_props];
    p->handle = ru(in, 0x10);
    p->existing = bard_hooks.find_prop ? bard_hooks.find_prop(ru(in, 0x14)) : NULL;   /* (0x1a1e0) */
    p->obj = p->existing ? p->existing : bard_hooks.create_prop ? bard_hooks.create_prop(in, s, NULL) : NULL;
    bard_interp_init(&p->pos);
    for (int k = 0; k < 3; k++) p->pos.v[k] = rf(in, 0x18 + 4 * k);
    bard_interp_init_quat(&p->rot);
    s->n_props++;
}

static void op_prop_translate(BardSlot *s, const uint8_t *in)
{
    BardProp *p = find_prop(s, ru(in, 4));
    NEED(p);
    bard_interp_set3d(&p->pos, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
}

static void op_prop_rotate(BardSlot *s, const uint8_t *in)
{
    BardProp *p = find_prop(s, ru(in, 4));
    NEED(p);
    bard_interp_set4d(&p->rot, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
}

static void op_prop_gravity(BardSlot *s, const uint8_t *in)
{
    BardProp *p = find_prop(s, ru(in, 4));
    NEED(p);
    if (p->obj && bard_hooks.prop_gravity) bard_hooks.prop_gravity(p->obj, ru(in, 8) != 0);
}

/* lightCreate 0x17e00: white, range 10, off */
static void op_light_create(BardSlot *s, const uint8_t *in)
{
    if (s->n_lights == BARD_LIGHTS) return;   /* "{rERROR}: Too many lights in Bard cinematic" */
    BardLight *l = &s->light[s->n_lights];
    l->handle = ru(in, 4);
    bard_interp_init(&l->pos);
    bard_interp_init(&l->color);
    l->color.v[2] = 1.0f;
    l->color.v[1] = 1.0f;
    l->color.v[0] = 1.0f;
    bard_interp_init(&l->range);
    l->range.v[0] = 10.0f;
    l->id = -1;
    s->n_lights++;
}

static void op_light_on_off(BardSlot *s, const uint8_t *in)
{
    BardLight *l = find_light(s, ru(in, 4));
    NEED(l);
    if (!ru(in, 8)) {
        if (l->id >= 0) {
            if (bard_hooks.light_off) bard_hooks.light_off(l->id);
            l->id = -1;
        }
    } else if (l->id < 0 && bard_hooks.light_on)
        l->id = bard_hooks.light_on(l->pos.v, l->color.v, l->range.v[0]);
}

static void op_light_translate(BardSlot *s, const uint8_t *in)
{
    BardLight *l = find_light(s, ru(in, 4));
    NEED(l);
    bard_interp_set3d(&l->pos, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
}

static void op_light_color(BardSlot *s, const uint8_t *in)
{
    BardLight *l = find_light(s, ru(in, 4));
    NEED(l);
    bard_interp_set3d(&l->color, (int)ru(in, 8), (int16_t)ru(in, 0xc), in + 0x10);
}

static void op_light_range(BardSlot *s, const uint8_t *in)
{
    BardLight *l = find_light(s, ru(in, 4));
    NEED(l);
    bard_interp_set1d(&l->range, (int16_t)ru(in, 0xc), in + 0x10);
}

static void op_screen_fade(BardSlot *s, const uint8_t *in)
{
    bard_interp_set1d(&s->fade, (int16_t)ru(in, 8), in + 0xc);
}

static void op_screen_blur(BardSlot *s, const uint8_t *in)
{
    bard_interp_set1d(&s->blur, (int16_t)ru(in, 8), in + 0xc);
    s->flags |= BS_BLUR;
}

static void op_screen_slomo(BardSlot *s, const uint8_t *in)
{
    bard_interp_set1d(&s->slomo, (int16_t)ru(in, 8), in + 0xc);
    s->flags |= BS_SLOMO;
    s->slomo_state = 2;
}

static void op_screen_letterbox(BardSlot *s, const uint8_t *in)
{
    (void)s;
    if (bard_hooks.letterbox) bard_hooks.letterbox(ru(in, 4) != 0, rf(in, 8));
}

static void op_rumble(BardSlot *s, const uint8_t *in)
{
    (void)s;
    if (bard_hooks.rumble) bard_hooks.rumble(ru(in, 4) != 0, rf(in, 8), rf(in, 0xc));
}

/* scOpcodeFuncs (Xbox 0x1701a8: 41 entries) */
static const struct { uint16_t op; void (*fn)(BardSlot *, const uint8_t *); } ops[41] = {
    { 0x200, op_camera_translate }, { 0x201, op_camera_rotate }, { 0x202, op_camera_fov },
    { 0x300, op_actor_create }, { 0x301, op_actor_register_animation }, { 0x302, op_actor_translate },
    { 0x303, op_actor_rotate }, { 0x304, op_actor_target_position }, { 0x305, op_actor_target_rotation },
    { 0x306, op_actor_do_animation }, { 0x307, op_actor_mouth }, { 0x308, op_nothing },
    { 0x309, op_actor_hold_prop }, { 0x310, op_actor_hold_particle }, { 0x311, op_actor_hero_create },
    { 0x312, op_actor_sound }, { 0x313, op_actor_insta_death }, { 0x314, op_actor_shimmer },
    { 0x315, op_actor_on_fire }, { 0x316, op_nothing }, { 0x317, op_actor_weapon_trail },
    { 0x318, op_actor_electrify }, { 0x400, op_particle_create }, { 0x401, op_particle_on_off },
    { 0x402, op_particle_translate }, { 0x403, op_particle_rotate }, { 0x500, op_prop_create },
    { 0x501, op_prop_translate }, { 0x502, op_prop_rotate }, { 0x503, op_prop_gravity },
    { 0x600, op_light_create }, { 0x601, op_light_on_off }, { 0x602, op_light_translate },
    { 0x603, op_light_color }, { 0x604, op_light_range }, { 0x605, op_nothing /* lightAttenuation: only looks */ },
    { 0x700, op_screen_fade }, { 0x701, op_screen_blur }, { 0x702, op_screen_slomo },
    { 0x703, op_screen_letterbox }, { 0x800, op_rumble },
};

int bard_dispatch(BardSlot *s, const uint8_t *in)
{
    uint16_t op = ru16(in, 2);
    for (int i = 0; i < 41; i++)
        if (ops[i].op == op) {
            ops[i].fn(s, in);
            return 1;
        }
    return 0;
}

/* ---- the update -------------------------------------------------------------------------- */

/* the Z Euler angle of a rotation (0xf8850: quaternion -> matrix 0xf8080 -> 0x34ce0) */
static float quat_yaw(const float q[4])
{
    float m[16], e[4];
    cam_quat_matrix(q, m);
    pfx_matrix_euler((const float (*)[4])m, e);
    return e[2];
}

/* ClActorData::tick (0x18d80): the position by its track (or walked to its keys), the heading
 * likewise, then the walk / turn, then the weapon trail. `first` (the slot's wait is 0): an
 * actor placed by its track settles into the world. */
void bard_actor_tick(BardActor *a, float dt, int first)
{
    uint32_t pm = a->flags >> 3 & 7;
    if (pm == 2) {
        bard_interp_tick3d(&a->pos, dt);
        a->ctl.walking = 0;
        if (bard_hooks.actor_place && a->ctl.actor) bard_hooks.actor_place(a->ctl.actor, a->pos.v);
        if (first && a->actor && bard_hooks.actor_collide) bard_hooks.actor_collide(a->actor);
    } else if (pm == 3) {
        float p[4];
        bard_interp_tick3d(&a->pos, dt);
        if (bard_interp_key3d(&a->pos, p))
            bard_ctl_set_target_position(&a->ctl, p, a->flags >> 1 & 1);
        else if (!a->pos.cur)
            a->flags = (a->flags & ~0x30u) | 8;
    }
    uint32_t rm = a->flags >> 6 & 7;
    if (rm == 2) {
        bard_interp_tick_quat(&a->rot, dt);
        float q[4];
        memcpy(q, a->rot.v, 16);
        bard_ctl_set_rotation(&a->ctl, quat_yaw(q) * RAD2DEG);
    } else if (rm == 3) {
        float q[4];
        bard_interp_tick_quat(&a->rot, dt);
        if (bard_interp_key4d(&a->rot, q))
            bard_ctl_set_target_rotation(&a->ctl, quat_yaw(q) * RAD2DEG);
        else if (!a->rot.cur)
            a->flags = (a->flags & ~0x180u) | 0x40;
    }
    bard_ctl_tick(&a->ctl, (int)dt);
    if (a->trail_rgba && a->held_prop[0] && bard_hooks.actor_trail)
        bard_hooks.actor_trail(a->held_prop[0], a->trail_rgba, a->trail_len);
}

/* ClScreenData::tick (0x17830): the fade and the blur; the slow motion while running (2: the
 * clock follows the track, at least 0.01; 3: once more at the next key, then off) */
void bard_screen_tick(BardSlot *s, float dt)
{
    bard_interp_tick1d(&s->fade, dt);
    bard_interp_tick1d(&s->blur, dt);
    if (s->slomo_state == 2) {
        bard_interp_tick1d(&s->slomo, dt);
        float m = s->slomo.v[0];
        if (m < 0.00999999978f) m = 0.00999999978f;
        if (bard_hooks.slow_time) bard_hooks.slow_time(m);
    } else if (s->slomo_state == 3) {
        float k;
        bard_interp_tick1d(&s->slomo, dt);
        if (bard_interp_key1d(&s->slomo, &k)) {
            float m = s->slomo.v[0];
            if (m < 0.00999999978f) m = 0.00999999978f;
            if (bard_hooks.slow_time) bard_hooks.slow_time(m);
        } else if (!s->slomo.cur)
            s->slomo_state = 1;
    }
}

/* tickObjects (0x19ff0) */
void bard_tick_objects(BardSlot *s, float dt)
{
    bard_interp_tick3d(&s->cam_pos, dt);
    bard_interp_tick_quat(&s->cam_rot, dt);
    bard_interp_tick1d(&s->cam_fov, dt);
    bard_screen_tick(s, dt);
    for (int i = 0; i < s->n_actors; i++)
        if (s->actor[i].flags & BA_USED) bard_actor_tick(&s->actor[i], dt, s->wait == 0.0f);
    if ((s->flags & BS_PLAYER_HELD) && bard_hooks.player && bard_hooks.actor_place) {
        struct Obj *p = bard_hooks.player();
        if (p) bard_hooks.actor_place(p, s->saved_pos);
    }
    for (int i = 0; i < s->n_particles; i++) {
        BardParticle *p = &s->particle[i];
        bard_interp_tick3d(&p->pos, dt);
        bard_interp_tick_quat(&p->rot, dt);
        if (p->element && (!bard_hooks.particle_move || !bard_hooks.particle_move(p->element, p->pos.v, p->rot.v)))
            p->element = 0;
    }
    for (int i = 0; i < s->n_props; i++) {
        BardProp *p = &s->prop[i];
        bard_interp_tick3d(&p->pos, dt);
        bard_interp_tick_quat(&p->rot, dt);
        if (p->obj && bard_hooks.prop_place) {
            float m[16], e[4];
            cam_quat_matrix(p->rot.v, m);
            pfx_matrix_euler((const float (*)[4])m, e);
            bard_hooks.prop_place(p->obj, p->pos.v, e);
        }
    }
    for (int i = 0; i < s->n_lights; i++) {
        BardLight *l = &s->light[i];
        bard_interp_tick3d(&l->pos, dt);
        bard_interp_tick3d(&l->color, dt);
        bard_interp_tick1d(&l->range, dt);
        if (l->id >= 0 && bard_hooks.light_set) bard_hooks.light_set(l->id, l->pos.v, l->color.v, l->range.v[0]);
    }
}

/* interpret (0x1b580): runs the instructions up to a wait not yet over (or the end); a wait
 * that ends inside this tick moves the objects up to its end first and the rest of the time
 * goes on (a wait ending exactly on the tick does not: the objects then get the whole tick at
 * the end). The voice cue starts the stream after the loop (the Xbox's stream is always
 * loaded). */
void bard_interpret(BardSlot *s, float dt)
{
    if (!s->ip) return;
    int tick = 1, voice = 0;
    for (;;) {
        const uint8_t *in = s->ip;
        uint16_t op = ru16(in, 2);
        if (op == 0x100) {
            bard_stop_slot(s);
            tick = 0;
            break;
        }
        if (op == 0x101) {
            float until = (float)((D)rf(in, 4) - s->wait);
            D t = (D)dt + s->wait;
            s->wait = (float)t;
            if (t < rf(in, 4)) break;
            D left = t - rf(in, 4);
            s->wait = 0.0f;
            if (left != 0.0) {
                bard_tick_objects(s, until);
                dt = (float)left;
            }
        } else if (op == 0x107) {
            char name[128];
            snprintf(name, sizeof name, "%s", (const char *)(in + 4));
            if (bard_hooks.load_stream) bard_hooks.load_stream(name);
        } else if (op == 0x108) {
            voice = 1;
            bard_voice_cue = 1;
        } else
            bard_dispatch(s, in);
        s->ip = in + ru16(in, 0);
    }
    if (voice && bard_hooks.play_stream) bard_hooks.play_stream();
    if (tick) bard_tick_objects(s, dt);
}

/* stopCinematic (0x199c0): hands the actors back (the ones it made removed, the doomed ones
 * killed), drops what they held, the particles, props and lights, undoes the screen effects,
 * the camera and the player's hold, frees the slot and wakes the level again */
void bard_stop_slot(BardSlot *s)
{
    for (int i = 0; i < s->n_actors; i++) {
        BardActor *a = &s->actor[i];
        if (!(a->flags & BA_USED)) continue;
        if (bard_hooks.actor_release && a->actor)
            bard_hooks.actor_release(a->actor, !a->existing ? 1 : (a->flags & BA_DIES) ? 2 : 0);
        for (int k = 0; k < 4; k++) {
            if (a->held_prop[k] && bard_hooks.prop_release) bard_hooks.prop_release(a->held_prop[k], 1);
            a->held_prop[k] = NULL;
            if (a->held_fx[k] && bard_hooks.particle_stop) bard_hooks.particle_stop(a->held_fx[k], 0);
            a->held_fx[k] = 0;
        }
        a->existing = NULL;
        a->actor = NULL;
        a->anim_set = NULL;
        a->flags = (a->flags & ~5u) | 2;
        a->handle = 0;
    }
    s->n_actors = 0;
    if (s->flags & BS_PLAYER_HELD) {
        if (bard_hooks.hold_player) bard_hooks.hold_player(0, s->saved_pos);
        s->flags &= ~(uint32_t)BS_PLAYER_HELD;
    }
    for (int i = 0; i < s->n_particles; i++)
        if (s->particle[i].element) {
            if (bard_hooks.particle_stop) bard_hooks.particle_stop(s->particle[i].element, 1);
            s->particle[i].element = 0;
        }
    s->n_particles = 0;
    for (int i = 0; i < s->n_props; i++) {
        BardProp *p = &s->prop[i];
        if (!p->existing && p->obj && bard_hooks.prop_release) bard_hooks.prop_release(p->obj, 1);
        p->obj = NULL;
        p->existing = NULL;
        p->handle = 0;
    }
    s->n_props = 0;
    for (int i = 0; i < s->n_lights; i++) {
        BardLight *l = &s->light[i];
        if (l->id >= 0 && bard_hooks.light_off) bard_hooks.light_off(l->id);
        l->id = -1;
        l->handle = 0;
    }
    s->n_lights = 0;
    bard_voice_cue = 0;
    if (s->flags & BS_LETTERBOX) {
        if (bard_hooks.letterbox) bard_hooks.letterbox(0, -1.0f);
        s->flags &= ~(uint32_t)BS_LETTERBOX;
        if (bard_hooks.subtitles_hold) bard_hooks.subtitles_hold(1);
    }
    if ((s->flags & BS_BLUR) && bard_hooks.motion_blur) bard_hooks.motion_blur(0.0f);
    if ((s->flags & BS_SLOMO) && bard_hooks.clock_unslow) bard_hooks.clock_unslow();
    if (s->flags & BS_DEV_SLOW) {
        int other = 0;
        for (int i = 0; i < BARD_SLOTS; i++)
            if (bard_slot[i].state == 3 && (bard_slot[i].flags & BS_LETTERBOX) && (bard_slot[i].flags & BS_DEV_SLOW)) other = 1;
        if (!other && bard_hooks.dev_slow) bard_hooks.dev_slow();
        s->flags &= ~(uint32_t)BS_DEV_SLOW;
    }
    s->sector = -1;
    if (!(s->flags & BS_CAMERA_ONLY)) {
        if (s->brx && s->brx[0x18] && bard_hooks.camera_off) bard_hooks.camera_off(s->cine_obj);
        if (s->brx && s->brx[0x19] && bard_hooks.hold_player) bard_hooks.hold_player(0, NULL);   /* mPausePlayer off */
    } else if (bard_hooks.camera_off)
        bard_hooks.camera_off(NULL);
    s->transition = 0.0f;
    if (s->cine_obj && bard_hooks.cinematic_ended) bard_hooks.cinematic_ended(s->cine_obj);
    s->cine_obj = NULL;
    s->ip = NULL;
    s->state = 1;
    s->assets = NULL;
    s->asset_count = 0;
    s->brx = NULL;
    if (s->flags & BS_EXCLUSIVE) {
        s->flags &= ~(uint32_t)BS_EXCLUSIVE;
        bard_exclusive = 0;
    }
    if (!(s->flags & BS_KEEP_OTHERS) && bard_hooks.pause_others) bard_hooks.pause_others(0);
    if ((s->flags & BS_HID) && bard_hooks.hide_kind) bard_hooks.hide_kind(0);
}
