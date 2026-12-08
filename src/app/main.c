/* The Two Towers - the game program (PC: lotr.exe, Vita: LOTR.vpk, title id LOTR00002).
 *
 * The game as it runs on the Xbox, from the ported game code (src/game) and the platform's
 * drawing (src/platform), chained the way ClGame does (tests/playthrough.c is the model):
 *   the start-up screens and the main menu (src/game/frontend, drawn by fe_gl.c / fe3d_gl.c),
 *   New Game, the map, the character select, a level through the real level loop
 *   (src/game/level.c: level_start / level_frame / level_end, reached through fe_other as ClGame's
 *   Play screen), the results, the shop, the map and the next level; saving and loading through
 *   the game's own save screens (src/game/world/gamedata.c -> plat_save_*).
 *
 * The pad: the platform's PlatPad is the Xbox controller in the game's own numbering (ClPad);
 * the front end reads it directly, the level gets it through the game's controller
 * configuration (ClGameConfig: game button -> pad button, read from the user's Default.xbe,
 * game_tables.c gt_pad_button), as the Xbox's 0xD3ED0 / 0xD3F00 do.
 *
 * Every frame of a level draws the level, its props, rain / snow, the game's characters where
 * the game has them, their shadows, the game's particles, the light glows and the 2D layer
 * (level_view.c); its sound and music go through sound_mix.c (plat_sound_level at the level's
 * start, the game's own sound code plays them).
 *
 * Between the front end and a level the graphics memory is handed over: the front end's
 * textures are freed, 15 frames pass (the loading screen), then the level is loaded; the other
 * way the level is freed and 15 black frames pass before the front end's textures come back
 * (vitaGL in Vita3K went down when textures were uploaded right after others were freed).
 *
 * Options: PC "lotr [data folder] [options]" (the folder holding xbox/default.xbe; default: the
 * first of disc, ../disc, ../../disc, ../../../disc that has it), options also from
 * <data folder>/game.txt; Vita: ux0:data/lotr/game.txt. Options (all optional):
 *   auto              play by itself (autoplay.c): every level in turn, ended after
 *                     level-seconds (as the play-through's SKIP), invulnerable
 *   auto-start        the menus by themselves up to the first level, then the player plays
 *   auto-until N      everything by itself (as auto) up to level N, then the player plays
 *   level-seconds N   auto: seconds in a level before it is ended (default 60)
 *   levels N          auto: stop after N levels
 *   subtitles         the subtitles on from the start (as in the options)
 *   no-blur           the cut-scenes without their motion blur (tests)
 *   novideo           no films (the level intros, the outros)
 *   no-hd             the disc's own textures although the data folder has sharper ones (tests)
 *   no-haze           without the heat haze over fires (tests)
 *   mute              mix the sound but play silence
 *   keep-sound        the last 20 s of sound written to sound.wav in the data folder whenever the game is paused (tests)
 *   log-hero          a line every second with the hero's place, health and animation
 *   heroes            the fourth hero and the extra heroes on the character select from the start (tests)
 *   extra N           with level: as the extra hero N (0 Boromir ... 6 Sauron; tests)
 *   loading-screen    the loading picture while a level loads, and 1 s before it (Vita3K); without: black
 *   frames N          quit after N frames (PC tests)
 *   level N           tests: straight into mission file N (0-13) with Aragorn after the start-up's
                       first frame, the missions before it counted as done
 *   saves FOLDER      PC: where the saved games go (default: <data folder>/../lotr-saves)
 *   ps2 FOLDER        PC: the PS2 disc's files (SLUS_205.78, UI/STARTUP.BFF, UI/LOADL*.BFF; default
 *                     <data folder>/ps2/files; the Vita has them in the data folder itself)
 *   shots FOLDER      PC: a picture (BMP) of the main menu and of each level 3 s, 12 s and 35 s in
 *                     (and at the first frame with 3 projectiles, a weapon trail, an arrow in a body, a mark on
 *                     the ground, a burning character, a character in a shiny floor)
 * The log: PC stdout; Vita ux0:data/lotr/game-log.txt (and sceClibPrintf). It ends with a frame
 * rate line per level ("FPS ...") and "ALL DONE".
 */
#include "../game/world/blast.h"
#include "../game/player/second.h"
#include "../game/player/versus.h"
#include "../game/player/coop.h"
#include "hero_voice.h"
#include "platform.h"
#include "gfx_gl.h"
#include "sound_mix.h"
#include "jobs.h"
#include "gl_api.h"
#include "fe_gl.h"
#include "viewer_gl.h"
#include "guest_gl.h"
#include "world/heroes.h"
#include "lang.h"
#include "hd_textures.h"
#include "pacer.h"
#include "survival.h"
#include "hud_gl.h"
#include "screen2d_gl.h"
#include "world_gl.h"
#include "game_tables.h"
#include "level_view.h"
#include "chars_gl.h"
#include "pfxdraw_gl.h"
#include "blur_gl.h"
#include "autoplay.h"
#include "trophies.h"

#include "level.h"
#include "camera/camera.h"
#include "bundle.h"
#include "vm.h"
#include "player/player.h"
#include "frontend/frontend.h"
#include "frontend/cheats.h"
#include "fx/pfx.h"
#include "hud/hud.h"
#include "world/gameobj.h"
#include "world/sound.h"
#include "world/music.h"
#include "bard/bard.h"
#include "world/object.h"
#include "world/gamedata.h"
#include "world/level_heap.h"
#include "anim/controller.h"
#include "anim/figure.h"
#include "anim/animstate.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include "plat_vita.h"
#endif

#if defined(_WIN32) && !defined(__vita__)
#include <windows.h>
/* PC: a watcher that names where the program stands when no frame has finished for 20 s
   (offsets for addr2line -f -e lotr.exe) */
static volatile uint32_t frames_done;
static HANDLE main_thread;
static DWORD WINAPI watcher(LPVOID arg)
{
    (void)arg;
    uint32_t last = frames_done;
    int still = 0;
    for (;;) {
        Sleep(1000);
        if (frames_done != last) { last = frames_done; still = 0; continue; }
        if (++still != 20) continue;
        uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
        SuspendThread(main_thread);
        CONTEXT c;
        memset(&c, 0, sizeof c);
        c.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(main_thread, &c)) {
            fprintf(stdout, "HANG: no frame for 20 s; at +0x%llx (addr2line 0x%llx)\n", (unsigned long long)(c.Rip - base),
                    (unsigned long long)(c.Rip - base + 0x140000000ull));
            uintptr_t *sp = (uintptr_t *)c.Rsp;
            for (int i = 0, n = 0; i < 8192 && n < 24; i++) {
                uintptr_t v = sp[i];
                if (v > base && v < base + 0x1000000) { fprintf(stdout, "  stack 0x%llx\n", (unsigned long long)(v - base + 0x140000000ull)); n++; }
            }
        }
        ResumeThread(main_thread);
        fflush(stdout);
    }
    return 0;
}
#endif

#ifndef BUILD_STAMP
#define BUILD_STAMP __DATE__ " " __TIME__
#endif

/* ---- options ---------------------------------------------------------------------------- */

static struct {
    int autoplay;           /* 1: automatic (until level `until`, 0 = all) */
    int until;
    float level_seconds;
    int max_levels, novideo, mute, log_hero, max_frames, start_level;
    char saves[512], ps2[512], shots[512];
    int hero;                       /* with start_level: 1 - 4 */
    int keep_sound;
} opt = { 0, 0, 60.0f, 0, 0, 0, 0, 0, -1, "", "", "", 0, 0 };
static int select_wanted;              /* game.txt "select": straight to the map with everything open and the extra heroes on offer (tests;
                                          nothing of it is for saving, and no trophies) */
/* (tests, game.txt "twin") the second hero's pad: he walks a circle and swings now and then; his place in the log every 2 s */
static void twin_log(void);
static void twin_test_think(SecondPad *pad, float dt)
{
    static float t;
    if (second_asking <= 1) t += dt;
    const float ph = t * 0.8f + (float)(second_asking - 1) * 2.1f;      /* (each his own circle) */
    pad->axis[0] = sinf(ph);
    pad->axis[1] = cosf(ph);
    if (fmodf(t + (float)second_asking * 0.4f, 1.5f) < 0.1f) pad->held |= 1u << PBTN_SPEED;
    if (second_asking <= 1) twin_log();
}
static void twin_log(void)
{
    static int n;
    if (++n % 30 == 0 && second_hero)
    {
        char more[320];
        second_debug(more, sizeof more);
        plat_log(PLAT_LOG_INFO, "TWIN at %.1f %.1f %.1f, health %d, anim state %d anim %d, scripted %d, flags %02x %02x %08x; %s; inputs %llx wait %d time %.2f limit %.2f lock %.2f", (double)second_hero->pos.x,
                 (double)second_hero->pos.y, (double)second_hero->pos.z, (int)second_hero->health,
                 second_hero->anim_state ? (int)second_hero->anim_state->state : -1,
                 (second_hero->anim_ctl && second_hero->anim_ctl->fig) ? (int)second_hero->anim_ctl->fig->st[0].anim : -1,
                 (int)second_hero->script_controlled, second_hero->flags100, second_hero->flags101, (unsigned)second_hero->flags49c, more,
                 (unsigned long long)second_hero->anim_state->inputs, (int)second_hero->anim_state->wait, (double)second_hero->anim_state->time,
                 (double)second_hero->anim_state->limit, (double)second_hero->anim_state->lock_time);
        if (world.player) plat_log(PLAT_LOG_INFO, "FIRST at %.1f %.1f %.1f, health %d, anim state %d, flags %02x %02x %08x", (double)world.player->pos.x, (double)world.player->pos.y,
                                   (double)world.player->pos.z, (int)world.player->health, world.player->anim_state ? (int)world.player->anim_state->state : -1,
                                   world.player->flags100, world.player->flags101, (unsigned)world.player->flags49c);
    }
}
static int pad_map[32];
static int versus_match, versus_trophies_were;
static int coop_game;                  /* the game in progress was begun or loaded from the Co-op screen */
/* player 2's pad for a frame: a second controller when there is one (its buttons through the configuration, as the first
   player's), else the bot. LOTR_P2_HOLD=<hex> (tests): a controller with these pad buttons held */
static void second_pad_think(SecondPad *out, float dt)
{
    PlatPad p2;
    if (second_asking > 1) {            /* (the third and the fourth: the third and the fourth controller, else the bot) */
        static int had3[SECOND_MAX + 1] = { -1, -1, -1, -1 };
        const int want3 = versus_match ? (second_asking == 2 ? fe_versus.p3 : fe_versus.p4) : coop_game ? (second_asking == 2 ? fe_coop.p3 : fe_coop.p4) : 0;   /* (as player 2's row) */
        int have3 = want3 == 1 ? 0 : plat_poll_pad_nth(second_asking + 1, &p2);
        const char *e3 = getenv("LOTR_P3_HOLD");
        if (e3) { memset(&p2, 0, sizeof p2); p2.held = (uint32_t)strtoul(e3, NULL, 16); have3 = 1; }
        if (have3 != had3[second_asking]) plat_log(PLAT_LOG_INFO, "player %d: %s", second_asking + 1, have3 ? "a controller" : "the bot");
        had3[second_asking] = have3;
        if (!have3 && want3 == 2) return;               /* (a controller asked for and none there: he stands) */
        if (!have3) { if (versus_on) versus_bot(out, dt); else if (coop_on) coop_bot(out, dt); return; }
        uint32_t game3 = p2.held & (1u << PAD_DOWN) ? p2.held | 1u << PAD_BLACK : p2.held;
        for (int g = 0; g < 32; g++) if (pad_map[g] >= 0 && pad_map[g] < 32 && (game3 >> pad_map[g] & 1)) out->held |= 1u << g;
        memcpy(out->axis, p2.axis, sizeof out->axis);
        return;
    }
    const int want = versus_match ? fe_versus.p2 : coop_game ? fe_coop.p2 : 0;      /* (0 a controller when there is one, 1 the bot, 2 a controller) */
    int have = want == 1 ? 0 : plat_poll_pad2(&p2);
    if (!have && want == 2 && !plat_pad2_port) {   /* (asked for, none found as the second: the first port's) */
        plat_pad2_port = 1;
        have = plat_poll_pad2(&p2);
        plat_pad2_port = 0;
    }
    const char *e = getenv("LOTR_P2_HOLD");
    if (e) { memset(&p2, 0, sizeof p2); p2.held = (uint32_t)strtoul(e, NULL, 16); have = 1; }
    static int had = -1;
    if (have != had) plat_log(PLAT_LOG_INFO, "player 2: %s", have ? "a second controller" : "the bot");
    had = have;
    if (!have) { if (versus_on) versus_bot(out, dt); else if (coop_on) coop_bot(out, dt); return; }
    uint32_t game = p2.held & (1u << PAD_DOWN) ? p2.held | 1u << PAD_BLACK : p2.held;
    for (int g = 0; g < 32; g++) if (pad_map[g] >= 0 && pad_map[g] < 32 && (game >> pad_map[g] & 1)) out->held |= 1u << g;
    memcpy(out->axis, p2.axis, sizeof out->axis);
}
static void versus_test_think(SecondPad *pad, float dt) { second_pad_think(pad, dt); twin_log(); }
/* Start on the main menu's Versus set-up: the match has game data of its own (everything bought, nothing of it kept); the game
   in progress is put aside until the match is left (versus_leave) */
