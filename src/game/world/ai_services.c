/* The brain services - see service.h.
 *
 * Replaces (PS2 / Xbox handler): DeathService 0x12f0c0 / 0xb7090, DirService 0x12f2c0 /
 * 0xb6f00, RangeService 0x12f830 / 0xb7da0, DetectTargetService 0x130410 / 0x9d3b0 (empty),
 * BrainMaintainAnimStateService 0x130530 / 0xb6ec0, BrainAnimService 0x1305e0 / 0xb6e40,
 * FaceLastDetectedService 0x130700 / 0xb6d80 (+ CreateRequest 0x130850), BrainGotoService
 * 0x131a30 / 0xb7420 (+ both CreateRequests 0x133430 / 0x133700, which also file the
 * PathFindService request), CBrain::Face 0x12ce60. Both builds behave the same here; offsets
 * in comments are PS2 ones.
 *
 * PathFindService (PS2 0x130b80 / Xbox 0xb6550) uses the path rooms (pathmap.c).
 *
 * Quirks kept: RangeService stops counting the time without a target at 21 s (it sets 21
 * once past 20); FaceLastDetected and BrainGoto ignore the request's lifetime for the turn;
 * BrainGoto measures from the body's LAST position (+0x130), slides it (SetPosition) in step
 * with the animation's time left - with the original's ms -> s conversion - and its "arrived"
 * test only fires on a frame that moved; GetTimeLeftInMostRecentAnimation /
 * GetTotalTimeInMostRecentAnimation come from the animation player (anim_hooks).
 */
#include "service.h"
#include "brain.h"
#include "pathmap.h"

#include <math.h>
#include <string.h>

#include "platform.h"
#include "inputs.h"

#define PI_F 3.1415927f

Service brain_ai_services[0x0d];
float anim_total_trans = 10.0f;

static int is_actor(const Obj *o) { return o && (o->flags114 & OBJ_IS_ACTOR); }

static float wrap_pi(float d)
{
    if (PI_F < d) d -= PI_F + PI_F;
    if (d < -PI_F) d += PI_F + PI_F;
    return d;
}

static void mark_dead(Request *r) { r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40); }

static void ai_head(Request *r, int type, Brain *b, int die_cond)
{
    r->u.brain_ai.brain = b;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | type);
    r->master = b->body;
    r->lifetime = 0.0f;
}

Request *ai_brain_request(int type, Brain *b, int die_cond)
{
    if (!b->body) {
        plat_log(PLAT_LOG_WARN, "brain service %d without a body (the original asserts)", type);
        return NULL;
    }
    Request *r = service_new_request(&brain_ai_services[type]);
    if (!r) return NULL;
    ai_head(r, type, b, die_cond);
    r->param = 0;
    return r;
}

/* ---- Death / Dir / Range ------------------------------------------------------------------- */

void death_handle(Service *s, Request *r)                                  /* 0x12f0c0 */
{
    (void)s;
    if (request_is_dead(r, services.dt) || (r->b1 & 0x10)) return;
    Brain *b = r->u.brain_ai.brain;
    if (!b || !b->target) return;
    Obj *m = is_actor(r->master) ? r->master : NULL, *t = is_actor(b->target) ? b->target : NULL;
    if (m && t && !obj_is_alive(t) && m->brain) brain_ctrl_input(&m->brain->ctrl, INP_TARGET_DEAD);
}

void dir_handle(Service *s, Request *r)                                    /* 0x12f2c0 */
{
    (void)s;
    if (request_is_dead(r, services.dt) || (r->b1 & 0x10)) return;
    Brain *b = r->u.brain_ai.brain;
    if (!b || !b->target) return;
    Obj *m = r->master, *t = b->target;
    if (!is_actor(m)) return;
    float dx = t->pos.x - m->pos.x, dy = t->pos.y - m->pos.y;
    if (!(0.1f <= sqrtf(dy * dy + dx * dx))) return;
    float h = octant_heading(dx, dy);
    if (h < -PI_F) h += PI_F + PI_F;
    else if (PI_F < h) h -= PI_F + PI_F;
    float d = h - m->rot.z;
    if (PI_F < d) d -= PI_F + PI_F;
    if (PI_F < d) d -= PI_F + PI_F;
    if (d < -PI_F) d += PI_F + PI_F;
    if (d < -PI_F) d += PI_F + PI_F;
    if (0.0f < d) anim_input(m, 0x15);
    else if (d < 0.0f) anim_input(m, 0x16);
}

