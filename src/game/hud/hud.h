/* ClHud and ClHudData: what the in-game display decides (not its drawing).
 *
 * The Xbox HUD (which the port follows; its layout differs from the PS2's) keeps 21 "elements",
 * each a list of 0xDC-byte records ("controls": a box, a texture, a text, an arc) copied from
 * templates in the executable; every frame ClHud::tick moves, resizes, recolours and shows or
 * hides those records, and the drawing (0xCF450 through 0xC8940; the Vita session's hud_gl.c)
 * draws the records of the switched-on elements. This module is that state machine.
 *
 * For the drawing (as 0xCF450): when hud.draw_hud is set, for every element e in order 0..20
 * with hud_enabled(e), draw its records (hud_element) in order, skipping those not shown; a
 * record's texture is hud_texture_slot(tex) (the level's tag-350 asset name, -1 none); a text
 * record (type 0) shows the string HUD_TEXT_ID(text) when text is set, else its own buf. The
 * letterbox (hud.letterbox_state / _timer / _time) and the fader are drawn after the HUD.
 *
 * Xbox functions (PS2 names from SLUS_205.78's symbols):
 *   initialize 0xCF4B0 (copies the templates 0xC88A0, the textures as initTextures 0xCCC10),
 *   tick 0xCFC50, updatePlayerElement 0xCCF30 (+ its health bar 0xCBB80),
 *   updateExperienceElement 0xCF9A0 (+ the kill-grade pop-up 0xCD2A0, the kill meter 0xCF910 /
 *   0xCD420 / 0xCE250, the ability pop-up 0xCD570), updateAuxElement 0xCD650 (+ its portrait
 *   0xCBDE0), updateMeter 0xCBA90, updateReverseMeter 0xCBCD0, the experience gain 0xCBD60,
 *   update17TopElement 0xCE110, updateVillagerRescue 0xCE330, updateControllerHud 0xCE470,
 *   the orc health 0xCE770, the bosses (Sharku 0xCED00, Troll 0xCEE90, Saruman 0xCE810, Lurtz
 *   0xCE9C0, Orthanc 0xCF1B0, Watcher 0xCF020, Catapult 0xCEB50), enableElement 0xCC450,
 *   disableElement 0xCC820, toggleElement 0xCC830, usedAbility 0xCCB30, the kill grade 0xCB9D0,
 *   getNumHPUpgrades 0xCCA50, the 17-top meter 0xCC860 / 0xCC890 / 0xCC8F0 / 0xCC900 / 0xCC910,
 *   the orc health setters 0xCC920 / 0xCC930 / 0xCC940 / 0xCCA40 / 0xCC980 / 0xCC990,
 *   setHudMeterFlashRate 0xCC950, toggleLadderIndicator 0xCC9A0, incVillagerRescue 0xCC9C0, setOrthancFloor
 *   0xCCB00, toggleControllerButtonFlash 0xCC350, the letterbox 0xCC3A0 / 0xCC3F0.
 *   ClHudData: initialize 0xD2D60, setIsAuxOn 0xD30F0, setAuxObj 0xD2E80, the aux getters 0xD2FA0 (name),
 *   0xD3010 (health), 0xD3080 (max health), 0xD3440 (on), getAuxShifted 0xD34B0, resetAux
 *   0xD34D0, update 0xD3530.
 */
#ifndef LOTR_HUD_H
#define LOTR_HUD_H

#include <stddef.h>
#include <stdint.h>

struct Obj;

