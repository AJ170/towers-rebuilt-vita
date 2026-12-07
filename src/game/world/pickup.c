/* Pickups - see pickup.h.
 *
 * Quirks kept:
 * - checkPickups asks every object in CYoGameData's pickup list first and ignores the answers,
 *   then the manager's pickups until one is taken: a pickup in both (all the manager's) is
 *   asked twice, so one in reach gets two Pickup messages (the second finds it taken).
 * - requestPickup with 6 or more of a type releases the oldest of that type first; with an
 *   empty pool it still counts one more of the type (the Xbox then adds a NULL element; the
 *   port adds nothing) and hands out nothing.
 * - handlePickup with no health left (types 0, 1, 4, 5) does nothing at all, not even despawn.
 * - The duration is compared only while it is positive; a pickup with flag bit 3 never times out
 *   and is never despawned for leaving the active sectors.
 * - The manager's reset forgets its pool (the level's pickup objects are added again).
 * The port only treats objects of `pickup_class` in the pickup list as pickups (the level
 * loader's unported records of that type are placeholders).
 */
#include "pickup.h"
#include "../player/versus.h"
#include "gamedata.h"
#include "gamedb.h"
#include "gameobj.h"

#include "../bundle.h"
#include "level_heap.h"

#include <math.h>
#include <string.h>

PickupHooks pickup_hooks;
PickupManager pickup_manager;

#define PICKUP_LIFETIME 60.0f   /* types 0-7: a minute (Xbox 0x1707a4) */
#define HEAL_FRACTION 0.25f     /* type 0 heals a quarter of the most health (0x170580) */
#define PARTICLE_RISE 3.0f      /* the effect starts this far above the pickup (0x18ac50) */

typedef double D;

static void class_update(Obj *o, float dt) { pickup_update((PickupObj *)o, dt); }
const ObjClass pickup_class = { "ClPickupObj", NULL, class_update, pickup_handle_message, NULL, NULL, NULL, NULL };

static int32_t ftol(D v)   /* the CRT's _ftol (0xff7bc): a chop */
{
    if (v != v || v >= 2147483648.0 || v <= -2147483649.0) return INT32_MIN;
    return (int32_t)v;
}

static int player_hp(void) { return prog_hooks.hp ? prog_hooks.hp() : 0; }
static int player_max_hp(void) { return prog_hooks.max_hp ? prog_hooks.max_hp() : 0; }
static PlayerStats *player_stats(void) { return gcfg_stats(gcfg_hero()); }   /* ClPlayer::getPlayerStats */

/* ---- ClPickupObj ------------------------------------------------------------------------- */

void pickup_construct(PickupObj *p, int type)                                /* 0x8f3a0 */
{
    memset(p, 0, sizeof *p);
    p->obj.cls = &pickup_class;
    p->obj.type = OBJT_PICKUP;
    /* the CGameObj base's defaults (Xbox +0x110..+0x112 = 60 7d 02, +0x124 = 0x17) */
    p->obj.flags100 = 0x60;
    p->obj.flags101 = 0x7d;
    p->obj.flags102 = 0x02;
    p->obj.flags114 = OBJ_IS_ENGINE | OBJ_IS_SCRIPT | OBJ_IS_COLL | OBJ_IS_GAME;
    p->obj.flags114 |= OBJ_IS_PICKUP;
    p->pos_w = 1.0f;            /* (the CEngineObj position's w) */
    p->obj.weapon_id = -1;      /* the ClGameObj base's: no weapon (+0x2f4) */
    p->obj.drop_type = 9;       /* ... drops nothing (+0x2f8) */
    for (int i = 0; i < 4; i++) p->obj.offset_matrix[i][i] = 1.0f;   /* (the base's identity: the pool's ones were drawn shrunk to nothing) */
    p->type = type;
    p->static_data = 0;
    p->model = 0;
    p->timer = 0.0f;
    p->particle = 0;
    p->flags &= ~7u;
    p->particle_id = -1;
}

