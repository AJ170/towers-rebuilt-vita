/* Projectiles: arrows, thrown axes and spears, lava bombs, siege rocks in flight
 * (ClProjectileObj / ClProjectileManager).
 *
 * Replaces (PS2 / Xbox): ClProjectileObj ctor 0x2191a0 / 0xd6380, setup (target point) 0x218950 /
 * 0xd9460, updateLaunchedPosition 0x214640 / 0xd6530, SetAlpha 0x209370 / 0xd6500,
 * isPermanentObject 0x212720 / 0xd5030, UpdateBoundingInfo 0x219130 / 0xd4cc0;
 * ClProjectileManager initialize 0x21a900 / 0xd4100, addToFreePool 0x21a8a0 / 0xd4140,
 * requestProjectile 0x2196f0 / 0xd4330 (with the removal the PS2 inlines, Xbox 0xd4260),
 * killAllProjectiles 0x2192f0 / 0xd43b0, update 0x21a630 / 0xd43e0, the asset getters
 * 0xd4080-0xd40e0; Update (Xbox 0xdb150) with the end of the flight (0xd5820),
 * updateDeflectedPosition (0xd50d0), checkDeflectedCollision (0xd6b40), the deflection (0xd5a40),
 * checkLaunchedCollision (0xdad20), handleLaunchedCollision (0xda180: the world, characters
 * and props, with the glance off a blocker 0xd5d90 and its sparks, CActor 0x80690), the
 * release / unstick helpers (0xd5960 / 0xd59e0); configureProjectile 0x219990 / 0xd4180,
 * fireProjectile 0x21a540 / 0xd4460, fireProjectileAtFromActor 0x21a3f0 / 0xd4500,
 * fireProjectileAtWithActor 0x21a0b0 / 0xd46a0; the timed setup (Xbox 0xd99b0, with 0xd6130)
 * and fireProjectileAtWithBlast 0x21a250 / 0xd45d0; the explosive impacts 0xda110 (0xd7530,
 * 0xd9f10, 0xd5780, 0xd5750). The port follows the Xbox.
 *
 * After the flight (state 2, "deflected", from the end of the flight or a bounce off the world)
 * the tail (+0x408) and the tip (+0x428) fall on their own velocities (+0x448 / +0x458) with a
 * rigid stick LENGTH long between them; each end bounces off the world along the mirror
 * direction (+0x488) of where it came from (+0x478) about the surface normal (+0x468), slowed
 * by the record's DAMPEN off floors; slower than 2.5 on a floor it rests (state 1) for one more
 * second. A triangle with the +0x4d bit holds a launched one where it hits.
 *
 * Flight (state 0, "launched"): setup takes the start, an aim point (or none: then the record's
 * RANGE along the direction, 4 lower) and a velocity; the speed is the velocity's length, the
 * flight time distance / speed, and unless the velocity has a height of its own the upward speed
 * is whatever brings the projectile down on the aim point under the record's GRAVITY (the
 * player's thrown weapons 0xd-0x17 aim along the flat line instead when the flight takes over
 * C seconds). Each frame the flat position moves speed x dt along the start-aim line, the height
 * is start + vz t - g t^2 / 2, and the model matrix (+0x4e0) is pitched along the path and
 * turned to the heading; the tip (+0x428) is LENGTH ahead along it, the velocity
 * (pos - last pos) / dt.
 */
#ifndef LOTR_PROJECTILE_H
#define LOTR_PROJECTILE_H

#include "object.h"
#include "gamedb.h"

#include <stdint.h>

struct CollArg;

enum { PROJ_LAUNCHED = 0, PROJ_STOPPED = 1, PROJ_DEFLECTED = 2, PROJ_STUCK = 3 };