/* ---- a record (Xbox layout, 0xDC bytes) ---- */
typedef struct {
    int32_t index;              /* +0x00: its number in the element */
    int32_t type;               /* +0x04: 0 text, 2 / 3 / 8 textured box, 4 cropped, 5 plain box,
                                          6 / 7 arc (see the drawing) */
    int32_t x, y, w, h;         /* +0x08 .. +0x14: 640 x 480 screen units */
    int32_t tu, tv;             /* +0x18, +0x1C: the texture's extent in texels */
    uint32_t argb;              /* +0x20: colour (A, B, G, R: red is the lowest byte; the alpha is the top byte, +0x23) */
    uint8_t shown;              /* +0x24 */
    uint8_t pad25[3];
    int32_t align, font, shadow;    /* +0x28, +0x2C, +0x30 */
    uint32_t text;              /* +0x34: the text: HUD_TEXT_STRING(id) (a pointer on the Xbox) or 0 */
    uint16_t buf[64];           /* +0x38: its own text (UTF-16), e.g. the arrow count */
    uint32_t tex;               /* +0xB8: texture handle (hud_texture[] below; 0 none) */
    int32_t fbc, fc0;           /* +0xBC, +0xC0 */
    int32_t crop[4];            /* +0xC4 .. +0xD0 */
    float sweep, start;         /* +0xD4, +0xD8: an arc's sweep and start angle (radians) */
} HudControl;

#define HUD_TEXT_STRING(id) (0x80000000u | (uint32_t)(id))   /* a string of the string table */
#define HUD_TEXT_ID(t) ((t) & 0x7fffffffu)

enum {
    HUD_PLAYER, HUD_EXPERIENCE,     /* 0 the health sword and the arrows, 1 the kill meter, the
                                       experience bar and the pop-ups */
    HUD_AUX1, HUD_AUX2, HUD_AUX3, HUD_AUX4, HUD_AUX5, HUD_AUX6, HUD_AUX7, HUD_AUX8,
                                    /* 2-9 the friends' / targets' health bars (ClHudData's aux) */
    HUD_17TOP,                      /* 10 the level-17 (Helm's Deep wall) meter */
    HUD_VILLAGERS,                  /* 11 the villagers to rescue (Westfold) */
    HUD_CONTROLLER,                 /* 12 the controller pictures (the tutorial's) */
    HUD_ORC_HEALTH,                 /* 13 the orcs left (the count and the kill clock) */
    HUD_SHARKU, HUD_TROLL, HUD_SARUMAN, HUD_LURTZ, HUD_ORTHANC, HUD_WATCHER, HUD_CATAPULT,
    HUD_ELEMENTS                    /* 21 */
};
#define HUD_AUX_COUNT 8
#define HUD_TEXTURES_MAX 0x72

