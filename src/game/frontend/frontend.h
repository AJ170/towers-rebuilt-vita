/* The front end: the title / main menu, level select (the map), the upgrade shop between
 * levels, the options and the save / load screens, and ClGame's switch between screens.
 *
 * What is ported is what each screen decides - the choice moved by the pad, what is unlocked,
 * what a move costs and whether it can be bought, where each choice leads, what is written to
 * the game's data - following the Xbox build (Default.xbe; the PS2 symbols name the classes).
 * Nothing here draws: each screen keeps its state in a plain struct and asks the platform
 * through `fe_hooks` for the sounds, particles, animations, films and the picture. The Vita
 * renderer implements `fe_hooks.draw` (and whichever of the others it wants); NULL hooks do
 * nothing, so the logic also runs headless (tests, the oracle).
 *
 * Replaces (Xbox; PS2 in the screen files):
 *   ClGame::tick (the screen switch; PS2 0x15eb00), ClFader::tick 0x3ec40 / setColor 0x3ebe0,
 *   ClTempMenu 0xd0450-0xd06e0 (fe_menu.c), ClGameModeMainMenu (fe_mainmenu.c),
 *   ClGameModeLevelSelect (fe_levelselect.c), ClGameModeBuy (fe_buy.c), ClGameModeOptions
 *   (fe_options.c), ClGameModeLoad / ClGameModeSave (fe_saveload.c), ClGameModeStartup
 *   (fe_startup.c), ClGameModeEndMission (fe_results.c).
 *
 * Screen numbers are the game's own (ClGame +0, the Xbox's 0x4ad050): every screen's "next"
 * field holds one, and 0 means "stay".
 */
#ifndef LOTR_FRONTEND_H
#define LOTR_FRONTEND_H

#include <stdint.h>

enum {
    FE_STAY = 0,
    FE_LEVEL_SELECT = 1,    /* ClGameModeLevelSelect (the map) */
    FE_CREDITS = 2,
    FE_LOAD = 3,
    FE_MAIN_MENU = 4,
    FE_OPTIONS = 5,
    FE_PLAY = 6,            /* ClGameModePlay: a level */
    FE_SAVE = 7,
    FE_STARTUP = 8,         /* the legal screens, language, memory check */
    FE_END_MISSION = 9,     /* the level's results */
    FE_BUY = 10,            /* the upgrade shop */
    FE_STILLS = 11,         /* the concept-art galleries */
    FE_TEST = 16,
    FE_VIEWER = 17          /* (the port's: the character viewer, fe_viewer.c) */
};

/* ---- the pad, as the screens ask for it (ClPad on the Xbox, the game's own numbers) ----
 * The platform fills an FeInput once a frame. `pressed` = getAndDebounce (went down this
 * frame), `repeat` = repeatGetAndDebounce(0.7 s, 0.15 s) (pressed, then auto-repeating while
 * held), `held` = held now, `released` = went up this frame. stick_x / stick_y = the left
 * stick through repeatGetAndDebounceAnalog (0 unless it was just pushed or is repeating;
 * y > 0 = up). `accept` / `back` = the active pad's A or Start / B or Back (Xbox 0xe8aa0 /
 * 0xe8a20), `any` = any button (0xe84d0), `connected` = pad 0 is there (0xe8740). */
enum {
    FE_BTN_BACK = 0,        /* Xbox "Back" (opens Options on the map, leaves Options) */
    FE_BTN_START = 1,
    FE_BTN_UP = 2, FE_BTN_DOWN = 3, FE_BTN_LEFT = 4, FE_BTN_RIGHT = 5,
    FE_BTN_LTRIG = 6, FE_BTN_RTRIG = 7,
    FE_BTN_X = 0xb,         /* the map: Options */
    FE_BTN_A = 0xc,
    FE_BTN_D = 0xd,         /* blocks the screen until released (the "busy" sound 0xa94) */
    FE_BTN_B = 0xe,
    FE_BTN_WHITE = 0xf, FE_BTN_BLACK = 0x10
};
#define FE_BIT(b) (1u << (b))
typedef struct {
    uint32_t pressed, repeat, held, released;
    float stick_x, stick_y;
    uint8_t accept, back, any, connected;
    float dt;               /* seconds since the last frame (ClClock::smDeltaSec) */
    float axis[4];          /* (the port's: both sticks as they are, right and up +: the character viewer) */
} FeInput;

