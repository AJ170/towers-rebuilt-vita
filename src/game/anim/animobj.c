/* CAnimObj (see animobj.h). Written from the PS2 functions and checked against the Xbox. */
#include "world/level_heap.h"
#include "anim/animobj.h"
#include "world/actor.h"
#include "world/brain.h"
#include "world/collision.h"
#include "world/gameobj.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "world/inputs.h"

void (*animobj_base_handler)(Obj *o, int type, Msg *m) = gameobj_handle_message;

void animobj_init_fields(Obj *o)
{
    o->flags114 |= OBJ_IS_ANIM;   /* "an animated object" (HandleAnimTrigger looks at it) */
    o->anim_ctl = NULL;
    o->shadows = 6;
    o->anim_scale = 1.0f;
    o->f440 = -1;
    o->pivot_height = 1.5f;
    o->script_controlled = o->is_flocker = o->weapon_on = 0;
}

static int active(const Obj *o)
{
    return (o->flags101 & 0x10) && (o->flags101 & 0x40);
}

void animobj_update(Obj *o, float dt)
{
    if (active(o)) {
        o->hit_timer = dt + o->hit_timer;
        struct AnimController *c = o->anim_ctl;
        float a[3], b[3];
        anim_ctl_get_position(c, a);
        /* the frame in whole milliseconds (the original cuts toward zero; the port carries the rest on: anim_ctl_whole_ms) */
        float ms = (float)((double)dt * 1000.0);
        anim_ctl_update(c, anim_ctl_whole_ms(c, ms));
        anim_ctl_get_position(c, b);
        float s = o->anim_scale;
        float d[3] = { (b[0] - a[0]) * s, (b[1] - a[1]) * s, (b[2] - a[2]) * s };
        if (!o->script_controlled) anim_ctl_set_facing(c, (float)((double)o->rot.z + (double)3.14159265f));
        if (sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) > 0.0001f)
            obj_set_position(o, d[0] + a[0], d[1] + a[1], d[2] + a[2]);
    }
    /* under script control: onto what is under it (the virtual +0xc0, then the figure's
     * lighting through +0x44 / +0x48: drawing, left out) */
    if (active(o) && o->script_controlled) animobj_script_ground(o);
    o->flags100 &= ~8;
}

void animobj_init(Obj *o)
{
    gameobj_init(o);   /* ClGameObj::Init (Xbox 0x8c470) */
    o->hit_timer = 0.0f;
    struct AnimController *c = level_alloc(sizeof *c);   /* (new: the level heap) */
    if (c) anim_ctl_construct(c);
    o->anim_ctl = c;
    if (!c) return;
    anim_ctl_init(c, o->anim_set_data, o->anim_mesh_data, o->anim_asset[0], o->anim_asset[1],
                  o->anim_asset[2]);
    c->client = o;
    anim_ctl_set_position(c, o->pos.x, o->pos.y, o->pos.z);
    anim_ctl_set_facing(c, (float)((double)o->rot.z + (double)3.14159265f));
    if (o->anim_state) o->anim_state->ctl = c;   /* CAnimStateController::SetAnim (0x53550) */
    o->script_controlled = 0;
    /* the figure's view of its character (the Xbox reads these through the controller) */
    if (c->fig) {
        c->fig->recoil = o->struck_quat;
        c->fig->head_allowed = (o->flags114 & OBJ_IS_ACTOR) != 0;
        c->fig->head_frozen = o->script_controlled;
    }
}