/* ---- the state (each field names its Xbox address) ---- */
typedef struct {
    uint8_t enabled[HUD_ELEMENTS];  /* 0x4a559c msaIsElementEnabled (the aux elements' are copied
                                       from ClHudData every tick) */
    uint8_t draw_hud;               /* 0x4a8c74 mDrawHUD (the "GRAPHICS/Draw HUD" debug switch) */
    float health_flash;             /* 0x4a90c4 msHealthFlashTimer: 0.4 s, round and round */
    /* the player element */
    int32_t last_arrows;            /* 0x4a82bc */
    float arrow_flash;              /* 0x4a8488 msProjectileFlashTimer */
    int32_t cur_hp, last_hp, max_hp;    /* 0x4a55e0, 0x4a84b4, 0x4a5ea8 */
    float main_flash;               /* 0x4a90c8 msMainFlashTimer */
    int32_t upgrade_length;         /* 0x4a55e4 msUpgradeMaxLength: the bar's extra length */
    /* the experience element */
    int32_t xp_needed;              /* 0x4a3750 this level's experience span (10000 at level 9) */
    int32_t xp_cur, xp_last;        /* 0x4a848c, 0x4a7e18 */
    float level_up_timer;           /* 0x4a79b4: 7 s after a level up */
    float meter_last, meter_cur;    /* 0x4a7e60, 0x4a6c80: the kill meter */
    float meter_max;                /* 0x4a82b8 msMaxGradeMeter (100) */
    float meter_rise;               /* 0x4a79bc: 0.5 s glow when the meter rises */
    float grade_timer;              /* 0x4a5598 msGradeTimer: the kill-grade pop-up */
    float combo_timer;              /* 0x4a55b8 msComboTimer: the ability-name pop-up */
    /* the aux elements */
    float aux_white[HUD_AUX_COUNT];     /* 0x4a55c0 msAuxWhiteTimer: 1 s white as one comes on */
    float aux_hurt[HUD_AUX_COUNT];      /* 0x4a5a34: 0.28 s after it lost health */
    float aux_flash_rate[HUD_AUX_COUNT];    /* 0x4a3754 msAuxMeterFlashRate (only [0] is ever set) */
    float aux_flash[HUD_AUX_COUNT];     /* 0x4a8490 msAuxMeterFlashTimer */
    int32_t aux_cur[HUD_AUX_COUNT], aux_last[HUD_AUX_COUNT], aux_max[HUD_AUX_COUNT];
                                    /* 0x4a7e40, 0x4a7e1c, 0x4a6c84 */
    /* the 17-top meter */
    int32_t top_cur, top_max, top_shown;    /* 0x4a79b8, 0x4a7e3c, 0x4a72c4 */
    uint8_t top_flash;              /* 0x4a3774 msIs17TopMeterFlash */
    float top_timer, top_rate_timer, top_max_time;  /* 0x4a72c8, 0x4a32f4, 0x4a32f8 */
    /* the orcs' count */
    int32_t orc_max, orc_cur;       /* 0x4a82b4, 0x4a32fc */
    float orc_flash_rate;           /* 0x4a79c0 */
    float orc_kill_max, orc_kill_cur;   /* 0x4a5594, 0x4a1ad4 (not reset by initialize) */
    /* the villagers */
    int32_t villagers;              /* 0x4a55bc msNumAliveVillagers (8) */
    float villager_timer;           /* 0x4a6ca4 */
    /* the controller pictures */
    uint8_t ctrl_flash;             /* 0x4a6cb8 msControllerFlashOverride */
    int32_t ctrl_button;            /* 0x4a1acc (not reset by initialize) */
    float ctrl_timer;               /* 0x4a1ad0 msControllerTimer */
    int32_t target_kind, target_anim;   /* 0x4a55b4, 0x4a1f24 (msCurrEnemyID / AnimID, -1) */
    /* Orthanc */
    int32_t orthanc_floor, orthanc_last;    /* 0x4a6300, 0x4a84b0 (the last: not reset) */
    float orthanc_timer;            /* 0x4a6c7c */
    /* the bosses */
    int32_t boss_last, boss_last2, boss_max;    /* 0x4a62fc, 0x4a7e14, 0x4a5ea4 */
    float boss_hurt;                /* 0x4a374c */
    int32_t f4a0390;                /* 0x4a0390, 0x4a6cbc: zeroed by initialize, not used */
    float f4a6cbc;
    /* the letterbox */
    int32_t letterbox_state;        /* 0x1bae60 sLetterBoxState: 0 closing, 1 opening, 2 shut, 3 open */
    float letterbox_timer, letterbox_time;  /* 0x4a90cc, 0x4a90d0 */
    float two_pi;                   /* 0x4a90d4 (2 x pi, set by a static constructor) */
    /* the in-game fader, a ClFader at 0x4a6ca8 (ticked at the end of tick, set by setInGameFader
       0xCF3B0 = the SetInGameFader command, its colour by initialize): state 0 all black, 1
       fading in, 2 clear, 3 fading out, then 4 -> 5 -> 0; alpha = how clear the picture is (the
       drawing 0x3ecd0 covers the screen with the colour at 255 x (1 - alpha) unless state 2) */
    int32_t fader_mode;             /* 0x4a6ca8 */
    float fader_alpha, fader_rate;  /* 0x4a6cac, 0x4a6cb0 */
    uint8_t fader_rgb[3];           /* 0x4a6cb4 */
} Hud;
extern Hud hud;

/* The texture handles (0x4a82c0: one per tag-350 asset name of the level; 0 = none). The port
   puts asset name + 1 there (hud_textures_from); the drawing maps a handle back with
   hud_texture_slot. */
