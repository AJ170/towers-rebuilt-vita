/* ClBard: the in-engine cinematics ("bard mode"). A cinematic is a "brxb" instruction list
 * (bundle tag 750, docs/formats.md 3f) started by a cinematic object (type 16, ClCinematicObj)
 * from a script; four can run at once (ClBard::smaData). Each tick runs the instructions up to
 * the next wait, then moves its camera, actors, props, particles, lights and screen effects
 * along their key tracks.
 *
 * Written from the PS2 executable (names) and checked against the Xbox one (offsets in the
 * comments are the Xbox's; the four slots are at 0x1d9970, 0x3100 apart; the statics:
 * the memory left 0x1d9940 / used 0x1d9944 / pool 0x1d9948, exclusive mode 0x1d994c, the
 * bard-view hero 0x1d9950, the voice cue 0x6b2d40).
 * PS2: ClBard 0x231ee0-0x2397b0, ClBrxActorControl 0x230b70-0x231030, ClCinematicObj
 * 0x241eb0-0x242430. Xbox: ClBard 0x174d0-0x1bc10 (the opcode table at 0x1701a8),
 * ClBrxActorControl 0x1c490-0x1ca50.
 *
 * Systems that are not ported yet (or live in another part of the port) are reached through
 * bard_hooks; a NULL hook does nothing.
 */
#ifndef LOTR_BARD_H
#define LOTR_BARD_H

#include <stdint.h>

struct Obj;

/* ClBardSpline (0x110 bytes): a camera track's B-spline */
typedef struct BardSpline {
    int32_t count;          /* +0x000 points (the track's keys - 1) */
    const uint8_t *keys;    /* +0x004 the 3D keys (0x20 bytes each, the point at +8) */
    int32_t res;            /* +0x008 (always 100) */
    float seg[32];          /* +0x00c segment lengths */
    float param[32];        /* +0x08c each segment's start as a share of the total */
    float total;            /* +0x10c */
} BardSpline;

/* ClBrxInterpolator (0x30 bytes): one key track. Keys are {u32 kind (2 = eased), float
 * length ms, value...}: 1D 12 bytes, 3D 0x20 (value, tangent), quaternion 0x28 (value,
 * tangent). */
typedef struct BrxInterp {
    float time;             /* +0x00 into the current step */
    int16_t type;           /* +0x04 2 linear, 3 Hermite, 4 linear / slerp, 5 B-spline */
    int16_t left;           /* +0x06 keys still to pass */
    float path_len;         /* +0x08 the B-spline's length (from the instruction) */
    float total;            /* +0x0c the sum of the key lengths (3D) */
    BardSpline *spline;     /* +0x10 */
    const uint8_t *prev;    /* +0x14 the key passed last */
    const uint8_t *cur;     /* +0x18 the key being moved to (NULL: track done) */
    const uint8_t *last;    /* +0x1c the key last read by getKeyValue */
    float v[4];             /* +0x20 the value */
} BrxInterp;

/* ClBrxActorControl (0x38 bytes): turns and walks a cinematic's actor */
typedef struct BardActorCtl {
    float target_rot;       /* +0x00 degrees */
    float rot;              /* +0x04 degrees (the actor's heading) */
    uint8_t turning;        /* +0x08 */
    float turn_speed;       /* +0x0c degrees a second (270) */
    float target[4];        /* +0x10 where to walk to */
    struct Obj *actor;      /* +0x30 */
    uint8_t walking;        /* +0x34 */
} BardActorCtl;

/* actor flags (+0x00): bits 3-5 the position mode, 6-8 the rotation mode (1 none, 2 track,
 * 3 target) */
enum {
    BA_USED = 1, BA_RUN = 2, BA_DIES = 4,
};

/* ClBard::ClActorData (0xe4 bytes) */
typedef struct BardActor {
    uint32_t flags;         /* +0x00 */
    uint32_t handle;        /* +0x04 */
    struct Obj *actor;      /* +0x08 */
    struct Obj *existing;   /* +0x0c the level's own object (not created by the cinematic) */
    const uint8_t *anim_set;/* +0x10 actorRegisterAnimation */
    BrxInterp pos;          /* +0x14 */
    BrxInterp rot;          /* +0x44 */
    BardActorCtl ctl;       /* +0x74 */
    struct Obj *held_prop[4];  /* +0xac */
    uint32_t held_x[4];        /* +0xbc */
    uint32_t held_fx[4];       /* +0xcc particle elements */
    uint32_t trail_rgba;    /* +0xdc */
    float trail_len;        /* +0xe0 */
} BardActor;