/* ---- what the screens ask of the platform (all may be NULL) ---- */
typedef struct {
    /* playSfx 0xc3640 / forceSfx 0xc3680: returns a handle; pan -1 left .. 1 right */
    int (*sfx)(int id, float pan);
    int (*sfx_playing)(int handle);         /* 0xea390 */
    /* (the port's) an extra hero's line on the character select: as he is shown (0) or chosen (1); a handle, 0 none */
    int (*hero_line)(int extra, int chosen);
    void (*sfx_stop)(int handle);           /* 0xed6a0 */
    void (*music_pause)(void);              /* fadeToPause 0xc35e0 */
    void (*music_resume)(void);             /* fadeToResume 0xc3610 */
    void (*sound_hold)(int on);             /* 0xc35b0 / 0xc35c0: all sound held while the pad is out */
    /* ClFrontEndPfxInterface, by the particle control map's entry (Xbox 0x1b1660 + 0x20 x id;
     * e.g. 0x19 / 0x1a the main menu's glow and swoosh): resetParticle 0xcb590 (x, y in
     * 640 x 480; x = y = -1: 0xcb4c0, where it was), setDrawFlag 0xcb130 (on / off) */
    void (*particle)(int id, int x, int y);
    void (*particle_on)(int id, int on);
    void (*clock)(uint32_t t[2]);           /* the time a game is saved (ClTimeOfDay) */
    /* the credits scroller (0x3f9a0): move it on dt seconds at `speed`; 0 = it has ended
     * (NULL: no credits, ends at once) */
    int (*credits_scroll)(float dt, float speed);
    void (*clock_freeze)(int frozen);       /* ClClock freeze / unfreeze (the pause) */
    /* a checkpoint's hero: HP (0 = keep) and arrows (0 = keep) - the player actor's setHP
     * (vtable +0x9c) and +0x304 */
    void (*player_restore)(int hp, int arrows);
    /* ClFrontEndAnimInterface::setAnimSequence 0xca960 (the heroes on the character select) */
    void (*anim)(int hero_slot, int anim, int loop, int blend);
    void (*play_fmv)(const char *name);     /* ClFMV::playModal (blocks until it ends) */
    void (*help)(int page);                 /* ClDialog::initHelp 0xc9240 (the hint line) */
    void (*leave_front_end)(void);          /* flush the display, reset memory, textures gone */
    void (*coop_set)(int on);               /* (the port's) a game is begun or loaded from the Co-op screen (1) or from the main menu (0) */
    void (*versus_start)(void);             /* (the port's) Start on the Versus set-up: the match's game data, fe_versus */
    void (*draw)(int screen, const void *state);   /* the picture for this frame */
    /* (the port's: the character viewer; NULL: the options do not offer it) how many there are; get one (-1: let the last one go):
       how many movements it has; one's length in seconds */
    int (*viewer_count)(void);
    int (*viewer_load)(int who);
    float (*viewer_length)(int move);
    void (*language)(int i);                /* (the port's: the language chosen on the title) */
    int (*pad_of)(int game_button);         /* (the port's: the pad button (PAD_*) doing it now, -1 none) */
} FeHooks;
extern FeHooks fe_hooks;

/* ---- ClFader (0x10 bytes on the Xbox): the screen's fade ----
 * state 1 fading in (value up to 1, then 2), 2 shown (the screen takes input), 3 fading out
 * (value down to 0, then 4), 4 -> 5 -> 0 one frame each, 0 done (the screen acts on why it
 * faded: its next screen, or its own step). value = how visible the screen is. */
typedef struct { int32_t state; float value, rate; uint8_t r, g, b; } FeFader;
void fe_fader_tick(FeFader *f, float dt);       /* 0x3ec40 */
void fe_fader_in(FeFader *f);                   /* state 1, value 0 */
void fe_fader_out(FeFader *f);                  /* state 3, value 1 */

/* ---- ClTempMenu (0x1c8 bytes): a list with a choice and a scrolled window ---- */
#define FE_MENU_MAX 48
typedef struct {
    uint32_t entry[FE_MENU_MAX];    /* +0x000 the texts (string ids here) */
    uint8_t enabled[FE_MENU_MAX];   /* +0x0c0 */
    uint32_t current;               /* +0x0f0 the choice */
    uint32_t first;                 /* +0x0f4 the first one shown */
    uint32_t count;                 /* +0x0f8 */
    uint8_t cursor;                 /* +0x0fc draw the cursor */
    uint8_t highlight;              /* +0x0fd */
    uint32_t shown;                 /* +0x100 how many fit (5) */
    uint32_t color[FE_MENU_MAX];    /* +0x104 (0xffffffff = the default) */
    uint32_t font;                  /* +0x1c4 */
} FeMenu;
void fe_menu_init(FeMenu *m);                   /* the constructor 0xd0450 */
void fe_menu_clear(FeMenu *m);                  /* clearEntries 0xd04b0 */
int fe_menu_add(FeMenu *m, uint32_t text);      /* addEntry 0xd0510: 0 when full */
int fe_menu_set(FeMenu *m, uint32_t i);         /* setCurrentIndex 0xd0570 */
void fe_menu_set_color(FeMenu *m, uint32_t i, uint32_t argb);  /* setEntryColor 0xd05d0 */
void fe_menu_next(FeMenu *m);                   /* incrementCurrentEntry 0xd05f0 */
void fe_menu_prev(FeMenu *m);                   /* decrementCurrentEntry 0xd0660 */
/* ClDialog::initYesNo 0xc9200: the menu cleared, the title 0x3e, the entries Yes (0x3c) and
 * No (0x3d). (A ClDialog is a ClTempMenu with the title at +0x1c8.) */
void fe_dialog_yes_no(FeMenu *m, int32_t *title);

/* ---- the screens ---- */

/* ClGameModeMainMenu (Xbox 0x78dd0-0x7a2bb, PS2 0x160680-0x162590; object ClGame +0x3864) */
enum { MM_MENU = 0, MM_PRESS_START = 1, MM_TEST = 2, MM_DIFFICULTY = 3, MM_VERSUS = 4, MM_COOP = 5 };   /* (4, 5: the port's Versus set-up and Co-op screen) */
extern const int fe_mm_difficulty_x[4];     /* the difficulties' middles on the new game's row */
enum { MM_NEW_GAME = 0, MM_LOAD_GAME = 1, MM_OPTIONS = 2, MM_CREDITS = 3, MM_VERSUS_ITEM = 4, MM_COOP_ITEM = 5 };   /* (4, 5: the port's) */
/* the port's Versus set-up, on the main menu: its rows, and what was chosen (kept while the program runs) */
enum { VS_ROW_START = 0, VS_ROW_MODE = 1, VS_ROW_HERO = 2, VS_ROW_HERO2 = 3, VS_ROW_HERO3 = 4, VS_ROW_HERO4 = 5, VS_ROW_ARENA = 6, VS_ROW_ROUNDS = 7, VS_ROW_P2 = 8, VS_ROW_P3 = 9, VS_ROW_P4 = 10, VS_ROWS = 11 };
/* the hero 1-3, the arena's mission file, rounds to win (3, 5, 7), who plays player 2 (0 a second controller when there is one,
   else the bot; 1 the bot; 2 a controller) */