extern uint32_t hud_texture[HUD_TEXTURES_MAX];
static inline int hud_texture_slot(uint32_t handle) { return handle ? (int)handle - 1 : -1; }

/* What the HUD reaches outside itself (NULL = nothing happens / a neutral answer). */
typedef struct {
    void (*sfx)(int sound);             /* ClGameSound::playSfx 0xc3640 (sound, 1, 0, 0, 1, 0) */
    /* the player's target (ClPlayer 0x98860 / 0x98890: brain +0x98, if an actor: its enemy type
       +0x2f0, its animation state): -1 without one */
    int (*target_kind)(void);
    int (*target_anim)(void);
    /* a string of the string table (ClStrDbase::ClStrList::getString 0x3fa60 on 0x3a7b44), for
       the texts the HUD builds itself (Orthanc's floor) */
    const uint16_t *(*string)(uint32_t id);
    /* CActor::GetMaxHealth (vtable +0xa4); NULL: the port's own (hud_elements.c) */
    int (*max_health)(const struct Obj *o);
} HudHooks;
extern HudHooks hud_hooks;

/* ---- the game's calls ---- */
/* The records' templates are read from the user's own Default.xbe (data root "default.xbe"),
   once, by hud_load_layout (1 = read; 0 = missing or not the Xbox game's: logged, and the HUD's
   records stay empty), or from an .xbe already in memory by hud_load_layout_xbe. hud_initialize
   calls hud_load_layout itself the first time. */
int  hud_load_layout(void);
int  hud_load_layout_xbe(const uint8_t *xbe, size_t len);
void hud_initialize(void);                      /* 0xCF4B0 (the textures from hud_texture[]) */
void hud_init_textures(void);                   /* 0xCCC10 */
/* hud_texture[] from the level's HUD textures: present[name] != 0 for each tag-350 asset name */
void hud_textures_from(const uint8_t *present, int n);
void hud_tick(float dt);                        /* 0xCFC50; dt = ClClock's frame time */

void hud_enable_element(int e);                 /* 0xCC450 */
void hud_disable_element(int e);                /* 0xCC820 */
void hud_toggle_element(int e, int on);         /* 0xCC830 */
int  hud_enabled(int e);

void hud_used_ability(int ability);             /* 0xCCB30 (player_hooks.hud_used_ability) */
void hud_kill_grade(int grade);                 /* 0xCB9D0 (the kill's grade pop-up, 0 = A .. 3) */
int  hud_num_hp_upgrades(void);                 /* 0xCCA50 */

void hud_set_17top_max(int max);                /* 0xCC860 */
void hud_set_17top_curr(int cur);               /* 0xCC890 */
void hud_set_17top_max_flash_time(float t);     /* 0xCC8F0 */
int  hud_17top_max(void);                       /* 0xCC900 (damage_hooks.meter_max) */
int  hud_17top_curr(void);                      /* 0xCC910 (damage_hooks.meter_now) */
void hud_toggle_ladder_indicator(int i, int on);    /* 0xCC9A0 */

void hud_set_orc_health_max(int n);             /* 0xCC920 */
void hud_set_orc_health_curr(int n);            /* 0xCC930 */
void hud_set_orc_flash_rate(float t);           /* 0xCC940 */
void hud_set_orc_kill_timer_max(float t);       /* 0xCC980 */
void hud_set_orc_kill_timer_curr(float t);      /* 0xCC990 */
void hud_dec_orc_health(void);                  /* 0xCCA40 */
void hud_set_meter_flash_rate(int element, float rate); /* 0xCC950 */
void hud_inc_villager_rescue(void);             /* 0xCC9C0 */
void hud_set_orthanc_floor(int floor);          /* 0xCCB00 */
void hud_toggle_controller_flash(int button, int on);   /* 0xCC350 */
void hud_letterbox_on(float t);                 /* turnOnLetterBox 0xCC3A0 */
void hud_letterbox_off(float t);                /* turnOffLetterBox 0xCC3F0 */
void hud_letterbox_tick(float dt);               /* (tick's letterbox part) */
void hud_fader_tick(float dt);                   /* ClFader::tick 0x3ec40 on the in-game fader */
void hud_set_in_game_fader(float t, uint32_t mode);   /* setInGameFader 0xCF3B0 */
void hud_bindings_install(void);                /* hud_bindings.c: the scripts' HUD commands */