static void fe_versus_start(void)
{
    gcfg_keep();
    gcfg_max_curr_game_data();
    gcfg_clear_respawn();
    const int w0 = fe_versus.who[0], w1 = fe_versus.who[1];
    fe_versus.hero = FE_VS_BASE(w0);
    guest_forced[0] = w0 >= 4 ? guest_name(w0) : "";
    guest_forced[1] = w1 && FE_VS_P2_FREE(w0) ? guest_name(w1 - 1) : w0 >= 4 ? guest_forced[0] : NULL;
    versus_health_each = 0;
    guest_forced[2] = fe_versus.who[2] && FE_VS_P2_FREE(w0) ? guest_name(fe_versus.who[2] - 1) : NULL;      /* (NULL: the third as the first, the fourth as the second) */
    guest_forced[3] = fe_versus.who[3] && FE_VS_P2_FREE(w0) ? guest_name(fe_versus.who[3] - 1) : NULL;
    if (FE_VS_TROLL(fe_versus.mode)) {                  /* a Troll Battle: all the cave troll, with more to take */
        fe_versus.hero = 1;
        guest_forced[0] = guest_forced[1] = guest_forced[2] = guest_forced[3] = "Cave troll";
        versus_health_each = 4000;
    }
    gcfg_set_hero(fe_versus.hero);
    gcfg_set_mission_file(fe_versus.arena);
    coop_on = coop_game = 0;
    versus_on = 1;
    second_wanted = FE_VS_HEROES(fe_versus.mode) - 1;
    versus_kind = fe_versus.mode == 2 ? VERSUS_TEAMS : second_wanted > 1 ? VERSUS_ALL : VERSUS_DUEL;
    versus_rules = FE_VS_TROLL(fe_versus.mode) ? VERSUS_TROLLS : fe_versus.mode == 6 ? VERSUS_SHIELD : VERSUS_PLAIN;
    versus_orcs = 0;
    for (int p = 0; p <= second_wanted; p++) if (!strcmp(trophies_figure(p), "Orc with shield")) versus_orcs |= 1u << p;
    versus_rounds = fe_versus.rounds;
    second_think = second_pad_think;
    if (!versus_match) versus_trophies_were = trophies_off;
    trophies_versus_off = versus_trophies_were;
    trophies_off = 1;
    versus_match = 1;
    plat_log(PLAT_LOG_INFO, "VERSUS: player 1 %s, player 2 %s", guest_forced[0], guest_forced[1] ? guest_forced[1] : "the same");
    plat_log(PLAT_LOG_INFO, "VERSUS: hero %d, arena %d (%s), %d rounds to win, player 2: %s", fe_versus.hero, fe_versus.arena, fe_level_names[fe_versus.arena], fe_versus.rounds,
             fe_versus.p2 == 1 ? "the bot" : fe_versus.p2 == 2 ? "a controller" : "a controller if there is one");
}
/* a game is begun or loaded: from the Co-op screen (1: the second hero beside the first from now on, as its rows say) or from
   the main menu (0) */
static void fe_coop_set(int on)
{
    coop_game = on;
    coop_on = on;
    second_wanted = on ? (fe_coop.players >= 2 && fe_coop.players <= 1 + SECOND_MAX ? fe_coop.players - 1 : 1) : 0;
    second_think = on ? second_pad_think : NULL;
    coop_zoom = fe_coop.zoom;
    coop_icons = fe_coop.icons;
    guest_forced[1] = on && fe_coop.who2 ? guest_name(fe_coop.who2 - 1) : NULL;
    guest_forced[2] = on && fe_coop.who3 ? guest_name(fe_coop.who3 - 1) : NULL;
    guest_forced[3] = on && fe_coop.who4 ? guest_name(fe_coop.who4 - 1) : NULL;
    plat_log(PLAT_LOG_INFO, "CO-OP: %s, %d players", on ? "on" : "off", on ? 1 + second_wanted : 1);
}
static void versus_leave(void)
{
    if (!versus_match) return;
    versus_match = 0;
    second_wanted = versus_on = 0;
    second_think = NULL;
    trophies_off = versus_trophies_were;
    memset(guest_forced, 0, sizeof guest_forced);
    versus_health_each = 0;
    versus_kind = VERSUS_DUEL;
    versus_rules = VERSUS_PLAIN;
    versus_orcs = 0;
    gcfg_put_back();
    fe_coop_set(0);
    plat_log(PLAT_LOG_INFO, "VERSUS: left, the game in progress is back");
}
static int shop_wanted;                /* game.txt "shop" (with "extra N"): straight to the shop between levels (tests, as "select") */
static int extra_wanted = -1;          /* game.txt "extra N" with "level": straight into it as that extra hero (0 - 6; tests) */
static int stick_forced;              /* game.txt "stick-attack" */
static int loading_screen_wanted;     /* game.txt "loading-screen": the loading picture and the 1 s wait (Vita3K) */

#ifdef LOTR_RELEASE
/* the release build (CMake LOTR_RELEASE) takes the players' words only: the tests' words and switches are left out */
static int release_word(const char *t)
{
    static const char *const ok[] = { "novideo", "mute", "heroes", "subtitles", "back-touch", "stick-attack", "no-hd" };
    for (unsigned k = 0; k < sizeof ok / sizeof ok[0]; k++) if (!strcmp(t, ok[k])) return 1;
    return !strncmp(t, "p2pad=", 6) || !strncmp(t, "LOTR_MSAA=", 10);
}
#endif

static void option(char **tok, int n)
{
    for (int i = 0; i < n; i++) {
        const char *t = tok[i];
#ifdef LOTR_RELEASE
        if (!release_word(t)) continue;
#endif
        if (!strcmp(t, "auto")) opt.autoplay = 1;
        else if (!strcmp(t, "auto-start")) { opt.autoplay = 1; opt.until = 1; }
        else if (!strcmp(t, "auto-until") && i + 1 < n) { opt.autoplay = 1; opt.until = atoi(tok[++i]); }
        else if (!strcmp(t, "level-seconds") && i + 1 < n) opt.level_seconds = (float)atof(tok[++i]);
        else if (!strcmp(t, "levels") && i + 1 < n) opt.max_levels = atoi(tok[++i]);
        else if (!strcmp(t, "novideo")) opt.novideo = 1;
        else if (!strcmp(t, "no-haze")) level_view_haze = 0;
        else if (!strcmp(t, "mute")) opt.mute = 1;
        else if (!strcmp(t, "log-hero")) opt.log_hero = 1;
        else if (!strcmp(t, "heroes")) heroes_forced = 1;
        else if (!strcmp(t, "select")) select_wanted = 1;
        else if (!strcmp(t, "shop")) select_wanted = shop_wanted = 1;
        else if (!strcmp(t, "versus-teams")) { second_wanted = 3; versus_on = 1; versus_kind = VERSUS_TEAMS; second_think = versus_test_think; }   /* (tests) two against two */
        else if (!strcmp(t, "versus-all") && i + 1 < n) { second_wanted = atoi(tok[++i]) - 1; versus_on = 1; versus_kind = VERSUS_ALL; second_think = versus_test_think; }   /* (tests) 3 or 4, each for himself */
        else if (!strcmp(t, "versus-shield")) { second_wanted = versus_on = 1; versus_rules = VERSUS_SHIELD; second_think = versus_test_think; }   /* (tests) Find the Shield */
        else if (!strcmp(t, "versus")) { second_wanted = versus_on = 1; second_think = versus_test_think; }   /* (tests) the bot against the first hero */
        else if (!strcmp(t, "coop-of") && i + 1 < n) { second_wanted = atoi(tok[++i]) - 1; coop_on = 1; second_think = versus_test_think; }   /* (tests) co-op of 3 or 4 */
        else if (!strcmp(t, "coop")) { second_wanted = coop_on = 1; second_think = versus_test_think; }   /* (tests) co-op: the second hero beside the first, the bot or a controller */
        else if (!strcmp(t, "twins") && i + 1 < n) { second_wanted = atoi(tok[++i]); second_think = twin_test_think; }   /* (tests) so many heroes beside the first */
        else if (!strcmp(t, "twin")) { second_wanted = 1; second_think = twin_test_think; }   /* (tests) a second hero beside the first */
        else if (!strcmp(t, "extra") && i + 1 < n) extra_wanted = atoi(tok[++i]);
        else if (!strcmp(t, "loading-screen")) loading_screen_wanted = 1;
        else if (!strcmp(t, "keep-sound")) opt.keep_sound = 1;
        else if (!strcmp(t, "trace")) level_view_trace = 1;
        else if (!strcmp(t, "subtitles")) fe_settings.subtitles = 1;
        else if (!strcmp(t, "no-blur")) blur_gl_off = 1;
        else if (!strcmp(t, "no-hd")) hd_textures_off = 1;
        else if (!strcmp(t, "back-touch")) plat_back_touch = 1;
        else if (!strncmp(t, "p2pad=", 6)) plat_pad2_port = atoi(t + 6);   /* the second player's controller port (Vita: 1-4) */
#ifdef __vita__
        else if (!strcmp(t, "wander")) jobs_wander = 1;       /* (tests: jobs.h) */
        else if (!strcmp(t, "full-precision")) { extern int plat_full_precision; plat_full_precision = 1; }       /* (tests) */
        else if (!strncmp(t, "LOTR_", 5) && strchr(t, '=')) putenv(strdup(t));          /* the PC's test switches (LOTR_AT=...) */
#endif
        else if (!strcmp(t, "stick-attack")) stick_forced = 1;         /* the right stick attacks, as on the Xbox (also the controls' page) */
        else if (!strcmp(t, "frames") && i + 1 < n) opt.max_frames = atoi(tok[++i]);
        else if (!strcmp(t, "level") && i + 1 < n) opt.start_level = atoi(tok[++i]);
        else if (!strcmp(t, "hero") && i + 1 < n) opt.hero = atoi(tok[++i]);        /* (with level: 1 - 4) */
        else if (!strcmp(t, "saves") && i + 1 < n) snprintf(opt.saves, sizeof opt.saves, "%s", tok[++i]);
        else if (!strcmp(t, "ps2") && i + 1 < n) snprintf(opt.ps2, sizeof opt.ps2, "%s", tok[++i]);
        else if (!strcmp(t, "shots") && i + 1 < n) snprintf(opt.shots, sizeof opt.shots, "%s", tok[++i]);
        else plat_log(PLAT_LOG_WARN, "unknown option '%s'", t);
    }
}

static void options_file(void)
{
    size_t n = 0;
    char *d = plat_file_load("game.txt", &n);
    if (!d) return;
    char *txt = malloc(n + 1);
    memcpy(txt, d, n);
    txt[n] = 0;
    plat_free(d);
    char *tok[64];
    int k = 0;
    for (char *t = strtok(txt, " \t\r\n"); t && k < 64; t = strtok(NULL, " \t\r\n")) {
        if (t[0] == '#') { strtok(NULL, "\n"); continue; }
        tok[k++] = t;
    }
    plat_log(PLAT_LOG_INFO, "game.txt: %d words", k);
    option(tok, k);
    rate_fix = !getenv("LOTR_XBOX_RATES");   /* (falls and blast damage by time, not by frames: blast.h) */
#ifdef __vita__
    { extern void plat_vita_watch(void); plat_vita_watch(); }   /* (tests, LOTR_WATCH=1: where a run stops) */
#endif
    free(txt);
}

/* the PS2 disc's files: in the data folder on the Vita, in their own folder on the PC */
static char data_root[600], ps2_root[600];
static void *load_ps2(const char *rel, size_t *n)
{
    if (ps2_root[0]) plat_set_data_root(ps2_root);
    void *d = plat_file_load(rel, n);
    if (ps2_root[0]) plat_set_data_root(data_root);
    return d;
}

/* a picture of the screen (the Vita too: vitaGL reads the screen back; for tests when the test tool has no picture) */
static void save_bmp(const char *name)
{
    if (!opt.shots[0]) return;
    int w, h;
    plat_video_drawable_size(&w, &h);
    uint8_t *px = malloc((size_t)w * h * 4);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    char path[800];
    snprintf(path, sizeof path, "%s/%s.bmp", opt.shots, name);
    FILE *f = fopen(path, "wb");
    if (!f) { free(px); return; }
    uint32_t row = (uint32_t)w * 3 + (4 - (w * 3) % 4) % 4, size = 54 + row * (uint32_t)h;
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
    plat_log(PLAT_LOG_INFO, "picture %s", path);
}


/* ---- the pad ------------------------------------------------------------------------------ */

static PlatPad pad;
static uint32_t pad_prev;
static int pad_map[32];         /* game button -> pad button (the controller configuration) */
static float rep_t[32];         /* the repeat timers (repeatGetAndDebounce 0.7 s, then 0.15 s) */
static int stick_dir[2];
static float stick_t[2];
static uint32_t auto_buttons;   /* autoplay: the scripted presses this frame */
static int lv_count;            /* levels started */
/* the automatic player has the pad: in level lv_count (and the menus before the next one) */
static int auto_now(void) { return opt.autoplay && (!opt.until || lv_count < opt.until); }

static void pad_config(void)
{
    int cfg = gcfg_controller_config();
    if (cfg >= GT_PAD_CONFIGS) cfg = 1;
    char line[256] = "";
    for (int g = 0; g < 32; g++) pad_map[g] = gt_pad_button(cfg, g);
    /* the port's: the buttons given in the options' controls page */
    for (int i = 0; i < FE_CONTROLS; i++) if (fe_settings.buttons[i]) pad_map[fe_controls[i].game] = fe_settings.buttons[i] - 1;
    for (int g = 0; g < 32; g++) if (pad_map[g] >= 0) snprintf(line + strlen(line), sizeof line - strlen(line), " %d->%d", g, pad_map[g]);
    plat_log(PLAT_LOG_INFO, "controller configuration %d (game button -> pad button):%s", cfg, line);
}

/* the front end's view of the pad (ClPad: getAndDebounce, repeatGetAndDebounce, the analog
   repeat of the left stick) */
static FeInput fe_input(uint32_t held, float dt)
{
    FeInput in;
    memset(&in, 0, sizeof in);
    in.held = held;
    in.pressed = held & ~pad_prev;
    in.released = pad_prev & ~held;
    for (int b = 0; b < 32; b++) {
        uint32_t bit = 1u << b;
        if (in.pressed & bit) { in.repeat |= bit; rep_t[b] = 0.7f; }
        else if (held & bit) {
            rep_t[b] -= dt;
            if (rep_t[b] <= 0) { in.repeat |= bit; rep_t[b] += 0.15f; }
        }
    }
    float ax[2] = { pad.axis[0], pad.axis[1] }, out[2] = { 0, 0 };
    for (int k = 0; k < 2; k++) {
        int d = ax[k] > 0.5f ? 1 : ax[k] < -0.5f ? -1 : 0;
        if (d && d != stick_dir[k]) { out[k] = ax[k]; stick_t[k] = 0.7f; }
        else if (d) {
            stick_t[k] -= dt;
            if (stick_t[k] <= 0) { out[k] = ax[k]; stick_t[k] += 0.15f; }
        }
        stick_dir[k] = d;
    }
    in.stick_x = out[0];
    in.stick_y = out[1];
    in.accept = (in.pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_START))) != 0;
    in.back = (in.pressed & (FE_BIT(FE_BTN_B) | FE_BIT(FE_BTN_BACK))) != 0;
    in.any = in.pressed != 0;
    in.connected = 1;
    in.dt = dt;
    memcpy(in.axis, pad.axis, sizeof in.axis);
    return in;
}