typedef struct {
    int hero, arena, rounds, p2;
    int who[4];             /* player 1: 0 - 3 the four heroes, from 4 the cast's of that number (its first four are the heroes again,
                               for the others); player 2: 0 as player 1, 1 + n the cast's nth;
                               players 3 and 4 (their rows only in the modes that have them): 0 as players 1 and 2, 1 + n the cast's nth */
    int cast;               /* how many of the cast can be played (the platform's, guest_gl.h) */
    int p3, p4;             /* who plays players 3 and 4, as p2 (their rows: with so many players; 2 with no controller of his: he stands) */
    int mode;               /* (5: a Troll Battle of four, each for himself; 6: Find the Shield, two players)
                               0 Deathmatch, 1 Troll Battle: cave troll against cave troll, in Balin's Tomb or on Amon Hen;
                               2 Team Deathmatch (players 1 and 3 against 2 and 4), 3 / 4 Free-for-all of three / of four:
                               players 3 and 4 are the bot's, drawn as players 1 and 2 */
} FeVersus;
#define FE_VS_MODES 7
#define FE_VS_TROLL(m) ((m) == 1 || (m) == 5)
#define FE_VS_HEROES(m) ((m) == 2 || (m) == 4 || (m) == 5 ? 4 : (m) == 3 ? 3 : 2)        /* how many play */
#define FE_VS_BASE(w) ((w) < 4 ? (w) + 1 : 1)                  /* whose levels and moves player 1's choice plays with (the cast: Aragorn's) */
#define FE_VS_P2_FREE(w) 1                                      /* the other players can be somebody else beside any first hero (guest_gl.c) */
/* where the set-up's rows are (640 x 480): Start Match under the title, the others in a list (TooTawersRecomp's screen) */
/* a row of the set-up is there (players 3 and 4: in Team Deathmatch and the Free-for-alls), and where: the rows that are, 30 apart */
#define FE_VS_ROW_ON(r) ((r) == VS_ROW_HERO3 || (r) == VS_ROW_P3 ? FE_VS_HEROES(fe_versus.mode) >= 3 : (r) == VS_ROW_HERO4 || (r) == VS_ROW_P4 ? FE_VS_HEROES(fe_versus.mode) >= 4 : 1)
#define FE_VS_ROW_Y(r) fe_vs_row_y(r)
extern FeVersus fe_versus;
static inline int fe_vs_row_y(int r)
{
    if (r == VS_ROW_START) return 74;
    int n = 0;
    for (int i = 1; i < r; i++) n += FE_VS_ROW_ON(i);
    const int more = FE_VS_HEROES(fe_versus.mode);
    return (more >= 4 ? 136 : more == 3 ? 140 : 150) + n * (more >= 4 ? 26 : more == 3 ? 28 : 30);
}
/* the port's Co-op screen, laid out as TooTawersRecomp's: New Game and Load Game, then the rows */
enum { CO_ROW_NEW = 0, CO_ROW_LOAD = 1, CO_ROW_PLAYERS = 2, CO_ROW_DIFF = 3, CO_ROW_HERO2 = 4, CO_ROW_HERO3 = 5, CO_ROW_HERO4 = 6, CO_ROW_ICONS = 7, CO_ROW_ZOOM = 8, CO_ROW_P2 = 9,
       CO_ROW_P3 = 10, CO_ROW_P4 = 11, CO_ROWS = 12 };
typedef struct {
    int players;            /* 2 to 4: players 3 and 4 are their controllers' when connected, else the bot's */
    int difficulty;         /* 0 easy, 1 normal, 2 hard, 3 impossible */
    int icons;              /* P1 / P2 over the heroes */
    int zoom;               /* the camera draws back as they part: 0 off, 1 normal, 2 wide */
    int p2;                 /* player 2 is: 0 automatic (a controller when there is one), 1 the bot, 2 a controller */
    int who2;               /* player 2 looks like: 0 player 1's hero, 1 + n the cast's nth (where the hero's skeleton lets him: beside
                               Aragorn, Isildur and the extra heroes; else as 0) */
    int who3, who4;         /* players 3 and 4 the same (their rows: with so many players) */
    int p3, p4;             /* players 3 and 4 are: as p2 (2 with no controller of his: he stands) */
} FeCoop;
extern FeCoop fe_coop;
/* a row is there (players 3 and 4: with so many), and where: the rows that are, 27 apart (25 with all ten) */
#define FE_CO_ROW_ON(r) ((r) == CO_ROW_HERO3 || (r) == CO_ROW_P3 ? fe_coop.players >= 3 : (r) == CO_ROW_HERO4 || (r) == CO_ROW_P4 ? fe_coop.players >= 4 : 1)
static inline int fe_co_row_y(int r)
{
    if (r < 2) return 66 + r * 28;
    int n = 0;
    for (int i = 2; i < r; i++) n += FE_CO_ROW_ON(i);
    return (fe_coop.players >= 4 ? 128 : fe_coop.players == 3 ? 132 : 136) + n * (fe_coop.players >= 4 ? 23 : fe_coop.players == 3 ? 25 : 27);
}
#define FE_CO_ROW_Y(r) fe_co_row_y(r)
#define FE_MM_ROW 21        /* the main menu's rows this far apart (the Xbox's four: 28; the port's six) */
extern const int fe_versus_arenas[], fe_versus_arena_count;
typedef struct {
    int32_t next;           /* +0x04 */
    int32_t state;          /* +0x10 MM_ */
    int32_t item;           /* +0x14 MM_NEW_GAME ... */
    int32_t difficulty;     /* +0x18 the difficulty's choice (0 easy ... 2 hard; 3 the port's Impossible) */
    uint8_t blocked;        /* +0x1f4 FE_BTN_D held */
    int32_t sfx;            /* +0x1f8 the New Game sound (the screen waits for it) */
    int32_t language;       /* (the port's: the one marked in the title's row) */
    uint8_t to_title;       /* (the port's: back from the list to it) */
    int32_t vs_row;         /* (the port's: the Versus set-up's row) */
    float idle;             /* +0x1fc the attract timer (30 s without a press -> the film) */
    FeFader fade;           /* +0x204 */
    uint8_t pad_gone;       /* 0x4338b4: the controller was pulled */
} FeMainMenu;
void fe_mainmenu_enter(FeMainMenu *m, int prev);    /* 0x79260 */
int fe_mainmenu_tick(FeMainMenu *m, const FeInput *in);    /* 0x799a0: 1 = leave for m->next */
void fe_mainmenu_up(FeMainMenu *m);                 /* 0x790f0 */
void fe_mainmenu_down(FeMainMenu *m);               /* 0x79180 */

