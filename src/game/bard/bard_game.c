/* What the cinematics (ClBard) do to the running level: the hooks of bard.h filled with the
 * game's own parts. Without them CinematicPlay plays nothing, and the levels, most of which end
 * when their closing cinematic does, never end.
 *
 * Xbox: CActor's vtable +0xc8 / +0xcc (held by a cinematic 0x813f0, let go 0x81440), the
 * characters stopped / woken 0xc6b90 / 0xc6c50, the level's characters switched off during a
 * full cinematic (in ClBard::start 0x1b740 / stopCinematic 0x199c0), the actors' animations
 * (ClNoamController 0x27720, 0x25a50), the end of actorCreate / actorHeroCreate (0x1a2a0 /
 * 0x1a7b0), the effects (0x8e470 / 0x8e1b0).
 *
 * Not ported (those hooks stay empty; nothing a level waits for depends on them): actors and
 * props MADE by a cinematic (those that are not objects of the level are missing from the
 * picture), things put in an actor's hands, weapon trails, fire / electricity / shimmer on
 * actors, the lights, the rumble, the clock's slow motion and the motion blur.
 */
#include "player/second.h"
#include "../fx/trails.h"
#include "../world/actor.h"
#include "bard/bard.h"
#include "bard/film.h"

#include <stdio.h>
#include <string.h>

#include "anim/animobj.h"
#include "anim/animstate.h"
#include "anim/controller.h"
#include "anim/lip.h"
#include "camera/camera.h"
#include "fx/pfx.h"
#include "hud/hud.h"
#include "player/player.h"
#include "world/actor.h"
#include "world/actor_create.h"
#include "world/brain.h"
#include "world/gamedb.h"
#include "world/level_heap.h"
#include "world/prop.h"
#include "world/gamedata.h"
#include "world/machine.h"
#include "world/music.h"
#include "world/scene.h"
#include "world/service.h"
#include "world/sound.h"
#include "world/triggers.h"
#include "world/inputs.h"

#define CHARACTERS 0x80000Eu    /* types 1, 2, 3, 0x17 */
#define PI_F 3.14159274f

static int is_warg(const Obj *o)   /* 0x86be0 */
{
    return (o->flags114 & OBJ_IS_ACTOR) && (o->enemy_id == 0x5e || o->enemy_id == 0xb);
}

/* ---- a character held by a cinematic ------------------------------------------------------- */

void bard_actor_hold(Obj *o)                                                  /* 0x813f0 */
{
    if (o->brain) {
        brain_pause(o->brain);
        o->brain->flags |= 0x10000u;
    }
    /* CAnimObj 0x86a30: under script control; what it carries (no characters) is off */
    o->script_controlled = 1;
    struct AnimController *c = o->anim_ctl;
    for (int i = 0; c && i < c->nattach; i++)
        if (!c->attach[i].bard && !(c->attach[i].obj->flags114 & OBJ_IS_ACTOR)) obj_set_active(c->attach[i].obj, 0);
    if (o->brain && o != world.player && o->anim_state) anim_state_force(o->anim_state, 0);
}

void bard_actor_release(Obj *o)                                               /* 0x81440 */
{
    if (o->brain) {
        o->brain->flags &= ~0x10000u;
        if (!(o->flags49c & 7)) brain_unpause(o->brain);
    }
    o->script_controlled = 0;                                                              /* 0x86a90 */
    struct AnimController *c = o->anim_ctl;
    for (int i = 0; c && i < c->nattach; i++)
        if (!c->attach[i].bard) obj_set_active(c->attach[i].obj, 1);
    motion_unlock_heading(o->motion);
    /* it goes on facing the way the cinematic left it: the heading request, the object, the
     * figure; and stays where it stands */
    Request *r = o->motion ? o->motion->heading : NULL;
    if (r && REQ_TYPE(r) == SVC_FACEZ && c) {
        r->u.facez.heading = (float)((double)c->facing + PI_F);
        if (r->u.facez.heading < -PI_F) {
            double h = r->u.facez.heading;
            do h += actor_two_pi; while (h < -PI_F);
            r->u.facez.heading = (float)h;
        }
        if (PI_F < r->u.facez.heading) {
            double h = r->u.facez.heading;
            do h -= actor_two_pi; while (PI_F < h);
            r->u.facez.heading = (float)h;
        }
        obj_set_rotation(o, o->rot.x, o->rot.y, r->u.facez.heading);          /* 0x86af0, not held any more */
        anim_ctl_set_facing(c, (float)((double)PI_F + r->u.facez.heading));
        if (r->u.facez.point) {
            float *p = (float *)r->u.facez.point;   /* (the brain's goto point) */
            p[0] = o->pos.x;
            p[1] = o->pos.y;
            p[2] = o->pos.z;
            p[3] = 1.0f;
        }
    }
    if (o == world.player && o->anim_state) anim_state_force(o->anim_state, 0);
}

