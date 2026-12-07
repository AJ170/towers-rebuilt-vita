/* Services - see service.h.
 *
 * Quirks kept: requests are taken round robin and the cursor is stored un-wrapped; when the
 * pool is full the original returns NULL and callers write through it (here: logged, the
 * request is dropped); CountdownService's byte +0x1c reads "once" but the original fires
 * EVERY period when it is 0 and only the first time when it is set (then reloads silently);
 * new countdowns start paused.
 */
#include "player/second.h"
#include "service.h"

#include <math.h>
#include <string.h>

#include "platform.h"
#include "machine.h"   /* sf_randf */
#include "brain.h"     /* BrainFollowService */
#include "inputs.h"

ServiceManager services;
float clock_mission_delta_sec;

static int master_active(const Obj *o)
{
    /* CEngineObj +0x101 bits 4, 5 and 6 (the same gate as script messages) */
    return o && (o->flags101 & 0x10) && (o->flags101 & 0x40) && (o->flags101 & 0x20);
}

static void clear_head(Request *r)
{
    /* the original clears the first 0x14 bytes */
    r->b0 = r->b1 = 0;
    r->next = NULL;
    r->master = NULL;
    r->lifetime = 0.0f;
    r->param = 0;
}

static Request *get_free_request(void)
{
    for (int i = 0; i < REQUEST_POOL; i++) {
        int k = (services.next_free + i) % REQUEST_POOL;
        if (!REQ_ALLOC(&services.pool[k])) {
            services.next_free = k + 1;
            return &services.pool[k];
        }
    }
    return NULL;
}

Request *service_new_request(Service *s)
{
    Request *r = get_free_request();
    if (!r) {
        plat_log(PLAT_LOG_WARN, "service request pool full (%s)", s->name);
        return NULL;
    }
    r->next = s->head;
    s->head = r;
    s->count++;
    return r;
}

int request_is_dead(Request *r, float dt)
{
    if (!REQ_ALLOC(r)) r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
    if (REQ_DEAD(r)) return 1;
    int cond = REQ_DIECOND(r);
    if (cond == 3) {
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        return 1;
    }
    if ((cond == 0 || cond == 4) && r->master && (r->master->flags114 & OBJ_IS_GAME) &&
        !obj_is_alive(r->master))
        return 1;   /* not marked dead, like the original */
    if (cond != 1) return 0;
    r->lifetime -= dt;
    if (r->lifetime >= 0.0f) return 0;
    r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
    return 1;
}

/* (the port's second hero, player/second.h: his requests - his swings, his moves - with the player's statics his own) */
static void handle_one(Service *s, Request *r)
{
    int his = second_hero && r->master == second_hero;
    if (his) second_enter();
    s->handle(s, r);
    if (his) second_leave();
}

static void handle_requests(Service *s)
{
    /* dead requests at the head */
    for (;;) {
        Request *r = s->head;
        if (!r) return;
        if (!REQ_DEAD(r)) break;
        s->head = r->next;
        clear_head(r);
        s->count--;
    }
    Request *prev = s->head;
    s->cursor = prev;
    if (master_active(prev->master)) handle_one(s, prev);
    for (s->cursor = prev->next; s->cursor;) {
        Request *r = s->cursor;
        if (REQ_DEAD(r)) {
            prev->next = r->next;
            clear_head(r);
            s->cursor = prev->next;
            s->count--;
        } else {
            if (master_active(r->master)) handle_one(s, r);
            prev = s->cursor;
            s->cursor = prev->next;
        }
    }
}

void services_handle(float dt)
{
    services.dt = dt;
    for (int i = 1; i < SERVICE_SLOTS; i++)
        if (services.services[i]) handle_requests(services.services[i]);
}

void services_reset(void)
{
    for (int i = 1; i < SERVICE_SLOTS; i++) {
        Service *s = services.services[i];
        if (!s) continue;
        for (Request *r = s->head, *n; r; r = n) {
            n = r->next;
            clear_head(r);
        }
        s->head = NULL;
        s->count = 0;
    }
}

void services_kill_owned_by(Obj *o, int even_timers)
{
    for (int i = 1; i < SERVICE_SLOTS; i++) {
        Service *s = services.services[i];
        if (!s) continue;
        for (Request *r = s->head; r; r = r->next)
            if (r->master == o && (even_timers || REQ_DIECOND(r) != 1)) {
                r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
                s->count--;
            }
    }
}

/* ---- TimerService ---------------------------------------------------------------------- */

static Service timer_service, countdown_service;

static void timer_handle(Service *s, Request *r)
{
    (void)s;
    float dt = r->u.timer.timer_type ? services.dt : clock_mission_delta_sec;
    if (request_is_dead(r, dt)) msg_trigger(r->master, r->param);
}

Request *timer_create(Obj *master, int trigger, float seconds, int timer_type)
{
    Request *r = service_new_request(&timer_service);
    if (!r) return NULL;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | 2);          /* die condition 1: timed */
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_TIMER);
    r->lifetime = seconds;
    r->param = trigger;
    r->master = master;
    r->u.timer.timer_type = timer_type;
    return r;
}

/* ---- CountdownService ------------------------------------------------------------------ */

static void countdown_handle(Service *s, Request *r)
{
    (void)s;
    if (r->u.countdown.paused) return;
    r->u.countdown.remaining -= clock_mission_delta_sec;
    if (r->u.countdown.remaining > 0.0f) return;
    if (!r->u.countdown.once || !r->u.countdown.fired)
        msg_trigger(r->u.countdown.target, r->param);
    r->u.countdown.remaining = r->u.countdown.period;
    r->u.countdown.fired = 1;
}

Request *countdown_create(Obj *master, Obj *target, float seconds, int once)
{
    Request *r = service_new_request(&countdown_service);
    if (!r) return NULL;
    r->b0 &= 0xBF;
    r->b1 &= 0xF1;                                   /* die condition 0: with the master */
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_COUNTDOWN);
    r->param = 1;
    r->master = master;
    r->u.countdown.remaining = seconds;
    r->u.countdown.period = seconds;
    r->u.countdown.once = (uint8_t)(once != 0);
    r->u.countdown.fired = 0;
    r->u.countdown.paused = 1;
    r->u.countdown.target = target;
    return r;
}

void countdown_pause(Obj *master, int paused)
{
    for (Request *r = countdown_service.head; r; r = r->next)
        if (r->master == master) {
            r->u.countdown.paused = (uint8_t)(paused != 0);
            return;
        }
}

/* ---- MoveToInTimeService ---------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x148d20 / 0xbfc90, CreateRequest (point) 0x149260,
 * CreateRequest (object) 0x1493c0. Quirks kept: the finish test counts the frame's dt twice
 * (elapsed already includes it); RequestIsDead's result is ignored; each frame adds
 * (target - start) * fraction to the CURRENT position (not an interpolation from the start);
 * easing values other than 0 / 1 do not move. Easing 1 uses sinf (the PS2 inlines its
 * SfSinf polynomial, the Xbox calls a helper) - see docs/port-architecture.md.
 */

static Service move_to_service;

static Request *move_to_new(Obj *master, float seconds, int easing, int die_cond, int trigger)
{
    Request *r = service_new_request(&move_to_service);
    if (!r) return NULL;
    r->u.move_to.start[0] = master->pos.x;
    r->u.move_to.start[1] = master->pos.y;
    r->u.move_to.start[2] = master->pos.z;
    r->u.move_to.start[3] = 1.0f;
    r->u.move_to.duration = seconds;
    r->u.move_to.elapsed = 0.0f;
    r->u.move_to.easing = (int16_t)easing;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_MOVE_TO);
    r->master = master;
    r->lifetime = seconds;
    r->param = trigger;
    return r;
}

Request *move_to_point_create(float x, float y, float z, Obj *master, float seconds,
                              int easing, int die_cond, int trigger)
{
    Request *r = move_to_new(master, seconds, easing, die_cond, trigger);
    if (!r) return NULL;
    r->u.move_to.fixed = 1;
    r->u.move_to.target[0] = x;
    r->u.move_to.target[1] = y;
    r->u.move_to.target[2] = z;
    r->u.move_to.target[3] = 1.0f;
    return r;
}