/* ClGameModeLevelSelect (Xbox 0x737b0-0x7808c, PS2 0x1c3b30-0x1ca510; object ClGame +8) */
#define LS_ITEMS 28
enum { LS_TYPE_MISSION = 1, LS_TYPE_STILLS = 2, LS_TYPE_FMV = 3, LS_TYPE_CODES = 4 };
typedef struct { int32_t id, type, boxes, first_box, mission; const char *fmv; int32_t subtitle, pad; } LsItem;
/* a film of the map's list: its lines in UI/mainmenu (0 none) */
int fe_film_subtitles(const char *film);
typedef struct { int32_t id, left, right, up, down; } LsNav;
extern const LsItem ls_items[LS_ITEMS];     /* saLevelSelectItemMap (Xbox 0x1a4340) */
extern const LsNav ls_nav[LS_ITEMS];        /* saLevelSelectNavigationMap (Xbox 0x1a4110) */
extern const int32_t ls_char_hero[4];       /* saCharacterMap (Xbox 0x1a40f4): slot -> hero */
extern uint8_t ls_orthanc_cheat;            /* sIsOrthCheatEnabled (Xbox 0x430bbc) */
enum { LS_MENU = 0, LS_MAP = 1, LS_CHARACTER = 2, LS_CONFIRM_YES = 3, LS_CONFIRM_NO = 4, LS_CODES = 5 };
typedef struct {
    int32_t next;           /* +0x004 */
    uint8_t in_menu;        /* +0x00c "quit to the main menu?" (0x41) is up (LS_MENU asks "save?" 0x125) */
    int32_t item;           /* +0x010 the place on the map */
    int32_t mission;        /* +0x014 the mission chosen (-1 for the other places) */
    int32_t character;      /* +0x018 the hero slot on the character select (0-3) */
    int32_t step;           /* +0x020 LS_ */
    FeMenu menu;            /* +0x028 */
    int32_t menu_title;     /* +0x1f0 the menu's title string */
    FeFader fade;           /* +0x200 */
    uint8_t char_dir;       /* +0x210 the way the hero carousel turned (1 = right) */
    int32_t sfx;            /* +0x214 the voice / music handle */
    uint8_t chosen;         /* +0x218 a mission was chosen */
    int32_t f21c;           /* +0x21c */
    uint8_t hero_set;       /* +0x220 the hero for the level is set */
    float f224;             /* +0x224 (1.0) */
    uint8_t blocked;        /* +0x400 */
} FeLevelSelect;
int ls_orthanc_done(void);                  /* 0x73960: mission 11 complete by Aragorn, Legolas or Gimli */
int ls_replay(void);                        /* what is done can be chosen again */
int ls_item_unlocked(uint32_t item);        /* isItemUnlocked 0x739a0 */
int ls_highest_unlocked(void);              /* 0x73be0: the highest unlocked mission 0-12 */
int ls_character_count(void);               /* 0x74f20: 4 once the secret hero is open, else 3 */
void ls_set_mission_file(FeLevelSelect *s); /* 0x73930 */
void ls_navigate(FeLevelSelect *s, int how);    /* handleNavigation 0x74f70: FE_BTN_UP..RIGHT, FE_BTN_A */
void ls_update_mission(FeLevelSelect *s);   /* updateMissionMenu 0x76440 (the decision part) */
void ls_char_right(FeLevelSelect *s);       /* 0x76740 */
void ls_char_left(FeLevelSelect *s);        /* 0x76800 */
void fe_levelselect_enter(FeLevelSelect *s, int prev);   /* 0x768c0 */
int fe_levelselect_tick(FeLevelSelect *s, const FeInput *in);   /* 0x77040 */