/* ---- the rest of the level ----------------------------------------------------------------- */

static void pause_one(Obj *o, void *ctx)
{
    (void)ctx;
    if (o != world.player && o != second_hero && !is_warg(o) && o->brain) brain_pause(o->brain);   /* (the second hero: as the player) */
}
static void unpause_one(Obj *o, void *ctx)
{
    (void)ctx;
    if (o != world.player && o != second_hero && !is_warg(o) && o->brain) brain_unpause(o->brain);
}
void bard_pause_everyone(void) { world_foreach(CHARACTERS, pause_one, NULL); }      /* 0xc6b90 */
void bard_unpause_everyone(void) { world_foreach(CHARACTERS, unpause_one, NULL); }  /* 0xc6c50 */

static void off_one(Obj *o, void *ctx)
{
    (void)ctx;
    if (o->flags101 & 0x10) {
        obj_set_active(o, 0);
        o->flags49c |= 0x4000u;
    } else
        o->flags49c &= ~0x4000u;
}
static void on_one(Obj *o, void *ctx)
{
    (void)ctx;
    if (o->flags49c & 0x4000u) obj_set_active(o, 1);
}
static void h_pause_others(int pause) { world_foreach(CHARACTERS, pause ? off_one : on_one, NULL); }

static void show_one(Obj *o, void *ctx) { obj_set_renderable(o, *(int *)ctx); }
static void h_hide_kind(int hide)
{
    int on = !hide;
    world_foreach(1u << OBJT_PICKUP, show_one, &on);
}

static void h_hold_player(int hold, const float pos[4])
{
    if (hold) {
        player_set_paused(1);
        bard_pause_everyone();
        if (world.player) bard_actor_hold(world.player);
    } else if (pos) {
        if (world.player && world.player->script_controlled) bard_actor_release(world.player);
    } else {
        player_set_paused(0);
        player.freeze_time = 0.25f;     /* then everyone moves again (ClPlayer::update) */
    }
}

static struct Obj *h_player(void) { return world.player; }
static int h_hero(void) { return gcfg_hero(); }
static int h_player_alive(void) { return world.player && world.player->health > 0; }

/* 0x1a120: a character (types 2, 3, 0x17) by its name's hash */
static struct Obj *h_find_actor(uint32_t hash)
{
    static const int types[3] = { OBJT_ACTOR2, OBJT_ACTOR3, OBJT_ACTOR4 };
    for (int i = 0; i < 3; i++)
        for (Obj *o = world.lists[types[i]]; o; o = o->next)
            if (o->hash == hash) return o;
    return NULL;
}

/* 0x1a1e0 (propCreate's): the level's prop or siege ladder (kinds 0x1000080) with that name hash. The port first asked the
   actors' lists, so a cinematic never found the level's props and moved copies of them instead (16ROHAN2's carts) */
static struct Obj *h_find_prop(uint32_t hash)
{
    static const int types[2] = { OBJT_PROP, OBJT_SIEGE_LADDER };
    for (int i = 0; i < 2; i++)
        for (Obj *o = world.lists[types[i]]; o; o = o->next)
            if (o->hash == hash) return o;
    return NULL;
}

/* ---- the camera and the screen --------------------------------------------------------------- */

static void h_camera_on(void *cine, int camera_only)
{
    const BardCine *c = cine;
    if (player_camera)
        game_camera_activate_bard(player_camera, c ? c->in_kind : 0, c ? c->in_time : 0.0f, camera_only);
}

static void h_camera_off(void *cine)
{
    const BardCine *c = cine;
    if (player_camera)
        game_camera_deactivate_bard(player_camera, c ? c->out_kind : 0, c ? c->out_time : 0.0f);
}

static void h_letterbox(int on, float t)
{
    if (on) hud_letterbox_on(t);
    else hud_letterbox_off(t);
}

