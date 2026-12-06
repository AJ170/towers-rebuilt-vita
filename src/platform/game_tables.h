/* The game's own data tables the renderer needs - the front end's widget-record templates, the
 * map's and the shop's small tables, the front-end particle control table, the player HUD's
 * template, the loading screens' layouts - read at start-up from the user's own disc
 * (xbox/default.xbe in the data folder; the PS2 loading screens from SLUS_205.78 in it), never kept in
 * the port. Only where each table is (its address and size) is written here.
 *
 * gt_load() reads them all once (later calls return at once); on a missing or wrong file it logs
 * which file is needed and the tables stay zero (nothing is drawn from them). Every accessor
 * calls it, so callers need not.
 */
#ifndef LOTR_GAME_TABLES_H
#define LOTR_GAME_TABLES_H

#include <stdint.h>

/* 1: the Xbox tables were read; 0: they could not be (the reason is logged once) */
int gt_load(void);
/* 1: the PS2 loading screens' table was read (SLUS_205.78) */
int gt_load_ps2(void);

/* a widget record's template (the first 0x34 bytes of each 0xDC-byte Xbox record, from +4) */
typedef struct { int type, x, y, w, h, tu, tv; uint32_t argb; int shown, align, font, shadow; } FeTpl;

/* the templates (where the game's screens copy them from with 0xC88A0) */
enum {
    GT_MM_MENU,     /* 0x1AC978, 8: the main menu's pictures and texts */
    GT_MM_LIST,     /* 0x1AD058, 4: its list (New Game, Load, Options, Credits) */
    GT_LS_MAP,      /* 0x1A4B90, 74: the map */
    GT_LS_HERO,     /* 0x1A8B28, 8: the hero choice */
    GT_LS_CODES,    /* 0x1A98E8, 41: the secret codes */
    GT_BUY,         /* 0x1A0018, 29: the shop */
    GT_OPTIONS,     /* 0x1AD580, 45 */
    GT_LOAD,        /* 0x1ABC30, 15 */
    GT_SAVE,        /* 0x1AFC48, 15 */
    GT_RESULTS,     /* 0x1A1938, 44 */
    GT_STILLS,      /* 0x1B0948, 3: the galleries */
    GT_HUD_PLAYER,  /* 0x1B2110, 27: the player's own HUD (element 1) */
    GT_TEMPLATES
};
const FeTpl *gt_template(int which);
int gt_template_count(int which);

/* the map, per place (28): its seven strings (0x1A46C4: locked title, subtitle; unlocked title,
   subtitle; a film / gallery's text; the locked text; the next place) and its two pictures
   (0x1A49D4: locked, unlocked) */
/* the help over a menu page (ClDialog::initHelp 0xC9240): a page's four lines (-1 none); a line's button picture (start-up
   texture) and string */
const int32_t *gt_help_page(int page);
const int32_t *gt_help_line(int line);
const int32_t *gt_ls_strings(int place);
const int32_t *gt_ls_pictures(int place);

/* the shop: a move picture's place by its class (0x19FF54, 7: x, y, w, h, texture extent u, v);
   a combo's buttons (0x19D278, 16 x 7 shop textures, -1 none); a combo's demonstration
   animations (0x19D4B4, 16 x 7, -1 none) */
const int32_t *gt_buy_picture(int cls);
const int32_t *gt_buy_combo(int combo);
const int32_t *gt_buy_demo(int combo);

/* the front-end particle control table (0x1B1668, 86 entries, as the start-up code 0x111EB0 -
   0x1123FF leaves it): the effect, its place on the 640 x 480 screen, turned about x or not */
#define GT_PFX 86
typedef struct { int effect, x, y, turned; } GtPfx;
const GtPfx *gt_pfx(int entry);

/* the loading screens (Xbox 0x1BB1D8; the PS2's SLUS_205.78 0x35F500 - its pictures show the
   DualShock, the Vita's buttons): the bundle's name, the background's place, up to 10 texts
   (x, y, w, h, alignment across / up and down, two strings) and 3 pictures (texture, x, y) */
typedef struct { int x, y, w, h, halign, valign, str[2]; } GtLoadText;
typedef struct { int tex, x, y; } GtLoadPic;
typedef struct {
    char file[16];
    int bg_x, bg_y;
    int ntext; GtLoadText text[10];
    int npic; GtLoadPic pic[3];
} GtLoadScreen;
#define GT_LOAD_SCREENS 5
const GtLoadScreen *gt_load_screen(int screen, int ps2);
/* the loading screen of a mission file (0x1BB250, 16: -1 none) */
int gt_load_screen_for_mission(int mission);

/* the controller configurations (ClGameConfig, Xbox 0x1B0C68 + config x 0x100, handed to
   0xD3DD0): the pad button (the game's ClPad numbers, platform.h PAD_*) of a game button
   (player.h PBTN_*), -1 = none. The three configurations are the same on the Xbox disc; the
   game's default is 1 (ClGameConfig +0x0). */
#define GT_PAD_CONFIGS 3
int gt_pad_button(int config, int game_button);

#endif
