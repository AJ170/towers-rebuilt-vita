/* Services: per-frame jobs an object asks for (motion, timers, collision checks, AI moves).
 *
 * Replaces (PS2): ServiceManager 0x15af00-0x15b920 (Reset, KillAllRequests(EvenTimers)OwnedBy,
 * HandleServices, GetFreeRequest), Service 0x15b920-0x15bd50 (AssureThisRequestInRemainderOf
 * List, GetDeltaTime, HandleRequests, RemoveReqsWithMaster, GetNewRequest), ServiceRequest::
 * RequestIsDead 0x15bd70, TimerService 0x15cba0-0x15ccf0, CountdownService 0x15c920-0x15cb60.
 *
 * Requests come from one pool of 0x500 (0xa0 bytes each in the original), taken round robin.
 * Byte 0: bits 0-5 type, bit 6 dead, bit 7 allocated; byte 1: bit 0 "stop", bits 1-3 the
 * die condition (0/4 die with the master, 1 timed, 3 dead at the next check).
 */
#ifndef LOTR_SERVICE_H
#define LOTR_SERVICE_H

#include "object.h"

typedef struct Request Request;
struct Request {
    uint8_t b0, b1;             /* +0x00, +0x01 */
    Request *next;              /* +0x04 */
    Obj *master;                /* +0x08 */
    float lifetime;             /* +0x0c (die condition 1) */
    int32_t param;              /* +0x10 */
    union {                     /* +0x14 ...: per service */
        struct { int32_t timer_type; } timer;
        struct { float remaining, period; uint8_t once, fired, paused; Obj *target; } countdown;
        struct {                /* MoveToInTimeService (PS2 offsets; Xbox: -0x0c / -0x10) */
            float vel[4];       /* +0x20: velocity out (x 1000 / dt) */
            float duration;     /* +0x30 */
            int16_t easing;     /* +0x34: 0 linear, 1 sine */
            uint8_t fixed;      /* +0x36: 1 = fixed point, 0 = follow target object */
            Obj *target_obj;    /* +0x38 */
            float target[4];    /* +0x40 */
            float start[4];     /* +0x50 */
            float elapsed;      /* +0x60 */
        } move_to;
        struct {                /* BrainGotoService (same offsets on PS2 and Xbox) */
            uint8_t flags;      /* +0x14: bit 1 walk (anim input 0x1f) instead of run (0x19) */
            struct Brain *brain; /* +0x18 */
            Obj *target;        /* +0x1c: NULL = go to `point` */
            float point[4];     /* +0x20 */
            float dest[4];      /* +0x30: where it steers now (target / path waypoint) */
            float stop_dist;    /* +0x40 */
            uint8_t strafe;     /* +0x44: may side-step / back up instead of turning */
            uint8_t snap;       /* +0x45: slide the last bit in time with the animation */
            uint8_t pathfind;   /* +0x46: steer by a PathFindService request (brain +0x0c) */
        } brain_goto;
        struct {                /* PathFindService (PS2 offsets; Xbox -0x0c) */
            uint8_t pad[0x0c];
            float from[4];      /* +0x20 */
            float dest[4];      /* +0x30 */
            float waypoint[4];  /* +0x40: the next point to walk to */
            uint8_t have_path;  /* +0x50 */
            Obj *goal;          /* +0x54: the object it leads to (NULL for a point) */
        } pathfind;
        struct {                /* Range / Dir / Death / DetectTarget / BrainAnim /
                                 * BrainMaintainAnimState / FaceLastDetected */
            uint8_t pad[4];
            struct Brain *brain; /* +0x18 */
            union {
                int32_t input;  /* +0x1c: BrainMaintainAnimState's animation input */
                float heading;  /* +0x1c: FaceLastDetected's heading */
            } v;
        } brain_ai;
        struct {                /* ClAlphaFadeService (same offsets on PS2 and Xbox) */
            float rate;         /* +0x14: alpha change per second */
            float alpha;        /* +0x18: current, clamped to [0, 1] */
            float start;        /* +0x1c */
            float duration;     /* +0x20 */
        } alpha_fade;
        struct {                /* ComponentMotionService (PS2 offsets; Xbox: -0x0c) */
            float vel[4];       /* +0x20 */
            float accel[4];     /* +0x30 */
            float max_speed;    /* +0x40: 2000 from Move / Bump */
        } comp_motion;
        struct {                /* ShakeService (PS2 offsets; Xbox: -0x0c, saved / elapsed same) */
            uint8_t pad[0x1c];
            float amp[4];       /* +0x30: offset per axis, sign flipped every frame */
            float saved[4][4];  /* +0x40: the master's offset matrix before the shake */
            float elapsed;      /* +0x80 */
        } shake;
        struct {                /* FaceZService (PS2 offsets; Xbox: -0x0c) */
            uint8_t pad[0x14];
            float step;         /* +0x28: the turn applied this frame */
            const float *point; /* +0x30: the point to face (NULL = request idle) */
            uint8_t locked;     /* +0x34: keep the heading (no new one from the point / stick) */
            float heading;      /* +0x38: the wanted heading */
            float speed;        /* +0x3c: turning speed now (rad / s) */
            float accel;        /* +0x40: |turning acceleration| */
            float max_speed;    /* +0x44 */
            uint8_t lock_mode;  /* +0x48: the player faces a target (LockToTarget) */
            Obj *stab_target;   /* +0x4c: the player's sword stab is under way on it */
            Obj *lock_target;   /* +0x50 */
        } facez;
        struct {                /* ThrowMotionService (PS2 offsets; Xbox: -0x0c to +0x40, -0x18 from +0x50) */
            uint8_t pad[0x0c];
            float vel[4];       /* +0x20 */
            float accel[4];     /* +0x30 */
            float max_speed;    /* +0x40: 2000 from MotionManager::Throw (never read) */
            float spin[4];      /* +0x50: model spin velocity (rad / s) */
            float orient[4];    /* +0x60: model orientation now */
            float start_orient[4]; /* +0x70: put back at the end */
            float pos[4];       /* +0x80: the path's point (the object sits 3 units off it) */
            float spin_accel[4]; /* +0x90 */
        } throw_motion;
        struct {                /* BrainFollowService (same offsets on PS2 and Xbox) */
            int32_t w14;        /* +0x14 */
            struct Brain *brain; /* +0x18 */
        } brain_follow;
        struct {                /* JostleService (PS2 offsets; Xbox: dir -0x0c, rest same) */
            uint8_t pad[0x1c];
            float dir[4];       /* +0x30: push direction (and the tilt axis' source) */
            float saved[4][4];  /* +0x40: the master's offset matrix before the jostle */
            float amount;       /* +0x80: push distance */
            float elapsed;      /* +0x84 */
        } jostle;
        struct {                /* WobbleService (same offsets on PS2 and Xbox) */
            uint8_t pad[0x1c];
            float saved[4][4];  /* +0x30: the master's offset matrix before the wobble */
            float dir[4];       /* +0x70: the wobble tilts about (dir.y, -dir.x, 0) */
            float degrees;      /* +0x80: peak tilt */
            float elapsed;      /* +0x84 */
        } wobble;
        struct {                /* RotateToInTimeService (PS2 offsets; Xbox: -0x0c / -0x14) */
            float vel[4];       /* +0x20: angular velocity out (x 1000 / dt) */
            float duration;     /* +0x30 */
            int16_t easing;     /* +0x34: 0 linear, 1 sine */
            float target[4];    /* +0x40: target angles */
            float start[4];     /* +0x50: the master's rotation at creation */
            float elapsed;      /* +0x60 */
        } rotate_to;
        struct {                /* FollowService (PS2 offsets; Xbox: -0x0c) */
            const float *point; /* +0x30: target point when there is no target object */
            Obj *target_obj;    /* +0x34 */
            float speed;        /* +0x38 */
            float accel;        /* +0x3c */
            float max_speed;    /* +0x40 */
            float range;        /* +0x44: stop this far from the target */
            int32_t trigger;    /* +0x48: sent on arrival (die condition 4) */
        } follow;
        struct {                /* Obj2WorldCollisionService (same on PS2 and Xbox) */
            uint32_t type_mask; /* +0x14: object types the push-out tests */
        } obj2world;
        struct {                /* LOSCollisionService */
            Obj *target;        /* +0x14 */
        } los;
        struct {                /* Brain2WorldCollisionService (PS2 offsets; Xbox -0x0c) */
            uint8_t pad[0x0c];
            float dir[4];       /* +0x20: the step */
            uint32_t flags;     /* +0x30: bits 0-3 forward / back / left / right, 6-7 round
                                 * the target (1) / leader (2) */
            Obj *other;         /* +0x34: left out of the tests (hitting it does not count) */
        } brain2world;
        struct {                /* ClDamageService (same on PS2 and Xbox) */
            Obj *other;         /* +0x14: the source; must stay active (+0x101 bits 4, 6) */
            int32_t rate;       /* +0x18: points a second (an int, falls by decay) */
            int32_t kind;       /* +0x1c: the damage kind passed on */
            int32_t decay;      /* +0x20: rate lost a second */
            float pile;         /* +0x24: damage not dealt yet */
            float scale;        /* (the port's) what piles up of the rate: 1, or damage_hero_box_scale */
        } damage;
        struct {                /* ClRadiusDamageService */
            Obj *target;        /* +0x14: takes the damage */
            int32_t radius;     /* +0x18: against the SQUARED distance master - target */
            int32_t amount;     /* +0x1c: points a second */
            float pile;         /* +0x20: seconds piled up */
            int32_t kind;       /* +0x24 */
            uint8_t outside;    /* +0x28: damage beyond the radius instead of inside */
        } radius_damage;
        struct {                /* ClHelmsDeepDamageService (17TOP1) */
            uint8_t enabled;    /* +0x14: enable / disableDamageDetection */
            float f18;          /* +0x18 (stored, not read) */
            uint32_t u1c;       /* +0x1c (stored, not read) */
            Obj *o20;           /* +0x20 (stored, not read) */
            Obj *full_target;   /* +0x24: triggered once the meter has been full `delay` s */
            float delay;        /* +0x28 */
            float full_time;    /* +0x2c */
            uint8_t full;       /* +0x30 */
            Obj *high_target;   /* +0x34: triggered every frame the meter is at 3/4 or more */
        } helms_deep;
        struct {                /* ClGradualBurnService */
            Obj *actor;         /* +0x14 */
        } gradual_burn;
        struct {                /* ClHeatHazeService (renderer data, passed on) */
            uint32_t v[5];      /* +0x14 .. +0x24 */
        } heat_haze;
        struct {                /* ClSparksService */
            Obj *actor;         /* +0x14: whose weapon (NULL: at `pos` with the given ids) */
            float pos[4];       /* +0x18: the point the blade is nearest to */
            int32_t particle;   /* +0x28: -1 = the weapon's */
            int32_t sound[3];   /* +0x2c: -1 = the weapon's; the 2nd / 3rd are picked at random */
        } sparks;
        struct {                /* ClLightGlowService (renderer data, passed on) */
            const void *light;  /* +0x14 */
            uint32_t v[5];      /* +0x18 .. +0x28 */
            uint8_t flag;       /* +0x2c */
        } light_glow;
        struct {                /* Weapon2WorldCollisionService (Xbox offsets) */
            Obj *weapon;        /* +0x14: the swung weapon (NULL: the attacker itself) */
            int32_t damage;     /* +0x18 */
            int32_t kind;       /* +0x1c: the damage kind */
            float radius;       /* +0x20: test 3's sphere */
            int32_t test;       /* +0x24: 2 / 4 the blade's middle, 3 a sphere at the origin */
            int32_t hit_count;  /* +0x28 */
            Obj *hits[8];       /* +0x2c: hit already (a slot is cleared when an OBB test misses) */
            uint32_t type_mask; /* +0x4c: object types the swing may hit */
            int32_t w50;        /* +0x50 (cleared, not read) */
            uint32_t trail_colour; /* +0x54: passed to the weapon trail (0 = the weapon's own) */
            float trail_length; /* +0x58 */
        } weapon2world;
        struct {                /* ClContainerService (Xbox offsets) */
            int32_t count;      /* +0x14 */
            Obj *props[8];      /* +0x18: the props riding on the master */
        } container;
        uint8_t raw[0x8c];
    } u;
};