/* ---- the actors ------------------------------------------------------------------------------ */

/* the end of actorCreate / actorHeroCreate for a character of the level */
static void h_actor_take(struct Obj *o, int hero, int wake, int f8000)
{
    if (wake) obj_set_active(o, 1);
    if (!o->script_controlled) bard_actor_hold(o);
    if (hero && o->anim_ctl && o->anim_ctl->fig) o->anim_ctl->fig->alt_set = NULL;
    o->flags49c = (o->flags49c & ~0x8000u) | (f8000 ? 0x8000u : 0);
    if (!hero && o->cls && o->cls->update) o->cls->update(o, 0.0f);
}

static void h_actor_place(struct Obj *o, const float p[4]) { obj_set_position(o, p[0], p[1], p[2]); }

static void h_actor_heading(struct Obj *o, float rad)                         /* 0x86af0 */
{
    if (o->anim_ctl && o->script_controlled) o->anim_ctl->facing = rad;
    else obj_set_rotation(o, o->rot.x, o->rot.y, rad);
}

/* 0x27720 -> 0x2b3c0: an end to a linked animation first; whether it loops is the animation's
 * own word. (`segment` is not used by the Xbox either.) */
static void h_actor_anim(struct Obj *o, uint32_t anim, int segment, uint32_t blend, float rate, uint32_t start)
{
    (void)segment;
    struct AnimController *c = o->anim_ctl;
    if (!c || !c->fig) return;
    if (c->linked) {
        struct AnimTrigger t = { .anim = c->link_anim, .type = ANIM_TRIG_END, .sound = -1, .volume = 1.0f };
        t.vec[3] = 1.0f;
        anim_ctl_handle_trigger(c, &t);
        c->linked = 0;
    }
    const uint8_t *set = (anim & 0x8000) ? c->fig->alt_set : c->fig->set;
    int slot = (int)(anim & 0x7fff);
    if (!set || anim_set_end_time(set, slot) < 0) return;   /* (the Xbox reads through address 0) */
    anim_figure_blend(c->fig, (int)anim, blend, ANIM_SYNC_NONE, rate, anim_set_loops(set, slot), (int)start);
}

/* actorOnFire 0x17bc0 (flames until it is put out), actorElectrify 0x17c20 (CActor::electrify 0x825c0),
 * actorShimmer 0x192b0. */
static void h_actor_effect(struct Obj *o, int what, int on)
{
    if (what == 1 && on) actor_burst_into_flames(o, -1.0f, 3);
    else if (what == 1) actor_end_flames(o);
    else if (what == 2) actor_electrify(o);
    else if (what == 3) {               /* actorShimmer 0x192b0: it and what hangs on it */
        obj_set_shimmer(o, on);
        for (int i = 0; o->anim_ctl && i < o->anim_ctl->nattach; i++)
            if (o->anim_ctl->attach[i].obj) obj_set_shimmer(o->anim_ctl->attach[i].obj, on);
    }
}

static void h_actor_trail(struct Obj *weapon, uint32_t rgba, float len)       /* 0x18f5f */
{
    weapon_trail_update(weapon, rgba, 0.200000003f, len);
}

static void h_actor_mouth(struct Obj *o, uint32_t anim)                       /* 0x25a50 */
{
    if (o->anim_ctl && o->anim_ctl->fig) anim_figure_blend_lip(o->anim_ctl->fig, (int)anim, 250, 1.0f, 0);
}

static void h_actor_anim_set(struct Obj *o, const uint8_t *set)               /* 0x263e0 */
{
    if (o->anim_ctl && o->anim_ctl->fig) o->anim_ctl->fig->alt_set = set;
}

/* an actor placed by its track (ClActorData::tick 0x18d80): its Update, its box, its place in
 * the collision scene */
static void h_actor_collide(struct Obj *o)
{
    if (o->cls && o->cls->update) o->cls->update(o, 0.0f);
    if (!o->anim_state || !o->anim_state->machine) return;
    animobj_update_bounding_info(o);
    int checked = 1;
    if ((o->flags101 & 0x10) && (o->flags101 & 0x40) && o->coll && coll_world)
        o->coll->scene_word = scene_tick(coll_world, o->coll, &checked);
}

