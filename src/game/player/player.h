/* ClPlayer: the hero the player controls. Every member of ClPlayer is static in the original;
 * here they are one struct, `player`, with the Xbox address of each field.
 *
 * Replaces (Xbox, the port follows it; PS2 SLUS_205.78 0x150b60-0x15ae00 for the names):
 *   player.c   initialize 0x97b10, initAfterLoad 0x99000, cameraHasCut 0x97e10,
 *              onDeactivateBardCamera 0x98470, setPerfect 0x982e0, the cheats 0x98f10 /
 *              0x98f20, damageKillMeter 0x98ef0, impendingEnemyAttackNotify 0x986b0,
 *              clearAttackNotifyData 0x98710, getHeroCamHeading 0x98780 / Height 0x987c0,
 *              getCurrEnemyDBID 0x98860, Start / Update / StopSpecialRumble 0x98480 /
 *              0x984a0 / 0x98490, StartDelayedPfx 0x98d10, UpdateDelayedPfx 0x98d50,
 *              drawTargetSymbol 0x97e60, update 0x9c380.
 *   input.c    the button handlers update walks (table 0x1b0f68): updateLeftStick 0x9a850,
 *              updateLeftStickNoRadialLock 0x99140, updateLeftStickDebugCamControl 0x98130,
 *              updateRightStick 0x997e0, updateBlock 0x9a8e0, updateRadialLock 0x9a890,
 *              updateSpeedAttack 0x9aa90, updateKnockback 0x9ac80, updateDamageAttack 0x9ad50,
 *              updateKillingMove 0x9af00, updateDoNothing 0x98460, startLinkComboCountdown
 *              0x98670.
 *   combat.c   the combo bookkeeping (onEnter / onExit... 0x98970-0x98be0, 0x99ef0-0x9a5f0,
 *              0x9c2f0), sendComboInputs 0x9a1f0, updateEasyComboInputs 0x98be0, usedAbility
 *              0x99ab0 (+ for the hit list 0x99c60), EnemyHit 0x99e00, the experience for a kill
 *              0x99ca0, killedByPlayer 0x99d40, haveAbility 0x99a90, IsInKDAttack 0x98970.
 *   weapon.c   the three heroes' weapons: Get*DamageMult 0x9b790 / 0x9b830 / 0x9b8c0,
 *              GetDevDamageType 0x9ba50, GetKDTranslationMultiplier 0x9ba80, GetArrowDamageType
 *              0x9bad0, GetDevParticleType 0x9b950, GetDevParticleTrailType 0x9bb30,
 *              GetArrowParticleType 0x9bc30, GetProjectileType 0x9bd60, the trail colours
 *              0x9b4d0 / 0x9b6a0 / 0x9b720, Start / Stop / GetPlayerWeaponPfx 0x9bea0 / 0x987f0
 *              / 0x98840, UpdatePerfectPfx 0x9bfd0, onLeveledUp 0x988d0, the enemy's weight
 *              class 0x985c0, updateShoot 0x982f0 (the bow).
 *
 * The Xbox build differs from the PS2 here and there (the port follows the Xbox): no render
 * position ring update (initialize / initAfterLoad still fill one), the button handlers come
 * from a table, usedAbility does not tell the HUD (its callers do), the experience for a kill
 * has its own function, the HUD gets the kill-meter grade at a kill.
 */
#ifndef LOTR_PLAYER_H
#define LOTR_PLAYER_H

#include <stdint.h>

#include "world/object.h"

/* the game's buttons (ClGameConfig's controller configurations map them to pad buttons) */
enum {
    PBTN_LSTICK = 0, PBTN_RSTICK = 1, PBTN_BLOCK = 7, PBTN_SPEED = 8, PBTN_FIERCE = 9,
    PBTN_RADIAL = 5, PBTN_SHOOT = 6, PBTN_KNOCKBACK = 0xc, PBTN_KILL = 0xb,
};

