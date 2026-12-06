/* Particle effects as game objects: ClParticleObj and ClParticleManager, Xbox build.
 *
 * The manager owns 64 particle objects ("dynamicParticleObj0".."63", object type 9) and a list
 * entry for each; generateParticle takes the first free entry, places its object, starts the
 * effect on it and files the object in the level's type-9 list; the entry gets an id (1, 2,
 * ...). update ends the entries whose effect died (hard) or whose lifetime ran out (soft: the
 * patterns stop emitting and the object is ended once the last particle dies). When all 64 are
 * busy, the oldest is ended to make room.
 *
 * A particle object is a CCollObj: it is registered in the world tree (ClSceneRegistration)
 * while its effect runs and keeps a bounding box of the effect for it. Its Update (called with
 * the level's other objects) follows the object's position and rotation and ticks the system.
 *
 * Replaces (PS2 / Xbox): ClParticleManager::initialize 0x244b40 / 0x8e270, update 0x244a80 /
 * 0x8e360, generateParticle 0x244810 / 0x8e470, destroyParticle(id) 0x244640 / 0x8e1b0,
 * destroyParticle(obj) 0x244470 / 0x8e210, getParticleElement 0x244430 / 0x8e190 (and the
 * list part 0x8e150); ClLinkedList addAtTail 0x2092d0 / 0xd09d0, removeFirstElement 0x209310
 * / 0xd0990, removeElement / 0xd0ab0, findElement 0x2091e0 / 0xd0970; ClParticleObj ctor
 * 0x200d70 / 0x8e5d0 (CCollObj 0xde660, CEngineObj 0x97620), allocateSystem 0x200d10 /
 * 0x8e6a0, createParticleSystem 0x2009b0 / 0x8e770, destroyParticleSystem 0x200c30 / 0x8e710,
 * hardKill 0x200cb0 / 0x8e700, softKill 0x200cc0 / 0x8e6e0, isSystemDead 0x200480 / 0x8eb70,
 * Update 0x200580 / 0x8e9a0, UpdateBoundingInfo 0x200940 / 0x8e920 (BoundingInfo from a box
 * 0x6a1f0), SetActive 0x200280 / 0x8eb80, SetSectorActive 0x2001f0 / 0x8ec70.
 * Hooks: the world tree (register / unregister / tick), the sectors' active flags, detaching
 * from a parent bone or prop. HandleMessage 0x8eaa0: message 0x2e (following the parent, with
 * CEngineObj::SetMatrix 0x97980 and SetSectorIndex 0x97920) is pfx_obj_follow. Not ported:
 * drawing.
 */
#include "pfx.h"
#include "world/level_heap.h"

#include <math.h>
#include <stdio.h>
#include <string.h>


typedef double x87;

PfxManager pfx_mgr;
PfxObj pfx_objs[PFX_MGR_OBJS];
PfxElem pfx_elems[PFX_MGR_OBJS];
static char pfx_obj_names[PFX_MGR_OBJS][24];

static void no_obj(PfxObj *o) { (void)o; }
static int all_sectors_active(int sector) { (void)sector; return 1; }
void (*pfx_hook_obj_register)(PfxObj *o) = no_obj;
void (*pfx_hook_obj_unregister)(PfxObj *o) = no_obj;
void (*pfx_hook_obj_scene_tick)(PfxObj *o) = no_obj;
void (*pfx_hook_obj_detach)(PfxObj *o) = no_obj;
int (*pfx_hook_sector_active)(int sector) = all_sectors_active;
static int no_sector(const Obj *parent) { (void)parent; return 0; }
int (*pfx_hook_obj_sector)(const Obj *parent) = no_sector;

/* ---- the Xbox's +0x110 flags word (PS2 bytes +0x100..0x102) ------------------------------- */
uint32_t pfx_obj_flags(const PfxObj *o)
{
    return (uint32_t)o->obj.flags100 | (uint32_t)o->obj.flags101 << 8 | (uint32_t)o->obj.flags102 << 16 |
           (uint32_t)o->flags_hi << 24;
}

static void set_flags(PfxObj *o, uint32_t f)
{
    o->obj.flags100 = (uint8_t)f;
    o->obj.flags101 = (uint8_t)(f >> 8);
    o->obj.flags102 = (uint8_t)(f >> 16);
    o->flags_hi = (uint8_t)(f >> 24);
}

/* ---- ClLinkedList ------------------------------------------------------------------------- */
static void list_add_tail(PfxList *l, PfxElem *e)
{
    e->in_list = 1;
    e->next = 0;
    if (l->count++) {
        e->prev = l->tail;
        l->tail->next = e;
        l->tail = e;
    } else {
        e->prev = 0;
        l->head = l->tail = e;
    }
}