typedef struct {
    Obj obj;                    /* the CAnimObj part (ClGameObj type 0x11) */
    int32_t type;               /* +0x3d0: PROJECTILE_TYPE (-1 = none) */
    int32_t state;              /* +0x3d4 */
    int32_t fly_type;           /* +0x3d8: the record's FLY_TYPE (2 = deflects) */
    const ProjectileRecord *rec;/* +0x3dc */
    float time;                 /* +0x3e0: seconds of flight */
    uint8_t done;               /* +0x3e4: the manager takes it back */
    float start[4];             /* +0x3e8 */
    float target[4];            /* +0x3f8: the aim point */
    float pos[4];               /* +0x408 */
    float prev[4];              /* +0x418: last frame's position */
    float tip[4];               /* +0x428: LENGTH ahead along the model */
    float prev_tip[4];          /* +0x438 */
    float vel[4];               /* +0x448 */
    float vel0[4];              /* +0x458: the velocity setup was given (deflected: the tip's) */
    float hit_normal[4];        /* +0x468: the normal of the last surface hit */
    float in_dir[4];            /* +0x478: the unit direction it came in from (reversed) */
    float reflect[4];           /* +0x488: in_dir mirrored about hit_normal */
    float range;                /* +0x498: the record's RANGE */
    float length;               /* +0x49c: LENGTH */
    float gravity;              /* +0x4a0: GRAVITY */
    float dampen[3];            /* +0x4a4: INITIAL / TIP / TAIL_DAMPEN */
    float f4b0;                 /* +0x4b0 */
    float speed;                /* +0x4b4 */
    float vz;                   /* +0x4b8: the upward speed at the start */
    float last_z;               /* +0x4bc */
    float last_dist;            /* +0x4c0 */
    float flight_time;          /* +0x4c4 */
    float lifetime;             /* +0x4c8: MAX_LIFETIME */
    float alpha;                /* +0x4cc */
    float pitch;                /* +0x4d0 */
    Obj *carried;               /* +0x4d4: an actor carried along (fireProjectileAtWithActor) */
    struct CollObj *owner_coll; /* +0x4d8: left out of its collision queries */
    Obj *target_actor;          /* +0x4dc: the actor it was fired at */
    float orient[4][4];         /* +0x4e0: the model matrix (no position) */
    int32_t particle;           /* +0x520: its flight particle */
    float shake[4];             /* +0x524 (ClProjectileManager::smShakeParams) */
    uint8_t shake_b[4];         /* +0x534 */
    uint8_t blocked;            /* +0x538 (PS2 +0x548): it glanced off a blocking character (ClProjectileObj::block);
                                 * a second block stops its spin */
    uint8_t charged;            /* +0x539: setIsCharged */
    uint8_t f53a;               /* +0x53a: cleared by setup; a charged player's shot with it set is not
                                 * blocked, and kills the game object it hits */
    float blast_throw[6];       /* +0x53c: BlastThrowParams for its blast */
    int32_t assets[4];          /* +0x554: mesh, anim, texture, static mesh of its type */
    float local[4][4];          /* +0x570: its place on the bone it sticks to */
    uint8_t f5b0;               /* +0x5b0: fireProjectileAtWithBlast's last flag: a type-4 explosion then
                                 * shows one particle (0x84) turned back toward the start instead of three */
    float spin_rate;            /* +0x5b4 */
    float age;                  /* +0x5b8: seconds since setup (fades and ends at MAX_LIFETIME) */
    float still_time;           /* +0x5bc: seconds within 3 of still_pos */
    float still_pos[4];         /* +0x5c0 */
} ProjectileObj;

#define PROJ_TYPES 0x1b
#define PROJ_POOL  0x40

typedef struct {
    ProjectileObj *obj;         /* ClListElement +0x0c */
    float time;                 /* +0x10: when it was fired (the oldest goes first) */
} ProjElem;

