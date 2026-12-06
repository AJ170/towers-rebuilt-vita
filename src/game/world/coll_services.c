/* The collision services - see service.h.
 *
 * Replaces (PS2 / Xbox handler): Obj2WorldCollisionService 0x13e410 / 0xb9530 (+ CreateRequest
 * 0x13f020), LOSCollisionService 0x139b60 / 0xbc340 (+ CreateRequest 0x13a0d0),
 * Camera2WorldCollisionService 0x9d3b0 (the Xbox's shared empty handler), Brain2World-
 * CollisionService 0x13a1e0 / 0xbad10 (+ CreateRequest 0x13bbd0; see its section), MessageManager::
 * Collided / CollidedPathroomOccupant (message.c). The port follows the Xbox: its LOS ray offset
 * uses the real cos / sin (the PS2 its own sine series), and its sums are worked out at x87
 * precision where the decompile shows one expression (mirrored with doubles here).
 *
 * Obj2World, once a frame for an active collidable object (+0x101 bits 2, 4 and 6):
 *  - the fall: +0x2b0 -= 0.3 dt (not below -1), +0x2b4 += +0x2b0 (not below -2);
 *  - the push-out (unless the object stands in a good path room - actors 1, 2, 3, 0x17 - or
 *    its +0x464 is set; the player with smPlayerTrueWorldCol always): a sphere of the object's
 *    radius (+0x2ac) at the last position (+0x130) raised by the radius is moved towards the
 *    new one; whatever it penetrates (world triangles, then the objects of the visited nodes)
 *    bends the move along the surface (+0.0005 off it), at most 4 times. A world hit sends
 *    Collided (0x2b) with the end point back down by the radius, an object hit sends
 *    CollidedPathroomOccupant (0x0c) both ways. The object itself is NOT moved: its Collided
 *    handler does that.
 *  - the ground (+0x101 bit 1): a ray from the sphere's top down by +0x2b4 x 30 dt against the
 *    world's triangles (ClWorld::isPointCollision). No ground: SetPosition there (and animation
 *    input 8 for actors). Ground: the fall stops (0 / -0.1), the sector is remembered
 *    (SetSectorIndex) and Collided (0x2b) goes out with the hit point and its triangle.
 * Quirks kept: the push-out's start stays at the last position (the radius-raised z) when the
 * push-out is skipped, so the ground ray starts from the new x / y but the old height; the
 * player with true world collision stretches the sphere over a long move (radius = move length,
 * started one move back) and raises it by another radius; the ground ray starts a radius ABOVE
 * the sphere's centre; the last query's hit decides the message even when the loop ended on a
 * short move.
 *
 * LOS: two rays from the actor's position + 4 (one unit to each side, across its heading) to
 * the target's position + 4 (moved the same); either blocked (world or objects of types
 * 0x80008b, triangle flag 4 ignored) -> brain input 0x1e.
 */
#include "service.h"
#include "brain.h"
#include "collision.h"
#include "controller.h"
#include "pathmap.h"
#include "scene.h"

#include <math.h>
#include <string.h>
#include "inputs.h"

Service coll_services[0x1c];

typedef double D;

/* the Xbox's inlined vector length / dot product: single-precision SSE, (x + y) + z */
static float len3(const float *v)
{
    volatile float xy = v[0] * v[0] + v[1] * v[1];
    volatile float s = xy + v[2] * v[2];
    return sqrtf(s);
}

static float dot3(const float *a, const float *b)
{
    volatile float xy = a[0] * b[0] + a[1] * b[1];
    return xy + a[2] * b[2];
}

static void coll_head(Request *r, int type, int die_cond)
{
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | type);
}

Request *obj2world_create(Obj *o, uint32_t type_mask, int die_cond)          /* 0x13f020 */
{
    Request *r = service_new_request(&coll_services[SVC_OBJ2WORLD]);
    if (!r) return NULL;
    coll_head(r, SVC_OBJ2WORLD, die_cond);
    r->master = o;
    r->lifetime = 0.0f;
    r->param = 0;
    r->u.obj2world.type_mask = type_mask;
    return r;
}

Request *los_create(Obj *actor, Obj *target)                                  /* 0x13a0d0 */
{
    Request *r = service_new_request(&coll_services[SVC_LOS]);
    if (!r) return NULL;
    coll_head(r, SVC_LOS, 3);
    r->master = actor;
    r->u.los.target = target;
    return r;
}

static void arg_init(CollArg *a, float rad, Obj *o, uint32_t type_mask)
{
    a->radius = rad;
    a->radius2 = rad * rad;
    a->exclude[0] = o->coll;
    a->exclude[1] = NULL;
    a->type_mask = type_mask;
    a->tri_mask = 0;
    a->coll_mask = 2;
}