/* combos (the index of each one's next step; 100 = broken) */
enum {
    COMBO_SSS = 0, COMBO_FF, COMBO_SSF, COMBO_FSSF, COMBO_SKF, COMBO_SFSS, COMBO_SKK, COMBO_FFKF,
    COMBO_COUNT
};

/* ClPlayer's statics. `paused` is ClPlayer's +0x43b1c0 flag, which actor.c knows as
 * actor_player_invulnerable and FaceZ as player_state.paused: player_set_paused keeps the three
 * together. Other statics live where the ported code already reads them:
 *   world.player (smpPlayerActor 0x43b15c), player_state.brain (smpPlayerBrain 0x43b160),
 *   player_state.ranged_lock (mRangedLock 0x43b158), player_state.stick_magnitude / _angle
 *   (0x43b188 / 0x43b18c), player_state.use_last_camera_heading / last_camera_heading
 *   (0x43b110 / 0x43b10c), player_state.last_dt (smLastDt 0x1b0c54), player_state.
 *   true_world_col (0x1b0c58), player_perfect (0x43b191, progression.c), actor_closest_attacker /
 *   _timer / _dist (0x43b1cc / 0x1b0c50 / 0x1b0c4c, actor.c), player_acceptable_dist (0x43b1c4,
 *   brain.c). */