#define REQ_TYPE(r)     ((r)->b0 & 0x3F)
#define REQ_DEAD(r)     ((r)->b0 & 0x40)
#define REQ_ALLOC(r)    ((r)->b0 & 0x80)
#define REQ_DIECOND(r)  (((r)->b1 >> 1) & 7)

typedef struct Service Service;
struct Service {
    Request *head;              /* +0x00 */
    int16_t count;              /* +0x08 */
    Request *cursor;            /* +0x0c */
    void (*handle)(Service *s, Request *r);   /* vtable +0x08 HandleRequest */
    const char *name;
};

#define SERVICE_SLOTS 0x28      /* services[1 .. 0x27] are used */
#define REQUEST_POOL  0x500

enum { SVC_TIMER = 1, SVC_THROW = 2, SVC_RANGE = 3, SVC_DIR = 4, SVC_DEATH = 5, SVC_BRAIN_FOLLOW = 6,
       SVC_PATHFIND = 7, SVC_BRAIN_GOTO = 8, SVC_FACE_LAST_DETECTED = 9, SVC_BRAIN_ANIM = 0x0a,
       SVC_MAINTAIN_ANIM = 0x0b, SVC_DETECT_TARGET = 0x0c, SVC_COMP_MOTION = 0x0e, SVC_COMP_ROTATION = 0x0f, SVC_MOVE_TO = 0x10, SVC_ROTATE_TO = 0x11, SVC_SHAKE = 0x12, SVC_FOLLOW = 0x13, SVC_FACEZ = 0x16,
       SVC_CAMERA2WORLD = 0x0d, SVC_OBJ2WORLD = 0x18, SVC_LOS = 0x1b, SVC_BRAIN2WORLD = 0x1a,
       SVC_DAMAGE = 0x1d, SVC_RADIUS_DAMAGE = 0x24, SVC_HELMS_DEEP_DAMAGE = 0x26, SVC_GRADUAL_BURN = 0x27,
       SVC_JOSTLE = 0x22, SVC_WOBBLE = 0x23, SVC_ALPHA_FADE = 0x1c, SVC_COUNTDOWN = 0x25,
       SVC_OBJ2PATHROOM = 0x17, SVC_HEAT_HAZE = 0x1f, SVC_SPARKS = 0x20, SVC_LIGHT_GLOW = 0x21,
       SVC_WEAPON2WORLD = 0x19, SVC_CONTAINER = 0x1e };   /* request types (= service slot) */