void range_handle(Service *s, Request *r)                                  /* 0x12f830 */
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt)) return;
    Brain *b = r->u.brain_ai.brain;
    if ((b->flags >> 17 & 1) || (b->flags >> 18 & 1)) {
        brain_ctrl_input(&b->ctrl, INP_UNALERT);
        return;
    }
    if (!b->target) {
        b->no_target_time += dt;
        if (20.0f < b->no_target_time) b->no_target_time = 21.0f;
        b->final_target = NULL;
        brain_ctrl_input(&b->ctrl, INP_UNALERT);
        msg_defer_simple(MSG_UNALERT, r->master, NULL, 0);
        if (!b->target) return;
    } else {
        b->final_target = b->target;
        b->no_target_time = 0.0f;
        anim_input(b->body, 0x3b);
    }
    Obj *t = b->target, *body = b->body;
    float tp[3] = { t->pos.x, t->pos.y, t->pos.z }, lead[3] = { tp[0], tp[1], tp[2] };
    if (is_actor(t)) {                       /* half a frame of its movement ahead */
        float inv = 1.0f / dt;
        lead[0] = tp[0] + (t->pos.x - t->prev_pos.x) * inv * 0.5f;
        lead[1] = tp[1] + (t->pos.y - t->prev_pos.y) * inv * 0.5f;
        lead[2] = tp[2] + (t->pos.z - t->prev_pos.z) * inv * 0.5f;
    }
    float ax = tp[0] - body->pos.x, ay = tp[1] - body->pos.y, az = tp[2] - body->pos.z;
    float dist = sqrtf(az * az + ax * ax + ay * ay);
    float lx = lead[0] - body->pos.x, ly = lead[1] - body->pos.y, lz = lead[2] - body->pos.z;
    float ldist = sqrtf(lz * lz + lx * lx + ly * ly);
    int high = 3.0 < fabs((double)lz);
    if (b->flags >> 20 & 1) high = 0;
    if (t->type == 0x18) {                   /* siege ladders: flat distances, no height test */
        if (body->pos.z <= t->coll_zmax && t->coll_zmin <= body->pos.z) high = 0;
        dist = sqrtf(ay * ay + ax * ax);
        ldist = sqrtf(ly * ly + lx * lx);
    }
    int flat = body->range_flat != 0;
    if (flat) high = 0;
    int in;
    if (body->range_far < dist) in = 0xb;
    else if (body->dist_player_range < dist) in = 0xc;
    else if (body->dist_archer < dist || (body->dist_hold < dist && high))
        in = (flat || lz / dist <= 0.4f) ? 0xd : 0xc;
    else if (body->reach < dist) in = 0xe;
    else if (body->attacker_range < dist) in = 0xf;
    else if (body->melee_range0 < dist) in = body->melee_range0 < ldist ? 0x36 : 0x10;
    else if (body->dist_hold < dist) {
        if (body->melee_range1 < ldist) in = 0x10;
        else if (body->melee_range1 != 0.0f && body->melee_range2 < ldist) in = 0x11;
        else in = body->melee_range2 != 0.0f ? 0x12 : -1;
    } else in = 0x13;
    if (in >= 0) brain_ctrl_input(&b->ctrl, in);
    if (b->ac == 3) {
        brain_ctrl_input(&b->ctrl, INP_CENTRAL_CONE);
        /* behind the target (more than 90 degrees off its heading): it hears about it */
        float d = wrap_pi(octant_heading(body->pos.x - t->pos.x, body->pos.y - t->pos.y) - t->rot.z);
        if (1.5707964f <= fabsf(d)) msg_defer_simple(0x1b, body, t, 0);
    } else if (b->ac == 2 || b->ac == 1) {
        brain_ctrl_input(&b->ctrl, b->ac == 2 ? 7 : 8);
        b->last_seen[0] = t->pos.x; b->last_seen[1] = t->pos.y; b->last_seen[2] = t->pos.z;
        b->last_seen[3] = 1.0f;
    }
    t = b->target;
    if (!t) return;
    if (t == world.player) brain_ctrl_input(&b->ctrl, INP_TARGET_HERO);
    else if (t->type == 2) brain_ctrl_input(&b->ctrl, INP_TARGET_FELLOWSHIP);
    else if (t->type == 3) brain_ctrl_input(&b->ctrl, INP_TARGET_ENEMY);
    else if (t->type == 7) brain_ctrl_input(&b->ctrl, INP_TARGET_PROP);
    else if (t->type == 0x18) brain_ctrl_input(&b->ctrl, INP_TARGET_SIEGELADDER);
}