void obj2world_handle(Service *s, Request *r)                                /* 0xb9530 */
{
    (void)s;
    float dt = services.dt;
    Obj *o = r->master;
    if (!(o->flags101 & 0x04) || !(o->flags101 & 0x10) || !(o->flags101 & 0x40)) return;
    const WorldColl *w = coll_world;
    float rad = o->pivot_height;
    float P[4] = { o->prev_pos.x, o->prev_pos.y, o->prev_pos.z + rad, 1.0f };
    float C[3] = { o->pos.x, o->pos.y, o->pos.z + rad };
    int twc = 0, actor = 0, good = 0;
    switch (o->type) {
    case 1:
        twc = player_state.true_world_col;
        /* fall through */
    case 2: case 3: case 0x17:
        actor = 1;
        if (room_good(pathmap_get_room(&pathmap, o->room)) || o->script_controlled) good = 1;
        break;
    default:
        break;
    }
    uint32_t type_mask = r->u.obj2world.type_mask;
    o->grav = (float)((D)o->grav - (D)dt * 0.3f);
    if (o->grav < -1.0f) o->grav = -1.0f;
    D fs = (D)o->fall_speed + o->grav;
    o->fall_speed = (float)fs;
    if (fs < -2.0f) o->fall_speed = -2.0f;

    CollArg a;
    memset(&a, 0, sizeof a);
    if (!good || twc) {
        float d[4] = { C[0] - P[0], C[1] - P[1], C[2] - P[2], 1.0f - P[3] };
        a.flags &= ~1u;
        for (int iter = 0; w && len3(d) >= 0.01f; iter++) {
            rad = o->pivot_height;
            float end[4] = { d[0] + P[0], d[1] + P[1], d[2] + P[2], d[3] + P[3] };
            float start[4] = { P[0], P[1], P[2], P[3] }, dir[4] = { d[0], d[1], d[2], d[3] };
            float len = len3(d);
            if (rad < len && twc) {   /* the whole move as one sphere, one move back */
                D f = (D)len / rad + (D)1e-5f;
                for (int k = 0; k < 4; k++) {
                    dir[k] = (float)(d[k] * f);
                    start[k] = end[k] - dir[k];
                }
                rad = len;
            }
            arg_init(&a, rad, o, type_mask);
            if (twc) {
                start[2] += rad; start[3] += 1.0f;
                end[2] += rad; end[3] += 1.0f;
            }
            memcpy(a.start, start, 16); memcpy(a.end, end, 16); memcpy(a.dir, dir, 16);
            world_sphere_penetrating_all(w, &a);
            if (!(a.flags & 1)) break;
            const float *n = a.normal;
            float dot = dot3(d, n);
            float f = dot;
            if (-0.001f <= dot) f = -0.001f;
            /* (the x87 order of 0xb99f0) */
            float ay = n[1] * f, az = n[2] * f, aw = n[3] * f;
            D x = (D)d[0] - (D)f * n[0], y = (D)d[1] - ay;
            float z = d[2] - az, wv = d[3] - aw;
            float bz = n[2] * 0.0005f, bw = n[3] * 0.0005f;
            d[0] = (float)((D)n[0] * 0.0005f + x);
            d[1] = (float)((D)n[1] * 0.0005f + y);
            d[2] = z + bz;
            d[3] = wv + bw;
            if (iter == 3) {
                d[0] = d[1] = d[2] = 0.0f; d[3] = 1.0f;
                break;
            }
        }
        if (len3(d) < 0.01f) { d[0] = d[1] = d[2] = 0.0f; d[3] = 1.0f; }
        for (int k = 0; k < 4; k++) P[k] += d[k];
        if (a.flags & 1) {
            if (!a.obj) {
                float pos[4] = { P[0], P[1], P[2] - rad, P[3] - 1.0f };
                P[2] = pos[2]; P[3] = pos[3];
                msg_collided(o, pos, a.normal, NULL, NULL, 0);
                P[2] += rad; P[3] += 1.0f;
            } else {
                Obj *other = a.obj->obj;
                float at[4] = { C[0], C[1], C[2], 1.0f };
                float neg[4] = { -a.normal[0], -a.normal[1], -a.normal[2], -a.normal[3] };
                msg_collided_occupant(o, at, a.normal, other);
                msg_collided_occupant(other, at, neg, o);
            }
        }
    } else {
        P[0] = C[0];
        P[1] = C[1];
    }

    if (!(o->flags101 & 0x02) || !w) return;
    float dzc = C[2] - P[2];
    float k30 = 30.0f * dt;
    float mxy = 0.0f * k30, mz = o->fall_speed * k30;
    float start[4] = { P[0], P[1], P[2] + rad, P[3] + 1.0f };
    float pzr = P[2] - rad, pwr = P[3] - 1.0f;
    float ew = k30 + pwr;
    float end[4] = { P[0] + mxy, mxy + P[1], dzc + (float)(mz + pzr), (float)((D)ew + 1.0f) };
    arg_init(&a, rad, o, type_mask & 0xff7fff75u);
    memcpy(a.start, start, 16);
    memcpy(a.end, end, 16);
    for (int k = 0; k < 3; k++) a.dir[k] = end[k] - start[k];
    a.dir[3] = (float)(((D)ew + 1.0f) - ((D)P[3] + 1.0f));
    world_point_collision(w, &a);
    if (!(a.flags & 1)) {
        float nx = mxy + P[0], ny = mxy + P[1];
        float nz = (float)(((D)dzc + (float)(mz + P[2])) - rad);
        obj_set_position(o, nx, ny, nz);
        if (actor) anim_input(o, 8);
    } else {
        o->grav = 0.0f;
        o->fall_speed = -0.1f;
        float add[4];
        for (int k = 0; k < 4; k++) add[k] = a.t * a.dir[k];
        add[2] += rad;
        add[3] += 1.0f;
        for (int k = 0; k < 4; k++) P[k] += add[k];
        o->sector_index = (uint16_t)a.sector;   /* SetSectorIndex(sector, 0) */
        if (o->coll) o->coll->material = (uint8_t)a.sector;
        msg_collided(o, P, a.normal, a.tri, a.obj ? a.obj->obj : NULL, 0);
    }
}

