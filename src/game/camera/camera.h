/* The game camera: ClGameCameraObj (the player camera ClPlayer drives), ClCameraModule (one
 * way of placing the camera: a list of constraint solvers run in order), ClCameraTransition
 * (the blend from one module to another), ClCameraShake and ClCameraUtils.
 *
 * Written from the PS2 executable (names) and checked against the Xbox one (the layout and the
 * order of the float operations follow the Xbox; offsets in the comments are the Xbox's).
 * PS2: ClGameCameraObj::update 0x191af0, triggerShake 0x192250, saveCurrentCamera 0x1925a0,
 * restoreSavedCamera 0x1924f0, finishTransition 0x192650, activateCamera 0x192bb0,
 * activatePlayerDeathCamera 0x1938f0, activateFellowshipDeathCamera 0x193160, initialize
 * 0x193ed0; ClCameraModule 0x185080-0x1870a0; ClCameraTransition 0x1b6b20-0x1b6fa0;
 * ClCameraShake 0x28d610-0x28db50; ClConstraintFunctions 0x188c50-0x191530.
 * Xbox: ClGameCameraObj 0x67c60-0x69c00, ClCameraModule 0x60060-0x61460, transition
 * 0x61a40-0x61f90, shake 0x61750-0x61a30, utils 0x62be0-0x62ec0, solvers 0x63230-0x67340.
 */
#ifndef LOTR_CAMERA_H
#define LOTR_CAMERA_H

#include <stdint.h>

struct Obj;

/* ClCameraObj's camera parameters (0x58 bytes; the table saDefaultCameraParams has one set per
 * module type, Xbox 0x19ca48; the script setters ClCameraObj::set* PS2 0x1b6710-0x1b68a0) */
typedef struct CamParams {
    float height;               /* +0x00 setDesiredCameraHeight */
    float target_lead;          /* +0x04 setDesiredTargetLead */
    float fov;                  /* +0x08 setDesiredFOV */
    float radius;               /* +0x0c setCameraRadius */
    float get_behind_lerp;      /* +0x10 */
    float view_target_lerp;     /* +0x14 */
    float height_tolerance;     /* +0x18 setHeightAdjustTolerance */
    float height_lerp;          /* +0x1c setHeightAdjustLerpSpeed */
    float min_follow;           /* +0x20 setMinFollowDistance */
    float max_follow;           /* +0x24 setMaxFollowDistance */
    float stay_close_lerp;      /* +0x28 */
    float stay_back_lerp;       /* +0x2c */
    float obstructed_lerp;      /* +0x30 */
    float shake_master;         /* +0x34 */
    float shake_amp[3];         /* +0x38 setShakeX / Y / Z */
    float shake_frames;         /* +0x44 */
    float shake_frequency;      /* +0x48 */
    float shake_max_frames;     /* +0x4c */
    float frame_height;         /* +0x50 setTargetFrameHeight */
    uint8_t use_fov_for_height; /* +0x54 */
    uint8_t use_enemy_view;     /* +0x55 */
    uint8_t clamp_to_path;      /* +0x56 */
    uint8_t ignore_shakes;      /* +0x57 setIgnoreAllShakes */
} CamParams;

enum { CAM_MODULE_TYPES = 0x16 };
extern const CamParams cam_default_params[CAM_MODULE_TYPES];

/* the module types (CAMERA_MODULE_TYPE; the solvers each runs, from setupConstraints) */
enum {
    CAM_PLAYER = 0,             /* the normal third-person camera */
    CAM_PRISON = 1,
    CAM_BSPLINE = 2,
    CAM_QUAD = 3,
    CAM_ANCHORED = 4,
    CAM_TREAD = 5,
    CAM_DOUBLE_TREAD = 6,
    CAM_ENEMY = 7,
    CAM_QUAD_LOCKED = 8,
    CAM_BSPLINE_LOCKED = 9,
    CAM_DOUBLE_TREAD_TIMED = 10,
    CAM_BATTLE = 0xb,
    CAM_BOSS = 0xc,
    CAM_CLAMPED_BSPLINE = 0xd,
    CAM_TROLL = 0xe,
    CAM_SHARKU = 0xf,
    CAM_BARD = 0x10,
    CAM_CIRCLE_TARGET = 0x11,
    CAM_PLAYER_DEATH = 0x12,
    CAM_HERO = 0x13,
    CAM_FELLOWSHIP_DEATH = 0x14,
    CAM_ARROW = 0x15,
};

