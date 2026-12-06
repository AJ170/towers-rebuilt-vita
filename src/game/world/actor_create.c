/* The level's characters: CYoGameData::CreateActor and CActor's constructor and Init.
 *
 * Replaces (Xbox; the port follows it): CreateActor 0xf3430 (PS2 0x118810), the CActor
 * constructor 0x82c10 (PS2 0x1264d0) over CAnimObj's 0x85ec0, ClGameObj's 0x8cf70 and
 * CCollObj's 0xde660, CActor::Init 0x82d70 (PS2 0x126370), CBrain::SetBody (PS2 0x12de80),
 * ClNoamController::GetBoundingSphereRadius 0x263f0.
 *
 * A character record (types 1 the hero, 2 the fellowship / friends, 3 and 0x17 enemies) holds,
 * after its name: +0x04 the position, +0x10 the rotation, +0x1c the mesh's name (asset list 2 =
 * tag 100), +0x20 the animation set's (list 3 = tag 150), +0x24 a texture's (list 0 = tag 300)
 * and two optional ones (+0x28 / +0x2c), +0x30 the enemy kind (0xb and 0x5e are wargs, which
 * get the bigger ClActorWarg), +0x34 the pickup an enemy drops, +0x38 the hero's respawn
 * point: a hero record is only made when that is the checkpoint the game starts from.
 * Each character gets a CBrain (types 1, 2, 3, 0x17) whose current target-weighting set says
 * who it fights: bit 0 enemies, bit 1 the good side, bit 2 (the hero) ...
 *
 * The port keeps the parts the original embeds in CActor as separate blocks the Obj points
 * at: the collision part (CollObj), the MotionManager (+0x130), the CAnimStateController
 * (+0x3d8) and the brain (+0x494, its own allocation in the original too).
 */
#include "world/level_heap.h"
#include "actor_create.h"
#include "actor.h"
#include "brain.h"
#include "collision.h"
#include "gameobj.h"
#include "scene.h"
#include "service.h"
#include "../anim/animobj.h"
#include "../anim/figure.h"
#include "../fx/pfx.h"
#include "gamedb.h"
#include "../player/player.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

/* the record's character kinds that are wargs (ClActorWarg: only Update differs) */
#define WARG_KIND_A 0x0b
#define WARG_KIND_B 0x5e

const Bundle *actor_assets;    /* the level bundle CreateActor looks the assets up in */
int32_t actor_respawn_point;   /* ClGameConfig::getRespawn()->v[0] for the hero records */

typedef struct {
    Obj obj;
    CollObj coll;
    MotionManager motion;
    AnimStateController asc;
} ActorBlock;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

/* CYoGameData's asset lists (+0x2784 on the Xbox) are filled newest first: the last asset of
 * the tag with that name is the one found */
static const uint8_t *find_asset(uint32_t tag, uint32_t name)
{
    const Bundle *b = actor_assets;
    if (!b || !name) return NULL;
    for (uint32_t i = b->count; i-- > 0;)
        if (bundle_tag(b, i) == tag && bundle_name(b, i) == name) return bundle_data(b, i);
    return NULL;
}

/* the constructors' defaults (CEngineObj, ClScriptObj, CCollObj, ClGameObj, CAnimObj, CActor) */
static void actor_construct(ActorBlock *ab, const uint8_t *record, uint32_t hash)
{
    Obj *o = &ab->obj;
    CollObj *k = &ab->coll;
    script_object_init_fields(o, record, hash);
    /* CCollObj (0xde660): +0x110 &= ~0x10 | 0xd60, +0x112 bit 3 off, +0x124 |= 6, mask 7,
     * fall speed -2 */
    o->flags100 = (uint8_t)((o->flags100 & ~0x10) | 0x60);
    o->flags101 |= 0x0d;
    o->flags102 &= (uint8_t)~0x08;
    o->flags114 |= OBJ_IS_SCRIPT | OBJ_IS_COLL;
    k->obj = o;
    o->coll = k;
    k->coll_type = 0;
    k->coll_mask = 7;
    k->radius = 0.0f;
    o->grav = 0.0f;
    o->fall_speed = -2.0f;
    k->coll_class = COLL_CLASS_PLAIN;
    /* ClGameObj (0x8cf70) */
    gameobj_init_fields(o);
    o->turn_speed = 80.0f;
    /* CAnimObj (0x85ec0) with its state controller (0x52fb0) */
    anim_state_init(&ab->asc);
    ab->asc.actor = o;
    o->anim_state = &ab->asc;
    animobj_init_fields(o);
    /* CActor (0x82c10) */
    o->struck_time = o->struck_tilt = o->struck_twist = 0.0f;
    o->struck_quat[0] = o->struck_quat[1] = o->struck_quat[2] = 0.0f;
    o->struck_quat[3] = 1.0f;
    o->flags114 |= OBJ_IS_ACTOR;
    o->breath_time = 0.0f;
    o->brain = NULL;
    o->flags49c = 0;
    o->pathroom_req = NULL;
    o->ground_tri = NULL;
    o->link_target = o->lock_target = NULL;
    o->struck_by = NULL;
    o->cliff_cam = 0;
    o->kill_counted = 0.0f;
    o->burning = o->shield_flame = 0;
    memset(o->flames, 0, sizeof o->flames);
    o->shield_particle = 0;
    o->blast_launched = 0;
    k->coll_type = 1;           /* setCollisionType(1): a cylinder */
    k->mass = 100.0f;
    o->fall_timer = o->stand_up_timer = -1.0f;
    o->burn_started = 0;
    o->burn_lit = 0;
    /* MotionManager (Xbox +0x130) */
    motion_set_master(&ab->motion, o);
    o->motion = &ab->motion;
    o->room = -1;
    o->light = -1;
}