/* a particle (0x6c): +0 handle, +4 the particle element, +8 the effect, +0xc / +0x3c tracks */
typedef struct BardParticle {
    uint32_t handle, element, effect;
    BrxInterp pos, rot;
} BardParticle;

/* a prop (0x6c): +0 handle, +4 the object, +8 the level's own (not created) */
typedef struct BardProp {
    uint32_t handle;
    struct Obj *obj;
    struct Obj *existing;
    BrxInterp pos, rot;
} BardProp;

/* a light (0x98): +0 handle, +4 the dynamic light (-1 off), +8 / +0x38 / +0x68 tracks
 * (position, colour (1, 1, 1), range (10)) */
typedef struct BardLight {
    uint32_t handle;
    int32_t id;
    BrxInterp pos, color, range;
} BardLight;

/* slot flags (+0x10) */
enum {
    BS_VOICE = 0x1,          /* the cinematic has a voice stream */
    BS_CAMERA_ONLY = 0x2,    /* ClData::initialize(true): the camera always follows */
    BS_LETTERBOX = 0x4,      /* a full cinematic (camera and player): letterbox, clock reset */
    BS_EXCLUSIVE = 0x8,
    BS_BLUR = 0x10,          /* screenMotionBlur used */
    BS_SLOMO = 0x20,         /* screenSloMo used */
    BS_KEEP_OTHERS = 0x40,   /* the others in the level keep running */
    BS_PLAYER_HELD = 0x80,   /* the player was stopped (position saved at +0x00) */
    BS_HID = 0x100,          /* the 0x4000-kind objects were hidden */
    BS_DEV_SLOW = 0x200,     /* the dev slow motion was undone (to restore) */
};

enum { BARD_SLOTS = 4, BARD_ACTORS = 30, BARD_PARTICLES = 15, BARD_PROPS = 20, BARD_LIGHTS = 10 };

/* ClBard::ClData (0x3100 bytes) */
typedef struct BardSlot {
    float saved_pos[4];     /* +0x000 the player's position while held */
    uint32_t flags;         /* +0x010 BS_ */
    const uint8_t *brx;     /* +0x014 */
    const uint8_t *assets;  /* +0x018 {u32 index, u32 asset hash} (ClBardParams +0x14) */
    int32_t asset_count;    /* +0x01c */
    int32_t state;          /* +0x020 1 free, 3 playing */
    int32_t memory;         /* +0x024 bytes of the pool used */
    float time;             /* +0x028 ms played */
    float wait;             /* +0x02c ms into the current wait */
    const uint8_t *ip;      /* +0x030 the next instruction */
    void *cine_obj;         /* +0x034 the ClCinematicObj that started it */
    void *subtitle;         /* +0x038 ClSubtitleAsset */
    float transition;       /* +0x03c the camera's blend time */
    BrxInterp fade;         /* +0x040 screenFade */
    BrxInterp blur;         /* +0x070 screenMotionBlur */
    BrxInterp slomo;        /* +0x0a0 screenSloMo */
    int32_t fader_kind;     /* +0x0d0 ClFader */
    float fader_alpha;      /* +0x0d4 */
    uint8_t fader_rest[8];  /* +0x0d8 */
    int32_t slomo_state;    /* +0x0e0 1 off, 2 running, 3 to its last key */
    BrxInterp cam_pos;      /* +0x0e4 */
    BrxInterp cam_rot;      /* +0x114 */
    BrxInterp cam_fov;      /* +0x144 (the fov is +0x164: 45 until set) */
    int32_t sector;         /* +0x174 the camera's sector */
    int32_t n_actors, n_particles, n_props, n_lights;   /* +0x178 */
    BardActor actor[BARD_ACTORS];           /* +0x188 */
    BardParticle particle[BARD_PARTICLES];  /* +0x1c40 */
    BardProp prop[BARD_PROPS];              /* +0x2294 */
    BardLight light[BARD_LIGHTS];           /* +0x2b04 */
    BardSpline *cam_spline_mem;             /* (the port's: the spline cameraTranslate made) */
} BardSlot;