static PfxElem *list_remove_first(PfxList *l)
{
    if (l->count < 1) return 0;
    PfxElem *e = l->head;
    if (l->tail == e) l->head = l->tail = 0;
    else {
        l->head = e->next;
        l->head->prev = 0;
    }
    e->next = e->prev = 0;
    e->in_list = 0;
    l->count--;
    return e;
}

static void list_remove(PfxList *l, PfxElem *e)
{
    PfxElem *n = e->next, *p = e->prev;
    if (n) {
        if (p) { n->prev = p; p->next = n; }
        else { n->prev = 0; l->head = n; }
    } else if (p) {
        p->next = 0;
        l->tail = p;
    } else l->tail = l->head = 0;
    l->count--;
    e->next = e->prev = 0;
    e->in_list = 0;
}

static int list_find(const PfxList *l, const PfxElem *e)
{
    for (const PfxElem *p = l->head; p; p = p->next)
        if (p == e) return 1;
    return 0;
}

/* ---- ClParticleObj -------------------------------------------------------------------------- */
static void obj_class_update(Obj *o, float dt) { pfx_obj_update((PfxObj *)o, dt); }
static void obj_class_message(Obj *o, int type, Msg *m)                      /* 0x8eaa0 */
{
    if ((type & 0xffff) == 0x2e) pfx_obj_follow((PfxObj *)o, (const float (*)[4])m->matrix);
}
static const ObjClass pfx_obj_class = { "ClParticleObj", 0, obj_class_update, obj_class_message, 0, 0, 0, 0 };

static void identity(float m[4][4])
{
    memset(m, 0, 16 * sizeof(float));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
}

static void construct_base(PfxObj *o)
{
    memset(o, 0, sizeof *o);
    o->obj.cls = &pfx_obj_class;
    o->obj.type = OBJT_PARTICLE;
    set_flags(o, 0x27d60);   /* CEngineObj's 0x27000, then CCollObj: no 0x80000 / 0x10, | 0xd60 */
    o->obj.flags114 = OBJ_IS_ENGINE | OBJ_IS_SCRIPT | OBJ_IS_COLL | OBJ_IS_PARTICLE;   /* Xbox +0x124 */
    identity(o->obj.matrix);
    identity(o->obj.offset_matrix);
    o->pos_w = 1.0f;
    o->coll.obj = &o->obj;
    o->coll.pos_w = 1.0f;
    o->coll.coll_mask = 7;
    identity(o->local);
    identity(o->prev_matrix);
    o->rot_w = 1.0f;
    /* BoundingInfo's constructor (0x6aee0): points and planes (0, 0, 0, 1), the rest 0 */
    BoundingInfo *b = &o->coll.bound;
    for (int k = 0; k < 6; k++) b->plane[k][3] = 1.0f;
    for (int k = 0; k < 8; k++) b->corner[k][3] = 1.0f;
    b->centre[3] = b->box_min[3] = b->box_max[3] = 1.0f;
    pfx_system_construct(&o->system);
    for (int k = 0; k < PFX_SLOTS; k++) {
        pfx_pattern_construct(&o->patterns[k]);
        o->system.pattern[k] = &o->patterns[k];
    }
}

static void construct(PfxObj *o, int i)
{
    construct_base(o);
    snprintf(pfx_obj_names[i], sizeof pfx_obj_names[i], "dynamicParticleObj%d", i);
    o->obj.name = pfx_obj_names[i];
    o->obj.hash = 0;   /* SetNameWithAlloc does not hash: all 64 share hash 0 in the table */
}