static void h_actor_release(struct Obj *o, int how)
{
    bard_actor_release(o);
    if (how == 1) {                                                           /* one it made: gone */
        obj_set_active(o, 0);
        world_unregister(o, OBJT_BARD_ACTOR);
    }
    if (how == 2 && o->anim_state) anim_state_input(o->anim_state, INP_BARD_KILL);     /* 0x81c50 */
    if (o->anim_ctl) anim_ctl_clear_bard(o->anim_ctl);                        /* 0x815e0 */
}

/* ---- what a cinematic makes itself ------------------------------------------------------------
 * The Xbox builds the object by hand from the cinematic's assets (0x1a2a0, 0x1ae00, 0x1b2b0) in a piece of memory of its own.
 * The port writes a level record with the same assets and lets the loader's CreateActor / CreateProp do it; they stay in
 * the level's heap until its end. */
static uint8_t *make_record(int type, const char *kind, uint32_t handle)
{
    uint8_t *r = level_alloc(0x100);
    uint32_t head[2] = { (uint32_t)type, 24 };
    memset(r, 0, 0x100);
    memcpy(r, head, 8);
    snprintf((char *)r + 8, 24, "%s%u", kind, (unsigned)handle);
    return r;
}
static void put(uint8_t *r, int at, uint32_t v) { memcpy(r + 32 + at, &v, 4); }
static void putf(uint8_t *r, int at, float v) { memcpy(r + 32 + at, &v, 4); }

static struct Obj *h_create_actor(const BardActorSpec *s)
{
    uint8_t *r = make_record(OBJT_BARD_ACTOR, "actor", s->handle);
    for (int k = 0; k < 3; k++) putf(r, 4 + 4 * k, s->pos[k]);
    put(r, 0x1c, s->model);
    put(r, 0x20, s->anim_set);
    put(r, 0x24, s->texture);
    put(r, 0x28, s->texture2);
    put(r, 0x2c, s->texture3);
    Obj *o = actor_create(r, gamedb_hash((const char *)r + 8));
    if (!o) return NULL;
    if (!o->anim_mesh_data || !o->anim_set_data) return NULL;       /* (not in this level's file) */
    o->cls->init(o);
    obj_set_active(o, 1);
    obj_set_alpha(o, s->scale);         /* vtable +0x14: the word before the handle is how solid he is (1 in every cinematic) */
    world_register(o);
    return o;
}

/* 0x81570: on the first bone of the hand's list (bone list 0 the right hand, 1 the left, 8, 12). The cinematic's number 0 is
   the left hand and 1 the right (the jump tables 0x1b2a0 and 0x19218) */
static const int hand_list[4] = { 1, 0, 8, 12 };
static int hold(Obj *o, Obj *by, int hand)
{
    struct AnimController *c = by->anim_ctl;
    uint32_t n = 0;
    const uint32_t *b = c && c->fig && c->fig->set ? anim_set_bone_index(c->fig->set, hand_list[hand & 3], &n) : NULL;
    o->flags102 |= 1;                   /* CEngineObj::SetParent 0x97a10 */
    o->parent = by;
    return b && n && anim_ctl_attach(c, o, (int)b[0], 1);
}

static struct Obj *h_create_prop(const uint8_t *in, struct BardSlot *s, struct Obj *by)
{
    uint32_t w[13];
    memcpy(w, in, by ? 0x20 : sizeof w);
    uint8_t *r = make_record(by ? OBJT_PROP2 : OBJT_BARD_PROP, "prop", by ? w[1] : w[4]);
    put(r, 0x18, bard_asset(s, w[by ? 2 : 1]));
    put(r, 0x28, bard_asset(s, w[by ? 3 : 2]));
    if (by && w[4]) put(r, 0x2c, bard_asset(s, w[4]));
    if (by && w[5]) put(r, 0x30, bard_asset(s, w[5]));
    for (int k = 0; !by && k < 3; k++) put(r, 4 * k, w[6 + k]);
    put(r, 0x64, 9);                    /* drops nothing */
    put(r, 0x68, 0xffffffffu);
    Obj *o = prop_create(r, gamedb_hash((const char *)r + 8));
    if (!o) return NULL;
    if (!((Prop *)o)->static_asset) return NULL;
    o->cls->init(o);
    obj_set_active(o, 1);
    world_register(o);
    if (by) hold(o, by, (int)w[6]);
    ((Prop *)o)->flags |= PROPF_BARD;   /* vtable +0xb0 */
    return o;
}