/* ClGameModeBuy (Xbox 0x6df60-0x70e70, PS2 0x23a220-0x23f1b0; object ClGame +0x9a78) */
typedef struct {
    int32_t ability;        /* +0x00 the move (ClPlayerAbilities index); 40 ends a tab */
    int32_t need[2];        /* +0x04 moves it needs first (-1 none) */
    int32_t name;           /* +0x0c its string */
    int32_t level;          /* +0x10 the hero's level it needs */
    int32_t cost;           /* +0x14 skill points (0 = given) */
    int32_t icon, anim;     /* +0x18 / +0x1c */
    int32_t text;           /* +0x20 its description */
} ShopEntry;                /* the Xbox's are 0x34 bytes: +0x24 holds the cost as text */
#define SHOP_TABS 5
#define SHOP_ROWS 10
extern const ShopEntry shop_table[4][SHOP_TABS][SHOP_ROWS];   /* saBuyElementMap (Xbox 0x19d6b0) */
int shop_hero_index(int hero);              /* the table's order: Aragorn, Gimli, Legolas, the 4th */
const ShopEntry *shop_entry(int tab, int row);   /* for the current hero */
int shop_affordable(int tab, int row);      /* 0x6e2d0 */
int shop_requirements_met(int tab, int row);    /* 0x6e350: the moves it needs and the level */
int shop_owned(int tab, int row);           /* 0x6e410 */
int shop_buy(int tab, int row);             /* the purchase in tick: the move given, points spent */
#define FE_COST 0x80000000u                 /* a cost row: FE_COST | the points (the Xbox: its text) */
#define FE_LINE_CHECKPOINT 0x40000000u      /* (the port's) the death menu's "Restart from checkpoint" */
enum { BUY_TABS = 0, BUY_CONTINUE = 1, BUY_REPLAY = 2 };     /* focus (+0x594) */
enum { BUY_DLG_NONE = 0, BUY_DLG_CONFIRM = 1, BUY_DLG_NO_POINTS = 2, BUY_DLG_LOCKED = 3, BUY_DLG_SAVE = 4 };
typedef struct {
    int32_t next;           /* +0x004 */
    FeMenu list;            /* +0x010 the tab's moves: their names */
    FeMenu costs;           /* the same rows: the cost (FE_COST | points) or 0xcf ("owned") */
    int32_t dialog;         /* +0x3a0 BUY_DLG_ */
    FeMenu yesno;           /* +0x3a4 the question's ClDialog: Yes / No */
    int32_t dialog_text;    /* +0x56c its title */
    FeFader fade;           /* +0x57c */
    int32_t tab;            /* +0x58c 0-4 */
    uint8_t in_list;        /* +0x590 choosing a move in the tab */
    int32_t focus;          /* +0x594 BUY_ */
    int32_t f598;           /* +0x598 */
    float level_up;         /* +0x59c the level-up show (no input while > 0) */
    float level_up2;        /* +0x5a0 */
    uint8_t blocked;        /* +0x780 */
    int32_t sfx;            /* +0x784 */
    int32_t in_play;        /* +0x788 the shop opened from a level (only buying, then back) */
    uint8_t pad_gone;       /* 0x426af4 */
} FeBuy;
void shop_build_list(FeBuy *b);             /* 0x6ef90 (the rows and their colours) */
void shop_starting_tab(FeBuy *b);           /* setStartingSkillSet 0x6f240 */
void shop_level_up_step(FeBuy *b, float dt);    /* 0x6f440 */
void fe_buy_enter(FeBuy *b, int prev);      /* 0x6f670 */
int fe_buy_tick(FeBuy *b, const FeInput *in);   /* 0x6fca0 */

/* ClGameModeOptions (Xbox 0x7a2f0-0x7b572, PS2 0x162590-0x164430; object ClGame +0x3a74) */
/* (with cheats_menu OPT_SOUND_MODE has the voices' volume, and OPT_FRAMES and OPT_FPS are two rows more: the frames a second and
   their counter) */
enum { OPT_MUSIC = 0, OPT_SFX = 1, OPT_SOUND_MODE = 2, OPT_SUBTITLES = 3, OPT_VIBRATION = 4, OPT_DIFFICULTY = 5, OPT_FRAMES = 6, OPT_FPS = 7,
       OPT_TEXTURES = 8 };
typedef struct {
    int32_t next;           /* +0x04 */
    int32_t back_to;        /* +0x08 the screen it was opened from */
    FeFader fade;           /* +0x10 */
    int32_t in_play;        /* +0x20 opened over a level (the level's pause draws the fade) */
    int32_t row;            /* +0x24 OPT_ */
    uint8_t from_level;     /* +0x28 */
    uint8_t blocked;        /* +0x204 */
    uint8_t pad_gone;       /* 0x435f8c */
    uint8_t cheats;         /* (the port's: the cheats' list is up, cheats.h) */
    int32_t cheat_row, cheat_used;      /* the one chosen; the one that just did its work, -1 */
    int32_t extra;          /* (the port's: the line of extras: 0 the cheats, 1 the character viewer, 2 the survival, 3 the films, 4 the controls) */
    uint8_t films;          /* (the port's: the films' list is up) */
    int32_t film;           /* the one chosen */
    uint8_t controls;       /* (the port's: the controls' page is up) */
    uint8_t control_wait;   /* its row waits for a button */
    int32_t control_row;    /* the one chosen (FE_ROW_*) */
} FeOptions;
/* the extras that are offered (ids as FeOptions.extra), in their order; how many */
int fe_options_extras(const FeOptions *o, int ids[5]);
/* the port's: the actions a button can be given in the options' controls page (the game's button, ClGameConfig's numbering) */
#define FE_CONTROLS 7
/* the page's rows after the moves: the left stick (shown), the right stick (camera / attacks), Start and Select (shown), the game's buttons again */
enum { FE_ROW_LEFT = FE_CONTROLS, FE_ROW_RIGHT, FE_ROW_START, FE_ROW_SELECT, FE_ROW_DEFAULT, FE_CONTROL_ROWS };
typedef struct { const char *name; uint8_t game; } FeControl;
extern const FeControl fe_controls[FE_CONTROLS];
/* the settings themselves (the Xbox's ClGameSound / ClRumbleManager statics) */
typedef struct {
    float music, sfx;       /* 0..1 (0xea4b0 / 0xc30e0) */
    int32_t sound_mode;     /* 0-2 (0xea800): mono, stereo, surround */
    uint8_t subtitles;      /* 0x4acf98: 1 = on (left turns them on; French / German set it) */
    uint8_t vibration;      /* ClRumbleManager (0x1f870) */
    float voices;           /* (the port's) 0..1 */
    uint8_t frames;         /* (the port's) 0 automatic, 1 60 a second, 2 30 */
    uint8_t replay;         /* (the port's) 1: finished levels can be chosen again before Orthanc is done */
    uint8_t fps;            /* (the port's) 1: the frames a second in a corner while a level plays (FPS.CFG) */
    uint8_t textures;       /* (the port's) 0 the disc's, 1 twice as sharp (hd/2x), 2 four times (hd): from the next level on */
    uint8_t buttons[FE_CONTROLS];   /* (the port's) each action's pad button + 1; 0: the game's own */
    uint8_t stick_attacks;  /* (the port's) 1: the right stick attacks and the camera follows by itself, as on the Xbox; 0: it turns the view */
} FeSettings;
/* the port's: a film of the list: its file, the text it goes by (a string; 0: "Trailer"), which of those with that text (0: the only one) */
typedef struct { const char *name; uint16_t text; uint8_t part; } FeFilm;
extern const FeFilm fe_films[];
extern const int fe_film_count;
extern FeSettings fe_settings;
void fe_options_enter(FeOptions *o, int prev);  /* 0x7aaf0 */
int fe_options_tick(FeOptions *o, const FeInput *in);   /* 0x7ad00 */

