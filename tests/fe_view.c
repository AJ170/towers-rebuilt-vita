/* The front end on the PC: the game's screens (src/game/frontend) run with their pictures
 * (src/platform/fe_gl.c), from the Xbox disc's UI bundles.
 *
 *   fe_view <xbox disc folder> [--strings STARTUP.BFF] [--shot out.bmp] [--frames n]
 *           [--press frame:button ...] [--from screen]
 *   Keys: arrows = the d-pad, Enter / Space = A, Backspace = B, Tab = Start, Esc = quit.
 *   --press 60:start 90:down 120:a  presses a button at a frame (start, a, b, up, down, left, right)
 *   --from 8                        the screen the main menu is entered from (8 = start-up:
 *                                   "press start"; default 0: the menu itself)
 *   --strings                       another STARTUP.BFF's strings (e.g. the PS2's)
 *   --screen 1                      start on another screen (1 = the level select, the map)
 *   --unlocked 2                    a first-time unlock flag set (the map plays its unlock effects)
 *   --from 4 with --screen 5        the options opened from the main menu (1: the map): the row glow
 *   --place 22 --orthanc            the map at a place (with the Orthanc towers' cheat on, Aragorn
 *                                   having done Orthanc's mission): the lines under a place;
 *                                   --place 27: the secret codes' page
 *   --ps                            the PS2 pad's buttons, as on the Vita (disc/ps2 beside the Xbox's folder)
 *   --cheats                        the options' cheats in place of the vibration (--from 6: as from a level, all of them)
 *   --screen 17 --who 4             the character viewer, with the 5th of its list; --all <folder>: a picture of each
 *   --lang 2 [--title]              the data folder's languages, the third of them chosen; --title: the title asks
 *   --languages 3                   languages on the disc (with --screen 8: the start-up asks which)
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "screen2d_gl.h"
#include "hud_gl.h"
#include "fe_gl.h"
#include "viewer_gl.h"
#include "guest_gl.h"
#include "lang.h"
#include "frontend/frontend.h"
#include "frontend/cheats.h"
#include "world/progression.h"
#include "world/gamedata.h"
#include "game_tables.h"
#include "world/heroes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fe_who;
static int extra = -1;
static int say = -1;
static const char *all;      /* --all <folder> */
static void new_language(int i) { lang_choose(i); fe_gl_language(); }
static int viewer_get(int who) { if (who < 0) viewer_gl_free(); return who < 0 ? 0 : viewer_gl_load(who); }

static void save_bmp(const char *path, int w, int h)
{
    uint8_t *px = malloc((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    FILE *f = fopen(path, "wb");
    if (!f) { free(px); return; }
    uint32_t row = (uint32_t)w * 3 + (4 - (w * 3) % 4) % 4, size = 54 + row * h;
    uint8_t hd[54] = { 'B', 'M' };
    memcpy(hd + 2, &size, 4);
    hd[10] = 54; hd[14] = 40;
    memcpy(hd + 18, &w, 4); memcpy(hd + 22, &h, 4);
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    uint8_t *line = calloc(1, row);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const uint8_t *p = px + 4 * ((size_t)y * w + x);
            line[3 * x] = p[2]; line[3 * x + 1] = p[1]; line[3 * x + 2] = p[0];
        }
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
    free(px);
}

static uint8_t *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)sz);
    if (d && fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); d = NULL; }
    fclose(f);
    *n = (size_t)sz;
    return d;
}

static int button(const char *s)
{
    if (!strcmp(s, "x")) return FE_BTN_X;
    if (!strcmp(s, "start")) return FE_BTN_START;
    if (!strcmp(s, "a")) return FE_BTN_A;
    if (!strcmp(s, "b")) return FE_BTN_B;
    if (!strcmp(s, "up")) return FE_BTN_UP;
    if (!strcmp(s, "down")) return FE_BTN_DOWN;
    if (!strcmp(s, "left")) return FE_BTN_LEFT;
    if (!strcmp(s, "right")) return FE_BTN_RIGHT;
    return -1;
}

