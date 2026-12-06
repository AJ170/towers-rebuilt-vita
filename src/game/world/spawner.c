/* ClSpawner (see spawner.h). Written from the PS2 functions and the Xbox's, checked against the
 * Xbox (oracle `spawner`). */
#include "world/level_heap.h"
#include "spawner.h"

#include <string.h>
#include "actor.h"
#include "brain.h"
#include "collision.h"
#include "gameobj.h"
#include "pathmap.h"
#include "scene.h"
#include "service.h"
#include "../anim/animstate.h"
#include "../player/player.h"
#include "platform.h"
#include "inputs.h"

SpawnerHooks spawner_hooks;

/* ---- ClLinkedList (Xbox 0xd0990 / 0xd09d0 / 0xd0ab0) ---------------------------------- */
static SpawnNode *list_remove_first(SpawnList *l)                             /* 0xd0990 */
{
    if (l->count < 1) return NULL;
    SpawnNode *n = l->head;
    if (l->tail == n) {
        l->tail = l->head = NULL;
    } else {
        l->head = n->next;
        n->next->prev = NULL;
    }
    n->next = n->prev = NULL;
    n->linked = 0;
    l->count--;
    return n;
}

static void list_add_tail(SpawnList *l, SpawnNode *n)                         /* 0xd09d0 */
{
    n->linked = 1;
    n->next = NULL;
    if (l->count++ != 0) {
        n->prev = l->tail;
        l->tail->next = n;
        l->tail = n;
        return;
    }
    n->prev = NULL;
    l->head = l->tail = n;
}

static void list_remove(SpawnList *l, SpawnNode *n)                           /* 0xd0ab0 */
{
    SpawnNode *nx = n->next, *pv = n->prev;
    if (!nx) {
        if (pv) {
            pv->next = NULL;
            l->tail = pv;
        } else {
            l->tail = l->head = NULL;
        }
    } else if (pv) {
        nx->prev = pv;
        pv->next = nx;
    } else {
        nx->prev = NULL;
        l->head = nx;
    }
    l->count--;
    n->next = n->prev = NULL;
    n->linked = 0;
}

static void list_clear(SpawnList *l) { l->count = 0; l->head = l->tail = NULL; }

/* ---- the objects ------------------------------------------------------------------------ */
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

typedef struct {
    Obj obj;
    CollObj coll;
    MotionManager motion;
    Spawner sp;
} SpawnerBlock;

/* the constructors' defaults: CEngineObj / ClScriptObj, CCollObj (0xde660), ClGameObj (0x8cf70),
 * ClSpawner (0x934c0) */
static Obj *spawner_construct(const uint8_t *record, uint32_t hash)
{
    SpawnerBlock *b = level_alloc(sizeof *b);
    Obj *o = &b->obj;
    CollObj *k = &b->coll;
    script_object_init_fields(o, record, hash);
    o->flags100 = (uint8_t)((o->flags100 & ~0x10) | 0x60);
    o->flags101 |= 0x0d;
    o->flags102 &= (uint8_t)~0x08;
    o->flags114 |= OBJ_IS_SCRIPT | OBJ_IS_COLL;
    k->obj = o;
    o->coll = k;
    k->coll_type = 0;
    k->coll_mask = 7;
    k->radius = 0.0f;
    k->coll_class = COLL_CLASS_PLAIN;
    {   /* BoundingInfo's constructor: every vector (0, 0, 0, 1) */
        BoundingInfo *bi = &k->bound;
        for (int i = 0; i < 6; i++) bi->plane[i][3] = 1.0f;
        for (int i = 0; i < 8; i++) bi->corner[i][3] = 1.0f;
        bi->centre[3] = bi->box_min[3] = bi->box_max[3] = 1.0f;
    }
    o->grav = 0.0f;
    o->fall_speed = -2.0f;
    gameobj_init_fields(o);
    motion_set_master(&b->motion, o);
    o->motion = &b->motion;
    o->room = -1;
    o->spawner = &b->sp;
    list_clear(&b->sp.waiting);
    list_clear(&b->sp.spawned);
    o->flags114 |= OBJ_IS_SPAWNER;   /* a spawner (wSpawnedAllDead looks for it) */
    o->cls = &spawner_class;
    return o;
}

/* vtable +0x64 / +0x68 (0x92330 / 0x92360): the MotionManager's record of the position and
 * rotation (Xbox +0x140 / +0x150) */
static void motion_record(Obj *o)
{
    MotionManager *mm = o->motion;
    if (!mm) return;
    mm->pos[0] = o->pos.x; mm->pos[1] = o->pos.y; mm->pos[2] = o->pos.z; mm->pos[3] = 1.0f;
    mm->rot[0] = o->rot.x; mm->rot[1] = o->rot.y; mm->rot[2] = o->rot.z; mm->rot[3] = 1.0f;
    o->prev_pos = o->pos;   /* (the same words as mm->pos in the original: service.h) */
}