/* ClGameModeLoad (Xbox 0x780d0-0x78dae; object ClGame +0x3468) and ClGameModeSave (Xbox
 * 0x7cfa0-0x7e500; ClGame +0x8c90). The Xbox chose a memory unit or the hard disk and kept a
 * "RING.SAV" per game in it; the port has one save folder with ten slot files (gamedata.c),
 * so the device step is gone and a row is a slot. */
/* messages (+0x14), the Xbox's numbers: 3 damaged, 4 no saved games (Load), 6 / 7 the save
 * failed, 8 saved */
enum { SL_MSG_NONE = 0, SL_MSG_DAMAGED = 3, SL_MSG_NO_SAVES = 4, SL_MSG_FAILED = 7, SL_MSG_SAVED = 8 };
enum { SL_LIST = 1, SL_CONFIRM = 2 };
#define SL_ROWS 10
typedef struct {
    int32_t next;           /* +0x04 */
    int32_t step;           /* +0x10 SL_LIST, SL_CONFIRM (Save: "save here?" / "overwrite?") */
    int32_t message;        /* +0x14 SL_MSG_ */
    FeFader fade;           /* +0x1f4 */
    int32_t row;            /* +0x208 (Load) / +0x214 (Save) */
    int32_t rows;           /* +0x218 (Load) / 0x436fc8 (Save) */
    int8_t slot_of_row[SL_ROWS];    /* +0x20d (Load): the slot each row shows */
    int32_t prev;           /* +0x210 (Save): the screen it was opened from */
    int32_t sfx;            /* +0x21c (Load) / +0x218 (Save) */
    FeMenu yesno;           /* Save's ClDialog: Yes / No */
    int32_t yesno_title;    /* 0x3e "save here?", 0x43 "overwrite?" */
    uint8_t blocked;        /* +0x3f8 / +0x3f4 */
} FeSaveLoad;
extern int fe_last_slot;    /* the slot loaded or saved last (the Xbox's 0x782a0), -1 none */
void fe_load_enter(FeSaveLoad *s, int prev);    /* 0x78510 */
int fe_load_tick(FeSaveLoad *s, const FeInput *in);     /* 0x78760 */
void fe_save_enter(FeSaveLoad *s, int prev);    /* 0x7d460 */
int fe_save_tick(FeSaveLoad *s, const FeInput *in);     /* 0x7d8d0 */
int fe_after_load(void);                    /* where a loaded game starts: Weathertop or the map */
int fe_after_save(int prev, int saved);     /* where Save (saved = 1) or its Back leads */

/* ClGameModeStartup (Xbox 0x7e530-0x7f37a, PS2 0x168760-0x169bf0; object ClGame +0x9080): the
 * language (when the disc has more than one), the memory check, the legal text (5 s), the
 * publisher films, then the main menu - or, on a first start (no saved game) with a pad in,
 * straight into a new game's prologue. */
enum { SU_LANGUAGE = 0, SU_MEMORY = 1, SU_MEMORY_MSG = 2, SU_LEGAL = 3, SU_LOGOS = 4, SU_LAST = 5 };
extern int fe_language_count;   /* languages on the disc (the Xbox's table 0x8d2404): > 1 asks */
/* the port's: the title asks for the language in place of "press start": how many there are (0: no), the one in use, and what to do with a
   choice (fe_hooks.language) */
extern int fe_title_languages, fe_title_language;
extern int fe_language;         /* 0x8d2400: the language chosen (0-2) */
typedef struct {
    int32_t next;           /* +0x004 */
    int32_t step;           /* +0x010 SU_ */
    float timer;            /* +0x01c the legal text's 5 s (0x174060) */
    FeMenu languages;       /* +0x1f8 */
    int32_t languages_title;    /* +0x3c0 0xb4 */
    FeFader fade;           /* +0x3d0 */
    uint8_t have_save;      /* +0x3f8 a saved game exists */
    uint8_t ready;          /* the Xbox's initialize has run */
} FeStartup;
void fe_startup_enter(FeStartup *s, int prev);  /* 0x7ebe0 (+ initialize 0x7e530) */
int fe_startup_tick(FeStartup *s, const FeInput *in);   /* 0x7f000 */