/* ---- the animation-holding ones -------------------------------------------------------------- */

void maintain_anim_handle(Service *s, Request *r)                         /* 0x130530 */
{
    (void)s;
    if (request_is_dead(r, services.dt)) mark_dead(r);
    anim_input(r->u.brain_ai.brain->body, r->u.brain_ai.v.input);
}

void brain_anim_handle(Service *s, Request *r)                            /* 0x1305e0 */
{
    (void)s;
    Brain *b = r->u.brain_ai.brain;
    if (!request_is_dead(r, services.dt)) {
        if (r->b1 & 1) { mark_dead(r); r->b1 &= 0xFE; }
        return;
    }
    brain_stop(b);
    motion_unlock_heading(b->body->motion);
    b->flags &= ~0x10000u;
    if (r->param) msg_trigger(b->body, r->param);
}

void face_last_detected_handle(Service *s, Request *r)                    /* 0x130700 */
{
    (void)s;
    if (request_is_dead(r, services.dt)) return;
    if (r->b1 & 1) { mark_dead(r); r->b1 &= 0xFE; return; }
    Obj *body = r->u.brain_ai.brain->body;
    float d = wrap_pi(r->u.brain_ai.v.heading - body->rot.z);
    if (fabsf(d) < 0.01f) {
        mark_dead(r);
        if (r->param) msg_trigger(body, r->param);
    }
}

/* CBrain::Face (0x12ce60): unlock the heading and aim the body 100 ahead at `h` */
static void brain_face(Brain *b, float h)
{
    Obj *body = b->body;
    motion_unlock_heading(body->motion);
    /* Xbox 0x53e00 -> 0xb6090: (0, 1, 0) turned by the rotation matrix (0, 0, h) (0x278f0: the
     * sine / cosine rounded to floats), then x 100 + the position in x87 precision */
    float sx = -(float)sin((double)h), cy = (float)cos((double)h);
    b->goto_pos[0] = (float)((double)sx * 100.0 + (double)body->pos.x);
    b->goto_pos[1] = (float)((double)cy * 100.0 + (double)body->pos.y);
    b->goto_pos[2] = body->pos.z;
    b->goto_pos[3] = 1.0f;
}

Request *face_last_detected_create(Brain *b, const float point[4], int die_cond, int trigger)
{
    Request *r = service_new_request(&brain_ai_services[SVC_FACE_LAST_DETECTED]);
    if (!r) return NULL;
    Obj *body = b->body;
    r->u.brain_ai.brain = b;
    r->u.brain_ai.v.heading = octant_heading(point[0] - body->pos.x, point[1] - body->pos.y);
    brain_face(b, r->u.brain_ai.v.heading);
    ai_head(r, SVC_FACE_LAST_DETECTED, b, die_cond);
    r->param = trigger;
    return r;
}

/* ---- BrainGoto ------------------------------------------------------------------------------- */

static void pathfind_fill(Request *pf, Obj *body, const float dest[4], Obj *goal)
{
    pf->u.pathfind.from[0] = body->pos.x; pf->u.pathfind.from[1] = body->pos.y;
    pf->u.pathfind.from[2] = body->pos.z; pf->u.pathfind.from[3] = 1.0f;
    memcpy(pf->u.pathfind.dest, dest, 16);
    memcpy(pf->u.pathfind.waypoint, dest, 16);
    pf->b0 &= 0xBF;
    pf->b0 = (uint8_t)((pf->b0 & 0x7F) | 0x80);
    pf->b0 = (uint8_t)((pf->b0 & 0xC0) | SVC_PATHFIND);
    pf->master = body;
    pf->lifetime = 0.0f;
    pf->u.pathfind.goal = goal;
    pf->u.pathfind.have_path = 1;
}