/* ClHudData: the aux slots (a friend or a target shown with a health bar) */
void hud_data_initialize(void);                 /* 0xD2D60 */
void hud_data_set_aux_obj(const char *name, struct Obj *o);     /* 0xD2E80 */
void hud_data_set_is_aux_on(int on, struct Obj *o);  /* 0xD30F0 (shifts the slots up on off) */
void hud_data_reset_aux(void);                  /* 0xD34D0 */
void hud_data_update(void);                     /* 0xD3530 */
int  hud_data_aux_on(int i);                    /* 0xD3440 */

/* The hero's death (CActor::Die on the player, after the camera's part): every element off
   (disableElement 0 .. 0x14) and the aux slots cleared (resetAux). */
void hud_player_death(void);

/* Connects the HUD to the game's hooks: player_hooks.hud_used_ability (usedAbility 0xccb30),
   player_hooks.hud_kill (0xcb9d0), damage_hooks.meter_now / meter_max (the 17-top meter) and
   actor_hooks.player_death (wrapped: the camera's death view, set by camera_connect_hooks, runs
   first - call this after it). */
void hud_connect_hooks(void);

/* For the drawing: an element's records (count in *n). */
HudControl *hud_element(int e, int *n);

/* ClHudData's values (Xbox 0x4acaf0 .. 0x4acbb8), as update leaves them */
typedef struct {
    int32_t hero_damage_kind;           /* 0x4acb84 the hero's stats +0x80 */
    int32_t hp, max_hp;                 /* 0x4acb80, 0x4acb14 the player's (vtable +0x98 / +0xa4) */
    int32_t arrows, max_arrows;         /* 0x4acbb0, 0x4acb7c the player's +0x304 / +0x306 */
    int32_t skill_points;               /* 0x4acb3c the mission's experience + stats +0x64 */
    int32_t f4acb6c;                    /* 0x4acb6c (100000) */
    int32_t experience;                 /* 0x4acafc the mission's experience + stats +0x6c */
    /* the eight aux slots, in their order on screen */
    struct Obj *obj[HUD_AUX_COUNT];     /* 0x4acbac 0x4acba0 0x4acb24 0x4acb98 0x4acb9c 0x4acb8c
                                           0x4acb58 0x4acb1c */
    const char *name[HUD_AUX_COUNT];    /* 0x4acaf4 0x4acb44 0x4acb10 0x4acb08 0x4acb88 0x4acb0c
                                           0x4acaf0 0x4acb2c */
    uint8_t on[HUD_AUX_COUNT];          /* 0x4acb70 0x4acb40 0x4acb71 0x4acb48 0x4acb78 0x4acb90
                                           0x4acb49 0x4acbb8 */
    int32_t hp_of[HUD_AUX_COUNT];       /* 0x4acb50 0x4acb28 0x4acb64 0x4acb04 0x4acb5c 0x4acb60
                                           0x4acb4c 0x4acba8 */
    int32_t max_of[HUD_AUX_COUNT];      /* 0x4acb68 0x4acb74 0x4acb18 0x4acba4 0x4acb20 0x4acb00
                                           0x4acb30 0x4acbb4 */
    uint8_t shifted;                    /* 0x4acb41 (the slots moved up; read and cleared by tick) */
    /* the boss bar: up to three objects summed */
    struct Obj *boss[3];                /* 0x4acb34, 0x4acb38, 0x4acb54 */
    int32_t boss_hp, boss_max;          /* 0x4acaf8, 0x4acb94 */
} HudData;
extern HudData hud_data;

#endif