typedef struct {
    Request pool[REQUEST_POOL];
    int next_free;              /* +0x32000 */
    float dt;                   /* +0x32004: HandleServices' delta */
    Service *services[SERVICE_SLOTS];  /* +0x32008 */
} ServiceManager;

extern ServiceManager services;
extern float clock_mission_delta_sec;   /* ClClock::smMissionDeltaSec */

void services_init(void);       /* the ServiceManager constructor, then services_allocate */
void services_allocate(void);   /* allocateServices (the ported services): every level start */
void services_reset(void);      /* ServiceManager::Reset */
void services_handle(float dt); /* ServiceManager::HandleServices */
void services_kill_owned_by(Obj *o, int even_timers);
Request *service_new_request(Service *s);
int request_is_dead(Request *r, float dt);

Request *timer_create(Obj *master, int trigger, float seconds, int timer_type);
Request *countdown_create(Obj *master, Obj *target, float seconds, int once);
void countdown_pause(Obj *master, int paused);

/* MoveToInTimeService (PS2 0x148d20-0x1494f0): move master to a point / an object over
 * `seconds`; die condition and trigger number as in the original */
Request *move_to_point_create(float x, float y, float z, Obj *master, float seconds,
                              int easing, int die_cond, int trigger);
Request *move_to_obj_create(Obj *target, Obj *master, float seconds, int easing, int die_cond,
                            int trigger);