static Request *goto_new(float stop_dist, Brain *b, int walk, int die_cond, int trigger, int strafe, int snap)
{
    Request *r = service_new_request(&brain_ai_services[SVC_BRAIN_GOTO]);
    if (!r) return NULL;
    r->u.brain_goto.flags = (uint8_t)((r->u.brain_goto.flags & 0xFD) | ((walk & 1) << 1));
    r->u.brain_goto.brain = b;
    r->u.brain_goto.stop_dist = stop_dist;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_BRAIN_GOTO);
    r->master = b->body;
    r->lifetime = 0.0f;
    r->param = trigger;
    r->u.brain_goto.strafe = strafe != 0;
    r->u.brain_goto.snap = (uint8_t)snap;
    return r;
}

Request *brain_goto_point_create(float stop_dist, Brain *b, const float point[4], int walk,
                                 int pathfind, int die_cond, int trigger, int strafe, int snap) /* 0x133430 */
{
    Request *r = goto_new(stop_dist, b, walk, die_cond, trigger, strafe, snap);
    if (!r) return NULL;
    r->u.brain_goto.target = NULL;
    memcpy(r->u.brain_goto.point, point, 16);
    memcpy(r->u.brain_goto.dest, point, 16);
    r->u.brain_goto.pathfind = pathfind != 0;
    if (!pathfind) {
        b->aux_req = NULL;
    } else {
        Request *pf = service_new_request(&brain_ai_services[SVC_PATHFIND]);
        if (pf) pathfind_fill(pf, b->body, point, NULL);
        b->aux_req = pf;
    }
    return r;
}

Request *brain_goto_obj_create(float stop_dist, Brain *b, Obj *target, int walk, int pathfind,
                               int die_cond, int trigger, int strafe, int snap)    /* 0x133700 */
{
    if (!target) return NULL;
    Request *r = goto_new(stop_dist, b, walk, die_cond, trigger, strafe, snap);
    if (!r) return NULL;
    r->u.brain_goto.target = target;
    r->u.brain_goto.point[0] = r->u.brain_goto.point[1] = r->u.brain_goto.point[2] = 0.0f;
    r->u.brain_goto.point[3] = 1.0f;
    float tp[4] = { target->pos.x, target->pos.y, target->pos.z, 1.0f };
    memcpy(r->u.brain_goto.dest, tp, 16);
    r->u.brain_goto.pathfind = pathfind != 0;
    if (!pathfind) {
        b->aux_req = NULL;
    } else {
        if (b->aux_req) mark_dead(b->aux_req);
        Request *pf = service_new_request(&brain_ai_services[SVC_PATHFIND]);
        if (pf) pathfind_fill(pf, b->body, tp, target);
        b->aux_req = pf;
    }
    return r;
}

/* the body faces `dest` within 30 degrees of heading h (Xbox 0xb7120) */
static int faces(const Obj *body, const float dest[4], float h)
{
    float d = octant_heading(dest[0] - body->prev_pos.x, dest[1] - body->prev_pos.y) - h;
    d = wrap_pi(d);
    return fabsf(d) < 0.5236f;
}

static void goto_set(Brain *b, float x, float y, float z, float w)
{
    b->goto_pos[0] = x; b->goto_pos[1] = y; b->goto_pos[2] = z; b->goto_pos[3] = w;
}

static void goto_finish(Request *r)
{
    Brain *b = r->u.brain_goto.brain;
    if (r->u.brain_goto.pathfind && b->aux_req) mark_dead(b->aux_req);
    mark_dead(r);
    b->aux_req = NULL;
    b->goto_req = NULL;
    brain_ctrl_input(&b->ctrl, INP_RECOVERED);
    if (r->param) {
        msg_defer_frame(MSG_TRIGGER, r->master, r->param, NULL);
        if (r->u.brain_goto.target) msg_trigger(r->u.brain_goto.target, r->param);
    }
}

