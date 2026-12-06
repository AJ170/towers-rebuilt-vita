/* The level's trigger objects: CYoGameData::CreateTriggerObj and ClTriggerObj.
 *
 * Replaces (Xbox; the port follows it): CreateTriggerObj 0xf1990 (PS2 0x115010), the three
 * ClTriggerObj constructors 0x96260 (quad, 4 corners) / 0x96310 (box, 8) / 0x96440 (wedge, 6)
 * (PS2 0x184fa0 / 0x184e30 / 0x184d00), SetActive 0x975e0 (PS2 0x184c90) with
 * activatedCheck 0x97380 / deactivatedCheck 0x974b0 (PS2 0x183a00 / 0x183510),
 * buildPlaneNormalsForBox 0x968e0 (PS2 0x183ef0) and the inside test 0x970d0. The class's
 * vtable (0x174c58) is CCollObj's but for SetActive and SetSectorActive (+0x38, 0x971f0): Init is
 * CCollObj::Init 0xdd650 (ClScriptObj::Init, +0x110 bit 3 off, +0x2ac = 0), Update 0x61220
 * (+0x110 bit 3 off), HandleMessage ClScriptObj's (0x922a0), UpdateBoundingInfo empty.
 *
 * A record (type 5) holds after its name the position, the shape (0 quad, 1 box, 2 wedge) and
 * the corners; the object goes to the trigger manager (createTrigger) at once. Its mask (+0x324,
 * who sets it off) starts at 0: the scripts' SetToTriggerOn* commands set it.
 *
 * Box triggers check what stands inside them when they are switched on or off: every active
 * object of types 0-4 and 0x17 (the player only while smPlayerCollides) whose type bit is in the
 * mask and that is inside all six faces gets the trigger message 0x0d (switched on) / 0x0e (off)
 * from it - when ClBard::playerCanTrigger allows.
 */
#include "world/level_heap.h"
#include "triggers.h"
#include "triggerobj.h"
#include "collision.h"
#include "service.h"

#include <string.h>

#include "platform.h"

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

typedef double D;

/* the object's words from +0x2c0 on as the Xbox reads them (corners, then the shape and the
 * mask: buildPlaneNormalsForBox loads 4-float vectors that run into the next corner) */
static void trig_words(const TriggerObj *t, float f[26])
{
    memcpy(f, t->corner, sizeof t->corner);
    memcpy(&f[24], &t->shape, 4);
    memcpy(&f[25], &t->mask, 4);
}

/* x87: a b - c d of floats, rounded once */
static float xdiff(float a, float b, float c, float d) { return (float)((D)a * b - (D)c * d); }

/* buildPlaneNormalsForBox (0x968e0): six face normals n[6][4] and a point on each face p[6][4]
 * (the w words are what the Xbox's 16-byte loads pick up); 0 for a trigger that is not a box */
