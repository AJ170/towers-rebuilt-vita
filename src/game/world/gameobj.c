/* ClGameObj (see gameobj.h). Written from the PS2 functions and checked against the Xbox. */
#include "gameobj.h"

#include <float.h>
#include "blast.h"
#include "brain.h"
#include "gamedb.h"
#include "pathmap.h"
#include "service.h"
#include "../anim/animstate.h"
#include "../player/versus.h"
#include "inputs.h"

GameObjHooks gameobj_hooks;

void gameobj_init_fields(Obj *o)
{
    o->proj_vel[0] = 0.0f; o->proj_vel[1] = 1.0f; o->proj_vel[2] = 0.0f; o->proj_vel[3] = 1.0f;   /* +0x394 */
    o->flags114 |= OBJ_IS_GAME;
    o->health = 1;
    o->max_health = 1;
    o->enemy_id = -1;
    o->weapon_id = -1;   /* Xbox +0x2f4 */
    o->drop_type = 9;    /* +0x2f8: nothing */
    o->water_height = 0.0f;   /* (CActor's constructor) */
    o->water_z = FLT_MAX;
    o->last_stand = NULL;
    o->damage_svc = NULL;
    o->anim_speed_base = 1.0f;
    o->anim_speed_var = 0.0f;
    o->weapon_damage = 1;   /* +0x374 / +0x378 (ClGameObj's constructor 0x8cf70) */
    o->damage_on = 1;
}

void gameobj_init(Obj *o)
{
    float p[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    o->room = pathmap_which_room(&pathmap, p);
    /* ClScriptObj::Init (Xbox 0x92250, ClGameObj::Init 0x8c470 calls it here): the script's
     * event handlers and OnInit (deferred); nothing without a loaded script VM (tests) */
    if (script_state) script_object_init(o);
    /* (CCollObj::Init next: the collision part, set up by its own code) */
    o->flags100 &= ~8;
    o->pivot_height = 0.0f;
}

int gameobj_apply_damage(Obj *o, int amount, int kind)
{
    (void)kind;   /* the Xbox does not look at it (the PS2 spares kind 6 the floor) */
    if (o->health < 1) return 0;
    o->health -= amount;
    if (o->flags100 & 4) {   /* never below 10 % of the maximum */
        /* the maximum is the virtual GetMaxHealth (vtable +0xa4): CActor's (0x82670) gives the
         * player 200 more per health upgrade; everyone else's is +0x300 */
        int floor = (int)((double)actor_get_max_health(o) * (double)0.1f);
        if (o->health < floor) {
            o->health = floor;
            return floor;
        }
    }
    if (o->last_stand && o->health < 1) {
        msg_trigger(o->last_stand, 1);
        o->health = 1;
        return 1;
    }
    if (o->health < 1) {
        if (!(o->flags114 & OBJ_IS_ACTOR)) {
            obj_die(o);
        } else {   /* a character: its death states take over */
            o->flags100 &= ~0x20;
            if (o->anim_state) anim_state_input(o->anim_state, INP_DIE);
            if (o->brain) brain_ctrl_input(&o->brain->ctrl, INP_BRAIN_DIE);
        }
        o->health = 0;
        if (o->type != 3 || !(o->flags49c & 0x2000)) msg_defer_simple(MSG_KILLING_BLOW, o, NULL, 0);
    }
    return o->health;
}

int obj_apply_damage(Obj *o, int amount, int kind)
{
    if (o->cls && o->cls->apply_damage) return o->cls->apply_damage(o, amount, kind);
    return gameobj_apply_damage(o, amount, kind);
}

void gameobj_die(Obj *o)
{
    if ((o->flags100 & 1) || (o->flags100 & 4)) return;
    o->health = 0;
    const EnemyRecord *e = o->enemy_id != -1 ? enemy_db_record(o->enemy_id) : NULL;
    if (e) {
        float pos[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
        float rot[4] = { o->rot.x, o->rot.y, o->rot.z, 0.0f };
        if (e->destroy_particle >= 0 && gameobj_hooks.particle)
            gameobj_hooks.particle(e->destroy_particle, pos, rot);
        if (e->destroy_sound >= 0 && gameobj_hooks.sound) gameobj_hooks.sound(e->destroy_sound, pos);
        if (e->explosion_type != -1) blast_create(e->explosion_type, pos, o);
    }
    msg_defer_simple(MSG_DIE, o, NULL, 0);   /* OnDie */
}

void obj_die(Obj *o)
{
    if (o->cls && o->cls->die) o->cls->die(o);
    else gameobj_die(o);
}

void gameobj_ressurect(Obj *o)
{
    o->health = actor_get_max_health(o);     /* SetHealth(GetMaxHealth()): the hero's with his upgrades */
}

void gameobj_set_active(Obj *o, int on)
{
    if (!on) {
        o->flags101 &= ~0x10;
        return;
    }
    o->flags101 |= 0x10;
    /* vtable +0x64 / +0x68 (0x92330 / 0x92360): its position and rotation copied into its
     * MotionManager's record (+0x140 / +0x150); nothing moves */
    if (o->motion) {
        MotionManager *mm = o->motion;
        mm->pos[0] = o->pos.x; mm->pos[1] = o->pos.y; mm->pos[2] = o->pos.z; mm->pos[3] = 1.0f;
        mm->rot[0] = o->rot.x; mm->rot[1] = o->rot.y; mm->rot[2] = o->rot.z; mm->rot[3] = 1.0f;
        o->prev_pos = o->pos;   /* (the same words as mm->pos in the original: service.h) */
    }
}

/* Service::RemoveReqsWithMaster (Xbox 0xc7970): one service's requests of `o`, but not
 * those that end by themselves (die condition 1) */
static void remove_reqs_with_master(Service *s, Obj *o)
{
    for (Request *r = s->head; r; r = r->next)
        if (r->master == o && REQ_DIECOND(r) != 1) {
            r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
            s->count--;
        }
}

void gameobj_handle_message(Obj *o, int type, Msg *m)
{
    switch (type & 0xffff) {
    case MSG_BEGIN_DAMAGING:   /* BeginDamaging: one ClDamage request at a time */
        if (o->damage_svc) return;
        o->damage_svc = services.services[SVC_DAMAGE];
        damage_create(m->sender, o, m->w14.i, m->w18.i, m->w1c.i);
        break;
    case 0x35:   /* EndDamaging */
        if (o->damage_svc) {
            remove_reqs_with_master(o->damage_svc, o);
            o->damage_svc = NULL;
        }
        break;
    case MSG_SINGLE_DAMAGE:   /* SingleDamage */
        if (versus_mates(m->sender, o)) break;      /* (the port's Team Deathmatch) */
        obj_apply_damage(o, m->w14.i, 0);
        break;
    }
    script_object_handle_message(o, type, m);
}