/* the solvers (ClConstraintFunctions::solve*; the Xbox function of each in camera.c) */
enum {
    CS_VIEW_TARGET, CS_STAY_BACK, CS_STAY_CLOSE, CS_CAM_HEIGHT, CS_GET_BEHIND, CS_USER_CAMERA,
    CS_WORLD_COLLIDE, CS_UNOBSTRUCTED, CS_FRAME_COMBATANTS, CS_ANCHOR_POSITION, CS_PRISON_LIMITS,
    CS_TARGET_FRAME_HEIGHT, CS_TARGET_FRAME_HEIGHT_NO_FOV, CS_FIRST_PERSON_ENEMY,
    CS_CONSTRAINED_TO_BSPLINE, CS_CONSTRAINED_TO_QUAD, CS_PREVENT_GIMBAL_LOCK, CS_ANCHOR_LOOK_AT,
    CS_TREAD, CS_DOUBLE_TREAD, CS_ENEMY_CAM, CS_VIEW_DIRECTION_HARD_LOCK, CS_DOUBLE_TREAD_TIMED,
    CS_BATTLE_CAM, CS_BOSS_CAM, CS_CLAMPED_TO_BSPLINE, CS_TROLL_CAM, CS_SHARKU_CAM, CS_BARD_CAMERA,
    CS_CIRCLE_TARGET, CS_PLAYER_DEATH, CS_HERO_CAM, CS_FELLOWSHIP_DEATH, CS_ARROW_CAM,
    CS_COUNT
};

struct CamModule;
/* a solver: from the camera's position and look-at point, the constrained ones (out_*);
 * 0 = no change */
typedef int (*CamSolveFn)(const float pos[4], const float target[4], float out_pos[4],
                          float out_target[4], float dt, struct CamModule *m);
extern const CamSolveFn cam_solvers[CS_COUNT];   /* NULL = not ported yet */
extern const uint32_t cam_solver_xbox[CS_COUNT]; /* the Xbox function of each */

/* ClCameraConstraint (8 bytes on the Xbox: +0 0, +4 the solver) */
typedef struct CamConstraint {
    int solver;                 /* CS_*; -1 = none */
} CamConstraint;

struct CameraObj;

/* a path's cubic B-spline (Xbox 0x10c bytes at path +0x204) */
typedef struct CamSpline {
    uint32_t n;                 /* +0x00 points */
    const float (*pts)[4];      /* +0x04 the path's points */
    int32_t k;                  /* +0x08 steps a segment (5) */
    float len[32];              /* +0x0c segment lengths */
    float param[32];            /* +0x8c each segment's start, 0..1 */
    float total;                /* +0x10c */
} CamSpline;

/* ClCameraPath (0x314 bytes): up to 32 points */
typedef struct CamPath {
    float pts[32][4];           /* +0x000 */
    int32_t count;              /* +0x200 */
    CamSpline spline;           /* +0x204 */
} CamPath;

/* ClCameraPlane: a quad's four corners */
typedef struct CamPlane {
    float corner[4][4];
} CamPlane;

/* ClCameraModule (Xbox 0xb08 bytes) */
typedef struct CamModule {
    int type;                   /* +0x000 CAM_* */
    uint8_t b4;                 /* +0x004 */
    uint8_t terminated;         /* +0x005 forceTerminateIfDynamic has run */
    struct CameraObj *owner;    /* +0x008 the script camera this module belongs to (NULL: the
                                 * game camera's own modules) */
    CamParams p;                /* +0x00c */
    CamPlane plane;             /* +0x064 */
    CamPath path[3];            /* +0x0a4, +0x3b8, +0x6cc */
    float anchor[4];            /* +0x9e0 the anchored modules' camera position */
    float anchor_rot[4];        /* +0x9f0 the anchor's Euler angles (PrisonCamLimits) */
    float pos[4];               /* +0xa00 the camera position it last solved */
    float target[4];            /* +0xa10 and the look-at point */
    float a20[4];               /* +0xa20 */
    float centre[4];            /* +0xa30 the point the circle-target camera circles */
    float timer;                /* +0xa40 the dynamic modules' clock */
    float duration;             /* +0xa44 */
    float heading;              /* +0xa48 (the circle-target camera's start heading) */
    float a4c;                  /* +0xa4c */
    float pitch, yaw;           /* +0xa50, +0xa54 ViewDirectionHardLock's direction */
    int32_t sector;             /* +0xa58 */
    int ncons;                  /* +0xa5c */
    int32_t a60, a64;           /* +0xa60 an enemy (script id), +0xa64 */
    struct Obj *enemy;          /* +0xa68 that enemy's object, looked up once */
    int32_t a6c;                /* +0xa6c */
    struct Obj *actor;          /* +0xa70 the hero / fellowship member the module looks at */
    struct Obj *arrow;          /* +0xa74 the arrow camera's arrow (a projectile) */
    CamConstraint cons[16];     /* +0xa78 */
    int32_t af8;                /* +0xaf8 */
    float afc, b00, b04;        /* +0xafc 20, +0xb00 30, +0xb04 12 */
} CamModule;