void brain_goto_handle(Service *s, Request *r)                            /* 0x131a30 */
{
    (void)s;
    float dt = services.dt;
    Brain *b = r->u.brain_goto.brain;
    if (request_is_dead(r, dt)) {
        if (b->aux_req) mark_dead(b->aux_req);
        b->aux_req = NULL;
        b->goto_req = NULL;
        return;
    }
    if (r->b1 & 1) {
        mark_dead(r);
        if (b->aux_req) mark_dead(b->aux_req);
        b->aux_req = NULL;
        b->goto_req = NULL;
        r->b1 &= 0xFE;
        return;
    }
    if ((b->flags & 0x8000) && r->master != world.player) return;   /* paused */
    if (b->flags & 0x80000) { b->flags &= ~0x80000u; return; }    /* skip one frame */
    if (!b->aux_req && r->u.brain_goto.pathfind) return;
    Obj *body = b->body, *t = r->u.brain_goto.target;
    float tgt[4], raw[4];
    int led = 0;
    if (!t) {
        memcpy(tgt, r->u.brain_goto.point, 16);
    } else {
        tgt[0] = t->pos.x; tgt[1] = t->pos.y; tgt[2] = t->pos.z; tgt[3] = 1.0f;
        if (is_actor(t)) {
            Brain *mb = r->master->brain;
            Obj *l = mb->leader;
            if (l == t && is_actor(l)) {        /* the leader: its side / behind spot */
                float h = 0.0f, d = 0.0f;
                int side = mb->followers;
                if (side == 0) { h = PI_F * 0.5f + l->rot.z; d = 6.0f; }
                else if (side == 1) { h = l->rot.z - PI_F * 0.5f; d = 6.0f; }
                else if (side == 2) { h = l->rot.z + PI_F; d = 4.0f; }
                if (side >= 0 && side <= 2) {
                    float bx = tgt[0], by = tgt[1];
                    tgt[0] = -sinf(h) * d + bx;
                    tgt[1] = cosf(h) * d + by;
                    tgt[3] = 1.0f;
                }
            } else if (t->room == r->master->room) {   /* steer half its movement ahead (the
                                                        * stop test below keeps its position) */
                float v1[4] = { t->pos.x - t->prev_pos.x, t->pos.y - t->prev_pos.y, t->pos.z - t->prev_pos.z, 0.0f };
                float v2[4] = { t->prev_pos.x - t->prev_pos2.x, t->prev_pos.y - t->prev_pos2.y,
                                t->prev_pos.z - t->prev_pos2.z, 0.0f };
                float *v = sqrtf(v1[0] * v1[0] + v1[1] * v1[1]) <= sqrtf(v2[0] * v2[0] + v2[1] * v2[1]) ? v1 : v2;
                float inv = 1.0f / dt;
                memcpy(raw, tgt, sizeof raw);
                for (int k = 0; k < 4; k++) tgt[k] += v[k] * inv * 0.5f;
                led = 1;
            }
        }
    }
    if (!led) memcpy(raw, tgt, sizeof raw);
    if (!r->u.brain_goto.pathfind) {
        memcpy(r->u.brain_goto.dest, tgt, 16);
    } else {
        Request *pf = b->aux_req;
        pf->u.pathfind.from[0] = body->prev_pos.x; pf->u.pathfind.from[1] = body->prev_pos.y;
        pf->u.pathfind.from[2] = body->prev_pos.z; pf->u.pathfind.from[3] = 1.0f;
        memcpy(pf->u.pathfind.dest, tgt, 16);
        if (!pf->u.pathfind.have_path) {
            msg_defer_simple(0x26, r->master, NULL, 0);
            return;
        }
        memcpy(r->u.brain_goto.dest, pf->u.pathfind.waypoint, 16);
    }
    float *dest = r->u.brain_goto.dest;
    const Vec3 lp = body->prev_pos;
    float tx = raw[0] - lp.x, ty = raw[1] - lp.y;
    float to_target = sqrtf(ty * ty + tx * tx);                 /* where it is going, x / y */
    float dx = dest[0] - lp.x, dy = dest[1] - lp.y, dz = dest[2] - lp.z;
    float to_dest = sqrtf(dy * dy + dx * dx);
    float d3 = sqrtf(dz * dz + dx * dx + dy * dy);
    float dir[3] = { dx / d3 * 20.0f, dy / d3 * 20.0f, dz / d3 * 20.0f };
    float left = anim_hooks.time_left ? (float)anim_hooks.time_left(body) : 0.0f;
    float total = anim_hooks.total_time ? (float)anim_hooks.total_time(body) : 0.0f;
    int moving = 0, done = 0;
    float stop = r->u.brain_goto.stop_dist;
    if (faces(body, dest, body->rot.z)) {
        motion_unlock_heading(body->motion);
        if (anim_total_trans <= to_dest) {
            anim_input(body, (r->u.brain_goto.flags & 2) ? 0x1f : 0x19);
            memcpy(b->goto_pos, dest, 16);
            return;
        }
        if (stop <= to_target) {
            anim_input(body, (r->u.brain_goto.flags & 2) ? 0x1f : 0x19);
            moving = 1;
        } else {
            done = 1;
        }
        goto_set(b, body->pos.x + dir[0], body->pos.y + dir[1], body->pos.z + dir[2], 1.0f + 0.0f);
        if (!moving) goto finish;
    } else {
        if (!r->u.brain_goto.strafe) {
            motion_unlock_heading(body->motion);
            memcpy(b->goto_pos, dest, 16);
            return;
        }
        if (faces(body, dest, body->rot.z - 1.5708f)) {          /* to its left: side-step */
            if (to_target <= stop) done = 1;
            else {
                motion_unlock_heading(body->motion);
                anim_input(body, 0x24);
                anim_input(body, 0x16);
                goto_set(b, body->pos.x - dir[1], body->pos.y + dir[0], body->pos.z, 1.0f);
            }
        } else if (faces(body, dest, body->rot.z + 1.5708f)) {   /* to its right */
            if (to_target <= stop) done = 1;
            else {
                motion_unlock_heading(body->motion);
                anim_input(body, 0x24);
                anim_input(body, 0x15);
                goto_set(b, body->pos.x + dir[1], body->pos.y - dir[0], body->pos.z, 1.0f);
            }
        } else if (faces(body, dest, PI_F + body->rot.z)) {      /* behind: back up */
            if (to_target <= stop) done = 1;
            else {
                motion_unlock_heading(body->motion);
                anim_input(body, 0x1f);
                anim_input(body, 0x17);
                goto_set(b, body->pos.x - dir[0], body->pos.y - dir[1], body->pos.z, 1.0f);
            }
        } else {
            motion_unlock_heading(body->motion);
            memcpy(b->goto_pos, dest, 16);
            return;
        }
        if (anim_total_trans <= to_dest) goto finish;
        moving = 1;
    }
    /* close: slide the rest in step with the animation */
    if (r->u.brain_goto.snap && memcmp(dest, tgt, 16) == 0 && to_dest < (left / total) * anim_total_trans) {
        obj_set_position(body, lp.x, lp.y, lp.z);
        float n[3] = { dx, dy, dz };
        float l2 = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
        if (!(fabsf(l2 - 1.0f) < 1e-5f || l2 < 1e-10f)) {
            float inv = (float)(1.0 / (double)(float)sqrt((double)l2));
            for (int k = 0; k < 3; k++) n[k] = inv * n[k];
        }
        float t_left = anim_hooks.time_left ? (float)anim_hooks.time_left(body) : 0.0f;
        float step = (to_dest * dt) / (t_left * 0.001f);
        if (to_dest <= step || to_dest < 0.1f) {
            step = to_dest;
            anim_input(body, 9);
            motion_lock_heading(body->motion);
            if (REQ_DIECOND(r) == 4 && memcmp(dest, tgt, 16) == 0) done = 1;
        }
        obj_set_position(body, n[0] * step + body->pos.x, n[1] * step + body->pos.y, n[2] * step + body->pos.z);
    }
    (void)moving;
finish:
    if (done) goto_finish(r);
}