/* the level's view: the game buttons through the configuration, the pad's own, the sticks */
static LevelPad level_pad(uint32_t held)
{
    LevelPad p;
    /* the port's: the d-pad's down, without a use in a level, is Black too (the jump back; the Vita has no such button) */
    uint32_t game = held & (1u << PAD_DOWN) ? held | 1u << PAD_BLACK : held;
    memset(&p, 0, sizeof p);
    for (int g = 0; g < 32; g++) if (pad_map[g] >= 0 && pad_map[g] < 32 && (game >> pad_map[g] & 1)) p.buttons |= 1u << g;
    p.pad_buttons = held;
    memcpy(p.axis, pad.axis, sizeof p.axis);
    p.connected = 1;
    return p;
}

/* ---- frame timing and the frame-rate record ------------------------------------------------ */

static float g_dt = 1.0f / 30.0f;
typedef struct {
    char name[32];
    int mf, frames, steady_frames;
    double secs, worst, loads, steady_secs;   /* steady: after the first 90 frames (shaders built, textures in) */  /* worst: the slowest one-second stretch's frames per second */
    int draws_max, chars_max;
    /* milliseconds a frame, added up over the steady frames: the game (fe_tick with the level's
       frame), the level's drawing parts (level_view.h), the end of the frame (swap: waiting for
       the GPU and the screen) */
    double ms[6];
    uint64_t skin_us0;              /* chars_gl_skin_us at the level's start */
    /* the frames that missed a screen refresh (steady ones): by what. The graphics chip: the game waited for it at the end (or in the
       blur) for more than 9 ms; the processor: its own parts took more than 14 ms; else neither alone */
    int late, late_gpu, late_cpu;
    double late_ms[6];              /* what they took, added up */
} FpsRecord;
enum { MS_GAME, MS_WORLD, MS_CHARS, MS_PARTICLES, MS_REST, MS_PRESENT };
static double win_ms[6], win_t;     /* the last 10 s (the TIME lines) */
static int win_frames;
static double win_shadow, win_pose, win_level[5], win_fx[6];
static FpsRecord fps_rec[64];
static int nfps;
static FpsRecord *fps_cur;

/* once a level a picture of each thing that shows only now and then, when it has been in view for some
   frames (counted over the level) */
static void look_shots(void)
{
    static int level = -1, seen[32];
    if (!fps_cur || !opt.shots[0]) return;
    if (level != lv_count) { level = lv_count; memset(seen, 0, sizeof seen); }
    static int every = -1;
    if (every < 0) every = getenv("LOTR_SHOT_EVERY") ? atoi(getenv("LOTR_SHOT_EVERY")) : 0;   /* (tests: a picture every so many frames) */
    if (every > 0 && fps_cur->frames % every == 0) {
        char nm[64];
        snprintf(nm, sizeof nm, "%s_t%05d", fps_cur->name, fps_cur->frames);
        save_bmp(nm);
    }
    LevelViewStats st = level_view_stats();
    const struct { const char *name; int on, frames; } S[] = {
        { "projectiles", st.projectiles >= 3, 1 }, { "hud", (st.hud & 1u << HUD_CONTROLLER) != 0, 40 },
        { "hudother", (st.hud & ~(3u | 1u << HUD_CONTROLLER)) != 0, 60 }, { "hudxp", (st.hud & 2u) != 0, 30 },
        { "broken", st.props_broken > 0, 12 }, { "broken2", st.props_broken > 0, 90 }, { "ladder", st.ladders > 0, 60 },
        { "ladder2", st.ladders > 1, 500 }, { "pickup", st.pickups > 0, 30 }, { "pickup2", st.pickups > 0, 200 }, { "trail", st.trail_verts >= 120, 20 }, { "trail2", st.trail_verts >= 120, 60 },
        { "trail3", st.trail_verts >= 120, 110 }, { "stuck", st.stuck >= 1, 30 }, { "stuck3", st.stuck >= 3, 30 },
        { "decal", st.decals >= 1, 150 }, { "decal4", st.decals >= 4, 150 }, { "burning", st.burning >= 1, 15 },
        { "burning2", st.burning >= 1, 120 }, { "mirror", st.mirrored >= 1, 30 }, { "mirror3", st.mirrored >= 3, 60 },
        { "haze", st.hazes >= 1, 30 }, { "glow", st.glows >= 1, 90 },
        { "shimmer", st.shimmers >= 1, 5 }, { "shimmer2", st.shimmers >= 1, 60 },
    };
    for (unsigned i = 0; i < sizeof S / sizeof *S; i++) {
        if (!S[i].on || ++seen[i] != S[i].frames) continue;
        char nm[64];
        snprintf(nm, sizeof nm, "level%02d_%s_%s", lv_count, fps_cur->name, S[i].name);
        save_bmp(nm);
    }
}
static double sec_t;
static int sec_frames;

static void fps_frame(double dt, double ms_game, double ms_present)
{
    if (!fps_cur) return;
    LevelViewStats vs = level_view_stats();
    double ms[6] = { ms_game, vs.ms_world, vs.ms_chars, vs.ms_particles, vs.ms_rest, ms_present };
    static int slow_level = -1, slow;       /* the single slow frames of a level (the first 16) */
    if (slow_level != lv_count) { slow_level = lv_count; slow = 0; }
    static double was[6];                   /* (the time is the one since the frame before was shown: its parts) */
    if (dt > 0.05 && slow < 16 && fps_cur->frames > 90) {   /* (also in play: where a slow moment was, and what took the time) */
        slow++;
        const Obj *h = world.player;
        plat_log(PLAT_LOG_INFO, "SLOW %s frame %d (%.0f s in): %.0f ms; game %.0f, level %.0f, characters %.0f, particles %.0f, other %.0f, "
                 "end %.0f; the hero at %.0f %.0f %.0f", fps_cur->name, fps_cur->frames - 1, (double)level_time, dt * 1000.0, was[0], was[1],
                 was[2], was[3], was[4], was[5], h ? h->pos.x : 0.0f, h ? h->pos.y : 0.0f, h ? h->pos.z : 0.0f);
    }
    if (fps_cur->frames > 90 && dt > 0.020) {
        double own = was[0] + was[1] + was[2] + was[3];
        fps_cur->late++;
        if (own > 14.0) fps_cur->late_cpu++;
        else if (was[4] + was[5] > 9.0) fps_cur->late_gpu++;
        for (int k = 0; k < 6; k++) fps_cur->late_ms[k] += was[k];
    }
    memcpy(was, ms, sizeof was);
    if (fps_cur->frames >= 90) for (int k = 0; k < 6; k++) fps_cur->ms[k] += ms[k];
    for (int k = 0; k < 6; k++) win_ms[k] += ms[k];
    win_shadow += vs.ms_shadows;
    win_pose += vs.ms_pose;
    for (int k = 0; k < 5; k++) win_level[k] += vs.ms_level[k];
    for (int k = 0; k < 3; k++) win_fx[k] += vs.ms_fx[k];
    win_fx[3] += vs.fx_draws; win_fx[4] += vs.particles; win_fx[5] += vs.fx_systems;
    win_t += dt;
    win_frames++;
    if (win_t >= 10.0 && opt.autoplay) {   /* (test runs only: writing the log costs the Vita 50 ms) */   /* a line every 10 s: a log cut short (a crash, the power button) still tells */
        double n = win_frames;
        plat_log(PLAT_LOG_INFO, "TIME %s: %.1f frames a second; ms a frame: game %.1f, level %.1f, characters %.1f (posing %.1f, shadows %.1f), "
                 "particles %.1f, other drawing %.1f, end of frame %.1f; %d draws, %d characters (%d out of view), %d of the crowds (%d out of view), %d particles",
                 fps_cur->name, n / win_t, win_ms[0] / n, win_ms[1] / n, win_ms[2] / n, win_pose / n, win_shadow / n, win_ms[3] / n, win_ms[4] / n,
                 win_ms[5] / n, vs.draws, vs.chars, vs.chars_culled, vs.crowd,
                 vs.crowd_culled, vs.particles);
        plat_log(PLAT_LOG_INFO, "    level: sky %.1f, scenery %.1f, lights and marks %.1f, props %.1f, plants and water %.1f; %d leaves, %d props; loudest sound %d of 32767",
                 win_level[0] / n, win_level[1] / n, win_level[2] / n, win_level[3] / n, win_level[4] / n, vs.leaves, vs.props, snd_peak());
        plat_log(PLAT_LOG_INFO, "    particles: the list %.1f, waited for %.1f, given to the GPU %.1f; %.0f effects, %.0f particles in %.0f draws (%d not seen)",
                 win_fx[0] / n, win_fx[1] / n, win_fx[2] / n, win_fx[5] / n, win_fx[4] / n, win_fx[3] / n, vs.fx_unseen);
        SndStats snd = snd_stats(1);
        double per = (double)SND_RATE / 1e4 / (double)(snd.frames ? snd.frames : 1);
        plat_log(PLAT_LOG_INFO, "    sound: mixing %.1f %% of its core, at the most %.1f ms for 21 ms of sound; files %.1f %% (%u reads, the longest %.1f ms, %u too late); "
                 "the limiter turned down to %.2f at the most", (double)snd.us * per, (double)snd.us_worst / 1e3, (double)snd.read_us * per,
                 (unsigned)snd.reads, (double)snd.read_worst / 1e3, (unsigned)snd.late, (double)snd.low_gain);
        plat_log(PLAT_LOG_INFO, "    jobs: the helpers worked %.1f, %.1f and %.1f ms a frame; slept %u times waiting for one",
                 jobs_busy_us[0] / 1e3 / n, jobs_busy_us[1] / 1e3 / n, jobs_busy_us[2] / 1e3 / n, jobs_naps);
        jobs_naps = 0;
        for (int k = 0; k < 3; k++) jobs_busy_us[k] = 0;
        memset(win_level, 0, sizeof win_level);
        memset(win_fx, 0, sizeof win_fx);
        memset(win_ms, 0, sizeof win_ms);
        win_t = 0;
        win_frames = 0;
        win_shadow = win_pose = 0;
    }
    fps_cur->frames++;
    fps_cur->secs += dt;
    if (fps_cur->frames > 90) { fps_cur->steady_frames++; fps_cur->steady_secs += dt; }
    sec_t += dt;
    sec_frames++;
    LevelViewStats s = level_view_stats();
    if (s.draws > fps_cur->draws_max) fps_cur->draws_max = s.draws;
    if (s.chars > fps_cur->chars_max) fps_cur->chars_max = s.chars;
    if (sec_t >= 1.0) {
        double f = sec_frames / sec_t;
        if (fps_cur->frames > 90 && (fps_cur->worst <= 0 || f < fps_cur->worst)) fps_cur->worst = f;   /* (after the first 3 s) */
        sec_t = 0;
        sec_frames = 0;
    }
}

/* the frame rate in the top right corner while a level plays (averaged over half a second): SELECT (the Xbox's Back,
   which does nothing in a level) switches it on and off; kept in the save folder */
#define FPS_FILE "FPS.CFG"
static int fps_written = -1;            /* (what FPS.CFG holds; the options' row changes fe_settings.fps too) */
static void fps_shown_load(void)
{
    size_t n = 0;
    char *d = plat_save_read(FPS_FILE, &n);
    if (d && n) fe_settings.fps = d[0] != '0';
    fps_written = fe_settings.fps;
    plat_free(d);
}
static void fps_shown_keep(void)
{
    if (fe_settings.fps == fps_written) return;
    fps_written = fe_settings.fps;
    plat_save_write(FPS_FILE, fe_settings.fps ? "1" : "0", 1);
    plat_log(PLAT_LOG_INFO, "frame counter %s", fe_settings.fps ? "on" : "off");
}
static int pad_of(int game_button) { return game_button >= 0 && game_button < 32 ? pad_map[game_button] : -1; }
/* the controls' page changed a button: the map again */
static void pad_keep(void)
{
    level_free_look = !stick_forced && !fe_settings.stick_attacks;     /* (the controls' page's right stick) */
    static uint8_t had[FE_CONTROLS];
    if (!memcmp(had, fe_settings.buttons, sizeof had)) return;
    memcpy(had, fe_settings.buttons, sizeof had);
    pad_config();
}
static void fps_shown_button(uint32_t pressed)
{
    if ((pressed & FE_BIT(FE_BTN_BACK)) && !level_play.paused && !level_play.dead) fe_settings.fps = !fe_settings.fps;
    fps_shown_keep();
}
/* the options' volumes and subtitles, kept in the save folder (the difficulty is in the saved game): written when the options
   are left with something changed */