/* ClBard::ClBardParams (ClCinematicObj::cinematicPlay) */
typedef struct BardParams {
    uint8_t flags;          /* +0x00 bit 0 exclusive, 1 keep the others running, 2 hide the
                             * 0x4000 kind */
    const uint8_t *brx;     /* +0x04 */
    void *cine_obj;         /* +0x08 */
    void *subtitle;         /* +0x0c */
    float transition;       /* +0x10 */
    const uint8_t *assets;  /* +0x14 */
    int32_t asset_count;    /* +0x18 */
} BardParams;

extern BardSlot bard_slot[BARD_SLOTS];
extern int bard_exclusive;          /* sbInExclusiveMode (0x1d994c) */
extern struct Obj *bard_view_hero;  /* spHeroActor (0x1d9950) */
extern int bard_voice_cue;          /* 0x6b2d40: a playVoice ran (cleared when one stops) */
extern int32_t bard_mem_left, bard_mem_used;   /* 0x1d9940 / 0x1d9944 (pool 0xa0000) */

/* what an actorCreate / actorHeroCreate asks the world to make (the CActor and its
 * assets; ClBard's own bookkeeping stays here) */
typedef struct BardActorSpec {
    uint32_t model, anim_set, texture, texture2, texture3;  /* asset hashes (0: none) */
    uint32_t handle;
    float pos[3];
    float scale;
} BardActorSpec;