/* ---- PathFind -----------------------------------------------------------------------------
 * Replaces (PS2 / Xbox): PathFindService::HandleRequest 0x130b80 / 0xb6550 (+ the Xbox's
 * line-crossing helper 0xb61b0, inlined on the PS2). Each frame: the room the goal is in (the
 * goal object's room when it is registered in rooms (+0x114 bit 4), else the room the point
 * lies in); in the master's own room the room-grid search (PGPathFinding) gives the next
 * waypoint; in another room the nearest door on the route (nearest to the start point) is the
 * target - the point where the straight line crosses the door when it does, pushed 2 units
 * through it if that is clear, else the door's middle (at the room floor + 3). A follower whose
 * leader is the goal tries the leader itself when that finds no way. The master (and the goal,
 * around the search) are taken off the room's tiles while searching.
 * Quirks kept: the goal is put back on the tiles only when the room still lists it, which it no
 * longer does after being taken off (so it stays off until it moves); a master outside every
 * room walks straight to the point; the route list is followed from the master's room even
 * when the start point is elsewhere.
 */

static PathDoor *nearest_route_door(const PathRoom *room, int from_room, int to_room, const float from[4])
{
    if (from_room < 0 || to_room < 0 || from_room >= PM_MAX_ROOMS || to_room >= PM_MAX_ROOMS) return NULL;
    float p[4] = { from[0], from[1], from[2], 1.0f }, best = 65000.0f;
    PathDoor *bd = NULL;
    for (RouteEntry *e = pathmap.route[from_room][to_room]; e; e = e->next) {
        PathDoor *d = pathmap.door[room->link_door[e->link]];
        float q[4];
        colltri_closest(&d->tri[0], p, q);
        float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist < best) { best = dist; bd = d; }
    }
    return bd;
}