void pickup_setup(PickupObj *p, const float pos[4], int type)               /* 0x8f410 */
{
    p->flags &= ~1u;
    obj_set_position(&p->obj, pos[0], pos[1], pos[2]);
    p->type = type;
    p->timer = 0.0f;
    memcpy(p->spawn_pos, pos, sizeof p->spawn_pos);
    p->radius = 4.0f;
    p->height = 6.0f;
    if (pickup_hooks.update_bounds) pickup_hooks.update_bounds(p);
    PickupManager *m = &pickup_manager;
    int ok = type >= 0 && type < PICKUP_TYPES;
    p->static_mesh = ok ? m->static_mesh[type] : 0;
    p->mesh = ok ? m->mesh[type] : 0;
    p->anim = ok ? m->anim[type] : 0;
    p->diffuse = ok ? m->diffuse[type] : 0;
    p->particle_id = ok ? m->particle_id[type] : 0;
    p->gloss = 0;
    p->static_data = 0;
    const PickupRecord *r = pickup_db_record(0);
    if (r) {
        p->heal_small = r->healing_heal; p->orc_draught = r->orc_draught; p->cake_heal = r->cake_heal;
        p->cake = r->cake; p->small_arrows = r->small_arrows; p->large_arrows = r->large_arrows;
        p->elf_stone = r->elf_stone;
    }
    if (p->static_mesh) {   /* the static mesh asset's +0xc */
        uintptr_t v = 0;
        memcpy(&v, (const uint8_t *)p->static_mesh + 0xc, sizeof v < 4 ? sizeof v : 4);
        p->static_data = v;
    }
    if (p->mesh && p->anim) {
        p->model = pickup_hooks.model_create ? pickup_hooks.model_create(p) : 0;
        if (!p->model) return;
    }
    p->particle = 0;
    p->flags &= ~4u;
    p->obj.flags102 |= 2;
    p->duration = pickup_duration(p->type);
}

/* ---- the level's records (type 0x0e) ------------------------------------------------------- */

uint32_t pickup_look[PICKUP_TYPES][2];

static uintptr_t asset(const Bundle *b, uint32_t tag, uint32_t name)
{
    for (uint32_t i = name ? b->count : 0; i-- > 0;)
        if (bundle_tag(b, i) == tag && bundle_name(b, i) == name) return (uintptr_t)bundle_data(b, i);
    return 0;
}