void animobj_update_bounding_info(Obj *o)
{
    struct AnimController *c = o->anim_ctl;
    if (!c || !c->fig || !o->coll) return;
    float mn[4], mx[4], at[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    anim_ctl_get_bbox(c, mn, mx, o->parent ? at : NULL);
    collobj_set_axis_aligned(o->coll, mn[0], mx[0], mn[1], mx[1], mn[2], mx[2]);
}

void animobj_script_ground(Obj *o)
{
    if (!coll_world) return;
    float x = o->pos.x, y = o->pos.y, z = o->pos.z + 2.0f, w = 1.0f;
    CollArg a;
    memset(&a, 0, sizeof a);
    a.start[0] = x; a.start[1] = y; a.start[2] = z; a.start[3] = w;
    a.end[0] = x; a.end[1] = y; a.end[2] = z - 4.0f; a.end[3] = w + 1.0f;
    a.dir[0] = 0.0f; a.dir[1] = 0.0f; a.dir[2] = -4.0f; a.dir[3] = 1.0f;
    a.exclude[0] = o->coll;
    a.exclude[1] = NULL;
    a.type_mask = 1;
    a.tri_mask = 0;
    a.coll_mask = 2;
    world_point_collision_all(coll_world, &a);
    /* no hit: the Xbox looks 250 down for the ground's light only (0x44760, then 0x41dc0 or
     * the default 0x43f90) */
    if (!(a.flags & 1)) {
        if (actor_hooks.initial_tint && (o->flags114 & OBJ_IS_ANIM)) actor_hooks.initial_tint(o);
        return;
    }
    o->grav = 0.0f;
    o->fall_speed = -0.1f;
    float t = a.t;
    obj_set_position(o, a.dir[0] * t + x, y + a.dir[1] * t, z + a.dir[2] * t);
    /* CEngineObj::SetSectorIndex(sector, 0) (0x97920): +0x11a = the sector, +0x128 = 0 */
    o->sector_index = (uint16_t)a.sector;
    if (o->coll) {
        o->coll->material = (uint8_t)a.sector;
        o->coll->scene_word = (o->coll->scene_word & 0xffffu) | (uint32_t)a.sector << 16;
        o->coll->fixed_sector = 0;
    }
    /* the light of the triangle hit (0x41dc0), and the triangle kept */
    if (a.tri) {
        o->ground_tri = a.tri;
        float at[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
        if (actor_hooks.ground_tint && (o->flags114 & OBJ_IS_ANIM)) actor_hooks.ground_tint(o, a.tri, at);
    }
}

/* the state that plays is the one the trigger came from (or a linked / parry state for it). The port's: or the animation a
   script played once (PlayAnimation, not looping) - 16ROHAN2's executioner Raj ends his blow (91, played over his fighting
   state's 43) and, unheard, stood frozen ever after, his brain waiting for that end */
static int from_this_state(const Obj *o, const Msg *m)
{
    const struct AnimStateController *s = o->anim_state;
    if (!s || !s->machine || s->state < 0 || s->state >= MACHINE_MAX) return 0;
    const AnimState *st = s->machine->states[s->state];
    int anim = st->anim;
    return anim == m->trig.anim || anim == 1001 || anim == 1002 ||
           ((anim == 1004 || anim == 1003) && s->parry_anim == m->trig.anim) || s->wait ||
           (s->script_anim >= 0 && s->script_anim == m->trig.anim);
}

/* the brain hears of it at most every 0.2 s (Xbox 0x172340, a double) */
static void tell_brain(Obj *o, Msg *m)
{
    if (!((double)o->hit_timer > 0.2)) return;
    o->hit_timer = 0.0f;
    if (o->brain) brain_handle_message(o->brain, 0x2d, m);
}

static int is_warg(const Obj *o)   /* SfIsWarg 0x86be0 */
{
    return (o->flags114 & OBJ_IS_ACTOR) && (o->enemy_id == 0x5e || o->enemy_id == 0x0b);
}

void animobj_handle_message(Obj *o, int type, Msg *m)
{
    if (o->script_controlled || o->is_flocker) return;
    switch (type & 0xffff) {
    case MSG_COLLIDED:
        o->f440 = m->w14.i;
        break;
    case MSG_ANIM_TRIGGER:
        if (m->trig.kind == 1) {   /* the animation ended */
            if (!o->anim_state || !o->anim_state->machine || !from_this_state(o, m)) break;
            if (o->anim_state->script_anim == m->trig.anim) o->anim_state->script_anim = -1;
            anim_state_input(o->anim_state, INP_LOOPED);
            if (o == world.player) break;
            tell_brain(o, m);
        } else if (m->trig.kind == 3) {   /* a data trigger of kind 4: the +0x466 flag */
            if (m->trig.data && m->trig.data[0] == 4) o->weapon_on = m->trig.data[4] != 0;
        } else if (m->trig.kind == 10) {   /* near the end */
            if (!o->anim_state || !o->anim_state->machine || o == world.player || is_warg(o)) break;
            if (!from_this_state(o, m)) break;
            tell_brain(o, m);
        }
        break;
    case MSG_ATTACHMENT_UPDATE: {   /* SetMatrix: the matrix at +0x20 (copied first, as the original) */
        float mm[16];
        memcpy(mm, m->matrix, sizeof mm);
        engine_set_matrix(o, mm);
        break;
    }
    case MSG_SET_ANIM_MACHINE:   /* the anim machine and state to use */
        if (o->anim_state) anim_state_set_machine(o->anim_state, (AnimMachine *)m->sender, m->i0c);
        break;
    }
    if (animobj_base_handler) animobj_base_handler(o, type, m);
}

void animobj_set_position(Obj *o, float x, float y, float z)
{
    /* CCollObj::SetPosition (0xde630): the engine's, then UpdateBoundingInfo (vtable +0x6c) */
    engine_set_position(o, x, y, z);
    animobj_update_bounding_info(o);
    if (o->anim_ctl) anim_ctl_set_position(o->anim_ctl, x, y, z);
}

void animobj_set_model_orientation(Obj *o, const float v[4])
{
    if (!o->anim_ctl) return;
    o->anim_ctl->rot[0] = v[0];
    o->anim_ctl->rot[1] = v[1];
    o->anim_ctl->rot[2] = v[2];
    /* (the Xbox writes a fourth word too, at +0x60 - the controller's pad) */
}

void animobj_get_model_orientation(const Obj *o, float v[4])
{
    if (!o->anim_ctl) return;
    v[0] = o->anim_ctl->rot[0];
    v[1] = o->anim_ctl->rot[1];
    v[2] = o->anim_ctl->rot[2];
    v[3] = 0.0f;
}

void animobj_set_shadows(Obj *o, int on)
{
    o->shadows = on ? 6 : 2;
}

/* CAnimObj::SetActive (Xbox 0x869e0): ClGameObj's, then the same for everything attached */
void animobj_set_active(Obj *o, int on)
{
    gameobj_set_active(o, on);
    struct AnimController *c = o->anim_ctl;
    for (int i = 0; c && i < c->nattach; i++)
        if (c->attach[i].obj) obj_set_active(c->attach[i].obj, on);
}