/* do the lines a -> b and the door p0 -> p1 cross (x / y, both boxes inclusive)? The crossing
 * point gets b's height (Xbox 0xb61b0) */
static int lines_cross(const float a[4], const float b[4], const PathDoor *d, float out[4])
{
    /* the original's roundings (near-vertical lines make the slopes large): the slopes and
     * the crossing in x87 precision (double here), the door's deltas, the first line's
     * intercept and the crossing point rounded to float where it stores them */
    double s1 = ((double)b[1] - a[1]) / ((double)b[0] - a[0]);
    float ddx = d->p1[0] - d->p0[0], ddy = d->p1[1] - d->p0[1];
    double s2 = (double)ddy / ddx;
    float c1 = (float)(a[1] - s1 * a[0]);
    float x = (float)((((double)d->p0[1] - s2 * d->p0[0]) - c1) / (s1 - s2));
    float y = (float)(x * s1 + c1);
    out[0] = x; out[1] = y; out[2] = b[2]; out[3] = 1.0f;
    float ax0 = a[0] <= b[0] ? a[0] : b[0], ax1 = a[0] <= b[0] ? b[0] : a[0];
    float ay0 = a[1] <= b[1] ? a[1] : b[1], ay1 = a[1] <= b[1] ? b[1] : a[1];
    float dx0 = d->p0[0] <= d->p1[0] ? d->p0[0] : d->p1[0], dx1 = d->p0[0] <= d->p1[0] ? d->p1[0] : d->p0[0];
    float dy0 = d->p0[1] <= d->p1[1] ? d->p0[1] : d->p1[1], dy1 = d->p0[1] <= d->p1[1] ? d->p1[1] : d->p0[1];
    return x >= ax0 && x >= dx0 && x <= ax1 && x <= dx1 && y >= ay0 && y >= dy0 && y <= ay1 && y <= dy1;
}

/* the door's middle at the room floor + 3 */
static void door_middle(const PathDoor *d, const PathRoom *room, float out[4])
{
    for (int k = 0; k < 4; k++) out[k] = d->p0[k] + (d->p1[k] - d->p0[k]) * 0.5f;
    out[2] = room->box_min[2] + 3.0f;
}

