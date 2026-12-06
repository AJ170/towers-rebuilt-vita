/* ClSceneRegistration: files every collidable object into the deepest node of the world's
 * collision tree whose box holds its bounding box, keeps the node lists and per-node counts
 * of objects below, gives each object its sector (the world sector under it), and the
 * object queries that walk the tree by those counts.
 *
 * Replaces (PS2 / Xbox): ClSceneRegistration::registerObject 0x241470 / 0x42ed0,
 * unregisterObject 0x241250 / 0x430a0, tick 0x241260 / 0x42f40; ClData ctor / 0x42900,
 * addObject 0x2417a0 / 0x42970, removeObject 0x241580 / 0x42dd0; ClObjectNode::
 * forceUpdateSector 0x241c30 / 0x427c0, findContainingNodeRecursive 0x241d90 / 0x42710 (the
 * re-filing step of registerObject / tick: Xbox 0x42d80); CCollObj::fullyContained 0x137380 /
 * 0xdd6a0 (vtable +0x70); ClWorld::getDefaultSectorIndex / 0x44620; ClCollision::
 * isSpherePenetratingObject 0x204990 / 0x69920 and isSphereIntersectionObject 0x2046b0 /
 * 0x6a160 with ClWorldCollisionNode::isSpherePenetratingRecursiveObject 0x25c660 / 0x463a0
 * and isSphereIntersectionRecursiveObject 0x25c4d0 / 0x464a0. The "dense" registration mode
 * (one flat list) is not used by the levels and is not ported.
 */
#include "scene.h"

#include <string.h>

SceneData scene;

static uint32_t rd32(const WorldColl *w, uint32_t off)
{
    uint32_t v = 0;
    if (off + 4 <= w->size) memcpy(&v, w->base + off, 4);
    return v;
}

/* ClData's constructor (Xbox 0x42900): entries 0..998 chained, the last one's next pointing
 * back to entry 998 (as in the original) */
void scene_init(void)
{
    memset(&scene, 0, sizeof scene);
    for (int i = 0; i < SCENE_MAX - 1; i++) {
        SceneEntry *e = &scene.entry[i];
        e->next = &scene.entry[i + 1];
        e->prev = i ? &scene.entry[i - 1] : NULL;
        e->active = 0;
        e->sector = -1;
        e->node = 0;
    }
    scene.entry[SCENE_MAX - 1].next = &scene.entry[SCENE_MAX - 2];
    scene.free_list = &scene.entry[0];
    scene.mode = 0;
}

/* ClWorld::getDefaultSectorIndex: the sector named "Default", else 0 */
int scene_default_sector(const WorldColl *w)
{
    int n = (int)rd32(w, 0x10);
    uint32_t table = rd32(w, 0x30);
    for (int i = 0; i < n; i++) {
        uint32_t rec = rd32(w, table + 4u * (uint32_t)i);
        if (rec + 8 <= w->size && memcmp(w->base + rec, "Default", 8) == 0) return i;
    }
    return 0;
}

/* ClObjectNode::forceUpdateSector: a fixed sector (+0x128 set) is the object's material; else
 * the sector of the triangle under it (a ray from 10 above to 900 below; | 0xffffff00), or
 * the "Default" sector */
static void force_update_sector(const WorldColl *w, SceneEntry *e)
{
    CollObj *o = e->obj;
    if (o->fixed_sector) { e->sector = o->material; return; }
    CollArg a;
    memset(&a, 0, sizeof a);
    a.start[0] = o->obj->pos.x; a.start[1] = o->obj->pos.y; a.start[2] = o->obj->pos.z + 10.0f; a.start[3] = 1.0f;
    a.end[0] = a.start[0]; a.end[1] = a.start[1]; a.end[2] = o->obj->pos.z - 900.0f; a.end[3] = 1.0f;
    a.dir[0] = 0.0f; a.dir[1] = a.start[1] - a.start[1]; a.dir[2] = a.end[2] - a.start[2]; a.dir[3] = 0.0f;
    a.coll_mask = 0xffffffffu;   /* (type mask 0: the triangles only, as ClWorld::isPointCollision) */
    world_point_collision_all(w, &a);
    e->sector = (a.flags & 1) ? (int32_t)((uint32_t)a.sector | 0xffffff00u) : scene_default_sector(w);
}