void move_to_handle(Service *s, Request *r);

/* RotateToInTimeService (PS2 0x147dc0-0x1485a0): turn master to `target` (x, y, z, w) angles
 * over `seconds`, the shorter way round */
Request *rotate_to_create(const float target[4], Obj *master, float seconds, int easing,
                          int die_cond, int trigger);
void rotate_to_handle(Service *s, Request *r);

/* FollowService (PS2 0x148920-0x148ce0): move master towards target with acceleration /
 * braking, up to max_speed, stopping `range` away; lifetime as for die condition 1 */
Request *follow_create(Obj *target, float accel, float max_speed, float range, Obj *master,
                       float lifetime, int die_cond, int trigger);
void follow_handle(Service *s, Request *r);

/* ComponentMotionService (PS2 0x149530): position += velocity * dt, velocity += accel * dt,
 * speed capped at max_speed */
void comp_motion_handle(Service *s, Request *r);

/* ComponentRotationService (PS2 0x1485e0-0x1488e0): angular velocity += accel * dt, capped,
 * then rotation += velocity * dt (same request layout as ComponentMotion) */
void comp_rotation_handle(Service *s, Request *r);
Request *comp_rotation_create(const float vel[4], const float accel[4], float max_speed,
                              Obj *master, float lifetime, int die_cond, int trigger);

/* MotionManager (PS2 0x141f60-0x142df0; script objects +0x120): the object's front end to
 * the motion services. Ported: SetMaster, Update, Move, Bump, StopMovement, StopAll. */
typedef struct MotionManager {
    float prev_pos[4];          /* +0x00: last frame's position */
    float pos[4];               /* +0x10 */
    float rot[4];               /* +0x20 */
    Request *move;              /* +0x30: the movement request */
    Request *heading;           /* +0x34: the heading request */
    Obj *master;                /* +0x38 */
} MotionManager;

/* In the original the manager sits inside its object (CActor +0x130, script objects PS2 +0x120),
 * so the object's "previous position" words ARE the manager's: Obj.prev_pos (PS2 +0x130 / Xbox
 * +0x140) is mm->pos and Obj.prev_pos2 (PS2 +0x120 / Xbox +0x130) is mm->prev_pos. The port keeps
 * them apart, so every write to one side copies to the other (the collision services, the AI
 * and the brain read Obj.prev_pos: without this the hero's sweep ran from the level start). */