Request *move_to_obj_create(Obj *target, Obj *master, float seconds, int easing, int die_cond,
                            int trigger)
{
    Request *r = move_to_new(master, seconds, easing, die_cond, trigger);
    if (!r) return NULL;
    r->u.move_to.fixed = 0;
    r->u.move_to.target_obj = target;
    return r;
}

void move_to_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    request_is_dead(r, dt);
    if (r->b1 & 1) {                         /* stopped */
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        r->b1 &= 0xFE;
        return;
    }
    float f = 0.0f;
    struct { float d[4]; } dd;
    r->u.move_to.elapsed += dt;
    if (!r->u.move_to.fixed) {
        Obj *t = r->u.move_to.target_obj;
        r->u.move_to.target[0] = t->pos.x;
        r->u.move_to.target[1] = t->pos.y;
        r->u.move_to.target[2] = t->pos.z;
        r->u.move_to.target[3] = 1.0f;
    }
    for (int i = 0; i < 4; i++) dd.d[i] = r->u.move_to.target[i] - r->u.move_to.start[i];
    float dur = r->u.move_to.duration;
    float dist = sqrtf(dd.d[2] * dd.d[2] + dd.d[0] * dd.d[0] + dd.d[1] * dd.d[1]);
    if (dur < r->u.move_to.elapsed + dt || fabsf(dist) < 0.75f) {
        Obj *m = r->master;
        if (dur == 0.0f && (m->type & 7)) {
            m->prev_pos = (Vec3){ r->u.move_to.target[0], r->u.move_to.target[1], r->u.move_to.target[2] };
            m->prev_pos2 = m->prev_pos;
            motion_sync_from_obj(m);   /* (the manager's words in the original: service.h) */
        }
        obj_set_position(m, r->u.move_to.target[0], r->u.move_to.target[1], r->u.move_to.target[2]);
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        if (r->param) msg_trigger(m, r->param);
    } else {
        if (r->u.move_to.easing == 0) {
            f = dt / dur;
        } else if (r->u.move_to.easing == 1) {
            float a = r->u.move_to.elapsed * 3.1415927f / dur;
            f = dt * sinf(a) * 1.5707964f / dur;
        }
        Obj *m = r->master;
        obj_set_position(m, m->pos.x + dd.d[0] * f, m->pos.y + dd.d[1] * f, m->pos.z + dd.d[2] * f);
    }
    float inv = 1.0f / dt;
    for (int i = 0; i < 4; i++) r->u.move_to.vel[i] = dd.d[i] * 1000.0f * f * inv;
}

/* ---- RotateToInTimeService -------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x147dc0 / 0xc03e0, CreateRequest 0x148450. Like
 * MoveToInTime (finish test counts dt twice, the step is added to the CURRENT rotation,
 * easings other than 0 / 1 do not turn), plus: each angle difference is wrapped once into
 * [-pi, pi] and any wrap sets the w difference to 1 (so the w "velocity" becomes non-zero);
 * finished when the sum of |differences| < 0.0314; when RequestIsDead says dead the trigger
 * is still sent.
 */

static Service rotate_to_service, follow_service;

#define PI_F  3.1415927f
#define PI2_F 6.2831855f

Request *rotate_to_create(const float target[4], Obj *master, float seconds, int easing,
                          int die_cond, int trigger)
{
    Request *r = service_new_request(&rotate_to_service);
    if (!r) return NULL;
    r->u.rotate_to.start[0] = master->rot.x;
    r->u.rotate_to.start[1] = master->rot.y;
    r->u.rotate_to.start[2] = master->rot.z;
    r->u.rotate_to.start[3] = 1.0f;   /* CEngineObj +0xdc: the rotation's w, always 1 */
    for (int i = 0; i < 4; i++) r->u.rotate_to.target[i] = target[i];
    r->u.rotate_to.duration = seconds;
    r->u.rotate_to.elapsed = 0.0f;
    r->u.rotate_to.easing = (int16_t)easing;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_ROTATE_TO);
    r->master = master;
    r->lifetime = seconds;
    r->param = trigger;
    return r;
}

void rotate_to_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt)) {
        if (r->param) msg_trigger(r->master, r->param);
        return;
    }
    if (r->b1 & 1) {                         /* stopped */
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        r->b1 &= 0xFE;
        return;
    }
    float f = 0.0f, d[4];
    r->u.rotate_to.elapsed += dt;
    for (int i = 0; i < 4; i++) d[i] = r->u.rotate_to.target[i] - r->u.rotate_to.start[i];
    for (int i = 0; i < 3; i++) {
        if (PI_F < d[i]) { d[i] -= PI2_F; d[3] = 1.0f; }
        if (d[i] < -PI_F) { d[i] += PI2_F; d[3] = 1.0f; }
    }
    float dur = r->u.rotate_to.duration;
    if (r->u.rotate_to.easing == 0) {
        f = dt / dur;
    } else if (r->u.rotate_to.easing == 1) {
        float a = r->u.rotate_to.elapsed * PI_F / dur;
        f = dt * sinf(a) * 1.5707964f / dur;
    }
    Obj *m = r->master;
    if (dur < r->u.rotate_to.elapsed + dt || fabsf(d[0]) + 0.0f + fabsf(d[1]) + fabsf(d[2]) < 0.0314f) {
        obj_set_rotation(m, r->u.rotate_to.target[0], r->u.rotate_to.target[1], r->u.rotate_to.target[2]);
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        if (r->param) msg_trigger(m, r->param);
    } else {
        obj_set_rotation(m, m->rot.x + d[0] * f, m->rot.y + d[1] * f, m->rot.z + d[2] * f);
    }
    float inv = 1.0f / dt;
    for (int i = 0; i < 4; i++) r->u.rotate_to.vel[i] = d[i] * 1000.0f * f * inv;
}

/* ---- FollowService ---------------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x148920 / 0xbff60, CreateRequest 0x148bb0. Speed
 * ramps up by accel*dt while the remaining distance exceeds the braking distance (v^2 / 2a)
 * plus v*0.1, ramps down inside the braking distance, and is cut so as not to overshoot.
 * Within range + 0.1 the speed is zeroed; only die condition 4 then ends the request,
 * triggering both the master and the target. The stop bit is not looked at.
 * Deviation: CreateRequest never sets the target-point pointer (+0x30), so the original
 * reads whatever the pool slot held before; the port sets it to NULL (no target object and
 * no point = nothing happens).
 */

Request *follow_create(Obj *target, float accel, float max_speed, float range, Obj *master,
                       float lifetime, int die_cond, int trigger)
{
    Request *r = service_new_request(&follow_service);
    if (!r) return NULL;
    r->u.follow.point = NULL;
    r->u.follow.target_obj = target;
    r->u.follow.speed = 0.0f;
    r->u.follow.accel = accel;
    r->u.follow.max_speed = max_speed;
    r->u.follow.range = range;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_FOLLOW);
    r->master = master;
    r->lifetime = lifetime;
    r->u.follow.trigger = trigger;
    return r;
}

