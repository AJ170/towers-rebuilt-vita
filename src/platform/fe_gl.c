/* The front end's pictures: see fe_gl.h. */
#include "fe_gl.h"

#include "frontend/frontend.h"
#include "gfx_gl.h"
#include "hud_gl.h"
#include "screen2d_gl.h"
#include "game_tables.h"
#include "fe3d_gl.h"
#include "pfxdraw_gl.h"
#include "gl_api.h"
#include "world/gamedata.h"
#include "world/progression.h"
#include "platform.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <string.h>

static int fe_loaded, cur_screen;
static int buy_hero = -1, buy_play = -1, buy_points = -1;   /* the shop (below) */
#include "frontend/cheats.h"
#include "viewer_gl.h"
#include "lang.h"
#include "guest_gl.h"
#include "world/heroes.h"
static int opt_loaded, sl_loaded, sl_ready = -1;            /* options, load / save (below) */
static int res_loaded, res_ready, res_up;                    /* the results (below); res_up: levelled up on this visit */
static int cr_count = -1;
static int fe3d_from;                                       /* whose 3D figures: 1 mainmenu, 2 the shop */
static int scr_w, scr_h;                                    /* this frame's screen (for the 3D figures) */
static void pfx_from(int which, const uint8_t *bundle, size_t size);
static void pfx_draw(void);
static void pfx_draw(void);
static void pfx_unload(void);
void fe_gl_particle(int id, int x, int y);
void fe_gl_particle_on(int id, int on);
static float scr_dt;

/* the 3D figures of a bundle file, if not those already loaded */
static void figures_from(int which, const char *rel, int show_only)
{
    if (fe3d_from != which) {
        size_t n = 0;
        uint8_t *d = plat_file_load(rel, &n);
        if (d) { fe3d_load(d, n); pfx_from(which, d, n); plat_free(d); }
        fe3d_from = which;
    }
    for (int k = 0; k < fe3d_count(); k++) fe3d_show(k, show_only < 0 || k == show_only);
}

/* the hero carousel (0x758A0): each hero on a circle of radius 3 about the screen point (320, 340)
   at depth 17, at an angle that turns (0.0036 rad a ms, the way the choice moved) to its place for
   the hero in front; the side heroes fade to 0.35 */
static float car_angle[4];
static int car_ready;
static void carousel(const FeLevelSelect *s, float dt)
{
    static const int16_t a3[4][3] = { {180, 300, 60}, {60, 180, 300}, {300, 60, 180}, {300, 60, 180} };
    static const int16_t a4[4][4] = { {190, 280, 100, 10}, {100, 190, 10, 280}, {280, 10, 190, 100}, {10, 100, 280, 190} };
    int n = ls_character_count(), c = s->character >= 0 && s->character < 4 ? s->character : 0;
    const float two_pi = 6.2831853f, step = dt * 1000.0f * 0.003599f;
    float centre[3];
    fe3d_screen_point(320, 340, 17, centre);
    for (int i = 0; i < n && i < 4; i++) {
        float target = (float)(n == 4 ? a4[c][i] : a3[c][i]) * 3.14159265f / 180.0f;
        if (!car_ready) car_angle[i] = target;
        float d = target - car_angle[i];
        if (fabsf(d) > 1e-4f) {   /* turn the way the choice moved, wrapping round */
            car_angle[i] += s->char_dir ? -step : step;
            float nd = target - car_angle[i];
            if ((d > 0) != (nd > 0) && fabsf(nd) < step * 2) car_angle[i] = target;
            if (car_angle[i] < 0) car_angle[i] += two_pi;
            if (car_angle[i] >= two_pi) car_angle[i] -= two_pi;
        }
        float o[3] = { -3.0f * sinf(car_angle[i]), 3.0f * cosf(car_angle[i]), 0 };
        float p[3] = { centre[0] + o[0], centre[1] + o[1], centre[2] };
        /* facing: the front hero (180 degrees) toward the camera. Estimate: the Xbox's rotation
           0x25800 is applied the other way round (half a turn), found by the pictures */
        fe3d_place(i, p, car_angle[i] + 3.14159265f);
        float front = (float)(n == 4 ? a4[c][c] : a3[c][c]) * 3.14159265f / 180.0f, dist = fabsf(car_angle[i] - front);
        float sector = two_pi / (float)n;
        if (dist > sector) dist = sector;
        fe3d_alpha(i, 0.35f + 0.65f * (sector - dist) / sector);
    }
    car_ready = 1;
}

/* the labels under the heroes (0x75430, the template 0x1A9208: two text records per hero):
   "Locked" (0x50) when the place's mission is beyond what is open, "Completed" (0x51) when this
   hero has done it (before Orthanc), else "Level" (700) and the hero's level + 1 below; at the
   hero's place + (-1, 0, 0.5) on the screen, 100 to the left, 28 down; the fade x 254 as alpha,
   the shadow from 201 on */
static void num_text(uint16_t *o, int v, const uint16_t *after);
static uint16_t lbl_num[4][8];
static float figure_x(float sx);
static void hero_labels(const FeLevelSelect *s)
{
    static const int8_t hero_of[4] = { 1, 2, 3, 4 };
    int n = ls_character_count();
    HudSprite r[8];
    for (int i = 0; i < 8; i++) {
        memset(&r[i], 0, sizeof r[i]);
        r[i].type = HUD_TEXT; r[i].w = 300; r[i].h = 50; r[i].align = 0; r[i].font = 3; r[i].tex = -1;
    }
    int top = 0;
    for (int m = 0xc; m >= 0; m--) if (ls_item_unlocked((uint32_t)m)) { top = m; break; }
    for (int i = 0; i < n && i < 4; i++) {
        float p[3], a, sx, sy;
        if (!fe3d_where(i, p, &a)) continue;
        float w[3] = { p[0] - 1.0f, p[1], p[2] + 0.5f };
        if (!fe3d_project(w, &sx, &sy)) continue;
        sx = figure_x(sx);
        int alpha = (int)(a * 254.0f);
        uint32_t col = (uint32_t)alpha << 24 | 0xffffffu;
        HudSprite *t = &r[i], *v = &r[4 + i];
        t->shown = v->shown = 1;
        t->x = v->x = (int)sx - 100; t->y = (int)sy + (scr_w * 3 > scr_h * 4 + 8 ? 4 : 28); v->y = t->y + 20;      /* (wide: off the raised help button) */
        t->argb = v->argb = col;
        t->shadow = v->shadow = alpha > 200;
        v->wtext = NULL;
        if (top < s->mission && s->mission != 0xe) t->wtext = hud_string(0x50);
        else if (gcfg_mission_complete((uint8_t)s->mission, hero_of[i]) == 1 && !ls_replay() && s->mission != 0xe)
            t->wtext = hud_string(0x51);
        else {
            t->wtext = hud_string(700);
            num_text(lbl_num[i], gcfg_pre_mission_level(hero_of[i]) + 1, NULL);
            v->wtext = lbl_num[i];
        }
    }
    hud_gl_draw(r, 8);
}

/* The screens on a wide screen (the port's choice; the Xbox drew 640 x 480): the 640 x 480 page evenly enlarged, so that
   less than its 480 lines are in view, and the strips left at the sides filled with the page's own picture, its edges
   mirrored (hud_gl_fill_sides). view_y / view_h: the enlarged page's place on the screen (GL's, from below). */
static int view_y, view_h, view_left;    /* view_left: the page at the left edge, all of the strip at the right */
static int view_stretch;                /* the page stretched across the screen (the map, as requested) */
static int view_x, view_w;              /* (stretched: the page's place across; else 0 and the whole width) */
static float page_shift(void) { return view_left ? 0.0f : (screen2d_width() - 640.0f) * 0.5f; }
static int wide(void) { return scr_w * 3 > scr_h * 4 + 8; }
static void view_2d(void)               /* (back to the records after something in 3D) */
{
    glViewport(view_stretch ? view_x : 0, view_y, view_stretch ? view_w : scr_w, view_h ? view_h : scr_h);
    screen2d_begin(view_stretch ? (view_h ? view_h : scr_h) * 4 / 3 : scr_w, view_h ? view_h : scr_h);
    hud_gl_centre_all(1);
    if (view_left) hud_gl_shift_all(0);
}
/* lines in view of the page's 480, the first of them, how dark the sides' outer edge is (0 not, 1 black); left: a page with
   a face at its left edge (mirrored there it would have two) */
static void view_begin(int lines, int top, float dark, int left)
{
    if (!wide()) return;
    view_h = scr_h * 480 / lines;
    if (view_h * 4 / 3 > scr_w) view_h = scr_w * 3 / 4;
    view_y = scr_h - view_h + top * view_h / 480;
    view_left = left;
    hud_gl_fill_sides(1, dark, top + scr_h * 480 / view_h);
    view_2d();
}
/* a page with a burning edge (the map, Load, Save): all of it with black around it, 0.925 of the screen's height as on the Xbox (0x17B53C).
   stretch: as wide as the screen allows instead, the page and its effects wider than they are high (the map: on request, as in pictures of
   the PS2's on a wide television), 0.925 of its width too, so that the burning edge has room round it */
static void view_page(int stretch)
{
    if (!wide()) return;
    view_stretch = stretch;
    view_h = scr_h * 925 / 1000;
    view_w = scr_w * 925 / 1000;
    view_x = (scr_w - view_w) / 2;
    view_y = (scr_h - view_h) / 2;
    view_left = 0;
    view_2d();
}
/* a figure's x (of the 4:3 middle they are drawn in, 640 across) on the page: the same unless the page is stretched wider than they are */
static float figure_x(float sx)
{
    if (!view_stretch || !view_w) return sx;
    /* (the labels' middle is 50 to the right of it: kept that far from the figure as drawn, not as stretched) */
    const float vw = (float)view_h * 4.0f / 3.0f, px = ((float)scr_w - vw) * 0.5f + (sx + 50.0f) * vw / 640.0f, w2 = screen2d_width();
    return (px - (float)view_x) * w2 / (float)view_w - (w2 - 640.0f) * 0.5f - 50.0f;
}
static void view_end(void)
{
    if (!view_h) return;
    screen2d_end();
    view_h = view_y = view_left = view_stretch = view_x = view_w = 0;
    hud_gl_shift_all(-10000.0f);
    hud_gl_fill_sides(0, 0, 480);
    view_2d();
}

/* the figures between the screen's records and what comes over them (0xCA930's place) */
static void figures_draw(void)
{
    screen2d_end();
    fe3d_draw(view_left ? view_h * 4 / 3 : scr_w, view_h ? view_h : scr_h, view_y, scr_dt);
    view_2d();
}                                   /* the credits (below): lines, -1 not built */
static int stl_gallery = -1;                                /* the gallery whose pictures are loaded (below) */
static const void *cur_state;
static int opt_glow_at = -1;    /* where the options' glow was started (-1: the screen just opened) */
static int ls_entered = 1;      /* the map (re-)entered: its markers and unlock effects to start */

int fe_gl_load(const uint8_t *d, size_t n)
{
    hud_string_rename = guest_rename;
    int got = hud_gl_load_fe(d, n);
    fe_loaded = got > 0;
    /* the 3D heroes of the same bundle now (loading them at the hero choice stalled a few frames) */
    if (fe3d_load(d, n) == 0) fe3d_from = 1;
    pfx_from(1, d, n);   /* and its particle effects */
    return fe_loaded ? 0 : -1;
}

static void names_free(void);
void fe_gl_free(void)
{
    names_free();
    hud_gl_free_fe();
    hud_gl_free_shop();
    fe3d_free();
    fe3d_from = 0;
    pfx_unload();   /* (a level re-initialises the game's one particle machine with its own asset) */
    buy_hero = -1;
    opt_loaded = 0; sl_loaded = 0; sl_ready = -1; res_loaded = 0; res_ready = 0; stl_gallery = -1;
    fe_loaded = 0;
}

static int mm_ready, ls_ready;
void fe_gl_language(void)
{
    mm_ready = ls_ready = 0;
    buy_hero = -1;
    opt_loaded = 0; sl_ready = -1; res_ready = 0; stl_gallery = -1;
}

void fe_gl_anim(int slot, int anim, int loop, int blend) { fe3d_anim(slot, anim, loop, blend); }

void fe_gl_hook(int screen, const void *state)
{
    if (screen == FE_CREDITS && cur_screen != FE_CREDITS) cr_count = -1;   /* the credits from the top */
    if (screen == FE_OPTIONS && cur_screen != FE_OPTIONS) opt_glow_at = -1;
    if (screen == FE_END_MISSION && cur_screen != FE_END_MISSION) res_ready = 0;   /* afresh (0x71A05) */
    if (screen != FE_END_MISSION && cur_screen == FE_END_MISSION) res_up = 0;
    /* (the level-up comes in the results' first tick, before this hook sees the screen) */
    if (screen == FE_LEVEL_SELECT && cur_screen != FE_LEVEL_SELECT) ls_entered = 1;   /* 0x768C0 */
    /* the burning edges (34 - 38 Load's and Save's, 79 - 83 the map's) are there with their page: Load and Save with nothing else
       but their row's streak (0xCB7E0, then 0x786AE / 0x7D5FE) */
    if (screen != cur_screen) {
        const int now = screen == FE_LOAD || screen == FE_SAVE, was = cur_screen == FE_LOAD || cur_screen == FE_SAVE;
        if (now && !was) for (int i = 0; i < 86; i++) if (i != 0x21) fe_gl_particle_on(i, 0);
        if (now != was) for (int i = 34; i <= 38; i++) { if (now) fe_gl_particle(i, -1, -1); else fe_gl_particle_on(i, 0); }
        if (cur_screen == FE_LEVEL_SELECT) for (int i = 79; i <= 83; i++) fe_gl_particle_on(i, 0);
    }
    cur_screen = screen;
    cur_state = state;
}

/* a record as the templates hold it (the fields the menus use) */
static HudSprite rec(int type, int x, int y, int w, int h, int tu, int tv, uint32_t argb, int align, int font,
                     int shadow)
{
    HudSprite s;
    memset(&s, 0, sizeof s);
    s.type = type; s.x = x; s.y = y; s.w = w; s.h = h; s.tu = tu; s.tv = tv; s.argb = argb;
    s.shown = 1; s.align = align; s.font = font; s.shadow = shadow; s.tex = -1; s.fe = 1;
    return s;
}

/* ---- the main menu ---------------------------------------------------------------------------- */

static const uint16_t *ascii16(uint16_t *o, int n, const char *t);
static HudSprite mm_imp;    /* the fourth difficulty's word: a copy of Expert's */
static HudSprite mm_vs;     /* the fifth choice, Versus: a copy of Credits' a row lower */
static HudSprite mm_co;     /* the sixth, Co-op */
#define MM_RECORDS 12
#define MM_LOWER 11         /* the difficulties (and their glow) this much lower than on the Xbox, on a wide screen */
static HudSprite mm[MM_RECORDS];
static float mm_blink;      /* the main menu's +0x200: counts down 2 -> 0 and starts again */

