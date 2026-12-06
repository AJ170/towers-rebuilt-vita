/* Linked attacks: two characters in one pair of animations (a warg's pounce, a troll's grab, the
 * hero's late killing moves). A pair is two records of the linked-animation database (tag 930), one
 * for each side.
 *
 * Replaces (Xbox): the record look-up 0x6d150, the window test ClNoamFigure 0x28d50, the figure's
 * time in an animation 0x28f60, can a pair start ClNoamController 0x26d20 (with its way test 0x266a0
 * and the partner's end position 0x25940), playLinkedAnim 0x27600, CActor's start 0x81330 and the
 * script command PlayLinkedAnimation 0xa1290 [280].
 *
 * A pair starts when both records exist for (attacker = the one who starts), both figures are in one
 * of the animations their record names (within its window), they stand between the smallest and the
 * largest distance, each faces the other within its record's limits, the ground under the two end
 * positions is there and about as high, and the way to them is free. Then each controller keeps where
 * it has to stand and its animation; the anim machines' states 1001 / 1002 play it (animstate.c), and
 * GetPosition moves each along during the blend. The facing the Xbox also keeps (+0x19c) is never read.
 * (Looks like a slip, kept: the distance is measured with the positions' w too, always 1 - 1.) */
#include "linked.h"

#include <math.h>
#include <string.h>

#include "../anim/animstate.h"
#include "../anim/controller.h"
#include "../anim/figure.h"
#include "../player/player.h"
#include "brain.h"
#include "collision.h"
#include "gamedb.h"
#include "object.h"
#include "pathmap.h"
#include "platform.h"
#include "service.h"
#include "inputs.h"

#define DEG2RAD_RT 0.0174532942f    /* the run-time pi / 180 (0x20115c) */
#define TWO_PI_RT  6.28318548f      /* 0x201154 */

const LinkedAnimRecord *linked_record(int my, int victim, int attacker, int type)      /* 0x6d150 */
{
    const GameDb *db = &gamedb[GDB_LINKED_ANIM];
    const LinkedAnimRecord *r = (const LinkedAnimRecord *)db->records;
    for (int i = 0; i < db->count; i++)
        if (r[i].my_enemy == my && r[i].victim_enemy == victim && r[i].attacker_enemy == attacker && r[i].type == type)
            return &r[i];
    return NULL;
}

static int state_in_window(const struct AnimState *s, int anim, const LinkedAnimRecord *r)
{
    float t = (float)s->time;
    return s->anim == anim && r->min_window <= t && (t < r->max_window || r->max_window == -1.0f);
}

static int in_window(const struct AnimFigure *f, const LinkedAnimRecord *r)            /* 0x28d50 */
{
    for (int i = 0; i < r->from_anims && i < 8; i++)
        if (r->from_anim[i] == -1 || state_in_window(&f->st[0], r->from_anim[i], r) ||
            (f->states > 1 && state_in_window(&f->st[1], r->from_anim[i], r)))
            return 1;
    return 0;
}

static int time_in(const struct AnimFigure *f, int anim)                              /* 0x28f60 */
{
    if (f->st[0].anim == anim) return f->st[0].time;
    if (f->states > 1 && f->st[1].anim == anim) return f->st[1].time;
    return -1;
}

/* is the way `h` between the two limits (angles; the x87 keeps the second limit and `h` unrounded) */
static int faces(float lo, float hi_f, float h_f)
{
    double hi = hi_f, h = h_f;
    if (lo < 0.0f) lo = (float)((double)TWO_PI_RT + lo);
    if (hi < 0.0) hi += TWO_PI_RT;
    if ((double)lo + 1e-5 > hi) hi += TWO_PI_RT;
    if (h < 0.0) h += TWO_PI_RT;
    if (h < lo) {
        h += TWO_PI_RT;
        return h < hi && !((float)h < lo);
    }
    return h < hi;
}

/* the ground within 6 above or below */
static int ground(const float p[4], float *z)
{
    CollArg a;
    memset(&a, 0, sizeof a);
    memcpy(a.start, p, 16);
    memcpy(a.end, p, 16);
    a.start[2] = p[2] + 6.0f;
    a.end[2] = p[2] - 6.0f;
    a.start[3] = a.end[3] = 1.0f;
    a.dir[2] = a.end[2] - a.start[2];
    a.sector = -1;
    if (!coll_world) return 0;
    world_point_collision(coll_world, &a);
    if (!(a.flags & 1)) return 0;
    *z = a.start[2] + a.t * a.dir[2];
    return 1;
}

/* half of 0x266a0: from where `o` stands to p, the other one out of the way */
static int way_free(Obj *o, Obj *other, const float p[4])
{
    const float from[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f }, at[4] = { other->pos.x, other->pos.y, other->pos.z, 1.0f };
    PathRoom *r = pathmap_get_room(&pathmap, o->room);
    if (room_good(r)) {
        room_unoccupy(r, o);
        if (room_point_in(r, at)) room_unoccupy(r, other);
        room_create_overlay(r);
        return room_point_in(r, p) && room_clear_path(r, from, p);
    }
    CollArg a;
    memset(&a, 0, sizeof a);
    for (int k = 0; k < 3; k++) {
        a.start[k] = from[k] + (k == 2 ? 2.0f : 0.0f);
        a.end[k] = p[k] + (k == 2 ? 2.0f : 0.0f);
        a.dir[k] = a.end[k] - a.start[k];
    }
    a.start[3] = a.end[3] = 1.0f;
    a.radius = o->coll ? o->coll->radius : 0.0f;
    a.radius2 = a.radius * a.radius;
    a.exclude[0] = o->coll;
    a.exclude[1] = other->coll;
    a.type_mask = 0x80008e;
    a.sector = -1;
    if (!coll_world) return 1;
    world_sphere_collision_all(coll_world, &a);
    return !(a.flags & 1);
}