void los_handle(Service *s, Request *r)                                      /* 0xbc340 */
{
    (void)s;
    request_is_dead(r, 0.0f);
    Obj *m = r->master, *t = r->u.los.target;
    const WorldColl *w = coll_world;
    if (!w) return;
    CollArg a;
    memset(&a, 0, sizeof a);
    float az = m->pos.z + 4.0f, aw = 1.0f + 1.0f;
    a.end[0] = t->pos.x;
    a.end[1] = t->pos.y;
    a.end[2] = t->pos.z + 4.0f;
    a.end[3] = 1.0f + 1.0f;
    a.dir[3] = a.end[3] - aw;
    a.dir[2] = a.end[2] - az;
    a.dir[1] = a.end[1] - m->pos.y;
    a.dir[0] = a.end[0] - m->pos.x;
    a.exclude[0] = m->coll;
    a.exclude[1] = t->coll;
    a.type_mask = 0x80008b;
    a.tri_mask = 4;
    a.coll_mask = 4;
    D c = cos((D)m->rot.z), sn = sin((D)m->rot.z);
    float s1 = (float)sn, c1 = (float)-c;
    a.start[0] = (float)(-c + m->pos.x);
    a.start[1] = s1 + m->pos.y;
    a.start[2] = az;
    a.start[3] = aw + 1.0f;
    world_point_collision_all(w, &a);
    if (!(a.flags & 1)) {   /* the other side */
        a.start[0] = (float)((D)a.start[0] - ((D)c1 + c1));
        a.start[1] = (float)((D)a.start[1] - ((D)s1 + s1));
        a.start[3] = a.start[3] - 2.0f;
        world_point_collision_all(w, &a);
        if (!(a.flags & 1)) return;
    }
    if (m->brain) brain_ctrl_input(&m->brain->ctrl, INP_TOUCH_FORWARD);
}

/* ---- Brain2World ---------------------------------------------------------------------------
 * Brain2WorldCollisionService (0x1a, PS2 0x13a1e0 / Xbox 0xbad10; CreateRequest 0x13bbd0, die
 * condition 3): can the actor take a step (the request's vector) forward (flag bit 0 -> brain
 * input 0x1e if not), back (bit 1 -> 0x1f), left (bit 2 -> 0x20) or right (bit 3 -> 0x21)?
 * Left / right step across the vector, or - with bits 6-7 = 1 (its target) / 2 (its leader) -
 * round that object on a circle through the actor, by the arc the vector's length makes on it
 * (at most a quarter turn). Nothing blocked -> input 0x25.
 * In a good path room a step is blocked when it leaves the room or ClearPath fails (the actor
 * and the request's other object are taken off the tiles meanwhile and an occupied overlay is
 * made), or - before that - when it takes the actor farther than its lose distance from its
 * leader while moving away from it, or towards the player (not invisible, not its target or
 * leader, its target no prop) closer than acceptableDist2Player. Outside one, a ray (world and
 * objects of types 0x80008a; the other object hit does not count) - left / right then always
 * step across the vector.
 * Quirks kept: the leader test measures in 3-D with the step's z (the actor's own), the player
 * test the same; the ray test never looks at the leader or the player.
 */

#define B2W_ORBIT_K   6.2831855f   /* Xbox 0x17afc4 */
#define B2W_ORBIT_CAP 0.25f        /* 0x18ac34: at most K x 0.25 = a quarter turn */

Request *brain2world_create(Obj *actor, const float dir[4], uint32_t flags, Obj *other)   /* 0x13bbd0 */
{
    Request *r = service_new_request(&coll_services[SVC_BRAIN2WORLD]);
    if (!r) return NULL;
    coll_head(r, SVC_BRAIN2WORLD, 3);
    r->master = actor;
    memcpy(r->u.brain2world.dir, dir, 16);
    r->u.brain2world.flags = flags;
    r->u.brain2world.other = other;
    return r;
}

typedef struct {
    Obj *m, *other, *leader, *player;
    Brain *b;
    PathRoom *room;
    float pos[4];
} B2W;

static float b2w_len(float x, float y, float z)   /* (Xbox 0x1cc10: single-precision SSE) */
{
    float v[3] = { x, y, z };
    return len3(v);
}

/* a step to `e` in a good room: 1 = blocked (input sent) */
static int b2w_room_step(const B2W *c, const float e[4], int input)
{
    int lead = 0, play = 0;
    if (c->leader) {
        float lx = e[0] - c->leader->pos.x, ly = e[1] - c->leader->pos.y, lz = e[2] - c->leader->pos.z;
        float dot = (float)((D)lx * (e[0] - c->pos[0]) + (D)ly * (e[1] - c->pos[1]));
        if (c->b->body->lose_dist < b2w_len(lx, ly, lz) && 0.0f <= dot) lead = 1;
    }
    if (c->player) {
        float px = c->player->pos.x, py = c->player->pos.y, pz = c->player->pos.z;
        float dot = (float)((D)(e[0] - c->pos[0]) * (px - c->pos[0]) + (D)(e[1] - c->pos[1]) * (py - c->pos[1]));
        if (0.0f <= dot && b2w_len(px - e[0], py - e[1], pz - e[2]) < player_acceptable_dist) play = 1;
    }
    if (lead || play || !room_point_in(c->room, e) || !room_clear_path(c->room, c->pos, e)) {
        brain_ctrl_input(&c->b->ctrl, input);
        return 1;
    }
    return 0;
}

/* a step to `e` outside a good room: the ray */
static int b2w_ray_step(const B2W *c, const float e[4], int input)
{
    CollArg a;
    memset(&a, 0, sizeof a);
    memcpy(a.start, c->pos, 16);
    memcpy(a.end, e, 16);
    for (int k = 0; k < 4; k++) a.dir[k] = e[k] - c->pos[k];
    a.radius = 0.8333333f;
    a.radius2 = 0.6944444f;
    a.exclude[0] = c->m->coll;
    a.exclude[1] = c->other ? c->other->coll : NULL;
    a.type_mask = 0x80008a;
    a.tri_mask = 0;
    a.coll_mask = 0xffffffffu;
    world_point_collision_all(coll_world, &a);
    if ((a.flags & 1) && (!c->other || !a.obj || c->other != a.obj->obj)) {
        brain_ctrl_input(&c->b->ctrl, input);
        return 1;
    }
    return 0;
}

/* the Xbox's octant heading (0x189f0) as it runs: the same steps as octant_heading, but the
 * ratio, the octant's sum and the x 2 pi / 8 all at x87 precision, rounded once at the end
 * (the port's shared single-precision version can be an ulp off - enough to flip the "moving
 * away from the leader" test of a step that runs almost round it) */