/* ClCameraTransition (Xbox 0xd8 bytes) */
typedef struct CamTransition {
    int type;                   /* +0x00 0 cut, 1 cosine, 2 linear */
    CamModule *from;            /* +0x04 */
    float from_pos[4];          /* +0x08 */
    float from_target[4];       /* +0x18 */
    CamParams p;                /* +0x28 (the destination's, after a cut) */
    float pos[4];               /* +0x80 the blend */
    float target[4];            /* +0x90 */
    CamModule *to;              /* +0xa0 */
    float to_pos[4];            /* +0xa4 */
    float to_target[4];         /* +0xb4 */
    float fov;                  /* +0xc4 */
    uint8_t active;             /* +0xc8 */
    uint8_t done;               /* +0xc9 */
    float elapsed;              /* +0xcc */
    float duration;             /* +0xd0 */
    int32_t sector;             /* +0xd4 */
} CamTransition;

/* a script camera (ClCameraObj, a CEngineObj): only what the game camera reads */
typedef struct CameraObj {
    struct Obj *obj;            /* the engine object (NULL: a test's stand-in) */
    float pos[4];               /* +0x0f0 its position (from the object when activated) */
    int module_type;            /* +0x3d0 CAMERA_MODULE_TYPE (-1 until set up) */
    int transition;             /* +0x3d4 CAMERA_TRANSITION_TYPE to it */
    int path_type;              /* +0x3d8 CAMERA_PATH_TYPE */
    CamModule module;           /* +0x3e0 */
    float look_at[4];           /* +0xee8 */
    float duration;             /* +0xef8 of the transition */
} CameraObj;

/* ClCameraObj (cameraobj.c): a level's camera object (record type 6; Xbox 0xf00 bytes, a
 * ClGameObj with flag +0x124 bit 15), created by CYoGameData::CreateCamera (Xbox 0xf1470) */
struct Obj *camera_object_create(const uint8_t *record, uint32_t hash);
CameraObj *camera_of(struct Obj *o);           /* NULL unless a camera object */
extern CameraObj *cam_level_start_camera;      /* CYoGameData's (Xbox 0x8d2480) */
void camera_trigger_level_start(void);          /* triggerLevelStartCamera (0xf2670) */
void camera_bindings_install(void);

/* a camera activation waiting for the transition to end (Xbox 12 bytes) */
typedef struct CamQueued {
    CameraObj *cam;             /* +0 */
    int32_t sector;             /* +4 */
    int32_t i8;                 /* +8 */
} CamQueued;