typedef struct {
    int32_t pad;                /* 0x43b0e0 smPadNum */
    uint8_t face_on_attack;     /* 0x43b0e4 smFaceOnAttack (1): knockback / attacks keep the camera mode 2 */
    int32_t f0e8, f0ec;         /* 0x43b0e8 / 0x43b0ec (cleared by initialize) */
    float f0f0, f0f4, f0f8;     /* 0x43b0f0 / 0x43b0f4 / 0x43b0f8 (cleared by initialize) */
    float run_time;             /* 0x43b0fc: time the stick has been pushed to a run */
    float last_cam_stick_mag;   /* 0x43b100 smLastCameraLeftStickMagnitude */
    int32_t f104;               /* 0x43b104 */
    float last_cam_stick_angle; /* 0x43b108 smLastCameraLeftStickAngle */
    uint8_t f111;               /* 0x43b111 */
    uint8_t use_exp_debug;      /* 0x43b112 smUseEXPDebug (1) */
    float render_dt[15];        /* 0x43b114 smRenderDt */
    float cam_lead;             /* 0x43b150: how far the camera leads a running hero (0 .. 2) */
    float lead_heading;         /* 0x43b154: the heading the lead was measured at */
    uint8_t handled;            /* 0x43b159: a button handler took this frame's input */
    float mission_time;         /* 0x43b168 smMissionTime */
    float stick[2];             /* 0x43b170 / 0x43b174: the left stick, x and y */
    float rstick[2];            /* 0x43b178 / 0x43b17c: the right stick */
    float last_rstick[2];       /* 0x43b180 / 0x43b184 */
    uint8_t ignore_next_cut;    /* 0x43b190 smIgnoreNextCameraCutHeading */
    float freeze_time;          /* 0x43b194: counts down; at 0 the frozen characters move again */
    int32_t easy[4];            /* 0x43b198 smEasyComboInputs (a queue, [0] first) */
    int32_t link_state;         /* 0x43b1a8: 1 = the link countdown runs, 2 = a speed attack after it */
    float timed;                /* 0x43b1b0: time added while `timing` */
    uint8_t timing;             /* 0x43b1b4 */
    float timer_1b8;            /* 0x43b1b8: counts up from 0 to 100 */
    uint8_t paused;             /* 0x43b1c0 mPausePlayer */
    float unacceptable_dist;    /* 0x43b1c8 unacceptableDist2Player (15) */
    uint8_t bow_charged;        /* 0x43b1d0: PlayerBowCharged (the hero's shot 1.5 times as fast) */
    uint8_t f1d4;               /* 0x43b1d4 */
    uint8_t walking;            /* 0x43b1d8: the footstep sound is on */
    float stick_held;           /* 0x43b1dc: time since the stick was pushed */
    float stick_rest;           /* 0x43b1e0: time since it was let go */
    float last_stick_mag;       /* 0x43b1e4 */
    Obj *hit_list[10];          /* 0x43b1e8 smHitList: who this combo hit */
    Obj *debug_target;          /* 0x43b210 spDebugTarget */
    uint8_t infinite_missiles;  /* 0x43b214 smInfiniteMissiles (doubles the dev damage too) */
    uint8_t always_devastating; /* 0x43b215 smAlwaysDevastating */
    uint8_t send_easy;          /* 0x43b216 smSendEasyComboInputs */
    uint8_t head_target_on;     /* 0x43b217 (dev menu) */
    float head_target[3];       /* 0x43b218 / 0x43b21c / 0x1b1060 (dev menu; z 8) */
    uint8_t show_inputs, show_brain, debug_lock;    /* 0x43b220 / 0x43b221 / 0x43b222 */
    float hero_cam_raise;       /* 0x43b224: SfRandf at a killing move */
    float hero_cam_turn;        /* 0x43b228: ditto */
    int32_t weapon_pfx[7];      /* 0x43b22c: the weapon particles' handles */
    void *weapon_pfx_obj[7];    /* 0x43b248: and the objects that carry them */
    int32_t combo[COMBO_COUNT]; /* 0x43b264 */
    int32_t delayed_pfx;        /* 0x43b284 */
    float two_pi;               /* 0x43b288 (set at start-up) */
    float render_pos[15][4];    /* 0x43b298 smRenderPos */
    float delayed_pos[4];       /* 0x43b388 */
    float last_pos[4];          /* 0x43b3a4 sLastPlayerPosition (the camera lead's) */
    int32_t target_pfx;         /* 0x43b3bc: the target symbol's particle */
    float target_pfx_time;      /* 0x43b3c0 */
    float debug_cam[2];         /* 0x43b3c4 / 0x43b3c8: the debug camera's angles */
    float hero_cam_scale;       /* 0x43b3cc: pi + pi (a local static, 0x43b3d0 bit 0 once) */
    uint8_t hero_cam_scale_set;
    int32_t input_page;         /* 0x43b3d4 (displayInputs) */
    uint8_t speed_held;         /* 0x43b3d8 */
    uint8_t fierce_held;        /* 0x43b3d9 */
    uint8_t perfect_pfx_on;     /* 0x43b3da */
    float first_delta[4];       /* 0x43b3dc: update's local static (set once, 0x43b3ec bit 0) */
    uint8_t first_delta_set;
    /* .data (the .xbe's start values: player_reset_statics) */
    float far_range;            /* 0x1b0c38 (10000): body range beyond it -> anim input 0x3b */
    float time_since_blast;     /* 0x1b0c40 timeSinceLastBlast */
    float link_time;            /* 0x1b0c44: the link countdown (100 = off) */
    float timer_c48;            /* 0x1b0c48 (-1): anim input 0x12 when it passes 0 */
    int32_t rumble;             /* 0x1b0c5c: the special rumble (-1 = none) */
    float f_c60;                /* 0x1b0c60 (1) */
    uint8_t display_targeting;  /* 0x1b1074 sDisplayTargetting (1): the target symbol */
    int32_t state;              /* 0x1b1078 curState: 0 speed, 1 fierce, 2 knockback, 3 dev, 4 none */
    float delayed_time;         /* 0x1b107c (-1) */
    float last_player_pos[4];   /* 0x1b1080 smLastPlayerPosition */
    float delta_pos[4];         /* 0x1b1090 smDeltaPos */
    uint8_t first_time;         /* 0x1b10a0 (initialize's dev menu, once) */
    int32_t rumble_last;        /* 0x1b10a4 (-1) */
    float rumble_time;          /* 0x1b10a8 (100) */
    float block_time;           /* 0x1b10ac (-1): how long the block button has been held */
} PlayerStatics;
extern PlayerStatics player;
extern int32_t player_last_attack_type;   /* 0x1b11f0 gLastAttackType (3): 0 dev, 1 speed, 2 fierce, 3 default, 4 knock-down */
extern Obj *player_attack_trigger;        /* 0x43b1d4: SetPlayerOnAttackTrigger's object (FlagAttacking triggers it, 1) */

