/* ClSiegeLadder (see spawner.h): a ClSpawner leaning on a wall in the Helm's Deep levels, whose
 * pool comes out at its top. Its collision is an oriented box from its prop's box; characters
 * target a raised one (ClEncounter) at its targeting point. Written from the PS2 functions and
 * the Xbox's, checked against the Xbox (oracle `spawner`). Drawing: siege_ladder_view hands the
 * renderer what AddToDisplayList (0x925b0) draws; the debug lines / names (0x4ec10) are left out. */
#include "spawner.h"

#include <string.h>
#include "actor.h"
#include "collision.h"
#include "gameobj.h"
#include "pathmap.h"
#include "scene.h"
#include "service.h"

/* D3DXVec4Transform (0xff200; ClMatrix::transformCoord 0x2f710 with w = 1): SSE,
 * ((x r0 + y r1) + z r2) + w r3 */
static void vec_mul_matrix(const float v[4], const float m[4][4], float out[4])
{
    float r[4];
    for (int j = 0; j < 4; j++) {
        float a = v[0] * m[0][j], b = v[1] * m[1][j], c = v[2] * m[2][j], d = v[3] * m[3][j];
        r[j] = ((a + b) + c) + d;
    }
    memcpy(out, r, sizeof r);
}

void siege_ladder_init(Obj *o)                                                /* 0x92d20 */
{
    Spawner *s = o->spawner;
    spawner_init(o);
    const float v[4] = { 0.0f, 0.0f, s->height, 1.0f };
    vec_mul_matrix(v, o->matrix, s->end);   /* its top */
    if (spawner_hooks.tint) spawner_hooks.tint(o, s->end);   /* determineModulationColor */
    o->room = pathmap_which_room(&pathmap, s->end);
    o->targeted_by = 2;
    o->target_weight = 1.0f;
}

/* UpdateBoundingInfo (0x92df0): the prop's box (getBBox 0x3da30: its corners at +0x90, in the
 * order 5 4 0 1 7 6 2 3), half as deep again across and half as wide, turned with the ladder,
 * as an oriented box; the collision radius from its width */
void siege_ladder_update_bounding_info(Obj *o)
{
    static const int order[8] = { 5, 4, 0, 1, 7, 6, 2, 3 };
    Spawner *s = o->spawner;
    if (!s || !s->prop || !o->coll) return;
    float c[8][4];
    for (int i = 0; i < 8; i++) {
        memcpy(c[i], s->prop + 0x90 + 16 * order[i], 12);
        c[i][3] = 1.0f;
    }
    for (int i = 0; i < 8; i++) {
        float v[4] = { c[i][0] * 1.5f, c[i][1] * 0.5f, c[i][2], 1.0f }, r[4];
        vec_mul_matrix(v, o->matrix, r);
        c[i][0] = r[0];
        c[i][1] = r[1];
        c[i][2] = r[2];
    }
    collobj_set_object_aligned(o->coll, c);
    o->coll->radius = o->coll->radius_xy;   /* +0x2ac = +0x29c */
    o->pivot_height = o->coll->radius;
}

void siege_ladder_set_position(Obj *o, float x, float y, float z)
{
    /* CCollObj::SetPosition (0xde630): the engine's, then UpdateBoundingInfo (vtable +0x6c) */
    engine_set_position(o, x, y, z);
    siege_ladder_update_bounding_info(o);
}

void siege_ladder_update(Obj *o, float dt)                                    /* 0x92390 */
{
    Spawner *s = o->spawner;
    spawner_update(o, dt);
    if (world_sector_off[o->coll ? (o->coll->scene_word >> 16) & 0xff : 0]) return;
    if (!(o->flags101 & 0x10)) return;
    if ((o->flags101 & 0x01) && (o->flags101 & 0x40)) {   /* movement-collidable: on its tiles */
        PathRoom *r = pathmap_get_room(&pathmap, o->room);
        if (r) room_occupy(r, o);
    }
    if (o->motion) motion_update(o->motion);
    const float top[4] = { 0.0f, 0.0f, s->height, 1.0f };
    const float aim[4] = { 0.0f, 2.0f, s->height + 1.1f, 1.0f };
    vec_mul_matrix(top, o->matrix, s->end);
    vec_mul_matrix(aim, o->matrix, s->target);
    o->flags100 |= 0x10;
    siege_ladder_update_bounding_info(o);   /* vtable +0x6c */
    spawner_scene_tick(o);
}

void siege_ladder_set_active(Obj *o, int on)                                  /* 0x92a60 */
{
    int in = (o->flags101 & 0x10) && (o->flags101 & 0x40);
    if (o->coll && coll_world) {
        if (!on) {
            if (in) scene_unregister(coll_world, o->coll);
        } else if (!in) {
            o->coll->scene_word = scene_register(coll_world, o->coll);
        }
    }
    gameobj_set_active(o, on);
}

Obj *siege_ladder_spawn(Obj *o, int kind)                                     /* 0x92a40 */
{
    (void)kind;   /* always the plain kind */
    Obj *g = spawner_spawn(o, 0);
    o->spawner->last = g;
    return g;
}

int siege_ladder_status(const Obj *o)                                         /* 0x92ce0 */
{
    return (double)o->rot.x < 0.3;
}

/* Xbox vtable 0x174a90: HandleMessage, Die and applyDamage ClGameObj's */
const ObjClass siege_ladder_class = { "ClSiegeLadder", siege_ladder_init, siege_ladder_update, gameobj_handle_message,
                                      siege_ladder_set_position, NULL, NULL, siege_ladder_set_active };

/* ---- drawing: what AddToDisplayList (0x925b0) draws --------------------------------------- */

int siege_ladder_view(const Obj *o, SiegeLadderView *v)
{
    if (!o || o->type != OBJT_SIEGE_LADDER || !o->spawner) return 0;
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x80)) return 0;   /* +0x110 bits 12, 15 */
    if (world_sector_off[o->coll ? (o->coll->scene_word >> 16) & 0xff : 0]) return 0;
    const Spawner *s = o->spawner;
    v->obj = o;
    v->prop_hash = s->prop_hash;
    v->texture_hash = s->texture_hash;
    v->model = s->prop;
    v->texture = s->texture;
    v->matrix = &o->matrix[0][0];
    v->alpha = s->alpha;
    memcpy(v->tint, s->tint, sizeof v->tint);
    memcpy(v->top, s->end, sizeof v->top);
    return 1;
}

int siege_ladder_views(SiegeLadderView *out, int max)
{
    int n = 0;
    for (Obj *o = world.lists[OBJT_SIEGE_LADDER]; o && n < max; o = o->next)
        if (siege_ladder_view(o, &out[n])) n++;
    return n;
}