void follow_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt)) return;
    const float *pt = r->u.follow.point;
    Obj *t = r->u.follow.target_obj;
    if (!pt && !t) return;
    float tx, ty, tz;
    if (!t) { tx = pt[0]; ty = pt[1]; tz = pt[2]; }
    else { tx = t->pos.x; ty = t->pos.y; tz = t->pos.z; }
    Obj *m = r->master;
    float dx = tx - m->pos.x, dy = ty - m->pos.y, dz = tz - m->pos.z;
    float dist = sqrtf(dz * dz + dx * dx + dy * dy);
    if (dist <= r->u.follow.range + 0.1f) {
        r->u.follow.speed = 0.0f;
        if (REQ_DIECOND(r) == 4) {
            msg_trigger(m, r->u.follow.trigger);
            if (t) msg_trigger(t, r->u.follow.trigger);
            r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        }
        return;
    }
    float v = r->u.follow.speed, a = r->u.follow.accel, rem = dist - r->u.follow.range;
    float brake = v * 0.5f * v / a;
    if (rem < brake) {
        v -= a * dt;
        r->u.follow.speed = v;
        if (v < 0.0f) r->u.follow.speed = 0.0f;
    } else if (v * 0.1f + brake < rem) {
        v += a * dt;
        r->u.follow.speed = v;
        if (r->u.follow.max_speed < v) r->u.follow.speed = r->u.follow.max_speed;
    }
    if (dist - r->u.follow.range <= r->u.follow.speed * dt)
        r->u.follow.speed = (dist - r->u.follow.range) / dt;
    float sp = r->u.follow.speed, inv = 1.0f / dist;
    obj_set_position(m, m->pos.x + (tx - m->pos.x) * inv * sp * dt,
                     m->pos.y + (ty - m->pos.y) * inv * sp * dt,
                     m->pos.z + (tz - m->pos.z) * inv * sp * dt);
}

/* ---- ComponentMotionService + MotionManager --------------------------------------------
 * Replaces (PS2 / Xbox): ComponentMotionService::HandleRequest 0x149530 / 0xbfa60,
 * MotionManager::Move 0x1429b0, Bump 0x142480, StopMovement 0x142bf0, StopAll 0x142b30,
 * Update 0x142c60, SetMaster 0x142d20. Quirks kept: a request that RequestIsDead declares
 * dead still moves that frame when it has no trigger (with a trigger it only triggers);
 * "stop" zeroes velocity and acceleration (w = 1) but does not end the request; Move does
 * not end the previous movement request (Bump does); SetMaster's checks of the old requests
 * run after the requests were cleared, so they never fire.
 */

static Service comp_motion_service;

void comp_motion_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt) && r->param) {
        msg_trigger(r->master, r->param);
        return;
    }
    float *v = r->u.comp_motion.vel, *a = r->u.comp_motion.accel;
    if (r->b1 & 1) {                         /* stopped */
        v[0] = v[1] = v[2] = 0.0f; v[3] = 1.0f;
        a[0] = a[1] = a[2] = 0.0f; a[3] = 1.0f;
        r->b1 &= 0xFE;
        return;
    }
    Obj *m = r->master;
    obj_set_position(m, m->pos.x + v[0] * dt, m->pos.y + v[1] * dt, m->pos.z + v[2] * dt);
    for (int i = 0; i < 4; i++) v[i] += a[i] * dt;
    float mx = r->u.comp_motion.max_speed;
    float sp = sqrtf(v[2] * v[2] + v[0] * v[0] + v[1] * v[1]);
    if (mx < sp) {
        v[0] = mx * v[0] / sp;
        v[1] = mx * v[1] / sp;
        v[2] = mx * v[2] / sp;
        v[3] = 1.0f;
    }
}

static Request *comp_motion_new(MotionManager *mm, const float vel[4], const float accel[4],
                                float seconds, int trigger)
{
    Request *r = service_new_request(&comp_motion_service);
    if (!r) return NULL;
    for (int i = 0; i < 4; i++) {
        r->u.comp_motion.vel[i] = vel[i];
        r->u.comp_motion.accel[i] = accel[i];
    }
    r->u.comp_motion.max_speed = 2000.0f;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | 2);      /* die condition 1: timed */
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_COMP_MOTION);
    r->master = mm->master;
    r->lifetime = seconds;
    r->param = trigger;
    mm->move = r;
    return r;
}

Request *motion_move(MotionManager *mm, const float vel[4], const float accel[4], float seconds,
                     int trigger)
{
    return comp_motion_new(mm, vel, accel, seconds, trigger);
}

Request *motion_bump(MotionManager *mm, const float vel[4], float seconds)
{
    if (mm->move) {
        if (mm->move->master == mm->master) mm->move->b0 = (uint8_t)((mm->move->b0 & 0xBF) | 0x40);
        mm->move = NULL;
    }
    static const float no_accel[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    return comp_motion_new(mm, vel, no_accel, seconds, 0);
}

static void stop_request(MotionManager *mm, Request **slot)
{
    Request *r = *slot;
    if (!r) return;
    if (mm->master == r->master) {
        if (!REQ_DEAD(r) && REQ_ALLOC(r)) r->b1 |= 1;
    } else {
        *slot = NULL;
    }
}

void motion_stop_movement(MotionManager *mm) { stop_request(mm, &mm->move); }

void motion_stop_all(MotionManager *mm)
{
    stop_request(mm, &mm->move);
    stop_request(mm, &mm->heading);
}

static void forget_foreign(MotionManager *mm, Request **slot)
{
    /* a request slot reused by another object's request is dropped */
    if (*slot && (*slot)->master && (*slot)->master != mm->master) *slot = NULL;
}

void motion_update(MotionManager *mm)
{
    Obj *m = mm->master;
    for (int i = 0; i < 4; i++) mm->prev_pos[i] = mm->pos[i];
    mm->pos[0] = m->pos.x; mm->pos[1] = m->pos.y; mm->pos[2] = m->pos.z; mm->pos[3] = 1.0f;
    mm->rot[0] = m->rot.x; mm->rot[1] = m->rot.y; mm->rot[2] = m->rot.z; mm->rot[3] = 1.0f;
    motion_sync_to_obj(mm);
    forget_foreign(mm, &mm->move);
    forget_foreign(mm, &mm->heading);
}

/* MotionManager::LockHeading / UnlockHeading (PS2 0x142750-0x1428c0, also
 * EventManager::EventLockHeading / EventUnlockHeading 0x140bc0 / 0x140bd0 through the
 * actor's +0x154 = its MotionManager's heading request): they only touch a FaceZ request. */
static Request *facez_heading(MotionManager *mm)
{
    Request *r = mm ? mm->heading : NULL;
    return r && REQ_TYPE(r) == SVC_FACEZ ? r : NULL;
}

static void lock_fields(Request *r)
{
    r->u.facez.locked = 1;
    r->u.facez.lock_mode = 0;
    r->u.facez.stab_target = NULL;
    r->u.facez.lock_target = NULL;
}

void motion_lock_heading(MotionManager *mm)
{
    Request *r = facez_heading(mm);
    if (r) lock_fields(r);
}

void motion_lock_heading_to(MotionManager *mm, float heading)
{
    Request *r = facez_heading(mm);
    if (!r) return;
    lock_fields(r);
    r->u.facez.heading = heading;
}

void motion_unlock_heading(MotionManager *mm)
{
    Request *r = facez_heading(mm);
    if (!r) return;
    r->u.facez.locked = 0;
    r->u.facez.lock_mode = 0;
    r->u.facez.lock_target = NULL;
    if (r->master == world.player) r->u.facez.stab_target = NULL;   /* others keep +0x4c */
}

void motion_set_master(MotionManager *mm, Obj *master)
{
    mm->move = mm->heading = NULL;
    mm->master = master;
    motion_update(mm);
}

/* ---- ComponentRotationService ----------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x1485e0 / 0xc0230, CreateRequest 0x148790 (filed by
 * the EventRotate binding). Unlike ComponentMotion the angular velocity is integrated and
 * capped BEFORE it is applied, and a request RequestIsDead declares dead does nothing (it
 * only triggers when it has a trigger number).
 */

static Service comp_rotation_service;

void comp_rotation_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt)) {
        if (r->param) msg_trigger(r->master, r->param);
        return;
    }
    float *v = r->u.comp_motion.vel, *a = r->u.comp_motion.accel;
    if (r->b1 & 1) {                         /* stopped */
        v[0] = v[1] = v[2] = 0.0f; v[3] = 1.0f;
        a[0] = a[1] = a[2] = 0.0f; a[3] = 1.0f;
        r->b1 &= 0xFE;
        return;
    }
    for (int i = 0; i < 4; i++) v[i] += a[i] * dt;
    float mx = r->u.comp_motion.max_speed;
    float sp = sqrtf(v[2] * v[2] + v[0] * v[0] + v[1] * v[1]);
    if (mx < sp) {
        v[0] = mx * v[0] / sp;
        v[1] = mx * v[1] / sp;
        v[2] = mx * v[2] / sp;
        v[3] = 1.0f;
    }
    Obj *m = r->master;
    obj_set_rotation(m, m->rot.x + v[0] * dt, m->rot.y + v[1] * dt, m->rot.z + v[2] * dt);
}