/* what ClPlayer reaches outside itself (NULL: nothing happens / 0 / false) */
typedef struct {
    /* the pad, through the controller configuration (ClGameConfig 0xd3ed0 / 0xd3f00 / 0xd3f30;
     * `button` is a game button, PBTN_*) and directly (ClInput 0xe8960 / 0xe8510: pad buttons) */
    int (*held)(int pad, int button);
    int (*pressed)(int pad, int button);
    int (*released)(int pad, int button);
    int (*raw_pressed)(int pad, int pad_button);
    int (*raw_released)(int pad, int pad_button);
    float (*axis)(int pad, int axis);       /* 0xd3f60-0xd3f90: 0 / 1 left x / y, 2 / 3 right */
    void (*set_config)(int config);         /* 0xd3dd0 on the table 0x1b0c68 + config x 0x100 */
    void (*rumble)(float strength, float seconds);  /* 0x1f6c0(0, 0, ...) */
    /* the player camera (ClGameCameraObj, smpPlayerCamera 0x43b164) */
    void (*cam_initialize)(void);           /* 0x68750 */
    void (*cam_update)(float dt);           /* 0x68dc0 */
    void (*cam_set_mode)(int mode);         /* +0x24 (0x68400) */
    int (*cam_requested_mode)(void);        /* +0x24 */
    int (*cam_mode)(void);                  /* 0x67cf0: the module's mode, -1 = none */
    float (*cam_heading)(void);             /* +0x60 */
    void (*cam_set_stick)(float x, float y);    /* +0x1c / +0x20 */
    int (*cam_flag)(int offset);            /* the bytes +0x8d / +0x8e (0x8e: free debug camera) */
    float (*cam_radius)(void);              /* the module's +0x10 (module = +0x18) */
    float *(*cam_points)(void);             /* +0x90: the eye (4 floats), then the look-at */
    void (*cam_set_2c)(float v);            /* +0x2c */
    void (*cam_set_user_angle)(float v);    /* +0x88 */
    void (*cam_kill_move)(int a, float seconds, const float offset[4]);  /* 0x69310 */
    /* the HUD */
    void (*hud_used_ability)(int ability);  /* ClHud::usedAbility 0xccb30 */
    void (*hud_kill)(int grade, Obj *enemy);    /* 0xcb9d0 */
    /* particles: generateParticle 0x8e470 (time -1); the effect's object (0x8e190, its +0xc)
     * with an identity matrix (+0x2c0) on the player's bone (0x86030); destroyParticle 0x8e1b0;
     * UpdatePerfectPfx's move of an attached object by the player's step (0x27a30 / 0x2b840) */
    int (*pfx_start)(int effect, const float pos[4], const float dir[4]);
    void *(*pfx_attach)(int handle, int bone);
    void (*pfx_stop)(int handle, int soft);
    int (*bone_of_kind)(int kind);          /* CAnimObj 0x26290 on the player */
    void (*pfx_shift)(void *obj, const float delta[4]);
    /* drawTargetSymbol's light bulb: the particle's object exists (0x8e190) and its position /
     * offset (0x1d710 / 0x181c0) */
    int (*pfx_alive)(int handle);
    void (*pfx_place)(int handle, const float pos[4], const float offset[4]);
    int (*bone_point)(Obj *o, int bone, float out[4]);  /* a bone's position: its matrix (0x26650)
                                                          * x (0, 0, 0, 1); 0 = no bones (0x26640) */
    /* getHeadTargetPos: an object's bounding info (vtable +0x84) centre (+0xe0), a look-at
     * object's radius (+0x170; NULL = none count) */
    void (*bounds_point)(Obj *o, float out[4]);
    float (*lookat_radius)(const Obj *o);
    /* CActor: start an attack of a kind (0x80410), can a linked attack start (0x26d20) */
    void (*attack)(Obj *a, int kind);
    int (*can_link)(Obj *a, Obj *target);
    /* the frozen characters move again (0xc6c50), the footsteps (0xc3fa0 on / 0xc3720 off) */
    void (*unfreeze)(void);
    void (*walk_sound)(int on);
} PlayerHooks;
extern PlayerHooks player_hooks;