typedef struct {
    ProjElem elem[PROJ_POOL];
    int active[PROJ_POOL], nactive;     /* smProjectileList (Xbox 0x4acf58 / head 0x4acf5c) */
    int free_[PROJ_POOL], nfree;        /* smProjectilePool (0x4acf44) */
    int nelem;
    int32_t num_projectiles;            /* smNumProjectiles (0x4ace54) */
    float elapsed;                      /* smElapsedTime (0x4acde4) */
    int32_t asset[4][PROJ_TYPES];       /* the asset tables (0x4acd78 / 0x4acde8 / 0x4ace58 / 0x4acec8) */
} ProjManager;

extern ProjManager proj_manager;
extern float proj_two_pi;       /* Xbox 0x4acf84 (2 pi, set at start-up) */
extern float proj_spin_scale;   /* Xbox 0x4acf70 */
extern int proj_player_hittable;    /* Xbox 0x1bb2a4 (1 = shots hit the player) */
extern uint8_t proj_thrown_damage;  /* Xbox 0x43b191 */
extern uint32_t proj_crt_seed;      /* the CRT rand() seed (Xbox per-thread data +0x14) */
typedef struct { float v[4]; uint8_t b[4]; } ProjShakeParams;   /* +0x13: on */
extern ProjShakeParams proj_shake_params;   /* ClProjectileManager::smShakeParams (Xbox 0x4acd40) */