static void motion_record_pos(Obj *g, const Obj *from)
{
    MotionManager *mm = g->motion;
    if (!mm) return;
    mm->pos[0] = from->pos.x; mm->pos[1] = from->pos.y; mm->pos[2] = from->pos.z; mm->pos[3] = 1.0f;
    g->prev_pos = from->pos;   /* (the same words as mm->pos in the original: service.h) */
}

Obj *spawner_create(const uint8_t *record, uint32_t hash)
{
    const uint8_t *data = record + 8 + rd32(record + 4);
    Obj *o = spawner_construct(record, hash);
    obj_set_position(o, rdf(data), rdf(data + 4), rdf(data + 8));
    obj_set_rotation(o, rdf(data + 12), rdf(data + 16), rdf(data + 20));
    return o;
}

/* the asset of `tag` named `name` (CYoGameData's lists are newest first: the last one wins) */
static const uint8_t *find_asset(const Bundle *b, uint32_t tag, uint32_t name)
{
    if (!b) return NULL;
    for (uint32_t i = b->count; i-- > 0;)
        if (bundle_tag(b, i) == tag && bundle_name(b, i) == name) return bundle_data(b, i);
    return NULL;
}

/* ClSiegeLadder's constructor (0x92ee0) on top of the spawner's */
static void siege_ladder_construct(Obj *o)
{
    Spawner *s = o->spawner;
    o->flags114 |= OBJ_IS_SIEGE_LADDER;    /* a ladder */
    s->prop = NULL;
    s->tint[0] = s->tint[1] = s->tint[2] = s->tint[3] = 1.0f;
    s->light_cell = 0;
    s->alpha = 1.0f;
    s->texture = NULL;
    o->flags100 |= 0x20;
    o->flags101 |= 0x01;          /* SetMovementCollidable(1) (0xdd5c0): +0x110 bit 8 ... */
    o->coll->coll_mask |= 2;      /* ... and mask bit 1 */
    o->coll->coll_type = 3;       /* setCollisionType(3) (0xdd4f0): an oriented box */
    s->last = NULL;
    o->coll->radius_xy = 0.5f;    /* +0x29c */
    o->cls = &siege_ladder_class;
}

Obj *siege_ladder_create(const uint8_t *record, uint32_t hash, const Bundle *assets)
{
    const uint8_t *data = record + 8 + rd32(record + 4);
    Obj *o = spawner_construct(record, hash);
    siege_ladder_construct(o);
    Spawner *s = o->spawner;
    s->prop_hash = rd32(data + 0x28);
    s->texture_hash = rd32(data + 0x2c);
    s->prop = find_asset(assets, 200, s->prop_hash);
    s->texture = find_asset(assets, 300, s->texture_hash);
    obj_set_position(o, rdf(data), rdf(data + 4), rdf(data + 8));
    obj_set_rotation(o, rdf(data + 12), rdf(data + 16), rdf(data + 20));
    motion_record(o);
    s->height = rdf(data + 0x24);   /* setHeight (0x92ac0) */
    return o;
}

/* ---- ClSpawner ------------------------------------------------------------------------- */
static int sector_on(const Obj *o)   /* ClWorld::isSectorActive of its scene word's sector */
{
    return !world_sector_off[o->coll ? (o->coll->scene_word >> 16) & 0xff : 0];
}

/* ClSceneRegistration::tick (0x42f40), then +0x110 bit 13 = its new sector is active */
void spawner_scene_tick(Obj *o)
{
    if (o->coll && coll_world) {
        int checked = 0;
        o->coll->scene_word = scene_tick(coll_world, o->coll, &checked);
    }
    o->flags101 = (uint8_t)((o->flags101 & ~0x20) | (sector_on(o) ? 0x20 : 0));
}

void spawner_init(Obj *o)                                                     /* 0x934a0 */
{
    Spawner *s = o->spawner;
    gameobj_init(o);   /* ClGameObj::Init (0x8c470) */
    /* ClScriptObj::Init (0x92250, scripts aside): MotionManager::SetMaster (0xc2cd0) */
    if (o->motion) motion_set_master(o->motion, o);
    if (o->coll) o->coll->radius = o->pivot_height;   /* (the same Xbox word, +0x2ac) */
    if (o->coll && coll_world) o->coll->scene_word = scene_register(coll_world, o->coll);
    for (int i = 0; i < SPAWN_POOL; i++) s->node[i].obj = NULL;
    s->pooled = 0;
    list_clear(&s->waiting);
    list_clear(&s->spawned);
}

void spawner_update(Obj *o, float dt)                                         /* 0x92fe0 */
{
    (void)dt;
    Spawner *s = o->spawner;
    if (!s || !sector_on(o) || !(o->flags101 & 0x10)) return;
    for (SpawnNode *n = s->waiting.head; n; n = n->next) {   /* back in the pool: off */
        Obj *g = n->obj;
        if (g->in_pool && (g->flags101 & 0x10)) obj_set_active(g, 0);
    }
    /* one that went back into its pool (AddToPool again) waits again; the move clears the
     * node's link, so the walk ends there as on the Xbox */
    for (SpawnNode *n = s->spawned.head; n; n = n->next) {
        Obj *g = n->obj;
        if (!g->in_pool) continue;
        list_remove(&s->spawned, n);
        list_add_tail(&s->waiting, n);
        g->flags102 |= 0x20;
    }
    spawner_scene_tick(o);
}