Request *comp_rotation_create(const float vel[4], const float accel[4], float max_speed,
                              Obj *master, float lifetime, int die_cond, int trigger)
{
    Request *r = service_new_request(&comp_rotation_service);
    if (!r) return NULL;
    for (int i = 0; i < 4; i++) {
        r->u.comp_motion.vel[i] = vel[i];
        r->u.comp_motion.accel[i] = accel[i];
    }
    r->u.comp_motion.max_speed = max_speed;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_COMP_ROTATION);
    r->master = master;
    r->lifetime = lifetime;
    r->param = trigger;
    return r;
}

/* ---- ShakeService ----------------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x146100 / 0xc0f00, CreateRequest 0x146360,
 * MotionManager::Shake 0x141f60. The master's offset matrix (PS2 +0x10) becomes a pure
 * translation by amp * (dt - elapsed / seconds) - note the frame's dt in there - and the
 * amplitude's sign flips every frame; at the end (or when RequestIsDead says dead) the
 * saved matrix comes back. Quirk kept: "stop" ends the request WITHOUT restoring the matrix.
 * Each axis' starting sign is drawn from SfRandf (> 0.5: +), x, y, z in that order.
 */

static Service shake_service;

static void translation(float m[4][4], float x, float y, float z)
{
    memset(m, 0, 16 * sizeof(float));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
    m[3][0] = x; m[3][1] = y; m[3][2] = z;
}

Request *shake_create(float amplitude, Obj *master, float seconds, int die_cond, int trigger)
{
    Request *r = service_new_request(&shake_service);
    if (!r) return NULL;
    float sx = 0.5f < sf_randf() ? 1.0f : -1.0f;
    float sy = 0.5f < sf_randf() ? 1.0f : -1.0f;
    float sz = 0.5f < sf_randf() ? 1.0f : -1.0f;
    memcpy(r->u.shake.saved, master->offset_matrix, sizeof r->u.shake.saved);
    r->u.shake.elapsed = 0.0f;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_SHAKE);
    r->master = master;
    r->u.shake.amp[0] = amplitude * sx;
    r->u.shake.amp[1] = amplitude * sy;
    r->u.shake.amp[2] = amplitude * sz;
    r->u.shake.amp[3] = 1.0f;
    r->lifetime = seconds;
    r->param = trigger;
    return r;
}

void shake_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    Obj *m = r->master;
    if (request_is_dead(r, dt)) {
        memcpy(m->offset_matrix, r->u.shake.saved, sizeof m->offset_matrix);
        if (r->param) msg_trigger(m, r->param);
        return;
    }
    if (r->b1 & 1) {                         /* stopped: the offset stays as it is */
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        r->b1 &= 0xFE;
        return;
    }
    float e = r->u.shake.elapsed + dt;
    r->u.shake.elapsed = e;
    if (r->lifetime < e + dt) {
        memcpy(m->offset_matrix, r->u.shake.saved, sizeof m->offset_matrix);
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        if (r->param) msg_trigger(m, r->param);
        return;
    }
    float f = e / r->lifetime, *a = r->u.shake.amp;
    translation(m->offset_matrix, dt * a[0] - f * a[0], dt * a[1] - f * a[1], dt * a[2] - f * a[2]);
    for (int i = 0; i < 4; i++) a[i] *= -1.0f;
}

Request *motion_shake(MotionManager *mm, float amplitude, float seconds, int trigger)
{
    if (mm->move) {
        if (mm->move->master == mm->master) mm->move->b0 = (uint8_t)((mm->move->b0 & 0xBF) | 0x40);
        mm->move = NULL;
    }
    return mm->move = shake_create(amplitude, mm->master, seconds, 4, trigger);
}

/* ---- WobbleService ---------------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x146700 / 0xc0b90, MotionManager::Wobble 0x141fe0.
 * The offset matrix becomes R * A * R^T: R = the master's rotation (its matrix without the
 * position), A = a turn about the axis normalize(dir.y, -dir.x, 0) by
 * (degrees - degrees * f) * pi/180 * sin(6 pi f), f = elapsed / seconds - three swings that
 * fade out. End / dead: the saved matrix comes back; "stop" ends without restoring.
 * A vertical dir gives a zero axis (NaN in the original as well).
 */

static Service wobble_service;

static void mat_mul(float out[4][4], const float a[4][4], const float b[4][4])
{
    float t[4][4];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
    memcpy(out, t, sizeof t);
}

/* turn by `ang` about the unit axis (x, y, z), in the original's term order */
static void axis_turn(float A[4][4], float x, float y, float z, float ang)
{
    float sn = sinf(ang), c = cosf(ang), t = 1.0f - c, tx = t * x;
    memset(A, 0, 16 * sizeof(float));
    A[0][0] = c + x * tx;     A[0][1] = y * tx + z * sn;     A[0][2] = z * tx - y * sn;
    A[1][0] = y * tx - z * sn; A[1][1] = c + y * t * y;     A[1][2] = z * t * y + x * sn;
    A[2][0] = z * tx + y * sn; A[2][1] = z * t * y - x * sn; A[2][2] = c + z * t * z;
    A[3][3] = 1.0f;
}

/* the master's rotation (its matrix without the position) and its transpose */
static void rotation_and_inverse(const Obj *m, float R[4][4], float Rt[4][4])
{
    memcpy(R, m->matrix, 16 * sizeof(float));
    R[3][0] = R[3][1] = R[3][2] = 0.0f;
    memset(Rt, 0, 16 * sizeof(float));
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) Rt[i][j] = R[j][i];
    Rt[3][3] = 1.0f;
}

void wobble_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    Obj *m = r->master;
    if (request_is_dead(r, dt)) {
        memcpy(m->offset_matrix, r->u.wobble.saved, sizeof m->offset_matrix);
        if (r->param) msg_trigger(m, r->param);
        return;
    }
    if (r->b1 & 1) {
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        r->b1 &= 0xFE;
        return;
    }
    float e = r->u.wobble.elapsed + dt;
    r->u.wobble.elapsed = e;
    if (r->lifetime < e + dt) {
        memcpy(m->offset_matrix, r->u.wobble.saved, sizeof m->offset_matrix);
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        if (r->param) msg_trigger(m, r->param);
        return;
    }
    float f = e / r->lifetime;
    const float *d = r->u.wobble.dir;
    float ax = d[1], ay = -d[0], az = 0.0f;
    float inv = 1.0f / sqrtf(az * az + ax * ax + ay * ay);
    float x = ax * inv, y = ay * inv, z = az * inv;
    /* R: the rotation part of the master's matrix; Rt: its transpose */
    float R[4][4], Rt[4][4], A[4][4];
    rotation_and_inverse(m, R, Rt);
    float deg = r->u.wobble.degrees;
    float ang = (deg - deg * f) * 0.017453292f * sinf(f * 18.849556f);
    axis_turn(A, x, y, z, ang);
    float out[4][4];
    mat_mul(out, R, A);
    mat_mul(m->offset_matrix, out, Rt);
}

Request *motion_wobble(MotionManager *mm, const float dir[4], float degrees, float seconds,
                       int trigger)
{
    if (mm->move) {
        if (mm->move->master == mm->master) mm->move->b0 = (uint8_t)((mm->move->b0 & 0xBF) | 0x40);
        mm->move = NULL;
    }
    Request *r = service_new_request(&wobble_service);
    if (!r) return NULL;
    Obj *m = mm->master;
    memcpy(r->u.wobble.saved, m->offset_matrix, sizeof r->u.wobble.saved);
    r->u.wobble.elapsed = 0.0f;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | 8);      /* die condition 4 */
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_WOBBLE);
    r->master = m;
    for (int i = 0; i < 4; i++) r->u.wobble.dir[i] = dir[i];
    r->u.wobble.degrees = degrees;
    r->lifetime = seconds;
    r->param = trigger;
    return mm->move = r;
}