typedef struct BardHooks {
    /* sound (ClGameSound) */
    void (*load_stream)(const char *name);              /* loadBardStream 0xc3b60 */
    void (*play_stream)(void);                          /* playBardStream 0xc3560 */
    void (*sfx_at)(uint32_t id, const float pos[4]);    /* 0xc3b90 (volume 1, the actor's position) */
    /* ClClock / screen */
    void (*slow_time)(float mult);                      /* setSlowTimeMultiplier 0xe3510 */
    /* a full cinematic's start: unfreeze 0xe35f0, unslow 0xe3600 and devUnslow 0xe3610 where
     * on (smFrozen 0x4b8b84, smSlow 0x4b8b8c, smDevSlow 0x4b8b80); 1 when the dev slow was */
    int (*clock_normal)(void);
    void (*clock_unslow)(void);                         /* stop after screenSloMo: unslow 0xe3600 */
    void (*dev_slow)(void);                             /* stop: devSlow again 0xe3530 */
    void (*letterbox)(int on, float time);              /* ClHud turnOn 0xcc3a0 / Off 0xcc3f0 */
    void (*rumble)(int on, float strength, float seconds);  /* 0x1f6c0 */
    void (*rumble_stop)(void);                          /* 0x1fd10 */
    void (*subtitles_hold)(int hold);                   /* displayCurrentVOSubtitle 0xdbb20 */
    /* the camera (ClGameCameraObj) */
    /* cine_obj: the BardCine (film.h; its in_kind / in_time, out_kind / out_time are the
     * blends); NULL: a cut */
    void (*camera_on)(void *cine_obj, int camera_only); /* activateBardCamera 0x69760 */
    void (*camera_off)(void *cine_obj);                 /* deactivateBardCamera 0x68d90 */
    /* the player (ClPlayer) and the rest of the level */
    /* hold 1: mPausePlayer on, 0xc6b90, vtable +0xc8 (pos = where the player stands); hold 0 with
     * pos: the held player let go (vtable +0xcc); with NULL: mPausePlayer off */
    void (*hold_player)(int hold, const float pos[4]);
    void (*pause_others)(int pause);                    /* PauseEveryone / the 0x80000e objects' +0x30 */
    void (*hide_kind)(int hide);                        /* the 0x4000 objects' +0x3c */
    void (*cinematic_ended)(void *cine_obj);            /* ClCinematicObj::cinematicEnded 0x89510 */
    /* actors */
    struct Obj *(*find_actor)(uint32_t hash);           /* a level actor by name hash (kinds 0x80000c) */
    struct Obj *(*find_prop)(uint32_t hash);            /* a level prop by name hash (0x1a1e0: kinds 0x1000080, props and ladders) */
    struct Obj *(*create_actor)(const BardActorSpec *s);
    struct Obj *(*player)(void);                        /* ClPlayer::smpPlayerActor */
    int (*hero)(void);                                  /* ClGameConfig::getHero */
    /* a character of the level becomes the cinematic's (the end of actorCreate 0x1a2a0 / the hero
     * one 0x1a7b0): wake = switched on again, held (vtable +0xc8), +0x49c bit 15 = f8000 (the
     * cinematic's +0x13), actorCreate: its Update with no time */
    void (*actor_take)(struct Obj *a, int hero, int wake, int f8000);
    void (*actor_place)(struct Obj *a, const float pos[4]);          /* vtable +0x28 */
    void (*actor_heading)(struct Obj *a, float radians);             /* vtable +0xd4 */
    void (*actor_anim)(struct Obj *a, uint32_t anim, int mode, uint32_t blend, float rate, uint32_t start); /* 0x27720 */
    void (*actor_mouth)(struct Obj *a, uint32_t anim);               /* 0x25a50 */
    void (*actor_anim_set)(struct Obj *a, const uint8_t *set);       /* 0x263e0 */
    void (*actor_release)(struct Obj *a, int created);  /* stop: hand back (created: remove it) */
    void (*actor_effect)(struct Obj *a, int what, int on);           /* fire 0x840c0 / 0x81790, electrify 0x825c0, shimmer, insta-death */
    void (*actor_trail)(struct Obj *a, uint32_t rgba, float len);    /* ClWeaponTrail 0x24500 */
    void (*actor_collide)(struct Obj *a);               /* ClSceneRegistration::tick on a moved actor */
    /* props, particles, lights */
    /* actorHoldProp (holder: whose hand) / propCreate (NULL) */
    struct Obj *(*create_prop)(const uint8_t *instr, struct BardSlot *s, struct Obj *holder);
    void (*prop_place)(struct Obj *p, const float pos[4], const float euler[4]);
    void (*prop_gravity)(struct Obj *p, int on);        /* vtable +0xc4 */
    void (*prop_release)(struct Obj *p, int created);
    uint32_t (*particle_start)(uint32_t effect, const float pos[4], const float rot[4]);  /* 0x8e470 */
    int (*particle_move)(uint32_t element, const float pos[4], const float rot[4]);       /* 0 = gone */
    void (*particle_hold)(uint32_t element, struct Obj *holder, int hand);   /* 0x81570 */
    void (*particle_stop)(uint32_t element, int now);   /* 0x8e1b0 */
    int32_t (*light_on)(const float pos[4], const float color[3], float range);   /* 0x23410 */
    void (*light_off)(int32_t id);                      /* 0x235e0 */
    void (*light_set)(int32_t id, const float pos[4], const float color[3], float range);
    /* drawing (ClBard::drawUI / drawSubtitles) */
    void (*fader)(float alpha);                         /* ClFader::draw 0x3ecd0 */
    void (*motion_blur)(float amount);                  /* ClMotionBlur::setBlur 0x22830 */
    void (*subtitle)(void *subtitle, float seconds);    /* ClSubtitleAsset::displaySubtitles 0xdb950 */
} BardHooks;

extern BardHooks bard_hooks;

/* ---- ClBard ------------------------------------------------------------------------------ */
void bard_initialize(int camera_only);                  /* 0x186b0 */
int bard_start(const BardParams *p);                    /* 0x1b740; 1 when it plays */
void bard_tick(float dt_ms);                            /* 0x1bbd0 */
void bard_stop_specific(const uint8_t *brx);            /* 0x1b540 */
void bard_stop_character(void);                         /* stopCharacterCinematics */
void bard_preload(const uint8_t *brx, int wait);        /* 0x176d0 / 0x17730 */
int bard_playing(void);                                 /* isPlaying 0x17580 */
int bard_exclusive_mode(void);                          /* inExclusiveMode 0x175a0 */
int bard_player_can_trigger(void);                      /* 0x175f0 */
int bard_draw_player_hud(void);                         /* 0x175b0 */
int bard_camera_sector(void);                           /* getCameraSector 0x17630 */
float bard_camera_fov(void);                            /* getCameraFov 0x17680 */
void bard_camera_position(float out[4]);                /* 0x188f0 */
void bard_camera_direction(float out[4]);               /* 0x18970 */
void bard_set_view_hero(struct Obj *hero);              /* setBardViewHero 0x188c0 */
void bard_draw_ui(void);                                /* drawUI 0x18b70 */
void bard_draw_subtitles(void);                         /* 0x177c0 */
void bard_mark_dev_slow(void);                          /* 0x18080 */
void bard_clear_dev_slow(void);                         /* 0x180f0 */
int bard_dev_slow_pending(void);                        /* 0x18120 */
/* fills camera_hooks.bard_sector / bard_view (the camera's BardCamera solver) and
 * bard_hooks.cinematic_ended */