static inline void motion_sync_to_obj(MotionManager *mm)
{
    Obj *o = mm->master;
    if (!o || o->motion != mm) return;
    o->prev_pos = (Vec3){ mm->pos[0], mm->pos[1], mm->pos[2] };
    o->prev_pos2 = (Vec3){ mm->prev_pos[0], mm->prev_pos[1], mm->prev_pos[2] };
}
static inline void motion_sync_from_obj(Obj *o)
{
    MotionManager *mm = o->motion;
    if (!mm || mm->master != o) return;
    mm->pos[0] = o->prev_pos.x; mm->pos[1] = o->prev_pos.y; mm->pos[2] = o->prev_pos.z;
    mm->prev_pos[0] = o->prev_pos2.x; mm->prev_pos[1] = o->prev_pos2.y; mm->prev_pos[2] = o->prev_pos2.z;
}

/* ShakeService (PS2 0x146100-0x1466c0) */
Request *shake_create(float amplitude, Obj *master, float seconds, int die_cond, int trigger);
void shake_handle(Service *s, Request *r);
Request *motion_shake(MotionManager *mm, float amplitude, float seconds, int trigger);

/* JostleService (PS2 0x1470f0-0x147d80): a 0.25 s push and rock */
void jostle_handle(Service *s, Request *r);
Request *motion_jostle(MotionManager *mm, const float dir[4], float amount, int trigger);

/* WobbleService (PS2 0x146700-0x1470b0) */
void wobble_handle(Service *s, Request *r);
Request *motion_wobble(MotionManager *mm, const float dir[4], float degrees, float seconds,
                       int trigger);

/* MotionManager heading locks (PS2 0x142750-0x1428c0; act only on a FaceZ heading request) */
void motion_lock_heading(MotionManager *mm);
void motion_lock_heading_to(MotionManager *mm, float heading);
void motion_unlock_heading(MotionManager *mm);

/* ClAlphaFadeService (PS2 0x240b80-0x240dd0): fade master's alpha from `start` at `rate`
 * per second for `seconds`, then trigger it */
Request *alpha_fade_create(Obj *master, float start, float rate, float seconds, int trigger);
void alpha_fade_handle(Service *s, Request *r);

/* ---- ThrowMotionService (PS2 0x142e00-0x143500, MotionManager::Throw 0x142600) -----------
 * A thrown object (CActor::Struck / StruckByExplosion, the Throw binding): its path point
 * moves with velocity + acceleration, its model spins (spin velocity + acceleration) and the
 * object sits at the path point plus the spun vector (0, 0, -3), minus (0, 0, -3). */
void throw_handle(Service *s, Request *r);
Request *throw_create(const float vel[4], const float accel[4], const float spin[4],
                      const float spin_accel[4], Obj *master, float seconds, int die_cond,
                      float max_speed, int trigger);
Request *motion_throw(MotionManager *mm, const float vel[4], const float accel[4],
                      const float spin[4], const float spin_accel[4], float seconds);

/* ---- FaceZService (PS2 0x143c10-0x1459e0, MotionManager::FaceZ 0x1428c0 / Stab 0x1427f0) ---
 * Turns the master about Z towards a point (or, for the player, the left stick / a locked
 * target / the sword stab's target) with acceleration and a speed limit. */
void facez_handle(Service *s, Request *r);
Request *facez_create(const float *point, float accel, float max_speed, Obj *master,
                      float seconds, int die_cond, int trigger);
Request *motion_facez(MotionManager *mm, const float *point, float max_speed, float accel,
                      int trigger);
void motion_stab(MotionManager *mm);
void facez_stab(Request *r);                     /* FaceZSReq::Stab */
void facez_lock_to_target(Request *r, int how);  /* FaceZSReq::LockToTarget */
void get_stab_pos(const Obj *target, const Obj *attacker, float stab[4], float sword[4]);

/* ClPlayer / ClBard / ClGameConfig state the heading code reads (ClPlayer is not ported
 * yet: the player code fills these in; the player actor itself is world.player) */