/* ---- JostleService ---------------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x1470f0 / 0xc07c0, MotionManager::Jostle 0x142170.
 * Lasts 0.25 s (fixed by Jostle). With f = elapsed / 0.25 the offset matrix becomes
 * R * T(-dir*h) * A * T(dir*h) * T(dir * amount * sin(pi f) / pi) * R^T: R the master's
 * rotation, h its pivot height when flags114 bit 2 is set (else 0), A a tilt about
 * normalize(dir.y, -dir.x, 0) by sin(2 pi f) * 3 degrees / pi (the original divides by pi).
 * End / dead: the saved matrix comes back; "stop" ends without restoring.
 */

static Service jostle_service;

static void translate_by(float M[4][4], float x, float y, float z)
{
    float T[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { x, y, z, 1 } };
    mat_mul(M, M, T);
}

void jostle_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    Obj *m = r->master;
    if (request_is_dead(r, dt)) {
        memcpy(m->offset_matrix, r->u.jostle.saved, sizeof m->offset_matrix);
        if (r->param) msg_trigger(m, r->param);
        return;
    }
    if (r->b1 & 1) {
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        r->b1 &= 0xFE;
        return;
    }
    float e = r->u.jostle.elapsed + dt;
    r->u.jostle.elapsed = e;
    float life = r->lifetime;
    if (life < e + dt) {
        memcpy(m->offset_matrix, r->u.jostle.saved, sizeof m->offset_matrix);
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        if (r->param) msg_trigger(m, r->param);
        return;
    }
    float push = sinf(e * 3.1415927f / life) / 3.1415927f;
    float R[4][4], Rt[4][4], A[4][4];
    rotation_and_inverse(m, R, Rt);
    const float *d = r->u.jostle.dir;
    float ax = d[1], ay = -d[0], az = 0.0f;
    float inv = 1.0f / sqrtf(az * az + ax * ax + ay * ay);
    float h = (m->flags114 & OBJ_IS_COLL) ? m->pivot_height : 0.0f;
    float J[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    translate_by(J, -d[0] * h, -d[1] * h, -d[2] * h);
    float tilt = sinf(e * 6.2831855f / life) * 0.05235988f / 3.1415927f;
    axis_turn(A, ax * inv, ay * inv, az * inv, tilt);
    mat_mul(J, J, A);
    translate_by(J, d[0] * h, d[1] * h, d[2] * h);
    float k = r->u.jostle.amount;
    translate_by(J, d[0] * push * k, d[1] * push * k, d[2] * push * k);
    float out[4][4];
    mat_mul(out, R, J);
    mat_mul(m->offset_matrix, out, Rt);
}

Request *motion_jostle(MotionManager *mm, const float dir[4], float amount, int trigger)
{
    if (mm->move) {
        if (mm->move->master == mm->master) mm->move->b0 = (uint8_t)((mm->move->b0 & 0xBF) | 0x40);
        mm->move = NULL;
    }
    Request *r = service_new_request(&jostle_service);
    if (!r) return NULL;
    Obj *m = mm->master;
    memcpy(r->u.jostle.saved, m->offset_matrix, sizeof r->u.jostle.saved);
    r->u.jostle.elapsed = 0.0f;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | 8);      /* die condition 4 */
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_JOSTLE);
    r->master = m;
    for (int i = 0; i < 4; i++) r->u.jostle.dir[i] = dir[i];
    r->u.jostle.amount = amount;
    r->lifetime = 0.25f;
    r->param = trigger;
    return mm->move = r;
}

/* ---- ClAlphaFadeService ----------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x240b80 / 0xbf090, CreateRequest 0x240cd0, the
 * AlphaFade binding's EventAlphaFade 0x140b10. Each frame alpha += rate * dt, clamped to
 * [0, 1], handed to the master's SetAlpha only when flags +0x114 has bit 8 or bit 5; when
 * the time is up the final value start + rate * duration (not clamped) is set instead and
 * the master is triggered - with the request's number even when it is 0. The stop bit is
 * not looked at.
 */

static Service alpha_fade_service;

Request *alpha_fade_create(Obj *master, float start, float rate, float seconds, int trigger)
{
    if (!master) {
        plat_log(PLAT_LOG_WARN, "AlphaFade without an object (the original asserts)");
        return NULL;
    }
    Request *r = service_new_request(&alpha_fade_service);
    if (!r) return NULL;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | 2);      /* die condition 1: timed */
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_ALPHA_FADE);
    r->u.alpha_fade.rate = rate;
    r->u.alpha_fade.alpha = start;
    r->u.alpha_fade.start = start;
    r->lifetime = seconds;
    r->u.alpha_fade.duration = seconds;
    r->param = trigger;
    r->master = master;
    return r;
}

void alpha_fade_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    Obj *m = r->master;
    int shows_alpha = (m->flags114 & (OBJ_IS_PROP | OBJ_IS_ANIM)) != 0;
    if (request_is_dead(r, dt)) {
        if (shows_alpha)
            obj_set_alpha(m, r->u.alpha_fade.start + r->u.alpha_fade.rate * r->u.alpha_fade.duration);
        msg_trigger(m, r->param);
        return;
    }
    float a = r->u.alpha_fade.alpha + r->u.alpha_fade.rate * dt;
    if (1.0f < a) a = 1.0f;
    else if (a < 0.0f) a = 0.0f;
    r->u.alpha_fade.alpha = a;
    if (shows_alpha) obj_set_alpha(m, a);
}

/* ---- CAnimObj helpers, StruckByWeapon ------------------------------------------------------ */

AnimHooks anim_hooks;

void anim_set_facing(Obj *o, float heading)
{
    /* CAnimObj::SetFacing (PS2 0x127dc0): through the animation controller only when the
     * actor is possessed (+0x464), else SetRotation(rot.x, rot.y, heading) */
    if (anim_hooks.set_facing && o->script_controlled) anim_hooks.set_facing(o, heading);
    else obj_set_rotation(o, o->rot.x, o->rot.y, heading);
}

void msg_struck_by_weapon(Obj *target, Obj *weapon, Obj *attacker, const float pos[4],
                          const float dir[4], int damage, int kind, int i40, int b44)
{
    /* MessageManager::StruckByWeapon (Xbox 0xc7610): deferred message 3 */
    Msg *m = msg_alloc();
    if (!m) return;
    m->type = 3;
    m->target = target;
    m->sender = weapon;
    m->attacker = attacker;
    memcpy(m->pos, pos, sizeof m->pos);
    memcpy(m->dir, dir, sizeof m->dir);
    m->w14.i = damage;
    m->w18.i = kind;
    m->i40 = i40;
    m->b44 = (uint8_t)b44;
    msg_defer(m);
}

/* ---- ThrowMotionService -------------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x142e00 / 0xc2350, CreateRequest 0x143310 / 0xc2240,
 * MotionManager::Throw 0x142600 / 0xc29e0. Each frame (in this order): vel += accel * dt,
 * spin += spin_accel * dt, orientation += spin * dt, path point += vel * dt; the object is
 * placed at point + (0, 0, -3) * R(orientation) + (0, 0, 3) and its model turned to the
 * orientation. At the end the model's starting orientation comes back and the master is
 * triggered (when the number is not 0). "Stop" zeroes vel, accel, spin and spin_accel (w = 1)
 * and the request lives on. Throw ends the current movement request first; its throws are
 * timed (die condition 1) with trigger 0.
 */

static Service throw_service;

static void model_orientation_set(Obj *o, const float v[4])
{
    if (anim_hooks.set_model_orientation) anim_hooks.set_model_orientation(o, v);
}