void player_reset_statics(void);           /* the .xbe's start values (program start) */
void player_set_paused(uint8_t p);         /* mPausePlayer (+ its other two names) */

/* ---- player.c ---- */
void player_initialize(void);                                   /* 0x97b10 */
void player_save_checkpoint(int id);    /* SetRespawnId's body (0xb0fb0): the hero's stats kept for checkpoint id */
void player_init_after_load(Obj *actor);                        /* 0x99000 */
void player_camera_has_cut(void);                               /* 0x97e10 */
void player_on_deactivate_bard_camera(void);                    /* 0x98470 */
void player_set_perfect(uint8_t b);                             /* 0x982e0 */
void player_toggle_infinite_missiles(void);                     /* 0x98f10 */
void player_toggle_always_devastating(void);                    /* 0x98f20 */
void player_damage_kill_meter(int amount);                      /* 0x98ef0 */
void player_impending_attack_notify(Obj *enemy);                /* 0x986b0 */
void player_clear_attack_notify(float dt);                      /* 0x98710 */
float player_hero_cam_heading(void);                            /* 0x98780 */
float player_hero_cam_height(void);                             /* 0x987c0 */
int player_curr_enemy_db_id(void);                              /* 0x98860 */
int player_curr_enemy_anim_id(void);                            /* 0x98890 */
int player_head_target_pos(float out[4]);                       /* 0x9b170 */
void player_start_special_rumble(int kind);                     /* 0x98480 */
void player_stop_special_rumble(void);                          /* 0x98490 */
void player_update_special_rumble(float dt);                    /* 0x984a0 */
void player_start_delayed_pfx(int effect, const float offset[4], float delay);  /* 0x98d10 */
void player_update_delayed_pfx(float dt);                       /* 0x98d50 */
void player_draw_target_symbol(float dt);                       /* 0x97e60 */
void player_display_inputs(void);                               /* 0x9a640 (its one side effect) */
void player_update(float dt);                                   /* 0x9c380 */

/* ---- input.c ---- */
typedef struct { int button; void (*fn)(float dt); int type; } PlayerHandler;
extern const PlayerHandler player_handlers[19];   /* 0x1b0f68: type 1 = only when none took it */
void player_update_do_nothing(float dt);                        /* 0x98460 */
void player_update_left_stick(float dt);                        /* 0x9a850 */
void player_update_left_stick_no_radial_lock(float dt);         /* 0x99140 */
void player_update_left_stick_debug_cam(float dt);              /* 0x98130 */
void player_update_right_stick(float dt);                       /* 0x997e0 */
void player_update_block(float dt);                             /* 0x9a8e0 */
void player_update_radial_lock(float dt);                       /* 0x9a890 */
void player_update_speed_attack(float dt);                      /* 0x9aa90 */
void player_update_knockback(float dt);                         /* 0x9ac80 */
void player_update_damage_attack(float dt);                     /* 0x9ad50 */
void player_update_killing_move(float dt);                      /* 0x9af00 */
void player_start_link_combo_countdown(void);                   /* 0x98670 */
int player_facing_within(const Obj *t, float heading, float tol); /* 0x98f70: player -> t vs heading */