typedef struct {
    struct Brain *brain;        /* smpPlayerBrain (its +0x98 target) */
    float camera_heading;       /* smpPlayerCamera +0x60 */
    float last_camera_heading;  /* smLastCameraHeading */
    uint8_t use_last_camera_heading; /* smUseLastCameraHeading */
    float stick_magnitude;      /* smLeftStickMagnitude */
    float stick_angle;          /* smLeftStickAngle */
    uint8_t paused;             /* mPausePlayer */
    uint8_t ranged_lock;        /* mRangedLock */
    float last_dt;              /* smLastDt (1/60 at start) */
    Obj *closest_enemy;         /* spClosestEnemy */
    float min_enemy_dist;       /* sMinEnemyDist (10000 at start) */
    Obj *lock_target1;          /* the player actor's +0x4b8 (LockToTarget 1) */
    Obj *lock_target3;          /* the player actor's +0x4bc (LockToTarget 3) */
    uint8_t bard_blocks;        /* !ClBard::playerCanTrigger (a bard sequence holds the stick) */
    int hero;                   /* ClGameConfig::getHero */
    uint8_t true_world_col;     /* smPlayerTrueWorldCol: PathFind ignores walls 2 tiles from the goal */
    uint8_t immovable;          /* Xbox 0x43b1d1: the player actor's mass counts as 10000 */
} PlayerState;
extern PlayerState player_state;

/* FaceZSReq statics (the sword stab) and gForcedPosition / gForcedFacing */
typedef struct {
    float t;                    /* stabT */
    float pos[4];               /* stabPos: where the attacker ends up */
    float start[4];             /* stabStartPos */
    float sword[4];             /* swordTargetPos */
    uint8_t target_down;        /* targetDown */
} StabState;
extern StabState stab_state;
extern float forced_position[4];   /* (0, 0, 0, 1) = none */
extern float forced_facing;

/* CAnimObj parts that live in the animation player (ClNoamController), filled in by the
 * animation code; NULL = the object has no animation controller */
typedef struct {
    int (*get_model_orientation)(Obj *o, float out[4]);  /* 0 = no controller (out untouched) */
    void (*set_model_orientation)(Obj *o, const float v[4]);
    void (*set_facing)(Obj *o, float heading);  /* ClNoamController::SetFacing (possessed) */
    int (*time_left)(Obj *o);   /* CAnimObj::GetTimeLeftInMostRecentAnimation (ms) */
    int (*total_time)(Obj *o);  /* CAnimObj::GetTotalTimeInMostRecentAnimation (ms) */
} AnimHooks;
extern float anim_total_trans; /* gAnimTotalTrans (10): how far one movement animation carries */
extern AnimHooks anim_hooks;
void anim_set_facing(Obj *o, float heading);    /* CAnimObj::SetFacing (vtable +0xd8) */

/* MessageManager::StruckByWeapon: a deferred message 3 */
void msg_struck_by_weapon(Obj *target, Obj *weapon, Obj *attacker, const float pos[4],
                          const float dir[4], int damage, int kind, int i40, int b44);

/* ---- BrainFollowService (PS2 0x1316c0-0x131a30) -------------------------------------------
 * Each frame tells a following brain how far its leader is (messages 0x20 / 0x22 / 0x23 /
 * 0x24) and sends input 0x37 when the leader is too far from the brain's target. */
void brain_follow_handle(Service *s, Request *r);
Request *brain_follow_create(struct Brain *b, int die_cond);

/* ---- the brain services (ai_services.c; PS2 0x12f0c0-0x133a30) ---------------------------
 * Range (3), Dir (4), Death (5): once a frame tell the brain how far / which side / whether
 * alive its target is; DetectTarget (0xc) does nothing; BrainAnim (0xa) / BrainMaintainAnimState
 * (0xb) keep an animation going for a time; FaceLastDetected (9) waits until the body faces a
 * point; BrainGoto (8) walks the body to a point or an object; PathFind (7) finds its route
 * through the path rooms. */
void ai_services_register(void);

/* the collision services (coll_services.c) */
extern Service coll_services[0x1c];
void coll_services_register(void);
Request *obj2world_create(Obj *o, uint32_t type_mask, int die_cond);  /* 0x13f020 */
Request *los_create(Obj *actor, Obj *target);                        /* 0x13a0d0 */
void obj2world_handle(Service *s, Request *r);
void los_handle(Service *s, Request *r);
Request *brain2world_create(Obj *actor, const float dir[4], uint32_t flags, Obj *other); /* 0x13bbd0 */
void brain2world_handle(Service *s, Request *r);