void throw_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    Obj *m = r->master;
    if (request_is_dead(r, dt)) {
        model_orientation_set(m, r->u.throw_motion.start_orient);
        if (r->param) msg_trigger(m, r->param);
        return;
    }
    float *v = r->u.throw_motion.vel, *a = r->u.throw_motion.accel, *sp = r->u.throw_motion.spin,
          *sa = r->u.throw_motion.spin_accel, *o = r->u.throw_motion.orient,
          *p = r->u.throw_motion.pos;
    if (r->b1 & 1) {                         /* stopped */
        float *z[4] = { v, a, sp, sa };
        for (int k = 0; k < 4; k++) { z[k][0] = z[k][1] = z[k][2] = 0.0f; z[k][3] = 1.0f; }
        r->b1 &= 0xFE;
        return;
    }
    for (int i = 0; i < 4; i++) v[i] += a[i] * dt;
    for (int i = 0; i < 4; i++) sp[i] += sa[i] * dt;
    for (int i = 0; i < 4; i++) o[i] += sp[i] * dt;
    for (int i = 0; i < 4; i++) p[i] += v[i] * dt;
    /* row 2 of the rotation matrix of (o.x, o.y, o.z) (the engine's Euler order) */
    float sx = sinf(o[0]), cx = cosf(o[0]), sy = sinf(o[1]), cy = cosf(o[1]);
    float sz = sinf(o[2]), cz = cosf(o[2]);
    float r20 = sx * sz + sy * cx * cz, r21 = sz * cx * sy - cz * sx, r22 = cx * cy;
    obj_set_position(m, r20 * -3.0f + p[0], r21 * -3.0f + p[1], (r22 * -3.0f + 3.0f) + p[2]);
    model_orientation_set(m, o);
}

Request *throw_create(const float vel[4], const float accel[4], const float spin[4],
                      const float spin_accel[4], Obj *master, float seconds, int die_cond,
                      float max_speed, int trigger)
{
    if (!master) {
        plat_log(PLAT_LOG_WARN, "Throw without an object (the original asserts)");
        return NULL;
    }
    Request *r = service_new_request(&throw_service);
    if (!r) return NULL;
    memcpy(r->u.throw_motion.accel, accel, 16);
    memcpy(r->u.throw_motion.vel, vel, 16);
    memcpy(r->u.throw_motion.spin_accel, spin_accel, 16);
    memcpy(r->u.throw_motion.spin, spin, 16);
    r->master = master;
    /* the model's orientation (the original leaves the pool slot's old value when there is
     * no animation controller; the port starts it at 0) */
    float *so = r->u.throw_motion.start_orient;
    so[0] = so[1] = so[2] = so[3] = 0.0f;
    if (anim_hooks.get_model_orientation) anim_hooks.get_model_orientation(master, so);
    r->u.throw_motion.pos[0] = master->pos.x;
    r->u.throw_motion.pos[1] = master->pos.y;
    r->u.throw_motion.pos[2] = master->pos.z;
    r->u.throw_motion.pos[3] = 1.0f;
    memcpy(r->u.throw_motion.orient, so, 16);
    r->u.throw_motion.max_speed = max_speed;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_THROW);
    r->lifetime = seconds;
    r->param = trigger;
    return r;
}

Request *motion_throw(MotionManager *mm, const float vel[4], const float accel[4],
                      const float spin[4], const float spin_accel[4], float seconds)
{
    if (mm->move && mm->move->master != mm->master) mm->move = NULL;
    if (mm->move) {
        mm->move->b0 = (uint8_t)((mm->move->b0 & 0xBF) | 0x40);
        mm->move = NULL;
    }
    return mm->move = throw_create(vel, accel, spin, spin_accel, mm->master, seconds, 1,
                                   2000.0f, 0);
}

/* ---- FaceZService -------------------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x143c10 / 0xc1710, CreateRequest 0x145020 / 0xc1620,
 * FaceZSReq::Stab 0x145200 / 0xc14d0, GetStabPos 0x145440 / 0xc1340, LockToTarget 0x145900 /
 * 0xc12b0, MotionManager::FaceZ 0x1428c0 / 0xc27d0, MotionManager::Stab 0x1427f0.
 *
 * Any object: unless locked, the wanted heading is the cheap octant heading towards the point
 * (when it is more than 0.1 away and the master is not an actor lying down, +0x49c bit 6); an
 * actor whose +0x2f4 is 0x4f is first put on gForcedPosition / gForcedFacing when one is set.
 * The player: the left stick (+ camera heading) when it is pushed past 0.2, the player is not
 * paused and no bard sequence holds it - or, in lock mode, the locked target / the brain's
 * target / the current facing; during a sword stab, the sword point. The turn then speeds up
 * by accel * dt towards the wanted heading up to a limit (max_speed; for the player
 * max_speed * (30 - distance moved last frame / smLastDt), and 5% of that in lock mode without
 * any target unless ranged-locked) and snaps to it (trigger sent) when the remaining turn is
 * smaller than the step.
 *
 * The sword stab (EventPlayerStab -> Stab): the target is the brain's target (an actor) or the
 * closest enemy when that one is down and nearer than 7.5; it starts when the stab point -
 * 3.25 in front of the target towards the player - is within 7.5 of the player. During 0.75 s
 * the player turns to the target; a target that is down (or goes down) and at the same height
 * (|dz| < 5) pulls the player to the stab point (lerp over the 0.75 s); after 0.75 s the
 * target gets StruckByWeapon(500, kind 6) and the heading locks. Without a downed target the
 * stab ends after 0.525 s. GetStabPos' sideways offset is multiplied by 0 in both builds: the
 * sword point is the target's position.
 *
 * PS2 / Xbox differences (the port follows the Xbox, the build the oracle runs): the PS2 build
 * pulls the player to the stab point every frame whether the target is down or not and at any
 * height, and does not end the stab when the target gets +0x49c bit 13.
 * Quirks kept: the octant heading is not a real arc tangent; heading differences are wrapped
 * twice each way; the Xbox computes 0.525 as 0.75 * 0.7f.
 */

