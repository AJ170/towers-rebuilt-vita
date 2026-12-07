/* The game's HUD (PC OpenGL and vitaGL, the same code), as the Xbox code builds and draws it
 * (decoded 2026-11-26, docs/renderer.md "The 2D layer"):
 *   - ClHud keeps 21 elements (table 0x1BAAE4: {records, count, id}); 0xCF4B0 fills each from a
 *     template in the executable's data (0xC88A0 copies count x 0xDC bytes), 0xCCC10
 *     (ClHud::initTextures) loads the level's tag-350 textures into a table by asset name
 *     (0x4A82C0 + 4 n) and puts them into the records' +0xB8; 0xCF450 draws every switched-on
 *     element's records in order through 0xC8940;
 *   - a record ("widget", 0xDC bytes): +4 type, +8 x, +0xC y, +0x10 w, +0x14 h (640 x 480 screen
 *     units), +0x18 / +0x1C texture extent in texels, +0x20 colour (A, B, G, R from the top byte down), +0x24 shown, +0x28
 *     text alignment, +0x2C font slot, +0x30 text shadow, +0x34 text, +0xB8 texture, +0xC4..+0xD0
 *     crop box (type 4), +0xD4 arc sweep, +0xD8 arc start angle (radians). Types: 0 text, 2 / 3 / 8
 *     textured box (x, y)-(x + w, y + h) with texture coordinates 0..(extent / size), 4 the same
 *     cropped, 5 plain box, 6 / 7 arc (a fan round (x, y) with radius w in 0.2-radian steps, h = 1
 *     turning the other way; 7 textured over the square of side 2 w, 0xC88F0);
 *   - fonts (tag 800, ClFontType 0x1B5A20; slots 0-3 in UI/startup.BFF, 4 in each level): a
 *     character is the texture box (u0, v0)-(u1, v1) drawn at (x, y)-(x + advance, y + line
 *     height); text is laid out in a box by ClFont (see hud_gl_text_box); a text record is its box,
 *     +0x28 across, centred up and down, word-wrapped; the shadow is the text again 1 unit right and
 *     down in black at the colour's alpha;
 *   - subtitles (ClSubtitleAsset, tag 905 "OBST": {key, text, start s, end s} lines, line 0
 *     empty): cut-scene lines run on the cut-scene's clock (displaySubtitles), voice-over lines are
 *     found by a hash of the sound stream's name (displayVOSubtitle); drawn by 0xDB830.
 * Estimate: the arc step count (sweep / 0.2, the last step taking the rest) is read from the data.
 */
#ifndef LOTR_HUD_GL_H
#define LOTR_HUD_GL_H

#include <stddef.h>
#include <stdint.h>

enum { HUD_TEXT = 0, HUD_BOX = 2, HUD_BOX3 = 3, HUD_CROP = 4, HUD_RECT = 5, HUD_ARC = 6, HUD_ARC_TEX = 7,
       HUD_BOX8 = 8 };

typedef struct {
    int type;                       /* +0x4 */
    int x, y, w, h;                 /* +0x8 .. +0x14 */
    int tu, tv;                     /* +0x18, +0x1C: texture extent in texels */
    uint32_t argb;                  /* +0x20: A, B, G, R (red lowest), as every colour given to this file */
    int shown;                      /* +0x24 */
    int align, font, shadow;        /* +0x28, +0x2C, +0x30 */
    char text[64];                  /* +0x34 */
    int tex;                        /* +0xB8: HUD texture number (asset name), -1 none */
    int crop[4];                    /* +0xC4 .. +0xD0: x0, y0, x1, y1 */
    float sweep, start;             /* +0xD4, +0xD8 */
    /* the port's: */
    int fe;                         /* 1: tex is in the front end's table (hud_gl_load_fe) */
    const uint16_t *wtext;          /* the game's own text (a string of the string table): drawn
                                       instead of text when set (the Xbox's +0x34 is a pointer) */
} HudSprite;

#define HUD_FONTS 5
#define HUD_TEXTURES 0x72           /* 0x4A82C0 table: 0x72 slots */