/* CBrain::SetBody (Xbox 0x53960, PS2 0x12de80): the body, the controller's actor, no requests,
 * and the goto point 100 ahead of it (0xb6090 round its position at its heading) */
static void brain_set_body(Brain *b, Obj *o)
{
    b->body = o;
    b->ctrl.actor = o;          /* CBrainStateController::SetBody (0x55ef0) */
    b->goto_req = b->aux_req = NULL;
    player_orbit(o, 100.0f, o->rot.z, b->goto_pos);
}

static void give_brain(Obj *o, uint64_t fights)
{
    Brain *b = level_alloc(sizeof *b);
    brain_init(b);
    o->brain = b;
    brain_set_body(b, o);
    WeightingSet *s = &b->sets[b->set_index & 1];
    s->q8 = fights;
}

Obj *actor_create(const uint8_t *record, uint32_t hash)
{
    int type = (int)rd32(record);
    const uint8_t *d = record + 8 + rd32(record + 4);
    int32_t kind = (int32_t)rd32(d + 0x30);
    int32_t respawn = (int32_t)rd32(d + 0x38);
    if (type == OBJT_ACTOR1 && respawn != actor_respawn_point) return NULL;
    ActorBlock *ab = level_alloc(sizeof *ab);
    Obj *o = &ab->obj;
    actor_construct(ab, record, hash);
    o->cls = &actor_class;
    if (kind == WARG_KIND_A || kind == WARG_KIND_B) {
        /* ClActorWarg (0x877d0): its own Update / SetActive (vtable 0x1743c8) and the
         * three-body collision */
        o->cls = &warg_class;
        ab->coll.coll_class = COLL_CLASS_WARG;
        ab->coll.parts = 3;
    }
    /* the assets (+0x450 the mesh, +0x44c the animation set, +0x454.. the textures) */
    o->anim_mesh_data = find_asset(100, rd32(d + 0x1c));
    o->anim_set_data = find_asset(150, rd32(d + 0x20));
    o->anim_asset[0] = find_asset(300, rd32(d + 0x24));
    if (rd32(d + 0x28)) o->anim_asset[1] = find_asset(300, rd32(d + 0x28));
    if (rd32(d + 0x2c)) o->anim_asset[2] = find_asset(300, rd32(d + 0x2c));
    if (type == OBJT_ACTOR3 || type == OBJT_ACTOR4) o->drop_type = (int32_t)rd32(d + 0x34);
    /* SetPosition (+0x28), SetRotation (+0x2c), the MotionManager's position and rotation
     * (+0x64 / +0x68) */
    obj_set_position(o, rdf(d + 4), rdf(d + 8), rdf(d + 12));
    obj_set_rotation(o, rdf(d + 16), rdf(d + 20), rdf(d + 24));
    MotionManager *mm = o->motion;
    mm->pos[0] = o->pos.x; mm->pos[1] = o->pos.y; mm->pos[2] = o->pos.z; mm->pos[3] = 1.0f;
    mm->rot[0] = o->rot.x; mm->rot[1] = o->rot.y; mm->rot[2] = o->rot.z; mm->rot[3] = 1.0f;
    o->prev_pos = o->pos;
    switch (type) {
    case OBJT_ACTOR1:   /* the hero: fights enemies (bit 2) */
        give_brain(o, 4);
        o->flags49c = (o->flags49c & ~6u) | 1;
        o->brain->b120 = 1;         /* Xbox brain +0x118 (PS2 +0x120) */
        o->flags100 &= (uint8_t)~4;
        break;
    case OBJT_ACTOR2:   /* the fellowship */
        o->flags49c &= ~7u;
        give_brain(o, 1 | 2);
        o->flags100 &= (uint8_t)~4;
        break;
    case OBJT_ACTOR3: case OBJT_ACTOR4:
        o->flags49c &= ~7u;
        give_brain(o, 2 | 1);
        break;
    default:            /* a cinematic's (0x1a2a0): nobody's target, without a brain */
        o->flags49c &= ~7u;
        break;
    }
    return o;
}