static float b2w_heading(float dx, float dy)
{
    D p1 = -(D)dx, p2 = dy;
    if (p2 == 0.0 && p1 == 0.0) return 0.0f;
    D a = p2 < 0.0 ? -p2 : p2, b = p1 < 0.0 ? -p1 : p1, h;
    int lt = a < b;
    if (0.0 < p2) {
        if (p1 <= 0.0) h = lt ? a / b + 6.0 : (1.0 - b / a) + 7.0;
        else h = lt ? (1.0 - a / b) + 1.0 : b / a;
    } else if (p1 <= 0.0) {
        h = lt ? (1.0 - a / b) + 5.0 : b / a + 4.0;
    } else {
        h = lt ? a / b + 2.0 : (1.0 - b / a) + 3.0;
    }
    return (float)((D)6.2831855f * 0.125 * h);
}

/* the point at `heading` on the circle of radius `r` round `centre` (Xbox 0xb6090) */
static void b2w_orbit(const float centre[4], float r, float heading, float out[4])
{
    float s = (float)sin((D)heading), c = (float)cos((D)heading);
    out[0] = (float)((D)-s * r + centre[0]);
    out[1] = (float)((D)c * r + centre[1]);
    out[2] = centre[2];
    out[3] = 1.0f;
}

void brain2world_handle(Service *s, Request *r)                              /* 0xbad10 */
{
    (void)s;
    request_is_dead(r, 0.0f);
    B2W c;
    memset(&c, 0, sizeof c);
    c.m = r->master;
    c.b = c.m->brain;
    if (!c.b) return;
    c.other = r->u.brain2world.other;
    c.pos[0] = c.m->pos.x; c.pos[1] = c.m->pos.y; c.pos[2] = c.m->pos.z; c.pos[3] = 1.0f;
    c.leader = c.b->leader;
    Obj *p = world.player, *t = c.b->target;
    if (t && t->type != 7 && t != p && c.leader != p && p && !(p->flags100 & 2)) c.player = p;
    const float *v = r->u.brain2world.dir;
    int blocked = 0;
    float e[4];
    c.room = pathmap_get_room(&pathmap, c.m->room);
    if (!room_good(c.room)) {
        if (!coll_world) return;
        uint32_t f = r->u.brain2world.flags;
        if (f & 2) {
            for (int k = 0; k < 4; k++) e[k] = c.pos[k] - v[k];
            blocked |= b2w_ray_step(&c, e, 0x1f);
        }
        if (f & 1) {
            for (int k = 0; k < 4; k++) e[k] = c.pos[k] + v[k];
            blocked |= b2w_ray_step(&c, e, 0x1e);
        }
        if (f & 4) {
            e[0] = c.pos[0] - v[1]; e[1] = c.pos[1] + v[0]; e[2] = c.pos[2]; e[3] = 1.0f;
            blocked |= b2w_ray_step(&c, e, 0x20);
        }
        if (f & 8) {
            e[0] = v[1] + c.pos[0]; e[1] = c.pos[1] - v[0]; e[2] = c.pos[2]; e[3] = 1.0f;
            blocked |= b2w_ray_step(&c, e, 0x21);
        }
        if (!blocked) brain_ctrl_input(&c.b->ctrl, INP_TOUCH_NONE);
        return;
    }
    room_unoccupy(c.room, c.m);
    if (c.other) {
        float op[4] = { c.other->pos.x, c.other->pos.y, c.other->pos.z, 1.0f };
        if (room_point_in(c.room, op)) room_unoccupy(c.room, c.other);
    }
    room_create_overlay(c.room);
    if (r->u.brain2world.flags & 2) {
        for (int k = 0; k < 4; k++) e[k] = c.pos[k] - v[k];
        blocked |= b2w_room_step(&c, e, 0x1f);
    }
    if (r->u.brain2world.flags & 1) {
        for (int k = 0; k < 4; k++) e[k] = c.pos[k] + v[k];
        blocked |= b2w_room_step(&c, e, 0x1e);
    }
    uint32_t f = r->u.brain2world.flags;
    if ((f & 0xc) && (f >> 6 & 3)) {   /* round the target / leader */
        Obj *o = (f >> 6 & 3) == 1 ? c.b->target : c.b->leader;
        float centre[4] = { 0, 0, 0, 0 };
        if (!o) r->u.brain2world.flags = f & ~0xc0u;
        else { centre[0] = o->pos.x; centre[1] = o->pos.y; centre[3] = 1.0f; }
        if (r->u.brain2world.flags & 0xc0) {
            centre[2] = c.pos[2];
            float d[3] = { c.pos[0] - centre[0], c.pos[1] - centre[1], c.pos[2] - centre[2] };
            float dist = (float)sqrt((D)dot3(d, d));   /* (0x1d800: an SSE dot, then fsqrt) */
            D len = len3(v);
            float arc = (float)(((D)B2W_ORBIT_K + B2W_ORBIT_K) *
                                (len / ((D)dist * B2W_ORBIT_K + (D)dist * B2W_ORBIT_K)));
            if ((D)B2W_ORBIT_K * B2W_ORBIT_CAP < arc) arc = B2W_ORBIT_K * B2W_ORBIT_CAP;
            float heading = b2w_heading(d[0], d[1]);
            if (r->u.brain2world.flags & 4) {
                b2w_orbit(centre, dist, heading - arc, e);
                blocked |= b2w_room_step(&c, e, 0x20);
            }
            if (r->u.brain2world.flags & 8) {
                b2w_orbit(centre, dist, heading + arc, e);
                blocked |= b2w_room_step(&c, e, 0x21);
            }
        }
    }
    if (!(r->u.brain2world.flags & 0xc0)) {
        if (r->u.brain2world.flags & 4) {
            e[0] = c.pos[0] - v[1]; e[1] = c.pos[1] + v[0]; e[2] = c.pos[2]; e[3] = 1.0f;
            blocked |= b2w_room_step(&c, e, 0x20);
        }
        if (r->u.brain2world.flags & 8) {
            e[0] = v[1] + c.pos[0]; e[1] = c.pos[1] - v[0]; e[2] = c.pos[2]; e[3] = 1.0f;
            blocked |= b2w_room_step(&c, e, 0x21);
        }
    }
    room_occupy(c.room, c.m);
    if (c.other && room_occupied_by(c.room, c.other)) room_occupy(c.room, c.other);
    if (!blocked) brain_ctrl_input(&c.b->ctrl, INP_TOUCH_NONE);
}