/* Load the HUD textures (tag 350, by asset name) and fonts (tag 800, by slot) of a bundle; an
   asset already loaded is kept (startup's fonts, then a level's). Returns how many were added. */
int  hud_gl_load(const uint8_t *bundle, size_t size);
/* A language's own letters (lang/<code>.glyphs, kept by the caller while they are in use; NULL: none) and whether its lines
   run from right to left. The fonts loaded and the ones loaded later get them. */
void hud_gl_language(const uint8_t *glyphs, size_t size, int rtl);
/* A string of the string table by another English text (NULL: as it is), asked before the language's */
extern const uint16_t *(*hud_string_rename)(uint32_t id, const uint16_t *english);
/* The languages' names as pictures for one font (lang/names.glyphs: each a "letter", code 0xF700 + k), made at once: the bytes
   are the caller's to free. NULL: given back. hud_gl_name: is k's there? */
void hud_gl_names(int font, const uint8_t *glyphs, size_t size);
int  hud_gl_name(int font, int k);
/* The PS2 pad's round buttons (the Vita's) from the PS2's UI/UPGRADEA.BFF, kept: every table loaded from now on shows them
   where the Xbox's A, B, X and Y were. Returns how many of the four. */
struct PlatFile;
int  hud_gl_ps2_round_buttons(struct PlatFile *f);
/* The tutorial's three button pictures (91-93) from the PS2's bundle of the same level: the PS2 pad's buttons are the
   Vita's. Call it before hud_gl_load (a picture already there is kept). Returns how many. */
int  hud_gl_load_ps2_buttons(struct PlatFile *f);
void hud_gl_free(void);
/* Only the HUD textures (the fonts stay): a bundle loaded next brings its own pictures of the same
   names (a level's HUD after UI/startup.BFF's). */
void hud_gl_free_textures(void);
/* The front end's textures (tag 350 of UI/mainmenu.BFF, by asset name: the Xbox's table
   0x4AB278, 0x76 slots, filled by ClGameModeMainMenu::enter 0x79260): records with fe = 1 use
   them. Returns how many were added; free with hud_gl_free_fe. */
#define HUD_FE_TEXTURES 0x76
int  hud_gl_load_fe(const uint8_t *bundle, size_t size);
void hud_gl_free_fe(void);
/* UI/startup.BFF's own textures (tag 350 by asset name: the Xbox's table 0x4AB454, 9 slots,
   filled by ClGameModeStartup::initialize 0x7E530): the dialog frame (0 corner, 1 side, 2 fill,
   3 top / bottom) and the menu cursor (4). Records with fe = 2 use them. */
#define HUD_UI_TEXTURES 9
/* The shop's textures (tag 350 of UI/upgbig<hero>.BFF between levels, upgrade<hero>.BFF from a
   level: the Xbox's table 0x4AB498, 0x39 slots, ClGameModeBuy::enter 0x6F670). fe = 3. */
#define HUD_SHOP_TEXTURES 0x39
int  hud_gl_load_shop(const uint8_t *bundle, size_t size);
void hud_gl_free_shop(void);
/* Options' textures (UI/options.BFF: table 0x4AB478, 8 slots, 0x7AAF0) and the load / save
   screens' (UI/loadsave.BFF: 0x4AB630, 0x12 slots, 0x78510 / 0x7D460). */
#define HUD_OPT_TEXTURES 8
#define HUD_LS_TEXTURES 0x12
/* The results' textures (UI/endlvl.BFF: 0x4AB580, 0x2B slots, 0x71F60). */
#define HUD_RS_TEXTURES 0x2b
/* A gallery's textures (UI/stills1-4.BFF: 0x437728, 11 slots, 0x7F450). */
#define HUD_ST_TEXTURES 0xb
/* the tables (a record's fe): 1 front end, 2 startup's own, 3 shop, 4 options, 5 load / save,
   6 results */
enum { HUD_T_FE = 1, HUD_T_UI = 2, HUD_T_SHOP = 3, HUD_T_OPT = 4, HUD_T_LS = 5, HUD_T_RS = 6, HUD_T_ST = 7,
       HUD_TABLES = 8 };