#define SETTINGS_FILE "SETTINGS.CFG"
static FeSettings settings_kept;
static int language_kept, impossible_kept;
static void settings_load(void)
{
    size_t n = 0;
    char *d = plat_save_read(SETTINGS_FILE, &n), t[256] = "";
    if (d) memcpy(t, d, n < sizeof t ? n : sizeof t - 1);
    plat_free(d);
    int music, sfx, subs;
    int voices = 80, rate = fe_settings.frames, replay = 0, tex = fe_settings.textures, bt[FE_CONTROLS] = { 0 }, stk = 0;
    char code[16] = "en";                                /* (up to "ang-Runr") */
    int imp = 0;
    if (sscanf(t, "music %d sounds %d subtitles %d voices %d language %15s frames %d replay %d textures %d buttons %d,%d,%d,%d,%d,%d,%d stick %d impossible %d", &music, &sfx, &subs, &voices, code, &rate, &replay, &tex,
               &bt[0], &bt[1], &bt[2], &bt[3], &bt[4], &bt[5], &bt[6], &stk, &imp) >= 3 && music >= 0 && music <= 100 && sfx >= 0 && sfx <= 100) {
        fe_settings.music = (float)music * 0.01f;
        fe_settings.sfx = (float)sfx * 0.01f;
        if (rate >= 0 && rate <= 2) fe_settings.frames = (uint8_t)rate;
        fe_settings.replay = replay == 1;
        if (tex >= 0 && tex <= 2) fe_settings.textures = (uint8_t)tex;
        for (int i = 0; i < FE_CONTROLS; i++) fe_settings.buttons[i] = (uint8_t)(bt[i] >= 0 && bt[i] <= 17 ? bt[i] : 0);
        fe_settings.stick_attacks = stk == 1;
        gcfg_set_impossible(imp == 1);
        if (voices >= 0 && voices <= 100) fe_settings.voices = (float)voices * 0.01f;
        for (int i = 0; i < fe_title_languages; i++) if (!strcmp(code, lang_code(i))) fe_title_language = i;
        if (subs) fe_settings.subtitles = 1;             /* (game.txt's "subtitles" stays on) */
        plat_log(PLAT_LOG_INFO, "settings: music %d, sounds %d, subtitles %d, voices %d, language %s, frames %d, replay %d", music, sfx, subs, voices, code, fe_settings.frames, fe_settings.replay);
    }
    settings_kept = fe_settings;
    hd_textures_choose(fe_settings.textures);
    lang_choose(fe_title_language);
    survival_wave_word = lang_word("Wave ");
    language_kept = fe_title_language;
    impossible_kept = gcfg_impossible_kept();
}
static void settings_save(void)
{
    const FeSettings *s = &fe_settings, *k = &settings_kept;
    if (s->music == k->music && s->sfx == k->sfx && s->subtitles == k->subtitles && s->voices == k->voices && s->frames == k->frames && s->replay == k->replay && s->textures == k->textures && !memcmp(s->buttons, k->buttons, sizeof s->buttons) && s->stick_attacks == k->stick_attacks && fe_title_language == language_kept && gcfg_impossible_kept() == impossible_kept) return;
    char t[256];
    int n = snprintf(t, sizeof t, "music %d sounds %d subtitles %d voices %d language %s frames %d replay %d textures %d buttons %d,%d,%d,%d,%d,%d,%d stick %d impossible %d\n", (int)(s->music * 100.0f + 0.5f), (int)(s->sfx * 100.0f + 0.5f), s->subtitles != 0,
                     (int)(s->voices * 100.0f + 0.5f), lang_code(fe_title_language), s->frames, s->replay, s->textures,
                     s->buttons[0], s->buttons[1], s->buttons[2], s->buttons[3], s->buttons[4], s->buttons[5], s->buttons[6], s->stick_attacks, gcfg_impossible_kept());
    int r = plat_save_write(SETTINGS_FILE, t, (size_t)n);
    if (r == 0) { settings_kept = *s; language_kept = fe_title_language; impossible_kept = gcfg_impossible_kept(); }
    plat_log(r == 0 ? PLAT_LOG_INFO : PLAT_LOG_WARN, "settings %s: %.*s", r == 0 ? "kept" : "NOT kept", n - 1, t);
}
static void pace(int sixty)
{
    static int now = 1;
    if (sixty == now) return;
    now = sixty;
    plat_video_interval(sixty ? 1 : 2);
    plat_log(PLAT_LOG_INFO, "frames a second: %d", sixty ? 60 : 30);
}
static void choose_language(int i)
{
    if (i == lang_chosen()) return;
    lang_choose(i);
    if (i > 0) fe_settings.subtitles = 1;                /* (as the Xbox for a second language: the films speak English only) */
    fe_gl_language();
    survival_wave_word = lang_word("Wave ");
    settings_save();
}
/* ---- survival (survival.h): the wave's number as it begins, the result when he is dead; the record's file ---- */
static void survival_line(const char *s, float y, int font, int alpha, uint32_t rgb)
{
    uint16_t b[96];
    int k = 0;
    for (const uint8_t *c = (const uint8_t *)s; *c && k < 95; ) {    /* (UTF-8) */
        uint32_t v = *c++;
        if (v >= 0xc0 && *c) v = (v & 31u) << 6 | (*c++ & 63u);
        b[k++] = (uint16_t)v;
    }
    b[k] = 0;
    float x = (screen2d_width() - 640.0f) * 0.5f;
    hud_gl_text_box(font, b, x + 2, y + 2, 640, 40, 0, 4, 1, (uint32_t)alpha << 24);
    hud_gl_text_box(font, b, x, y, 640, 40, 0, 4, 1, (uint32_t)alpha << 24 | rgb);
}
static void survival_draw(int w, int h)
{
    if (!survival.on || level_play.paused) return;
    char s[96];
    screen2d_begin(w, h);
    if (level_play.dead) {
        snprintf(s, sizeof s, lang_word("You came to wave %d and felled %d"), survival.wave, survival.kills);
        survival_line(s, 60, 1, 255, 0xffffff);
        snprintf(s, sizeof s, lang_word(survival.record ? "The best so far!" : "The best: wave %d, %d felled"), survival.best_wave, survival.best_kills);
        survival_line(s, 95, 1, 255, 0x4ddaf4);
    } else if (survival.shown > 0.0f) {
        int a = survival.shown > 1.0f ? 255 : (int)(survival.shown * 255.0f);
        snprintf(s, sizeof s, lang_word("Wave %d"), survival.wave);
        survival_line(s, 120, 2, a, 0x4ddaf4);
    } else if (survival.pause > 0.0f && survival.wave > 0) {
        snprintf(s, sizeof s, lang_word("Wave %d over. Health and arrows"), survival.wave);
        survival_line(s, 125, 1, 255, 0xffffff);
    }
    screen2d_end();
}
static void survival_file_load(int32_t v[2])
{
    size_t n = 0;
    void *d = plat_save_read("SURVIVAL.SAV", &n);
    if (d && n == 8) memcpy(v, d, 8);
    plat_free(d);
}
static void survival_file_save(const int32_t v[2]) { plat_save_write("SURVIVAL.SAV", v, 8); }

static void fps_counter_draw(int w, int h, double dt)
{
    if (!fe_settings.fps) return;
    static double t;
    static int frames;
    static char text[16] = "";
    t += dt;
    frames++;
    if (t >= 0.5) {
        snprintf(text, sizeof text, "%.0f FPS", frames / t);
        t = 0;
        frames = 0;
    }
    if (!text[0]) return;
    screen2d_begin(w, h);
    float sw = screen2d_width();
    hud_gl_text(1, text, sw - 170.0f, 6.0f, 160.0f, 30.0f, 2, 1, 0xff60ffffu, 1);
    screen2d_end();
}

/* Versus on the screen: the second player's health opposite the first's, the rounds each has won, the words in the middle */
static void versus_draw(int w, int h)
{
    if (!versus_on || !second_hero) return;
    screen2d_begin(w, h);
    float sw = screen2d_width();
    char t[40];
    const int np = versus_players(), sides = versus_teams();
    static const uint32_t pc[4] = { 0xfff0b040u, 0xff5050f0u, 0xff40d0f0u, 0xff60e060u };
    if (sides <= 2) {                                   /* the rounds each side has won: under its sword */
        snprintf(t, sizeof t, "%d", versus_wins(0));
        hud_gl_text(1, t, 40.0f, np > 2 ? 110.0f : 96.0f, 60.0f, 30.0f, 0, 1, 0xffffffffu, 1);      /* (four: under the lower swords) */
        snprintf(t, sizeof t, "%d", versus_wins(1));
        hud_gl_text(1, t, sw - 100.0f, np > 2 ? 110.0f : 96.0f, 60.0f, 30.0f, 2, 1, 0xffffffffu, 1);
    } else for (int p = 0; p < np; p++) {               /* each for himself: a row of them along the top */
        const float px = sw * 0.5f - 40.0f * (float)np + 80.0f * (float)p;     /* (the name and the number apart: a language's own font
                                                                                   may give a space no width) */
        snprintf(t, sizeof t, "P%d", p + 1);
        hud_gl_text(1, t, px, 60.0f, 44.0f, 30.0f, 2, 1, pc[p], 1);
        snprintf(t, sizeof t, "%d", versus_wins(p));
        hud_gl_text(1, t, px + 52.0f, 60.0f, 28.0f, 30.0f, 1, 1, pc[p], 1);
    }
    int num[3], nums = 0;
    const char *b = versus_banner(num, &nums);
    if (b) hud_gl_text_port(1, b, num, nums, 0.0f, 170.0f, sw, 60.0f, 0, 0, 0xff90e8ffu, 1);
    b = versus_results() ? NULL : versus_note(num, &nums);     /* (the shield's whereabouts, who took it, the orc's shield) */
    if (b) hud_gl_text_port(1, b, num, nums, 0.0f, 124.0f, sw, 30.0f, 0, 0, 0xffe0e0e0u, 1);
    const VersusResults *r = versus_results();
    if (r) {                                            /* the match's results: a row a number, a column a player */
        const float colw = np > 2 ? 70.0f : 110.0f, x0 = sw * 0.5f - 230.0f;
        float cx[4];
        for (int p = 0; p < 4; p++) cx[p] = sw * 0.5f + 240.0f - colw * (float)(np - p) - 10.0f;
        screen2d_rect(x0 - 20.0f, 96.0f, 500.0f, 290.0f, 0, 0, 0, 190);
        b = versus_won_line(num, &nums);
        hud_gl_text_port(1, b, num, nums, x0 - 20.0f, 104.0f, 500.0f, 36.0f, 0, 0, 0xff90e8ffu, 1);
        static const char *const row[4] = { "ROUNDS WON", "DAMAGE DEALT", "HITS LANDED", "BIGGEST HIT" };      /* (as the language packs have them) */
        const int *val[4] = { r->rounds, r->damage, r->blows, r->hardest };
        for (int p = 0; p < np; p++) { snprintf(t, sizeof t, "P%d", p + 1); hud_gl_text(1, t, cx[p], 150.0f, colw, 30.0f, 2, 0, r->teams ? (p & 1 ? 0xff5050f0u : 0xff40a0f0u) : pc[p], 1); }
        for (int k = 0; k < 4; k++) {
            float y = 184.0f + 32.0f * (float)k;
            hud_gl_text_port(1, row[k], NULL, 0, x0, y, 240.0f, 30.0f, 1, 0, 0xffd0d0d0u, 1);
            for (int p = 0; p < np; p++) {
                snprintf(t, sizeof t, "%d", val[k][p]);
                hud_gl_text(1, t, cx[p], y, colw, 30.0f, 2, 0, 0xffffffffu, 1);
            }
        }
        snprintf(t, sizeof t, "%d:%02d", (int)r->time / 60, (int)r->time % 60);
        if (!lang_chosen()) {                           /* (no language pack has these two lines: there the time alone, in the middle) */
            hud_gl_text(1, "Time fought", x0, 312.0f, 240.0f, 30.0f, 1, 0, 0xffd0d0d0u, 1);
            hud_gl_text(1, t, cx[np - 1], 312.0f, colw, 30.0f, 2, 0, 0xffffffffu, 1);
            hud_gl_text(1, "Press a button", x0 - 20.0f, 350.0f, 500.0f, 30.0f, 0, 0, 0xffa0a0a0u, 1);
        } else hud_gl_text(1, t, x0 - 20.0f, 330.0f, 500.0f, 30.0f, 0, 0, 0xffffffffu, 1);
        static uint32_t before;
        if (pad.held & ~before & 0xf00fu) versus_results_done();
        before = pad.held;
    }
    screen2d_end();
}

static void fps_line(const FpsRecord *r)
{
    plat_log(PLAT_LOG_INFO, "FPS %-10s mission file %2d: %.1f frames a second after the first 3 s (%.1f with them: %d "
             "frames in %.1f s), slowest second %.1f; up to %d draws, %d characters; loaded in %.1f s; skinning (%s) "
             "%.2f ms a frame", r->name, r->mf,
             r->steady_secs > 0 ? r->steady_frames / r->steady_secs : 0.0, r->secs > 0 ? r->frames / r->secs : 0.0,
             r->frames, r->secs, r->worst, r->draws_max, r->chars_max, r->loads, chars_gl_skin_mode_name(),
             r->frames > 0 ? (double)(chars_gl_skin_us - r->skin_us0) / 1000.0 / r->frames : 0.0);
    if (r->steady_frames > 0) {
        double n = r->steady_frames;
        plat_log(PLAT_LOG_INFO, "    ms a frame: game %.1f, level %.1f, characters %.1f, particles %.1f, other drawing %.1f, "
                 "end of frame %.1f", r->ms[0] / n, r->ms[1] / n, r->ms[2] / n, r->ms[3] / n, r->ms[4] / n, r->ms[5] / n);
        double k = r->late ? r->late : 1;
        plat_log(PLAT_LOG_INFO, "    late frames: %d of %d (%.1f %%), by the processor %d, the graphics chip %d, neither alone %d; what they took: game %.1f, level %.1f, characters %.1f, "
                 "particles %.1f, other drawing %.1f, end %.1f", r->late, r->steady_frames, 100.0 * r->late / n, r->late_cpu, r->late_gpu, r->late - r->late_cpu - r->late_gpu,
                 r->late_ms[0] / k, r->late_ms[1] / k, r->late_ms[2] / k, r->late_ms[3] / k, r->late_ms[4] / k, r->late_ms[5] / k);
    }
}

/* ---- the films ----------------------------------------------------------------------------- */

static void present_black(void)
{
    int w, h;
    plat_video_drawable_size(&w, &h);
    gfx_gl_begin_frame(w, h, 0, 0, 0);
    plat_video_present();
}

/* ClFMV::playModal: video/<name>.mp4 (tools/formats/video.py made them from the Bink files) to
   its end, or until A / B / Start */
/* the level's sound: the platform's banks and the game's table of them (SOUND/<level>.tbl: which
 * wave a sound id is; the bytes stay in use) */
static uint8_t *snd_tbl;
static int load_sound(const char *level)
{
    char p[64];
    size_t n = 0;
    int r = plat_sound_level(level), waves = 0, streams = 0, names = 0;
    snd_bank_info(&waves, &streams, &names);
    snprintf(p, sizeof p, "xbox/SOUND/%s.tbl", level);
    uint8_t *t = plat_file_load(p, &n);
    if (!t || !sound_bank_set(t, (uint32_t)n, waves)) {
        plat_log(PLAT_LOG_WARN, "sound: no table %s (no effects)", p);
        sound.bank_count = 0;
        plat_free(t);
        t = NULL;
    }
    plat_free(snd_tbl);
    snd_tbl = t;
    hero_voice_bank(strcmp(level, "INTRFACE") != 0);
    return r;
}

/* ---- the menus' sound: ClGameSound's INTRFACE banks (0xc32f0 .. 0xc3460, called as each screen is entered): the
   menus, the map, loading and saving have one piece of music, the results, the shop and the credits their own; the
   options keep what plays. A level has its own banks (level_load). */
/* the voices' volume: the Xbox's own (1) is at 0.63 of the line, so that they can be louder than they were (its spoken lines are 5 dB
   below the music; the tester: too low) */