/* the damage services (damage_services.c); what they need from unported systems */
typedef struct {
    void (*take_damage)(Obj *o, int amount, int kind);   /* ClGameObj vtable +0xac (Xbox +0xa8) */
    void (*update_gradual_burn)(Obj *actor);             /* CActor::updateGradualBurn */
    int (*meter_now)(void);     /* ClHud::get17TopMeterCurr (Xbox 0x4a79b8) */
    int (*meter_max)(void);     /* ClHud::get17TopMeterMax (0x4a7e3c) */
    void (*meter_set)(int cur); /* ClHud::set17TopMeterCurr (0xcc890; ObjectDie) */
    int (*bard_playing)(void);  /* ClBard::isPlaying (a voice with state 3) */
    int (*clock_paused)(void);  /* ClClock::smFrozen || smSlow || smDevSlow */
} DamageHooks;
extern DamageHooks damage_hooks;   /* NULL entries: no damage, no meter (0 of 1), never paused */
extern Service damage_services[0x28];
void damage_services_register(void);

/* ---- the effect services (fx_services.c) ---- */
typedef struct {
    /* ClHeatHazeService: the renderer's heat haze at the master (Xbox 0x200b0) */
    void (*heat_haze)(const float pos[3], const uint32_t v[5]);
    /* ClLightGlowService: the renderer's glow list (0x23820, 10 entries a frame) */
    void (*light_glow)(const void *light, const uint32_t v[5], uint8_t flag);
    /* the spark effect (NULL: pfx_generate(id, pos, 0, -1)) */
    void (*particle)(int32_t id, const float pos[4]);
    /* ClGameSound::playSfx(id, volume, pitch, pos, falloff, 0, 0) (0xc3b90) */
    void (*play_sfx)(int32_t id, float volume, float pitch, const float pos[4], float falloff);
    int (*rand)(void);  /* the C library's rand (NULL: 0) */
} FxHooks;
extern FxHooks fx_hooks;
extern Service fx_services[0x28];
void fx_services_register(void);

/* ---- Weapon2WorldCollisionService (0x19) and ClContainerService (0x1e), weapon_services.c ----
 * A weapon swing tested against the objects each frame (StruckByWeapon / YourWeaponCollided,
 * sparks and blood on characters), and props carried along by an object. Neither gets
 * requests from the shipped levels (see weapon_services.c). Slots 0x14 (FaceService) and 0x15
 * (MoveForwardService) are constructed by the Xbox's ServiceManager but nothing ever files a
 * request with them, so they are not ported. */
typedef struct {
    /* ClWeaponTrail::update (0x24500)(weapon, colour, length, -1): every frame of an on-screen
     * swing (colour: r | g << 8 | b << 16 | a << 24 from WeaponCollisionOn, 0 = the record's) */
    void (*trail)(Obj *weapon, uint32_t colour, float length);
    void (*droplet)(float x, float y, float size);      /* ClWorldWater::addDroplet 0x4a470 */
    /* ClParticleManager::generateParticle(id, pos, dir, -1) 0x8e470; NULL = pfx_generate */
    void (*particle)(int32_t id, const float pos[4], const float dir[4]);
    /* the struck character's reactions: CActor 0x82eb0 (sparks) and 0x83000 (blood, last 0) -
     * the same calls as projectile_hooks.hit_spark / hit_blood */
    void (*hit_spark)(Obj *actor, const float away[4], const float pos[4], Obj *attacker, Obj *weapon,
                      int kind, int damage);
    void (*hit_blood)(Obj *actor, const float away[4], const float pos[4], Obj *attacker, Obj *weapon,
                      int kind, int damage, int flag);
    /* the figure's world-to-box matrix of animation box `box` (ClNoamController::
     * getWorldToOBBMatrix 0x26660: figure +0x5dc + box x 0x80 + 0x40, 16 floats; the figure
     * fills them when it poses, 0x28c30). NULL = no boxes (OBB tests never hit) */
    const float *(*obb_matrix)(Obj *target, int box);
} W2wHooks;
extern W2wHooks w2w_hooks;
extern Service weapon_services[0x28];
extern Obj *player_force_obb[5];        /* ClPlayer::smForceWeaponObbTestList (0x43b0e8) */
extern int w2w_allies_hittable;         /* gAlliesHittable (0x43bac0) */
void weapon_services_register(void);
void weapon_services_bindings_install(void);   /* WeaponCollisionOn (49), RegisterContainerService (210) */
/* EventManager::EventWeaponCollisionOn's request (0xba020); die = the die condition */
Request *weapon2world_create(Obj *attacker, Obj *weapon, int32_t damage, int32_t kind, float radius,
                             int32_t test, uint32_t trail_colour, float trail_length, int die);
void weapon2world_handle(Service *s, Request *r);                                  /* 0xbe0d0 */
Request *container_create(Obj *owner, int n, Obj *const *props);                   /* 0xb8670 */
void container_handle(Service *s, Request *r);                                     /* 0xb87a0 */
/* BoundingInfo::setObjectAligned (0x6ba00) from an animation box's record; D3DXVec4Transform (0xff200) and
 * D3DXVec3TransformNormal (0xff1bb) in the SSE's order */