/* EventManager::EventSetHeading (0xc6260) -> CBrain::SetHeading (0x53e00): the body's heading
 * request unlocked (0xbf8f0) and the brain's goto point 100 ahead at `heading` (0xb6090) */
void brain_set_heading(Obj *g, float heading)
{
    Brain *b = g->brain;
    if (!b) return;   /* (the Xbox has no test: a character always has a brain) */
    Obj *body = b->body ? b->body : g;
    motion_unlock_heading(body->motion);
    player_orbit(body, 100.0f, heading, b->goto_pos);
}

Obj *spawner_spawn(Obj *o, int kind)                                          /* 0x930f0 */
{
    Spawner *s = o->spawner;
    if (!s || s->waiting.count < 1) return NULL;
    SpawnNode *n = list_remove_first(&s->waiting);
    Obj *g = n->obj;
    msg_defer_simple(MSG_SPAWN, g, NULL, 0);   /* Ressurect */
    g->in_pool = 0;
    obj_set_position(g, o->pos.x, o->pos.y, o->pos.z);
    motion_record_pos(g, o);
    if (g->flags114 & OBJ_IS_ACTOR) {   /* a character: facing the spawner's way */
        brain_set_heading(g, o->rot.z);
        if ((kind == 1 || kind == 2) && g->anim_state)   /* EventSetMotionState(6) (0xc63a0) */
            anim_state_input(g->anim_state, INP_STUN);
    }
    obj_set_rotation(g, g->rot.x, g->rot.y, o->rot.z);
    obj_set_position(g, o->pos.x, o->pos.y, o->pos.z);
    motion_record_pos(g, o);
    obj_set_active(g, 1);
    if (g->cls && g->cls->update) g->cls->update(g, 0.0f);
    g->flags102 &= (uint8_t)~0x20;
    float at[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    if (o->flags114 & OBJ_IS_SIEGE_LADDER) memcpy(at, s->end, sizeof at);   /* a ladder: its top */
    g->room = pathmap_which_room(&pathmap, at);
    list_add_tail(&s->spawned, n);
    return g;
}

int spawner_add_to_pool(Obj *o, Obj *g)                                       /* 0x93250 */
{
    Spawner *s = o->spawner;
    if (!s || !g || s->pooled >= SPAWN_POOL) return 0;
    SpawnNode *n = &s->node[s->pooled];
    n->obj = g;
    list_add_tail(&s->waiting, n);
    obj_set_active(g, 0);
    obj_set_position(g, o->pos.x, o->pos.y, o->pos.z);
    obj_set_rotation(g, g->rot.x, g->rot.y, o->rot.z);
    g->in_pool = 1;
    g->flags102 |= 0x20;
    s->pooled++;
    return 1;
}

int spawner_remove_from_pool(Obj *o, Obj *g)                                  /* 0x93320 */
{
    Spawner *s = o->spawner;
    if (!s) return 0;
    SpawnList *l = &s->spawned;
    SpawnNode *n;
    for (n = s->spawned.head; n && n->obj != g; n = n->next) {}
    if (!n) {
        l = &s->waiting;
        for (n = s->waiting.head; n && n->obj != g; n = n->next) {}
        if (!n) return 0;
    }
    list_remove(l, n);
    g->flags102 &= (uint8_t)~0x20;
    s->pooled--;
    return 1;
}

int spawner_obj_is_alive(Obj *o, Obj *g)                                      /* 0x93460 */
{
    Spawner *s = o->spawner;
    if (!s) return 0;
    for (SpawnNode *n = s->spawned.head; n; n = n->next)
        if (n->obj == g) return 0 < actor_health(g);   /* IsAlive (vtable +0xa0, 0x61260): health > 0 */
    return 0;
}

int spawner_num_alive(Obj *o)                                                 /* PS2 0x230210 */
{
    int k = 0;
    for (SpawnNode *n = o->spawner ? o->spawner->spawned.head : NULL; n; n = n->next)
        if (0 < actor_health(n->obj)) k++;   /* GetHealth (vtable +0x9c) */
    return k;
}

int spawner_all_dead(Obj *o)                                                  /* PS2 0x230280 */
{
    return spawner_num_alive(o) == 0;
}

Obj *obj_spawn(Obj *o, int kind)
{
    if (!o || !o->spawner) return NULL;
    if (o->flags114 & OBJ_IS_SIEGE_LADDER) return siege_ladder_spawn(o, kind);
    return spawner_spawn(o, kind);
}

/* Xbox vtable 0x174b60: SetPosition is CCollObj's (0xde630) with an empty UpdateBoundingInfo,
 * SetActive and HandleMessage ClGameObj's, Die and applyDamage too */
const ObjClass spawner_class = { "ClSpawner", spawner_init, spawner_update, gameobj_handle_message, NULL,
                                 NULL, NULL, gameobj_set_active };