int  hud_gl_load_table(int id, const uint8_t *bundle, size_t size);
void hud_gl_free_table(int id);
unsigned hud_gl_table_texture(int id, int n);
int  hud_gl_load_ui(const uint8_t *startup, size_t size);
unsigned hud_gl_ui_texture(int n);
/* Lines a text takes in a box w wide (font's layout, word-wrapped), and a font's line height. */
int  hud_gl_text_lines(int font, const uint16_t *text, float w);
int  hud_gl_font_height(int font);
int  hud_gl_has_font(int slot);
/* Size of HUD texture n (0 x 0 if not loaded). */
void hud_gl_texture_size(int n, int *w, int *h);

/* Draw records (inside screen2d_begin / screen2d_end), in order, as 0xC8940. On a screen wider
   than 4:3 (screen2d_width() > 640) the left third of the layout stays left, the right third goes
   to the right edge and the middle to the middle (the port's choice; the Xbox drew 640 x 480). */
void hud_gl_draw(const HudSprite *s, int n);
/* 1: the whole 640 x 480 layout in the middle of a wider screen instead (the front end's screens:
   their full-screen pictures keep the pieces on them in place). */
void hud_gl_centre_all(int on);
/* 1: a picture that reaches the 640-unit layout's left or right edge over its height goes on to the screen's, mirrored;
   dark: how much darker it gets out there (0 - 1). */
/* (bottom: the last of the 480 lines in view; the "help" button moves up into it) */
void hud_gl_fill_sides(int on, float dark, int bottom);
/* > -9000: every record moves by this much instead (the pieces of one part of the display stay together). */
void hud_gl_shift_all(float dx);
/* Text laid out as ClFont does in the box (x, y, w, h): halign 0 centred, 2 right, otherwise left;
   valign 0 centred, 4 bottom, otherwise top; wrap: break lines between words to fit w. UTF-16. */
void hud_gl_text_box(int font, const uint16_t *text, float x, float y, float w, float h,
                     int halign, int valign, int wrap, uint32_t argb);
/* The same for 8-bit text, word-wrapped; shadow: first in black 1 unit right and down. */
void hud_gl_text(int font, const char *text, float x, float y, float w, float h, int halign, int valign,
                 uint32_t argb, int shadow);
/* Width of a text in a font (640 x 480 units). */
/* one of the port's own lines in the language chosen (a pack's "P:" words), {1}..{9} the numbers given */
void hud_gl_text_port(int font, const char *english, const int *num, int count, float x, float y, float w, float h, int halign,
                      int valign, uint32_t argb, int shadow);
float hud_gl_text_width(int font, const char *text);
float hud_gl_text_width_w(int font, const uint16_t *text);

/* The player's own HUD (element 1: template 0x1B2110, 27 records; textures from 0xCCC10):
   0 the blade backdrop (texture 1), 1-6 / 10-15 / 17-22 the combo pieces (hidden), 7 the health bar
   under-layer (texture 7, 0xff00048b), 8 the health bar (0xff00c747), 9 a grey bar (hidden),
   16 the sword (texture 0), 23 the sword's glow (texture set by the game), 24 / 25 the emblem
   (textures 6 / 13) at the bottom right, 26 its number (font 0). */
#define HUD_PLAYER_RECORDS 27
void hud_player_init(HudSprite s[HUD_PLAYER_RECORDS]);
/* The health bar: width toward 181 x health / max, at most 5 units per call (as 0xCBA90). */
void hud_player_health(HudSprite s[HUD_PLAYER_RECORDS], int health, int max);

/* Subtitles (tag 905 "OBST"). The asset must stay loaded while it is used. */
typedef struct {
    const uint8_t *data;
    size_t size;
    int count;                      /* lines (line 0 is empty) */
    int index;                      /* +0x18: the line shown or next */
    float left;                     /* +0x1C: seconds the shown line has left */
} HudSubs;