static uint32_t rd(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

/* createPickup (0xf4380): word 0 = 0, a pickup somebody placed (position, rotation, its type), an object of the level that
   the scripts hand out (SpawnPickup); else one more for the manager's pool, from which the dead drop theirs - the first such
   record also says what each type looks like (n x static model, model, animation, texture, effect) */
Obj *pickup_create(const uint8_t *record, uint32_t hash, const Bundle *b)
{
    const uint8_t *d = record + 8 + rd(record + 4);
    PickupObj *p = level_alloc(sizeof *p);
    if (!p) return NULL;
    uint32_t pooled = rd(d);
    if (pooled) {
        uint32_t n = rd(d + 4);
        for (uint32_t t = 0; t < n && t < PICKUP_TYPES; t++) {
            const uint8_t *r = d + 8 + 20 * t;
            pickup_set_static_mesh((int)t, asset(b, 200, rd(r)));
            pickup_set_mesh((int)t, asset(b, 100, rd(r + 4)));
            pickup_set_anim((int)t, asset(b, 150, rd(r + 8)));
            pickup_set_diffuse((int)t, asset(b, 300, rd(r + 12)));
            pickup_set_particle((int)t, (int32_t)rd(r + 16));
            pickup_look[t][0] = rd(r);
            pickup_look[t][1] = rd(r + 12);
        }
    }
    pickup_construct(p, pooled ? 0 : (int)rd(d + 0x1c));
    p->obj.hash = hash;
    p->obj.name = (const char *)record + 8;
    p->obj.record = record;
    if (pooled) {
        pickup_add_to_free_pool(p);
        return NULL;
    }
    float v[6];
    memcpy(v, d + 4, sizeof v);
    obj_set_position(&p->obj, v[0], v[1], v[2]);
    obj_set_rotation(&p->obj, v[3], v[4], v[5]);
    return &p->obj;
}

void pickup_spawn(PickupObj *p)                                              /* 0x8f640 */
{
    if (p->flags & 2) return;
    p->flags |= 2;
    if (p->particle_id != -1) {
        float at[4] = { p->obj.pos.x, p->obj.pos.y, (float)((D)p->obj.pos.z + PARTICLE_RISE), p->pos_w };
        static const float dir[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        p->particle = pickup_hooks.particle_create ? pickup_hooks.particle_create(p->particle_id, at, dir) : 0;
    }
    p->timer = 0.0f;
    p->flags &= ~4u;
}

void pickup_despawn(PickupObj *p)                                            /* 0x8f700 */
{
    if (!(p->flags & 2)) return;
    p->flags &= ~2u;
    if (p->particle) {
        if (pickup_hooks.particle_destroy) pickup_hooks.particle_destroy(p->particle);
        p->particle = 0;
    }
    p->flags |= 4;
}

void pickup_update(PickupObj *p, float dt)                                   /* 0x8f820 */
{
    if (!(p->flags & 2) || (p->flags & 5)) return;
    int active = pickup_hooks.sector_active ? pickup_hooks.sector_active(p) != 0 : 1;
    p->obj.flags101 = (uint8_t)((p->obj.flags101 & ~0x20) | (active ? 0x20 : 0));
    if (!active) {
        if (!(p->flags & 8)) pickup_despawn(p);
        return;
    }
    if (p->duration > 0.0f && p->timer > p->duration && !(p->flags & 8)) pickup_despawn(p);
    p->timer = (float)((D)dt + p->timer);
}

int pickup_is_useful(const PickupObj *p)                                     /* 0x8fb60 */
{
    PlayerStats *s = player_stats();
    switch (p->type) {
    case 0: case 1:
        return player_max_hp() != player_hp();
    case 2: case 3:
        return (int32_t)((uint32_t)ftol(s->mission_experience) + (uint32_t)s->skill_points) != 100000;
    case 4: case 5:
        return player_hp() != player_max_hp() ||
               (int32_t)((uint32_t)ftol(s->mission_experience) + (uint32_t)s->skill_points) != 100000;
    case 6: case 7: {
        int16_t *a = prog_hooks.arrows ? prog_hooks.arrows() : NULL;
        return a ? a[0] != a[1] : 0;
    }
    case 8:
        return 1;
    case 10: case 11: case 12: case 13: {
        int c = stats_pickup_from_class(p->type);
        return c != -1 && c != 9;
    }
    default:
        return 0;
    }
}

void pickup_handle(PickupObj *p)                                             /* 0x8f960 */
{
    int sound = -1;
    switch (p->type) {
    case 0:
        if (player_hp() <= 0) return;
        stats_heal(ftol((D)player_max_hp() * HEAL_FRACTION));
        sound = 0x9c5;
        break;
    case 1:
        if (player_hp() <= 0) return;
        stats_heal(player_max_hp());
        sound = 0x9c6;
        break;
    case 4:
        if (player_hp() <= 0) return;
        stats_heal(p->cake_heal);
        sound = 0x9c5;
        break;
    case 5:
        if (player_hp() <= 0) return;
        stats_heal(player_max_hp());
        sound = 0x9c6;
        break;
    case 6:
        stats_give_arrows(p->small_arrows);
        sound = 0x9d1;
        break;
    case 7:
        stats_give_arrows(p->large_arrows);
        sound = 0x9d1;
        break;
    case 8:
        stats_increment_max_experience(player_stats(), p->elf_stone);
        gcfg_inc_experience(gcfg_hero(), (float)p->elf_stone);
        sound = 0x9cd;
        break;
    default:
        break;
    }
    p->flags |= 1;
    if (sound > 0 && pickup_hooks.play_sfx) pickup_hooks.play_sfx(sound);
    pickup_despawn(p);
}

int pickup_check(PickupObj *p, Obj *actor, const float pos[4])              /* 0x8fce0 */
{
    if (!(p->flags & 2) || (p->flags & 1)) return 0;
    if (!pickup_is_useful(p)) return 0;
    if (world.player != actor) return 0;
    if (versus_on) return 0;                       /* (port: a match gives them out itself, to every player alike - versus.c) */
    /* (0x7f9e0) the pickup minus the point, the lanes rounded; SSE x*x + y*y */
    volatile float dx = (float)((D)p->obj.pos.x - pos[0]), dy = (float)((D)p->obj.pos.y - pos[1]);
    volatile float xx = dx * dx, yy = dy * dy;
    volatile float d2 = xx + yy;
    D d = sqrt((D)d2);
    if (!(d <= (D)p->radius)) return 0;            /* (NaN: not taken) */
    float dz = (float)((D)pos[2] - p->obj.pos.z);
    D adz = fabs((D)dz);
    if (!((D)p->height + p->height >= adz)) return 0;   /* (NaN: not taken) */
    msg_defer_simple(MSG_OBJECT_ENTER, &p->obj, actor, 0);
    return 1;
}

void pickup_handle_message(Obj *o, int type, Msg *m)                         /* 0x8fc60 */
{
    PickupObj *p = (PickupObj *)o;
    if ((p->flags & 2) && (uint16_t)type == MSG_OBJECT_ENTER) pickup_handle(p);
    gameobj_handle_message(o, type, m);                                      /* 0x8c4a0 */
}

/* ---- ClPickupManager --------------------------------------------------------------------- */

void pickup_manager_init(void)                                               /* 0x8edd0 */
{
    PickupManager *m = &pickup_manager;
    memset(m, 0, sizeof *m);
    for (int i = 0; i < PICKUP_TYPES; i++) m->particle_id[i] = -1;
}

float pickup_duration(int type)                                              /* 0x8ee60 */
{
    return (unsigned)type < 8 ? PICKUP_LIFETIME : 0.0f;
}

#define TYPE_OK(t) ((t) >= 0 && (t) < PICKUP_TYPES)
void pickup_set_static_mesh(int t, uintptr_t a) { if (TYPE_OK(t)) pickup_manager.static_mesh[t] = a; }
void pickup_set_mesh(int t, uintptr_t a) { if (TYPE_OK(t)) pickup_manager.mesh[t] = a; }
void pickup_set_anim(int t, uintptr_t a) { if (TYPE_OK(t)) pickup_manager.anim[t] = a; }
void pickup_set_diffuse(int t, uintptr_t a) { if (TYPE_OK(t)) pickup_manager.diffuse[t] = a; }
void pickup_set_particle(int t, int32_t id) { if (TYPE_OK(t)) pickup_manager.particle_id[t] = id; }

void pickup_add_to_free_pool(PickupObj *p)                                   /* 0x8f060 */
{
    PickupManager *m = &pickup_manager;
    if (!p || m->nelem >= PICKUP_ELEMS) return;
    m->elem[m->nelem] = (PickupElem){ p, 0.0f };
    m->free_[m->nfree++] = m->nelem++;
}

/* element k of the active list back to the pool (0x8eeb0) */
static void release(int k)
{
    PickupManager *m = &pickup_manager;
    int e = m->active[k];
    int t = m->elem[e].obj ? m->elem[e].obj->type : 0;
    memmove(m->active + k, m->active + k + 1, (size_t)(m->nactive - k - 1) * sizeof *m->active);
    m->nactive--;
    m->free_[m->nfree++] = e;
    m->num_pickups--;
    if (TYPE_OK(t)) m->per_type[t]--;
}

/* despawned, out of the object lists and the scene */
static void retire(PickupObj *p)
{
    pickup_despawn(p);
    world_unregister(&p->obj, OBJT_PICKUP);
    if (pickup_hooks.scene_unregister) pickup_hooks.scene_unregister(p);
}

PickupElem *pickup_request(int type)                                         /* 0x8f180 */
{
    PickupManager *m = &pickup_manager;
    if (m->nactive >= 0x40) return NULL;
    if (TYPE_OK(type) && m->per_type[type] >= 6) {
        for (int k = 0; k < m->nactive; k++) {
            PickupObj *p = m->elem[m->active[k]].obj;
            if (p->type != type) continue;
            retire(p);
            release(k);
            break;
        }
    }
    PickupElem *e = NULL;
    if (m->nfree > 0) {
        int i = m->free_[0];
        memmove(m->free_, m->free_ + 1, (size_t)--m->nfree * sizeof *m->free_);
        m->active[m->nactive++] = i;
        e = &m->elem[i];
    }
    if (TYPE_OK(type)) m->per_type[type]++;
    m->num_pickups++;
    return e;
}

void pickup_generate(const float a[4], const float b[4], int type)           /* 0x8f2e0 */
{
    PickupElem *e = pickup_request(type);
    if (!e) return;
    e->time = pickup_manager.elapsed;
    PickupObj *p = e->obj;
    if (!p) return;
    pickup_setup(p, b, type);
    obj_set_position(&p->obj, a[0], a[1], a[2]);
    obj_set_rotation(&p->obj, 0.0f, 0.0f, 0.0f);
    if (pickup_hooks.update_bounds) pickup_hooks.update_bounds(p);
    p->duration = pickup_duration(type);
    pickup_spawn(p);
    world_register(&p->obj);
    if (pickup_hooks.scene_register) pickup_hooks.scene_register(p);
}

int pickup_check_all(Obj *actor, const float pos[4])                         /* 0x8f0a0 */
{
    for (Obj *o = world.lists[OBJT_PICKUP]; o;) {
        Obj *next = o->next;
        if (o->cls == &pickup_class) pickup_check((PickupObj *)o, actor, pos);
        o = next;
    }
    PickupManager *m = &pickup_manager;
    for (int k = 0; k < m->nactive; k++)
        if (pickup_check(m->elem[m->active[k]].obj, actor, pos)) return 1;
    return 0;
}

void pickup_manager_update(void)                                             /* 0x8f230 */
{
    PickupManager *m = &pickup_manager;
    for (int k = 0; k < m->nactive;) {
        PickupObj *p = m->elem[m->active[k]].obj;
        if (p->flags & 4) {
            retire(p);
            release(k);
        } else {
            k++;
        }
    }
}