static void mm_setup(void)                                                  /* 0x78DD0 + 0x78E40 */
{
    /* templates 0x1AC978 (8 records: the menu's and the title's backgrounds, the A button and its
       label, "press start", the three difficulties) and 0x1AD058 (4: New Game, Load, Options,
       Credits), from the user's Default.xbe */
    for (int i = 0; i < MM_RECORDS; i++) {
        const FeTpl *t = i < 8 ? &gt_template(GT_MM_MENU)[i] : &gt_template(GT_MM_LIST)[i - 8];
        mm[i] = rec(t->type, t->x, t->y + (wide() && i >= 5 && i <= 7 ? MM_LOWER : 0), t->w, t->h, t->tu, t->tv, t->argb, t->align, t->font, t->shadow);
    }
    /* 0x78E40: the textures (the table 0x4AB278 by asset name) and the strings */
    mm[0].tex = 22; mm[1].tex = 23; mm[2].tex = 25;
    static const uint32_t str[9] = { 2, 4, 0x27, 0x28, 0x29, 0x10, 0x11, 0x12, 0xa1 };
    for (int i = 0; i < 9; i++) mm[3 + i].wtext = hud_string(str[i]);
    static const int was[3] = { 0x84, 0x140, 0x1fc };
    static uint16_t imp[24];
    mm_imp = mm[7];
    mm_imp.wtext = ascii16(imp, 24, "Impossible");
    mm_imp.x += fe_mm_difficulty_x[3] - was[2];
    for (int i = 0; i < 3; i++) mm[5 + i].x += fe_mm_difficulty_x[i] - was[i];
    static uint16_t vs[8], co[8];
    /* six rows in the room of the Xbox's four (28 apart from the first): 21 apart, from 14 higher */
    for (int i = 1; i < 4; i++) mm[8 + i].y = mm[8].y - 14 + i * FE_MM_ROW;
    mm[8].y -= 14;
    mm_vs = mm[11];
    mm_vs.y = mm[8].y + 4 * FE_MM_ROW;
    mm_vs.wtext = ascii16(vs, 8, "Versus");
    mm_co = mm[11];
    mm_co.y = mm[8].y + 5 * FE_MM_ROW;
    mm_co.wtext = ascii16(co, 8, "Co-op");
    mm_ready = 1;
}

static void mm_update(const FeMainMenu *m, float dt)                       /* updateScreen 0x79870 */
{
    static int help_y[2];       /* (the help's button and word, lower under the difficulties on a wide screen) */
    if (!help_y[0]) { help_y[0] = mm[2].y; help_y[1] = mm[3].y; }
    for (int i = 0; i < 2; i++) mm[2 + i].y = help_y[i] + (m->state == MM_DIFFICULTY && wide() ? 20 : 0);
    mm_imp.shown = m->state == MM_DIFFICULTY;
    mm_vs.argb = m->item == MM_VERSUS_ITEM ? 0xff9fd2f0u : 0xff28364eu;
    mm_co.argb = m->item == MM_COOP_ITEM ? 0xff9fd2f0u : 0xff28364eu;
    if (m->state == MM_VERSUS || m->state == MM_COOP) {
        mm[0].shown = 1; mm[1].shown = 0; mm[4].shown = 0;
        mm[5].shown = mm[6].shown = mm[7].shown = 0;
    }
    mm_imp.argb = m->difficulty == 3 ? 0xff9fd2f0u : 0xff28364eu;
    switch (m->state) {
    case MM_MENU:
        mm[0].shown = 1; mm[1].shown = 0; mm[4].shown = 0;
        mm[5].shown = mm[6].shown = mm[7].shown = 0;
        for (int i = 0; i < 4; i++) mm[8 + i].argb = 0xff28364eu;
        if (m->item >= 0 && m->item < 4) mm[8 + m->item].argb = 0xff9fd2f0u;
        break;
    case MM_PRESS_START: {
        mm[0].shown = 0; mm[1].shown = 1; mm[4].shown = 1;
        mm[5].shown = mm[6].shown = mm[7].shown = 0;
        /* 0x79060: the timer down by dt, wrapping to 2; the text's alpha 255 x |t - 1| */
        float t = mm_blink - dt;
        if (t <= 0.0f) t = 2.0f - (dt - mm_blink);
        mm_blink = t;
        float a = t > 1.0f ? (t - 1.0f) * 255.0f : (1.0f - t) * 255.0f;
        mm[4].argb = (mm[4].argb & 0x00ffffffu) | (uint32_t)(int)a << 24;
        break;
    }
    case MM_DIFFICULTY:
        mm[0].shown = 0; mm[1].shown = 1; mm[4].shown = 0;
        mm[5].shown = mm[6].shown = mm[7].shown = 1;
        for (int i = 0; i < 3; i++) mm[5 + i].argb = 0xff28364eu;
        if (m->difficulty >= 0 && m->difficulty < 3) mm[5 + m->difficulty].argb = 0xff9fd2f0u;
        break;
    default:
        break;
    }
}

static const uint16_t *wide16(uint16_t *o, int n, const char *utf8)
{
    int k = 0;
    for (const uint8_t *s = (const uint8_t *)utf8; *s && k < n - 1; ) {
        uint32_t c = *s++;
        if (c >= 0xe0 && s[0] && s[1]) { c = (c & 15u) << 12 | (s[0] & 63u) << 6 | (s[1] & 63u); s += 2; }   /* (a language's own letters) */
        else if (c >= 0xc0 && *s) c = (c & 31u) << 6 | (*s++ & 63u);
        o[k++] = (uint16_t)c;
    }
    o[k] = 0;
    return o;
}

/* the languages under the title, in a row where "press start" stood, as the difficulties' page has its own: the one pointed at
   in the middle and as many of its neighbours as the row has room for (there may be 39) */
#define LANG_ROW 9
/* A language not written in Latin letters has its name as a picture (lang/names.glyphs, tools/lang_names.py: the same order),
   held only while the row shows: its own letters are loaded only when it is the one chosen */
static int names_on;
static void names_load(void)
{
    if (names_on == 2 || (names_on && hud_gl_name(mm[5].font, 0))) return;      /* (2: there is no such file) */
    size_t n = 0;
    uint8_t *d = (uint8_t *)plat_file_load("lang/names.glyphs", &n);
    if (d) hud_gl_names(mm[5].font, d, n);
    plat_free(d);
    names_on = d ? 1 : 2;
}
static void names_free(void)
{
    if (names_on == 1) hud_gl_names(mm[5].font, NULL, 0);
    names_on = 0;
}
static const uint16_t *row_name(uint16_t *o, int max, int i)
{
    static const char *const pictured[] = { "el", "bg", "ru", "uk", "ja", "ko", "zh-Hans", "zh-Hant", "th", "hi", "he", "ar", "vi", "cs", "sk" };
    for (int k = 0; k < (int)(sizeof pictured / sizeof *pictured); k++)
        if (!strcmp(lang_code(i), pictured[k]) && hud_gl_name(mm[5].font, k)) { o[0] = (uint16_t)(0xF700 + k); o[1] = 0; return o; }
    return wide16(o, max, lang_name(i));
}
static void mm_languages(const FeMainMenu *m)
{
    names_load();
    static uint16_t b[LANG_ROW][48];
    HudSprite r[LANG_ROW];
    int total = fe_title_languages < LANGS ? fe_title_languages : LANGS, room = wide() ? 720 : 600, gap = 36;
    int at = m->language < 0 ? 0 : m->language >= total ? total - 1 : m->language, first = at, last = at, all, w[LANG_ROW];
    uint16_t t[48];
    all = (int)hud_gl_text_width_w(mm[5].font, row_name(t, 48, at));
    for (int side = 0, stuck = 0; last - first + 1 < LANG_ROW && stuck < 2; side ^= 1) {      /* one more to the right, to the left ... */
        int i = side ? first - 1 : last + 1;
        int wi = i >= 0 && i < total ? (int)hud_gl_text_width_w(mm[5].font, row_name(t, 48, i)) : -1;
        if (wi < 0 || all + gap + wi > room) { stuck++; continue; }
        stuck = 0;
        all += gap + wi;
        if (side) first = i; else last = i;
    }
    int n = last - first + 1, x = 320 - all / 2;
    for (int i = 0; i < n; i++) {
        w[i] = (int)hud_gl_text_width_w(mm[5].font, row_name(b[i], 48, first + i));
        r[i] = mm[5];
        r[i].shown = 1;
        r[i].x = x - 10; r[i].w = w[i] + 20;
        r[i].wtext = b[i];
        r[i].argb = first + i == at ? 0xff9fd2f0u : 0xff507090u;
        x += w[i] + gap;
    }
    hud_gl_draw(r, n);
}

/* the port's Versus set-up, laid out as TooTawersRecomp's: the title, Start Match, then each row's name, and its choice
   between arrows */
static void mm_versus(const FeMainMenu *m)
{
    const char *const name[VS_ROWS] = { "Start Match", "Mode:", "Player 1:", "Player 2:", "Player 3:", "Player 4:", "Arena:", "Rounds to win:", lang_chosen() ? "P2 Device:" : "Player 2 is:",
                                        lang_chosen() ? "P3 Device:" : "Player 3 is:", lang_chosen() ? "P4 Device:" : "Player 4 is:" };   /* (the packs' word for the row) */
    uint16_t t[48], first[16], who[16], who3[16], who4[16], p1n[32], p2n[32], p3n[32], p4n[32];
    const int w0 = fe_versus.who[0], w1 = fe_versus.who[1];
    const uint16_t *n1 = w0 < 4 ? hud_string((uint32_t)(w0 + 1 + 0x73)) : ascii16(p1n, 32, guest_name(w0));
    const uint16_t *n2 = w1 ? ascii16(p2n, 32, guest_name(w1 - 1)) : n1;
    if (FE_VS_TROLL(fe_versus.mode)) n1 = n2 = ascii16(p1n, 32, "Cave Troll");
    static const char *const p2[3] = { "Automatic", "Bot", "Controller" };
    char n[16];
    snprintf(n, sizeof n, "First to %d", fe_versus.rounds);
    const uint16_t *n3 = FE_VS_TROLL(fe_versus.mode) ? n1 : fe_versus.who[2] ? ascii16(p3n, 32, guest_name(fe_versus.who[2] - 1)) : n1;      /* (as player 1, as player 2) */
    const uint16_t *n4 = fe_versus.who[3] ? ascii16(p4n, 32, guest_name(fe_versus.who[3] - 1)) : n2;
    if (FE_VS_TROLL(fe_versus.mode)) n3 = n4 = n1;      /* (a Troll Battle: all of them) */
    const uint16_t *choice[VS_ROWS] = { NULL, NULL, n1, n2, n3, n4,
                                        hud_string((uint32_t)gt_ls_strings(fe_versus.arena)[2]), ascii16(first, 16, n),
                                        ascii16(who, 16, p2[fe_versus.p2 % 3]), ascii16(who3, 16, p2[fe_versus.p3 % 3]), ascii16(who4, 16, p2[fe_versus.p4 % 3]) };
    uint16_t mode[24];
    static const char *const modes[FE_VS_MODES] = { "Deathmatch", "Troll Battle", "Team Deathmatch", "Free-for-all", "Free-for-all", "Troll Battle", "Find the Shield" };
    choice[VS_ROW_MODE] = ascii16(mode, 24, modes[fe_versus.mode % FE_VS_MODES]);
    if (fe_versus.mode != 0 && fe_versus.mode != 2 && fe_versus.mode != 6) {      /* (how many: after the word) */
        int k = 0;
        while (mode[k] && k < 19) k++;
        mode[k++] = ' '; mode[k++] = '('; mode[k++] = (uint16_t)('0' + FE_VS_HEROES(fe_versus.mode)); mode[k++] = ')'; mode[k] = 0;
    }
    const int big = mm[8].font, small = mm[3].font;
    const float mid = 320.0f;
    hud_gl_text_box(big, ascii16(t, 48, "Versus"), mid - 200, 34, 400, 30, 0, 0, 0, 0xffb9c6d8u);
    for (int r = 0; r < VS_ROWS; r++) {
        if (!FE_VS_ROW_ON(r)) continue;
        uint32_t c = r == m->vs_row ? 0xff9fd2f0u : 0xffb0b0b0u;
        float y = (float)FE_VS_ROW_Y(r);
        if (r == VS_ROW_START) { hud_gl_text_box(big, ascii16(t, 48, name[r]), mid - 200, y, 400, 30, 0, 0, 0, r == m->vs_row ? 0xff9fd2f0u : 0xff707880u); continue; }
        hud_gl_text_box(small, ascii16(t, 48, name[r]), 110, y, 200, 26, 1, 0, 0, c);
        hud_gl_text_box(small, ascii16(t, 48, "<"), 330, y, 20, 26, 0, 0, 0, c);
        hud_gl_text_box(small, choice[r], 350, y, 180, 26, 0, 0, 0, c);
        hud_gl_text_box(small, ascii16(t, 48, ">"), 530, y, 20, 26, 0, 0, 0, c);
    }
}

/* the port's Co-op screen, laid out as TooTawersRecomp's: the title, New Game and Load Game, then each row's name and its choice
   between arrows */
static void mm_coop(const FeMainMenu *m)
{
    const char *const name[CO_ROWS] = { "New Game", "Load Game", "Players:", "Difficulty:", "Player 2:", "Player 3:", "Player 4:", "Player Icons:", "Camera Zoom:",
                                       lang_chosen() ? "P2 Device:" : "Player 2 is:", lang_chosen() ? "P3 Device:" : "Player 3 is:",
                                       lang_chosen() ? "P4 Device:" : "Player 4 is:" };
    static const char *const diff[4] = { "Easy", "Normal", "Hard", "Impossible" }, *const zoom[3] = { "Off", "Normal", "Wide" };
    static const char *const p2[3] = { "Automatic", "Bot", "Controller" };
    static const char *const count[3] = { "2", "3", "4" };
    const char *choice[CO_ROWS] = { NULL, NULL, count[(fe_coop.players - 2) % 3u], diff[fe_coop.difficulty & 3], fe_coop.who2 ? guest_name(fe_coop.who2 - 1) : "As player 1",
                                    fe_coop.who3 ? guest_name(fe_coop.who3 - 1) : "As player 1", fe_coop.who4 ? guest_name(fe_coop.who4 - 1) : "As player 1", fe_coop.icons ? "On" : "Off",
                                    zoom[fe_coop.zoom % 3], p2[fe_coop.p2 % 3], p2[fe_coop.p3 % 3], p2[fe_coop.p4 % 3] };
    uint16_t t[48];
    const int big = mm[8].font, small = mm[3].font;
    const float mid = 320.0f;
    hud_gl_text_box(big, ascii16(t, 48, "Co-op"), mid - 200, 30, 400, 30, 0, 0, 0, 0xffb9c6d8u);
    for (int r = 0; r < CO_ROWS; r++) {
        if (!FE_CO_ROW_ON(r)) continue;
        uint32_t c = r == m->vs_row ? 0xff9fd2f0u : 0xffb0b0b0u;
        float y = (float)FE_CO_ROW_Y(r);
        if (r < CO_ROW_PLAYERS) { hud_gl_text_box(big, ascii16(t, 48, name[r]), mid - 200, y, 400, 30, 0, 0, 0, r == m->vs_row ? 0xff9fd2f0u : 0xff707880u); continue; }
        hud_gl_text_box(small, ascii16(t, 48, name[r]), 110, y, 200, 26, 1, 0, 0, c);
        hud_gl_text_box(small, ascii16(t, 48, "<"), 330, y, 20, 26, 0, 0, 0, c);
        hud_gl_text_box(small, ascii16(t, 48, choice[r]), 350, y, 180, 26, 0, 0, 0, c);
        hud_gl_text_box(small, ascii16(t, 48, ">"), 530, y, 20, 26, 0, 0, 0, c);
    }
}

static void mm_draw(const FeMainMenu *m)                                    /* drawScreen 0x78F50 */
{
    switch (m->state) {
    case MM_MENU: names_free(); hud_gl_draw(mm, 12); hud_gl_draw(&mm_vs, 1); hud_gl_draw(&mm_co, 1); break;     /* 8 + the 4 choices + the port's two */
    case MM_PRESS_START:
        hud_gl_draw(&mm[1], 1);
        if (fe_title_languages > 1) mm_languages(m); else hud_gl_draw(&mm[4], 1);
        break;
    case MM_DIFFICULTY: names_free(); hud_gl_draw(mm, 8); hud_gl_draw(&mm_imp, 1); break;
    case MM_VERSUS:
        names_free();
        hud_gl_draw(mm, 1);                             /* the list's picture, dark behind the rows */
        screen2d_rect(0, 0, screen2d_width(), 480, 0, 0, 0, 185);
        hud_gl_draw(&mm[2], 2);                         /* the help's button and word */
        mm_versus(m);
        break;
    case MM_COOP:
        names_free();
        hud_gl_draw(mm, 1);
        screen2d_rect(0, 0, screen2d_width(), 480, 0, 0, 0, 185);
        hud_gl_draw(&mm[2], 2);
        mm_coop(m);
        break;
    default: break;
    }
}