/* ClGameModeEndMission (Xbox 0x71220-0x736d0, PS2 0x1ca6d0-0x1cdd30; object ClGame +0x9484):
 * the level's results - the kills counted grade by grade (D, C, B, A) while the level's
 * experience is handed out, the kill grade, then Continue (to the shop, or the save question
 * after the prologue and the last level) or Replay. */
#define RS_STEPS 15
typedef struct { float length, left; uint8_t started; } RsStep;   /* Xbox 0x1a3f0c, 16 bytes each */
extern const float rs_step_length[RS_STEPS];    /* -1 = a counting step (it moves on by itself) */
enum { RS_CONTINUE = 0, RS_REPLAY = 1 };
enum { RS_DLG_NONE = 0, RS_DLG_REPLAY = 1, RS_DLG_SAVE = 2 };
typedef struct {
    int32_t next;           /* +0x004 */
    int32_t dialog_text;    /* +0x3a0 */
    FeMenu yesno;           /* the question's ClDialog */
    int32_t dialog;         /* +0x3b0 RS_DLG_ */
    uint8_t no_shop;        /* +0x3b4 (never set: Continue goes to the shop) */
    FeFader fade;           /* +0x3b8 */
    int32_t choice;         /* +0x3c8 RS_CONTINUE / RS_REPLAY */
    int32_t killed;         /* +0x3cc enemies killed */
    float xp_given;         /* +0x3d0 experience handed out so far */
    int32_t mission_xp;     /* +0x3d4 the level's experience */
    int32_t mission_max;    /* +0x3d8 */
    int32_t spendable;      /* +0x3dc skill points to spend */
    float meter;            /* +0x3e0 the grade meter (picture) */
    float shown[4];         /* +0x3e4 the kills counted so far, grade A ... D */
    int32_t count[4];       /* +0x3f4 the kills per grade, A ... D */
    int32_t most;           /* +0x404 */
    int32_t bar_was, bar_span, bar_now;     /* +0x408 / +0x40c / +0x410 the experience bar */
    int32_t step;           /* +0x414 */
    float flash;            /* +0x418 */
    int32_t sfx;            /* +0x420 the counting sound */
    uint8_t blocked;        /* +0x5fc */
    RsStep steps[RS_STEPS]; /* 0x1a3f0c */
    uint8_t done;           /* 0x429030 the count is over */
    int32_t grade;          /* the kill grade shown (0 A ... 3 D) */
    uint8_t pad_gone;       /* 0x429824 */
} FeResults;
void results_data(FeResults *r);            /* 0x71970: the level's numbers (from a level) */
void results_bar(FeResults *r);             /* 0x71780: the experience bar */
void results_step_timer(FeResults *r, float dt);    /* 0x71430 */
void results_update(FeResults *r);          /* 0x72320 (+ 0x71e70): the count, the experience */
void results_skip(FeResults *r);            /* 0x71250: A before the end hurries the waits */
void fe_results_enter(FeResults *r, int prev);  /* 0x71f60 */
int fe_results_tick(FeResults *r, const FeInput *in);   /* 0x72ed0 */

/* ClGameModeCredits (Xbox 0x70e50-0x71200, PS2 0x29e1e0-0x29e6d0; ClGame +0x414): the credits
 * scroll (the text is string 1 on, "1"-"6" lines set the style, "9" ends it: the renderer's,
 * through fe_hooks.credits_scroll); Up held slows it (1), Down speeds it (8), else 2; B leaves. */
typedef struct {
    int32_t next;           /* +0x04 */
    int32_t back_to;        /* +0x14 the screen it came from */
    FeFader fade;           /* +0x18 */
    float speed;            /* the scroll speed (0x3f6b0): 2 (0x173bf4), 1 or 8 */
} FeCredits;
void fe_credits_enter(FeCredits *c, int prev);  /* 0x71010 */
int fe_credits_tick(FeCredits *c, const FeInput *in);   /* 0x71080 */

/* ClGameModeStills (Xbox 0x7f380-0x7f80a, PS2 0x2c9240-0x2c99a0; ClGame +0x3c78): a gallery of
 * ten pictures ("ui\stills1"-"4" by gcfg_stills_index), Left / Right, B back to the map. */
typedef struct {
    int32_t next;           /* +0x04 */
    FeFader fade;           /* +0x10 */
    int32_t picture;        /* +0x20 0-9 */
    int32_t gallery;        /* gcfg_stills_index(): 0-3 */
    int32_t sfx;            /* +0x24 */
    uint8_t blocked;        /* +0x200 */
} FeStills;
void fe_stills_enter(FeStills *s, int prev);    /* 0x7f450 */
int fe_stills_tick(FeStills *s, const FeInput *in);     /* 0x7f5a0 */

/* (the port's) the character viewer */
typedef struct {
    FeFader fade;
    int32_t next, who;
    int32_t wait;           /* frames until he is read from the disc */
    int32_t moves, move;    /* how many; the one shown */
    float t;                /* seconds into it */
    int32_t from;           /* the one before, blended out (-1 none) */
    float from_t, blend;    /* 1: the new one alone */
    int32_t row;            /* 1: one after the other; 0: the same one round and round */
    float turn, nearer, up;
} FeViewer;
void fe_viewer_enter(FeViewer *v, int prev);
int fe_viewer_tick(FeViewer *v, const FeInput *in);

/* ClGameModePlay's own front-end part (Xbox 0x7b850-0x7cab6, PS2 0x164430-0x166730): the pause
 * menu (Options / Quit / Upgrades and "quit?"), the death menu (restart / quit), the cheat
 * codes' jumps, and where a finished level goes. The level itself is not here: whoever ports
 * ClGameModePlay::tick calls fe_play_frame once a frame with the level's outcome. */