static Service facez_service;
PlayerState player_state = { .last_dt = 1.0f / 60.0f, .min_enemy_dist = 10000.0f };
StabState stab_state;
float forced_position[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
float forced_facing;

#define PI_F  3.1415927f
#define TWO_PI_F 6.2831855f

static float heading_to(const Obj *from, float x, float y)
{
    return octant_heading(x - from->pos.x, y - from->pos.y);
}

static float wrap_once(float h)
{
    if (h < -PI_F) return h + TWO_PI_F;
    if (PI_F < h) return h - TWO_PI_F;
    return h;
}

static void stab_end(Request *r)
{
    r->u.facez.locked = 1;
    r->u.facez.lock_mode = 0;
    r->u.facez.stab_target = NULL;
    r->u.facez.lock_target = NULL;
}

void get_stab_pos(const Obj *target, const Obj *attacker, float stab[4], float sword[4])
{
    /* the sideways offset (sin / cos of the target's heading) is scaled by 0 */
    float d[3] = { target->pos.x - attacker->pos.x, target->pos.y - attacker->pos.y,
                   target->pos.z - attacker->pos.z };
    float inv = 1.0f / sqrtf(d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);
    sword[0] = target->pos.x; sword[1] = target->pos.y; sword[2] = target->pos.z; sword[3] = 1.0f;
    for (int i = 0; i < 3; i++) stab[i] = sword[i] - d[i] * inv * 3.25f;
    stab[3] = 1.0f;
}

static int player_can_steer(void)
{
    return !player_state.bard_blocks && !player_state.paused;
}

static float camera_heading(void)
{
    return player_state.use_last_camera_heading ? player_state.last_camera_heading
                                                : player_state.camera_heading;
}

static Obj *brain_target_of(const struct Brain *b) { return b ? b->target : NULL; }

/* the player's wanted heading during a sword stab */
static void stab_step(Request *r, float dt)
{
    Obj *m = r->master, *tg = r->u.facez.stab_target;
    StabState *st = &stab_state;
    st->t += dt;
    float x = st->t / 0.75f, t = 1.0f <= x ? 1.0f : (0.0f < x ? x : 0.0f);
    float dx = st->pos[0] - tg->pos.x, dy = st->pos[1] - tg->pos.y, dz = st->pos[2] - tg->pos.z;
    if (0.25f < sqrtf(dx * dx + dy * dy + dz * dz))
        r->u.facez.heading = heading_to(m, st->sword[0], st->sword[1]);
    if ((!st->target_down && 0.75f * 0.7f < st->t) || (tg->flags49c & 0x2000)) {
        stab_end(r);
        return;
    }
    if (!st->target_down && (tg->flags49c & ACTOR_ON_GROUND)) {
        st->target_down = 1;
        get_stab_pos(tg, m, st->pos, st->sword);
    }
    if (st->target_down && fabsf(tg->pos.z - m->pos.z) < 5.0f) {
        get_stab_pos(tg, m, st->pos, st->sword);
        float u = 1.0f - t;
        obj_set_position(m, st->start[0] * u + st->pos[0] * t, st->start[1] * u + st->pos[1] * t,
                         st->start[2] * u + st->pos[2] * t);
    }
    if (0.75f < st->t) {
        static const float up[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
        float pos[4] = { tg->pos.x, tg->pos.y, tg->pos.z, 1.0f };
        msg_struck_by_weapon(tg, NULL, m, pos, up, 500, 6, -1, 1);
        stab_end(r);
    }
}

/* turn towards the wanted heading with the speed limit `lim` */
static void facez_turn(Request *r, float dt, float lim)
{
    Obj *m = r->master;
    float h = r->u.facez.heading, d = h - m->rot.z;
    if (PI_F < d) d -= TWO_PI_F;
    if (PI_F < d) d -= TWO_PI_F;
    if (d < -PI_F) d += TWO_PI_F;
    if (d < -PI_F) d += TWO_PI_F;
    float *sp = &r->u.facez.speed;
    if (0.0f <= d) {
        *sp += r->u.facez.accel * dt;
        if (lim < *sp) *sp = lim;
    } else {
        *sp -= r->u.facez.accel * dt;
        if (*sp < -lim) *sp = -lim;
    }
    float step = *sp * dt;
    if (fabsf(d) < fabsf(step) && 0.0f <= step * d) {
        *sp = 0.0f;
        r->u.facez.step = d;
        obj_set_rotation(m, m->rot.x, m->rot.y, h);
        if (r->param) msg_trigger(m, r->param);
    } else {
        r->u.facez.step = step;
        obj_set_rotation(m, m->rot.x, m->rot.y, step + m->rot.z);
    }
}

void facez_handle(Service *s, Request *r)
{
    (void)s;
    float dt = services.dt;
    if (request_is_dead(r, dt)) return;
    if (r->b1 & 0x10) return;
    const float *pt = r->u.facez.point;
    if (!pt) return;
    if (r->b1 & 1) {                         /* stopped: forget the point */
        r->u.facez.point = NULL;
        r->b1 &= 0xFE;
        return;
    }
    Obj *m = r->master, *player = world.player;
    if (m != player) {
        float dx = pt[0] - m->pos.x, dy = pt[1] - m->pos.y;
        Obj *actor = (m->flags114 & OBJ_IS_ACTOR) ? m : NULL;
        if (!r->u.facez.locked && 0.1f < sqrtf(dy * dy + dx * dx) &&
            (!actor || !(actor->flags49c & ACTOR_ON_GROUND)))
            r->u.facez.heading = heading_to(m, pt[0], pt[1]);
        r->u.facez.heading = wrap_once(r->u.facez.heading);
        if ((m->flags114 & OBJ_IS_ACTOR) && m->enemy_id == 0x4f) {
            float *f = forced_position;
            if (!(f[0] == 0.0f && f[1] == 0.0f && f[2] == 0.0f && f[3] == 1.0f)) {
                obj_set_position(m, f[0], f[1], f[2]);
                anim_set_facing(m, forced_facing);
                stab_end(r);
                r->u.facez.heading = forced_facing;
                f[0] = f[1] = f[2] = 0.0f; f[3] = 1.0f;
                forced_facing = 0.0f;
            }
        }
        facez_turn(r, dt, r->u.facez.max_speed);
        return;
    }
    Obj *bt = brain_target_of(player_state.brain), *lt = r->u.facez.lock_target;
    float cam = camera_heading();
    int stick = 0.2f < player_state.stick_magnitude;
    if (!r->u.facez.lock_mode) {
        if (!r->u.facez.locked && stick && player_can_steer())
            r->u.facez.heading = player_state.stick_angle + cam;
    } else if (!r->u.facez.stab_target) {
        if (lt) r->u.facez.heading = heading_to(m, lt->pos.x, lt->pos.y);
        else if (bt) r->u.facez.heading = heading_to(m, bt->pos.x, bt->pos.y);
        else if (!stick || r->u.facez.locked) r->u.facez.heading = m->rot.z;
        else if (player_can_steer()) r->u.facez.heading = player_state.stick_angle + cam;
    } else {
        stab_step(r, dt);
    }
    r->u.facez.heading = wrap_once(r->u.facez.heading);
    /* the limit drops with the distance the player moved last frame */
    float mx = m->pos.x - player->prev_pos.x, my = m->pos.y - player->prev_pos.y;
    float lim = 30.0f - sqrtf(my * my + mx * mx) / player_state.last_dt;
    if (lim <= 0.0f) lim = 0.0f;
    lim *= r->u.facez.max_speed;
    if (!player_state.ranged_lock && r->u.facez.lock_mode && !r->u.facez.lock_target &&
        !brain_target_of(player_state.brain))
        lim *= 0.05f;
    facez_turn(r, dt, lim);
}

Request *facez_create(const float *point, float accel, float max_speed, Obj *master,
                      float seconds, int die_cond, int trigger)
{
    if (!master) {
        plat_log(PLAT_LOG_WARN, "FaceZ without an object (the original asserts)");
        return NULL;
    }
    Request *r = service_new_request(&facez_service);
    if (!r) return NULL;
    r->u.facez.accel = fabsf(accel);
    r->u.facez.point = point;
    r->u.facez.speed = 0.0f;
    r->u.facez.max_speed = max_speed;
    r->b0 &= 0xBF;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_FACEZ);
    r->master = master;
    r->lifetime = seconds;
    r->param = trigger;
    r->u.facez.heading = master->rot.z;
    r->u.facez.locked = 0;
    r->u.facez.lock_target = NULL;
    r->u.facez.stab_target = NULL;
    r->u.facez.lock_mode = 0;   /* the Xbox clears it; the PS2 leaves the pool slot's value */
    if (master == world.player) {
        /* the heroes' turning limit: 3 pi (2 pi for hero 3), accel 10x that */
        r->u.facez.max_speed = player_state.hero == 3 ? PI_F + PI_F : PI_F * 3.0f;
        r->u.facez.accel = r->u.facez.max_speed * 10.0f;
    }
    return r;
}

Request *motion_facez(MotionManager *mm, const float *point, float max_speed, float accel,
                      int trigger)
{
    if (mm->heading && mm->heading->master != mm->master) mm->heading = NULL;
    if (mm->heading && REQ_TYPE(mm->heading) != SVC_FACEZ) {
        mm->heading->b0 = (uint8_t)((mm->heading->b0 & 0xBF) | 0x40);
        mm->heading = NULL;
    }
    if (!mm->heading)
        return mm->heading = facez_create(point, accel, max_speed, mm->master, 0.0f, 0, trigger);
    mm->heading->u.facez.point = point;
    mm->heading->b1 &= 0xFE;
    mm->heading->param = trigger;
    return mm->heading;
}

void facez_stab(Request *r)
{
    Obj *player = world.player;
    r->u.facez.lock_target = NULL;
    if (player != r->master) return;
    Obj *bt = brain_target_of(player_state.brain);
    if (bt && !(bt->flags114 & OBJ_IS_ACTOR)) bt = NULL;
    Obj *ce = player_state.closest_enemy;
    if (ce && (ce->flags49c & ACTOR_ON_GROUND) && player_state.min_enemy_dist < 7.5f) bt = ce;
    r->u.facez.stab_target = NULL;
    if (bt) {
        get_stab_pos(bt, r->master, stab_state.pos, stab_state.sword);
        float dx = stab_state.pos[0] - player->pos.x, dy = stab_state.pos[1] - player->pos.y,
              dz = stab_state.pos[2] - player->pos.z;
        if (!(7.5f <= sqrtf(dx * dx + dy * dy + dz * dz))) {   /* (the Xbox's test, NaN starts) */
            stab_state.start[0] = player->pos.x; stab_state.start[1] = player->pos.y;
            stab_state.start[2] = player->pos.z; stab_state.start[3] = 1.0f;
            stab_state.t = 0.0f;
            r->u.facez.stab_target = bt;
            r->u.facez.lock_mode = 1;
            stab_state.target_down = (bt->flags49c & ACTOR_ON_GROUND) != 0;
            return;
        }
    }
    r->u.facez.heading = player->rot.z;
    r->u.facez.lock_mode = 0;
    r->u.facez.stab_target = NULL;
    r->u.facez.lock_target = NULL;
    r->u.facez.locked = 1;
}

void facez_lock_to_target(Request *r, int how)
{
    if (world.player != r->master) return;
    r->u.facez.locked = 0;
    r->u.facez.stab_target = NULL;
    r->u.facez.lock_mode = 1;
    switch (how) {
    case 1: r->u.facez.lock_target = player_state.lock_target1; return;
    case 2:
        if (!r->u.facez.lock_target) r->u.facez.lock_target = brain_target_of(player_state.brain);
        break;
    case 3:
        if (!r->u.facez.lock_target) r->u.facez.lock_target = player_state.lock_target3;
        break;
    case 4: r->u.facez.lock_mode = 0; return;
    default: r->u.facez.lock_target = NULL; return;
    }
    if (!r->u.facez.lock_target) {
        r->u.facez.locked = 1;
        r->u.facez.lock_mode = 0;
        r->u.facez.stab_target = NULL;
        r->u.facez.lock_target = NULL;
    }
}

void motion_stab(MotionManager *mm)
{
    Request *r = mm->heading;
    if (r && mm->master == world.player && REQ_TYPE(r) == SVC_FACEZ) facez_stab(r);
}

/* ---- BrainFollowService -------------------------------------------------------------------
 * Replaces (PS2 / Xbox): HandleRequest 0x1316c0 / 0xb6330, CreateRequest 0x131910 (filed by
 * CBrain::HandleMessage 0x25). Each frame the master's LAST position is measured against its
 * brain's leader in x / y: closer than body +0x354 -> message 0x20, +0x350 -> 0x22, +0x34c ->
 * 0x23, else 0x24 (target: the master, sender: the leader, value 0); then input 0x37 when the
 * brain's target is farther than +0x34c from the leader (in 3D). Without a leader: message
 * 0x22 from nobody and the request ends. Quirk kept: the leader comes from the master's brain
 * (actor +0x494), the distances and the target from the request's brain.
 */

static Service brain_follow_service;

void brain_follow_handle(Service *s, Request *r)
{
    (void)s;
    if (request_is_dead(r, services.dt)) return;
    Obj *m = r->master;
    Obj *leader = m->brain ? m->brain->leader : NULL;
    if (!leader) {
        msg_defer_simple(MSG_FOLLOW_NEAR, m, NULL, 0);
        r->b0 = (uint8_t)((r->b0 & 0xBF) | 0x40);
        return;
    }
    float lx = leader->pos.x, ly = leader->pos.y, lz = leader->pos.z;
    float dx = m->prev_pos.x - lx, dy = m->prev_pos.y - ly;
    float d = sqrtf(dy * dy + dx * dx);
    struct Brain *b = r->u.brain_follow.brain;
    Obj *body = b->body;
    int type = d < body->follow_close ? 0x20 : d < body->follow_near ? 0x22
             : d < body->lose_dist ? 0x23 : 0x24;
    msg_defer_simple(type, m, leader, 0);
    Obj *t = b->target;
    if (t) {
        float ex = lx - t->pos.x, ey = ly - t->pos.y, ez = lz - t->pos.z;
        if (b->body->lose_dist < sqrtf(ez * ez + ex * ex + ey * ey)) brain_ctrl_input(&b->ctrl, INP_TARGET_2FAR_FROM_LEADER);
    }
}

Request *brain_follow_create(struct Brain *b, int die_cond)
{
    if (!b->body) {
        plat_log(PLAT_LOG_WARN, "BrainFollow without a body (the original asserts)");
        return NULL;
    }
    Request *r = service_new_request(&brain_follow_service);
    if (!r) return NULL;
    r->master = b->body;
    r->u.brain_follow.brain = b;
    r->b1 = (uint8_t)((r->b1 & 0xF1) | ((die_cond & 7) << 1));
    r->b0 &= 0xBF;
    r->b0 = (uint8_t)((r->b0 & 0x7F) | 0x80);
    r->b0 = (uint8_t)((r->b0 & 0xC0) | SVC_BRAIN_FOLLOW);
    return r;
}

/* ---- allocateServices ------------------------------------------------------------------- */

/* ServiceManager::allocateServices (Xbox 0xc7b20), called by initAndLoad (0xf2c50) at every
 * level start, before ResetAll: each slot gets a newly constructed service (empty list). The
 * pool and its round-robin cursor are left alone - only the boot-time constructor (0xc7ae0)
 * clears them; the previous level's requests were freed by the ResetAll of ClGameModePlay::exit,
 * which walks the old services' lists. */
void services_allocate(void)
{
    memset(services.services, 0, sizeof services.services);
    timer_service = (Service){ .handle = timer_handle, .name = "TimerService" };
    countdown_service = (Service){ .handle = countdown_handle, .name = "CountdownService" };
    move_to_service = (Service){ .handle = move_to_handle, .name = "MoveToInTimeService" };
    services.services[1] = &timer_service;        /* +0x3200c */
    rotate_to_service = (Service){ .handle = rotate_to_handle, .name = "RotateToInTimeService" };
    follow_service = (Service){ .handle = follow_handle, .name = "FollowService" };
    comp_motion_service = (Service){ .handle = comp_motion_handle, .name = "ComponentMotionService" };
    services.services[0x0e] = &comp_motion_service;
    comp_rotation_service = (Service){ .handle = comp_rotation_handle, .name = "ComponentRotationService" };
    services.services[0x0f] = &comp_rotation_service;
    shake_service = (Service){ .handle = shake_handle, .name = "ShakeService" };
    services.services[0x12] = &shake_service;
    wobble_service = (Service){ .handle = wobble_handle, .name = "WobbleService" };
    services.services[0x23] = &wobble_service;
    jostle_service = (Service){ .handle = jostle_handle, .name = "JostleService" };
    services.services[0x22] = &jostle_service;
    alpha_fade_service = (Service){ .handle = alpha_fade_handle, .name = "ClAlphaFadeService" };
    services.services[0x1c] = &alpha_fade_service;
    services.services[16] = &move_to_service;     /* +0x32048 */
    services.services[0x11] = &rotate_to_service;
    services.services[0x13] = &follow_service;
    services.services[0x25] = &countdown_service; /* slot of request type 0x25 */
    throw_service = (Service){ .handle = throw_handle, .name = "ThrowMotionService" };
    services.services[SVC_THROW] = &throw_service;
    brain_follow_service = (Service){ .handle = brain_follow_handle, .name = "BrainFollowService" };
    services.services[SVC_BRAIN_FOLLOW] = &brain_follow_service;
    ai_services_register();
    coll_services_register();
    damage_services_register();
    fx_services_register();
    weapon_services_register();
    facez_service = (Service){ .handle = facez_handle, .name = "FaceZService" };
    services.services[SVC_FACEZ] = &facez_service;
}

void services_init(void)
{
    /* the global's constructor (0xc7ae0: every request's first 0x14 bytes, the cursor and the
     * slots cleared), then allocateServices */
    memset(&services, 0, sizeof services);
    services_allocate();
}