/* ---- the dialog box and the menu list (ClDialog / ClTempMenu) ------------------------------------- */

/* one piece of the frame: the box from corner a to corner b, a's texel (ua, va), b's (ub, vb) (32 x 32
   texels to the piece); either corner may be the right / lower one (the Xbox mirrors the corner piece
   this way) */
static void piece(unsigned tex, float xa, float ya, float ua, float va, float xb, float yb, float ub, float vb)
{
    if (!tex) return;
    if (xa > xb) { float t = xa; xa = xb; xb = t; t = ua; ua = ub; ub = t; }
    if (ya > yb) { float t = ya; ya = yb; yb = t; t = va; va = vb; vb = t; }
    screen2d_quad(tex, xa, ya, xb, yb, ua / 32.0f, va / 32.0f, ub / 32.0f, vb / 32.0f, 0xffffffffu, 1);
}

/* 0xC9370: the frame (x, y, w, h) in 32-unit pieces: corners (the startup texture 0, mirrored), the
   top / bottom edges (3) and sides (1) in 32-unit tiles with a stretched last one, the inside (2) */
static void dialog_box(float x, float y, float w, float h)
{
    unsigned cor = hud_gl_ui_texture(0), side = hud_gl_ui_texture(1), fill = hud_gl_ui_texture(2),
             top = hud_gl_ui_texture(3);
    float lw = w - 64 < 0 ? 0 : w - 64, lh = h - 64 < 0 ? 0 : h - 64;
    float yb = h - 33 + y;   /* the bottom row's top */
    piece(cor, x + 32, y, 32, 0, x, y + 32, 0, 32);
    piece(cor, x + 32, yb, 32, 32, x, yb + 32, 0, 0);
    piece(cor, x + w, y, 0, 0, x + w - 32, y + 32, 32, 32);
    piece(cor, x + w, yb, 0, 32, x + w - 32, yb + 32, 32, 0);
    float i;
    for (i = 0; i <= lw - 32; i += 32) {
        piece(top, x + 64 + i, y, 32, 0, x + 32 + i, y + 32, 0, 32);
        piece(top, x + 64 + i, yb, 32, 32, x + 32 + i, yb + 32, 0, 0);
    }
    piece(top, x + lw + 33, y, 32, 0, x + 32 + i, y + 32, 0, 32);
    piece(top, x + lw + 33, yb, 32, 32, x + 32 + i, yb + 32, 0, 0);
    for (i = 0; i <= lh - 32; i += 32) {
        piece(side, x + 32, y + 32 + i, 32, 0, x, y + 64 + i, 0, 32);
        piece(side, x + w, y + 32 + i, 0, 0, x + w - 32, y + 64 + i, 32, 32);
    }
    piece(side, x + 32, y + 32 + i, 32, 0, x, y + lh + 32, 0, 32);
    piece(side, x + w, y + 32 + i, 0, 0, x + w - 32, y + lh + 32, 32, 32);
    float j;
    for (j = 0; j <= lh - 32; j += 32) {
        for (i = 0; i <= lw - 32; i += 32)
            piece(fill, x + 32 + i, y + 32 + j, 0, 0, x + 64 + i, y + 64 + j, 32, 32);
        piece(fill, x + 32 + i, y + 32 + j, 0, 0, x + lw + 33, y + 64 + j, 32, 32);
    }
    for (i = 0; i <= lw - 32; i += 32)
        piece(fill, x + 32 + i, y + 32 + j, 0, 0, x + 64 + i, y + lh + 32, 32, 32);
    piece(fill, x + 32 + i, y + 32 + j, 0, 0, x + lw + 33, y + lh + 32, 32, 32);
}

/* 0xD0700: the menu's shown rows from (x, y), each in a box 500 across and a line high (font 0: 25,
   1: 30, 2: 40), left-aligned, at the box's bottom; a black shadow 1 right and down; the choice
   0xFF4DDAF4 (when highlighted), a disabled row 0xFF808080, the others their colour (white by
   default); the cursor (startup texture 4) left of the choice.
   Estimate: the cursor's place up and down (0xE1680 is given y = -1: the current text position). */
static void menu_list(const FeMenu *m, float x, float y)
{
    int font = (int)m->font, lh = font == 0 ? 25 : font == 2 ? 40 : 30;
    uint32_t end = m->count;
    if (m->shown < m->count) end = m->first + m->shown;
    for (uint32_t i = m->first, k = 0; i < end && i < FE_MENU_MAX; i++, k++) {
        uint16_t num[64];
        const uint16_t *t = m->entry[i] == FE_LINE_CHECKPOINT ? wide16(num, 64, lang_word("Restart from checkpoint")) : hud_string(m->entry[i]);
        if (m->entry[i] & FE_COST) {   /* a cost row: the points as a number (the Xbox kept its text) */
            char c[12];
            snprintf(c, sizeof c, "%u", (unsigned)(m->entry[i] & ~FE_COST));
            int k = 0;
            for (; c[k] && k < 15; k++) num[k] = (uint16_t)c[k];
            num[k] = 0;
            t = num;
        }
        uint32_t c;
        if (!m->enabled[i]) c = 0xff808080u;
        else if (m->current == m->first + k && m->highlight) c = 0xff4ddaf4u;
        else c = m->color[i];
        hud_gl_text_box(font, t, x + 1, y + 1, 500, (float)lh, 1, 4, 1, 0xff000000u);
        hud_gl_text_box(font, t, x, y, 500, (float)lh, 1, 4, 1, c);
        if (m->cursor && i == m->current && hud_gl_ui_texture(4))
            screen2d_quad(hud_gl_ui_texture(4), x - 38, y + (float)lh - 32, x - 5, y + (float)lh, 0, 0, 1, 1,
                          0xffffffffu, 1);
        y += (float)lh;
    }
}

/* the dialog over a screen (as 0x76EF0's end): its title (font 1, white with a black shadow, 270
   across from 185) and its menu in a box 400 across from 120, in the middle up and down */
static void dialog_draw(const uint16_t *title, const FeMenu *m)
{
    int fh = hud_gl_font_height(1), lines = title ? hud_gl_text_lines(1, title, 270) : 0;
    int h = fh * lines + ((int)m->count + 2) * 30, y = (480 - h) / 2;
    screen2d_shift(page_shift());   /* in the middle, with the screen's records */
    dialog_box(120, (float)y, 400, (float)h);
    if (lines) {
        hud_gl_text_box(1, title, 186, (float)y + 31, 270, (float)(fh * lines), 1, 3, 1, 0xff000000u);
        hud_gl_text_box(1, title, 185, (float)y + 30, 270, (float)(fh * lines), 1, 3, 1, 0xffffffffu);
    }
    if (m->count) menu_list(m, 200, (float)(fh * lines + 30 + y));
    screen2d_shift(0);
}

/* the level's pause and death menus: the same dialog over the picture (inside screen2d_begin / _end) */
void fe_gl_dialog(int w, int h, const uint16_t *title, const FeMenu *m)
{
    scr_w = w; scr_h = h;
    dialog_draw(title, m);
}

/* the help over a page (ClDialog::initHelp 0xC9240, drawn by 0xC9B60 / 0xC9A10): while its button is held */
static int help_page = -1, help_held;
void fe_gl_help(int page) { help_page = page; }
void fe_gl_help_held(int on) { help_held = on; }
static void help_draw(void)
{
    const int32_t *pg = help_held ? gt_help_page(help_page) : NULL;
    if (!pg) return;
    FeMenu m;
    int icon[4];
    memset(&m, 0, sizeof m);
    fe_menu_clear(&m);
    for (int i = 0; i < 4; i++) {
        const int32_t *l = pg[i] >= 0 ? gt_help_line(pg[i]) : NULL;
        if (!l) continue;
        icon[m.count] = l[0];
        fe_menu_add(&m, (uint32_t)l[1]);
    }
    /* the port's rows: 30 each, the button's picture and the words in the middle of it (the Xbox's are lower from row to row, and its
       big d-pad lies over the words) */
    const uint16_t *title = help_page == 1 ? hud_string(0x3bc) : NULL;
    int fh = hud_gl_font_height(1), lines = title ? hud_gl_text_lines(1, title, 270) : 0;
    int h = fh * lines + ((int)m.count + 2) * 30, y = (480 - h) / 2 + fh * lines + 30;
    screen2d_shift(page_shift());
    dialog_box(120, (float)((480 - h) / 2), 400, (float)h);
    if (title) {
        hud_gl_text_box(1, title, 186, (float)(y - fh * lines + 1), 270, (float)(fh * lines), 1, 3, 1, 0xff000000u);
        hud_gl_text_box(1, title, 185, (float)(y - fh * lines), 270, (float)(fh * lines), 1, 3, 1, 0xffffffffu);
    }
    for (uint32_t i = 0; i < m.count; i++) {
        unsigned t = hud_gl_ui_texture(icon[i]);
        float s = icon[i] == 7 ? 44.0f : 30.0f, mid = (float)y + 30.0f * (float)i + 15.0f;      /* (the d-pad's has a wide edge) */
        float x = icon[i] == 7 ? 174.0f : 178.0f, at = mid + 3.0f;
        for (int k = 0; t && k < (icon[i] == 7 ? 2 : 1); k++)       /* (dark grey on black: lit up by itself) */
            screen2d_quad(t, x - s * 0.5f, at - s * 0.5f, x + s * 0.5f, at + s * 0.5f, 0, 0, 1, 1, 0xffffffffu, k ? 2 : 1);
        hud_gl_text_box(0, hud_string(m.entry[i]), 207, mid - 14.0f, 300, 30, 1, 0, 1, 0xff000000u);
        hud_gl_text_box(0, hud_string(m.entry[i]), 206, mid - 15.0f, 300, 30, 1, 0, 1, 0xffffffffu);
    }
    screen2d_shift(0);
}

/* ---- the level select (ClGameModeLevelSelect: the map) ----------------------------------------- */

static HudSprite lsA[74], lsB[8], lsD[41];
static uint16_t ls_line[4][64];     /* the hero lines (the records' own text buffers, +0x38) */

/* per place: its strings (Xbox 0x1A46C4) and pictures (0x1A49D4), read from the user's Default.xbe
   (game_tables.c) */

static void tpl_copy(HudSprite *s, const FeTpl *t, int n)
{
    for (int i = 0; i < n; i++)
        s[i] = rec(t[i].type, t[i].x, t[i].y, t[i].w, t[i].h, t[i].tu, t[i].tv, t[i].argb, t[i].align, t[i].font,
                   t[i].shadow), s[i].shown = t[i].shown;
}

static int done_any(int m)
{
    return gcfg_mission_complete((uint8_t)m, 1) == 1 || gcfg_mission_complete((uint8_t)m, 2) == 1 ||
           gcfg_mission_complete((uint8_t)m, 3) == 1;
}

static void ls_setup(void)                                         /* 0x737C2 + 0x74750 */
{
    tpl_copy(lsA, gt_template(GT_LS_MAP), 74);
    tpl_copy(lsB, gt_template(GT_LS_HERO), 8);
    tpl_copy(lsD, gt_template(GT_LS_CODES), 41);
    /* the map's pictures (roads, the gold signs, the round picture) are placed for its 448 lines, which fill the page here: x 480 / 448, as its
       effects (pfx_y). Without, the gold signs lay 7 % above their red ones on the map (reported: Weathertop's) */
    for (int i = 1; i <= 64; i++) if (lsA[i].type == 8) { lsA[i].y = lsA[i].y * 480 / 448; lsA[i].h = lsA[i].h * 480 / 448; }
    if (lsB[0].h == 448) lsB[0].h = 480;        /* (as sl_setup: the page's whole height) */
    if (lsD[0].h == 448) lsD[0].h = 480;
    /* the map and its roads (16-29 the roads in the order of the table) */
    lsA[0].tex = 0;
    lsA[1].tex = 38; lsA[2].tex = 39;
    for (int i = 3; i <= 16; i++) lsA[i].tex = 37 + i;
    for (int i = 17; i <= 29; i++) lsA[i].tex = 38 + i;
    /* the lit markers of the places */
    static const uint8_t lit[34] = { 16, 20, 12, 10, 9, 11, 17, 18, 19, 13, 14, 15, 21, 4, 4, 4, 4, 4, 4, 4, 4,
                                     7, 4, 7, 4, 5, 4, 5, 4, 6, 4, 6, 4, 8 };
    for (int i = 0; i < 34; i++) lsA[30 + i].tex = lit[i];
    lsA[72].tex = 25; lsA[73].wtext = hud_string(2);
    lsB[1].tex = 33; lsB[2].wtext = hud_string(6); lsB[3].tex = 35; lsB[4].wtext = hud_string(0xc);
    lsB[5].wtext = hud_string(0); lsB[6].tex = 25; lsB[7].wtext = hud_string(2);
    lsD[0].tex = 37; lsD[39].tex = 25; lsD[40].wtext = hud_string(2);
    static const uint16_t dstr[7] = { 0x82, 0x83, 0x85, 0x86, 0x87, 0x88, 0x8e };
    for (int i = 0; i < 7; i++) lsD[1 + i].wtext = hud_string(dstr[i]);
    static const uint8_t dtex[24] = { 25, 25, 28, 28, 27, 27, 26, 26, 27, 28, 27, 28, 27, 25, 26, 28, 27, 28, 26,
                                      25, 25, 28, 26, 27 };
    for (int i = 0; i < 24; i++) lsD[8 + i].tex = dtex[i];
    static const uint16_t dstr2[5] = { 0x89, 0x8a, 0x8b, 0x8c, 0x81 };
    for (int i = 0; i < 5; i++) lsD[32 + i].wtext = hud_string(dstr2[i]);
    lsD[37].tex = 114; lsD[38].tex = 116;
    int tw = (int)hud_gl_text_width_w(0, hud_string(0x8c));
    lsD[37].x = lsD[35].x + 3 + tw;
    lsD[38].x = lsD[35].x + 35 + tw;
    ls_ready = 1;
}

/* the roads shown by what has been done (0x74750's middle part) */
static void ls_roads(void)
{
    for (int m = 2; m <= 10; m++) lsA[1 + m].shown = done_any(m);
    int u7 = ls_item_unlocked(7), u6 = ls_item_unlocked(6), u4 = ls_item_unlocked(4);
    for (int i = 17; i <= 20; i++) lsA[i].shown = u7;
    lsA[21].shown = gcfg_mission_complete(0xc, 4) == 1;
    for (int i = 22; i <= 25; i++) lsA[i].shown = u6;
    for (int i = 26; i <= 29; i++) lsA[i].shown = u4;
}

/* 0x75250: the heroes' lines under a mission: "<hero> <0x1D> <grade>" or "... not done" (0x53) */
static void ls_hero_lines(int item)
{
    int n = ls_orthanc_done() && done_any(0xd) ? 4 : 3;
    if (n == 3) lsA[71].shown = 0;
    for (int i = 0; i < n; i++) {
        HudSprite *s = &lsA[68 + i];
        s->shown = 1;
        int name = i == 0 ? (item == 0 ? 0x77 : 0x74) : 0x74 + i;
        int grade = gcfg_mission_grade((uint8_t)item, i + 1);
        int what = gcfg_mission_complete((uint8_t)item, i + 1) == 1 ? (grade >= 0 && grade < 4 ? 0x1c2 + grade : -1) : 0x53;
        uint16_t *o = ls_line[i];
        int k = 0;
        const uint16_t *parts[5] = { hud_string((uint32_t)name), NULL, hud_string(0x1d), NULL,
                                     what >= 0 ? hud_string((uint32_t)what) : NULL };
        static const uint16_t space[2] = { ' ', 0 };
        parts[1] = parts[3] = space;   /* (0x173E3C: " ") */
        for (int q = 0; q < 5; q++)
            for (const uint16_t *c = parts[q]; c && *c && k < 63; c++) o[k++] = *c;
        o[k] = 0;
        s->wtext = o;
        if (i > 0 && (item == 0 || item == 1)) s->shown = 0;
    }
}