/* ---- Obj2Pathroom --------------------------------------------------------------------------
 * Obj2PathroomCollisionService (0x17, PS2 0x1377e0 / Xbox 0xbc750; CreateRequest PS2 0x139a50):
 * once a frame, an active collidable actor (+0x111 bits 3, 4, 6; not +0x464) in a good path room
 * is kept out of the other objects and the room's walls. Off the room's tiles meanwhile; then up
 * to 8 rounds, each:
 *  - objects (when it moved, or always for a warg): a sphere of its radius (z + radius) from the
 *    last position to the new one, objects only (types 0x80, the player 0x81000080, +0x49c bit 8
 *    adds 0x80000e); a warg also sweeps two more spheres 2.5 / 5 units ahead along its body
 *    (last / new rotation) and remembers where one hit (+0x540; else its position). An oriented
 *    box pushes it back to the last position plus the move bent along the box (+0.0032 off it);
 *    anything else - unless one of them is a "cliff" enemy (+0x124 bit 9 and +0x49c bit 6) that
 *    may not be pushed - is pushed apart by ObjectVObjectCollision: by the overlap of the two
 *    radii (+0.05, x 1.01) across the flat line between them, shared by mass (a negative mass or
 *    the other's +0x110 bit 3 = it does not move; the moved other gets that bit and its own
 *    request handled again this frame); CollidedPathroomOccupant (0x0c) both ways.
 *  - walls: from the last position (z + radius) to the new one (z + 0.5, 1.5 with +0x49c bit 6,
 *    1 for a warg) in its room (CPathRoom::Collide line, else circle); a move that leaves the
 *    room is cut where it crosses the room's box (0xb8f90). Into a wall: Cliffed when it already
 *    was (+0x49c bit 13) or - for a type 3 actor with +0x49c bit 12 against a soft wall - when its
 *    current motion runs off a cliff edge (0xbc540: a ray along it hits a triangle with flag 2
 *    facing it, flat cosine < -0.5); else SetPosition out of the wall (overlap + 0.05 along one
 *    of 16 directions) and CollidedPathroom (0x29, handled at once) - not for the player with
 *    true world collision. Then the same in the room behind a door the move went through (CollideWithDoors;
 *    a soft wall there = Cliffed for those actors).
 * A round that moved nothing ends it; after 8 it goes back to the last position. Back on the tiles.
 * Quirks kept: the wall pass starts from the last position raised by the RADIUS but ends raised
 * by the height above, and its end is not moved by the object pushes; the box crossing finds no
 * point on the room's vertical (x = const) edges (an infinite slope), so a move leaving through
 * the left / right side is not cut; the door pass checks no cliff ahead; directions 8 / 9 push
 * with -height in the room, -sqrt(height / 2) behind a door.
 */

CollHooks coll_hooks;

Request *obj2pathroom_create(Obj *o, int die_cond)                          /* PS2 0x139a50 */
{
    Request *r = service_new_request(&coll_services[SVC_OBJ2PATHROOM]);
    if (!r) return NULL;
    coll_head(r, SVC_OBJ2PATHROOM, die_cond);
    r->master = o;
    r->lifetime = 0.0f;
    r->param = 0;
    return r;
}

static int sf_is_warg(const Obj *o)                                          /* 0x86be0 */
{
    return o && (o->flags114 & OBJ_IS_ACTOR) && (o->enemy_id == 0x5e || o->enemy_id == 0x0b);
}

static float coll_mass(const Obj *o)                     /* CCollObj::GetMass 0xdd500 */
{
    if (o == world.player && player_state.immovable) return 10000.0f;
    return o->coll ? o->coll->mass : 0.0f;
}

/* the Xbox's flat squared length (SSE single precision) */
static float len2d(const float *v)
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1];
    return xx + yy;
}

/* D3DXVec2Normalize (0xff043): x and y only; a length within 1e-5 of 1 is kept */
static void vec2_normalize(float *v)
{
    float l2 = len2d(v);
    D e = (D)l2 - 1.0;
    if ((D)-1e-5f <= e && e <= (D)1e-5f) return;
    if (l2 <= 1e-10f) { v[0] = v[1] = 0.0f; return; }
    D inv = 1.0 / sqrt((D)l2);
    v[0] = (float)(inv * v[0]);
    v[1] = (float)(inv * v[1]);
}

/* the request of `o` before the cursor goes to the end of the list, to be handled again this
 * frame (Service, Xbox 0xc77e0) */
static void service_requeue(Service *s, const Obj *o)
{
    for (Request *r = s->cursor; r; r = r->next)
        if (r->master == o) return;
    Request *head = s->head, *r = head, *prev = head;
    if (head == s->cursor) return;
    while (r->master != o) {
        if (r != head) prev = r;
        r = r->next;
        if (r == s->cursor) return;
    }
    if (r == head) {
        s->head = r->next;
        prev = r->next;
    } else {
        prev->next = r->next;
    }
    while (prev->next) prev = prev->next;
    prev->next = r;
    r->next = NULL;
}

static void obj_pos4(const Obj *o, float v[4])
{
    v[0] = o->pos.x; v[1] = o->pos.y; v[2] = o->pos.z; v[3] = 1.0f;
}