typedef struct {
    void (*destroy_particle)(int32_t id, int now);      /* ClParticleManager 0x8e1b0 */
    /* MessageManager::ProjectileLanded (0xc7160): the shooter hears where an oil bag (type 10, 0xd5050) fell */
    void (*landed)(Obj *shooter, const float pos[3]);
    void (*scene_unregister)(ProjectileObj *p);         /* ClSceneRegistration 0x430a0 */
    void (*scene_tick)(ProjectileObj *p);               /* 0x42f40 */
    int (*sector_active)(ProjectileObj *p);             /* ClWorld 0x434b0 of its sector */
    void (*detach)(Obj *parent, ProjectileObj *p);      /* CAnimObj::detachFromBone 0x860c0 */
    void (*init)(ProjectileObj *p);                     /* vtable +0x00 (Init 0xd4d40) */
    /* ---- Update and the collisions */
    void (*update_bounds)(ProjectileObj *p);            /* UpdateBoundingInfo 0xd4cc0 (SetPosition's) */
    void (*particle_follow)(ProjectileObj *p);          /* Update's tail: the flight particle follows */
    /* the player's shot: the weapon trail (0x247f0) with this colour and twist */
    void (*trail)(ProjectileObj *p, uint32_t colour, float twist);
    int (*has_ability)(int id);                         /* 0x99a90 (ability 0x27) */
    int (*hero)(void);                                  /* 0xd2310 */
    /* the actor it was fired at, under C seconds from the end: told to react (anim inputs
     * 0x31, and 0x17 when not facing it; Update's state-0 tail) */
    void (*warn_target)(ProjectileObj *p);
    /* a carried actor let go: flags, collidable again, anim input 6 (0xd5960) */
    void (*release)(Obj *carried);
    /* a stuck projectile whose parent holds no bones: 0x93b10(parent, +0x408, +0x418, 0x80) */
    int (*stuck_parent)(Obj *parent);
    /* ---- characters and props hit (handleLaunchedCollision 0xda180) */
    /* the body-part test (0xd9d80 -> 0xd7790): the bone hit or -1, *pos / *dir where; mode 0,
     * 2 charged, 1 a shield; NULL = -1 (no bone hit: the shot glances off) */
    int (*bone_hit)(ProjectileObj *p, Obj *actor, float pos[4], float dir[4], int mode);
    void (*block_point)(Obj *actor, const float tip[4]);   /* CActor +0x480 = the tip */
    void (*knockback)(Obj *actor, Obj *from, float a, float b);   /* 0x809f0(from +0xf0, a, b) */
    void (*stun)(Obj *actor, float time, int particle);   /* 0x83ff0 */
    void (*rumble)(void);                               /* 0x80be0 (the player blocked one) */
    int (*brain_busy)(Obj *body);                       /* the body's +0x355 byte */
    int (*hit_kind)(void);                              /* 0x9bad0: the player's hit kind (NULL = 5) */
    /* the hit reactions on an actor: 0x82eb0 (sparks) and 0x83000 (blood, last 1) */
    void (*hit_spark)(Obj *actor, const float away[4], const float pos[4], Obj *attacker, Obj *weapon,
                      int kind, int damage);
    void (*hit_blood)(Obj *actor, const float away[4], const float pos[4], Obj *attacker, Obj *weapon,
                      int kind, int damage, int flag);
    void (*kill)(Obj *o);                               /* vtable +0x90 */
    /* a charged shot pinning the actor: CActor +0x470 = dir, +0x480 = pos, +0x4ac = 1 */
    void (*pin)(Obj *actor, const float dir[4], const float pos[4]);
    /* ClGameSound::playSfx(id, volume, pitch, pos, -1, 0, 0) 0xc3b90 */
    void (*sound_pitch)(int id, float volume, float pitch, const float pos[4]);
    /* the player's weapon against the actors' bones (checkLaunchedCollision's loop, 0xd7790) */
    void (*bone_hits)(ProjectileObj *p);
    void (*shake_heavy)(void);                          /* type 0x18: camera shake (0x61980) */
    void (*shake)(ProjectileObj *p);                    /* its own shake parameters (0xd6260) */
    /* the impact: particle 0x8e470(id, pos, dir, -1) and sound 0xc3b90(id, 1, 0, pos, -1) */
    void (*particle)(int id, const float pos[4], const float dir[4]);
    void (*sound)(int id, const float pos[4]);
    /* the explosive types' impact (0xda110) */
    void (*particle_stop)(int32_t id);                  /* the flight particle stops (0x8e190 + 0x8e700) */
    void (*rumble_near)(ProjectileObj *p);              /* type 7: the pad shakes near the player (0xd5780) */
    void (*burst_flash)(float v);                       /* type 0x1a: 0xd9dc0(15) */
    void (*sound2d)(int id);                            /* ClGameSound::playSfx(id, 1, 0, 0, 1, 0) 0xc3640 */
    /* ---- firing */
    /* ClParticleManager::generateParticle(id, pos, dir, time) 0x8e470: the flight particle */
    int32_t (*particle_gen)(int id, const float pos[4], const float dir[4], float time);
    /* ClSceneRegistration::registerObject 0x42ed0 + SetSectorIndex(the default sector) */
    void (*scene_register)(ProjectileObj *p);
    /* an actor carried along: anim input 0x2b, not collidable (weapon, movement, world,
     * path rooms) */
    void (*carry)(Obj *actor);
} ProjHooks;
extern ProjHooks proj_hooks;

void proj_construct(ProjectileObj *p);                          /* ctor 0xd6380 */
/* setup(start, aim point or NULL, velocity, type, owner's collision part) 0xd9460 */
void proj_setup(ProjectileObj *p, const float start[4], const float *aim, const float vel[4],
                int type, struct CollObj *owner);
void proj_update_launched(ProjectileObj *p, float dt);         /* 0xd6530 */
void proj_set_alpha(ProjectileObj *p, float a);                /* 0xd6500 */
int proj_is_permanent(const ProjectileObj *p);                 /* 0xd5030 */
void proj_update(ProjectileObj *p, float dt);                  /* Update 0xdb150 (vtable +0x04) */
int proj_end_flight(ProjectileObj *p, const float oldprev[4]); /* 0xd5820: launched -> deflected */
void proj_update_deflected(ProjectileObj *p, float dt);        /* updateDeflectedPosition 0xd50d0 */
void proj_check_deflected(ProjectileObj *p);                   /* checkDeflectedCollision 0xd6b40 */
void proj_deflect(ProjectileObj *p, const float normal[4], float t);   /* 0xd5a40 */
void proj_check_launched(ProjectileObj *p, float dt);          /* checkLaunchedCollision 0xdad20 */
void proj_hit(ProjectileObj *p, struct CollArg *arg, float dt);/* handleLaunchedCollision 0xda180 */
int proj_release(ProjectileObj *p);                            /* 0xd5960 */
int proj_unstick(ProjectileObj *p);                            /* 0xd59e0 */