/* 0x745A0: under Orthanc's places one line, for one hero on Orthanc's mission (12): items 0x16 /
   0x18 / 0x1A Aragorn / Legolas / Gimli (0x74-0x76, heroes 1-3), Orthanc (0xC) Isildur (0x77, 4) -
   "<hero> <0x1D> <grade>" or "... not done" (0x53), as 0x75250's lines */
static void ls_orthanc_line(int item)
{
    int k = item == 0x16 ? 0 : item == 0x18 ? 1 : item == 0x1a ? 2 : 3, hero = k + 1;
    int grade = gcfg_mission_grade(0xc, hero);
    int what = gcfg_mission_complete(0xc, hero) == 1 ? (grade >= 0 && grade < 4 ? 0x1c2 + grade : -1) : 0x53;
    static const uint16_t space[2] = { ' ', 0 };
    const uint16_t *parts[5] = { hud_string((uint32_t)(0x74 + k)), space, hud_string(0x1d), space,
                                 what >= 0 ? hud_string((uint32_t)what) : NULL };
    uint16_t *o = ls_line[0];
    int n = 0;
    for (int q = 0; q < 5; q++)
        for (const uint16_t *c = parts[q]; c && *c && n < 63; c++) o[n++] = *c;
    o[n] = 0;
    lsA[68].wtext = o;
    lsA[68].shown = 1;
}

static void ls_place(const FeLevelSelect *s)                      /* 0x76440 + 0x74EE0 */
{
    int it = s->item < 0 || s->item >= LS_ITEMS ? 0 : s->item;
    const LsItem *I = &ls_items[it];
    int t = 0, st = 1, d = 5, lines = 0;    /* which strings: locked */
    if (I->type == 1 && it < 12) {
        if (ls_item_unlocked((uint32_t)I->mission)) { t = 2; st = 3; d = -1; lines = 1; }
    } else if (it == 0x16 || it == 0x18 || it == 0x1a || it == 0xc) {
        if (ls_item_unlocked((uint32_t)it)) { t = 2; st = 3; d = -1; lines = 2; }
    } else if (ls_item_unlocked((uint32_t)it)) { t = 2; st = 3; d = 4; }
    lsA[65].wtext = hud_string((uint32_t)gt_ls_strings(it)[t]);
    lsA[66].wtext = hud_string((uint32_t)gt_ls_strings(it)[st]);
    lsA[67].wtext = hud_string(d < 0 ? 0 : (uint32_t)gt_ls_strings(it)[d]);
    for (int i = 68; i <= 71; i++) lsA[i].shown = 0;
    if (lines == 1) ls_hero_lines(it);
    else if (lines == 2) ls_orthanc_line(it);
    for (int i = 30; i <= 63; i++) lsA[i].shown = 0;
    for (int k = I->first_box; k < I->first_box + I->boxes && k < 74; k++) lsA[k].shown = 1;
    lsA[64].tex = gt_ls_pictures(it)[ls_item_unlocked((uint32_t)it) ? 1 : 0];
}

/* an unlock effect at a place's marker (0xCB720 with the place's marker entry 39 + item) */
static void unlock_fx(int entry, int item)
{
    extern void fe_gl_particle_at_entry(int id, int from);
    fe_gl_particle_at_entry(entry, 39 + item);
}

/* 0x73C60: on entering the map, each thing unlocked since the last visit (ClGameConfig's
   first-time flags, 0xD2470) gets its unlock effects along the map (entries 69-76 at the places'
   markers), once: the flag is cleared (0xD2460) - here, as the Xbox's level select enter does
   (the front end's port leaves it to the renderer) */
static void ls_unlock_effects(void)
{
    for (int i = 0; i <= 0x13; i++) {
        if (!gcfg_first_time_unlocked(i)) continue;
        int shown = 0;
        switch (i) {
        case 2:
            for (int k = 0; k < 5; k++) unlock_fx(69 + k, 13 + k);
            unlock_fx(74, 0); unlock_fx(75, 1); unlock_fx(76, 2);
            shown = 1;
            break;
        case 3: case 5: case 8: case 9: case 10: case 11:
            if (done_any(i - 1)) { unlock_fx(74, i); shown = 1; }
            break;
        case 4: case 6: case 7:
            if (done_any(i - 1)) { unlock_fx(74, i); unlock_fx(69, i == 4 ? 18 : i == 6 ? 19 : 20); shown = 1; }
            break;
        case 12:
            if (ls_orthanc_done() && done_any(0xd)) { unlock_fx(69, 12); shown = 1; }
            break;
        case 13: case 14:
            if (gcfg_pre_mission_level(i - 12) > 3 && ls_item_unlocked(i == 13 ? 7 : 6)) {
                unlock_fx(70, i == 13 ? 21 : 23); shown = 1;
            }
            break;
        case 15:
            if (gcfg_pre_mission_level(3) > 3 && ls_item_unlocked(4)) { unlock_fx(70, 25); gcfg_set_first_time_unlocked(i, 0); }
            /* (falls through to 16 on the Xbox) */
            if (ls_orthanc_cheat || (ls_orthanc_done() && gcfg_pre_mission_level(1) > 8)) { unlock_fx(71, 22); shown = 1; }
            break;
        case 16: case 17: case 18:
            if (ls_orthanc_cheat || (ls_orthanc_done() && gcfg_pre_mission_level(i - 15) > 8)) {
                unlock_fx(71 + (i - 16), i == 16 ? 22 : i == 17 ? 24 : 26); shown = 1;
            }
            break;
        case 19:
            if (gcfg_mission_complete(0xc, 4) == 1) { unlock_fx(74, 27); shown = 1; }
            break;
        default:
            break;
        }
        if (shown) gcfg_set_first_time_unlocked(i, 0);
    }
}

/* the map's effects (the renderer's part of 0x73C10 / 0x76440): a marker on each open place (entry
   39 + the place), the glow on the chosen one (68 for a mission, else 67) at its marker's place */
static int ls_fx_item = -1;     /* the place whose glow is up; -1 none, -2 the map's effects off */

/* 0x744B0: the map's effects off - every place's marker and the glows and unlock effects (67-76);
   on choosing a mission (the hero choice), the cheat codes, and Options (X) */
static void ls_effects_off(void)
{
    for (int i = 0; i < LS_ITEMS; i++) fe_gl_particle_on(39 + i, 0);
    for (int k = 67; k <= 76; k++) fe_gl_particle_on(k, 0);
    ls_fx_item = -2;
}

static void ls_effects(const FeLevelSelect *s)
{
    if (ls_entered || ls_fx_item == -2) {
        /* the open places' markers: the map entered (0x768C0: and its unlock effects, 0x73C60) or
           back from the hero choice or the codes (0x76440 + 0x73C10) */
        for (int i = 0; i < LS_ITEMS; i++)
            if (ls_item_unlocked((uint32_t)i)) fe_gl_particle(39 + i, -1, -1);
        if (ls_entered) {
            for (int k = 79; k <= 83; k++) fe_gl_particle(k, -1, -1);       /* the page's burning edge (0x76D66) */
            ls_unlock_effects();
        }
        ls_entered = 0;
        ls_fx_item = -1;
    }
    if (s->item == ls_fx_item || s->item < 0 || s->item >= LS_ITEMS) return;
    ls_fx_item = s->item;
    int mark = 39 + s->item;
    extern void fe_gl_particle_at_entry(int id, int from);
    fe_gl_particle_at_entry(s->item < 12 ? 68 : 67, mark);
    fe_gl_particle_on(s->item < 12 ? 67 : 68, 0);
}

static void ls_hero(const FeLevelSelect *s)                        /* 0x763C7 */
{
    lsB[0].tex = s->item < 6 ? 1 : s->item < 9 ? 2 : 3;     /* the map from nearby: Moria's, Rohan's, the Deep's plan (0x77DF4) */
    lsB[5].wtext = hud_string((uint32_t)(s->character + 0x74));
    static uint16_t extra_name[24];
    if (s->character == 3 && heroes_extra() >= 0) lsB[5].wtext = ascii16(extra_name, 24, heroes_title(heroes_extra()));
    if (s->step == LS_CONFIRM_YES) { lsB[2].argb = 0xff4ddaf4u; lsB[1].tex = 34; }
    else { lsB[2].argb = 0xff678192u; lsB[1].tex = 33; }
    if (s->step == LS_CONFIRM_NO) { lsB[4].argb = 0xff4ddaf4u; lsB[3].tex = 36; }
    else { lsB[4].argb = 0xff678192u; lsB[3].tex = 35; }
}

/* an extra hero in the fourth hero's place on the carousel: his own figure from his level's file (the viewer's), standing */
static int sel_cast = -1, sel_wait, sel_moves;
static float sel_t;
static void extra_drop(void)
{
    if (sel_cast >= 0) viewer_gl_free();
    sel_cast = -1;
}
/* extra hero k (-1: none) standing in a part of the screen (GL's: y from below) */
static void extra_stand(int k, int x, int y, int w, int h, float turn)
{
    int want = -1;
    for (int i = 0; k >= 0 && i < viewer_gl_count(); i++) if (!strcmp(viewer_gl_name(i), heroes_cast(k))) want = i;
    if (want != sel_cast) {
        extra_drop();
        sel_cast = want;
        sel_wait = 3;               /* (his name first, then the disc) */
        sel_moves = 0;
        sel_t = 0;
    }
    if (want < 0) return;
    if (sel_wait > 0) {
        if (--sel_wait == 0) sel_moves = viewer_gl_load(want);
        return;
    }
    if (sel_moves <= 0) return;
    const float len = viewer_gl_length(0);
    sel_t += scr_dt;
    if (len > 0.0f) sel_t = fmodf(sel_t, len);
    screen2d_end();
    viewer_gl_port(x, y, w, h);
    viewer_gl_draw(scr_w, scr_h, 0, sel_t, -1, 0, 1.0f, turn, 1.4f, 0.5f);
    glViewport(0, 0, scr_w, scr_h);
    view_2d();
}
static void extra_figure(const FeLevelSelect *s)
{
    const int k = s->character == 3 ? heroes_extra() : -1;
    if (k >= 0) fe3d_show(3, 0);
    const int h = (int)((float)scr_h * 0.55f), w = h * 13 / 10;
    extra_stand(k, (scr_w - w) / 2, (int)((float)scr_h * 0.27f), w, h, 0.0f);   /* (where the fourth hero stands) */
}

static void ls_draw(const FeLevelSelect *s)                        /* 0x76EF0 */
{
    if (s->step != LS_CHARACTER && s->step != LS_CONFIRM_YES && s->step != LS_CONFIRM_NO) extra_drop();
    if (!ls_ready) ls_setup();
    if (((s->step != LS_MENU && s->step != LS_MAP) || s->next == FE_OPTIONS) && ls_fx_item != -2)
        ls_effects_off();
    switch (s->step) {
    case LS_MENU: case LS_MAP:
        ls_roads();
        ls_place(s);
        if (s->next != FE_OPTIONS) ls_effects(s);
        hud_gl_draw(lsA, 74);
        pfx_draw();             /* (under the question) */
        break;
    case LS_CHARACTER: case LS_CONFIRM_YES: case LS_CONFIRM_NO:
        ls_hero(s);
        hud_gl_draw(lsB, 8);
        figures_from(1, "xbox/UI/mainmenu.BFF", -1);   /* (the labels over them: not drawn yet) */
        for (int k = ls_character_count(); k < fe3d_count(); k++) fe3d_show(k, 0);
        carousel(s, scr_dt);
        if (s->character == 3 && heroes_extra() >= 0) fe3d_show(3, 0);
        figures_draw();
        extra_figure(s);
        hero_labels(s);
        break;
    case LS_CODES:
        hud_gl_draw(lsD, 41);
        break;
    default:
        break;
    }
    if (s->in_menu || s->step == LS_MENU)
        dialog_draw(s->menu_title ? hud_string((uint32_t)s->menu_title) : NULL, &s->menu);
}

/* ---- the shop (ClGameModeBuy) ---------------------------------------------------------------- */

static HudSprite buy[29];

static uint16_t buy_points_text[64];      /* record 17's own text: "<points> <string 5>" */

/* the move's picture by its class (the picture number: 0x10 -> 1, 0x11-0x16 -> 2, 0x17-0x1A -> 3,
   0x1B-0x1E -> 4, 0x1F-0x21 -> 5, 0x22-0x24 -> 6): x, y, w, h, texture extent (Xbox 0x19FF54); the
   combos' buttons (0x19D278, 7 each; -1 none: shop textures) - both from game_tables.c */

static void buy_load(int hero, int in_play)
{
    static const char code[5] = { 'a', 'a', 'l', 'g', 'i' };
    char path[64];
    snprintf(path, sizeof path, "xbox/UI/%s%c.BFF", in_play ? "upgrade" : "upgbig", code[hero >= 1 && hero <= 4 ? hero : 1]);
    hud_gl_free_shop();
    size_t n = 0;
    uint8_t *d = plat_file_load(path, &n);
    if (d && hero == 4) guest_shop_picture(d, n, 0);     /* (an extra hero in his place: his picture and name) */
    int got = d ? hud_gl_load_shop(d, n) : 0;
    plat_free(d);
    plat_log(PLAT_LOG_INFO, "front end: shop textures %s: %d", path, got);
    buy_hero = hero;
    buy_play = in_play;
}

static void buy_setup(const FeBuy *b)                              /* 0x6DF60 + 0x6DF90 */
{
    int hero = gcfg_hero();
    for (int i = 0; i < 29; i++) {
        const FeTpl *t = &gt_template(GT_BUY)[i];
        buy[i] = rec(t->type, t->x, t->y, t->w, t->h, t->tu, t->tv, t->argb, t->align, t->font, t->shadow);
        buy[i].shown = t->shown;
        buy[i].fe = 3;
    }
    buy[0].tex = 0;
    buy[19].shown = buy[20].shown = b->in_play != 0;
    buy[19].tex = 54; buy[20].tex = 55;   /* (the Xbox: only when its flag 0x425B48 is set) */
    buy[15].tex = 52; buy[16].tex = 53;
    buy[2].tex = 6 + gcfg_curr_level(hero);   /* the hero's level emblem */
    buy[2].shown = buy[16].shown = hero != 4;
    buy[3].tex = 44; buy[4].wtext = hud_string(2);
    buy[12].tex = 39;
    if (!b->in_play) { buy[14].wtext = hud_string(7); buy[11].tex = 37; buy[13].wtext = hud_string(6); }
    else { buy[14].wtext = hud_string(0xc); buy[11].tex = -1; buy[13].wtext = hud_string(0); }
    buy[13].argb = buy[14].argb = 0xff678192u;
    buy[10].tex = 56;
    buy[10].shown = b->in_play != 0;
    buy_points = gcfg_spendable();
}