#define VOICES_FULL 1.6f
static int fe_bank;
static const char *fe_song;
static int lv_kept;
static void fe_sound_stop(void)
{
    if (fe_song) music_end();
    fe_song = NULL;
    fe_bank = 0;
}
static void fe_sound(int scr, float dt)
{
    sound.music = fe_settings.music;                 /* setMusicVolume 0xebe60, setSfxVolume 0xea4d0 */
    sound.sfx = fe_settings.sfx;
    sound.voices = fe_settings.voices * VOICES_FULL;
    static int was = -1;
    if (scr == FE_PLAY && was != FE_PLAY && sound.pausing) sound_fade_to_resume();   /* (back in a level that was kept) */
    was = scr;
    if (scr == FE_PLAY || scr == FE_STARTUP || lv_kept) return;
    if (!fe_bank) {
        fe_bank = 1;
        load_sound("INTRFACE");
        music_bank_ready(1);
    }
    const char *song = scr == FE_OPTIONS || scr == FE_VIEWER ? fe_song : scr == FE_END_MISSION ? "INTSCORE" : scr == FE_BUY ? "INTUPGRD" :
                       scr == FE_CREDITS ? "INTCRED" : "INTBASE1";
    if (song && (!fe_song || strcmp(song, fe_song))) {
        if (sound.pausing) sound_fade_to_resume();
        music_play(song, 1, 1, 0);
        fe_song = song;
        plat_log(PLAT_LOG_INFO, "menu music: %s", song);
    }
    sound_game_tick(dt, NULL, NULL, NULL);
}
static void fe_music_resume(void) { if (sound.pausing) sound_fade_to_resume(); }
static int fe_sfx(int id, float pan) { return (int)sound_play_2d(id, 1.0f, 0.0f, pan, 0.0f, 0); }
static int fe_sfx_playing(int h) { return !getenv("LOTR_NO_SOUND") && sound_is_playing((uint32_t)h); }   /* (tests without a device: nothing ever ends) */
static void fe_sfx_stop(int h) { sound_stop((uint32_t)h); }
static int fe_hero_line(int k, int chosen)
{
    float pitch = 0.0f;
    int id = hero_voice_line(k, chosen, &pitch);
    return id < 0 ? 0 : (int)sound_play_2d(id, 1.0f, pitch, 0.0f, 0.0f, 0);
}

/* a level's file: worlds\\... and the hero -> xbox/Worlds/... */
static int level_file_name(char *out, size_t size, int mf)
{
    char base[64], name[96];
    snprintf(base, sizeof base, "%s", fe_level_bundle(mf));
    for (char *p = base; *p; p++) *p = *p == '\\' ? '/' : (char)tolower((unsigned char)*p);
    if (!strncmp(base, "worlds/", 7)) memcpy(base, "Worlds/", 7);
    if (!bundle_file_name(name, sizeof name, base, heroes_variant())) return -1;
    snprintf(out, size, "xbox/%s", name);
    return 0;
}

/* a film's lines: the level's own asset 0xA for the film before it, 0xB for the one after it, UI/mainmenu's for the
   map's extras (those of the middle of a level have none) */
static uint8_t *film_subtitles(const char *name, HudSubs *S)
{
    char file[128] = "xbox/UI/mainmenu.BFF";
    uint32_t asset = (uint32_t)fe_film_subtitles(name);
    for (int mf = 0; mf < 12 && !asset; mf++) {
        const char *in = fe_level_intro_film(mf), *after = fe_level_outro_film(mf);
        asset = in && !strcmp(in, name) ? 0xA : after && !strcmp(after, name) ? 0xB : 0;
        if (asset && level_file_name(file, sizeof file, mf) != 0) return NULL;
    }
    if (!asset) return NULL;
    PlatFile *f = plat_file_open(file);
    uint8_t *a = f ? hud_subs_read(f, asset, S) : NULL;
    if (f) plat_file_close(f);
    plat_log(PLAT_LOG_INFO, "film %s: subtitles 0x%x of %s: %d lines", name, (unsigned)asset, file, a ? S->count : 0);
    return a;
}

static void play_film(const char *name)
{
    if (!name || !*name || opt.novideo) return;
    if (fe_bank) fe_sound_stop();                    /* (the film has the sound; the menu's starts again after it) */
    char base[64], rel[96];
    snprintf(base, sizeof base, "%s", name);
    for (char *p = base; *p; p++) *p = (char)tolower((unsigned char)*p);
    char *dot = strrchr(base, '.');
    if (dot) *dot = 0;
    const char *slash = strrchr(base, '\\');
    if (!slash) slash = strrchr(base, '/');
    snprintf(rel, sizeof rel, "video/%s.mp4", slash ? slash + 1 : base);
    if (plat_movie_open(rel) != 0) { plat_log(PLAT_LOG_INFO, "film %s: not there (skipped)", rel); return; }
    plat_log(PLAT_LOG_INFO, "film %s playing", rel);
    /* the story's films have a wide picture (lines 66 to 411) between bars; the logos, the interviews and the other
       extras fill the 4:3 frame */
    static const char *const full[] = { "attract", "ewint", "imint", "jrdint", "logos", "makingof", "obint", "pjboint", "vmint",
                                        "death", "newline", "sfslogo", "titlecrd" };
    int wide = 1;
    for (unsigned i = 0; i < sizeof full / sizeof *full; i++) if (!strcmp(slash ? slash + 1 : base, full[i])) wide = 0;
    HudSubs subs;
    uint8_t *lines = fe_settings.subtitles ? film_subtitles(name, &subs) : NULL;
    float at = 0;
    uint32_t prev = 0xffffffffu;
#ifdef __vita__
    { extern int plat_keep_awake; plat_keep_awake = 1; }      /* (a film: nobody touches the buttons) */
#endif
    for (int f = 0;; f++) {
        plat_poll_pad(&pad);
        uint32_t pressed = pad.held & ~prev;
        prev = pad.held;
        if (pad.quit || (pressed & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_B) | FE_BIT(FE_BTN_START)))) break;
        int r = plat_movie_update();
        plat_crumb("film: a picture");
        if (r == 0 && f > 30) break;
        int w, h, vw, vh;
        plat_video_drawable_size(&w, &h);
        gfx_gl_begin_frame(w, h, 0, 0, 0);
        unsigned mt = plat_movie_texture(&vw, &vh);
        if (mt) {
            screen2d_begin(w, h);
            float sw = screen2d_width(), x0 = (sw - 640.0f) * 0.5f;
            if (wide && sw > 700.0f) {   /* its bars off: enlarged to the screen's width about the picture's middle (line 238.5) */
                float z = sw / 640.0f, y0 = 240.0f - 238.5f * z;
                screen2d_quad(mt, 0, y0, sw, y0 + 480.0f * z, 0, 0, 1, 1, 0xffffffffu, 0);
            } else
                screen2d_quad(mt, x0, 0, x0 + 640.0f, 480.0f, 0, 0, 1, 1, 0xffffffffu, 0);
            if (lines) {
                float t = (float)plat_movie_time_ms() * 0.001f;
                hud_subs_draw(hud_subs_tick(&subs, t, t > at ? t - at : 0.0f), 1);
                at = t;
            }
            screen2d_end();
        }
        plat_video_present();
    }
    plat_crumb("film: closing");
    plat_movie_close();
    plat_crumb("film: closed");
    free(lines);
    pad_prev = pad.held;
    for (int k = 0; k < 15; k++) { present_black(); plat_crumb("film: a black picture after it"); }
}

/* a film in the middle of a level (PlayFMV). The Xbox does not let one be skipped the first time; here it always can be (on
   request) */
static void play_mid_film(const char *name, int may_skip)
{
    (void)may_skip;
    play_film(name);
}

/* ---- the front end's pictures -------------------------------------------------------------- */

static int fe_ready, fe_wait;
static uint8_t *startup_bff, *ps2_strings;
static size_t startup_size;

static void fe_load(void)
{
    size_t n = 0;
    if (startup_bff) {   /* UI/startup.BFF's own HUD pictures back (a level's replaced them) */
        hud_gl_free_textures();
        hud_gl_load(startup_bff, startup_size);
    }
    uint8_t *mb = plat_file_load("xbox/UI/mainmenu.BFF", &n);
    int ok = mb && fe_gl_load(mb, n) == 0;
    plat_free(mb);
    fe_ready = 1;
    plat_log(PLAT_LOG_INFO, "front end: textures %s, GL error 0x%x", ok ? "loaded" : "MISSING (xbox/UI/mainmenu.BFF)",
             (unsigned)glGetError());
}

static void fe_unload(void)
{
    if (!fe_ready) return;
    fe_gl_free();
    for (int t = HUD_T_OPT; t < HUD_TABLES; t++) hud_gl_free_table(t);
    fe_ready = 0;
}

/* ---- the level (ClGame's Play screen) -------------------------------------------------------- */

enum { LV_NONE, LV_WAIT, LV_RUN };
static int lv_state, lv_wait, lv_skipped;
static uint8_t *lv_buf;
static size_t lv_size;
static Bundle lv_bundle;
static char lv_name[128];
static uint64_t lv_load_t0;
static LoadScreen lscr = { -1, { 0 }, { 0 }, { 0 }, 0, 0, 0 };
static int game_over;

/* the memory left, at level changes (Vita: C heap and vitaGL's pools) */
static void mem_log(const char *when)
{
    char m[256];
    plat_video_memory_line(m, sizeof m);
    if (m[0]) plat_log(PLAT_LOG_INFO, "memory %s: %s", when, m);
}

static void level_unload(void)
{
    level_view_free();
    if (lv_buf) { plat_free(lv_buf); lv_buf = NULL; }
    lv_state = LV_NONE;
    lv_kept = 0;
    pfx_machine_drop();
    fps_cur = NULL;
    if (!fe_ready && !fe_wait) fe_wait = 30;   /* black frames, then the front end's textures */
    mem_log("after the level was freed");
}

/* the loading screen of the mission (the PS2 pictures: the DualShock = the Vita's buttons; without the PS2 disc's files
   the Xbox's, its controller) */
static void open_loading_screen(int mf)
{
    load_screen_free(&lscr);
    lscr.screen = -1;
    int s = load_screen_for_mission(mf);
    if (s < 0) return;
    char rel[64];
    size_t n = 0;
    const char *ps2_file = gt_load_ps2() ? load_screen_file(s, 1) : NULL;
    uint8_t *d = NULL;
    if (ps2_file && ps2_file[0]) {
        snprintf(rel, sizeof rel, "UI/%s.BFF", ps2_file);
        d = load_ps2(rel, &n);
    }
    if (d && load_screen_open(&lscr, s, d, n) == 0) lscr.ps2 = 1;
    else {
        plat_free(d);
        lscr.screen = -1;
        const char *xb = load_screen_file(s, 0);
        d = NULL;
        if (xb && xb[0]) {
            snprintf(rel, sizeof rel, "xbox/UI/%s.BFF", xb);
            d = plat_file_load(rel, &n);
        }
        if (d && load_screen_open(&lscr, s, d, n) == 0) lscr.ps2 = 0;
        else lscr.screen = -1;
    }
    plat_free(d);
    plat_log(PLAT_LOG_INFO, "loading screen %d: %s", s, lscr.screen < 0 ? "none" : lscr.ps2 ? "the PS2's" : "the Xbox's (no PS2 files)");
}

/* the prologue's tutorial shows buttons: on the Vita the PS2's pictures of them (PC, for a look at them:
   LOTR_PS_BUTTONS=1; its game pad is the Xbox's) */
static void ps_round_buttons(void)
{
#ifndef __vita__
    if (!getenv("LOTR_PS_BUTTONS")) return;
#endif
    if (ps2_root[0]) plat_set_data_root(ps2_root);
    PlatFile *f = plat_file_open("UI/UPGRADEA.BFF");
    if (ps2_root[0]) plat_set_data_root(data_root);
    int n = f ? hud_gl_ps2_round_buttons(f) : 0;
    if (f) plat_file_close(f);
    plat_log(PLAT_LOG_INFO, "the menus' buttons: %d of 4 from the PS2's UI/UPGRADEA.BFF%s", n, f ? "" : " (not there: the Xbox's)");
    /* the few texts that come from the Xbox's table (loading, saving) name its button */
    static const char was[] = "the A button";
    if (n) for (size_t i = 0; startup_bff && i + 2 * sizeof was < startup_size; i++) {
        size_t k = 0;
        while (was[k] && startup_bff[i + 2 * k] == (uint8_t)was[k] && !startup_bff[i + 2 * k + 1]) k++;
        if (!was[k]) startup_bff[i + 2 * 4] = 'X';
    }
}
static void ps_buttons(int mf)
{
    if (mf != 0) return;
#ifndef __vita__
    if (!getenv("LOTR_PS_BUTTONS")) return;
#endif
    if (ps2_root[0]) plat_set_data_root(ps2_root);
    PlatFile *f = plat_file_open("WORLDS/00ISUL1.BFA");
    if (ps2_root[0]) plat_set_data_root(data_root);
    int n = f ? hud_gl_load_ps2_buttons(f) : 0;
    if (f) plat_file_close(f);
    plat_log(PLAT_LOG_INFO, "the tutorial's buttons: %d of 3 from the PS2's level%s", n, f ? "" : " (not there)");
}

static void level_begin_wait(void)
{
    fe_sound_stop();
    if (sound.pausing) sound_fade_to_resume();       /* (the menu faded it out as it was left) */
    fe_unload();
    fe_wait = 0;              /* (a lost level once more: the menu is not coming, its pictures would take the places of the level's) */
    hud_gl_free_textures();   /* the level brings its own HUD pictures (of the same names) */
    int mf = gcfg_mission_file;
    /* the level's intro film (ClGameModePlay::enter; not after a checkpoint) - level.c leaves it
       to the platform */
    if (gcfg_respawn_data.v[0] < 1) play_film(fe_level_intro_film(mf));
    /* (reported: black while it loads, no loading picture; open_loading_screen is kept for the tests' "loading-screen") */
    if (loading_screen_wanted) open_loading_screen(mf);
    lv_state = LV_WAIT;
    /* 3 frames: the black one on the screen. (1 s before: vitaGL in Vita3K went down loading 13AMON1 0.6 s after the map's textures
       were freed; "loading-screen" in game.txt brings both back) */
    lv_wait = loading_screen_wanted ? 60 : 3;
}