/* UpdateBoundingInfo: the CCollObj's box = the effect's bounds (0x6a1f0) */
void pfx_obj_update_bounds(PfxObj *o)
{
    const float *mn = o->system.bbox_min, *mx = o->system.bbox_max;
    BoundingInfo *b = &o->coll.bound;
    float x0 = mn[0], x1 = mx[0], y0 = mn[1], y1 = mx[1], z0 = mn[2], z1 = mx[2];
    b->centre[3] = 1.0f;
    b->centre[0] = (float)(((x87)x0 + (x87)x1) * 0.5);
    b->centre[1] = (float)(((x87)y0 + (x87)y1) * 0.5);
    b->centre[2] = (float)(((x87)z0 + (x87)z1) * 0.5);
    for (int c = 0; c < 8; c++) {
        b->corner[c][0] = c & 4 ? x1 : x0;
        b->corner[c][1] = c & 2 ? y1 : y0;
        b->corner[c][2] = c & 1 ? z1 : z0;
        b->corner[c][3] = 1.0f;
    }
    x87 dx = ((x87)x1 - (x87)x0) * 0.5, dy = ((x87)y1 - (x87)y0) * 0.5;
    float dz = (float)(((x87)z1 - (x87)z0) * 0.5);
    x87 dx2 = dx * dx, dy2 = dy * dy;
    o->radius_xy = (float)sqrt(dx2 + dy2);
    b->sphere_radius = (float)sqrt((x87)dz * (x87)dz + dx2 + dy2);
    b->box_min[0] = x0; b->box_min[1] = y0; b->box_min[2] = z0; b->box_min[3] = 1.0f;
    b->box_max[0] = x1; b->box_max[1] = y1; b->box_max[2] = z1; b->box_max[3] = 1.0f;
    o->coll.radius = o->radius_xy;   /* +0x2ac <- the bounding info's +0x12c */
}

static void detach(PfxObj *o)   /* CEngineObj::DetachFromEngineObj 0x97950 */
{
    uint32_t f = pfx_obj_flags(o);
    if (f & 0x10000) {
        set_flags(o, f & ~0x10000u);
        o->parent = 0;
    }
}

int pfx_obj_create_system(PfxObj *o, uint32_t effect)
{
    if (!pfx_init_system(&o->system, effect)) return 0;
    o->effect = effect;
    identity(o->local);
    float e[4][4], id[4][4], r[4][4];
    identity(id);
    pfx_euler_matrix(o->obj.rot.x, o->obj.rot.y, o->obj.rot.z, e);
    pfx_mat_mul(id, e, r);   /* 0x25800: the identity times the angles' matrix */
    float pos[4] = { o->obj.pos.x, o->obj.pos.y, o->obj.pos.z, o->pos_w };
    pfx_system_start_at(&o->system, pos, r);
    pfx_obj_update_bounds(o);
    pfx_hook_obj_register(o);
    o->soft_killed = 0;
    set_flags(o, pfx_obj_flags(o) | 0x20000);
    detach(o);
    return 1;
}

void pfx_obj_destroy_system(PfxObj *o)
{
    pfx_hook_obj_unregister(o);
    pfx_system_release(&o->system);
    if (!o->parent) return;
    pfx_hook_obj_detach(o);   /* detachFromBone 0x860c0 / ClProp::detachParticleObj 0x90d20 */
    detach(o);
}

void pfx_obj_hard_kill(PfxObj *o) { pfx_system_hard_kill(&o->system); }

void pfx_obj_soft_kill(PfxObj *o)
{
    if (o->soft_killed) return;
    pfx_system_soft_kill(&o->system);
    o->soft_killed = 1;
}

int pfx_obj_dead(const PfxObj *o) { return pfx_system_is_dead(&o->system); }

void pfx_obj_set_sector_active(PfxObj *o, int on)
{
    uint32_t f = pfx_obj_flags(o);
    if (!on) pfx_system_hard_kill(&o->system);
    else if (!(f & 0x2000) && (f & 0x1000)) pfx_system_start(&o->system);
    set_flags(o, (f & ~0x2000u) | (on ? 0x2000u : 0));
}

void pfx_obj_set_active(PfxObj *o, int on)
{
    uint32_t f = pfx_obj_flags(o);
    if (on) {
        if (!(f & 0x1000)) {
            if (!o->parent) {
                pfx_obj_destroy_system(o);
                pfx_obj_create_system(o, o->effect);
            } else if (!o->soft_killed) {
                pfx_system_start(&o->system);
                o->soft_killed = 0;
                set_flags(o, pfx_obj_flags(o) | 0x20000);
            }
        }
        set_flags(o, pfx_obj_flags(o) | 0x1000);
        return;
    }
    if (f & 0x1000) {
        if (!o->parent) pfx_obj_soft_kill(o);
        else pfx_system_hard_kill(&o->system);   /* (the Xbox also checks the parent's flags here) */
    }
    set_flags(o, pfx_obj_flags(o) & ~0x1000u);
}