static void buy_update(const FeBuy *b)                             /* 0x6E86E (+ 0x6E9EE / 0x6EBC6 ...) */
{
    int hero = gcfg_hero(), level = gcfg_curr_level(hero), hi = shop_hero_index(hero);
    /* the tabs (records 9 .. 5 = tabs 0 .. 4): open (1 + tab) or not yet (47 + tab) */
    for (int t = 0; t < SHOP_TABS; t++)
        buy[9 - t].tex = level < shop_table[hi][t][0].level ? 47 + t : 1 + t;
    if (b->level_up > 2.0f * 0.5f && b->tab + 1 < SHOP_TABS) buy[8 - b->tab].tex = 48 + b->tab;   /* the newly opened tab */
    /* Continue / Replay (or Back from a level) */
    buy[14].argb = 0xff678192u; buy[12].tex = 39;
    if (!b->in_play) { buy[13].argb = 0xff678192u; buy[11].tex = 37; }
    if (!b->in_list && b->focus == BUY_REPLAY) { buy[12].tex = 40; buy[14].argb = 0xff4ddaf4u; }
    else if (!b->in_list && b->focus == BUY_CONTINUE && !b->in_play) { buy[11].tex = 38; buy[13].argb = 0xff4ddaf4u; }
    /* the tab's light (0x6E490) */
    buy[10].shown = !b->in_list && b->focus == BUY_TABS && buy[10].tex >= 0;
    static const int16_t tab_x[SHOP_TABS] = { 0x84, 0xc4, 0x106, 0x148, 0x18a };
    if (b->tab >= 0 && b->tab < SHOP_TABS) buy[10].x = tab_x[b->tab];
    /* the move under the cursor */
    buy[1].tex = -1;
    for (int k = 0; k < 7; k++) buy[21 + k].tex = -1;
    buy[28].wtext = hud_string(0);
    buy[18].wtext = hud_string(0);
    if (b->in_play) buy[19].shown = buy[20].shown = 0;
    if (b->in_list) {
        int row = (int)b->list.current;
        const ShopEntry *e = shop_entry(b->tab, row);
        int dim = !gcfg_has_ability(e->ability, hero) && !shop_requirements_met(b->tab, row);
        if (e->icon == -1) {
            if (e->anim != 0) {
                buy[1].tex = e->anim;
                buy[1].argb = dim ? 0x66ffffffu : 0xffffffffu;
                int c = e->anim == 0x10 ? 0 : e->anim <= 0x16 ? 1 : e->anim <= 0x1a ? 2 : e->anim <= 0x1e ? 3 :
                        e->anim <= 0x21 ? 4 : e->anim <= 0x24 ? 5 : -1;
                if (c >= 0) {
                    const int32_t *P = gt_buy_picture(c);
                    buy[1].x = P[0]; buy[1].y = P[1]; buy[1].w = P[2];
                    buy[1].h = P[3]; buy[1].tu = P[4]; buy[1].tv = P[5];
                } else buy[1].tex = -1;
            }
        } else if (e->icon >= 0 && e->icon < 16) {
            if (b->in_play) buy[19].shown = buy[20].shown = 1;
            for (int k = 0; k < 7; k++) {
                int t = gt_buy_combo(e->icon)[k];
                buy[21 + k].tex = t;
                buy[21 + k].argb = dim ? 0x66ffffffu : 0xffffffffu;
            }
            buy[19].argb = buy[20].argb = dim ? 0x66ffffffu : 0xffffffffu;
        }
        if (e->text) buy[18].wtext = hud_string((uint32_t)e->text);
    }
    /* the skill points: down by 100 a frame to what is left, "<points> <string 5>" */
    int now = gcfg_spendable();
    if (buy_points > now) { buy_points -= 100; if (buy_points < now) buy_points = now; }
    else buy_points = now;
    char num[16];
    snprintf(num, sizeof num, "%d", buy_points);
    int k = 0;
    for (const char *c = num; *c && k < 63; c++) buy_points_text[k++] = (uint16_t)*c;
    for (const uint16_t *c = hud_string(5); c && *c && k < 63; c++) buy_points_text[k++] = *c;
    buy_points_text[k] = 0;
    buy[17].wtext = buy_points_text;
}

static void buy_draw(const FeBuy *b)                               /* 0x6E1E0 */
{
    int hero = gcfg_hero();
    if (hero != buy_hero || (b->in_play != 0) != buy_play) { buy_load(hero, b->in_play != 0); buy_setup(b); }
    buy_update(b);
    hud_gl_draw(buy, 29);
    if (!b->in_play && heroes_playing() >= 0) {      /* an extra hero: himself, standing, where the hero shows the moves */
        const int h = (int)((float)scr_h * 0.5f), w = h * 13 / 10;
        const float mid = (514.0f + page_shift()) * (float)scr_h / 448.0f;      /* (the page's point 514, as the hero's) */
        extra_stand(heroes_playing(), (int)mid - w / 2, (int)((float)scr_h * 0.19f), w, h, 0.0f);
    } else if (!b->in_play) {   /* between levels the hero (0xCA430: only the current hero shown) */
        char rel[48];
        static const char code[5] = { 'a', 'a', 'l', 'g', 'i' };
        snprintf(rel, sizeof rel, "xbox/UI/upgbig%c.BFF", code[hero >= 1 && hero <= 4 ? hero : 1]);
        figures_from(2 + hero, rel, hero - 1);
        /* the shop's hero (0x6E5B0): at the screen point (514, 315), depth 20, facing ahead */
        float p[3];
        fe3d_screen_point(514, 315, 20, p);
        fe3d_place(hero - 1, p, 0);
        /* the move shown (0x6E5B0's end): a combo's animations in turn (table 0x19D4B4), each when
           the one before has ended; then (0x6E140) back to standing once the last has ended */
        static int demo_step, demo_row = -1, demo_tab = -1, demo_cur = -1;
        int fig = hero - 1, row = (int)b->list.current, idle = fig == 2 ? 0xa0 : 0x22;
        if (row != demo_row || b->tab != demo_tab || !b->in_list) {   /* (the Xbox's +0x598 starts again) */
            demo_step = 0; demo_row = row; demo_tab = b->tab;
        }
        const ShopEntry *e = b->in_list ? shop_entry(b->tab, row) : NULL;
        int a = e && e->icon >= 0 && e->icon < 16 && demo_step < 7 ? gt_buy_demo(e->icon)[demo_step] : -1;
        if (a != -1) {
            if (demo_step == 0 || fe3d_anim_done(fig)) { fe3d_anim(fig, a, 0, 100); demo_cur = a; demo_step++; }
        } else if (fe3d_anim_done(fig) && demo_cur != idle) {
            fe3d_anim(fig, idle, 1, 0);
            demo_cur = idle;
        }
        figures_draw();
    }
    screen2d_shift(page_shift());
    menu_list(&b->list, 0xa3, 0x9d);
    menu_list(&b->costs, 0x189, 0x9d);
    screen2d_shift(0);
    if (b->dialog >= BUY_DLG_CONFIRM && b->dialog <= BUY_DLG_SAVE)
        dialog_draw(b->dialog_text ? hud_string((uint32_t)b->dialog_text) : NULL, &b->yesno);
}

/* ---- options (ClGameModeOptions) ------------------------------------------------------------- */

static HudSprite opt[45];

static void tpl_into(HudSprite *s, const FeTpl *t, int n, int table)
{
    for (int i = 0; i < n; i++) {
        s[i] = rec(t[i].type, t[i].x, t[i].y, t[i].w, t[i].h, t[i].tu, t[i].tv, t[i].argb, t[i].align, t[i].font,
                   t[i].shadow);
        s[i].shown = t[i].shown;
        s[i].fe = table;
    }
}

static void table_load(int id, const char *rel)
{
    size_t n = 0;
    uint8_t *d = plat_file_load(rel, &n);
    int got = d ? hud_gl_load_table(id, d, n) : 0;
    plat_free(d);
    plat_log(PLAT_LOG_INFO, "front end: %s: %d textures", rel, got);
}

static HudSprite opt_voice[3];      /* its line, its ring, its knob: the row's above, lower */
static HudSprite opt_rate;          /* the last row's name; its choices are what the sound's row had */
static HudSprite opt_imp[3];        /* the fourth difficulty: the chosen one's pair of records and its word, right of Expert's */
#define OPT_IMP_DX 116
static HudSprite opt_fps[7];        /* the counter's row: name, the two choices' records, On and Off (the subtitles' row's, lower) */
static HudSprite opt_tex[10];       /* the textures' row: name, the three choices' records, their words (the sound's row's, lower) */
static int opt_move[9];             /* how far each row is from its place on the Xbox (nine where six were) */
static void opt_setup(void)                                        /* 0x7AAF0 (textures) + 0x7A320 */
{
    if (!opt_loaded) { table_load(HUD_T_OPT, "xbox/UI/options.BFF"); opt_loaded = 1; }
    tpl_into(opt, gt_template(GT_OPTIONS), 45, HUD_T_OPT);
    opt[0].tex = 0; opt[3].tex = opt[4].tex = 1; opt[43].tex = 6;
    static const uint16_t str[16] = { 0x2f, 0x32, 0x33, 0x30, 0x31, 0x26, 0x2a, 0x2b, 0x2c, 8, 9, 8, 9, 0x27, 0x28, 0x29 };
    static const uint8_t at[16] = { 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42 };
    for (int i = 0; i < 16; i++) opt[at[i]].wtext = hud_string(str[i]);
    opt[44].wtext = hud_string(2);
    memset(opt_move, 0, sizeof opt_move);
    if (cheats_menu) {
        int y[7];
        for (int r = 0; r < 6; r++) y[r] = opt[27 + r].y;
        opt[29].wtext = hud_string(0x2e);
        static const uint8_t of[3] = { 4, 2, 6 };
        for (int i = 0; i < 3; i++) { opt_voice[i] = opt[of[i]]; opt_voice[i].y += y[2] - y[1]; }
        opt_rate = opt[29];
        static const uint8_t fps_of[7] = { 30, 13, 14, 15, 16, 36, 37 };
        for (int i = 0; i < 7; i++) opt_fps[i] = opt[fps_of[i]];
        static const uint8_t tex_of[10] = { 29, 7, 8, 9, 10, 11, 12, 33, 34, 35 };
        for (int i = 0; i < 10; i++) opt_tex[i] = opt[tex_of[i]];
        y[6] = y[2];
        const int y7 = y[3], y8 = y[2];
        for (int r = 0; r < 7; r++) opt_move[r] = y[0] - 6 + (y[5] + 12 - y[0]) * r / 8 - y[r];
        opt_move[7] = y[0] - 6 + (y[5] + 12 - y[0]) * 7 / 8 - y7;
        opt_move[8] = y[0] - 6 + (y[5] + 12 - y[0]) - y8;
        for (int i = 1; i < 43; i++) {
            if ((i >= 7 && i <= 12) || (i >= 33 && i <= 35)) { opt[i].y += opt_move[6]; continue; }
            int best = 0, mid = opt[i].y + (i >= 27 ? 0 : opt[i].h / 2 - 14);
            for (int r = 1; r < 6; r++) if (abs(mid - y[r]) < abs(mid - y[best])) best = r;
            opt[i].y += opt_move[best];
        }
        for (int i = 0; i < 3; i++) opt_voice[i].y += opt_move[2];
        opt_rate.y += opt_move[6];
        for (int i = 0; i < 7; i++) opt_fps[i].y += opt_move[7];
        for (int i = 0; i < 10; i++) opt_tex[i].y += opt_move[8];
    }
    static uint16_t imp[24];
    opt_imp[0] = opt[25]; opt_imp[1] = opt[26]; opt_imp[2] = opt[42];
    for (int i = 0; i < 3; i++) opt_imp[i].x += OPT_IMP_DX;
    opt_imp[2].wtext = ascii16(imp, 24, "Impossible");
}

static HudSprite opt_more[3];
#define EXTRA_FROM 226
#define EXTRA_TO 566
static int extra_mid[5];            /* the middle of each word of the extras' row, by its id */
/* a row of choices: the pair of records (lit when it is the current row) shown for the setting */
static void opt_choice(int first, int n, int lit, int which)
{
    for (int k = 0; k < n; k++) {
        opt[first + 2 * k].tex = lit ? 3 : 5;
        opt[first + 2 * k + 1].tex = lit ? 2 : 4;
        opt[first + 2 * k].shown = opt[first + 2 * k + 1].shown = k == which;
    }
}

/* one of the port's own words in the language chosen: the port's translation, else the language pack's (its "P:" words) */
static const uint16_t *ascii16(uint16_t *o, int n, const char *t)
{
    const char *w = lang_word(t);
    wide16(o, n, w);
    if (w != t) return o;
    const uint16_t *x = lang_text(o);
    if (x != o) {
        int k = 0;
        for (; x[k] && k < n - 1; k++) o[k] = x[k];
        o[k] = 0;
    }
    return o;
}

/* the cheats' list over the options: a dialog's box, small letters, what is on at the right */
static void cheat_text(const char *t, float x, float y, float w, uint32_t c)
{
    uint16_t b[64];
    ascii16(b, 64, t);
    hud_gl_text_box(0, b, x + 1, y + 1, w, 25, 1, 4, 1, 0xff000000u);
    hud_gl_text_box(0, b, x, y, w, 25, 1, 4, 1, c);
}
static void cheats_draw(const FeOptions *o)
{
    if (!o->cheats) return;
    const int n = o->from_level ? CHEAT_ROWS : CHEAT_SWITCHES, h = 25 * n + (o->from_level ? 60 : 85);
    float y = (float)(448 - h) * 0.5f + 30.0f;
    screen2d_shift(page_shift());
    dialog_box(100, y - 30.0f, 440, (float)h);
    for (int i = 0; i < n; i++, y += 25.0f) {
        const uint32_t c = i == o->cheat_row ? 0xff4ddaf4u : 0xffffffffu;
        const int on = cheats_row_on(i, o->from_level);
        cheat_text(cheats_row_name(i), 180, y, 250, c);
        if (on >= 0) cheat_text(on ? "On" : "Off", 450, y, 60, on ? 0xff4ddaf4u : 0xffb0b0b0u);
        else if (i == o->cheat_used) cheat_text("Done", 450, y, 60, 0xff4ddaf4u);
        if (i == o->cheat_row && hud_gl_ui_texture(4)) screen2d_quad(hud_gl_ui_texture(4), 142, y - 3.0f, 174, y + 29.0f, 0, 0, 1, 1, 0xffffffffu, 1);
    }
    if (!o->from_level) cheat_text("The others: pause a level first", 180, y, 330, 0xffb0b0b0u);
    screen2d_shift(0);
}

/* the films' list: ten at a time */
#define FILM_ROWS 11
static void film_name(int i, uint16_t *o, int n)
{
    const FeFilm *f = &fe_films[i];
    const uint16_t *t = f->text ? hud_string(f->text) : NULL;
    int k = 0;
    if (!t) { ascii16(o, n, "Trailer"); return; }
    for (; t[k] && k < n - 4; k++) o[k] = t[k];
    if (f->part) { o[k++] = ' '; o[k++] = (uint16_t)('0' + f->part); }
    o[k] = 0;
}
static void films_draw(const FeOptions *o)
{
    if (!o->films) return;
    int h = 25 * FILM_ROWS + 100, first = o->film - FILM_ROWS / 2;
    if (first > fe_film_count - FILM_ROWS) first = fe_film_count - FILM_ROWS;
    if (first < 0) first = 0;
    float y = (float)(448 - h) * 0.5f + 30.0f;
    screen2d_shift(page_shift());
    dialog_box(90, y - 30.0f, 460, (float)h);
    const uint16_t *t = hud_string(100);            /* "Choose an FMV to play:", there but never used on the disc */
    hud_gl_text_box(0, t, 91, y + 1, 460, 25, 0, 4, 1, 0xff000000u);
    hud_gl_text_box(0, t, 90, y, 460, 25, 0, 4, 1, 0xffb0b0b0u);
    y += 34.0f;
    for (int i = first; i < first + FILM_ROWS && i < fe_film_count; i++, y += 25.0f) {
        uint16_t b[64];
        film_name(i, b, 64);
        hud_gl_text_box(0, b, 171, y + 1, 370, 25, 1, 4, 1, 0xff000000u);
        hud_gl_text_box(0, b, 170, y, 370, 25, 1, 4, 1, i == o->film ? 0xff4ddaf4u : 0xffffffffu);
        if (i == o->film && hud_gl_ui_texture(4)) screen2d_quad(hud_gl_ui_texture(4), 132, y - 3.0f, 164, y + 29.0f, 0, 0, 1, 1, 0xffffffffu, 1);
    }
    screen2d_shift(0);
}