static int level_load(void)
{
    int mf = gcfg_mission_file, hero = gcfg_hero();
    if (level_file_name(lv_name, sizeof lv_name, mf) != 0) { plat_log(PLAT_LOG_ERROR, "level: no bundle name for hero %d", hero); return -1; }
    plat_crumb("level load: begun");
    lv_load_t0 = plat_ticks_us();
    load_marks_reset();
    hd_textures_choose(fe_settings.textures);     /* (the options' row: from this level on) */
    {   /* its sharper textures read whole on another core meanwhile */
        const char *b = strrchr(lv_name, '/') ? strrchr(lv_name, '/') + 1 : lv_name;
        char base[16];
        size_t k = 0;
        for (; b[k] && b[k] != '.' && k + 1 < sizeof base; k++) base[k] = (char)tolower((unsigned char)b[k]);
        base[k] = 0;
        hd_textures_prefetch(base);
    }
    plat_crumb("level load: the file");
    lv_buf = plat_file_load(lv_name, &lv_size);
    load_mark("file");
    if (!lv_buf || bundle_open(&lv_bundle, lv_buf, lv_size) != 0) {
        plat_log(PLAT_LOG_ERROR, "level: %s cannot be read (copy the Xbox disc's Worlds folder to xbox/Worlds)", lv_name);
        if (lv_buf) { plat_free(lv_buf); lv_buf = NULL; }
        return -1;
    }
    int snd = load_sound(fe_level_names[mf]);   /* (first: the level's first scripts already play) */
    load_mark("sound");
    pfxdraw_gl_hook_lights();       /* (first: the level's torches are lit as it starts) */
    if (level_start(&lv_bundle) != 0) {
        plat_log(PLAT_LOG_ERROR, "level: %s did not start", lv_name);
        plat_free(lv_buf); lv_buf = NULL;
        return -1;
    }
    if (opt.autoplay && (!opt.until || lv_count + 1 < opt.until) && world.player && !(world.player->flags100 & 1u))
        cheats_activate(CHEAT_FX_INVULNERABLE);
    plat_sound_mute(opt.mute);
    if (level_view_trace) plat_log(PLAT_LOG_INFO, "level view step: the level started, its drawing next");
    const char *file = strrchr(lv_name, '/') ? strrchr(lv_name, '/') + 1 : lv_name;
    load_mark("level start");
    ps_buttons(mf);
    load_mark("PS2 buttons");
    if (level_view_load(lv_buf, lv_size, file) != 0) {
        plat_log(PLAT_LOG_ERROR, "level: %s cannot be drawn", lv_name);
        level_end();
        plat_free(lv_buf); lv_buf = NULL;
        return -1;
    }
    hd_textures_prefetch_free();
    load_screen_free(&lscr);
    lscr.screen = -1;
    double secs = (plat_ticks_us() - lv_load_t0) / 1e6;
    LevelHeapStats hs = level_heap_stats();
    lv_count++;
    lv_skipped = 0;
    plat_log(PLAT_LOG_INFO, "LEVEL %d: mission file %d %s, hero %d (%s), %d objects; sound %s; loaded in %.1f s, "
             "level heap %.1f MB", lv_count, mf, file, hero, world.player ? world.player->name : "NONE", world.count,
             snd == 0 ? "on" : "MISSING", secs, hs.bytes / 1048576.0);
    load_marks_log();
    {
        uint64_t rd, up, wt;
        int nt;
        gfx_gl_texture_times(&rd, &up, &wt, &nt);
        plat_log(PLAT_LOG_INFO, "LOAD TEXTURES: %d, the sharper ones read in %u ms, uploaded in %u ms (of it %u ms waiting for the GPU)", nt,
                 (unsigned)(rd / 1000), (unsigned)(up / 1000), (unsigned)(wt / 1000));
    }
    mem_log("with the level loaded");
    if (nfps < 64) {
        fps_cur = &fps_rec[nfps++];
        memset(win_ms, 0, sizeof win_ms);
        win_t = 0;
        win_frames = 0;
        win_shadow = win_pose = 0;
        memset(fps_cur, 0, sizeof *fps_cur);
        snprintf(fps_cur->name, sizeof fps_cur->name, "%s", fe_level_names[mf]);
        fps_cur->mf = mf;
        fps_cur->loads = secs;
        fps_cur->skin_us0 = chars_gl_skin_us;
        sec_t = 0;
        sec_frames = 0;
    }
    pacer_level();
    lv_state = LV_RUN;
    return 0;
}

static void keep_sound(void)
{
    static int was;
    if (!opt.keep_sound) return;
    snd_record(20);
    if (level_play.paused && !was) {
        char p[600];
        snprintf(p, sizeof p, "%s%ssound.wav", data_root, data_root[0] && data_root[strlen(data_root) - 1] != '/' ? "/" : "");
        plat_log(PLAT_LOG_INFO, "the last 20 s of sound: %s %s", p, snd_record_save(p) == 0 ? "written" : "NOT written");
    }
    was = level_play.paused;
}

static Obj *near_obj;
static float near_d;
static const Obj *near_to;
static void nearest(Obj *o, void *ctx)
{
    (void)ctx;
    float dx = o->pos.x - near_to->pos.x, dy = o->pos.y - near_to->pos.y, dz = o->pos.z - near_to->pos.z;
    float d = dx * dx + dy * dy + dz * dz;
    if (!near_obj || d < near_d) { near_obj = o; near_d = d; }
}
static void log_weapon(Obj *o, void *ctx)
{
    (void)ctx;
    near_obj = NULL;
    near_to = o;
    world_foreach(0x80000Eu, nearest, NULL);
    plat_log(PLAT_LOG_INFO, "WEAPON %s at %.1f %.1f %.1f (flags %02x %02x): nearest character %s, %.1f units away",
             o->name ? o->name : "?", o->pos.x, o->pos.y, o->pos.z, o->flags101, o->flags102,
             near_obj && near_obj->name ? near_obj->name : "-", near_obj ? sqrtf(near_d) : 0.0f);
}

static void log_hero(void)
{
    plat_crumb("a frame of the level");
    if (getenv("LOTR_FIND") && level_frames % 300 == 0) for (int t = 0; t < 32; t++) for (Obj *o = world.lists[t]; o; o = o->next)
        if (getenv("LOTR_FIND")[0] == '#' ? t == atoi(getenv("LOTR_FIND") + 1) : (getenv("LOTR_FIND")[0] == '@' ? (fabsf(o->pos.x - (float)atof(getenv("LOTR_FIND") + 1)) < 15 && fabsf(o->pos.y - (float)atof(strchr(getenv("LOTR_FIND"), ',') + 1)) < 15) : o->name[0] && strstr(o->name, getenv("LOTR_FIND")))) plat_log(PLAT_LOG_INFO, "FIND %s type %d at %.1f %.1f %.1f water %d %.1f flags114 %x health %d flags100 %x", o->name, t, o->pos.x, o->pos.y, o->pos.z, o->in_water, o->water_height, (unsigned)o->flags114, o->health, (unsigned)o->flags100);
    if (level_frames == 300) world_foreach(1u << OBJT_PROP2, log_weapon, NULL);
    Obj *h = world.player;
    if (!h) { plat_log(PLAT_LOG_INFO, "HERO frame %u: no hero", level_frames); return; }
    LevelViewStats s = level_view_stats();
    plat_log(PLAT_LOG_INFO, "HERO frame %u: at %.1f %.1f %.1f, health %d, experience %d, anim state %d anim %d, stick %.2f %.2f, "
             "buttons %05x; drawn: %d characters, %d weapons, %d projectiles, %d draws, %d particles; camera fov %.0f at %.1f %.1f %.1f looking at %.1f %.1f %.1f, sector %d (floor %d)",
             level_frames, h->pos.x, h->pos.y, h->pos.z, h->health, gcfg_mission_experience(gcfg_hero()), h->anim_state ? h->anim_state->state : -1,
             (h->anim_ctl && h->anim_ctl->fig) ? h->anim_ctl->fig->st[0].anim : -1, pad.axis[0], pad.axis[1],
             (unsigned)pad.held, s.chars, s.weapons, s.projectiles, s.draws, s.particles, s.fov,
             level_shown.pos[0], level_shown.pos[1], level_shown.pos[2], level_shown.target[0], level_shown.target[1], level_shown.target[2],
             level_shown.sector, camera_floor_sector_at(level_shown.pos));
    if (getenv("LOTR_LOG_CAM") && player_camera && player_camera->module) {
        const CamParams *q = &player_camera->module->p;
        plat_log(PLAT_LOG_INFO, "CAMERA module %s type %d: height %.2f lead %.2f fov %.1f radius %.2f follow %.2f - %.2f frame height %.2f fov for height %d",
                 player_camera->module == &cam_player_module ? "player" : cam_level_start_camera && player_camera->module == &cam_level_start_camera->module ? "start" : "other", player_camera->module->type, q->height, q->target_lead, q->fov, q->radius, q->min_follow, q->max_follow, q->frame_height, q->use_fov_for_height);
    }
}

/* the port's: B (circle) skips a cinematic that has taken the screen and the hero. It is run through, black and without its
   effects, so that everything it starts, moves and ends is done; then its speech stops. */
static int cine_skip;
static int skip_cinematic(int r)
{
    static uint32_t was;
    static int seen;
    uint32_t now = pad.held & FE_BIT(FE_BTN_B), pressed = now & ~was;
    was = now;
    int on = !bard_draw_player_hud() && !level_play.paused && !level_play.dead;
    static int test = -1;
    if (test < 0) test = getenv("LOTR_SKIP_CINEMATICS") ? atoi(getenv("LOTR_SKIP_CINEMATICS")) : 0;   /* (tests: after so many frames) */
    seen = on ? seen + 1 : 0;
    if (on && !r && !cine_skip && (pressed || (test && seen > test))) {
        cine_skip = 1;
        plat_log(PLAT_LOG_INFO, "cinematic skipped (frame %u)", level_frames);
    }
    if (!cine_skip) return r;
    LevelPad none;
    memset(&none, 0, sizeof none);
    none.connected = 1;
    uint64_t t0 = plat_ticks_us();
    sound_skipping = 1;
    while (!r && !bard_draw_player_hud() && !level_play.dead && plat_ticks_us() - t0 < 30000) r = level_frame(&none, 1000.0f / 30.0f);
    sound_skipping = 0;
    if (r || bard_draw_player_hud() || level_play.dead) {
        cine_skip = 0;
        music_stop_speech();
        plat_log(PLAT_LOG_INFO, "... over (frame %u)", level_frames);
    }
    return r;
}

/* a saved game's date: minute, hour, month, day, year - 2000 (fe_gl.c slot_text) */
static void save_clock(uint32_t t[2])
{
#ifdef __vita__
    SceDateTime d;
    if (sceRtcGetCurrentClockLocalTime(&d) < 0) return;
    int y = d.year, mo = d.month, da = d.day, h = d.hour, mi = d.minute;
#else
    time_t now = time(NULL);
    const struct tm *d = localtime(&now);
    if (!d) return;
    int y = d->tm_year + 1900, mo = d->tm_mon + 1, da = d->tm_mday, h = d->tm_hour, mi = d->tm_min;
#endif
    t[0] = (uint32_t)(mi | h << 8 | mo << 16 | da << 24);
    t[1] = (uint32_t)(y - 2000);
}

static int viewer_get(int who) { if (who < 0) viewer_gl_free(); return who < 0 ? 0 : viewer_gl_load(who); }
static void cheat_sound(int id) { if (fe_hooks.sfx) fe_hooks.sfx(id, 0.0f); }