/* the place `by` from p along the way from q to p */
static void place(const Vec3 *p, const Vec3 *q, float by, float out[4])
{
    float d[4] = { p->x - q->x, p->y - q->y, p->z - q->z, 0.0f };
    coll_normalize_xbox(d);
    out[0] = p->x + d[0] * by;
    out[1] = p->y + d[1] * by;
    out[2] = p->z + d[2] * by;
    out[3] = 1.0f;
}

int linked_can_start(Obj *o, Obj *t)                                                  /* 0x26d20 */
{
    struct AnimController *c = o ? o->anim_ctl : NULL, *d = t ? t->anim_ctl : NULL;
    if (!c || !d || !c->fig || !d->fig || c->linked) return 0;
    const LinkedAnimRecord *r = linked_record(o->enemy_id, t->enemy_id, o->enemy_id, 0);
    const LinkedAnimRecord *q = linked_record(t->enemy_id, o->enemy_id, o->enemy_id, 0);
    if (!r || !q || !in_window(c->fig, r) || !in_window(d->fig, q)) return 0;
    float dx = o->pos.x - t->pos.x, dy = o->pos.y - t->pos.y, dz = o->pos.z - t->pos.z;
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!((double)r->ideal_dist < (double)len + q->max_dist + r->max_dist) ||
        (double)r->ideal_dist < (double)len + q->min_dist + r->min_dist) return 0;
    const double deg = DEG2RAD_RT;
    float lo = (float)(deg * r->min_facing), hi = (float)(deg * r->max_facing), id = (float)(deg * r->ideal_facing);
    float h = (float)(player_heading_x87(dx, (double)t->pos.y - o->pos.y) + id);
    if (!faces((float)((double)lo + o->rot.z), (float)((double)hi + o->rot.z), h)) return 0;
    lo = (float)(deg * q->min_facing), hi = (float)(deg * q->max_facing), id = (float)(deg * q->ideal_facing);
    h = (float)(player_heading_x87((double)t->pos.x - o->pos.x, (double)o->pos.y - t->pos.y) + id);
    if (!faces((float)((double)lo + t->rot.z), (float)((double)hi + t->rot.z), h)) return 0;
    /* how much of the difference each makes up: between its smallest and largest step */
    double span = (double)r->max_dist - r->min_dist + q->max_dist - q->min_dist;
    float u = span != 0.0 ? (float)(((double)r->ideal_dist - r->min_dist - q->min_dist - len) / span) : 0.0f;
    float v = (float)(1.0 - (double)u), p1[4], p2[4], z1, z2;
    place(&o->pos, &t->pos, (float)((double)v * r->min_dist + (double)u * r->max_dist), p1);
    place(&t->pos, &o->pos, (float)((double)v * q->min_dist + (double)u * q->max_dist), p2);
    if (!ground(p1, &z1) || !ground(p2, &z2) || fabsf(z1 - z2) > r->height_threshold) return 0;
    int a = way_free(o, t, p1), b = way_free(t, o, p2);
    if (!a || !b) return 0;
    memcpy(c->link_to, p1, 16);
    c->link_anim = r->anim;
    memcpy(d->link_to, p2, 16);                                                       /* 0x25940 */
    d->link_anim = q->anim;
    return 1;
}

void linked_play(struct AnimController *c, int second)                                /* 0x27600 */
{
    Obj *o = c->client, *p = o ? o->link_target : NULL;
    if (!p || !p->anim_ctl || !p->anim_ctl->fig || !c->fig) return;
    int attacker = second ? p->enemy_id : o->enemy_id;
    const LinkedAnimRecord *r = linked_record(o->enemy_id, p->enemy_id, attacker, 0);
    const LinkedAnimRecord *q = linked_record(p->enemy_id, o->enemy_id, attacker, 0);
    if (!r || !q) return;
    int start = 0, length;
    if (q->cyclelock_type == 3) {           /* from where the partner is in its animation */
        start = time_in(p->anim_ctl->fig, q->from_anim[0]);
        if (start == -1) start = 0;
    }
    if (r->snap_position) memcpy(c->link_from, c->link_to, 16);
    else { c->link_from[0] = o->pos.x; c->link_from[1] = o->pos.y; c->link_from[2] = o->pos.z; c->link_from[3] = 1.0f; }
    memcpy(&length, &r->transition_time, 4);    /* (the record's word is a whole number) */
    anim_ctl_set_next_anim(c, c->link_anim, length, r->cyclelock_type, r->time_factor, 0, start);
    c->linked = 1;
}

int linked_start(Obj *a, Obj *t)                                                      /* 0x81330 */
{
    if (!linked_can_start(a, t)) return 0;
    a->link_target = t;
    if (a == world.player) player_state.lock_target1 = t;
    if (a->brain) {
        brain_force_target(a->brain, t);
        a->brain->keep_time = 3.0f;
    }
    t->link_target = a;
    if (t == world.player) player_state.lock_target1 = a;
    if (a->anim_state) anim_state_input(a->anim_state, INP_LINKEDATTACK);
    if (t->anim_state) anim_state_input(t->anim_state, INP_LINKEDVICTIM);
    t->lock_target = a;
    if (t == world.player) player_state.lock_target3 = a;
    t->struck_by = NULL;
    return 1;
}