int trigger_box_planes(const TriggerObj *t, float n[6][4], float p[6][4])
{
    if (t->shape != 1) return 0;
    float F[26];
    trig_words(t, F);
    float a[3] = { F[0] - F[3], F[1] - F[4], F[2] - F[5] };
    float b[3] = { F[6] - F[3], F[7] - F[4], F[8] - F[5] };
    coll_normalize_xbox(a);
    coll_normalize_xbox(b);
    n[0][1] = xdiff(a[2], b[0], b[2], a[0]);
    n[0][0] = xdiff(b[2], a[1], b[1], a[2]);
    n[0][2] = xdiff(b[1], a[0], a[1], b[0]);
    n[0][3] = 0.0f;
    p[0][0] = F[0]; p[0][1] = F[1]; p[0][2] = F[2]; p[0][3] = F[3];
    float c[3] = { F[9] - F[6], F[10] - F[7], F[11] - F[8] };
    float d[3] = { F[18] - F[6], F[19] - F[7], F[20] - F[8] };
    coll_normalize_xbox(c);
    coll_normalize_xbox(d);
    n[1][1] = xdiff(c[2], d[0], d[2], c[0]);
    n[1][0] = xdiff(d[2], c[1], d[1], c[2]);
    n[1][2] = xdiff(d[1], c[0], c[1], d[0]);
    n[1][3] = 0.0f;
    p[1][0] = F[9]; p[1][1] = F[10]; p[1][2] = F[11]; p[1][3] = F[12];
    float e[3] = { F[21] - F[18], F[22] - F[19], F[23] - F[20] };
    float g[3] = { F[15] - F[18], F[16] - F[19], F[17] - F[20] };
    coll_normalize_xbox(e);
    coll_normalize_xbox(g);
    n[2][1] = xdiff(e[2], g[0], g[2], e[0]);
    n[2][0] = xdiff(g[2], e[1], g[1], e[2]);
    n[2][2] = xdiff(g[1], e[0], e[1], g[0]);
    n[2][3] = 0.0f;
    p[2][0] = F[21]; p[2][1] = F[22]; p[2][2] = F[23]; p[2][3] = F[24];
    float h[3] = { F[12] - F[15], F[13] - F[16], F[14] - F[17] };
    float k[3] = { F[3] - F[15], F[4] - F[16], F[5] - F[17] };
    coll_normalize_xbox(h);
    coll_normalize_xbox(k);
    n[3][1] = xdiff(h[2], k[0], k[2], h[0]);
    n[3][0] = xdiff(k[2], h[1], k[1], h[2]);
    n[3][2] = xdiff(k[1], h[0], h[1], k[0]);
    n[3][3] = 0.0f;
    p[3][0] = F[12]; p[3][1] = F[13]; p[3][2] = F[14]; p[3][3] = F[15];
    /* the fifth face: the third face's second edge reversed and the fourth's second edge */
    float mg[3] = { -g[0], -g[1], -g[2] };
    n[4][1] = xdiff(k[2], mg[0], mg[2], k[0]);
    n[4][0] = xdiff(mg[2], k[1], mg[1], k[2]);
    n[4][2] = xdiff(mg[1], k[0], k[1], mg[0]);
    n[4][3] = 0.0f;
    p[4][0] = F[3]; p[4][1] = F[4]; p[4][2] = F[5]; p[4][3] = F[6];
    /* the sixth: two edges from corner 7, not normalised */
    float q8 = F[9] - F[21], q9 = F[10] - F[22], q10 = F[11] - F[23];
    float q4 = F[12] - F[21], q6 = F[13] - F[22], q7 = F[14] - F[23];
    n[5][1] = xdiff(q10, q4, q7, q8);
    n[5][0] = xdiff(q7, q9, q6, q10);
    n[5][2] = xdiff(q6, q8, q9, q4);
    n[5][3] = 0.0f;
    p[5][0] = F[0]; p[5][1] = F[1]; p[5][2] = F[2]; p[5][3] = F[3];
    return 1;
}

/* 0x970d0: the object (3 higher for a character, +0x124 bit 9) is on the inside of all six
 * faces: the normalised direction from the face's point, dotted with its normal (SSE single:
 * (x nx + y ny) + z nz), not below 0 (NaN counts as inside) */
int trigger_box_holds(const Obj *o, const float n[6][4], const float p[6][4])
{
    float x = o->pos.x, y = o->pos.y, z = o->pos.z;
    if (o->flags114 & OBJ_IS_ACTOR) z = z + 3.0f;
    for (int i = 0; i < 6; i++) {
        float d[3] = { x - p[i][0], y - p[i][1], z - p[i][2] };
        coll_normalize_xbox(d);
        volatile float xx = d[0] * n[i][0], yy = d[1] * n[i][1], zz = d[2] * n[i][2];
        volatile float s = xx + yy;
        s = s + zz;
        if (s < 0.0f) return 0;
    }
    return 1;
}