/* ObjectVObjectCollision (Xbox 0xb9140, inlined on the PS2): m ran into o */
static void obj_vs_obj(Service *s, Obj *m, Obj *o)
{
    float a[4], b[4], d[4];
    if (sf_is_warg(m) && m->coll) memcpy(a, m->coll->part_hit, 16);
    else obj_pos4(m, a);
    if (sf_is_warg(o) && o->coll) memcpy(b, o->coll->part_hit, 16);
    else obj_pos4(o, b);
    for (int k = 0; k < 4; k++) d[k] = a[k] - b[k];
    float len = sqrtf(len2d(d));
    D pd = (((D)m->pivot_height + o->pivot_height) + (D)0.05f) - len;
    if (pd < 0.0) pd = -pd;
    float pen = (float)pd;
    if (sf_is_warg(m) || sf_is_warg(o)) {
        d[0] = m->pos.x - o->pos.x; d[1] = m->pos.y - o->pos.y; d[2] = m->pos.z - o->pos.z;
        d[3] = 0.0f;
    }
    vec2_normalize(d);
    D k = (D)pen * 1.01f;
    float p[4] = { (float)(d[0] * k), (float)(d[1] * k), (float)(0.0 * k), (float)(d[3] * k) };
    float mo = coll_mass(o);
    if (mo < 0.0f || (o->flags100 & 8)) {   /* the other stays: m goes back by all of it */
        obj_set_position(m, p[0] + m->pos.x, p[1] + m->pos.y, p[2] + m->pos.z);
        return;
    }
    float mm = coll_mass(m);
    if (mm < 0.0f) {                        /* m stays */
        obj_set_position(o, o->pos.x - p[0], o->pos.y - p[1], o->pos.z - p[2]);
    } else {
        float sum = mm + mo, qm[3], qo[3];
        D inv = 1.0 / (D)sum;
        for (int c = 0; c < 3; c++) {
            float tm = mo * p[c], to = mm * -p[c];
            qm[c] = (float)(inv * tm);
            qo[c] = (float)(inv * to);
        }
        obj_set_position(o, o->pos.x + qo[0], o->pos.y + qo[1], o->pos.z + qo[2]);
        obj_set_position(m, m->pos.x + qm[0], m->pos.y + qm[1], m->pos.z + qm[2]);
    }
    o->flags100 |= 8;
    service_requeue(s, o);
}

/* the warg's body point `k` units ahead along its body (rotation `rot`) from `t`: the rotation
 * matrix's second row (0x25800, x87, rounded to floats), the transform in single precision
 * (0xff200) */
static void warg_body_point(const Vec3 *rot, const float t[4], float k, float out[4])
{
    float sa = (float)sin((D)rot->x), ca = (float)cos((D)rot->x);
    float sb = (float)sin((D)rot->y), cb = (float)cos((D)rot->y);
    float sc = (float)sin((D)rot->z), cc = (float)cos((D)rot->z);
    float row[3] = { (float)(sa * ((D)cc * sb) - (D)sc * ca), (float)(sa * ((D)sc * sb) + (D)cc * ca),
                     cb * sa };
    for (int j = 0; j < 3; j++) {
        volatile float kr = k * row[j];
        out[j] = kr + t[j];
    }
    out[3] = 1.0f;
}

/* where the line a -> b crosses the edge e1 -> e2 within both (0xb8f90): x87 slopes, so a
 * vertical edge (or move) gives no point */
static int line_cross(const float *a, const float *b, const float *e1, const float *e2, float out[2])
{
    D m1 = ((D)b[1] - a[1]) / ((D)b[0] - a[0]);
    float edx = e2[0] - e1[0], edy = e2[1] - e1[1];
    D m2 = (D)edy / edx;
    float b1 = (float)((D)a[1] - m1 * a[0]);
    float x = (float)((((D)e1[1] - m2 * e1[0]) - b1) / (m1 - m2));
    float y = (float)((D)x * m1 + b1);
    out[0] = x;
    out[1] = y;
    float axn, axx, ayn, ayx, exn, exx, eyn, eyx;
    if (b[0] >= a[0]) { axn = a[0]; axx = b[0]; } else { axn = b[0]; axx = a[0]; }
    if (b[1] >= a[1]) { ayn = a[1]; ayx = b[1]; } else { ayn = b[1]; ayx = a[1]; }
    if (e2[0] >= e1[0]) { exn = e1[0]; exx = e2[0]; } else { exn = e2[0]; exx = e1[0]; }
    if (e2[1] >= e1[1]) { eyn = e1[1]; eyx = e2[1]; } else { eyn = e2[1]; eyx = e1[1]; }
    return x >= axn && x >= exn && x <= axx && x <= exx && y >= ayn && y >= eyn && y <= ayx && y <= eyx;
}

/* the move p -> c cut where it leaves room r's box: the first of its 4 edges it crosses */
static int room_box_cross(const PathRoom *r, const float *p, const float *c, float q[4])
{
    float wx = r->box_max[0] - r->box_min[0], wy = r->box_max[1] - r->box_min[1];
    float e[4][2] = { { r->box_min[0], r->box_min[1] }, { wx + r->box_min[0], r->box_min[1] },
                      { wx + r->box_min[0], wy + r->box_min[1] }, { r->box_min[0], wy + r->box_min[1] } };
    for (int i = 1; i <= 4; i++) {
        float xy[2];
        if (!line_cross(p, c, e[i - 1], e[i & 3], xy)) continue;
        q[0] = xy[0]; q[1] = xy[1]; q[2] = r->box_min[2]; q[3] = 1.0f;
        return 1;
    }
    return 0;
}

/* DetectCliffingOnCurrentMotion (Xbox 0xbc540): a ray from the last position (z + radius) along
 * the actor's current motion hits a cliff-edge triangle (flag 2) facing it (cosine < -0.5,
 * flat) */