/* the controls' page (the port's): each move and its button on the Vita, the last row the game's own again */
static const char *pad_name(int pad)
{
    switch (pad) {
    case 12: return "Cross"; case 14: return "Circle"; case 13: return "Square"; case 11: return "Triangle";
    case 6: return "L"; case 16: return "R"; case 7: return "Down"; default: return "-";
    }
}
static void controls_draw(const FeOptions *o)
{
    if (!o->controls) return;
    const int rows = FE_CONTROL_ROWS, h = 24 * rows + 118;
    float y = (float)(448 - h) * 0.5f + 30.0f;
    uint16_t b[64];
    static const char *const row_name[5] = { "Left stick", "Right stick", "Start", "Select", "Default buttons" };
    screen2d_shift(page_shift());
    dialog_box(90, y - 30.0f, 460, (float)h);
    ascii16(b, 64, "Controls");
    hud_gl_text_box(0, b, 91, y + 1, 460, 25, 0, 4, 1, 0xff000000u);
    hud_gl_text_box(0, b, 90, y, 460, 25, 0, 4, 1, 0xffb0b0b0u);
    y += 34.0f;
    for (int i = 0; i < rows; i++, y += 24.0f) {
        const int sel = i == o->control_row;
        const uint32_t c = sel ? 0xff4ddaf4u : 0xffffffffu;
        ascii16(b, 64, i < FE_CONTROLS ? fe_controls[i].name : row_name[i - FE_CONTROLS]);
        hud_gl_text_box(0, b, 171, y + 1, 220, 25, 1, 4, 1, 0xff000000u);
        hud_gl_text_box(0, b, 170, y, 220, 25, 1, 4, 1, c);
        if (i >= FE_CONTROLS && i < FE_ROW_DEFAULT) {
            ascii16(b, 64, i == FE_ROW_LEFT ? "Move" : i == FE_ROW_RIGHT ? (fe_settings.stick_attacks ? "Attacks" : "Camera") :
                           i == FE_ROW_START ? "Pause" : "FPS counter");
            hud_gl_text_box(0, b, 391, y + 1, 150, 25, 1, 4, 1, 0xff000000u);
            hud_gl_text_box(0, b, 390, y, 150, 25, 1, 4, 1, c);
        }
        if (i < FE_CONTROLS) {
            char two[48];
            const char *name = pad_name(fe_hooks.pad_of ? fe_hooks.pad_of(fe_controls[i].game) : -1);
            if (fe_controls[i].game == 6) {     /* (the bow / the axes: held to aim, and game button 9 shoots - the speed attack's Cross: player_update_damage_attack) */
                snprintf(two, sizeof two, "%s + %s", lang_word(name), lang_word(pad_name(fe_hooks.pad_of ? fe_hooks.pad_of(9) : -1)));
                name = two;
            }
            ascii16(b, 64, sel && o->control_wait ? "Press a button" : name);
            hud_gl_text_box(0, b, 391, y + 1, 150, 25, 1, 4, 1, 0xff000000u);
            hud_gl_text_box(0, b, 390, y, 150, 25, 1, 4, 1, sel && o->control_wait ? 0xff7ac2d8u : c);
        }
        if (sel && hud_gl_ui_texture(4)) screen2d_quad(hud_gl_ui_texture(4), 132, y - 3.0f, 164, y + 29.0f, 0, 0, 1, 1, 0xffffffffu, 1);
    }
    ascii16(b, 64, o->control_wait ? "Start: keep it as it was" : "Cross: change   Circle: back");
    hud_gl_text_box(0, b, 90, y + 8.0f, 460, 25, 0, 4, 1, 0xffb0b0b0u);
    screen2d_shift(0);
}

static void opt_update(const FeOptions *o)                         /* 0x7A9C0 + 0x7A700 / 0x7A7C0 / 0x7A830 / 0x7A8B0 */
{
    for (int i = 27; i <= 32; i++) opt[i].argb = 0xff9c978cu;
    if (o->row >= 0 && o->row < 6) opt[27 + o->row].argb = 0xff77eaf8u;
    /* the sliders: knob at 234 + volume x 290 */
    opt[1].tex = o->row == OPT_MUSIC ? 3 : 5; opt[5].tex = o->row == OPT_MUSIC ? 2 : 4;
    opt[1].x = opt[5].x = (int)(fe_settings.music * 10.0f * 29.0f + 234.0f);
    opt[2].tex = o->row == OPT_SFX ? 3 : 5; opt[6].tex = o->row == OPT_SFX ? 2 : 4;
    opt[2].x = opt[6].x = (int)(fe_settings.sfx * 10.0f * 29.0f + 234.0f);
    opt_voice[1].tex = o->row == OPT_SOUND_MODE ? 3 : 5; opt_voice[2].tex = o->row == OPT_SOUND_MODE ? 2 : 4;
    opt_voice[1].x = opt_voice[2].x = (int)(fe_settings.voices * 10.0f * 29.0f + 234.0f);
    if (!cheats_menu) opt_choice(7, 3, o->row == OPT_SOUND_MODE, fe_settings.sound_mode);
    else {
        static uint16_t name[20], word[3][8];
        opt_rate.wtext = ascii16(name, 20, "Frame Rate:");
        opt_rate.argb = o->row == OPT_FRAMES ? 0xff77eaf8u : 0xff9c978cu;
        opt[33].wtext = ascii16(word[0], 8, "Auto"); opt[34].wtext = ascii16(word[1], 8, "60"); opt[35].wtext = ascii16(word[2], 8, "30");
        opt_choice(7, 3, o->row == OPT_FRAMES, fe_settings.frames);
        static uint16_t fname[24];
        opt_fps[0].wtext = ascii16(fname, 24, "FPS Counter:");
        opt_fps[0].argb = o->row == OPT_FPS ? 0xff77eaf8u : 0xff9c978cu;
        for (int k = 0; k < 2; k++) {
            const int lit = o->row == OPT_FPS, on = k == (fe_settings.fps ? 0 : 1);
            opt_fps[1 + 2 * k].tex = lit ? 3 : 5;
            opt_fps[2 + 2 * k].tex = lit ? 2 : 4;
            opt_fps[1 + 2 * k].shown = opt_fps[2 + 2 * k].shown = on;
        }
        static uint16_t tname[24], tword[3][16];
        opt_tex[0].wtext = ascii16(tname, 24, "Textures:");
        opt_tex[0].argb = o->row == OPT_TEXTURES ? 0xff77eaf8u : 0xff9c978cu;
        opt_tex[7].wtext = ascii16(tword[0], 16, "Regular"); opt_tex[8].wtext = ascii16(tword[1], 16, "2x"); opt_tex[9].wtext = ascii16(tword[2], 16, "4x");
        for (int k = 0; k < 3; k++) {
            const int lit = o->row == OPT_TEXTURES, on = k == fe_settings.textures;
            opt_tex[1 + 2 * k].tex = lit ? 3 : 5;
            opt_tex[2 + 2 * k].tex = lit ? 2 : 4;
            opt_tex[1 + 2 * k].shown = opt_tex[2 + 2 * k].shown = on;
        }
    }
    opt_choice(13, 2, o->row == OPT_SUBTITLES, fe_settings.subtitles ? 0 : 1);
    opt_choice(17, 2, o->row == OPT_VIBRATION, cheats_menu ? o->extra : fe_settings.vibration ? 0 : 1);
    opt_more[0].shown = opt_more[1].shown = opt_more[2].shown = 0;
    if (cheats_menu) {                  /* (the port's: the extras in place of the vibration) */
        static uint16_t name[16], word[5][20];
        static const char *const extra[5] = { "Cheats", "Characters", "Survival", "Films", "Controls" };
        int ids[5], n = fe_options_extras(o, ids), w[5], all = 0, x = EXTRA_FROM;
        const int to = n == 5 ? EXTRA_TO + 90 : EXTRA_TO;
        opt[31].wtext = ascii16(name, 16, "Extras:");
        /* (up to five words where there were two: as far apart as they have room) */
        for (int i = 0; i < n; i++) all += w[i] = (int)hud_gl_text_width_w(opt[38].font, ascii16(word[i], 20, extra[ids[i]]));
        opt[38].shown = opt[39].shown = 0;
        for (int i = 0; i < n; i++) {
            HudSprite *s = i < 2 ? &opt[38 + i] : &opt_more[i - 2];
            if (i >= 2) *s = opt[38];
            extra_mid[ids[i]] = x + w[i] / 2;
            s->w = w[i] + 40;
            s->x = extra_mid[ids[i]] - s->w / 2;
            s->wtext = word[i];
            s->shown = 1;
            x += w[i] + (n > 1 ? (to - EXTRA_FROM - all) / (n - 1) : 0);
        }
        opt[17].x = opt[18].x = extra_mid[o->extra >= 0 && o->extra < 5 ? o->extra : 0] - opt[17].w / 2;
        opt[17].shown = opt[18].shown = 1;
        opt[19].shown = opt[20].shown = 0;
    }
    opt_choice(21, 3, o->row == OPT_DIFFICULTY, gcfg_difficulty_choice());
    opt_imp[0].tex = o->row == OPT_DIFFICULTY ? 3 : 5;
    opt_imp[1].tex = o->row == OPT_DIFFICULTY ? 2 : 4;
    opt_imp[0].shown = opt_imp[1].shown = gcfg_difficulty_choice() == 3;
}

/* the glow by the current row's setting (0x7A540, the end of 0x7A9C0): on the slider's knob for
   the volumes, else on the chosen value (x 223 / 341 / 467); the rows' places up and down 26, then
   86 / 138 / 198 / 258 / 318 less 3.8 x the row (as the Xbox's float to whole number); the effect
   30 from the main menu, 84 (the map's set: 0xCB720 with 45) from the map, none over a level; at
   (x + 30, y + 23). The Xbox starts it again when the screen opens and when the row or a setting
   changes (its callers of 0x7A9C0); here when its place changes */
static void opt_glow(const FeOptions *o)
{
    if (o->from_level || (o->back_to != FE_MAIN_MENU && o->back_to != FE_LEVEL_SELECT)) return;
    static const int16_t value_x[3] = { 223, 341, 467 };
    static const float base[9] = { 0, 86, 138, 198, 258, 318, 138, 198, 138 };
    const int r = o->row < 9 ? o->row : 8;
    int x, y = (o->row == 0 ? 26 : (int)(base[r] - 3.8f * (float)(o->row == OPT_FRAMES ? OPT_SOUND_MODE : o->row == OPT_FPS ? OPT_SUBTITLES : o->row == OPT_TEXTURES ? OPT_SOUND_MODE : o->row))) + opt_move[r];
    switch (o->row) {
    case OPT_MUSIC: x = 234 + (int)(fe_settings.music * 10.0f * 29.0f); break;
    case OPT_SFX: x = (int)(fe_settings.sfx * 10.0f * 29.0f + 234.0f); break;
    case OPT_SOUND_MODE: if (cheats_menu) { x = (int)(fe_settings.voices * 10.0f * 29.0f + 234.0f); break; }
        x = fe_settings.sound_mode >= 0 && fe_settings.sound_mode < 3 ? value_x[fe_settings.sound_mode] : -1; break;
    case OPT_SUBTITLES: x = value_x[fe_settings.subtitles ? 0 : 1]; break;
    case OPT_VIBRATION: x = cheats_menu ? extra_mid[o->extra >= 0 && o->extra < 5 ? o->extra : 0] - 30 : value_x[fe_settings.vibration ? 0 : 1]; break;
    case OPT_FRAMES: x = value_x[fe_settings.frames < 3 ? fe_settings.frames : 0]; break;
    case OPT_FPS: x = value_x[fe_settings.fps ? 0 : 1]; break;
    case OPT_TEXTURES: x = value_x[fe_settings.textures < 3 ? fe_settings.textures : 2]; break;
    case OPT_DIFFICULTY: x = gcfg_difficulty_choice() == 3 ? value_x[2] + OPT_IMP_DX : value_x[gcfg_difficulty() < 3 ? gcfg_difficulty() : 2]; break;
    default: x = -1;
    }
    if (x < 0) return;
    int at = (o->back_to == FE_MAIN_MENU ? 0 : 1 << 30) | y << 12 | x;
    if (at == opt_glow_at) return;
    opt_glow_at = at;
    fe_gl_particle(o->back_to == FE_MAIN_MENU ? 30 : 84, x + 30, y + 23);
}

/* ---- the character viewer (the port's own page) ---- */
static void viewer_text(const char *t, float y, int font, uint32_t c)
{
    uint16_t b[64];
    ascii16(b, 64, t);
    hud_gl_text_box(font, b, 1, y + 1, 640, 30, 0, 4, 1, 0xff000000u);
    hud_gl_text_box(font, b, 0, y, 640, 30, 0, 4, 1, c);
}
/* what the buttons do, in a row over the page's width */
static void viewer_buttons(const char *const t[4], const int ui[4])
{
    uint16_t b[4][40];
    float w[4], x = 0, all = 0, span = wide() ? 800.0f : 640.0f;
    for (int i = 0; i < 4; i++) all += w[i] = (float)hud_gl_text_width_w(0, ascii16(b[i], 40, t[i])) + (ui[i] >= 0 ? 28.0f : 0.0f);
    x = (640.0f - span) * 0.5f;
    for (int i = 0; i < 4; i++) {
        unsigned p = ui[i] >= 0 ? hud_gl_ui_texture(ui[i]) : 0;
        if (p) screen2d_quad(p, x, 448, x + 24, 472, 0, 0, 1, 1, 0xffffffffu, 1);
        hud_gl_text_box(0, b[i], x + (ui[i] >= 0 ? 28.0f : 0.0f), 450, 300, 25, 1, 4, 1, 0xffd0d0d0u);
        x += w[i] + (span - all) / 3.0f;
    }
}
static void viewer_draw(const FeViewer *v)
{
    if (!opt_loaded) opt_setup();
    static int key = -1;                /* (tools: LOTR_VIEWER_KEY - the figure alone on magenta, to be cut out: tools/vita_livearea.py) */
    if (key < 0) key = getenv("LOTR_VIEWER_KEY") != NULL;
    if (key) {
        screen2d_rect(0, 0, screen2d_width(), 480, 255, 0, 255, 255);
        screen2d_end();
        if (v->moves > 0) viewer_gl_draw(scr_w, scr_h, v->move, v->t, v->from, v->from_t, v->blend, v->turn, v->nearer, v->up);
        view_2d();
        return;
    }
    view_begin(448, 0, 0.6f, 0);
    hud_gl_draw(opt, 1);                                            /* the options' picture, dark */
    view_end();
    screen2d_rect(0, 0, screen2d_width(), 480, 0, 0, 0, 120);
    screen2d_end();
    if (v->moves > 0) viewer_gl_draw(scr_w, scr_h, v->move, v->t, v->from, v->from_t, v->blend, v->turn, v->nearer, v->up);
    view_2d();
    screen2d_shift(page_shift());
    char line[64];
    snprintf(line, sizeof line, "%s  (%d %s %d)", viewer_gl_name(v->who), (int)v->who + 1, lang_word("of"), viewer_gl_count());
    viewer_text(line, 14, 1, 0xff4ddaf4u);
    if (v->moves > 0) snprintf(line, sizeof line, "%s %d %s %d  %s", lang_word("Movement"), (int)v->move + 1, lang_word("of"), (int)v->moves, v->row ? "" : lang_word("(again and again)"));
    else snprintf(line, sizeof line, v->wait > 0 ? "Loading" : "Not on the disc");
    viewer_text(line, 46, 0, 0xffffffffu);
    const char *const does[4] = { "Left / right: who", "Up / down: movement", v->row ? "This one again" : "All in a row", "Back" };
    static const int pic[4] = { -1, -1, 5, 6 };
    viewer_buttons(does, pic);
    screen2d_shift(0);
}