void pfx_obj_update(PfxObj *o, float dt)
{
    pfx_hook_obj_scene_tick(o);
    pfx_obj_set_sector_active(o, pfx_hook_sector_active(o->coll.material) != 0);
    if (!(pfx_obj_flags(o) & 0x2000)) return;
    float pos[4] = { o->obj.pos.x, o->obj.pos.y, o->obj.pos.z, o->pos_w }, m[4][4];
    pfx_system_set_position(&o->system, pos);
    pfx_euler_matrix(o->obj.rot.x, o->obj.rot.y, o->obj.rot.z, m);
    pfx_system_set_rotation(&o->system, m);
    if ((pfx_obj_flags(o) & 0x8000) || o->system.header[0x20] || o->system.soft_killed)
        pfx_system_tick(&o->system, dt);
    pfx_obj_update_bounds(o);
}

/* CEngineObj::SetMatrix (0x97980): the old matrix is kept, the position and the angles follow */
void pfx_obj_set_matrix(PfxObj *o, const float m[4][4])
{
    memcpy(o->prev_matrix, o->obj.matrix, sizeof o->prev_matrix);
    memcpy(o->obj.matrix, m, sizeof o->obj.matrix);
    o->obj.pos.x = m[3][0];
    o->obj.pos.y = m[3][1];
    o->pos_w = 1.0f;
    o->obj.pos.z = m[3][2];
    float a[4];
    pfx_matrix_euler(o->obj.matrix, a);
    o->obj.rot.x = a[0];
    o->obj.rot.y = a[1];
    o->obj.rot.z = a[2];
    o->rot_w = a[3];
}

/* message 0x2e: the parent (a bone or a prop) moved - the object's place on it times the
 * parent's matrix; it takes the parent's sector (CEngineObj::SetSectorIndex 0x97920). Other
 * messages go to ClScriptObj::HandleMessage (0x922a0), which does nothing for a particle
 * object (it handles no script events), so the port has no handler for them. */
void pfx_obj_follow(PfxObj *o, const float m[4][4])
{
    float r[4][4];
    pfx_mat_mul(o->local, m, r);
    pfx_obj_set_matrix(o, r);
    if (o->parent) {
        int s = pfx_hook_obj_sector(o->parent) & 0xff;
        o->coll.scene_word = (o->coll.scene_word & 0xffffu) | (uint32_t)s << 16;
        o->coll.material = (uint8_t)s;
        o->coll.fixed_sector = 0;
    }
}

/* ---- the level's own particle objects (record type 9) ---------------------------------------
 * CYoGameData::createParticle (Xbox 0xf1880): a ClParticleObj like the manager's, from the
 * level heap, with the record's name; Init is CCollObj::Init (0xdd650: ClScriptObj::Init, +0x110
 * bit 3 off, +0x2ac = 0), HandleMessage 0x8eaa0 ClScriptObj's for everything but 0x2e (the
 * parent's matrix), SetActive 0x8eb80. */
static void level_obj_init(Obj *o)
{
    PfxObj *p = (PfxObj *)o;
    script_object_init(o);
    o->flags100 &= (uint8_t)~8;
    p->coll.radius = 0.0f;
}
static void level_obj_set_active(Obj *o, int on) { pfx_obj_set_active((PfxObj *)o, on); }
static void level_obj_message(Obj *o, int type, Msg *m)
{
    obj_class_message(o, type, m);
    script_object_handle_message(o, type, m);
}
static const ObjClass pfx_level_class = { "ClParticleObj", level_obj_init, obj_class_update, level_obj_message, 0, 0, 0, level_obj_set_active };

PfxObj *pfx_level_of(Obj *o) { return o && o->cls == &pfx_level_class ? (PfxObj *)o : 0; }

Obj *pfx_level_create(const uint8_t *record, uint32_t hash)
{
    uint32_t nl;
    memcpy(&nl, record + 4, 4);
    const uint8_t *d = record + 8 + nl;
    uint32_t w[11];
    memcpy(w, d, sizeof w);
    PfxObj *o = level_alloc(sizeof *o);
    construct_base(o);   /* the constructor (0x8e5d0) and allocateSystem (0x8e6a0) */
    o->obj.cls = &pfx_level_class;
    o->obj.hash = hash;
    o->obj.name = (const char *)record + 8;
    o->obj.record = record;
    memcpy(&o->obj.type, record, 4);
    float f[6];
    memcpy(f, &w[2], sizeof f);
    /* SetPosition (CCollObj's 0xde630: + UpdateBoundingInfo), SetRotation */
    engine_set_position(&o->obj, f[0], f[1], f[2]);
    pfx_obj_update_bounds(o);
    engine_set_rotation(&o->obj, f[3], f[4], f[5]);
    if (w[0]) return 0;   /* (the Xbox leaves the object made and unregistered) */
    pfx_obj_create_system(o, w[8]);
    /* SetSectorIndex (0x97920): the sector byte, the fixed-sector word */
    o->coll.scene_word = (o->coll.scene_word & 0xffffu) | w[9] << 16;
    o->coll.material = (uint8_t)w[9];
    o->coll.fixed_sector = (int32_t)w[10];
    return &o->obj;
}