struct BoundingInfo;
void w2w_bound_from_box(struct BoundingInfo *b, float *radius_xy, const uint8_t *box);
void w2w_vec4_transform(const float m[4][4], const float v[4], float out[4]);
void w2w_transform_normal(const float m[4][4], const float v[4], float out[3]);
void w2w_matrix_inverse(float a[4][4]);                                            /* 0xb8370 */
/* Jostle, Wobble, HeatHaze, CreateTimerTrigger, RotTo, GiveExperience, AddToMaxExperience
 * (svc_bindings.c) */
void svc_bindings_install(void);
/* the actor / object field commands (actor_bindings.c) */
void actor_bindings_install(void);
int actor_get_max_health(const Obj *o);   /* CActor::GetMaxHealth 0x82670 (actor_bindings.c) */
Request *heat_haze_create(Obj *master, const uint32_t v[5]);                       /* 0xbf000 */
Request *sparks_create(Obj *master, Obj *actor, const float pos[4], int32_t particle,
                       const int32_t sound[3]);                                    /* 0xbf1f0 */
Request *light_glow_create(Obj *master, const void *light, const uint32_t v[5], uint8_t flag);   /* 0xbf650 */
void heat_haze_handle(Service *s, Request *r);                                     /* 0xbf160 */
void sparks_handle(Service *s, Request *r);                                        /* 0xbf260 */
void light_glow_handle(Service *s, Request *r);                                    /* 0xbf6a0 */
Request *damage_create(Obj *other, Obj *master, int32_t rate, int32_t kind, int32_t decay);
extern float damage_hero_box_scale;   /* (the port's) a damage box's damage to the heroes times this (level.c) */
Request *radius_damage_create(Obj *master, Obj *target, int32_t radius, int32_t amount, int32_t kind,
                              int outside);
void radius_damage_end(Obj *master, Obj *target);
Request *helms_deep_damage_create(Obj *master, float f18, uint32_t u1c, Obj *o20, Obj *full_target,
                                  float delay, Obj *high_target);
void helms_deep_damage_detection(int on);
Request *gradual_burn_create(Obj *master, Obj *actor);
void damage_handle(Service *s, Request *r);
void radius_damage_handle(Service *s, Request *r);
void helms_deep_damage_handle(Service *s, Request *r);
void gradual_burn_handle(Service *s, Request *r);

Request *obj2pathroom_create(Obj *o, int die_cond);                  /* PS2 0x139a50 */
void obj2pathroom_handle(Service *s, Request *r);
/* Obj2Pathroom's links to systems not ported yet (set by their code; NULL = none) */
typedef struct {
    /* the actor's current motion (CActor Xbox +0x160): its scale (+0x0c) and velocity (+0x14);
     * 0 = none (then no cliff check) */
    int (*current_motion)(Obj *o, float *scale, float vel[4]);
    /* Cliffed on an actor whose +0x4bc is the player: the player camera's event 6 (Xbox 0x99ab0) */
    void (*cliff_camera)(Obj *o);
} CollHooks;
extern CollHooks coll_hooks;
Request *ai_brain_request(int type, struct Brain *b, int die_cond);   /* Range/Dir/Death/DetectTarget */
Request *face_last_detected_create(struct Brain *b, const float point[4], int die_cond, int trigger);
Request *brain_goto_point_create(float stop_dist, struct Brain *b, const float point[4], int walk,
                                 int pathfind, int die_cond, int trigger, int strafe, int snap);
Request *brain_goto_obj_create(float stop_dist, struct Brain *b, Obj *target, int walk, int pathfind,
                               int die_cond, int trigger, int strafe, int snap);
void range_handle(Service *s, Request *r);
void dir_handle(Service *s, Request *r);
void death_handle(Service *s, Request *r);
void brain_anim_handle(Service *s, Request *r);
void maintain_anim_handle(Service *s, Request *r);
void face_last_detected_handle(Service *s, Request *r);
void brain_goto_handle(Service *s, Request *r);
void pathfind_handle(Service *s, Request *r);
extern Service brain_ai_services[0x0d];   /* the AI slots 3 .. 0xc */

void motion_set_master(MotionManager *mm, Obj *master);
void motion_update(MotionManager *mm);
Request *motion_move(MotionManager *mm, const float vel[4], const float accel[4], float seconds,
                     int trigger);
Request *motion_bump(MotionManager *mm, const float vel[4], float seconds);
void motion_stop_movement(MotionManager *mm);
void motion_stop_all(MotionManager *mm);

#endif