/* ClGameObj::setEnemyDBID (Xbox 0x8c850, PS2 vtable +0xb0 / Xbox +0xac) and CActor's
 * (0x86b30): the enemy database record's values into the object, then for a character with a
 * figure a random size (the figure's root scale: 1 + (r - 0.5) x SIZE_VARIANCE) that also scales
 * the collision radius. Offsets in the comments are the Xbox object's. */
void actor_set_enemy_db_id(Obj *o, int id)
{
    o->enemy_id = id;                                       /* +0x2f0 */
    if (id == -1) return;
    const EnemyRecord *e = enemy_db_record(id);
    if (!e) return;
    o->health = o->max_health = e->max_hp;                  /* +0x2fc / +0x300 */
    o->arrow_count = o->max_arrows = (int16_t)e->max_arrows;       /* +0x304 / +0x306 (without the most, a refill took them all) */
    o->range_far = e->vision_range;                         /* +0x318 */
    o->dist_engage = e->hearing_range;                      /* +0x31c */
    o->dist_player_range = e->missile_range;                /* +0x320 */
    o->dist_archer = e->far_engage_range;                   /* +0x324 */
    o->reach = e->near_engage_range;                        /* +0x328 */
    o->attacker_range = e->attacker_range;                       /* +0x32c */
    o->melee_range0 = e->melee_range[0];                            /* +0x330 */
    o->melee_range1 = e->melee_range[1];                       /* +0x334 */
    o->melee_range2 = e->melee_range[2];                       /* +0x338 */
    o->player_melee_range = e->melee_targeting_range;       /* +0x33c */
    o->player_bow_range = e->ranged_targeting_range;        /* +0x340 */
    o->dist_hold = e->nearest_range;                        /* +0x344 */
    o->lose_dist = e->leader_too_far;                       /* +0x348 */
    o->follow_near = e->leader_good;                        /* +0x34c */
    o->follow_close = e->leader_nearest;                    /* +0x350 */
    o->range_flat = e->ignore_height_diff;                  /* +0x354 */
    o->no_targeting = e->is_rider;                          /* +0x355 */
    o->periph_angle = e->periph_range;                      /* +0x358 */
    o->kind2_dot = (float)cos((double)e->periph_range);     /* +0x364 (the angle +0x358) */
    o->kind3_dot = (float)cos((double)e->central_cone_range);   /* +0x360 (+0x35c) */
    o->react_delay = e->reaction_speed;                     /* +0x368 */
    o->engage_cost = e->attacker_value;                     /* +0x36c */
    o->pivot_height = e->collision_radius;                  /* +0x2ac */
    o->turn_speed = e->turn_rate;                           /* +0x308 */
    o->anim_speed_var = e->anim_variance;                   /* +0x310 */
    o->anim_speed_base = e->anim_speed;                     /* +0x30c */
    o->bump_speed = e->kb_dist;                             /* +0x314 */
    o->max_attackers = e->max_attackers;                    /* +0x370 */
    /* 0x8c7d0: who may target it (+0x3a4) from GOOD, BAD, FELLOWSHIP, (BOSS), PLAYER */
    uint32_t t = e->targeted_by[0] ? 0x800006u : 0u;
    t = e->targeted_by[1] ? t | 8u : t & ~8u;
    t = e->targeted_by[2] ? t | 4u : t & ~4u;
    t = e->targeted_by[4] ? t | 2u : t & ~2u;
    o->targeted_by = t;
    o->target_weight = e->target_value;                     /* +0x3a8 */
    o->attack_value = e->attack_value;                      /* +0x3ac */
    if (o->coll) o->coll->mass = e->mass;                   /* +0x2a8 */
    /* CActor: the size */
    struct AnimController *c = o->anim_ctl;
    if (c && c->fig) {
        double r = pfx_rand();
        double v = (double)e->size_variance;
        c->fig->root_scale = (float)((r * v - v * 0.5) + 1.0);
        o->pivot_height = (float)((double)c->fig->root_scale * (double)o->pivot_height);
    }
    if (o->coll) o->coll->radius = o->pivot_height;
}