void pathfind_handle(Service *s, Request *r)                              /* 0x130b80 */
{
    (void)s;
    Obj *m = r->master, *goal = r->u.pathfind.goal;
    r->u.pathfind.have_path = 1;
    int mroom = m->room;
    PathRoom *room = pathmap_get_room(&pathmap, mroom);
    int follower = 0, droom;
    float *dest = r->u.pathfind.dest, *from = r->u.pathfind.from, *wp = r->u.pathfind.waypoint;
    if (!goal || !(goal->flags114 & OBJ_IS_GAME)) {
        droom = room && room_point_in(room, dest) ? mroom : pathmap_which_room(&pathmap, dest);
    } else {
        droom = goal->room;
        if (droom < 0) {
            float gp[4] = { goal->pos.x, goal->pos.y, goal->pos.z, 1.0f };
            droom = pathmap_which_room(&pathmap, gp);
        }
        if ((goal->flags114 & OBJ_IS_ACTOR) && (m->flags114 & OBJ_IS_ACTOR) && m->brain && m->brain->leader == goal) {
            if (room && room_point_in(room, dest)) droom = mroom;
            follower = 1;
        }
    }
    if (!room) {
        memcpy(wp, dest, 16);
        return;
    }
    room_unoccupy(room, m);
    float tgt[4];
    if (mroom == droom) {
        memcpy(tgt, dest, 16);
        if (goal) room_unoccupy(room, goal);
        int gap = goal && goal->type == 1 && player_state.true_world_col ? 2 : 0;
        r->u.pathfind.have_path = (uint8_t)room_find_path(room, from, tgt, wp, gap);
        if (goal && room_occupied_by(room, goal)) room_occupy(room, goal);
    } else {
        PathDoor *d = nearest_route_door(room, mroom, droom, from);
        if (!d) {
            r->u.pathfind.have_path = 0;
        } else {
            float x[4], mid[4];
            int crosses = lines_cross(from, dest, d, x);
            door_middle(d, room, mid);
            memcpy(tgt, mid, 16);
            if (crosses) {
                float v[2] = { x[0] - mid[0], x[1] - mid[1] };
                float l2 = v[0] * v[0] + v[1] * v[1];
                if (!(fabsf(l2 - 1.0f) < 1e-5f || l2 < 1e-10f)) {
                    float inv = (float)(1.0 / (double)(float)sqrt((double)l2));
                    v[0] = inv * v[0]; v[1] = inv * v[1];
                }
                float beyond[4] = { x[0] + (v[0] + v[0]), x[1] + (v[1] + v[1]), mid[2], 1.0f };
                if (room_clear_path(room, mid, beyond)) { tgt[0] = x[0]; tgt[1] = x[1]; tgt[2] = mid[2]; tgt[3] = 1.0f; }
            }
            r->u.pathfind.have_path = (uint8_t)room_find_path(room, from, tgt, wp, 0);
        }
    }
    if (follower && !r->u.pathfind.have_path) {   /* try the leader itself */
        int groom = goal->room;
        float gp[4] = { goal->pos.x, goal->pos.y, goal->pos.z, 1.0f };
        if (groom < 0) groom = pathmap_which_room(&pathmap, gp);
        if (mroom == groom) {
            room_unoccupy(room, goal);
            r->u.pathfind.have_path = (uint8_t)room_find_path(room, from, gp, wp, 0);
            if (room_occupied_by(room, goal)) room_occupy(room, goal);
        } else if (groom != droom) {
            PathDoor *d = nearest_route_door(room, mroom, groom, from);
            if (d) {
                float x[4], mid[4];
                int crosses = lines_cross(from, gp, d, x);
                door_middle(d, room, mid);
                memcpy(tgt, mid, 16);
                if (crosses && room_clear_path(room, mid, x)) memcpy(tgt, x, 16);
                r->u.pathfind.have_path = (uint8_t)room_find_path(room, from, tgt, wp, 0);
            }
        }
    }
    room_occupy(room, m);
}

/* ---- registration (ServiceManager::allocateServices) ----------------------------------------- */

static void ai_nothing(Service *s, Request *r) { (void)s; (void)r; }

void ai_services_register(void)
{
    static const struct { int slot; void (*h)(Service *, Request *); const char *name; } S[] = {
        { SVC_RANGE, range_handle, "RangeService" }, { SVC_DIR, dir_handle, "DirService" },
        { SVC_DEATH, death_handle, "DeathService" },
        { SVC_PATHFIND, pathfind_handle, "PathFindService" },
        { SVC_BRAIN_GOTO, brain_goto_handle, "BrainGotoService" },
        { SVC_FACE_LAST_DETECTED, face_last_detected_handle, "FaceLastDetectedService" },
        { SVC_BRAIN_ANIM, brain_anim_handle, "BrainAnimService" },
        { SVC_MAINTAIN_ANIM, maintain_anim_handle, "BrainMaintainAnimStateService" },
        { SVC_DETECT_TARGET, ai_nothing, "DetectTargetService" },
    };
    for (unsigned i = 0; i < sizeof S / sizeof *S; i++) {
        brain_ai_services[S[i].slot] = (Service){ .handle = S[i].h, .name = S[i].name };
        services.services[S[i].slot] = &brain_ai_services[S[i].slot];
    }
}