static FpsRecord *fps_kept;        /* (while the shop or the options are open in a level) */
static int play_screen(int screen, int prev, const FeInput *in, int entering)
{
    (void)in;
    if (screen != FE_PLAY) {
        if (entering) plat_log(PLAT_LOG_WARN, "screen %d is not ported: back to the main menu", screen);
        return entering ? 0 : FE_MAIN_MENU;
    }
    if (entering) {
        if ((prev == FE_BUY || prev == FE_OPTIONS) && lv_kept && lv_state == LV_RUN) {   /* back from the pause menu's shop */
            fe_unload();
            lv_kept = 0;
            /* the menu had effects and HUD pictures of its own: the level's back as they were */
            pfx_machine_take_back();
            hud_gl_free_textures();
            hud_gl_load(lv_buf, lv_size);
            ps_buttons(gcfg_mission_file);
            fps_cur = fps_kept;
            return 0;
        }
        if (lv_state != LV_NONE) level_unload();
        level_begin_wait();
        return 0;
    }
    if (lv_state == LV_WAIT) {
        if (--lv_wait > 0) return 0;
        if (level_load() != 0) { lv_state = LV_NONE; return FE_MAIN_MENU; }
        return 0;
    }
    if (lv_state != LV_RUN) return 0;
    LevelPad lp = level_pad(pad.held);
    if (auto_now()) {
        memset(&lp, 0, sizeof lp);
        lp.connected = 1;
        autoplay_hero(&lp, level_frames);
        static long hold = -1;                           /* (tests: these pad buttons held instead, LOTR_HOLD=<hex>: 40 L, the bow;
                                                             LOTR_HOLD_EVERY=<frames>: pressed for a moment that often) */
        if (hold < 0) hold = getenv("LOTR_HOLD") ? strtol(getenv("LOTR_HOLD"), NULL, 16) : 0;
        static long tap = -1;                            /* (tests: LOTR_TAP=<hex>: these pressed for 4 frames every LOTR_HOLD_EVERY, with LOTR_HOLD held) */
        if (tap < 0) tap = getenv("LOTR_TAP") ? strtol(getenv("LOTR_TAP"), NULL, 16) : 0;
        if (hold && tap) lp = level_pad((uint32_t)hold | (getenv("LOTR_HOLD_EVERY") && level_frames % (unsigned)atoi(getenv("LOTR_HOLD_EVERY")) < 4 ? (uint32_t)tap : 0));
        else if (hold) lp = level_pad(getenv("LOTR_HOLD_EVERY") && level_frames % (unsigned)atoi(getenv("LOTR_HOLD_EVERY")) > 4 ? 0 : (uint32_t)hold);
        float st[4];                                     /* (tests: LOTR_STICKS=<left x>,<y>,<right x>,<y>,<from>,<to frame>) */
        unsigned from, to;
        if (getenv("LOTR_STICKS") && sscanf(getenv("LOTR_STICKS"), "%f,%f,%f,%f,%u,%u", st, st + 1, st + 2, st + 3, &from, &to) == 6 &&
            level_frames >= from && level_frames < to) memcpy(lp.axis, st, sizeof st);
        static int cheated = -1;                         /* (tests: these rows of the cheats' list used once a run, LOTR_CHEATS=<hex>) */
        if (cheated < 0 && getenv("LOTR_CHEATS") && bard_draw_player_hud() && level_frames > 60)
            for (int k = cheated = 0, m = (int)strtol(getenv("LOTR_CHEATS"), NULL, 16); k < CHEAT_ROWS; k++) if (m >> k & 1) {
                cheats_row_use(k, 1);
                plat_log(PLAT_LOG_INFO, "cheat: %s (%d)", cheats_row_name(k), cheats_row_on(k, 1));
            }
        for (const char *a = getenv("LOTR_AT"); a && world.player; a = strchr(a, ';') ? strchr(a, ';') + 1 : NULL) {
            float at[3];                                 /* (tests: LOTR_AT=<frame>,<x>,<y>,<z>;...: the hero kept there from then on; with LOTR_AT_ONCE only put there) */
            unsigned when;
            if (sscanf(a, "%u,%f,%f,%f", &when, at, at + 1, at + 2) == 4 && fps_cur && (getenv("LOTR_AT_ONCE") ? when == (unsigned)fps_cur->frames : when <= (unsigned)fps_cur->frames))
                obj_set_position(world.player, at[0], at[1], at[2]);
        }
        for (const char *a = getenv("LOTR_TRIGGER"); a && fps_cur; a = strchr(a, ';') ? strchr(a, ';') + 1 : NULL) {
            char name[64];                               /* (tests: LOTR_TRIGGER=<frame>,<object>;...: the object's OnTrigger(1) then) */
            unsigned when;
            if (sscanf(a, "%u,%63[^;]", &when, name) == 2 && when == (unsigned)fps_cur->frames && get_obj(name)) msg_trigger(get_obj(name), 1);
        }
        for (const char *a = getenv("LOTR_BREAK"); a && fps_cur; a = strchr(a, ';') ? strchr(a, ';') + 1 : NULL) {
            char name[64];                               /* (tests: LOTR_BREAK=<frame>,<object>;...: its health dealt to it then, as a blow that gets through) */
            unsigned when;
            Obj *o;
            if (sscanf(a, "%u,%63[^;]", &when, name) == 2 && when == (unsigned)fps_cur->frames && (o = get_obj(name)) != NULL) {
                o->flags100 &= (uint8_t)~1u;
                plat_log(PLAT_LOG_INFO, "BREAK %s: health %d -> %d", name, o->health, obj_apply_damage(o, o->health + 1, 0));
            }
        }
        for (const char *a = getenv("LOTR_CAM"); a; a = strchr(a, ';') ? strchr(a, ';') + 1 : NULL) {
            float v[7];                                  /* (tests: LOTR_CAM=<frame>,<place>,<target>,<fov>;...: seen from there from then on) */
            unsigned when;
            if (sscanf(a, "%u,%f,%f,%f,%f,%f,%f,%f", &when, v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6) == 8 && fps_cur && when <= (unsigned)fps_cur->frames)
                memcpy(level_view_from, v, sizeof v);
        }
        if (opt.level_seconds > 0 && fps_cur && fps_cur->secs >= opt.level_seconds && world_status == PLAY_GOING &&
            !level_play.dead && !lv_skipped) {
            plat_log(PLAT_LOG_INFO, "SKIP: %.0f s in the level: ended as EndMission(1) does (world_status = 1, won)",
                     fps_cur->secs);
            world_status = PLAY_WON;
            lv_skipped = 1;
        }
    }
    int r = skip_cinematic(level_frame(&lp, g_dt * 1000.0f));
    if (versus_match && versus_over && !r) { r = 1; level_play.next = FE_MAIN_MENU; }   /* (the match's last words were shown) */
    keep_sound();
    static unsigned every;              /* (tests: LOTR_LOG_EVERY=frames) */
    if (!every) { const char *e = getenv("LOTR_LOG_EVERY"); every = e && atoi(e) > 0 ? (unsigned)atoi(e) : 30; }
    if (opt.log_hero && level_frames % every == 0) log_hero();
    if (!r) return 0;
    int next = level_play.next;
    if (versus_match && next != FE_PLAY && next != FE_BUY && next != FE_OPTIONS) next = FE_MAIN_MENU;   /* (no results, no map) */
    plat_log(PLAT_LOG_INFO, "LEVEL %d over after %u frames (status %d%s), next screen %d", lv_count, level_frames,
             world_status, lv_skipped ? ", SKIP" : level_play.dead ? ", the hero died" : "", next);
    if (fps_cur) fps_line(fps_cur);
    if (world_status == PLAY_WON && (!lv_skipped || getenv("LOTR_TROPHIES")))   /* (LOTR_TROPHIES: the tests' skipped ones too) */
        trophies_level_won(gcfg_mission_file - 1, gcfg_hero(), gcfg_pre_mission_level(gcfg_hero()), gcfg_curr_level(gcfg_hero()));
    if (fps_cur && fps_cur->mf == 13 && !level_play.dead && world_status != PLAY_FAILED && world_status != PLAY_FAILED2) game_over = 1;
    level_end();
    if (next != FE_PLAY && next != FE_BUY && next != FE_OPTIONS) versus_leave();
    if (next == FE_BUY || next == FE_OPTIONS) {   /* the level stays (the original keeps it for these) */
        lv_kept = 1;
        fps_kept = fps_cur;
        fps_cur = NULL;
        pfx_machine_put_by();
        fe_load();
    } else level_unload();
    if (opt.max_levels > 0 && lv_count >= opt.max_levels) game_over = 2;
    return next;
}

/* a menu screen's state (automatic runs: logged when a screen has not changed for 30 s) */
static void dump_screen(void)
{
    FeGame *g = &fe_game;
    switch (g->screen) {
    case FE_MAIN_MENU:
        plat_log(PLAT_LOG_INFO, "  main menu: state %d item %d difficulty %d fade %d next %d", g->main_menu.state,
                 g->main_menu.item, g->main_menu.difficulty, g->main_menu.fade.state, g->main_menu.next);
        break;
    case FE_END_MISSION:
        plat_log(PLAT_LOG_INFO, "  results: step %d done %d choice %d dialog %d (choice %u) fade %d (%.2f) blocked %d next %d",
                 g->results.step, g->results.done, g->results.choice, g->results.dialog, g->results.yesno.current,
                 g->results.fade.state, (double)g->results.fade.value, g->results.blocked, g->results.next);
        break;
    case FE_BUY:
        plat_log(PLAT_LOG_INFO, "  shop: tab %d in_list %d focus %d dialog %d (choice %u) fade %d level-up %.2f %.2f next %d",
                 g->buy.tab, g->buy.in_list, g->buy.focus, g->buy.dialog, g->buy.yesno.current, g->buy.fade.state,
                 g->buy.level_up, g->buy.level_up2, g->buy.next);
        break;
    case FE_LEVEL_SELECT:
        plat_log(PLAT_LOG_INFO, "  map: step %d item %d mission %d character %d in_menu %d fade %d next %d",
                 g->level_select.step, g->level_select.item, g->level_select.mission, g->level_select.character,
                 g->level_select.in_menu, g->level_select.fade.state, g->level_select.next);
        break;
    default:
        plat_log(PLAT_LOG_INFO, "  screen %d", g->screen);
    }
}

/* ---- the frame -------------------------------------------------------------------------------- */

/* the One Ring of the main menu's bundle (its picture 8), read by itself: for the black screen while a level loads */
static unsigned ring_tex;
static void ring_load(void)
{
    static int tried;
    if (tried) return;
    tried = 1;
    PlatFile *f = plat_file_open("xbox/UI/mainmenu.BFF");
    uint32_t hd[2], n = 0, off = 0, end = 0;
    if (!f || plat_file_read(f, hd, 8) != 8 || (hd[0] & 0xff) != 9 || plat_file_seek(f, (long)hd[1]) || plat_file_read(f, &n, 4) != 4 || n > 4096) {
        if (f) plat_file_close(f);
        return;
    }
    uint32_t *e = malloc(n * 12u);
    if (e && plat_file_read(f, e, n * 12u) == n * 12u) {
        for (uint32_t i = 0; i < n; i++) if (e[3 * i] == 350 && e[3 * i + 2] == 8) off = e[3 * i + 1];
        end = hd[1];
        for (uint32_t i = 0; off && i < n; i++) if (e[3 * i + 1] > off && e[3 * i + 1] < end) end = e[3 * i + 1];
    }
    free(e);
    uint8_t *d = off && end > off && end - off < 1048576 ? malloc(end - off) : NULL;
    XbTexture t;
    if (d && !plat_file_seek(f, (long)off) && plat_file_read(f, d, end - off) == end - off && xbtex_parse(d, NULL, d + (end - off), &t) == 0)
        ring_tex = gfx_gl_texture_xbox(&t, NULL);
    free(d);
    plat_file_close(f);
}

static void draw_waiting(int w, int h)
{
    gfx_gl_begin_frame(w, h, 0, 0, 0);
    if (lscr.screen < 0) {      /* (reported: black, the Ring and "Now loading" at the bottom right, as on the PS2) */
        ring_load();
        screen2d_begin(w, h);
        const float sw = screen2d_width();
        if (ring_tex) screen2d_quad(ring_tex, sw - 96.0f, 392.0f, sw - 52.8f, 440.0f, 0, 0, 0.9f, 1, 0xffffffffu, 1);   /* (its right edge has a speck) */
        hud_gl_text(1, lang_word("Now loading"), sw - 360.0f, 400.0f, 250.0f, 32.0f, 2, 1, 0xff7ac2d8u, 1);
        screen2d_end();
        if (getenv("LOTR_SHOT_WAIT")) save_bmp("waiting");
    }
    if (lscr.screen >= 0) {
        screen2d_begin(w, h);
        screen2d_rect(0, 0, screen2d_width(), 480, 0, 0, 0, 255);
        load_screen_draw(&lscr);
        screen2d_end();
    }
}

static const char *find_root(int argc, char **argv)
{
#ifdef __vita__
    (void)argc; (void)argv;
    return PLAT_VITA_DATA_ROOT;
#else
    if (argc > 1 && argv[1][0] != '-') return argv[1];
    static const char *cand[] = { "disc", "../disc", "../../disc", "../../../disc", "../../../../disc",
                                  "../../../../../disc", NULL };
    for (int i = 0; cand[i]; i++) {
        char p[600];
        snprintf(p, sizeof p, "%s/xbox/default.xbe", cand[i]);
        FILE *f = fopen(p, "rb");
        if (f) { fclose(f); return cand[i]; }
    }
    return "disc";
#endif
}

#ifdef _WIN32
/* a crash on the PC: where (addresses within the program: addr2line -e lotr.exe 0x140000000 + them) */
static LONG WINAPI crash_report(EXCEPTION_POINTERS *e)
{
    CONTEXT c = *e->ContextRecord;
    char line[400];
    DWORD64 base = (DWORD64)(uintptr_t)GetModuleHandleA(NULL);
    int n = snprintf(line, sizeof line, "CRASH %08lx at", (unsigned long)e->ExceptionRecord->ExceptionCode);
    for (int i = 0; i < 16 && c.Rip && n < (int)sizeof line - 24; i++) {
        n += snprintf(line + n, sizeof line - (size_t)n, " %llx", (unsigned long long)(c.Rip - base));
        DWORD64 img, frame;
        void *h;
        RUNTIME_FUNCTION *f = RtlLookupFunctionEntry(c.Rip, &img, NULL);
        if (!f) { c.Rip = *(DWORD64 *)(uintptr_t)c.Rsp; c.Rsp += 8; continue; }
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, img, c.Rip, f, &c, &h, &frame, NULL);
    }
    plat_log(PLAT_LOG_ERROR, "%s", line);
    fflush(NULL);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash_report);
#endif
#ifdef __vita__
    scePowerSetArmClockFrequency(444);
    scePowerSetGpuClockFrequency(222);
    plat_set_data_root(PLAT_VITA_DATA_ROOT);
    plat_vita_log_open_as("game-log");
    {   /* the buses too: the one between the GPU and its memory starts at 111 (smoke over smoke is all memory) */
        int was[2] = { scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency() };
        int r[2] = { scePowerSetBusClockFrequency(222), scePowerSetGpuXbarClockFrequency(166) };
        plat_log(PLAT_LOG_INFO, "clocks: ARM %d, GPU %d, bus %d -> %d (0x%x), GPU bus %d -> %d (0x%x)", scePowerGetArmClockFrequency(),
                 scePowerGetGpuClockFrequency(), was[0], scePowerGetBusClockFrequency(), (unsigned)r[0], was[1],
                 scePowerGetGpuXbarClockFrequency(), (unsigned)r[1]);
    }
    plat_set_save_root("ux0:data/LOTR00002");
#else
    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef _WIN32
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_thread, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    CreateThread(NULL, 0, watcher, NULL, 0, NULL);
#endif
#endif
    const char *root = find_root(argc, argv);
    plat_set_data_root(root);
    plat_log(PLAT_LOG_INFO, "The Two Towers (port), built %s; data folder %s", BUILD_STAMP, plat_data_root());
    level_free_look = 1;
    options_file();
#ifndef __vita__
    {
        int first = argc > 1 && argv[1][0] != '-' ? 2 : 1;
        char *tok[64];
        int k = 0;
        for (int i = first; i < argc && k < 64; i++) tok[k++] = argv[i][0] == '-' ? argv[i] + 1 : argv[i];
        option(tok, k);
    rate_fix = !getenv("LOTR_XBOX_RATES");   /* (falls and blast damage by time, not by frames: blast.h) */
        static char saves[600];
        if (opt.saves[0]) snprintf(saves, sizeof saves, "%s", opt.saves);
        else snprintf(saves, sizeof saves, "%s/../lotr-saves", root);
        plat_set_save_root(saves);
        if (opt.ps2[0]) snprintf(ps2_root, sizeof ps2_root, "%s", opt.ps2);
        else snprintf(ps2_root, sizeof ps2_root, "%s/ps2/files", root);
    }
#else
    if (opt.saves[0]) plat_set_save_root(opt.saves);        /* (tests: the user's saves stay as they are) */