/* ---- combat.c ---- */
int player_have_ability(int ability);                           /* 0x99a90 */
int player_is_in_kd_attack(void);                               /* 0x98970 */
void player_used_ability(int ability, Obj *actor);              /* 0x99ab0 */
void player_used_ability_on_hits(int ability);                  /* 0x99c60 */
void player_enemy_hit(Obj *enemy, int ability);                 /* 0x99e00 (-1 = by curState) */
int player_kill_experience(Obj *enemy, int max);                /* 0x99ca0 */
void player_killed_by_player(Obj *enemy);                       /* 0x99d40 */
void player_easy_shift(void);                                   /* 0x98990 */
void player_on_enter_dev_attack(void);                          /* 0x98980 */
void player_on_enter_frc_attack(void);                          /* 0x989c0 */
void player_on_enter_spd_attack(void);                          /* 0x9a140 */
void player_on_enter_kd_attack(void);                           /* 0x9c2f0 */
void player_on_exit_kb_attack(void);                            /* 0x98a20 */
void player_on_exit_kd_attack(void);                            /* 0x98a90 */
void player_on_combo_break(void);                               /* 0x98af0 */
void player_on_exit_bow_attack(void);                           /* 0x98b70 */
void player_on_exit_speed_attack(void);                         /* 0x99ef0 */
void player_on_exit_fierce_attack(void);                        /* 0x99fe0 */
void player_on_exit_dev_attack(void);                           /* 0x9a120 */
void player_on_landed_kill_attack(void);                        /* 0x9a5a0 */
void player_on_exit_kill_attack(void);                          /* 0x9a5f0 */
void player_send_combo_inputs(void);                            /* 0x9a1f0 */
void player_update_easy_combo_inputs(void);                     /* 0x98be0 */

/* ---- weapon.c ---- */
int player_enemy_class(const Obj *enemy);                       /* 0x985c0: 0 light ... 2 heavy, 4 */
float player_dev_damage_mult(void);                             /* 0x9b790 */
float player_speed_damage_mult(void);                           /* 0x9b830 */
float player_fierce_damage_mult(void);                          /* 0x9b8c0 */
int player_dev_damage_type(int type);                           /* 0x9ba50 */
float player_kd_translation_mult(void);                         /* 0x9ba80 */
/* the damage multiplier of attack type 0 / 1 / 2 as the Xbox returns it on the x87 (the
 * devastating one unrounded); 1 for other types */
double player_attack_damage_mult_x87(int type);
int player_arrow_damage_type(void);                             /* 0x9bad0 */
int player_dev_particle_type(void);                             /* 0x9b950 */
int player_dev_particle_trail_type(void);                       /* 0x9bb30 */
int player_arrow_particle_type(void);                           /* 0x9bc30 */
int player_projectile_type(void);                               /* 0x9bd60 */
void player_dev_trail_color(float *r, float *g, float *b, float *a);   /* 0x9b4d0 */
void player_spd_trail_color(float *r, float *g, float *b, float *a);   /* 0x9b6a0 */
void player_frc_trail_color(float *r, float *g, float *b, float *a);   /* 0x9b720 */
int player_start_weapon_pfx(int slot, int effect, int bone_kind);       /* 0x9bea0 */
void player_stop_weapon_pfx(int slot, int soft);                /* 0x987f0 */
int player_weapon_pfx(int slot);                                /* 0x98840 */
void player_update_perfect_pfx(void);                           /* 0x9bfd0 */
void player_on_leveled_up(void);                                /* 0x988d0 */
void player_update_shoot(float dt);                             /* 0x982f0 */

/* shared helpers */
double player_heading_x87(double p1, double p2);  /* 0x189f0 (x87, unrounded) */
void player_orbit(const Obj *a, float r, float heading, float out[4]);  /* 0xb6090 round the player */
void player_steer_ahead(void);     /* the brain's goto point ahead of the player (handlers' tail) */
int player_anim_test(int input);   /* CAnimStateController::testInput on the player */
void player_brain_target_both(struct Brain *b, Obj *t);     /* CBrain 0x53ae0 (+0x98 and +0x9c) */
void player_connect_hooks(void);
void player_bindings_install(void);   /* player_bindings.c: the scripts' stats / checkpoint commands */   /* prog_hooks.leveled_up -> onLeveledUp */

#endif
