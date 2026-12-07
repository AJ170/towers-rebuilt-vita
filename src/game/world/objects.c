/* Object registry and level object loading - see object.h. */
#include "player/second.h"
#include "player/versus.h"
#include "player/coop.h"
#include "world/level_heap.h"
#include "../camera/camera.h"
#include "object.h"
#include "../level.h"
#include "decals.h"
#include "look_bindings.h"
#include "../fx/trails.h"
#include "sectors.h"
#include "machine.h"
#include "service.h"
#include "gamedb.h"
#include "collision.h"
#include "pathmap.h"
#include "scene.h"
#include "encounter.h"
#include "projectile.h"
#include "bodies.h"
#include "triggers.h"
#include "triggerobj.h"
#include "boulders.h"
#include "flocks.h"
#include "pickup.h"
#include "spawner.h"
#include "blast.h"
#include "prop.h"
#include "../fx/pfx.h"
#include "actor.h"
#include "actor_create.h"
#include "brain.h"
#include "../player/player.h"
#include "sound.h"
#include "levelobjs.h"
#include "crowds.h"

#include <stdio.h>

#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "../script/lua.h"

World world;
/* each type's list once more as a row of addresses, made anew when it has changed (world_row) */
static struct { Obj **v; int n, cap; unsigned made, changes; } row[OBJT_COUNT];
int world_status;

void world_reset(void)
{
    memset(&world, 0, sizeof world);
    for (int t = 0; t < OBJT_COUNT; t++) row[t].changes++;
}

void world_register(Obj *o)
{
    if (o->type < 0 || o->type >= OBJT_COUNT) return;
    o->next = world.lists[o->type];
    world.lists[o->type] = o;
    row[o->type].changes++;
    world.count++;
    /* first free slot from hash & 0x7ff (no bound: the original loops until it finds one) */
    uint32_t i = o->hash & 0x7FF;
    while (world.table[i]) i = (i + 1) & 0x7FF;
    world.table[i] = o;
}

/* CYoGameData's removal (Xbox 0x198d0, with the table's 0x197b0): the lists from `type` on (0x20 =
 * all of them) are searched for the object, which is unlinked, counted off and its table slot
 * emptied. The table slot is found by probing from its hash for an entry with the same hash
 * (empty slots are stepped over: the first object with that hash loses its slot). */
void world_unregister(Obj *o, int type)
{
    int t = type == 0x20 ? 0 : type;
    if (t < 0 || t >= 0x20 || !o) return;
    for (; t < 0x20 && t < OBJT_COUNT; t++) {
        Obj *prev = NULL;
        for (Obj *p = world.lists[t]; p; prev = p, p = p->next) {
            if (p != o) continue;
            if (prev) prev->next = p->next;
            else world.lists[t] = p->next;
            row[t].changes++;
            world.count--;
            uint32_t i = o->hash & 0x7FF;
            for (uint32_t n = 0; n <= 0x800; n++, i = (i + 1) & 0x7FF)
                if (world.table[i] && world.table[i]->hash == o->hash) { world.table[i] = NULL; break; }
            return;
        }
    }
}

Obj *world_get_obj(uint32_t hash)
{
    uint32_t i = hash & 0x7FF;
    for (uint32_t n = 0; n <= 0x800; n++, i = (i + 1) & 0x7FF) {
        Obj *o = world.table[i];
        if (o && o->hash == hash) return o;
    }
    return NULL;
}

int world_player_asked;   /* (how often a script asked for "playerObj": the second hero's set-up, script/ldo.c) */
Obj *get_obj(const char *name)
{
    static uint32_t player_hash;
    if (!player_hash) player_hash = lua_hash_string("playerObj");
    uint32_t h = lua_hash_string(name);
    if (h == player_hash) { world_player_asked++; return second_lookup(world.player); }
    Obj *o = world_get_obj(h);
    if (o && o == world.player) world_player_asked++;
    return second_lookup(o);
}