static int cliff_ahead(Obj *o)
{
    float k, v[4];
    if (!coll_hooks.current_motion || !coll_hooks.current_motion(o, &k, v) || !coll_world) return 0;
    D vx = (D)k * v[0], vy = (D)k * v[1];
    float d[4] = { (float)vx, (float)vy, k * v[2], k * v[3] };
    D rz = (D)o->pivot_height + o->prev_pos.z;
    float w = 1.0f + 1.0f;
    CollArg a;
    memset(&a, 0, sizeof a);
    a.start[0] = o->prev_pos.x; a.start[1] = o->prev_pos.y; a.start[2] = (float)rz; a.start[3] = w;
    a.end[0] = (float)((D)o->prev_pos.x + vx);
    a.end[1] = (float)((D)o->prev_pos.y + vy);
    a.end[2] = (float)(rz + d[2]);
    a.end[3] = w + d[3];
    memcpy(a.dir, d, 16);
    a.exclude[0] = o->coll;
    a.type_mask = 0x80000000u;
    a.coll_mask = 2;
    world_point_collision_all(coll_world, &a);
    if (!(a.flags & 1) || !a.tri || !(((const uint8_t *)a.tri)[0x4c] & 2)) return 0;
    vec2_normalize(d);
    volatile float xx = a.normal[0] * d[0], yy = a.normal[1] * d[1];
    float dot = xx + yy;
    return dot < -0.5;   /* (a double constant at 0x17aff0) */
}

static void actor_cliffed(Obj *o)                              /* CActor::Cliffed 0x81bf0 */
{
    if (o->flags49c & 0x2000) return;
    if (o->lock_target == world.player) {
        if (coll_hooks.cliff_camera) coll_hooks.cliff_camera(o);
        o->cliff_cam = 1;
    }
    msg_defer_simple(MSG_KILLING_BLOW, o, NULL, 0);
    o->flags49c |= 0x2000;
    anim_input(o, 0x2e);
}

/* the push out of a wall: overlap `res` along direction `dir` (CPathRoom::Collide's codes: 0-3
 * the sides, 4-7 the corners, 8-15 a neighbour's wall); n = the wall's normal (x, y) */
static void pathroom_push(int dir, float res, float h, int door, float v[4], float n[2])
{
    float s = 0.0f;
    if (dir >= 4 && dir <= 9) s = sqrtf(h * 0.5f);
    switch (dir) {
    case 0: v[0] = 0.0f; v[1] = -res; n[0] = 0.0f; n[1] = 1.0f; break;
    case 1: v[0] = -res; v[1] = 0.0f; n[0] = -1.0f; n[1] = 0.0f; break;
    case 2: v[0] = 0.0f; v[1] = res; n[0] = 0.0f; n[1] = -1.0f; break;
    case 3: v[0] = res; v[1] = 0.0f; n[0] = 1.0f; n[1] = 0.0f; break;
    case 4: n[0] = -s; n[1] = -s; break;
    case 5: n[0] = -s; n[1] = s; break;
    case 6: n[0] = s; n[1] = s; break;
    case 7: n[0] = s; n[1] = -s; break;
    case 8: n[0] = h * -0.1f; n[1] = door ? -s : -h; break;
    case 9: n[0] = h * 0.1f; n[1] = door ? -s : -h; break;
    case 10: n[0] = h * -0.1f; n[1] = h; break;
    case 11: n[0] = h * 0.1f; n[1] = h; break;
    case 12: n[0] = -h; n[1] = h * -0.1f; break;
    case 13: n[0] = -h; n[1] = h * 0.1f; break;
    case 14: n[0] = h; n[1] = h * -0.1f; break;
    case 15: n[0] = h; n[1] = h * 0.1f; break;
    default: return;   /* (the push of before stays) */
    }
    if (dir < 4) { v[2] = 0.0f; v[3] = 1.0f; return; }
    v[0] = res * n[0]; v[1] = res * n[1]; v[2] = res * 0.0f; v[3] = res * 1.0f;
}

static void pathroom_out(Obj *o, int dir, float res, float h, int door, float v[4], float n[2])
{
    pathroom_push(dir, res, h, door, v, n);
    if (o->type == 1 && player_state.true_world_col) return;
    obj_set_position(o, v[0] + o->pos.x, v[1] + o->pos.y, v[2] + o->pos.z);
    float nn[4] = { n[0], n[1], 0.0f, 1.0f };
    msg_collided_pathroom(o, v, nn);
}