#endif
    snprintf(data_root, sizeof data_root, "%s", plat_data_root());
    plat_log(PLAT_LOG_INFO, "saved games in %s%s%s", plat_save_root(), opt.autoplay && !opt.until ? "; playing by itself (auto)" :
             opt.autoplay ? "; playing by itself up to a level (auto-start / auto-until), then the player" : "",
             opt.novideo ? "; no films" : "");
    if (vm_init(0x400000) != 0) { plat_log(PLAT_LOG_ERROR, "not enough memory for the game's memory"); return 1; }
    if (plat_video_init("The Two Towers", 960, 544) != 0) { plat_log(PLAT_LOG_ERROR, "no window / OpenGL"); return 1; }
    plat_log(PLAT_LOG_INFO, "GL: %s", gfx_gl_describe());

    /* the game's own tables from the user's Default.xbe: the platform's (menus, HUD layouts,
       loading screens, the controller configurations), the cheat codes and the HUD's layout */
    if (!gt_load()) plat_log(PLAT_LOG_ERROR, "no xbox/default.xbe: the game cannot run without it");
    if (ps2_root[0]) plat_set_data_root(ps2_root);
    gt_load_ps2();
    if (ps2_root[0]) plat_set_data_root(data_root);
    {
        size_t n = 0;
        uint8_t *x = plat_file_load("xbox/default.xbe", &n);
        if (x) { cheats_load_xbe(x, n); hud_load_layout_xbe(x, n); music_load_timing_xbe(x, n); sound_load_echoes_xbe(x, n); plat_free(x); }
    }
    {   /* the fonts, the dialog pictures and the strings (Xbox startup.BFF, kept: the strings stay
           in it), the PS2 strings (they name the DualShock's buttons: the Vita's) */
        size_t n = 0;
        startup_bff = plat_file_load("xbox/UI/startup.BFF", &n);
        startup_size = n;
        ps_round_buttons();
        int got = startup_bff ? hud_gl_load(startup_bff, n) + hud_gl_load_ui(startup_bff, n) : 0;
        if (startup_bff) hud_strings_find_xbox(startup_bff, n);
        ps2_strings = load_ps2("UI/STARTUP.BFF", &n);
        if (ps2_strings && hud_strings_find(ps2_strings, n) != 0) { plat_free(ps2_strings); ps2_strings = NULL; }
        plat_log(PLAT_LOG_INFO, "fonts and strings: %d from xbox/UI/startup.BFF%s; PS2 strings %s", got,
                 startup_bff ? "" : " (MISSING)", ps2_strings ? "found" : "missing (UI/STARTUP.BFF)");
    }
    gcfg_construct();
    cheats_menu = 1;
    cheat_hooks.sfx = cheat_sound;
    fe_hooks.versus_start = fe_versus_start;
    fe_hooks.coop_set = fe_coop_set;
    fe_versus.cast = guest_count();
    fe_hooks.viewer_count = viewer_gl_count;
    fe_hooks.viewer_load = viewer_get;
    fe_hooks.viewer_length = viewer_gl_length;
    survival_load = survival_file_load;
    survival_save = survival_file_save;
    fe_hooks.clock = save_clock;
    fe_hooks.draw = fe_gl_hook;
    fe_hooks.credits_scroll = fe_gl_credits_scroll;
    fe_hooks.help = fe_gl_help;
    fe_hooks.anim = fe_gl_anim;
    fe_hooks.particle = fe_gl_particle;
    fe_hooks.particle_on = fe_gl_particle_on;
    fe_hooks.play_fmv = play_film;
    fe_hooks.sfx = fe_sfx;
    fe_hooks.sfx_playing = fe_sfx_playing;
    fe_hooks.sfx_stop = fe_sfx_stop;
    fe_hooks.hero_line = fe_hero_line;
    fe_hooks.music_pause = sound_fade_to_pause;
    fe_hooks.music_resume = fe_music_resume;
    fe_hooks.pad_of = pad_of;
    level_connect();
    hud_hooks.string = hud_string;
    level_film_hook = play_mid_film;
    fe_other = play_screen;
    pad_config();
    fps_shown_load();
    fe_title_languages = lang_find();
    fe_hooks.language = choose_language;
    settings_load();
    fe_load();
    fe_start(FE_STARTUP);
    plat_log(PLAT_LOG_INFO, "START: the start-up screens");
    versus_event = trophies_versus;
    if (getenv("LOTR_TROPHY_SETUP")) plat_trophy_unlock(-1);       /* (tests: the system takes the pack, nothing is earned) */
    trophies_versus_off = trophies_off = (opt.autoplay || opt.start_level >= 0) && !getenv("LOTR_TROPHIES");   /* (the tests mark levels won; LOTR_TROPHIES: on all the same) */
    if (opt.start_level >= 0 && opt.start_level < FE_MISSION_FILES) {   /* tests: straight into a level */
        gcfg_init_curr_game_data();
        for (int m = 0; m < opt.start_level; m++) gcfg_set_mission_complete((uint8_t)m, 1, 1);
        gcfg_set_mission_file(opt.start_level);
        if (getenv("LOTR_SURVIVAL")) { survival_begin(FE_MAIN_MENU); survival_test = (float)atof(getenv("LOTR_SURVIVAL")); }   /* (tests, with level 12) */
        if (getenv("LOTR_RESPAWN")) {                        /* (tests: from the level's checkpoint of that number) */
            RespawnData r = { { atoi(getenv("LOTR_RESPAWN")), 1000, 60 } };
            gcfg_set_respawn(&r);
        }
        if (opt.hero) gcfg_set_hero(opt.hero);
        if (getenv("LOTR_EXTRA")) extra_wanted = atoi(getenv("LOTR_EXTRA"));
        if (extra_wanted >= 0) { gcfg_set_hero(4); heroes_switch(extra_wanted); }
        if (getenv("LOTR_DIFFICULTY")) gcfg_set_difficulty_choice(atoi(getenv("LOTR_DIFFICULTY")));   /* (tests: 0 - 2, 3 Impossible) */
        plat_log(PLAT_LOG_INFO, "START: straight into mission file %d (option level)", opt.start_level);
        fe_start(FE_PLAY);
    }

    if (select_wanted && opt.start_level < 0) {
        gcfg_init_curr_game_data();
        gcfg_max_curr_game_data();
        heroes_forced = 1;
        ls_orthanc_cheat = 1;
        trophies_off = 1;
        if (shop_wanted) {
            gcfg_set_hero(4);
            if (extra_wanted >= 0) { heroes_switch(extra_wanted); gcfg_set_hero(4); }
            fe_start(FE_BUY);
        } else fe_start(FE_LEVEL_SELECT);
        fe_game.level_select.item = 5;
        plat_log(PLAT_LOG_INFO, "START: straight to the map, everything open (option select)");
    }

    uint64_t tlast = plat_ticks_us();
    int last_screen = fe_game.screen, frame = 0, logged_first_level = 0;
    for (;; frame++) {
#ifdef __vita__
        {   /* (a level, a film, the tests' own play: the system is not to dim and suspend; the menus: its own timer) */
            extern int plat_keep_awake;
            plat_keep_awake = fe_game.screen == FE_PLAY || auto_now() || getenv("LOTR_MENU_PRESS") || getenv("LOTR_AWAKE");
            if (getenv("LOTR_NO_AWAKE")) plat_keep_awake = 0;       /* (tests: as it was) */
        }
#endif
        plat_crumb("the pad");
        plat_poll_pad(&pad);
        plat_crumb("the pad read");
        if (pad.quit || game_over) break;
        {   /* (tests: LOTR_PRESS=<frame>:<pad buttons, hex>,...: held for 4 frames, counted from when the level runs) */
            static int at;
            const char *s = lv_state == LV_RUN || at ? getenv("LOTR_PRESS") : NULL;
            for (int f, n; s && sscanf(s, "%d:%*x%n", &f, &n) == 1; s = s[n] == ',' ? s + n + 1 : NULL)
                if (at >= f && at < f + 4) pad.held |= (uint32_t)strtoul(strchr(s, ':') + 1, NULL, 16);
            at += lv_state == LV_RUN || at;
            /* (tests: LOTR_MENU_PRESS, the same counted from the program's start: for the menus) */
            s = getenv("LOTR_MENU_PRESS");
            for (int f, n; s && sscanf(s, "%d:%*x%n", &f, &n) == 1; s = s[n] == ',' ? s + n + 1 : NULL)
                if (frame >= f && frame < f + 4) {
                    pad.held |= (uint32_t)strtoul(strchr(s, ':') + 1, NULL, 16);
                    if (frame == f) plat_log(PLAT_LOG_INFO, "menu press at frame %d: %lx", f, strtoul(strchr(s, ':') + 1, NULL, 16));
                }
        }
        if (opt.max_frames > 0 && frame >= opt.max_frames) break;
        uint64_t now = plat_ticks_us();
        double real_dt = (now - tlast) / 1e6;
        tlast = now;
        float dt = (float)real_dt;
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 0.001f) dt = 0.001f;
        static float fixed = -1.0f;                      /* (tests: the same steps in every run, LOTR_FIXED_STEP=<ms>, fractions too) */
        if (fixed < 0.0f) fixed = getenv("LOTR_FIXED_STEP") ? (float)atof(getenv("LOTR_FIXED_STEP")) : 0.0f;
        if (fixed > 0.0f) dt = fixed * 0.001f;
        g_dt = dt;
        int w, h;
        plat_video_drawable_size(&w, &h);
        if (fe_wait > 0) {   /* between a level and the front end: black frames, then its textures */
            present_black();
            if (--fe_wait == 0) fe_load();
            pad_prev = pad.held;
            continue;
        }
        uint32_t held = pad.held;
        int scr = fe_game.screen, drawn_level = 0;
        if (auto_now() && scr != FE_PLAY) held = auto_buttons = autoplay_menu(dt);
        FeInput in = fe_input(scr == FE_PLAY ? 0 : held, dt);
        fe_gl_help_held(scr != FE_PLAY && scr != FE_STARTUP && (held & FE_BIT(FE_BTN_D)) != 0);
        if (scr == FE_PLAY) { memset(&in, 0, sizeof in); in.connected = 1; in.dt = dt; }
        if (scr == FE_PLAY && lv_state == LV_RUN) fps_shown_button(held & ~pad_prev);
        fps_shown_keep();                   /* (the options' row too) */
        pad_keep();
        pad_prev = held;
        uint64_t tick0 = plat_ticks_us();
        plat_crumb(scr == FE_PLAY ? "the game's step (a level)" : "the game's step (a menu)");
        scr = fe_tick(&in);
        plat_crumb("the game's step done");
        double ms_game = (plat_ticks_us() - tick0) / 1000.0;
        fe_sound(scr, dt);
        plat_crumb("the menus' sound done");
        static double same_for;
        same_for = scr == last_screen && scr != FE_PLAY ? same_for + real_dt : 0;
        if (auto_now() && same_for > 30.0) {
            plat_log(PLAT_LOG_WARN, "the screen %d has not changed for 30 s:", scr);
            dump_screen();
            same_for = 0;
        }
        if (scr != last_screen) {
            if (last_screen == FE_OPTIONS || last_screen == FE_MAIN_MENU) settings_save();   /* (the main menu: a new game's Impossible) */
            trophies_check();             /* (a level's results kept, a game loaded) */
            plat_log(PLAT_LOG_INFO, "screen %d -> %d%s", last_screen, scr, scr == FE_PLAY ? " (a level)" : "");
            if (scr == FE_PLAY && !logged_first_level) logged_first_level = 1;
            if (scr == FE_CREDITS && auto_now()) game_over = 1;
            last_screen = scr;
        }
        /* a level kept for the shop / options that is left another way */
        if (lv_kept && scr != FE_PLAY && scr != FE_BUY && scr != FE_OPTIONS) {
            world_unload_level();
            level_unload();
        }
        if (scr == FE_PLAY && lv_state == LV_RUN && level_view_loaded()) {
            if (cine_skip) gfx_gl_begin_frame(w, h, 0, 0, 0);
            else { plat_crumb("drawing the level"); level_view_draw(w, h, level_play.paused ? dt : dt * level_clock_scale); plat_crumb("the level drawn"); }
            survival_draw(w, h);
            versus_draw(w, h);
            fps_counter_draw(w, h, real_dt);
            if (fps_cur && (fps_cur->frames == 89 || fps_cur->frames == 359 || fps_cur->frames == 3149)) {   /* (before the swap) */
                char nm[64];
                snprintf(nm, sizeof nm, "level%02d_%s_%s", lv_count, fps_cur->name, fps_cur->frames == 89 ? "a" : fps_cur->frames == 3149 ? "c" : "b");
                save_bmp(nm);
            }
            look_shots();
            uint64_t p0 = plat_ticks_us();
            plat_video_present();
            fps_frame(real_dt, ms_game, (plat_ticks_us() - p0) / 1000.0);
            static int busy = -1;           /* (tests: LOTR_BUSY=ms: every frame that much longer, from the run's 40th second to its 60th) */
            if (busy < 0) { const char *e = getenv("LOTR_BUSY"); busy = e ? atoi(e) : 0; }
            if (busy) {
                uint64_t b0 = plat_ticks_us();
                if (b0 > 40000000u && b0 < 60000000u) while (plat_ticks_us() - b0 < (uint64_t)busy * 1000u) {}
            }
            plat_crumb("pacing (a level)");
            if (!cine_skip) pace(pacer_frame(auto_now() ? 1 : fe_settings.frames, (uint32_t)(real_dt * 1e6)));     /* (the tests' own play: as fast as it goes) */
            drawn_level = 1;
        } else if (scr == FE_PLAY) draw_waiting(w, h);
        else if (fe_ready) {
            plat_crumb("drawing a menu");
            gfx_gl_begin_frame(w, h, 0, 0, 0);
            fe_gl_render(w, h, dt);
            plat_crumb("a menu drawn");
            static int menu_frames[16];
            if (scr >= 0 && scr < 16 && ++menu_frames[scr] == 100) {
                char nm[32];
                snprintf(nm, sizeof nm, "screen%02d", scr);
                save_bmp(nm);
            }
            static int menu_every = -1;                  /* (tests: LOTR_MENU_SHOT_EVERY=<frames>: the menus' pictures) */
            if (menu_every < 0) menu_every = getenv("LOTR_MENU_SHOT_EVERY") ? atoi(getenv("LOTR_MENU_SHOT_EVERY")) : 0;
            if (menu_every > 0 && frame % menu_every == 0) {
                char nm[32];
                snprintf(nm, sizeof nm, "menu_%05d", frame);
                save_bmp(nm);
            }
        } else {
            gfx_gl_begin_frame(w, h, 0, 0, 0);
            if (!fe_wait) fe_wait = 30;
        }
        if (!drawn_level) { plat_crumb("pacing (a menu)"); pace(1); plat_video_present(); }
#if defined(_WIN32) && !defined(__vita__)
        frames_done++;
#endif
    }
    plat_log(PLAT_LOG_INFO, "the game ends after %d frames (%s)", frame,
             game_over == 1 ? "the last level is over" : game_over == 2 ? "the level count was reached" :
             pad.quit ? "the window was closed" : "the frame count was reached");
    plat_log(PLAT_LOG_INFO, "FPS SUMMARY (%d levels):", nfps);
    for (int i = 0; i < nfps; i++) fps_line(&fps_rec[i]);
    plat_log(PLAT_LOG_INFO, "ALL DONE");
#ifdef __vita__
    plat_vita_log_close();
    sceKernelExitProcess(0);
#else
    if (lv_state != LV_NONE) level_unload();
    plat_video_shutdown();
#endif
    return 0;
}