int world_row(int t, Obj ***v)
{
    if (row[t].made != row[t].changes || (row[t].n ? row[t].v[0] : NULL) != world.lists[t]) {
        int n = 0;
        for (Obj *o = world.lists[t]; o; o = o->next) n++;
        if (n > row[t].cap) {
            Obj **more = realloc(row[t].v, ((size_t)n + 64) * sizeof *more);
            if (!more) { *v = NULL; return -1; }
            row[t].v = more;
            row[t].cap = n + 64;
        }
        n = 0;
        for (Obj *o = world.lists[t]; o; o = o->next) row[t].v[n++] = o;
        row[t].n = n;
        row[t].made = row[t].changes;
    }
    *v = row[t].v;
    return row[t].n;
}

/* A level has about a thousand objects, most of them doing nothing, and each lies somewhere else in the memory: on the Vita the walk
 * itself was what took the time (a fetch from memory each, one after the other). So the ones to come are asked for a little ahead, from
 * the row of their addresses. The order and what happens when a call takes objects out or puts them in are the list's. */
void world_foreach(uint32_t mask, void (*fn)(Obj *o, void *ctx), void *ctx)
{
    for (int t = 0; t < 32; t++) {
        if (!(mask >> t & 1) || !world.lists[t]) continue;
        Obj **v, *o = world.lists[t], *next;
        int n = world_row(t, &v);
        const unsigned was = row[t].changes;
        for (int i = 0; i < n; i++) {
            if (i + 4 < n) { __builtin_prefetch(v[i + 4]); __builtin_prefetch((const char *)v[i + 4] + 32); }
            o = v[i];
            next = o->next;     /* fetched before the call, like the original iterator */
            fn(o, ctx);
            o = next;
            if (row[t].changes != was) break;
            if (i + 1 == n) o = NULL;
        }
        for (; o; o = next) {   /* (the list has changed: along its links) */
            next = o->next;
            fn(o, ctx);
        }
    }
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

/* the level bundle being loaded (createSiegeLadder finds its prop and texture there) */
static const Bundle *level_assets;

/* createFlockerObj (0xf5a70): a flock in a box (kind 0 flies, 1 swims) and its birds, each a figure without a brain
   (createFlockActor 0xf5310) that the flock moves */
static void flock_create(const uint8_t *record)
{
    const uint8_t *d = record + 8 + rd32(record + 4);
    float lo[4], hi[4];
    memcpy(lo, d + 0x18, 12);
    memcpy(hi, d + 0x24, 12);
    lo[3] = hi[3] = 1.0f;
    int n = (int)rd32(d + 0x34), g = flock_request((int)rd32(d + 0x30), lo, hi);
    for (int i = 0; i < n && g; i++) {
        uint8_t *r = level_alloc(0x100);
        if (!r) return;
        uint32_t head[2] = { OBJT_FLOCKER, 24 };
        memcpy(r, head, 8);
        snprintf((char *)r + 8, 24, "flock%d_%d", g, i);
        memcpy(r + 32 + 0x1c, d + 0xc, 12);             /* model, animations, texture */
        Obj *o = actor_create(r, gamedb_hash((const char *)r + 8));
        if (!o || !o->anim_mesh_data || !o->anim_set_data) continue;
        o->cls->init(o);
        obj_set_active(o, 1);
        flock_add_actor(g, o);
        world_register(o);
    }
}

static const ObjClass placeholder_class = { "placeholder", NULL, NULL, NULL, NULL, NULL, NULL, NULL };

Obj *world_load_object(const uint8_t *record, uint32_t hash);
/* (the second hero's weapons) a copy of a level object: its record copied, under another hash, made and started as
   the load does; NULL when its record is not in the level's file */
Obj *world_clone_object(Obj *o, uint32_t hash_xor)
{
    const Bundle *b = level_assets;
    if (!b || !o || !o->record) return NULL;
    for (uint32_t i = 0; i < b->count; i++) {
        if (bundle_tag(b, i) != 500 || bundle_data(b, i) != (const uint8_t *)o->record) continue;
        uint32_t size = bundle_asset_size(b, i);
        uint8_t *r = level_alloc(size);
        if (!r || size < 16) return NULL;
        memcpy(r, o->record, size);
        Obj *n = world_load_object(r, o->hash ^ hash_xor);
        if (!n) return NULL;
        if (n->cls && n->cls->init) n->cls->init(n);
        obj_set_active(n, 1);
        return n;
    }
    return NULL;
}

Obj *world_load_object(const uint8_t *record, uint32_t hash)
{
    int type = (int)rd32(record);
    Obj *o = NULL;
    switch (type) {
    case OBJT_NONE: case 0x20:
        return NULL;
    case OBJT_SCRIPT: case OBJT_SCRIPT2: case OBJT_SCRIPT3:
        o = script_object_create(record, hash);
        break;
    case OBJT_ACTOR1: case OBJT_ACTOR2: case OBJT_ACTOR3: case OBJT_ACTOR4:
        o = actor_create(record, hash);            /* CreateActor */
        break;
    case OBJT_CAMERA:
        o = camera_object_create(record, hash);    /* CreateCamera */
        break;
    case OBJT_TRIGGER:
        o = trigger_object_create(record, hash);   /* CreateTriggerObj */
        break;
    case OBJT_ANIM_MACHINE:
        o = anim_machine_create(record, hash);     /* + ASManager::AddMachine */
        break;
    case OBJT_BRAIN_MACHINE:
        o = brain_machine_create(record, hash);    /* + BSManager::AddMachine */
        break;
    case OBJT_SPAWNER:
        o = spawner_create(record, hash);          /* CreateSpawner */
        break;
    case OBJT_SIEGE_LADDER:
        o = siege_ladder_create(record, hash, level_assets);   /* createSiegeLadder */
        break;
    case OBJT_PROP: case OBJT_PROP2:
        o = prop_create(record, hash);             /* CreateProp */
        break;
    case OBJT_LOOKAT:
        o = lookat_create(record, hash);           /* 0xf1f40 */
        break;
    case OBJT_LIGHT:
        light_create(record);                      /* 0xf2810: ClWorld's light list, no object */
        return NULL;
    case OBJT_PARTICLE:
        o = pfx_level_create(record, hash);        /* createParticle 0xf1880 */
        break;
    case OBJT_CINEMATIC:
        o = cinematic_create(record, hash, level_assets);   /* CreateCinematic 0xf5810 */
        break;
    case OBJT_PATROL_PATH:
        o = patrol_path_create(record, hash);      /* 0xf1ce0 */
        break;
    case OBJT_SOUND_PATH:
        o = sound_path_create(record, hash);       /* 0xf1d80 */
        break;
    case OBJT_MUSIC_CHANGE:
        o = music_change_create(record, hash);     /* 0xf1e90 */
        break;
    case OBJT_EFFECT:
        o = effect_create(record, hash, level_assets);      /* 0xf4dd0 */
        break;
    case OBJT_COLLISION_PLANE:
        o = coll_plane_create(record, hash);       /* 0xf1ff0 */
        break;
    case OBJT_PROJECTILE:
        proj_create_from_record(record, hash);     /* CreateProjectile 0xf4800: the manager's pool */
        return NULL;
    case OBJT_INSTANCED_ANIM:
        crowd_create(record, level_assets);        /* createInstancedAnimation 0xf4fa0 */
        return NULL;
    case OBJT_PICKUP:
        o = pickup_create(record, hash, level_assets);      /* createPickup 0xf4380 (most go to the manager's pool) */
        if (!o) return NULL;
        break;
    case OBJT_FLOCKER:
        flock_create(record);                               /* createFlockerObj 0xf5a70 */
        return NULL;
    default:
        if (type < 0 || type >= OBJT_COUNT) {
            plat_log(PLAT_LOG_WARN, "An object of unknown type was encountered (%d)", type);
            return NULL;
        }
        /* (types 0x0a, 0x19, 0x1a: no record of these in the levels; the Xbox prints the warning
         * above for them) a placeholder so that names resolve */
        o = level_alloc(sizeof *o);
        o->cls = &placeholder_class;
        o->hash = hash;
        o->name = (const char *)record + 8;
        o->type = type;
        o->record = record;
        break;
    }
    if (o) world_register(o);
    return o;
}

/* the init walk at the end of parseBFFEntries (PS2 0x10eff0): every object's Init (vtable
 * +0x08); the first hero record's character becomes the player (+0x49c low bits = 1, then
 * ClPlayer::initAfterLoad); then EventManager::EventActivate (SetActive(1), vtable +0x38) */
static void init_one(Obj *o, void *ctx)
{
    int *player_done = ctx;
    if (!*player_done && o->type == OBJT_ACTOR1 && o != second_hero) {
        o->flags49c = (o->flags49c & ~7u) | 1;
        if (o->cls && o->cls->init) o->cls->init(o);
        player_init_after_load(o);
        *player_done = 1;
    } else if (o->cls && o->cls->init) {
        o->cls->init(o);
    }
    obj_set_active(o, 1);
}

/* the level's collision world (tag 0) as the collision code reads it; NULL = none (a PS2
 * "PSWB" world: its VU0 collision blocks are not ported) */
static WorldColl level_world;

void (*world_unload_hook)(void);

void world_unload_level(void)
{
    if (world_unload_hook) world_unload_hook();
    /* ClGameModePlay::exit -> CYoGameData::ResetAll: the requests and messages first (they
     * point at objects), the managers' tables, the object lists and table */
    services_reset();
    msg_reset();
    flock_manager_reset();
    crowd_manager_init();          /* (port guard: the groups' instances are the level heap's) */
    machine_managers_reset();
    world_coll_clear_objects();    /* (the objects' collision blocks are in the level heap) */
    scene_init();
    encounter_init();
    proj_manager_init();
    pickup_manager_init();
    body_manager_init();
    trigger_manager_init();
    boulder_manager_init();
    blast_manager_init();
    sound_reset();                 /* ClGameSound::reset 0xc4010 */
    world_reset();
    cam_level_start_camera = NULL;
    camera_player = NULL;
    coll_world = NULL;
    world_sectors_reset();
    memset(&level_world, 0, sizeof level_world);
    actor_assets = NULL;
    prop_assets = NULL;
    level_assets = NULL;
    /* Port guard: statics the original never clears at a level change. They point into the heap
     * that ClMemory::reset hands back; the Xbox then reads whatever the next level put there, the
     * port would read freed memory (docs/verification.md, "Pointers kept across a level change").
     * Cleared the way the original itself drops them. */
    if (actor_closest_attacker) {   /* Die 0x838e0 / clearAttackNotifyData: timer 0, distance 1e8 */
        actor_closest_timer = 0.0f;
        actor_closest_dist = 1e8f;
        actor_closest_attacker = NULL;
    }
    /* the port's separately held level data (the original had these in the level heap too) */
    pathmap_free(&pathmap);        /* PathMapManager::Reset */
    gamedb_free();
    pfx_level_reset();             /* the particle asset copy */
    /* ClMemory::reset: everything else the level allocated */
    level_heap_reset();
}

int world_load_level(const Bundle *b)
{
    world_unload_level();          /* (a port guard: the original always left the last level first) */
    world_reset();
    actor_assets = b;
    world_status = 0;
    msg_reset();
    machine_managers_reset();
    level_assets = b;
    pfx_level_reset();             /* initAndLoad: setHeaderInvalid, ClParticleManager::initialize */
    level_objects_reset();         /* (initAndLoad 0xf2c50: spLevelStartCinematic cleared) */
    for (uint32_t i = 0; i < b->count; i++) {
        if (bundle_tag(b, i) == BFF_TAG_SCRIPT &&
            script_set_data(bundle_data(b, i), bundle_asset_size(b, i)) != 0)
            return -1;
    }
    load_mark("scripts");
    /* parseBFFEntries: the world first (tag 0: ClWorld::loadFromMemory - here its collision
     * tree, read in place - ClSceneRegistration::initialize and the particles' world), the path
     * map (tag 950: PathMapManager::BuildPathRooms) and the gameplay databases (tags 910-980);
     * then, in table order, the particle effects (tag 700) and the objects (tag 500) */
    coll_world = NULL;
    pathmap_free(&pathmap);
    scene_init();
    encounter_init();
    proj_manager_init();
    pickup_manager_init();
    body_manager_init();
    trigger_manager_init();
    boulder_manager_init();
    flock_manager_init();
    crowd_manager_init();          /* ClInstancedAnimationManager::initialize (initAndLoad) */
    blast_manager_init();
    for (uint32_t i = 0; i < b->count; i++) {
        uint32_t tag = bundle_tag(b, i);
        if (tag == 0 && world_coll_open(&level_world, bundle_data(b, i), bundle_asset_size(b, i)) == 0) {
            coll_world = &level_world;
            world_sectors_load(bundle_data(b, i), bundle_asset_size(b, i));   /* (0x447e0's table) */
            world_coll_clear_objects();
            pfx_level_world(&level_world);
        } else if (tag == 950 && pathmap_build(&pathmap, bundle_data(b, i), bundle_asset_size(b, i)) != 0) {
            plat_log(PLAT_LOG_WARN, "level: path map %u not read", i);
            pathmap_free(&pathmap);
        }
    }
    load_mark("collision, paths");
    gamedb_free();
    prop_assets = b;               /* the asset lists CreateProp looks in */
    for (uint32_t i = 0; i < b->count; i++) {
        int tag = (int)bundle_tag(b, i);
        if (tag >= 910 && tag <= 980 && tag != 950) {
            const uint8_t *data = bundle_data(b, i);
            uint32_t size = bundle_asset_size(b, i);
            gamedb_load_bundle(&data, &size, &tag, 1);
        }
    }
    for (uint32_t i = 0; i < b->count; i++) {
        uint32_t tag = bundle_tag(b, i);
        if (tag == 700) pfx_level_asset(bundle_data(b, i), bundle_asset_size(b, i));
        else if (tag == 500) {
            if (versus_on && versus_arena_leaves_out(bundle_data(b, i), bundle_asset_size(b, i))) continue;
            Obj *made = world_load_object(bundle_data(b, i), bundle_name(b, i));
            if (made && made->type == OBJT_ACTOR1) second_build(bundle_data(b, i), bundle_asset_size(b, i), made);
        }
    }
    load_mark("databases, effects, objects");
    /* end of parseBFFEntries: InitMachines (not in Bard mode), then the init walk over all
     * types but the anim/brain machines */
    machine_init_all();
    load_mark("machines");
    int player_done = 0;
    world_foreach(0xFFFFCFFFu, init_one, &player_done);
    second_after_init();
    load_mark("objects' init");
    return 0;
}

static void update_one(Obj *o, void *ctx)
{
    float dt = *(const float *)ctx;
    if (o == second_hero) second_enter();      /* (his update with the player's statics his own) */
    if (o->cls && o->cls->update) o->cls->update(o, dt);
    if (o == second_hero) second_leave();
    o->flags101 &= 0x7F;
}

WorldHooks world_hooks;
uint8_t world_bard_mode;
float world_player_position[4];

/* CActor's vtable +0x50 (Xbox 0x801a0; the mask's other types have the same idea): an active
 * character that moved since its MotionManager last looked sets off the triggers it crossed -
 * from its old place to its new one, 3 up; the hero as 2, a fellowship member as 4, the rest
 * as 1 << type. Not under script control. */
static void check_triggers(Obj *o, void *ctx)
{
    (void)ctx;
    /* (types 0x11 and 0x16, projectiles and weapons, have their own +0x50: not ported) */
    if (o->type != OBJT_ACTOR1 && o->type != OBJT_ACTOR2 && o->type != OBJT_ACTOR3 &&
        o->type != OBJT_ACTOR4) {
        if (world_hooks.other_trigger_check) world_hooks.other_trigger_check(o);
        return;
    }
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) return;
    float prev[4], cur[4];
    if (o->motion) memcpy(prev, o->motion->pos, sizeof prev);
    else { prev[0] = o->prev_pos.x; prev[1] = o->prev_pos.y; prev[2] = o->prev_pos.z; prev[3] = 1.0f; }
    prev[2] = 3.0f + prev[2];
    prev[3] = prev[3] + 1.0f;
    cur[0] = o->pos.x; cur[1] = o->pos.y; cur[2] = 3.0f + o->pos.z; cur[3] = 1.0f + 1.0f;
    uint32_t mask;
    if (o->type == OBJT_ACTOR1 || o->type == OBJT_ACTOR2) mask = o != world.player ? 4u : 2u;
    else mask = 1u << (o->type & 31);
    if (o->script_controlled) return;
    if (cur[0] == prev[0] && cur[1] == prev[1] && cur[2] == prev[2] && cur[3] == prev[3]) return;
    trigger_check(o, cur, prev, mask);
}