/* activatedCheck / deactivatedCheck: message 0x0d / 0x0e to the box from what it holds */
static void contained_check(TriggerObj *t, int type)
{
    float n[6][4], p[6][4];
    if (!trigger_box_planes(t, n, p)) return;
    if (trigger_hooks.player_can_trigger && !trigger_hooks.player_can_trigger()) return;
    for (int ty = 0; ty < 32; ty++) {
        if (!(0x80001Fu >> ty & 1) || ty >= OBJT_COUNT) continue;
        for (Obj *o = world.lists[ty], *next; o; o = next) {
            next = o->next;
            if (o == world.player && !trigger_manager.player_collides) continue;
            if (!(t->mask & (1u << (o->type & 31)))) continue;
            if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) continue;
            if (trigger_box_holds(o, n, p)) msg_defer_simple(type, &t->obj, o, 0);
        }
    }
}

/* SetActive (0x975e0): +0x111 bit 4, then the contained objects told */
static void trigger_obj_set_active(Obj *o, int on)
{
    TriggerObj *t = (TriggerObj *)o;
    if (on) {
        o->flags101 |= 0x10;
        contained_check(t, 0x0d);
    } else {
        o->flags101 &= (uint8_t)~0x10;
        contained_check(t, 0x0e);
    }
}

/* CCollObj::Init (0xdd650) */
static void trigger_obj_init(Obj *o)
{
    script_object_init(o);
    o->flags100 &= (uint8_t)~8;
    o->pivot_height = 0.0f;
}

/* Update (0x61220) */
static void trigger_obj_update(Obj *o, float dt)
{
    (void)dt;
    o->flags100 &= (uint8_t)~8;
}

const ObjClass trigger_obj_class = { "ClTriggerObj", trigger_obj_init, trigger_obj_update,
                                     script_object_handle_message, NULL, NULL, NULL,
                                     trigger_obj_set_active };

Obj *trigger_object_create(const uint8_t *record, uint32_t hash)
{
    const uint8_t *d = record + 8 + rd32(record + 4);
    int32_t shape = (int32_t)rd32(d + 12);
    int corners = shape == 0 ? 4 : shape == 1 ? 8 : shape == 2 ? 6 : 0;
    if (!corners) return NULL;   /* (the Xbox goes on with a NULL object and crashes) */
    TriggerObj *t = level_alloc(sizeof *t);
    Obj *o = &t->obj;
    /* CEngineObj / ClScriptObj, then CCollObj's constructor (0xde660) */
    script_object_init_fields(o, record, hash);
    o->flags100 = (uint8_t)((o->flags100 & ~0x10) | 0x60);
    o->flags101 |= 0x0d;
    o->flags102 &= (uint8_t)~0x08;
    o->flags114 |= OBJ_IS_SCRIPT | OBJ_IS_COLL;
    o->grav = 0.0f;
    o->fall_speed = -2.0f;
    /* ClTriggerObj */
    o->cls = &trigger_obj_class;
    o->flags114 |= OBJ_IS_TRIGGER;
    t->shape = shape;
    t->mask = 0;
    for (int k = 0; k < corners; k++)
        for (int j = 0; j < 3; j++) t->corner[k][j] = rdf(d + 16 + 12 * k + 4 * j);
    /* SetPosition (+0x28: CCollObj's, whose bounding info update is empty here) */
    engine_set_position(o, rdf(d), rdf(d + 4), rdf(d + 8));
    trigger_create(t);
    return o;
}

/* SetSectorActive (vtable +0x38): ClTriggerObj's 0x971f0, CEngineObj's 0x52550 for the rest */
void obj_set_sector_active(Obj *o, int on)
{
    if (o->cls == &trigger_obj_class && (o->flags102 & 0x10) && !on && (o->flags101 & 0x20)) {
        msg_trigger(o, 0x41);               /* MessageManager::Trigger 0xc7100 (deferred) */
        services_kill_owned_by(o, 1);       /* ServiceManager 0xc8090: all its requests */
    }
    o->flags101 = (uint8_t)((o->flags101 & ~0x20) | (on ? 0x20 : 0));
}