/* CCollObj::fullyContained(min, max) (vtable +0x70): its bounding box inside the box */
static int fully_contained(const CollObj *o, const float *mn, const float *mx)
{
    const float *a = o->bound.box_min, *b = o->bound.box_max;
    return mn[0] <= a[0] && mn[1] <= a[1] && mn[2] <= a[2] && b[0] <= mx[0] && b[1] <= mx[1] && b[2] <= mx[2];
}

static int counts_as_actor(const CollObj *o)
{
    int t = o->obj->type;
    return t == 3 || t == 0x17 || t == 2 || t == 1;
}

/* findContainingNodeRecursive: down into the first child that holds the object, counting it
 * in each node passed (+0x58 for actors, +0x5c for the rest), else filed in this node */
static void find_containing(const WorldColl *w, SceneEntry *e, uint32_t node)
{
    int n = (int)rd32(w, node + 0x44);
    for (int k = 0; k < n && k < 8; k++) {
        uint32_t c = rd32(w, node + 0x20 + 4u * (uint32_t)k);
        const float *mn = (const float *)(w->base + c), *mx = (const float *)(w->base + c + 0x10);
        if (!c || !fully_contained(e->obj, mn, mx)) continue;
        NodeRT *r = world_node_rt(node);
        if (r) {
            if (counts_as_actor(e->obj)) r->below_actors++;
            else r->below_others++;
        }
        find_containing(w, e, c);
        return;
    }
    e->node = node;
    node_register(node, e->obj);
}

/* the re-filing step (Xbox 0x42d80, inlined in tick): out of its node, then down from that
 * node when it still holds the object, else from the root. The counts of the old path are
 * not taken back (they are only on unregistering): moving objects inflate them. */
static void refile(const WorldColl *w, SceneEntry *e)
{
    uint32_t start = w->root;
    if (e->node) {
        node_unregister(e->node, e->obj);
        const float *mn = (const float *)(w->base + e->node), *mx = (const float *)(w->base + e->node + 0x10);
        if (fully_contained(e->obj, mn, mx)) start = e->node;
    }
    e->node = 0;
    find_containing(w, e, start);
}

static int entry_index(const SceneEntry *e) { return (int)(e - scene.entry); }

static void store_box(SceneEntry *e)
{
    const CollObj *o = e->obj;
    e->pos[0] = o->obj->pos.x; e->pos[1] = o->obj->pos.y; e->pos[2] = o->obj->pos.z; e->pos[3] = o->pos_w;
    memcpy(e->bmin, o->bound.box_min, 16);
    memcpy(e->bmax, o->bound.box_max, 16);
}

/* ClData::addObject: its entry (a new one at the end of the list) */
static SceneEntry *add_object(CollObj *o)
{
    for (SceneEntry *e = scene.head; e; e = e->next)
        if (e->obj == o) return e;
    SceneEntry *e = scene.free_list;
    scene.free_list = e->next;
    scene.free_list->prev = NULL;
    e->obj = o;
    e->active = 1;
    store_box(e);
    if (!scene.head) {
        e->prev = e->next = NULL;
        scene.head = e;
    } else {
        scene.tail->next = e;
        e->prev = scene.tail;
        e->next = NULL;
    }
    scene.tail = e;
    scene.count++;
    return e;
}

uint32_t scene_register(const WorldColl *w, CollObj *o)
{
    SceneEntry *e = add_object(o);
    e->moved = 0;
    force_update_sector(w, e);
    if (scene.mode == 0) refile(w, e);
    else e->node = 0;
    o->scene_word = (uint32_t)e->sector << 16 | (uint32_t)entry_index(e);
    o->material = (uint8_t)(o->scene_word >> 16);
    return o->scene_word;
}

/* ClData::removeObject: back to the free list; out of its node, and its count taken back
 * from every node above */
void scene_unregister(const WorldColl *w, CollObj *o)
{
    SceneEntry *e = scene.head;
    while (e && e->obj != o) e = e->next;
    if (!e) return;
    if (!e->prev) {
        if (!e->next) scene.head = scene.tail = NULL;
        else { scene.head = e->next; scene.head->prev = NULL; }
    } else if (!e->next) {
        scene.tail = e->prev;
        scene.tail->next = NULL;
    } else {
        e->next->prev = e->prev;
        e->prev->next = e->next;
    }
    e->prev = NULL;
    e->next = scene.free_list;
    scene.free_list->prev = e;
    scene.free_list = e;
    e->active = 0;
    e->sector = -1;
    if (scene.mode == 0 && e->node) {
        uint32_t node = e->node;
        node_unregister(node, o);
        int actor = counts_as_actor(o);
        for (uint32_t p = rd32(w, node + 0x40); p; p = rd32(w, p + 0x40)) {
            NodeRT *r = world_node_rt(p);
            if (!r) break;
            if (actor) r->below_actors--;
            else r->below_others--;
        }
    }
    e->obj = NULL;
    e->node = 0;
    scene.count--;
}