int world_update(float delta_ms)
{
    /* step 1 (the PS2's debug keys; the Xbox has none) and step 2 */
    msg_sort_next_frame();                 /* MessageManager::SortNextFrameList */
    float ms = delta_ms <= 100.0f ? delta_ms : 100.0f;
    int ims = (int)ms;                     /* (FISTP, truncating) */
    float dt = ms * 0.001f;
    clock_mission_delta_sec = dt;
    if (world_hooks.bard_tick) world_hooks.bard_tick(ms);   /* ClBard::tick */
    /* ClScriptVM::tick: only the debugger's statistics */
    /* step 3 */
    if (!world_bard_mode) {
        if (world.player) {                /* (a level always has its hero; tests may not) */
            versus_frame(dt);
            coop_frame(dt);
            player_update(dt);             /* ClPlayer::update (it updates the camera) */
            world_player_position[0] = world.player->pos.x;
            world_player_position[1] = world.player->pos.y;
            world_player_position[2] = world.player->pos.z;
            world_player_position[3] = 1.0f;
            second_update_player(dt);
        }
    } else if (world_hooks.camera_update) {
        world_hooks.camera_update(ms);     /* ClGameCameraObj::update (the milliseconds) */
    }
    /* step 4, the managers (Xbox order: boulders, projectiles, pickups, particles, bodies, blasts,
     * triggers, flocks, gibs; subtitles; rain / snow; decals; instanced animation; wind) */
    boulder_manager_update(dt); /* ClBoulderManager::update */
    proj_manager_update(dt); /* ClProjectileManager::update */
    pickup_manager_update(); /* ClPickupManager::update */
    pfx_manager_update(dt);  /* ClParticleManager::update (before the object walk) */
    body_manager_update(dt); /* ClBodyManager::update */
    blast_manager_update(dt); /* ClBlastManager::update */
    trigger_manager_update(dt); /* ClTriggerManager::update */
    flock_manager_update(ims); /* ClFlockManager::update (the frame in ms) */
    if (world_hooks.gibs_update) world_hooks.gibs_update((float)ims);   /* ClGibsManager */
    if (world_hooks.subtitles_tick) world_hooks.subtitles_tick(dt);    /* ClSubtitleAsset::tick */
    if (world_hooks.weather_tick) world_hooks.weather_tick(dt);        /* ClRain (rain or snow) */
    decals_tick(ims);        /* ClDecalManager::tick */
    {   /* ClInstancedAnimationManager::tick, the rest below a millisecond carried on (as anim_ctl_whole_ms) */
        static double crowd_rest;
        double t = ms + crowd_rest;
        uint32_t whole = t > 0.0 && t < 1e6 ? (uint32_t)t : (uint32_t)(ims > 0 ? ims : 0);
        crowd_rest = t > 0.0 && t < 1e6 ? t - whole : 0.0;
        crowd_manager_tick(whole);
    }
    if (world_hooks.wind_tick) world_hooks.wind_tick(dt);              /* ClWind (the camera's direction) */
    /* step 5 */
    if (!world_bard_mode) brains_communicate(NULL);   /* CBrain::BrainsCommunicate */
    if (world_hooks.scene_pre_tick) world_hooks.scene_pre_tick();      /* ClSceneRegistration mode 1 */
    /* step 6: every object but the machines */
    world_foreach(0xFFFFCFFFu, update_one, &dt);
    /* step 7 */
    if (!world_bard_mode) {
        encounter_update(dt);   /* ClEncounter::Update */
        msg_handle_deferred();
        brains_communicate(NULL);
        look_frame_start();
        services_handle(dt);
        msg_handle_deferred();
    }
    /* step 8: the characters' and weapons' trigger checks, the path rooms emptied, the
     * floating texts */
    world_foreach(0xC2000Eu, check_triggers, NULL);
    pathmap_clear_occupants(&pathmap);
    if (world_hooks.floating_text_tick) world_hooks.floating_text_tick(ims);
    weapon_trails_tick(dt);  /* ClWeaponTrail::tick (the Xbox: first thing when it draws them) */
    return world_status;
}