int  hud_subs_open(HudSubs *S, const uint8_t *asset, size_t size);
/* The subtitle asset of a bundle by its name (0xF = the level's voice-over lines). */
int  hud_subs_find(const uint8_t *bundle, size_t size, uint32_t name, HudSubs *S);
void hud_subs_line(const HudSubs *S, int i, uint32_t *key, float *start, float *end, const uint16_t **text);
/* The same asset read on its own from a bundle's file (a film's lines: the level's 0xA before it, 0xB after it, UI/mainmenu's
   0x14-0x1B the extras'). Returns its bytes, the caller's to free while S is not used, or NULL. */
uint8_t *hud_subs_read(struct PlatFile *f, uint32_t name, HudSubs *S);
/* A voice-over line's key: the hash of its sound stream's name. */
uint32_t hud_subs_key(const char *stream);
/* A cut-scene's subtitles at its time t (seconds; dt since the last call): the line to show or NULL. */
const uint16_t *hud_subs_tick(HudSubs *S, float t, float dt);
/* Draw a line (inside screen2d_begin / _end); type 0 / 1 cut-scene and FMV, 2 voice-over. */
void hud_subs_draw(const uint16_t *text, int type);

/* The game's strings: startup's string database (tag 900, name 0) in a loaded bundle (kept alive
   by the caller). hud_string: the UTF-16 text of an id, or NULL. */
int  hud_strings_find(const uint8_t *bundle, size_t size);
const uint16_t *hud_string(uint32_t id);
/* A second string table (the Xbox's, where the first one is the PS2's): the screens whose texts
   the PS2 numbers differently (load / save: memory cards) take theirs from it. Without it,
   hud_string_xbox is hud_string. */
int  hud_strings_find_xbox(const uint8_t *bundle, size_t size);
const uint16_t *hud_string_xbox(uint32_t id);
/* The credits' own strings (UI/credits.BFF: tag 900, asset name 1 - English; 901 / 902 the
   other languages): the lines from id 1 on. */
int  hud_strings_find_credits(const uint8_t *bundle, size_t size);
const uint16_t *hud_string_credits(uint32_t id);

/* The loading screens (decoded 2026-11-26; Xbox 0xCFE40 open, 0xD0100 draw, table 0x1BB1D8):
   missions 1-5 show screens 0-4 (0x1BB250), each the bundle UI/loadl2..6.BFF - its tag-350
   textures in order: 0 the picture (the Xbox controller with arrows; screens 3 and 4 the
   experience and skill meters), the rest small pictures at fixed places - and a list of texts
   (string ids 800-820) in font 1: the first white, the labels gold (0x35D8F6) half a line
   up; each with a black shadow 1 unit right and down. Everything fades in, alpha + 0.025 a
   frame. The Xbox pictures show the Xbox controller; the PS2 bundles (UI/LOADL2..6.BFF on the
   PS2 disc, PS2 "pb" textures, ps2_texture.c) show the DualShock, whose buttons the Vita has,
   with the PS2 game's own table and the PS2 strings: the port uses those. */
#define LOAD_SCREEN_TEX 8
typedef struct {
    int screen;                     /* 0..4, -1 none */
    unsigned tex[LOAD_SCREEN_TEX];
    int tw[LOAD_SCREEN_TEX], th[LOAD_SCREEN_TEX], ntex;
    float fade;                     /* 0x4A911C */
    int ps2;                        /* 1: a PS2 bundle (its pictures, the PS2 table) */
} LoadScreen;
int  load_screen_for_mission(int mission);   /* -1: none */
/* The screen's bundle name: "loadl2" .. "loadl6" (Xbox, UI/) or "LOADL2" .. (PS2, UI/). */
const char *load_screen_file(int screen, int ps2);
/* Load a screen from its bundle (the textures are copied; the buffer can go). 0 = ok. */
int  load_screen_open(LoadScreen *L, int screen, const uint8_t *bundle, size_t size);
/* Draw it (inside screen2d_begin / _end; the strings and font 1 loaded). */
void load_screen_draw(LoadScreen *L);
void load_screen_free(LoadScreen *L);

#endif
