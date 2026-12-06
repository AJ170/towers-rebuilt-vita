/* ClCheatCodes: the codes typed on the pause screen (both triggers held, then four buttons).
 *
 * Replaces (Xbox / PS2): initialize 0xc5b30 / 0x296c10, tick 0xc5b50 / 0x296910, and the
 * effects activateLevel2..5Skills 0xc5760 / 0xc5840 / 0xc5920 / 0xc59f0 (the PS2's
 * 0x2972d0 / 0x297180 / 0x297040 / 0x296f10), the first skills 0xc5700 (inlined on the PS2),
 * activateMiniEnemies 0xc5ab0 (CYoGameData 0xf5750), activateInfiniteMissiles 0xc5ac0,
 * activateAlwaysDevastating 0xc5ad0, activateRestoreMissiles 0xc5ae0, activate100Exp 0xc5b00,
 * activateRestoreHealth 0xc5d30, activateCheatInvulnerable 0xc5d60, activateAllSkills 0xc5d90,
 * activateSlowMotion 0xc5de0.
 *
 * The tick (Xbox; the PS2 wants all four shoulder buttons): while Left trigger (6) and Black
 * (0x10) are held, the first of Up, Down, Left, Right, X, A, D, B (2-5, 0xb-0xe) taken with
 * getAndDebounce this frame is added to the entry; after four the entry is matched against the
 * 13 codes (scCodes, Xbox 0x1b13d0: four buttons, the effect, a condition). A match takes the
 * triggers and White / Black (getAndDebounce: they count as used until let go, so a new code
 * needs them pressed again) and returns 1; the effect runs with the sound 0xd9 unless the
 * condition says no (1: never; 2: only once the fourth hero's last mission, 12, is done). Let
 * go of a trigger and the entry starts again. Returns 1 only on a match.
 *
 * The code list is game data: cheats_load reads it from the user's own Default.xbe (data root
 * "default.xbe"; cheats_initialize tries once). Without it no code matches.
 */
#ifndef LOTR_CHEATS_H
#define LOTR_CHEATS_H

#include <stddef.h>
#include <stdint.h>

struct Obj;

#define CHEAT_CODES 13
typedef struct {
    int32_t button[4];          /* +0x00 the ClPad buttons in order */
    uint32_t effect;            /* +0x10 the Xbox function (one of the CHEAT_FX_ addresses) */
    int32_t need;               /* +0x14 0 always, 1 never, 2 the game finished (0xd2420(12, 4)) */
} CheatCode;

/* the effects, by their Xbox address in the table */
enum {
    CHEAT_FX_LEVEL2 = 0xc5760, CHEAT_FX_LEVEL3 = 0xc5840, CHEAT_FX_LEVEL4 = 0xc5920,
    CHEAT_FX_LEVEL5 = 0xc59f0, CHEAT_FX_MINI = 0xc5ab0, CHEAT_FX_INF_MISSILES = 0xc5ac0,
    CHEAT_FX_DEVASTATING = 0xc5ad0, CHEAT_FX_MISSILES = 0xc5ae0, CHEAT_FX_EXP = 0xc5b00,
    CHEAT_FX_HEALTH = 0xc5d30, CHEAT_FX_INVULNERABLE = 0xc5d60, CHEAT_FX_ALL_SKILLS = 0xc5d90,
    CHEAT_FX_SLOW = 0xc5de0
};

extern CheatCode cheat_codes[CHEAT_CODES];  /* scCodes (Xbox 0x1b13d0), from the .xbe */
extern int32_t cheat_entry[4];              /* sCurSequence (0x43c5b0) */
extern int32_t cheat_entry_index;           /* sEntryIndex (0x43c5c0) */
extern uint8_t cheat_mini_enemies;          /* CYoGameData's mini-enemies switch (0x8d24dc) */

/* what the cheats reach outside (NULL: the port's own / nothing) */
typedef struct {
    /* ClPad on the active pad: get 0xe88b0 and getAndDebounce 0xe8960 (the game's button
     * numbers, FE_BTN_). NULL: the built-in pad below. */
    int (*held)(int button);
    int (*pressed)(int button);
    void (*sfx)(int id);                    /* forceSfx 0xc3680 (id, 1, 0, 0, 1, 0, 1) */
    /* ClClock: smDevSlow (0x4b8b80), devSlow 0xe3530, devUnslow 0xe3610 */
    int (*dev_slowed)(void);
    void (*dev_slow)(void);
    void (*dev_unslow)(void);
    /* the mini-enemies switch on one bad guy (type 3): CActor vtable +0x1c (0x869a0, its model) */
    void (*mini_enemy)(struct Obj *o, int on);
} CheatHooks;
extern CheatHooks cheat_hooks;

/* The built-in pad, used when cheat_hooks.held / pressed are NULL: call once a frame with the
 * buttons held (FE_BIT(FE_BTN_..)); a button the cheats took stays used until it is let go
 * (as ClPad's used mask, Xbox 0x6b2784, cleared by the pad update 0xe7db0). cheat_pad_taken =
 * the buttons the cheats took since the last cheats_pad_frame (the rest of the pause should not
 * see them pressed). */
void cheats_pad_frame(uint32_t held);
extern uint32_t cheat_pad_held, cheat_pad_used, cheat_pad_taken;

int cheats_load(void);                      /* the code list from the data root's default.xbe */
int cheats_load_xbe(const uint8_t *xbe, size_t len);
void cheats_initialize(void);               /* 0xc5b30: entry and the jump flags cleared */
int cheats_tick(void);                      /* 0xc5b50: 1 = a code was matched */
void cheats_activate(uint32_t effect);      /* one effect by its Xbox address */

/* ---- the port's own: the same cheats as a list (the options' page, in place of the vibration: fe_options.c). All of them, with
 * the game finished or not. The first CHEAT_SWITCHES are on or off and stay so from level to level until the program ends (the
 * Xbox forgets them with the level); the others do their work once, in a level. */
#define CHEAT_ROWS 14
#define CHEAT_SWITCHES 6           /* (the last one is the map's, no cheat of the Xbox's: fe_settings.replay, kept with the settings) */
extern int cheats_menu;                     /* 1: the list is there */
const char *cheats_row_name(int row);
int cheats_row_on(int row, int in_level);   /* a switch: 1 on, 0 off; the others -1 */
void cheats_row_use(int row, int in_level);
void cheats_level_start(void);              /* the switches that are on, for a level that just started */

#endif