/* tick: when its bounding box changed, the object is re-filed and the stored box updated;
 * *checked = 1 */
uint32_t scene_tick(const WorldColl *w, CollObj *o, int *checked)
{
    SceneEntry *e = &scene.entry[o->scene_word & 0xffff];
    const float *mn = o->bound.box_min, *mx = o->bound.box_max;
    *checked = 1;
    if (mn[0] != e->bmin[0] || mx[0] != e->bmax[0] || mn[1] != e->bmin[1] || mx[1] != e->bmax[1] ||
        mn[2] != e->bmin[2] || mx[2] != e->bmax[2]) {
        refile(w, e);
        store_box(e);
    }
    return o->scene_word;
}

/* ---- the object queries that walk the tree by the counts ---------------------------------- */

static int wanted_object(const CollObj *o, const CollArg *arg)
{
    const Obj *b = o->obj;
    if (!(arg->type_mask & (1u << ((unsigned)b->type & 0x1f)))) return 0;
    if (!(arg->coll_mask & o->coll_mask)) return 0;
    if (o == arg->exclude[0] || o == arg->exclude[1]) return 0;
    return (b->flags100 & 0x20) && (b->flags101 & 0x10) && (b->flags101 & 0x40);
}

static void penetrating_rec(const WorldColl *w, uint32_t node, int force, CollArg *arg)
{
    const float *mn = (const float *)(w->base + node), *mx = (const float *)(w->base + node + 0x10);
    int inside = coll_segment_box(mn, mx, arg->start, arg->end, arg->radius);
    NodeRT *r = world_node_rt(node);
    if ((inside || force) && r)
        for (const CollObj *o = r->head; o; o = o->next_in_node)
            if (wanted_object(o, arg)) {
                collobj_penetrating(o, arg);
                if (arg->flags & 1) return;
            }
    int actors = (arg->type_mask & 0x80000eu) && r && r->below_actors > 0;
    int others = (arg->type_mask & 0x81000080u) && r && r->below_others > 0;
    if (!inside || !(actors || others)) return;
    int n = (int)rd32(w, node + 0x44);
    for (int k = 0; k < n && k < 8; k++) {
        uint32_t c = rd32(w, node + 0x20 + 4u * (uint32_t)k);
        if (!c) continue;
        penetrating_rec(w, c, 0, arg);
        if (arg->flags & 1) return;
    }
}

void world_sphere_penetrating_object(const WorldColl *w, CollArg *arg)
{
    arg->t = 1e7f;
    arg->tri = NULL;
    arg->flags &= ~1u;
    arg->obj = NULL;
    if (scene.mode == 0) penetrating_rec(w, w->root, 1, arg);
}

static void intersection_rec(const WorldColl *w, uint32_t node, int force, CollArg *arg)
{
    const float *mn = (const float *)(w->base + node), *mx = (const float *)(w->base + node + 0x10);
    int inside = coll_segment_box(mn, mx, arg->start, arg->end, arg->radius);
    NodeRT *r = world_node_rt(node);
    if (scene.mode == 0 && (force || inside) && r)
        for (const CollObj *o = r->head; o; o = o->next_in_node)
            if (wanted_object(o, arg)) collobj_intersection(o, arg);
    if (!inside || !r || !(r->below_actors > 0 || r->below_others > 0)) return;
    int n = (int)rd32(w, node + 0x44);
    for (int k = 0; k < n && k < 8; k++) {
        uint32_t c = rd32(w, node + 0x20 + 4u * (uint32_t)k);
        if (c) intersection_rec(w, c, 0, arg);
    }
}

void world_sphere_intersection_object(const WorldColl *w, CollArg *arg)
{
    arg->t = 1e7f;
    arg->tri = NULL;
    arg->flags &= ~1u;
    arg->obj = NULL;
    arg->count = 0;
    if (scene.mode == 0) intersection_rec(w, w->root, 1, arg);
}