static void opt_draw(const FeOptions *o)                           /* 0x7A4D0 */
{
    if (!opt_loaded) opt_setup();       /* (again after a level: its pictures went with the menus') */
    opt_update(o);
    opt_glow(o);
    hud_gl_draw(opt, 45);
    hud_gl_draw(opt_imp, 3);
    for (int i = 0; i < 3; i++) if (opt_more[i].shown) hud_gl_draw(&opt_more[i], 1);
    if (cheats_menu) { hud_gl_draw(opt_voice, 3); hud_gl_draw(&opt_rate, 1); hud_gl_draw(opt_fps, 7); hud_gl_draw(opt_tex, 10); }
}

/* ---- load / save (ClGameModeLoad / ClGameModeSave) ---------------------------------------------- */

static HudSprite sl[15];
static uint16_t sl_row_text[10][64];

static int slot_byte(int slot, int off) { const uint8_t *p = savegame_slot(slot); return p ? p[off] : 0; }
static int slot_done(int slot, int m, int hero) { return slot_byte(slot, 0x49 + m + hero * 15) != 0; }   /* 0xD0CF0 */
static int slot_level(int slot, int hero)                                                       /* 0xD0F30 */
{
    const uint8_t *p = savegame_slot(slot);
    return p ? (int)(p[0x24 + 4 * hero] | p[0x25 + 4 * hero] << 8 | p[0x26 + 4 * hero] << 16 | (uint32_t)p[0x27 + 4 * hero] << 24) : 0;
}

/* 0x7D330: the slot's furthest place, as a string */
static int slot_place(int slot)
{
    if (slot_done(slot, 0xc, 4)) return 0x82;
    for (int h = 1; h <= 3; h++)
        if (slot_done(slot, 0xb, h) && slot_level(slot, h)) return 0x61;
    for (int m = 0xb; m >= 0; m--)
        for (int h = 1; h <= 3; h++)
            if (slot_done(slot, m, h)) return m != 0xb ? m + 0x56 : 0x60;
    return 0;
}

/* 0x7D6B0: "<place> - <date time>" (0xE3680), or string 0xE6 for an empty slot.
   Estimate: the date as dd/mm/yy hh:mm (the Xbox follows the console's date and clock settings). */
static void slot_text(int slot, uint16_t *o)
{
    int k = 0;
    if (!slot_byte(slot, 0x314)) {
        for (const uint16_t *c = hud_string_xbox(0xe6); c && *c && k < 63; c++) o[k++] = *c;
        o[k] = 0;
        return;
    }
    for (const uint16_t *c = hud_string_xbox((uint32_t)slot_place(slot)); c && *c && k < 60; c++) o[k++] = *c;
    o[k++] = ' '; o[k++] = '-'; o[k++] = ' ';
    const uint8_t *p = savegame_slot(slot);
    char t[32];
    snprintf(t, sizeof t, "%02d/%02d/%02d %02d:%02d", p[0x315 + 3], p[0x315 + 2], (p[0x319] + 2000) % 100, p[0x315 + 1],
             p[0x315]);
    for (const char *c = t; *c && k < 63; c++) o[k++] = (uint16_t)*c;
    o[k] = 0;
}

static void sl_setup(int save)                                     /* 0x78510 / 0x7D460 */
{
    if (!sl_loaded) { table_load(HUD_T_LS, "xbox/UI/loadsave.BFF"); sl_loaded = 1; }
    tpl_into(sl, gt_template(save ? GT_SAVE : GT_LOAD), 15, HUD_T_LS);
    sl[0].h = 480;          /* (the page's whole height, as in pictures of the original: the picture has 448 lines) */
    sl[0].tex = 0; sl[2].tex = 3;
    /* the Xbox's strings (the PS2's number these screens' texts differently: memory cards) */
    sl[1].wtext = hud_string_xbox(save ? 0x45 : 0x46);
    sl[3].wtext = hud_string_xbox(save ? 0x36 : 0x35);
    sl[14].wtext = hud_string(2);
    sl_ready = save;
}

static void sl_draw(const FeSaveLoad *s, int save)                 /* 0x78100 / 0x78170, 0x7CFF0 / 0x7D060 */
{
    if (sl_ready != save) sl_setup(save);
    /* the rows: each slot shown (Load: the slots that hold a game, Save: all ten) */
    for (int i = 0; i < 10; i++) {
        HudSprite *r = &sl[4 + i];
        r->shown = s->step != 0 && i < s->rows;
        r->argb = i == s->row ? 0xff4ddaf4u : 0xffd2d2d2u;
        if (i < s->rows && s->slot_of_row[i] >= 0) { slot_text(s->slot_of_row[i], sl_row_text[i]); r->wtext = sl_row_text[i]; }
        else r->wtext = NULL;
    }
    sl[3].shown = s->step != 0;
    hud_gl_draw(sl, 15);
    /* the question ("save here?" / "overwrite?") */
    if (save && s->step == SL_CONFIRM && s->message == SL_MSG_NONE)
        dialog_draw(s->yesno_title ? hud_string((uint32_t)s->yesno_title) : NULL, &s->yesno);
    /* the messages, a box with only their text (load 0x781E0: damaged 0x123, no saves 0x126; save
       0x7D0E0: failed 0x11B, saved 0x11D - the hard disk's strings, the port's only device) */
    int msg = 0;
    if (!save && s->message == SL_MSG_DAMAGED) msg = 0x123;
    else if (!save && s->message == SL_MSG_NO_SAVES) msg = 0x126;
    else if (save && s->message == SL_MSG_FAILED) msg = 0x11b;
    else if (save && s->message == SL_MSG_SAVED) msg = 0x11d;
    if (msg) {
        static FeMenu none;   /* (the Xbox clears the box's list: no rows) */
        dialog_draw(hud_string_xbox((uint32_t)msg), &none);
    }
}

/* ---- the results (ClGameModeEndMission) --------------------------------------------------------- */

static HudSprite res[44];
static float res_fade;      /* the meters' cross-fade timer (the Xbox's +0x600) */
static float res_rune;      /* the rune's share last frame (+0x3E0) */
static float res_spark;     /* the spark's timer (+0x41C) */

/* the level-up (0x71E70, its effects 7 and 6 being the game's sign of it): the sign (record 36)
   shown and the level emblem the new level's */

static void res_level_up(void) { res_up = 1; }

/* 0x713C0: each meter picture one on in the three (18 -> 19 -> 20 -> 18), both layers */
static void res_meter_cycle(void)
{
    for (int i = 11; i <= 18; i++)
        res[i].tex = res[i].tex == 18 ? 19 : res[i].tex == 19 ? 20 : res[i].tex == 20 ? 18 : res[i].tex;
}

/* 0x71480 (each frame, from the tick 0x72ED0): every 2 s the pictures move on; in between the first
   layer fades out (alpha = left / 2 x 255) as the second fades in (the rest x 255) */
static void res_meter_fade(float dt)
{
    if (res_fade <= 0.0f) { res_fade = 2.0f; res_meter_cycle(); }
    else res_fade -= dt;
    int a0 = 0, a1 = 255;
    if (res_fade > 0.0f) {
        float f = res_fade / 2.0f;
        a0 = (int)(255.0f * f);
        a1 = (int)((1.0f - f) * 255.0f);
    }
    for (int k = 0; k < 4; k++) {
        res[11 + k].argb = (uint32_t)(a0 & 0xff) << 24 | 0xffffffu;
        res[15 + k].argb = (uint32_t)(a1 & 0xff) << 24 | 0xffffffu;
    }
}

/* the rune's spark (0x721C0's end + 0x71280): whenever the rune grows, record 38 shows for 0.5 s,
   fading (alpha = left / 0.5 x 255), at the rune's tip: the arc's centre + (cos, -sin) of the angle
   (sweep, backwards when the record's h is 1, + start) x (radius - 8), less 8 */
static void res_rune_spark(float share, float dt)
{
    if (res_rune < share) { res_spark = 0.5f; res[38].shown = 1; }
    res_rune = share;
    if (share < 0.0f) return;
    if (res_spark > 0.0f) {
        res_spark -= dt;
        if (res_spark <= 0.0f) res[38].shown = 0;
        else res[38].argb = (uint32_t)((int)(res_spark / 0.5f * 255.0f) & 0xff) << 24 | 0xffffffu;
    }
    const HudSprite *a = &res[37];
    float ang = (a->h == 1 ? -a->sweep : a->sweep) + a->start, r = (float)(a->w - 8);
    res[38].x = (int)(cosf(ang) * r + (float)a->x) - 8;
    res[38].y = (int)((float)a->y - sinf(ang) * r) - 8;
}
static uint16_t res_num[6][16];        /* the records' own text buffers: the four counts, XP, points */

static void num_text(uint16_t *o, int v, const uint16_t *after)
{
    char c[16];
    snprintf(c, sizeof c, "%d", v);
    int k = 0;
    for (; c[k] && k < 15; k++) o[k] = (uint16_t)c[k];
    for (const uint16_t *a = after; a && *a && k < 15; a++) o[k++] = *a;
    o[k] = 0;
}

static void res_setup(void)                                        /* 0x71232 + 0x71A05 / 0x71970 */
{
    static int res_for = -1;                /* (whose picture hero 4's is: an extra hero's, or -1 Isildur's) */
    if (res_loaded && res_for != heroes_playing()) { hud_gl_free_table(HUD_T_RS); res_loaded = 0; }
    if (!res_loaded) {
        size_t n = 0;
        uint8_t *d = plat_file_load("xbox/UI/endlvl.BFF", &n);
        res_for = heroes_playing();
        if (d) guest_shop_picture(d, n, 3);
        int got = d ? hud_gl_load_table(HUD_T_RS, d, n) : 0;
        plat_free(d);
        plat_log(PLAT_LOG_INFO, "front end: xbox/UI/endlvl.BFF: %d textures", got);
        res_loaded = 1;
    }
    tpl_into(res, gt_template(GT_RESULTS), 44, HUD_T_RS);
    int hero = gcfg_hero();
    res[0].tex = gcfg_mission_file == 1 ? 3 : (hero >= 1 && hero <= 4 ? hero - 1 : 0);   /* the hero's picture */
    res[7].tex = 4 + gcfg_curr_level(hero);                                            /* the level emblem */
    res[7].shown = res[9].shown = !(gcfg_mission_file == 1 || hero == 4);
    res[1].tex = 28; res[2].tex = 30; res[5].tex = 21; res[8].tex = 41; res[9].tex = 42;
    res[3].wtext = hud_string(6); res[4].wtext = hud_string(7); res[6].wtext = hud_string(2);
    res[3].argb = res[4].argb = 0xff678192u;
    static const uint8_t emb[4] = { 14, 15, 16, 17 }, lbl[4] = { 37, 38, 39, 40 };
    for (int i = 0; i < 4; i++) { res[19 + i].tex = emb[i]; res[23 + i].tex = lbl[i]; }
    /* the meters: grades A .. D left to right, two layers, the second one the next picture of the
       three (18 -> 19 -> 20) fading in over the first (0x71480) */
    static const uint8_t met[8] = { 18, 19, 20, 18, 19, 20, 18, 19 };
    for (int i = 0; i < 8; i++) res[11 + i].tex = met[i];
    res[31].tex = 36; res[32].tex = res[33].tex = 24; res[34].tex = 23; res[35].tex = 33; res[36].tex = 26;
    res[37].tex = 34; res[38].tex = 32; res[39].tex = 35;
    res[37].start = 6.2831853f * 0.25f; res[37].sweep = 0;
    res[40].wtext = hud_string(0x191); res[41].wtext = hud_string(0x193);
    /* the grade columns appear as the count reaches them */
    for (int i = 11; i <= 30; i++) res[i].shown = 0;
    res[36].shown = res[38].shown = res[39].shown = 0;
    res[40].shown = res[41].shown = res[42].shown = res[43].shown = 0;
    res_fade = 0;
    res_rune = 0;
    res_spark = 0;
    res_ready = 1;
}

static void res_update(const FeResults *r)                         /* 0x72320 (the pictures' part) */
{
    /* the columns: D from step 1, C from 4, B from 7, A from 10 (grade k = A 0 .. D 3) */
    for (int k = 0; k < 4; k++) {
        int on = r->step >= 1 + 3 * (3 - k);
        res[19 + k].shown = res[23 + k].shown = res[27 + k].shown = res[11 + k].shown = res[15 + k].shown = on;
        /* the meter: cropped from its bottom to the kills counted so far over the most of a grade.
           Estimate: the fill as counted / most x the meter's height (0x72320 gives __ftol its
           arguments on the x87 stack) */
        for (int layer = 0; layer < 2; layer++) {
            HudSprite *m = &res[11 + 4 * layer + k];
            int bottom = m->y + m->h, fill = r->most > 0 ? (int)(r->shown[k] / (float)r->most * (float)m->h) : 0;
            if (fill > m->h) fill = m->h;
            m->crop[0] = 0; m->crop[2] = 0x27f;
            m->crop[1] = bottom - fill; m->crop[3] = bottom;
        }
        num_text(res_num[k], (int)r->shown[k], NULL);
        res[27 + k].wtext = res_num[k];
    }
    res[39].shown = res[40].shown = res[42].shown = r->step >= 1;
    if (res_up) { res[36].shown = 1; res[7].tex = 4 + gcfg_curr_level(gcfg_hero()); }
    num_text(res_num[4], (int)r->xp_given, NULL);
    res[42].wtext = res_num[4];
    /* the upgrade points: Estimate: the points to spend (as the shop's "<points> <string 5>") */
    num_text(res_num[5], gcfg_spendable(), hud_string(5));
    res[10].wtext = res_num[5];
    /* the kill grade from step 13, in its grade's colour */
    res[41].shown = res[43].shown = r->step >= 13;
    if (r->step >= 13 && r->grade >= 0 && r->grade < 4) {
        static const uint32_t col[4] = { 0xff3e6e66u, 0xffc1c5b9u, 0xff5175a7u, 0xff383994u };
        res[43].wtext = hud_string((uint32_t)(0x1c2 + r->grade));
        res[43].argb = col[r->grade];
    }
    /* Continue / Replay: from step 14, lit by the choice */
    res[1].tex = 28; res[2].tex = 30; res[3].argb = res[4].argb = 0xff678192u;
    if (r->step >= 14) {
        if (r->choice == RS_CONTINUE) { res[1].tex = 29; res[3].argb = 0xff4ddaf4u; }
        else { res[2].tex = 31; res[4].argb = 0xff4ddaf4u; }
    }
    /* the rune (0x721C0): a quarter turn per grade, D first, each by its share counted */
    float f = 0;
    int c[4] = { r->count[3], r->count[2], r->count[1], r->count[0] };
    float s[4] = { r->shown[3], r->shown[2], r->shown[1], r->shown[0] };
    for (int g = 0; g < 4; g++) {
        if (r->step <= 1 + 3 * g) break;
        if (c[g] > 0 && s[g] < (float)c[g]) { f = 0.25f * g + s[g] / (float)c[g] * 0.25f; break; }
        f = 0.25f * (g + 1);
    }
    res[37].sweep = f * 100.0f * 0.01f * 6.2831853f;
    res_rune_spark(f * 100.0f, scr_dt);
    /* the grade emblem's zoom (0x71630) while the flash runs */
    float z = r->flash > 0 ? r->flash / 0.3f * 64.0f : 0;
    res[39].w = res[39].h = (int)z + 64;
    res[39].x = 0x210 - (int)(z * 0.5f); res[39].y = 0xba - (int)(z * 0.5f);
    /* the experience bar (0x71E70): up from y 212 by what of the level is done.
       Estimate: the full height 87 (the template's) */
    int bh = r->bar_span > 0 ? (int)((float)r->bar_now / (float)r->bar_span * 87.0f) : 0;
    if (bh < 0) bh = 0;
    if (bh > 87) bh = 87;
    res[32].h = bh; res[32].y = 0xd4 - bh;
}