/* ClGameCameraObj (the Xbox's player camera: 0x43b164 points at it) */
typedef struct GameCamera {
    float fov;                  /* +0x000 */
    float fov_want;             /* +0x004 */
    int32_t sector;             /* +0x008 the camera's sector (-1 = unknown) */
    int32_t i0c;                /* +0x00c */
    int32_t bard_sector;        /* +0x010 the cinematic camera's last sector */
    uint8_t bard;               /* +0x014 a cinematic (ClBard) drives the camera */
    CamModule *module;          /* +0x018 the current module */
    int32_t hint;               /* +0x024 setCameraHint */
    /* the screen fader (a ClFader at +0x30) */
    int32_t fade_mode;          /* +0x030 2 normal; the death views set 3 */
    float fade_a;               /* +0x034 */
    float fade_speed;           /* +0x038 */
    uint8_t fade_rgb[4];        /* +0x03c ClFader::setColor */
    float target[4];            /* +0x040 the look-at point */
    float pos[4];               /* +0x050 the camera position (StruckByExplosion reads it) */
    float heading;              /* +0x060 */
    float prev_target[4];       /* +0x064 */
    float prev_pos[4];          /* +0x074 */
    float prev_heading;         /* +0x084 */
    float user_angle;           /* +0x088 the debug camera's turn (hint 7: solveUserCamera) */
    uint8_t dbg8d, dbg8e;       /* +0x08d, +0x08e (debug keys on the PS2) */
    CamTransition trans;        /* +0x0b0 */
    uint8_t b188;               /* +0x188: set when a solve finds `solved` already set; while set,
                                 * `solved` stays 0 (cleared by construct, initialize,
                                 * initialize_from and a cinematic's camera) */
    uint8_t solved;             /* +0x189 */
    uint8_t allow_hero_cam;     /* +0x18a: the hero views are allowed (AllowHeroCam) */
    uint8_t enabled;            /* +0x18b the special views (deaths, heroes) are allowed
                                 * (AllowDeathCam) */
    uint8_t allow_arrow_cam;    /* +0x18c: the arrow-following view is allowed (AllowArrowCam) */
    CamQueued queue[32];        /* +0x190 */
    int32_t nqueued;            /* +0x310 */
    int32_t q314;               /* +0x314 */
    int32_t qread;              /* +0x318 */
    int32_t q31c;               /* +0x31c */
} GameCamera;

/* the camera's own modules (Xbox statics) */
extern CamModule cam_player_module;            /* 0x420750 type 0 */
extern CamModule cam_player_death_module;      /* 0x421d78 */
extern CamModule cam_fellowship_death_module;  /* 0x423388 */
extern GameCamera *player_camera;              /* ClPlayer::smpPlayerCamera (Xbox 0x43b164) */
extern struct Obj *camera_player;              /* ClPlayer::smpPlayerActor (Xbox 0x43b15c) */
/* the saved-camera stack (Xbox 0x420720 / count 0x420740) */
extern CamModule *cam_stack[8];
extern int cam_stack_pos;
extern float cam_death_spin;                   /* Xbox 0x420704: the death views' turn rate */
/* the point the player camera looks at, relative to the player (Xbox 0x19d1f4: 0, 0, 4, 1) */
extern float cam_view_offset[4];
/* ClPlayer's extra look-ahead (Xbox 0x43b150, set by ClPlayer::update; twice it is added to
 * the module's target lead) */
extern float player_cam_lead;
extern float cam_rad_to_deg, cam_deg_to_rad;
/* ClPlayer's hero-camera inputs (Xbox statics 0x43b228 turn, 0x43b224 raise; the hero view's
 * heading adds turn x 2 pi, its height raise x 10 - 5) */
extern float player_hero_cam_turn, player_hero_cam_raise;
/* FirstPersonEnemy's statics (Xbox 0x4206f4 / 0x420708) and the C library's rand state the
 * port uses for it (the Xbox's is per thread) */
extern float cam_fpe_pos[4], cam_fpe_target[4];
extern uint32_t cam_rand_seed;   /* (Xbox statics 0x4206ec / 0x42071c) */
/* what solveFrameCombatants frames besides the player (the combat code fills it): the
 * engagement slots (Xbox count 0x411504, slots 0x410eb8, 8 bytes each; only the first two are
 * looked at, an enemy counts while its health > 0) and the always-framed objects (count
 * 0x411394, list 0x4110c0) */
typedef struct CamCombat {
    int nengaged;
    struct Obj *engaged[8];
    int nframed;
    struct Obj *framed[64];
} CamCombat;
extern CamCombat cam_combat;
extern float cam_default_fov;                  /* Xbox 0x42499c */