void obj2pathroom_handle(Service *s, Request *r)                            /* 0xbc750 */
{
    Obj *o = r->master;
    if (o->script_controlled) return;
    if (!(o->flags101 & 0x08) || !(o->flags101 & 0x10) || !(o->flags101 & 0x40)) return;
    PathRoom *room = pathmap_get_room(&pathmap, o->room);
    if (!room_good(room)) return;
    int cliffy = o->type == 3 && (o->flags49c & 0x1000);
    room_unoccupy(room, o);
    int rounds = 0, dir = 0;
    for (;;) {
        int again = 0;
        float rad = o->pivot_height;
        float P[4] = { o->prev_pos.x, o->prev_pos.y, rad + o->prev_pos.z, 1.0f + 1.0f };
        float C[4] = { o->pos.x, o->pos.y, rad + o->pos.z, 1.0f + 1.0f };
        float v[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, n[2] = { 0.0f, 0.0f };
        int moved = !(P[0] == C[0] && P[1] == C[1] && P[2] == C[2] && P[3] == C[3]);
        if (moved || sf_is_warg(o)) {   /* the objects */
            CollArg a;
            memset(&a, 0, sizeof a);
            memcpy(a.start, P, 16);
            memcpy(a.end, C, 16);
            for (int k = 0; k < 4; k++) a.dir[k] = C[k] - P[k];
            a.radius = rad;
            a.radius2 = rad * rad;
            a.exclude[0] = o->coll;
            a.type_mask = o->type == 1 ? 0x81000080u : 0x80u;
            if (o->flags49c & ACTOR_ON_SCREEN) a.type_mask |= 0x80000eu;
            a.coll_mask = 2;
            if (coll_world) world_sphere_penetrating_object(coll_world, &a);
            if (sf_is_warg(o) && o->coll) {
                CollObj *mc = o->coll;
                if (!(a.flags & 1) && mc->parts > 1) {
                    for (int i = 1; i <= 2 && !(a.flags & 1); i++) {
                        float A[4], B[4];
                        float k = (float)i * 2.5f;
                        warg_body_point(&o->prev_rot, P, k, A);
                        warg_body_point(&o->rot, C, k, B);
                        memcpy(a.start, A, 16);
                        memcpy(a.end, B, 16);
                        for (int c = 0; c < 4; c++) a.dir[c] = B[c] - A[c];
                        if (coll_world) world_sphere_penetrating_object(coll_world, &a);
                        if (a.flags & 1) {
                            mc->part_hit[0] = B[0]; mc->part_hit[1] = B[1];
                            mc->part_hit[2] = B[2] - rad; mc->part_hit[3] = 1.0f;
                        }
                    }
                } else {
                    obj_pos4(o, mc->part_hit);
                }
            }
            if ((a.flags & 1) && a.obj) {
                Obj *other = a.obj->obj;
                int hit = 0;
                if (a.obj->coll_type == 3) {   /* an oriented box: back along it */
                    float dot = dot3(a.dir, a.normal);
                    float f = dot < -0.001f ? dot : -0.001f, d[4];
                    for (int c = 0; c < 4; c++) {
                        float fn = f * a.normal[c], e = 0.0032f * a.normal[c];
                        d[c] = a.end[c] - a.start[c];
                        d[c] = d[c] - fn;
                        d[c] = d[c] + e;
                    }
                    obj_set_position(o, P[0] + d[0], P[1] + d[1], P[2] + -rad);
                    hit = 1;
                } else {
                    int push = 1;
                    if (other->flags114 & OBJ_IS_ACTOR) {
                        if (other->flags49c & ACTOR_ON_GROUND) {
                            if (other->enemy_id != 4 && !(other->type == 2 && o->enemy_id == 4)) push = 0;
                        } else if (o->flags49c & ACTOR_ON_GROUND) {
                            push = 0;
                        }
                    }
                    if (push) {
                        obj_vs_obj(s, o, other);
                        hit = 1;
                    }
                }
                if (hit) {
                    float neg[4] = { -a.normal[0], -a.normal[1], -a.normal[2], -a.normal[3] };
                    msg_collided_occupant(o, C, a.normal, other);
                    msg_collided_occupant(other, C, neg, o);
                    again = 1;
                }
            }
        }
        float h = sf_is_warg(o) ? 1.0f : (o->flags49c & ACTOR_ON_GROUND) ? 1.5f : 0.5f;
        C[0] = o->pos.x; C[1] = o->pos.y; C[2] = h + o->pos.z; C[3] = 1.0f + 1.0f;
        uint8_t soft = 0;
        float res = 0.0f;
        if (room_point_in(room, P)) {   /* its own room's walls */
            float q[4];
            const float *to = C;
            int ok = 1;
            if (!room_point_in(room, C)) {
                ok = room_box_cross(room, P, C, q);
                to = q;
            }
            if (ok) {   /* (Collide returns unrounded x87 values; the sum is stored as a float) */
                D l = room_collide_line_x(room, P, to, &dir, &soft);
                res = (float)(l == 0.0 ? room_collide_circle_x(room, to, h, &dir, &soft) : (D)h + l);
            }
        }
        if (res > 0.0f) {
            if ((o->flags49c & 0x2000) || (soft && cliffy && cliff_ahead(o))) {
                actor_cliffed(o);
            } else {
                again = 1;
                pathroom_out(o, dir, res + 0.05f, h, 0, v, n);
            }
        }
        float pv[4] = { o->prev_pos.x, o->prev_pos.y, o->prev_pos.z, 1.0f }, cv[4];
        obj_pos4(o, cv);
        PathRoom *r2 = pathmap_get_room(&pathmap, room_collide_doors(&pathmap, room, pv, cv));
        if (r2 != room && room_good(r2) && room_point_in(r2, C)) {   /* the room behind a door */
            D t = 0.0;
            float q[4];
            int ok = 1;
            const float *from = P;
            if (!room_point_in(r2, P)) {
                ok = room_box_cross(r2, P, C, q);
                from = q;
            }
            if (ok) {   /* (here the sum stays unrounded until the 0.05 is added) */
                D l = room_collide_line_x(r2, from, C, &dir, &soft);
                t = l == 0.0 ? room_collide_circle_x(r2, C, h, &dir, &soft) : l + h;
            }
            if (t > 0.0) {
                if (soft && cliffy) {
                    actor_cliffed(o);
                } else {
                    again = 1;
                    pathroom_out(o, dir, (float)(t + (D)0.05f), h, 1, v, n);
                }
            }
        }
        if (!again) break;
        if (++rounds >= 8) break;
    }
    if (rounds == 8 && !(o->type == 1 && player_state.true_world_col))
        obj_set_position(o, o->prev_pos.x, o->prev_pos.y, o->prev_pos.z);
    room_occupy(room, o);
}

static void coll_nothing(Service *s, Request *r) { (void)s; (void)r; }

void coll_services_register(void)
{
    static const struct { int slot; void (*h)(Service *, Request *); const char *name; } S[] = {
        { SVC_CAMERA2WORLD, coll_nothing, "Camera2WorldCollisionService" },
        { SVC_OBJ2WORLD, obj2world_handle, "Obj2WorldCollisionService" },
        { SVC_LOS, los_handle, "LOSCollisionService" },
        { SVC_BRAIN2WORLD, brain2world_handle, "Brain2WorldCollisionService" },
        { SVC_OBJ2PATHROOM, obj2pathroom_handle, "Obj2PathroomCollisionService" },
    };
    for (unsigned i = 0; i < sizeof S / sizeof *S; i++) {
        coll_services[S[i].slot] = (Service){ .handle = S[i].h, .name = S[i].name };
        services.services[S[i].slot] = &coll_services[S[i].slot];
    }
}