/* the controls' page: the game's own map with the options' buttons, as main.c */
static int view_pad_of(int g)
{
    for (int i = 0; i < FE_CONTROLS; i++) if (fe_controls[i].game == g && fe_settings.buttons[i]) return fe_settings.buttons[i] - 1;
    return gt_pad_button(gcfg_controller_config(), g);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: fe_view <xbox disc folder> [--shot f.bmp] [--frames n] [--press f:btn ...]\n"); return 2; }
    const char *shot = NULL, *strings_from = NULL;
    int lang = 0, title = 0, place = -1, results_demo = 0, ps = 0, frames = -1, from = 0, screen = FE_MAIN_MENU, npress = 0, press_at[64], press_btn[64];
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--from") && i + 1 < argc) from = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--screen") && i + 1 < argc) screen = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ps")) ps = 1;
        else if (!strcmp(argv[i], "--results-demo")) results_demo = 1;   /* with --screen 9 */
        else if (!strcmp(argv[i], "--level-up")) results_demo = 2;       /* the demo, levelling up */
        else if (!strcmp(argv[i], "--cheats")) cheats_menu = 1;
        else if (!strcmp(argv[i], "--all") && i + 1 < argc) all = argv[++i];
        else if (!strcmp(argv[i], "--who") && i + 1 < argc) fe_who = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--unlocked") && i + 1 < argc)   /* a first-time unlock flag (the map's effects) */
            gcfg_set_first_time_unlocked(atoi(argv[++i]), 1);
        else if (!strcmp(argv[i], "--place") && i + 1 < argc) place = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--heroes")) {      /* the fourth hero and the extra heroes on offer */
            gcfg_max_curr_game_data(); heroes_forced = 1; ls_orthanc_cheat = 1; }
        else if (!strcmp(argv[i], "--extra") && i + 1 < argc) extra = atoi(argv[++i]);   /* hero 4 as that extra hero */
        else if (!strcmp(argv[i], "--say") && i + 1 < argc) say = atoi(argv[++i]);   /* that string and the eight after it, to the log */
        else if (!strcmp(argv[i], "--orthanc")) { ls_orthanc_cheat = 1; gcfg_set_mission_complete(0xc, 1, 1); }
        else if (!strcmp(argv[i], "--lang") && i + 1 < argc) lang = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--title")) title = 1;
        else if (!strcmp(argv[i], "--languages") && i + 1 < argc) fe_language_count = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--strings") && i + 1 < argc) strings_from = argv[++i];
        else if (!strcmp(argv[i], "--press")) {
            while (i + 1 < argc && argv[i + 1][0] != '-' && npress < 64) {
                char b[32];
                int at;
                if (sscanf(argv[++i], "%d:%31s", &at, b) == 2 && button(b) >= 0) {
                    press_at[npress] = at; press_btn[npress++] = button(b);
                }
            }
        }
    }
    char path[1024];
    size_t n;
    if (plat_video_init("LOTR - front end", 960, 544) != 0) return 1;
    /* the data root: the disc folder above xbox/ (the shop loads xbox/UI/upgbig<hero>.BFF) */
    snprintf(path, sizeof path, "%s/..", argv[1]);
    plat_set_data_root(path);
    if (ps) {
        PlatFile *f = plat_file_open("ps2/files/UI/UPGRADEA.BFF");
        printf("the PS2 pad's buttons: %d of 4\n", f ? hud_gl_ps2_round_buttons(f) : 0);
        if (f) plat_file_close(f);
    }
    if (lang || title) {
        int k = lang_find();
        printf("languages: %d\n", k);
        lang_choose(lang);
        if (title) { fe_title_languages = k; fe_title_language = lang; fe_hooks.language = new_language; }
    }
    /* fonts and strings (startup), the front end's textures (mainmenu) */
    snprintf(path, sizeof path, "%s/UI/startup.BFF", argv[1]);
    uint8_t *su = load(path, &n);
    if (!su) { fprintf(stderr, "no %s\n", path); return 1; }
    int got = hud_gl_load(su, n) + hud_gl_load_ui(su, n);
    uint8_t *st = su;
    size_t stn = n;
    if (strings_from) { st = load(strings_from, &stn); if (!st) { st = su; stn = n; } }
    printf("startup: %d fonts and textures, strings %s\n", got, hud_strings_find(st, stn) == 0 ? "found" : "missing");
    snprintf(path, sizeof path, "%s/UI/mainmenu.BFF", argv[1]);
    uint8_t *mm = load(path, &n);
    if (!mm || fe_gl_load(mm, n) != 0) { fprintf(stderr, "no textures in %s\n", path); return 1; }
    free(mm);
    printf("mainmenu: front-end textures loaded, GL error 0x%x\n", (unsigned)glGetError());

    fe_hooks.draw = fe_gl_hook;
    fe_hooks.pad_of = view_pad_of;
    fe_hooks.credits_scroll = fe_gl_credits_scroll;
    fe_hooks.help = fe_gl_help;
    fe_hooks.anim = fe_gl_anim;
    fe_hooks.particle = fe_gl_particle;
    fe_hooks.particle_on = fe_gl_particle_on;
    fe_hooks.viewer_count = viewer_gl_count;
    fe_hooks.viewer_load = viewer_get;
    fe_hooks.viewer_length = viewer_gl_length;
    fe_game.viewer.who = fe_who;
    if (extra >= 0) { gcfg_max_curr_game_data(); heroes_forced = 1; gcfg_set_hero(4); heroes_switch(extra); gcfg_set_hero(4); }
    fe_start(screen);
    for (int i = 0; say >= 0 && i < 9; i++) {
        const uint16_t *w = hud_string((uint32_t)(say + i));
        char t[200];
        int k = 0;
        for (; w && w[k] && k < 199; k++) t[k] = w[k] < 127 ? (char)w[k] : '?';
        t[k] = 0;
        plat_log(PLAT_LOG_INFO, "string %d: %s", say + i, w ? t : "(none)");
    }
    if (screen == FE_VIEWER) { fe_game.viewer.who = fe_who; fe_viewer_enter(&fe_game.viewer, 0); }
    if (from && screen == FE_MAIN_MENU) fe_mainmenu_enter(&fe_game.main_menu, from);
    if (place >= 0 && screen == FE_LEVEL_SELECT) fe_game.level_select.item = place;
    if (place == 27 && screen == FE_LEVEL_SELECT) fe_game.level_select.step = LS_CODES;   /* the codes' place: its page */
    if (from && screen == FE_OPTIONS) fe_options_enter(&fe_game.options, from);   /* (4: the main menu, 1: the map) */
    if (results_demo && screen == FE_END_MISSION) {   /* a made-up level's outcome to count */
        FeResults *r = &fe_game.results;
        static const int32_t kills[4] = { 3, 5, 8, 12 };
        for (int k = 0; k < 4; k++) r->count[k] = kills[k];
        r->most = 12; r->killed = 28; r->mission_xp = 1500; r->mission_max = 2000;
        if (results_demo == 2) gcfg_stats(gcfg_hero())->leveled_up = 1;   /* --level-up: the sign */
    }

    PlatInput in;
    memset(&in, 0, sizeof in);
    uint32_t was = 0;
    uint64_t tlast = plat_ticks_us();
    int last_screen = -1;
    for (int frame = 0; frames < 0 || frame < frames; frame++) {
        plat_poll_input(&in);
        if (in.quit) break;
        FeInput fi;
        memset(&fi, 0, sizeof fi);
        uint32_t held = 0;
        if (in.up) held |= FE_BIT(FE_BTN_UP);
        if (in.down) held |= FE_BIT(FE_BTN_DOWN);
        if (in.left) held |= FE_BIT(FE_BTN_LEFT);
        if (in.right) held |= FE_BIT(FE_BTN_RIGHT);
        if (in.confirm) held |= FE_BIT(FE_BTN_A);
        if (in.next) held |= FE_BIT(FE_BTN_START);
        for (int k = 0; k < npress; k++)
            if (press_at[k] == frame) held |= FE_BIT(press_btn[k]);
        fi.held = held;
        fe_gl_help_held(getenv("FE_HELP") != NULL);      /* (the help as if its button were held) */
        fi.pressed = held & ~was;
        fi.repeat = fi.pressed;
        fi.released = was & ~held;
        was = held;
        fi.accept = (fi.pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_START))) != 0;
        fi.back = (fi.pressed & FE_BIT(FE_BTN_B)) != 0;
        fi.any = fi.pressed != 0;
        fi.connected = 1;
        if (fi.pressed & FE_BIT(FE_BTN_UP)) fi.stick_y = 1;
        if (fi.pressed & FE_BIT(FE_BTN_DOWN)) fi.stick_y = -1;
        uint64_t now = plat_ticks_us();
        fi.dt = frames > 0 ? 1.0f / 60 : (float)(now - tlast) / 1e6f;
        tlast = now;
        if (fi.dt > 0.1f) fi.dt = 0.1f;
        int scr = fe_tick(&fi);
        if (scr != last_screen) { printf("frame %d: screen %d\n", frame, scr); last_screen = scr; }
        int w, h;
        plat_video_drawable_size(&w, &h);
        gfx_gl_begin_frame(w, h, 0, 0, 0);
        fe_gl_render(w, h, fi.dt);
        if (shot && frames > 0 && frame == frames - 1) {
            save_bmp(shot, w, h);
            printf("main menu state %d, item %d; map step %d, place %d, menu %d; GL error 0x%x; saved %s\n",
                   fe_game.main_menu.state, fe_game.main_menu.item, fe_game.level_select.step,
                   fe_game.level_select.item, fe_game.level_select.in_menu, (unsigned)glGetError(), shot);
        }
        if (all && scr == FE_VIEWER) {      /* everybody once: a picture each, a third into his first movement */
            FeViewer *v = &fe_game.viewer;
            if (v->moves > 0 && v->t > viewer_gl_length(v->move) * 0.33f) {
                char nm[300];
                snprintf(nm, sizeof nm, "%s/%03d.bmp", all, (int)v->who);
                save_bmp(nm, w, h);
            }
            if ((v->moves > 0 && v->t > viewer_gl_length(v->move) * 0.33f) || (!v->moves && !v->wait)) {
                if (v->who + 1 >= viewer_gl_count()) break;
                v->who++;
                fe_viewer_enter(v, 0);
                v->fade.state = 2; v->fade.value = 1;
            }
        }
        plat_video_present();
    }
    fe_gl_free();
    hud_gl_free();
    plat_video_shutdown();
    return 0;
}