/* what the camera reaches that is not ported (NULL: nothing happens / "no") */
typedef struct {
    /* ClClock: smSlow and the physical frame time (0x4b8b8c / 0x4b8bc0), ClClock::unslow */
    int (*clock_slow)(float *physical_dt);
    void (*clock_unslow)(void);
    /* ClWorld::isPortalCollision (0x43b00): the sector the segment start..start + dir from
     * `sector` crosses into, -1 = none */
    int (*portal_sector)(int sector, const float start[4], const float dir[4]);
    /* ClBard::getCameraSector (0x17630) */
    int (*bard_sector)(void);
    /* the render camera's position (CYoGameData +0x2090, ClCamera +0x6e0) */
    void (*view_position)(float out[3]);
    /* CYoGameData::setUpdateStatus(5) (0xf1230: the player is dead, game over) */
    void (*game_over)(void);
    /* the death views: their start (unless ClFMV::playingPiggybackFMV 0xe94d0: playPiggybackFMV
     * 0xe9200, and for the player ClGameSound::playDeathStream 0xc38a0), the FMV's alpha each
     * frame (setPiggybackFMVAlpha 0xe94e0), the player view's ClClock::setSlowTimeMultiplier
     * (0xe3510) */
    void (*death_fx_begin)(int player);
    void (*death_fx_amount)(float t);
    void (*clock_slow_multiplier)(float a);
    /* a cut to a script camera: ClPlayer::cameraHasCut (0x97e10) */
    void (*camera_cut)(CameraObj *c);
    /* an object's bounding box (its BoundingInfo, Xbox vtable +0x84 = object +0x170: box_min
     * +0xf0, box_max +0x100); NULL: the object's position */
    void (*bounds)(struct Obj *o, float min[3], float max[3]);
    /* DoubleTreadTimed's end: MessageManager 0xc7100(the module's camera object, 0xb) */
    void (*camera_message)(CameraObj *c, int msg);
    /* the arrow camera: the arrow's previous and current positions (projectile +0x408 /
     * +0x428), and the archer's bone 1 position (its figure, actor +0x3d0: 0x26650(1), the
     * matrix's translation row); NULL: the arrow / bone are not looked at */
    void (*arrow_points)(struct Obj *arrow, float prev[4], float cur[4]);
    void (*bone_position)(struct Obj *actor, int bone, float out[3]);
    /* the running cinematic's camera (ClBard: the first of its four slots that is playing,
     * 0x188f0 / 0x18970 / 0x17680): its position, its rotation (a quaternion x y z w) and its
     * field of view; 0 = none playing (then 0 0 0 1, 1 0 0 0 and 45) */
    int (*bard_view)(float pos[4], float rot[4], float *fov);
    void (*bard_left)(void);    /* ClPlayer::onDeactivateBardCamera 0x98470 */
} CameraHooks;
extern CameraHooks camera_hooks;

/* ---- ClCameraShake (statics; Xbox 0x4205f8-0x420684) ---- */
typedef struct CamShake {
    float master;               /* current */
    float amp[4];
    int32_t frames, max_frames, frequency, remain, counter;
    float point[4];             /* where the shake comes from */
    float cutoff;               /* beyond this far from it, no shake (0 = everywhere) */
    float vec[4];               /* the offset this frame */
    float next_master, next_amp[4];
    int32_t next_frames, next_max_frames, next_frequency;
    float next_point[4], next_cutoff;
} CamShake;
extern CamShake cam_shake;
void cam_shake_initialize(void);                /* 0x61750 */
void cam_shake_trigger(void);                   /* 0x61a30: only when none is running */
void cam_shake_force_trigger(void);             /* 0x61980 */
void cam_shake_update(void);                    /* 0x617f0 */

/* ---- ClCameraUtils ---- */
/* ClVector::length (Xbox 0x1cc10, single-precision SSE: (x^2 + y^2) + z^2, then the root) */
float cam_len3(const float v[3]);
float cam_lerp(float a, float b, float t);                     /* 0x62be0 */
float cam_cosine_interpolate(float a, float b, float t);       /* 0x62c00 */
void cam_vector_lerp(const float a[4], const float b[4], float t, float out[4]);   /* 0x62c30 */
void cam_vector_cosine_interpolate(const float a[4], const float b[4], float t, float out[4]);
int cam_unblocked_both_ways(const float a[4], const float b[4]);                   /* 0x62d30 */
/* D3DXVec3Normalize (0xff0c2): x, y, z (w left alone) */
void cam_normalize3_d3dx(float v[3]);
/* ClCameraPath / its spline / ClCameraPlane (path.c) */
void cam_path_initialize(CamPath *p);
void cam_path_add_point(CamPath *p, const float pt[4]);
void cam_plane_initialize(CamPlane *pl);
void cam_spline_eval(const CamSpline *s, uint32_t i, float u, float out[4]);
void cam_spline_nearest(const CamSpline *s, const float q[4], float out[4]);
void cam_spline_at(const CamSpline *s, float t, float out[4]);
void cam_constrain_to_quad(const float q[4], const float a[4], const float b[4], const float c[4],
                           const float d[4], float out[4]);