extern uint8_t fe_cheat_pause, fe_cheat_goto_map, fe_cheat_goto_menu, fe_cheat_level_end;
                            /* ClCheatCodes msPauseCheatOn / msGotoLevelSelect / msGotoMainMenu /
                             * msGotoLevelEnd (Xbox 0x43c5c7 / 0x43c5c4 / 0x43c5c6 / 0x43c5c5) */
/* the level's outcome (Xbox 0xf2ff0): 0 still playing, 1 won, 2 / 3 failed (play it again),
 * 5 the hero died, 6 on to mission file 13 */
enum { PLAY_GOING = 0, PLAY_WON = 1, PLAY_FAILED = 2, PLAY_FAILED2 = 3, PLAY_DIED = 5, PLAY_ON_TO_13 = 6 };
typedef struct {
    int32_t next;           /* Play +0x004 */
    uint8_t confirm;        /* +0x00c "quit?" is up */
    FeMenu menu;            /* +0x4830 the pause list (title +0x49f8 = 0x18) */
    int32_t menu_title;
    FeMenu quit;            /* "quit?" Yes / No */
    int32_t quit_title;
    FeMenu death;           /* +0x4be0 the death list (title +0x4da8 = 0x99) */
    int32_t death_title;
    FeFader fade;           /* +0x4db8 the level's fade: when it is out, the level is left */
    int32_t start_delay;    /* +0x4dcc frames Start is ignored */
    uint8_t paused;         /* +0x4ddc */
    uint8_t menu_up;        /* +0x4ddd */
    uint8_t dead;           /* +0x4dde */
    uint8_t restart;        /* +0x4de1 */
    uint8_t pad_gone;       /* 0x435fdc */
} FePlay;
void play_pause_menu(FePlay *p);            /* 0x7b880: Options (0x12), Quit (0x97), Upgrades (0x96) */
void play_death_menu(FePlay *p);            /* 0x7b8f0: restart the level (0x9a) / from the
                                             * checkpoint (0x9c), quit (0x9b) */
void play_pause_close(FePlay *p);           /* 0x7b850 */
void play_pause_open(FePlay *p, const FeInput *in);     /* in tick: Start pressed */
int play_pause_input(FePlay *p, const FeInput *in);     /* 0x7b950: 1 = leave the level */
int play_death_input(FePlay *p, const FeInput *in);     /* 0x7bfc0: 1 = leave the level */
int play_level_over(FePlay *p, int outcome);    /* the end of tick: 1 = leave for p->next */
int fe_quit_to(void);                       /* quitting: the map, or the main menu early on */
/* one frame of the level's front-end part: 1 = leave the level for p->next. `in_cinematic`:
 * a film or cut scene is running (Start doesn't pause, 0xe94d0). */
int fe_play_frame(FePlay *p, const FeInput *in, int outcome, int in_cinematic);
void fe_play_enter(FePlay *p);              /* the front-end part of ClGameModePlay::enter */

/* The level screen's own decisions (ClGameModePlay enter 0x7cad0 / exit 0x7b6b0, and ClGameConfig's
 * level tables): which level a mission file is, its films, what a checkpoint restores, what
 * leaving keeps. Loading and running the level itself is the world's (world_load_level ...). */
#define FE_MISSION_FILES 15
extern const char *const fe_level_names[FE_MISSION_FILES];  /* 0x17b7a4: "00ISUL1" ... */
const char *fe_level_intro_film(int mission_file);  /* 0xd1bd0 (NULL: none) */
const char *fe_level_outro_film(int mission_file);  /* 0xd1be0 */
const char *fe_level_bundle(int mission_file);      /* 0xd1a70: "worlds\<name>" (to add the
                                                     * platform's ".bff" / ".bfa") */
typedef struct {
    const char *intro;      /* +0x4dd4 the film before the level (none from a checkpoint) */
    const char *outro;      /* +0x4dd8 the film after it (played on the way to the results) */
    int from_checkpoint;    /* the respawn data had a checkpoint */
} FeLevelStart;
/* entering a level fresh (not back from Options / the shop): the hero's kill meter and perfect
 * timer cleared, the respawn data cleared unless a checkpoint was reached (then its films are
 * skipped and, once the level is loaded, fe_level_restore puts the hero back as he was there) */
void fe_level_begin(FePlay *p, FeLevelStart *s);
void fe_level_restore(void);                /* the checkpoint: HP, arrows, experience, kills */
/* leaving (exit 0x7b6b0): quitting to the map forgets the level (Commit 0; the prologue gives
 * Aragorn his own moves back); on to the results plays the level's ending film; when the level
 * is really left (not for Options / the shop) a level that was restarted clears the respawn */
void fe_level_end(FePlay *p, const FeLevelStart *s);

/* ---- ClGame: the screens and the switch between them ---- */
typedef struct {
    int32_t screen;         /* +0x0 the current screen (FE_) */
    FeMainMenu main_menu;
    FeLevelSelect level_select;
    FeBuy buy;
    FeOptions options;
    FeSaveLoad load, save;
    FeStartup startup;
    FeResults results;
    FeCredits credits;
    FeStills stills;
    FeViewer viewer;
} FeGame;
extern FeGame fe_game;
void fe_start(int screen);                  /* ClGame::initialize: enter the first screen */
/* ClGame::tick: one frame of the current screen; when it says so, leave it and enter its
 * next screen with the old one's number. A level (Play) is not ported here: it is
 * reported through `fe_other`: it returns the next screen, or 0.
 * (A level - FE_PLAY - is the game itself: fe_other runs it.) */
extern int (*fe_other)(int screen, int prev, const FeInput *in, int entering);
int fe_tick(const FeInput *in);             /* returns the screen now current */

#endif