static void h_prop_place(struct Obj *o, const float p[4], const float e[4])
{
    obj_set_position(o, p[0], p[1], p[2]);
    obj_set_rotation(o, e[0], e[1], e[2]);
}
static void h_prop_gravity(struct Obj *o, int on)                             /* 0x8ffa0 */
{
    Prop *p = prop_of(o);
    if (p) p->flags = (p->flags & ~(uint32_t)PROPF_BARD_GRAVITY) | (on ? PROPF_BARD_GRAVITY : 0);
}
static void h_prop_release(struct Obj *o, int created)
{
    Prop *p = prop_of(o);
    if (p) p->flags &= ~(uint32_t)PROPF_BARD;
    if (!created) return;
    if (o->parent) {
        if (o->parent->anim_ctl) anim_ctl_detach(o->parent->anim_ctl, o);
        o->parent = NULL;
    }
    obj_set_active(o, 0);
    world_unregister(o, o->type);
}

static void h_particle_hold(uint32_t element, struct Obj *by, int hand)
{
    PfxElem *e = pfx_get_element((int32_t)element);
    if (!e || !e->obj) return;
    hold(&e->obj->obj, by, hand);
    e->obj->parent = by;
}

/* ---- effects and sounds ---------------------------------------------------------------------- */

static void euler_of(const float q[4], float e[4])
{
    float m[16];
    cam_quat_matrix(q, m);
    pfx_matrix_euler((const float (*)[4])m, e);
}

static uint32_t h_particle_start(uint32_t effect, const float pos[4], const float rot[4])
{
    float e[4];
    euler_of(rot, e);
    return (uint32_t)pfx_generate((int32_t)effect, pos, e, -1.0f);
}

static int h_particle_move(uint32_t id, const float pos[4], const float rot[4])
{
    PfxElem *el = pfx_get_element((int32_t)id);
    if (!el || !el->obj) return 0;
    float e[4];
    euler_of(rot, e);
    obj_set_position(&el->obj->obj, pos[0], pos[1], pos[2]);
    obj_set_rotation(&el->obj->obj, e[0], e[1], e[2]);
    return 1;
}

static void h_particle_stop(uint32_t id, int soft) { pfx_destroy((int32_t)id, soft); }

static void h_sfx_at(uint32_t id, const float pos[4]) { sound_play_sfx((int)id, 1.0f, 0.0f, pos, -1.0f, 0, 0); }

void bard_game_connect(void)
{
    bard_hooks.load_stream = music_bard_load;
    bard_hooks.play_stream = music_bard_play;
    bard_hooks.sfx_at = h_sfx_at;
    bard_hooks.letterbox = h_letterbox;
    bard_hooks.camera_on = h_camera_on;
    bard_hooks.camera_off = h_camera_off;
    bard_hooks.hold_player = h_hold_player;
    bard_hooks.pause_others = h_pause_others;
    bard_hooks.hide_kind = h_hide_kind;
    bard_hooks.find_actor = h_find_actor;
    bard_hooks.find_prop = h_find_prop;
    bard_hooks.player = h_player;
    bard_hooks.hero = h_hero;
    bard_hooks.actor_take = h_actor_take;
    bard_hooks.actor_place = h_actor_place;
    bard_hooks.actor_heading = h_actor_heading;
    bard_hooks.actor_anim = h_actor_anim;
    bard_hooks.actor_mouth = h_actor_mouth;
    bard_hooks.actor_effect = h_actor_effect;
    bard_hooks.actor_trail = h_actor_trail;
    bard_hooks.actor_anim_set = h_actor_anim_set;
    bard_hooks.actor_release = h_actor_release;
    bard_hooks.create_actor = h_create_actor;
    bard_hooks.create_prop = h_create_prop;
    bard_hooks.prop_place = h_prop_place;
    bard_hooks.prop_gravity = h_prop_gravity;
    bard_hooks.prop_release = h_prop_release;
    bard_hooks.particle_hold = h_particle_hold;
    bard_hooks.actor_collide = h_actor_collide;
    bard_hooks.particle_start = h_particle_start;
    bard_hooks.particle_move = h_particle_move;
    bard_hooks.particle_stop = h_particle_stop;
    bard_player_alive = h_player_alive;
    player_hooks.unfreeze = bard_unpause_everyone;
    trigger_hooks.player_can_trigger = bard_player_can_trigger;
}