void bard_connect_hooks(void);
/* bard_hooks filled with the game's own parts (bard_game.c), and the pieces of it the Xbox has as
 * functions: CActor held 0x813f0 / let go 0x81440, everyone stopped 0xc6b90 / woken 0xc6c50 */
void bard_game_connect(void);
void bard_actor_hold(struct Obj *o);
void bard_actor_release(struct Obj *o);
void bard_pause_everyone(void);
void bard_unpause_everyone(void);

/* ---- ClBard::ClData ---------------------------------------------------------------------- */
void bard_slot_init(BardSlot *s, int camera_only);      /* 0x174d0 */
void bard_interpret(BardSlot *s, float dt);             /* 0x1b580 */
void bard_tick_objects(BardSlot *s, float dt);          /* 0x19ff0 */
void bard_stop_slot(BardSlot *s);                       /* stopCinematic 0x199c0 */
uint32_t bard_asset(const BardSlot *s, uint32_t index); /* 0x17800 */
/* runs one instruction through the opcode table (0x1701a8); 0 when it has no handler */
int bard_dispatch(BardSlot *s, const uint8_t *instr);
void bard_actor_tick(BardActor *a, float dt, int first);/* ClActorData::tick 0x18d80 */
void bard_screen_tick(BardSlot *s, float dt);           /* ClScreenData::tick 0x17830 */
/* ClBrxActorControl */
void bard_ctl_set_actor(BardActorCtl *c, struct Obj *a);            /* 0x1c490 */
void bard_ctl_set_rotation(BardActorCtl *c, float deg);             /* 0x1c4b0 */
void bard_ctl_set_target_rotation(BardActorCtl *c, float deg);      /* 0x1c600 */
void bard_ctl_set_target_position(BardActorCtl *c, const float p[4], int run); /* 0x1c5a0 */
void bard_ctl_tick(BardActorCtl *c, int ms);                        /* 0x1c840 */
void bard_ctl_turn(BardActorCtl *c, int ms);                        /* 0x1c770 */

/* ---- the key tracks (interp.c) ----------------------------------------------------------- */
double bard_smoothstep(float x, float lo, float hi);   /* SfSmoothStep 0xf8930 */

void bard_spline_init(BardSpline *s);                                   /* 0x1bcd0 */
void bard_spline_set(BardSpline *s, int count, const uint8_t *keys, int res); /* 0x1bd00 */
void bard_spline_pos(const BardSpline *s, float out[4], int seg, float t);    /* 0x1be30 */
void bard_spline_point(const BardSpline *s, float out[4], float t);           /* 0x1c330 */

void bard_interp_init(BrxInterp *it);                                   /* 0x1ca50 */
void bard_interp_init_quat(BrxInterp *it);                              /* 0x1ccc0 */
void bard_interp_set1d(BrxInterp *it, int count, const uint8_t *keys);  /* 0x1ca60 */
void bard_interp_set3d(BrxInterp *it, int type, int count, const uint8_t *keys); /* 0x1ca90 */
void bard_interp_set4d(BrxInterp *it, int type, int count, const uint8_t *keys); /* 0x1cb20 */
int bard_interp_key1d(BrxInterp *it, float *out);                       /* 0x1cb50 */
int bard_interp_key3d(BrxInterp *it, float out[4]);                     /* 0x1cd00 */
int bard_interp_key4d(BrxInterp *it, float out[4]);                     /* 0x1cd50 */
void bard_interp_tick1d(BrxInterp *it, float dt);                       /* 0x1cda0 */
void bard_interp_tick3d(BrxInterp *it, float dt);                       /* 0x1d440 (5: 0x1ce60) */
void bard_interp_tick_quat(BrxInterp *it, float dt);                    /* 0x1d0c0 */

#endif