static void res_draw(const FeResults *r)                           /* 0x71350 */
{
    if (!res_ready) res_setup();
    res_update(r);
    res_meter_fade(scr_dt);
    hud_gl_draw(res, 44);
    if (r->dialog == RS_DLG_REPLAY || r->dialog == RS_DLG_SAVE)
        dialog_draw(r->dialog_text ? hud_string((uint32_t)r->dialog_text) : NULL, &r->yesno);
}

/* ---- the galleries (ClGameModeStills) ------------------------------------------------------------ */

static HudSprite stl[3];


static void stl_draw(const FeStills *s)                            /* 0x7F450 (enter) + 0x7F3C0 */
{
    if (s->gallery != stl_gallery) {   /* UI/stills1-4.BFF: ten pictures and the button (table 0x437728) */
        char path[48];
        snprintf(path, sizeof path, "xbox/UI/stills%d.BFF", s->gallery + 1);
        hud_gl_free_table(HUD_T_ST);
        table_load(HUD_T_ST, path);
        tpl_into(stl, gt_template(GT_STILLS), 3, HUD_T_ST);
        stl[1].tex = 10;
        stl[2].wtext = hud_string(2);
        stl_gallery = s->gallery;
    }
    stl[0].tex = s->picture;
    hud_gl_draw(stl, 3);
}

/* ---- the start-up's legal text (ClGameModeStartup 0x7E630) ---------------------------------------- */

static void su_draw(const FeStartup *s)
{
    /* the language (step 0: 0x7EA50 then the dialog 0xC9B60): "Please select a language." (0xB4)
       over the languages' names (0xB5, parts 0-2: the US disc has only English, so it never asks).
       The memory messages (steps 1-2: 0x7E780 / 0x7EC20, strings 0x10E-0x11A) are never reached:
       the port's save folder needs no questions */
    if (s->step == SU_LANGUAGE) {
        dialog_draw(hud_string((uint32_t)s->languages_title), &s->languages);
        return;
    }
    if (s->step != SU_LEGAL) return;
    /* font 1, white, centred across and up and down: string 0xD in (32, 32, 576, 416), 0xF in
       (32, 328, 576, 60), 0xE in (32, 388, 576, 60) */
    screen2d_shift(page_shift());
    hud_gl_text_box(1, hud_string(0xd), 32, 32, 576, 416, 0, 0, 1, 0xffffffffu);
    hud_gl_text_box(1, hud_string(0xf), 32, 328, 576, 60, 0, 0, 1, 0xffffffffu);
    hud_gl_text_box(1, hud_string(0xe), 32, 388, 576, 60, 0, 0, 1, 0xffffffffu);
    screen2d_shift(0);
}

/* ---- the credits (ClGameModeCredits 0x70E70: the lines; the scroller 0x3F660-0x3F9A0) ------------ */

#define CR_LINES 400
typedef struct { const uint16_t *text; uint32_t argb; int font; } CrLine;
static CrLine cr_line[CR_LINES];
static float cr_offset;       /* how far the lines have moved up */

/* a line's height: its font's, times the lines it takes in the box (a line wider than the box
   wraps; Estimate: the Xbox's scroller line 0x3F760 is not decoded) */
static int cr_height(int i)
{
    int n = hud_gl_text_lines(cr_line[i].font, cr_line[i].text, 496);
    return hud_gl_font_height(cr_line[i].font) * (n > 1 ? n : 1);
}

static void cr_build(void)                                         /* 0x71010 + 0x70E70 */
{
    static uint8_t *bundle;   /* UI/credits.BFF: the credits' own strings (kept) */
    if (!bundle) {
        size_t n = 0;
        bundle = plat_file_load("xbox/UI/credits.BFF", &n);
        if (bundle && hud_strings_find_credits(bundle, n) != 0) plat_log(PLAT_LOG_WARN, "front end: no credits strings");
    }
    int font = 2;
    uint32_t argb = 0xff4ddaf4u;
    cr_count = 0;
    for (uint32_t id = 1; id < 2000 && cr_count < CR_LINES; id++) {
        const uint16_t *t = hud_string_credits(id);
        if (!t) break;
        if (t[0] >= '1' && t[0] <= '9' && t[1] == 0) {   /* "9" ends; "1"-"6" set the style */
            int c = t[0] - '0';
            if (c == 9) break;
            if (c <= 6) {
                font = c <= 2 ? 2 : c <= 4 ? 1 : 3;
                argb = c & 1 ? 0xff4ddaf4u : 0xffd2d2d2u;
                continue;
            }
        }
        cr_line[cr_count].text = t; cr_line[cr_count].argb = argb; cr_line[cr_count].font = font;
        cr_count++;
    }
    cr_offset = 0;
}

/* fe_hooks.credits_scroll: the lines move up `speed` units a frame (the Xbox's frame: 1/60 s here);
   0 when the last line has gone. Estimate: the speed is in units per 1/60 s */
int fe_gl_credits_scroll(float dt, float speed)
{
    if (cr_count < 0) cr_build();
    cr_offset += speed * dt * 60.0f;
    float total = 0;
    for (int i = 0; i < cr_count; i++) total += (float)cr_height(i);
    return cr_offset < total + 480.0f;
}

static void cr_draw(void)
{
    if (cr_count < 0) cr_build();
    screen2d_shift(page_shift());
    float y = 480.0f - cr_offset;   /* the first line comes in at the bottom of the box (72, 0, 496, 480) */
    for (int i = 0; i < cr_count; i++) {
        int lh = cr_height(i);
        if (y + (float)lh > 0 && y < 480.0f)
            hud_gl_text_box(cr_line[i].font, cr_line[i].text, 72, y, 496, (float)lh, 0, 0, 1, cr_line[i].argb);
        y += (float)lh;
    }
    screen2d_shift(0);
}

/* ---- the front end's particle effects (ClFrontEndPfxInterface, Xbox 0xCB0B0 - 0xCB880) ------------
   The control table 0x1B1668 (entries of 0x20 bytes, filled by the start-up code 0x111EB0 /
   0x1121C0; game_tables.c rebuilds it from the user's Default.xbe): per entry the effect and its place on the 640 x 480 screen and a turn
   about x; entries 0-38 for the menus (cast to depth 22), 39-85 for the map (depth 20: 0xCB880).
   An effect starts at its place, or at one the screen gives (0xCB590 / 0xCB720), cast into the
   world (0xCAEF0) and turned (0x25800); a switch shows it or not (0xCB130). The effects are the
   screen bundle's particle asset (tag 700), run and drawn by the game's particle code
   (pfxdraw_gl.c). Estimates: a switched-off effect is stopped (the Xbox keeps it running
   hidden) */
#define FE_PFX 86
static struct { int handle, on, x, y; } fe_pfx[FE_PFX];
static PfxDrawGL fe_pd;
static int fe_pd_from;      /* whose effects are loaded: as fe3d_from */

static void pfx_stop(int id)
{
    if (fe_pfx[id].handle >= 0) pfxdraw_effect_stop(fe_pfx[id].handle);
    fe_pfx[id].handle = -1;
}

/* The places are for a page of 448 lines: x 480 / 448 (0xCB4C0 / 0xCB590 / 0xCB720: 0x17B540). Then 0xCB2A0 pulls them to the middle,
   0.82 across (with 0xCAEF0's 1.5 for 1.33: 0.92) and 0.925 up and down: as much as the Xbox draws its page smaller than the screen.
   Here the page has its full size, so neither */
static int pfx_y(int y) { return (int)((float)y * (480.0f / 448.0f)); }

static void pfx_start(int id)
{
    pfx_stop(id);
    if (!fe_pd_from || !gt_pfx(id)->effect) return;
    float w[3];
    fe3d_screen_point((float)fe_pfx[id].x, (float)fe_pfx[id].y, id < 39 ? 22.0f : 20.0f, w);
    w[0] *= 16.0f / 9.0f / 2.0f;        /* (the figures stand wider than asked, 1.5 for 1.33: not so the effects, which lie on the page: see pfx_y) */
    fe_pfx[id].handle = pfxdraw_effect_start_rot((uint32_t)gt_pfx(id)->effect, w,
                                                 gt_pfx(id)->turned ? 1.5707964f : 0.0f);
}

/* fe_hooks.particle: entry id at (x, y), or its own place for x = y = -1 (0xCB4C0 / 0xCB590) */
void fe_gl_particle(int id, int x, int y)
{
    if (id < 0 || id >= FE_PFX) return;
    if (id == 7 && fe_game.screen == FE_END_MISSION) res_level_up();
    fe_pfx[id].x = x == -1 && y == -1 ? gt_pfx(id)->x : x;
    fe_pfx[id].y = pfx_y(x == -1 && y == -1 ? gt_pfx(id)->y : y);
    if (id == 0x1a && y == 0x18a && wide()) fe_pfx[id].y += MM_LOWER;
    fe_pfx[id].on = 1;
    pfx_start(id);
}

/* an entry started at another entry's place (0xCB720 with the place table's x, y) */
void fe_gl_particle_at_entry(int id, int from)
{
    if (from < 0 || from >= FE_PFX) return;
    fe_gl_particle(id, gt_pfx(from)->x, gt_pfx(from)->y);
}

/* fe_hooks.particle_on (0xCB130) */
void fe_gl_particle_on(int id, int on)
{
    if (id < 0 || id >= FE_PFX) return;
    fe_pfx[id].on = on != 0;
    if (!on) pfx_stop(id);
    else if (fe_pfx[id].handle < 0 || pfxdraw_effect_dead(fe_pfx[id].handle)) {
        if (!fe_pfx[id].x && !fe_pfx[id].y) { fe_pfx[id].x = gt_pfx(id)->x; fe_pfx[id].y = pfx_y(gt_pfx(id)->y); }
        pfx_start(id);
    }
}

/* the effects of a bundle file (the screen's): loaded once per bundle; every effect stopped */
static void pfx_from(int which, const uint8_t *bundle, size_t size)
{
    if (fe_pd_from == which) return;
    pfxdraw_effects_stop();
    for (int i = 0; i < FE_PFX; i++) fe_pfx[i].handle = -1;
    if (fe_pd_from) pfxdraw_gl_free(&fe_pd);
    fe_pd_from = pfxdraw_gl_load(&fe_pd, bundle, size) == 0 ? which : 0;
}

/* the effects gone: the game's particle machine (pfx_machine_init, one for the program) is the
   level's while a level runs, so they are loaded again with the front end's bundle */
static void pfx_unload(void)
{
    if (!fe_pd_from) return;
    pfxdraw_effects_stop();
    for (int i = 0; i < FE_PFX; i++) fe_pfx[i].handle = -1;
    pfxdraw_gl_free(&fe_pd);
    fe_pd_from = 0;
}

/* run and draw the effects that are on (0xCB490: after the screen's records) */
static void pfx_draw(void)
{
    if (!fe_pd_from) return;
    screen2d_end();
    pfxdraw_effects_tick(scr_dt);
    /* the page's place in the whole screen, so that they go on past its edge */
    const int vh = view_h ? view_h : scr_h, vw = view_stretch ? view_w : vh * 4 / 3, vx = view_stretch ? view_x : view_left ? 0 : (scr_w - vw) / 2;
    const float sx = (float)vw / (float)scr_w, sy = (float)vh / (float)scr_h;
    const float ox = (float)(2 * vx + vw) / (float)scr_w - 1.0f, oy = (float)(2 * view_y + vh) / (float)scr_h - 1.0f;
    glViewport(0, 0, scr_w, scr_h);
    float VP[16];
    fe3d_view_proj(VP);
    for (int c = 0; c < 4; c++) {
        VP[4 * c] = sx * VP[4 * c] + ox * VP[4 * c + 3];
        VP[4 * c + 1] = sy * VP[4 * c + 1] + oy * VP[4 * c + 3];
    }
    static const float eye[3] = { 0, 0, 0 }, right[3] = { 1, 0, 0 }, up[3] = { 0, 0, 1 }, fwd[3] = { 0, 1, 0 };
    pfxdraw_effects_draw(&fe_pd, VP, eye, right, up, fwd);
    view_2d();
}

/* ---- the frame ---------------------------------------------------------------------------------- */

/* the screen's fade (ClFader 0x3ECD0): black over it with alpha (1 - value) */
static void draw_fade(const FeFader *f)
{
    float v = f->value < 0 ? 0 : f->value > 1 ? 1 : f->value;
    int a = (int)((1.0f - v) * 255.0f);
    if (f->state == 2 || a <= 0) return;
    screen2d_rect(0, 0, screen2d_width(), 480, f->r, f->g, f->b, a);
}

void fe_gl_render(int w, int h, float dt)
{
    if (!cur_state) return;
    scr_w = w; scr_h = h; scr_dt = dt;
    screen2d_begin(w, h);
    hud_gl_centre_all(1);
    switch (cur_screen) {
    case FE_MAIN_MENU: {
        const FeMainMenu *m = (const FeMainMenu *)cur_state;
        if (!mm_ready) mm_setup();
        mm_update(m, dt);
        /* 1.15 x from line 4 for the list with the heroes' heads; 1.09 x from line 40 for the title (69 to 402), with room between
           it, what stands under it and the help (on request) */
        if (m->state == MM_VERSUS || m->state == MM_COOP) view_begin(480, 0, 0.0f, 0);
        else if (m->state == MM_MENU) view_begin(417, 4, 0.0f, 0); else view_begin(440, 40, 0.0f, 0);
        mm_draw(m);
        pfx_draw();
        view_end();
        draw_fade(&m->fade);
        break;
    }
    case FE_STILLS: {
        const FeStills *s = (const FeStills *)cur_state;
        stl_draw(s);
        draw_fade(&s->fade);
        break;
    }
    case FE_STARTUP: {
        const FeStartup *s = (const FeStartup *)cur_state;
        su_draw(s);
        if (s->step != SU_LANGUAGE) draw_fade(&s->fade);   /* (0x7F000: no fade over the language) */
        break;
    }
    case FE_CREDITS: {
        const FeCredits *c = (const FeCredits *)cur_state;
        cr_draw();
        draw_fade(&c->fade);
        break;
    }
    case FE_END_MISSION: {
        const FeResults *r = (const FeResults *)cur_state;
        view_begin(448, 0, 0.5f, 1);    /* (these pages' pictures are 448 lines high) */
        res_draw(r);
        pfx_draw();
        view_end();
        draw_fade(&r->fade);
        break;
    }
    case FE_OPTIONS: {
        const FeOptions *o = (const FeOptions *)cur_state;
        view_begin(448, 0, 0.6f, 0);
        opt_draw(o);
        pfx_draw();
        cheats_draw(o);
        films_draw(o);
        controls_draw(o);
        view_end();
        draw_fade(&o->fade);
        break;
    }
    case FE_VIEWER: {
        const FeViewer *v = (const FeViewer *)cur_state;
        viewer_draw(v);
        draw_fade(&v->fade);
        break;
    }
    case FE_LOAD: case FE_SAVE: {
        const FeSaveLoad *s = (const FeSaveLoad *)cur_state;
        view_page(1);           /* (wide as the map: on request) */
        sl_draw(s, cur_screen == FE_SAVE);
        pfx_draw();
        view_end();
        draw_fade(&s->fade);
        break;
    }
    case FE_BUY: {
        const FeBuy *b = (const FeBuy *)cur_state;
        view_begin(448, 0, 0.5f, 1);
        buy_draw(b);
        pfx_draw();
        view_end();
        draw_fade(&b->fade);
        break;
    }
    case FE_LEVEL_SELECT: {
        const FeLevelSelect *s = (const FeLevelSelect *)cur_state;
        view_page(1);           /* (the hero choice and the codes' page wide too, as the map: on request) */
        ls_draw(s);
        if (s->step != LS_MENU && s->step != LS_MAP) pfx_draw();
        view_end();
        draw_fade(&s->fade);
        break;
    }
    default:
        break;
    }
    help_draw();
    hud_gl_centre_all(0);
    screen2d_end();
}