float cam_plane_ratio(const CamPlane *pl, const float q[4]);
/* the module's enemy (0x609c0, special.c) and ClMatrix from a quaternion x y z w (0xf8080) */
struct Obj *cam_module_enemy(CamModule *m);
void cam_quat_matrix(const float q[4], float m[16]);
/* the Xbox's heading of (p1, p2) = (-dx, dy) (0x189f0), unrounded */
double cam_heading_x87(float p1, float p2);
/* the point at `heading` on the circle of radius r round c (0xb6090; z = c's, w = 1) */
void cam_orbit_point(const float c[4], float r, float heading, float out[4]);

/* ---- ClCameraModule ---- */
void cam_module_initialize(CamModule *m);       /* 0x60a00 */
void cam_module_setup(CamModule *m, int type);  /* 0x60e40 */
void cam_module_setup_params(CamModule *m);     /* 0x600a0 */
void cam_module_setup_constraints(CamModule *m);/* 0x60ad0 */
void cam_module_set_current_pos(CamModule *m, const float p[4]);   /* 0x60750 */
void cam_module_set_current_target(CamModule *m, const float p[4]);/* 0x67cc0 */
void cam_module_force_terminate_if_dynamic(CamModule *m);          /* 0x60710 */
void cam_module_cut_to(CamModule *m);           /* 0x60190 */
int cam_module_solve(CamModule *m, const float pos[4], const float target[4], float out_pos[4],
                     float out_target[4], float dt);                /* 0x607c0 */

/* ---- ClCameraTransition ---- */
void cam_transition_initialize(CamTransition *t);                  /* 0x61a40 */
void cam_transition_setup(CamTransition *t, int type, float duration, CamModule *from,
                          CamModule *to, int sector);              /* 0x61ab0 */
void cam_transition_activate(CamTransition *t);                    /* 0x61f90 */
void cam_transition_update(CamTransition *t, float dt);            /* 0x61ef0 */

/* ---- ClGameCameraObj ---- */
void game_camera_construct(GameCamera *c);                          /* 0x68700 */
void game_camera_initialize(GameCamera *c);                         /* 0x68750 */
void game_camera_update(GameCamera *c, float dt);                   /* 0x68dc0 */
void game_camera_trigger_shake(GameCamera *c);                      /* 0x685e0 */
void game_camera_save_current(GameCamera *c);                       /* 0x683a0 */
void game_camera_restore_saved(GameCamera *c, int type, float duration, int sector); /* 0x68d30 */
/* a cinematic takes the camera (type 0 cut / 1 blend over duration; camera_only: the current
 * view is not kept to go back to) and gives it back */
void game_camera_activate_bard(GameCamera *c, int type, float duration, int camera_only);  /* 0x69760 */
void game_camera_deactivate_bard(GameCamera *c, int type, float duration);  /* 0x68d90 */
void game_camera_finish_transition(GameCamera *c);                  /* 0x67e50 */
void game_camera_activate(GameCamera *c, CameraObj *cam, int sector);/* 0x68a60 */
void game_camera_check_sector_change(GameCamera *c);                /* 0x684c0 */
void game_camera_find_floor_sector(GameCamera *c);                  /* 0x68410 */
/* (0x68410's ray) the sector of the floor under a point: 1000 down; 0 when nothing is hit */
int camera_floor_sector_at(const float pos[4]);
void game_camera_initialize_from(GameCamera *c, CameraObj *cam, int sector);   /* 0x69070 */
CameraObj *game_camera_current_obj(const GameCamera *c);            /* 0x67d00 */
void game_camera_shaken_target(GameCamera *c, float out[4]);        /* 0x68660 */
int game_camera_module_type(const GameCamera *c);                   /* 0x67cf0 */
void game_camera_activate_player_death(GameCamera *c, int type, float duration,
                                       const float at[4]);           /* 0x69130 */
void game_camera_activate_fellowship_death(GameCamera *c, struct Obj *who, int type,
                                           float duration);          /* 0x695f0 */

/* the character code's hooks (actor_hooks / coll_hooks), set by camera_connect_hooks */
void camera_player_hurt_shake(void);
void camera_death_view(struct Obj *who);
void camera_player_death_view(struct Obj *player);
void camera_connect_hooks(void);

/* ClPlayer::usedAbility (Xbox 0x99ab0, PS2 0x152a50): the kill meter and the tally for an
 * ability used on `actor` (CActor::Cliffed: ability 6); in src/game/player/combat.c */
void player_used_ability(int ability, struct Obj *actor);

#endif