/* ---- ClParticleManager ---------------------------------------------------------------------- */

void pfx_manager_init(void)
{
    memset(&pfx_mgr, 0, sizeof pfx_mgr);
    pfx_mgr.next_id = 1;
    for (int i = 0; i < PFX_MGR_OBJS; i++) {
        construct(&pfx_objs[i], i);
        pfx_mgr.objs[i] = &pfx_objs[i];
        memset(&pfx_elems[i], 0, sizeof pfx_elems[i]);
        pfx_elems[i].obj = &pfx_objs[i];
        list_add_tail(&pfx_mgr.free, &pfx_elems[i]);
    }
}

PfxElem *pfx_get_element(int32_t id)
{
    for (PfxElem *e = pfx_mgr.used.head; e; e = e->next)
        if (e->id == id) return e;
    return 0;
}

static void give_back(PfxElem *e)   /* 0x8e150 */
{
    if (pfx_mgr.used.count > 0 && e && list_find(&pfx_mgr.used, e)) {
        list_remove(&pfx_mgr.used, e);
        list_add_tail(&pfx_mgr.free, e);
        pfx_mgr.num--;
    }
}

static void end_now(PfxElem *e)   /* the hard path of destroyParticle / update */
{
    PfxObj *o = e->obj;
    pfx_obj_hard_kill(o);
    pfx_obj_destroy_system(o);
    world_unregister(&o->obj, OBJT_PARTICLE);
    give_back(e);
}

static void destroy_elem(PfxElem *e, int soft)
{
    if (soft) pfx_obj_soft_kill(e->obj);
    else end_now(e);
}

void pfx_destroy(int32_t id, int soft)
{
    PfxElem *e = pfx_get_element(id);
    if (e) destroy_elem(e, soft);
}

void pfx_destroy_obj(PfxObj *o, int soft)
{
    for (PfxElem *e = pfx_mgr.used.head; e; e = e->next)
        if (e->obj == o) { destroy_elem(e, soft); return; }
}

int32_t pfx_generate(int32_t effect, const float pos[3], const float rot[3], float lifetime)
{
    if (effect == -1) return 0;
    if (pfx_mgr.used.count > PFX_MGR_OBJS - 1) {   /* all busy: end the oldest */
        PfxElem *old = 0;
        float t = 999999.0f;   /* 0x1744c0 */
        for (PfxElem *e = pfx_mgr.used.head; e; e = e->next)
            if (e->start < t) { t = e->start; old = e; }
        if (!old) return 0;
        pfx_destroy(old->id, 0);
        if (pfx_mgr.used.count > PFX_MGR_OBJS - 1) return 0;
    }
    PfxElem *e = list_remove_first(&pfx_mgr.free);
    if (!e) return 0;   /* (cannot happen: fewer than 64 busy) */
    list_add_tail(&pfx_mgr.used, e);
    pfx_mgr.num++;
    PfxObj *o = e->obj;
    e->start = pfx_mgr.elapsed;
    if (!o) return 0;
    engine_set_position(&o->obj, pos[0], pos[1], pos[2]);   /* CCollObj::SetPosition 0xde630: */
    pfx_obj_update_bounds(o);                                 /* + UpdateBoundingInfo */
    engine_set_rotation(&o->obj, rot[0], rot[1], rot[2]);
    if (!pfx_obj_create_system(o, (uint32_t)effect)) {
        give_back(e);
        return 0;
    }
    world_register(&o->obj);
    e->id = pfx_mgr.next_id;
    e->lifetime = lifetime;
    return pfx_mgr.next_id++;
}

void pfx_manager_update(float dt)
{
    pfx_mgr.elapsed = (float)((x87)pfx_mgr.elapsed + (x87)dt);
    PfxElem *e = pfx_mgr.used.head;
    while (e) {
        PfxElem *next = e->next;
        float life = e->lifetime;
        if (pfx_obj_dead(e->obj)) {
            PfxElem *f = pfx_get_element(e->id);
            if (f) end_now(f);
        } else if (!(life < 0.0f) && !((x87)pfx_mgr.elapsed - (x87)e->start <= (x87)life)) {
            PfxElem *f = pfx_get_element(e->id);
            if (f) pfx_obj_soft_kill(f->obj);
        }
        e = next;
    }
}