/* proj_stick.c: the shot against the target's animation boxes and, when it hits, how it stays there
 * (0xd7790): the box or -1; mode 0, 2 charged, 1 a shield; reach = how far along its way */
int proj_body_hit(ProjectileObj *p, Obj *target, float pos[4], float dir[4], int mode, float reach);
void proj_forced_hits(ProjectileObj *p);                       /* 0xdad20's second loop (0xdafa0) */
void proj_handle_message(Obj *o, int type, Msg *m);            /* HandleMessage 0xd4f50 (vtable +0x54) */

void proj_manager_init(void);                                   /* 0xd4100 */
/* CreateProjectile 0xf4800: a level record of type 0x11 - the asset tables and a pooled projectile */
void proj_create_from_record(const uint8_t *record, uint32_t hash);
void proj_add_to_free_pool(ProjectileObj *p);                   /* 0xd4140 */
ProjElem *proj_request(void);                                   /* 0xd4330 */
void proj_remove(ProjElem *e);                                  /* 0xd4260 */
void proj_kill_all(void);                                       /* 0xd43b0 */
void proj_manager_update(float dt);                             /* 0xd43e0 */

extern const ObjClass proj_class;   /* the vtable: Update */
void proj_configure(ProjectileObj *p);                          /* configureProjectile 0xd4180 */
/* fireProjectile(owner, start, velocity, type) 0xd4460 */
int proj_fire(Obj *owner, const float start[4], const float vel[4], int type);
/* fireProjectileAtFromActor(owner, start, aim, velocity, type, charged, target) 0xd4500 */
int proj_fire_from_actor(Obj *owner, const float start[4], const float aim[4], const float vel[4],
                         int type, int charged, Obj *target);
/* fireProjectileAtWithActor(owner, start, aim, velocity, type, actor carried) 0xd46a0 */
int proj_fire_with_actor(Obj *owner, const float start[4], const float aim[4], const float vel[4],
                         int type, Obj *actor);
/* setup with a flight time and gravity instead of a velocity (0xd99b0) */
void proj_setup_timed(ProjectileObj *p, const float start[4], const float aim[4], float time, float g,
                      int type, struct CollObj *owner);
/* fireProjectileAtWithBlast(owner, start, aim, time, gravity, type, flag +0x5b0) 0xd45d0: with
 * smShakeParams and the current BlastThrowParams */
int proj_fire_with_blast(Obj *owner, const float start[4], const float aim[4], float time, float g,
                         int type, int flag);
/* fireProjectileAtWithBlast's volley (Xbox 0xd4790): a grid of n_across x n_up shots
 * (truncated), `width` x `height` wide, across the shot's line (its timed velocity v: v x up and
 * (v x up) x v), each start moved along v by (SfRandf - 0.5) x 3 and aimed at its start + (aim -
 * start); each a proj_fire_with_blast with flag 0. Returns the last shot's result (0 if none). */
/* the last volley's working values, as the Xbox leaves them in its stack frame (for the oracle):
 * the two steps across, the shot's direction, aim - start, the row and shot corners after the
 * loops, the last shot's start and aim, how many shots */
typedef struct { float a[4], b[4], u[4], d[4], row[4], cur[4], s[4], t[4]; int shots; } ProjVolleyTrace;
extern ProjVolleyTrace proj_volley_trace;
int proj_fire_volley(Obj *owner, const float start[4], const float aim[4], float time, float g,
                     float width, float height, float n_across, float n_up, int type);

#endif
