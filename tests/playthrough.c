/* An automatic play-through on the PC: the whole game flow, headless, the way a player would go.
 *
 *   playthrough <data root> <empty folder for save files> [options]
 *   e.g. playthrough disc/xbox build/pt-saves -level-frames 9000 -hang 60
 *
 * It starts at the start-up screens (src/game/frontend, ClGame::tick = fe_tick), reaches the
 * main menu, chooses New Game and Normal, and plays each level through the real level loop
 * (src/game/level.c: level_start / level_frame / level_end, reached through fe_other as
 * ClGame's Play screen) in the game's own order, then the results screen, the shop, the map,
 * the character select (Aragorn) and the next level, until the last level (mission file 13,
 * 21ORTH2) is over.
 *
 * Nothing is drawn (no window, no sound output): the front end's hooks are left empty, so the
 * screens run their logic only. (LOTR_HIDDEN_WINDOW=1 is not needed: nothing opens one.)
 *
 * The player:
 *   - menus: a scripted pad that presses one button every 6 frames (0.2 s: A every other frame
 *     would keep restarting the results screen's 0.1 s hurry, results_skip, so its count would
 *     never move) once a screen has faded in: Start on "press start", A on New Game / Normal /
 *     the map / Aragorn / "start?"; on the results and in the shop it goes to Continue and
 *     answers No to "save the game?". On the map it takes the place the map opens on, except
 *     after 20YARD1: Aragorn's Orthanc tower needs hero level 9, which a run of skipped levels
 *     never reaches, so it types the map's own Orthanc cheat (all four triggers + B) - logged
 *     as "CHEAT".
 *   - levels: the left stick forward, weaving slowly; a hard turn for 1 s when the hero has not
 *     moved for 3 s; a few quick attacks (PBTN_SPEED) every 2 s while the encounter has enemies.
 *     The cheat ClCheatCodes' invulnerability effect (cheats.c, CHEAT_FX_INVULNERABLE: the
 *     player actor's +0x110 bit 0) is turned on after each level is loaded (-no-cheat: off).
 *     The companions (type 2) get the same +0x110 bit 0 (a companion's death ends the mission).
 *     If the hero dies anyway, A on the death menu restarts the level.
 *   - SKIP: a level whose scripts have not ended the mission after -level-frames frames is
 *     ended by the test with what the script command EndMission(1) does (player_bindings.c
 *     b_end_mission: world_status = 1, "won"); the level loop then takes the game's own
 *     mission-end path (fe_play_frame -> play_level_over -> the results). Logged as "SKIP".
 *     -no-skip: never (the run then stops at the first level that does not end by itself).
 *
 * Logged: each level's start (mission file, bundle, hero, objects, load time, level heap) and end
 * (frames, how it ended, script errors, the script commands it called that are not ported, by
 * name from the .xbe), script errors as they happen (the first 10 per level), each screen
 * change. Stops with a clear message (and exit code) on:
 *   CRASH (4)   an exception or abort (the faulting offset and stack offsets for addr2line)
 *   HANG (3)    no frame finished for -hang seconds of real time (default 60)
 *   STUCK (5)   a menu screen took no step for 30000 frames (200 s of game time), or a level
 *               was restarted 3 times
 *   MEMORY (6)  the level heap not empty after leaving a level, the level heap grown more than
 *               -heap-mb MB (default 64) since the level was loaded, or the C heap grown more
 *               than -heap-mb MB from the first level's end to a later one
 * Exit 0 when the last level is over; 1 for a set-up error.
 *
 * Options:
 *   -level-frames N   frames before a level is ended by SKIP (default 9000 = 5 min of game time)
 *   -no-skip          never SKIP
 *   -finish           40 s into a level (and once no cut scene plays) the test sets off the last thing
 *                     the player has to earn - the message the boss's death or the last line crossed
 *                     sends (finish_object below) - and lets the level end by itself from there
 *   -strong N         the hero's blows take N times as much (the test adds the rest after each): the
 *                     scripted hero fights slower than a person does
 *   -seed N           other random numbers from the level's start (the same N, the same run)
 *   -way N            0-4: 1-4 make the hero prefer rooms he has not been in, more or less (another way through)
 *   -no-cheat         no invulnerability
 *   -first-start      no saved game in the save folder: the start-up goes straight into the
 *                     prologue, the way a first start does (default: one empty save is written
 *                     first, so the start-up goes to the main menu and New Game is chosen)
 *   -levels N         stop after N levels
 *   -from M           the first level is mission file M (0-13)
 *   -blind            the old hero: forward with a slow weave, no aim
 *   -fight            once a minute: the enemies up (and on 17TOP1's wall meter), who killed how many
 *                     since the last line, what the companions are doing
 *   -every N          a progress line every N frames in a level (default 1800 = 1 min)
 *   -hang S           the hang limit in seconds
 *   -events           every OnTrigger / OnCinematicEnd the level's objects run, with its frame
 *                     (how far a level's chain of triggers gets towards its end)
 *   -heap-mb M        the memory limit
 *   -sound F          the game's real sound, mixed (not played): 1600 samples a frame by the platform's mixer
 *                     (sound_mix.c); per level how loud it was, how often it went over and what mixing cost.
 *                     F = a WAV file for all of it, or - for none. (Without: every stream "plays" for 3 s.)
 *   -self-test WHAT   crash / hang / memory: cause that at frame 100 of the second level (to
 *                     see that the stop works: exit 4 / 3 / 6)
 */
#include "level.h"
#include "platform.h"
#include "bundle.h"
#include "player/player.h"
#include "script/lua.h"
#include "frontend/frontend.h"
#include "frontend/cheats.h"
#include "world/object.h"
#include "world/gamedata.h"
#include "world/level_heap.h"
#include "world/machine.h"
#include "world/encounter.h"
#include "world/prop.h"
#include "world/gameobj.h"
#include "world/spawner.h"
#include "bard/bard.h"
#include "hud/hud.h"
#include "world/music.h"
#include "world/sound.h"
#include "sound_mix.h"
#include "world/pathmap.h"
#include "world/triggers.h"
#include "world/brain.h"
#include "anim/figure.h"
#include "anim/controller.h"
#include "anim/animstate.h"

#include <ctype.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdarg.h>

#ifdef _WIN32
#include <malloc.h>
#include <windows.h>
#endif

#include "playthrough.h"
#include "char_follow.h"

/* ---- the output: whole lines to stdout, or to playthrough_out (the Vita app's log) ---- */
void (*playthrough_out)(const char *line);
static char out_line[1024];
static size_t out_len;
static int out_printf(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    for (const char *p = buf; *p; p++) {
        if (*p == '\n' || out_len + 1 >= sizeof out_line) {
            out_line[out_len] = 0;
            if (playthrough_out) playthrough_out(out_line);
            else { fputs(out_line, stdout); fputc('\n', stdout); }
            out_len = 0;
            if (*p == '\n') continue;
        }
        out_line[out_len++] = *p;
    }
    return n;
}
#define printf out_printf

/* ---- what the run is doing (also read by the crash handler and the hang watcher) ---- */
static volatile uint32_t progress;          /* frames finished in all */
static volatile int cur_screen = -1;
static volatile int cur_mf = -1;
static volatile uint32_t cur_level_frame;
static char cur_bundle[96] = "-";
static int hang_seconds = 60;

static const char *screen_name(int s)
{
    switch (s) {
    case FE_LEVEL_SELECT: return "map";
    case FE_CREDITS: return "credits";
    case FE_LOAD: return "load";
    case FE_MAIN_MENU: return "main menu";
    case FE_OPTIONS: return "options";
    case FE_PLAY: return "level";
    case FE_SAVE: return "save";
    case FE_STARTUP: return "start-up";
    case FE_END_MISSION: return "results";
    case FE_BUY: return "shop";
    case FE_STILLS: return "stills";
    }
    return "?";
}

static void where(FILE *f)
{
    printf("  while: screen %d (%s), mission file %d, level %s, level frame %u, %u frames in all\n",
           cur_screen, screen_name(cur_screen), cur_mf, cur_bundle, cur_level_frame, progress);
    fflush(f);
}

#ifdef _WIN32
static LONG WINAPI crashed(EXCEPTION_POINTERS *e)
{
    uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
    uintptr_t pc = (uintptr_t)e->ExceptionRecord->ExceptionAddress;
    printf("\nCRASH: exception %08lx at +0x%llx (addr2line -f -e playthrough.exe 0x%llx)\n",
           (unsigned long)e->ExceptionRecord->ExceptionCode, (unsigned long long)(pc - base),
           (unsigned long long)(pc - base + 0x140000000ull));
#ifdef _M_X64
    uintptr_t *sp = (uintptr_t *)e->ContextRecord->Rsp;
#elif defined(__x86_64__)
    uintptr_t *sp = (uintptr_t *)e->ContextRecord->Rsp;
#else
    uintptr_t *sp = (uintptr_t *)e->ContextRecord->Esp;
#endif
    int n = 0;
    for (int i = 0; i < 4096 && n < 16; i++) {
        uintptr_t v = sp[i];
        if (v > base && v < base + 0x1000000) { printf("  stack +0x%llx\n", (unsigned long long)(v - base)); n++; }
    }
    where(stdout);
    fflush(stdout);
    _Exit(4);
    return EXCEPTION_EXECUTE_HANDLER;
}

static HANDLE main_thread;
/* where the game's thread is, when it hangs */
static void hang_place(void)
{
#if defined(__x86_64__) || defined(_M_X64)
    uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
    CONTEXT c;
    c.ContextFlags = CONTEXT_CONTROL;
    if (!main_thread || SuspendThread(main_thread) == (DWORD)-1) return;
    if (GetThreadContext(main_thread, &c)) {
        printf("  at 0x%llx (addr2line -f -e playthrough.exe), then", (unsigned long long)(c.Rip - base + 0x140000000ull));
        uintptr_t *sp = (uintptr_t *)c.Rsp;
        for (int i = 0, k = 0; i < 1024 && k < 24; i++)
            if (sp[i] > base && sp[i] < base + 0x1000000) { printf(" 0x%llx", (unsigned long long)(sp[i] - base + 0x140000000ull)); k++; }
        printf("\n");
    }
    ResumeThread(main_thread);
#endif
}

static DWORD WINAPI watcher(LPVOID arg)
{
    (void)arg;
    uint32_t last = progress;
    int still = 0;
    for (;;) {
        Sleep(1000);
        if (progress != last) { last = progress; still = 0; continue; }
        if (++still >= hang_seconds) {
            printf("\nHANG: no frame finished for %d seconds\n", hang_seconds);
            where(stdout);
            hang_place();
            fflush(stdout);
            _Exit(3);
        }
    }
    return 0;
}
#endif

static void aborted(int sig)
{
    printf("\nCRASH: signal %d (abort: an allocation failed or an assertion)\n", sig);
    where(stdout);
    _Exit(4);
}

/* the C heap's bytes in use (every malloc of the program); 0 where it cannot be counted */
static double heap_mb(void)
{
#ifdef _WIN32
    _HEAPINFO hi;
    hi._pentry = NULL;
    size_t used = 0;
    while (_heapwalk(&hi) == _HEAPOK)
        if (hi._useflag == _USEDENTRY) used += hi._size;
    return used / 1048576.0;
#else
    return 0.0;
#endif
}

/* ---- the script commands' names: the .xbe's table of 40-byte entries, the name of entry k at
 * file offset 0x172db1 + (k - 150) * 40 ---- */
static uint8_t *xbe;
static size_t xbe_len;
static const char *command_name(int k)
{
    static char buf[48];
    size_t o = 0x172db1u + (size_t)(k - 150) * 40u;
    if (!xbe || k < 0 || 0x172db1 + k * 40 < 150 * 40 || o + 40 > xbe_len) { snprintf(buf, sizeof buf, "#%d", k); return buf; }
    int n = 0;
    while (n < 39 && xbe[o + (size_t)n] >= 0x20 && xbe[o + (size_t)n] < 0x7f) n++;
    if (n == 0 || xbe[o + (size_t)n] != 0) { snprintf(buf, sizeof buf, "#%d", k); return buf; }
    snprintf(buf, sizeof buf, "%.*s", n, (const char *)xbe + o);
    return buf;
}

/* ---- options ---- */
static int level_limit = 9000, skip_on = 1, cheat_on = 1, every = 1800, max_levels = 0;
static double heap_limit = 64.0;
static const char *self_test;   /* -self-test crash | hang | memory: make that happen in level 2 */

/* ---- the run's record ---- */
typedef struct {
    int mf, hero;
    char bundle[96];
    uint32_t frames;
    int how;            /* 0 not over, 1 the scripts ended it, 2 SKIP, 3 died (restart), 4 failed */
    int status;         /* world_status at the end */
    int errors, reports;
    int missing_kinds;
    uint32_t missing_calls;
    double load_ms, heap_mb;
} LevelRecord;
static LevelRecord rec[64];
static int nrec;
static int failures;    /* the stop's exit code, 0 none */
static int game_over;   /* the last level is over */
static int restarts_here;

/* the current menu screen's state (for a STUCK message) */
static void dump_screen(void)
{
    FeGame *g = &fe_game;
    switch (g->screen) {
    case FE_MAIN_MENU:
        printf("  main menu: state %d item %d difficulty %d fade %d next %d\n", g->main_menu.state,
               g->main_menu.item, g->main_menu.difficulty, g->main_menu.fade.state, g->main_menu.next);
        break;
    case FE_END_MISSION:
        printf("  results: step %d done %d choice %d dialog %d (choice %u) fade %d blocked %d next %d\n",
               g->results.step, g->results.done, g->results.choice, g->results.dialog, g->results.yesno.current,
               g->results.fade.state, g->results.blocked, g->results.next);
        break;
    case FE_BUY:
        printf("  shop: tab %d in_list %d focus %d dialog %d (choice %u) fade %d level-up %.2f %.2f next %d\n",
               g->buy.tab, g->buy.in_list, g->buy.focus, g->buy.dialog, g->buy.yesno.current, g->buy.fade.state,
               g->buy.level_up, g->buy.level_up2, g->buy.next);
        break;
    case FE_LEVEL_SELECT:
        printf("  map: step %d item %d mission %d character %d in_menu %d fade %d next %d\n",
               g->level_select.step, g->level_select.item, g->level_select.mission, g->level_select.character,
               g->level_select.in_menu, g->level_select.fade.state, g->level_select.next);
        break;
    }
}

static void stop(int code, const char *what, const char *detail)
{
    printf("\n%s: %s\n", what, detail);
    where(stdout);
    dump_screen();
    failures = code;
}

/* ---- the level (ClGame's Play screen) ---- */
static uint8_t *level_data;
static Bundle level_bundle;
static LevelRecord *lv;
static int err_at_start, reports_at_start, errors_shown;
static size_t heap_at_load;
static int skipped;
static uint64_t load_t0;

static XbChars pose_chars;      /* the level's animation sets */
static int have_chars;
static void free_level_data(void)
{
    char_follow_reset();
    if (have_chars) xbchars_free(&pose_chars);
    have_chars = 0;
    if (level_data) { plat_free(level_data); level_data = NULL; }
}

static int finish_on, finished;   /* -finish */
static int from_mf = -1;        /* -from: the first level's mission file */
static void sound_level(int mf);   /* -sound */
static unsigned seed_no;        /* -seed N */
static int enter_level(void)
{
    if (from_mf >= 0) { gcfg_set_mission_file(from_mf); from_mf = -1; }
    int mf = gcfg_mission_file, hero = gcfg_hero();
    char base[64], name[96];
    snprintf(base, sizeof base, "%s", fe_level_bundle(mf));
    for (char *p = base; *p; p++) *p = *p == '\\' ? '/' : (char)tolower((unsigned char)*p);
    if (!strncmp(base, "worlds/", 7)) memcpy(base, "Worlds/", 7);
    if (!bundle_file_name(name, sizeof name, base, hero)) {
        stop(1, "SET-UP", "no bundle name for this hero");
        return -1;
    }
    cur_mf = mf;
    snprintf(cur_bundle, sizeof cur_bundle, "%s", name);
    cur_level_frame = 0;
    if (nrec >= 64) { stop(5, "STUCK", "more than 64 levels started"); return -1; }
    if (nrec > 0 && rec[nrec - 1].mf == mf && rec[nrec - 1].how >= 3) restarts_here++;
    else restarts_here = 0;
    if (restarts_here >= 3 && !skip_on) { stop(5, "STUCK", "the same level was restarted 3 times"); return -1; }
    lv = &rec[nrec++];
    memset(lv, 0, sizeof *lv);
    lv->mf = mf;
    lv->hero = hero;
    snprintf(lv->bundle, sizeof lv->bundle, "%s", name);
    size_t size = 0;
    free_level_data();
    sound_level(mf);
    load_t0 = plat_ticks_us();
    level_data = plat_file_load(name, &size);
    if (!level_data || bundle_open(&level_bundle, level_data, size) != 0) {
        stop(1, "SET-UP", "the level's bundle cannot be read");
        return -1;
    }
    have_chars = xbchars_load_bundle(&pose_chars, level_data, size) == 0;
    music_bank_ready(1);
    err_at_start = lua_err.count;
    reports_at_start = (int)script_error_reports;
    errors_shown = 0;
    skipped = finished = 0;
    if (level_start(&level_bundle) != 0) {
        stop(5, "STUCK", "level_start failed (the level cannot be loaded)");
        return -1;
    }
    lv->load_ms = (double)(plat_ticks_us() - load_t0) / 1000.0;
    if (seed_no) sf_rand_seed = seed_no * 0x9E3779B1u;
    LevelHeapStats hs = level_heap_stats();
    heap_at_load = hs.bytes;
    lv->heap_mb = hs.bytes / 1048576.0;
    if (cheat_on && world.player && !(world.player->flags100 & 1u)) cheats_activate(CHEAT_FX_INVULNERABLE);
    /* the companions too (type 2: Frodo on Weathertop and the like) - the same +0x110 bit 0 as the
     * cheat's; a test-only aid: the scripted pad does not defend them, and a companion's death
     * ends the mission (the fellowship death camera, then game over), as in the game */
    if (cheat_on)
        for (Obj *c = world.lists[2]; c; c = c->next) c->flags100 |= 1u;
    printf("LEVEL START %-2d mission file %d %s hero %d: %d objects, hero %s, loaded in %.0f ms, level heap %.1f MB%s\n",
           nrec, mf, name, hero, world.count, world.player ? world.player->name : "(NONE)", lv->load_ms,
           lv->heap_mb, world.player && (world.player->flags100 & 1u) ? ", invulnerable (cheat)" : "");
    if (!world.player) printf("  problem: the level has no hero\n");
    return 0;
}

static const char *how_name(int how)
{
    static const char *n[] = { "not over", "ended by its scripts", "SKIP (ended by the test)",
                               "the hero died", "mission failed" };
    return how >= 0 && how <= 4 ? n[how] : "?";
}

static void level_over_log(int next)
{
    lv->frames = level_frames;
    lv->status = world_status;
    lv->errors = lua_err.count - err_at_start;
    lv->reports = (int)script_error_reports - reports_at_start;
    lv->how = level_play.dead ? 3 : skipped ? 2 : (world_status == PLAY_FAILED || world_status == PLAY_FAILED2) ? 4 : 1;
    if (level_play.dead) lv->how = 3;
    int kinds = 0;
    uint32_t calls = 0;
    for (int i = 0; i < 512; i++) if (level_missing_calls[i]) { kinds++; calls += level_missing_calls[i]; }
    lv->missing_kinds = kinds;
    lv->missing_calls = calls;
    printf("LEVEL END   %-2d %s: %u frames (%.1f min of game time), %s, status %d, next screen %d (%s); "
           "script errors %d, ReportError %d\n",
           nrec, lv->bundle, lv->frames, lv->frames / 1800.0, how_name(lv->how), lv->status, next,
           screen_name(next), lv->errors, lv->reports);
    if (kinds) {
        printf("  script commands not ported (%d kinds, %u calls):", kinds, calls);
        int k = 0;
        for (int i = 0; i < 512; i++)
            if (level_missing_calls[i]) printf("%s %s x%u", k++ ? "," : "", command_name(i), level_missing_calls[i]);
        printf("\n");
    }
}

static char goal_text[96];
static int log_events;
static void on_event(Obj *o, int event, Msg *m);
static void log_progress(void)
{
    Obj *h = world.player;
    if (h)
        printf("  frame %6u: hero at %.1f %.1f %.1f hp %d anim state %d anim %d room %d, enemies %d, "
               "script errors %d, level heap %.1f MB; after %s\n",
               level_frames, h->pos.x, h->pos.y, h->pos.z, h->health, h->anim_state ? h->anim_state->state : -1,
               (h->anim_ctl && h->anim_ctl->fig) ? h->anim_ctl->fig->st[0].anim : -1, h->room, enc.nenemies,
               lua_err.count - err_at_start, level_heap_stats().bytes / 1048576.0, goal_text);
    else
        printf("  frame %6u: no hero, script errors %d\n", level_frames, lua_err.count - err_at_start);
}

/* ---- the hero's pad ----
 * He goes after the nearest living enemy he can walk to, else to the nearest trigger the hero sets
 * off (quads, boxes) that he has not been through, along the level's own path rooms: doors between
 * rooms, then the open cells of the room (a breadth-first search over its wall map). Near an enemy
 * he faces it and swings (quick and fierce in turn); with nobody to walk to he shoots. Not moving: he
 * swings at what is in the way; after 8 s a hard turn for 1 s, and after 20 s without coming nearer that goal is left alone for a minute.
 * -blind: the old player (forward with a slow weave). Only the pad is used. */
static int blind;
static float stuck_at[3];
static uint32_t stuck_since, turn_until;
static float turn_way = 1.0f;     /* (an angle) */
static uint32_t stuck_times;
static const void *goal;
static uint32_t goal_since;
static float goal_best;
static struct { const void *o; uint32_t until, times; } leave[256];
static int nleave;
static uint32_t seen_rooms;
static int way_no;                /* -way N */
static const float way_factor[5] = { 1.0f, 1.0f, 0.6f, 0.15f, 0.3f };

static int left_alone(const void *o, uint32_t f)
{
    for (int i = 0; i < nleave; i++) if (leave[i].o == o && f < leave[i].until) return 1;
    return 0;
}

static void leave_alone(const void *o, uint32_t f, uint32_t frames)
{
    /* (each time longer: what cannot be reached is not tried over and over) */
    for (int i = 0; i < nleave; i++) if (leave[i].o == o) { leave[i].until = f + frames * ++leave[i].times; return; }
    int i = nleave < 256 ? nleave++ : (int)(f % 256);
    leave[i].o = o;
    leave[i].until = f + frames;
    leave[i].times = 1;
}

static int by_wall(const PathRoom *r, unsigned t)
{
    for (int k = 0; k < 4; k++) {
        if (room_weight(r, t, k, 0) >= 2) return 1;
        unsigned u = room_move(r, k, t);
        if (u != PM_NO_TILE && room_weight(r, u, (k + 2) & 3, 0) >= 2) return 1;
    }
    return 0;
}

static int clampi(int v, int hi) { return v < 0 ? 0 : v >= hi ? hi - 1 : v; }

/* the next point to walk to from a toward b; 0 = no way */
static int next_point(const float a[4], const float b[4], float out[4])
{
    /* (from the hero, so his own room counts: rooms overlap at their doors) */
    int ra = pathmap_which_room(&pathmap, a), rb = pathmap_which_room(&pathmap, b);
    const PathRoom *own = world.player && world.player->room >= 0 ? pathmap_get_room(&pathmap, world.player->room) : NULL;
    if (own && room_point_in(own, a)) ra = world.player->room;
    memcpy(out, b, 16);
    if (ra < 0) return 1;                       /* off the map: straight on */
    const PathRoom *r = pathmap_get_room(&pathmap, ra);
    float to[4];
    memcpy(to, b, 16);
    if (rb >= 0 && rb != ra) {                  /* through a door of this room */
        const RouteEntry *best = NULL;
        for (const RouteEntry *e = pathmap.route[ra][rb]; e; e = e->next)
            if (!best || e->distance < best->distance) best = e;
        if (!best || best->link < 0 || best->link >= 8) return 0;
        int di = r->link_door[best->link];
        if (di < 0 || di >= pathmap.doors || !pathmap.door[di]) return 0;
        const PathDoor *d = pathmap.door[di];
        for (int k = 0; k < 3; k++) to[k] = (d->p0[k] + d->p1[k]) * 0.5f;
        float s = d->room_back == ra ? 4.0f : -4.0f, dx = to[0] - a[0], dy = to[1] - a[1];
        if (dx * dx + dy * dy < 16.0f) {        /* at the door: to its other side */
            out[0] = to[0] + d->normal[0] * s;
            out[1] = to[1] + d->normal[1] * s;
            out[2] = to[2];
            return 1;
        }
    }
    int cs = r->cell_size, n = r->cols * r->rows;
    if (!cs || n <= 0 || n >= 0xffff) { memcpy(out, to, 16); return 1; }
    static int8_t from_dir[0x10000];
    static uint16_t queue[0x10000], way[0x10000];
    int ax = clampi((int)((a[0] - r->box_min[0]) / cs), r->cols), ay = clampi((int)((a[1] - r->box_min[1]) / cs), r->rows);
    int bx = clampi((int)((to[0] - r->box_min[0]) / cs), r->cols), by = clampi((int)((to[1] - r->box_min[1]) / cs), r->rows);
    int s = ay * r->cols + ax, g = by * r->cols + bx;
    int wide = 1;                               /* first only over cells that touch no wall */
    int qh, qt, near_t;
    long near_d;
again:
    memset(from_dir, -1, (size_t)n);
    qh = qt = 0;
    near_t = s;
    near_d = 0x7fffffff;
    from_dir[s] = 4;
    queue[qt++] = (uint16_t)s;
    while (qh < qt) {
        int t = queue[qh++], tx = t % r->cols, ty = t / r->cols;
        long d = (long)(tx - bx) * (tx - bx) + (long)(ty - by) * (ty - by);
        if (d < near_d) { near_d = d; near_t = t; }
        if (t == g) break;
        for (int k = 0; k < 4; k++) {
            unsigned u = room_move(r, k, (unsigned)t);
            if (u == PM_NO_TILE || (int)u >= n || from_dir[u] >= 0) continue;
            if (room_weight(r, (unsigned)t, k, 0) >= 2) continue;
            if (wide && (int)u != g && by_wall(r, u) && !by_wall(r, (unsigned)t)) continue;
            from_dir[u] = (int8_t)k;
            queue[qt++] = (uint16_t)u;
        }
    }
    if (from_dir[g] < 0 && wide) { wide = 0; goto again; }
    if (from_dir[g] < 0) {                      /* as near as the floor goes */
        if (near_d > 9) return 0;
        g = near_t;
    }
    int len = 0;                                /* the way back: way[0] the goal's cell */
    for (int t = g; t != s && len < n;) {
        way[len++] = (uint16_t)t;
        t = (int)room_move(r, (from_dir[t] + 2) & 3, (unsigned)t);
    }
    if (len <= 1) { memcpy(out, to, 16); return 1; }
    /* the farthest cell in a clear line, at most 4 on */
    float al[4] = { a[0] - r->box_min[0], a[1] - r->box_min[1], 0, 1 };
    int pick = len - 2;
    for (int i = len - 1; i >= 0 && i >= len - 4; i--) {
        if (!room_clear_to_tile(r, al, way[i], 0)) break;
        pick = i;
    }
    out[0] = r->box_min[0] + (float)(cs * (way[pick] % r->cols) + cs / 2);
    out[1] = r->box_min[1] + (float)(cs * (way[pick] / r->cols) + cs / 2);
    out[2] = a[2];
    return 1;
}

static int obj_on(const Obj *o) { return (o->flags101 & 0x10) && (o->flags101 & 0x40); }

/* OnObjectEnter (event 0x0d) of a trigger: he has been through it the way that counts */
static int goal_phase;          /* a quad: 0 to its front side, 1 through it */
static void on_event(Obj *o, int event, Msg *m)
{
    if (event == 0xd && m->sender == world.player) leave_alone(o, level_frames, 100000);
    if (log_events && event == 0) printf("  event %6u: %s OnTrigger %d\n", level_frames, o->name, m->i0c);
    if (log_events && event == 0x10) printf("  event %6u: %s OnCinematicEnd\n", level_frames, o->name);
    if (log_events && event == 0xd) printf("  event %6u: %s OnObjectEnter %s\n", level_frames, o->name, m->sender ? m->sender->name : "-");
}

/* the stick toward w as the camera sees it */
static void stick_to(LevelPad *p, const float a[4], const float w[4], float amount)
{
    float dx = w[0] - a[0], dy = w[1] - a[1], l = sqrtf(dx * dx + dy * dy);
    float vx = level_camera.target[0] - level_camera.pos[0], vy = level_camera.target[1] - level_camera.pos[1];
    /* after a camera cut the stick keeps its meaning (ClPlayer's last camera heading) for a while */
    static float kept[2];
    if (player_state.use_last_camera_heading) { vx = kept[0]; vy = kept[1]; }
    else { kept[0] = vx; kept[1] = vy; }
    float vl = sqrtf(vx * vx + vy * vy);
    if (l > 0.01f && vl > 0.01f) {
        p->axis[1] = amount * (dx * vx + dy * vy) / (l * vl);
        p->axis[0] = amount * (dx * vy - dy * vx) / (l * vl);
    }
}

static void seek(LevelPad *p, const Obj *h, uint32_t f)
{
    float a[4] = { h->pos.x, h->pos.y, h->pos.z, 1 }, to[4] = { 0, 0, 0, 1 }, w[4], best = 1e30f;
    const void *pick = NULL;
    const Obj *foe = NULL, *ladder = NULL;
    const TriggerElem *el = NULL;
    /* 18hole1's catapults: once they are there they come before everything */
    static const char *const catapult[3] = { "propObj2", "propObj3", "propObj4" };
    const Obj *thing = NULL;                    /* a thing to break */
    for (int i = 0; i < 3 && lv && lv->mf == 10; i++) {
        const Obj *q = get_obj(catapult[i]);
        if (!q || !obj_on(q) || q->health <= 0 || q->flags100 & 1) continue;
        float b[4] = { q->pos.x, q->pos.y, q->pos.z, 1 }, dx = b[0] - a[0], dy = b[1] - a[1], d = sqrtf(dx * dx + dy * dy);
        if (d < best && next_point(a, b, w)) { best = d; thing = pick = foe = q; memcpy(to, b, 16); }
    }
    /* 16rohan2's first house: three villagers burn behind a fallen beam until it is broken */
    static const char *const burning[3] = { "villagerObj8", "villagerFemaleObj6", "villagerFemaleObj7" };
    for (int i = 0; i < 3 && lv && lv->mf == 6 && !pick; i++) {
        const Obj *v = get_obj(burning[i]), *q = get_obj("bar_propObj19");
        if (!v || !obj_on(v) || v->health <= 0 || !q || !obj_on(q) || q->health <= 0) continue;
        float b[4] = { q->pos.x, q->pos.y, q->pos.z, 1 }, dx = b[0] - a[0], dy = b[1] - a[1];
        if (next_point(a, b, w)) { best = sqrtf(dx * dx + dy * dy); thing = pick = foe = q; memcpy(to, b, 16); }
    }
    /* its last courtyard (rooms 14 on): the fight before any marker, and the roof that holds the old man in the
       fire broken when the fight is nearly over or he is weak (freed early, others come out and are killed) */
    const int last = lv && lv->mf == 6 && h->room >= 14 && h->room <= 16;
    if (last && !pick) {
        const Obj *v = get_obj("VM1"), *q = get_obj("cine_roof");
        int up = 0;
        for (Obj *o = world.lists[OBJT_ACTOR3]; o; o = o->next)
            if (obj_on(o) && o->health > 0 && !o->in_pool && fabsf(o->pos.z - a[2]) < 8.0f) up++;
        if (v && q && obj_on(v) && v->health > 0 && obj_on(q) && q->health > 0 && (up < 2 || v->health < 35)) {
            float b[4] = { q->pos.x, q->pos.y, q->pos.z, 1 }, dx = b[0] - a[0], dy = b[1] - a[1];
            if (next_point(a, b, w)) { best = sqrtf(dx * dx + dy * dy); thing = pick = foe = q; memcpy(to, b, 16); }
        }
    }
    /* the gate (18hole1) / the barricade (20yard1) is what is lost: those nearest to it first, then back */
    static const char *const guard[14] = { [10] = "propObj1", [11] = "Barricade" };
    const Obj *home = lv && lv->mf >= 0 && lv->mf < 14 && guard[lv->mf] ? get_obj(guard[lv->mf]) : NULL;
    if (home && obj_on(home) && !pick) {
        for (Obj *o = world.lists[OBJT_ACTOR3]; o; o = o->next) {
            if (!obj_on(o) || o->health <= 0 || o->in_pool || left_alone(o, f)) continue;
            float b[4] = { o->pos.x, o->pos.y, o->pos.z, 1 }, dx = b[0] - home->pos.x, dy = b[1] - home->pos.y;
            float ex = b[0] - a[0], ey = b[1] - a[1], d = sqrtf(dx * dx + dy * dy) + 0.5f * sqrtf(ex * ex + ey * ey);
            if (strstr(o->name, "omber")) d *= 0.1f;          /* the bombs do most of it */
            if (o == goal) d *= 0.7f;
            if (d < best && next_point(a, b, w)) { best = d; pick = foe = o; memcpy(to, b, 16); }
        }
        if (foe) best = sqrtf((foe->pos.x - a[0]) * (foe->pos.x - a[0]) + (foe->pos.y - a[1]) * (foe->pos.y - a[1]));
    }
    int many = 0;                               /* (with many of them up here the fight comes first; on 17top1's
                                                   wall the ladders early: what keeps the orcs under the meter) */
    const int wall = lv && lv->mf == 9;
    for (Obj *o = world.lists[OBJT_ACTOR3]; o; o = o->next)
        if (obj_on(o) && o->health > 0 && !o->in_pool && fabsf(o->pos.z - a[2]) < 8.0f) many++;
    for (Obj *o = many < (wall ? 10 : 5) && !pick ? world.lists[OBJT_SIEGE_LADDER] : NULL; o; o = o->next) {   /* a ladder that stands: its top, to kick it */
        if (!obj_on(o) || !o->spawner || left_alone(o, f) || fabsf(o->rot.x) > 0.3f) continue;
        float b[4] = { o->spawner->end[0], o->spawner->end[1], a[2], 1 }, dx = b[0] - a[0], dy = b[1] - a[1];
        float d = sqrtf(dx * dx + dy * dy);
        if (fabsf(o->spawner->end[2] - a[2]) > 8.0f) continue;
        if (o == goal) d *= 0.7f;
        if (d < best && (next_point(a, b, w) || d < 8.0f)) { best = d; pick = foe = ladder = o; memcpy(to, b, 16); }
    }
    /* the Watcher (02gate2): block an arm's blow, hit the stunned arm (anim state 14), then he comes up
     * (states 2-5) and can be shot - the rules of its anim machines */
    const Obj *eye = get_obj("WatcherObj");
    if (eye && obj_on(eye) && eye->health > 0 && eye->anim_state && eye->anim_state->state) {
        const Obj *arm = NULL;
        int stunned = 0, up = eye->anim_state->state >= 2 && eye->anim_state->state <= 5;
        float ad = 1e9f;
        for (Obj *o = world.lists[OBJT_ACTOR3]; o; o = o->next) {
            if (!obj_on(o) || strncmp(o->name, "Tentacle", 8) || !o->anim_state) continue;
            int st = o->anim_state->state == 14;
            float dx = o->pos.x - a[0], dy = o->pos.y - a[1], d = sqrtf(dx * dx + dy * dy);
            if (st < stunned || (st == stunned && d >= ad)) continue;
            stunned = st; ad = d; arm = o;
        }
        const Obj *t = up ? eye : arm;
        if (t) {
            float b[4] = { t->pos.x, t->pos.y, t->pos.z, 1 };
            snprintf(goal_text, sizeof goal_text, "the Watcher's fight: %s %.0f away%s", t->name, t == arm ? ad : 0.0f, up ? " up" : stunned ? " stunned" : "");
            if (up) {
                p->buttons |= 1u << PBTN_SHOOT;
                if (f % 24 < 3) p->buttons |= 1u << PBTN_SPEED;
                stick_to(p, a, b, 0.3f);
            } else if (stunned) {
                stick_to(p, a, b, 1.0f);
                if (f % 12 < 3) p->buttons |= 1u << PBTN_SPEED;
            } else {
                if (ad > 18.0f) stick_to(p, a, b, 1.0f);
                else { stick_to(p, a, b, 0.1f); p->buttons |= 1u << PBTN_BLOCK; }
            }
            return;
        }
    }
    for (int pass = 0; pass < 3 && !pick; pass++) {
        if (pass == 1 && last && many) continue;
        if (pass != 1) {                        /* an enemy close by; later any */
            for (Obj *o = world.lists[OBJT_ACTOR3]; o; o = o->next) {
                if (!obj_on(o) || o->health <= 0 || o->in_pool || left_alone(o, f)) continue;
                float b[4] = { o->pos.x, o->pos.y, o->pos.z, 1 }, dx = b[0] - a[0], dy = b[1] - a[1];
                float d = sqrtf(dx * dx + dy * dy) + 3.0f * fabsf(b[2] - a[2]);
                /* 16rohan2: one that is after a villager (type 1; companions are too) comes first, from further away */
                int prey = lv && lv->mf == 6 && o->brain && o->brain->target && o->brain->target->type == 1;
                if (pass == 0 && !last && d > (prey ? 60.0f : 12.0f)) continue;
                if (prey) d *= 0.2f;
                if (o == goal) d *= 0.7f;
                if (d < best && next_point(a, b, w)) { best = d; pick = foe = o; memcpy(to, b, 16); }
            }
            continue;
        }
        for (int i = 0; i < trigger_manager.nactive; i++) {
            const TriggerElem *e = &trigger_manager.elem[trigger_manager.active[i]];
            const TriggerObj *t = e->trig;
            if (!t || !(t->mask & 2) || !obj_on(&t->obj) || left_alone(t, f)) continue;
            float b[4] = { e->centre[0], e->centre[1], e->centre[2], 1 }, dx = b[0] - a[0], dy = b[1] - a[1];
            int br = pathmap_which_room(&pathmap, b);       /* (on its own floor; else on his) */
            if (br < 0 || !way_no) { b[2] = a[2]; br = pathmap_which_room(&pathmap, b); }
            float d = sqrtf(dx * dx + dy * dy) + 2.0f * fabsf(b[2] - a[2]);
            if (way_no && br >= 0 && br < 32 && !(seen_rooms >> br & 1)) d *= way_factor[way_no];   /* where he has not been comes first */
            if (t == goal) d *= 0.1f;           /* once on the way there, there */
            if (d < best && next_point(a, b, w)) { best = d; pick = t; el = e; memcpy(to, b, 16); }
        }
    }
    /* nothing else: what the player may break (carts, gates ...) */
    for (Obj *o = world.lists[7]; o && !pick; o = NULL)
        for (Obj *q = o; q; q = q->next) {
            if (!obj_on(q) || q->health <= 0 || !is_prop(q) || !(((const Prop *)q)->who_can_hit & 2u) || left_alone(q, f)) continue;
            float b[4] = { q->pos.x, q->pos.y, q->pos.z, 1 }, dx = b[0] - a[0], dy = b[1] - a[1];
            float d = sqrtf(dx * dx + dy * dy);
            if (q == goal) d *= 0.1f;
            if (d < best && next_point(a, b, w)) { best = d; thing = q; memcpy(to, b, 16); }
        }
    if (thing) pick = foe = thing;
    if (pick != goal) { goal = pick; goal_since = f; goal_best = best; goal_phase = 0; }
    else if (best < goal_best - 2.0f) { goal_best = best; goal_since = f; }
    else if (goal && f - goal_since > (foe ? 1200u : 450u)) { leave_alone(goal, f, 1800); goal = NULL; }
    snprintf(goal_text, sizeof goal_text, "%s %.0f away (phase %d)", pick ? (foe ? foe->name : el->trig->obj.name) : "nobody",
             pick ? (double)best : 0.0, goal_phase);
    if (!pick) {                                /* nobody to walk to: shoot at who can be seen */
        const Obj *at = NULL;
        float d0 = 90.0f;
        for (Obj *o = world.lists[OBJT_ACTOR3]; o; o = o->next) {
            if (!obj_on(o) || o->health <= 0 || o->in_pool) continue;
            float dx = o->pos.x - a[0], dy = o->pos.y - a[1], d = sqrtf(dx * dx + dy * dy) - (o->max_health > 500 ? 60.0f : 0.0f);
            if (d < d0) { d0 = d; at = o; }
        }
        if (f % 300 < 280) p->buttons |= 1u << PBTN_SHOOT;
        if (f % 24 < 3) p->buttons |= 1u << PBTN_SPEED;
        if (!at) return;
        snprintf(goal_text, sizeof goal_text, "nobody, shoots at %s", at->name);
        w[0] = at->pos.x; w[1] = at->pos.y; w[2] = at->pos.z; w[3] = 1.0f;
        stick_to(p, a, w, 0.5f);
        return;
    }
    if (!foe && el->trig->shape == 0) {         /* a quad: from the front through it */
        float side = goal_phase ? -5.0f : 5.0f;
        float b[4] = { to[0] + el->plane[0][0] * side, to[1] + el->plane[0][1] * side, to[2], 1 };
        float dx = b[0] - a[0], dy = b[1] - a[1], d = sqrtf(dx * dx + dy * dy);
        if (!next_point(a, b, w)) { if (!goal_phase) goal_phase = 1; }
        else memcpy(to, b, 16);
        if (d < 3.0f) goal_phase ^= 1;
    }
    if (thing && lv && lv->mf == 10 && best > 10.0f && f - goal_since > 150) {       /* wreckage in the way: round it, from side to side */
        float an = (float)((f - goal_since) / 150) * 1.3f, rr = 18.0f + 4.0f * (float)((f - goal_since) / 900);
        float b[4] = { to[0] + cosf(an) * rr, to[1] + sinf(an) * rr, to[2], 1 }, t2[4];
        if ((f - goal_since) % 150 < 100 && next_point(a, b, t2)) memcpy(to, b, 16);
    }
    next_point(a, to, w);
    stick_to(p, a, w, 1.0f);
    if ((!foe || (thing && lv && lv->mf == 6)) && f - stuck_since > 20) {         /* something in the way: break it (gates, barricades) */
        if (f % 12 < 3) p->buttons |= 1u << (f % 120 < 60 ? PBTN_FIERCE : PBTN_SPEED);
    }
    if (thing) {
        if (last) {                             /* (the roof is under his feet: the blows that go down) */
            if (best < 4.0f) { p->axis[0] *= 0.3f; p->axis[1] *= 0.3f; }
            if (best < 6.0f && f % 12 < 3) p->buttons |= 1u << (f % 120 < 60 ? PBTN_FIERCE : PBTN_KILL);
        } else if (best < 12.0f) { if (f % 12 < 3) p->buttons |= 1u << PBTN_SPEED; }
        return;
    }
    if (ladder && best < 8.0f) {
        if (best < 5.0f && f % 24 < 3) p->buttons |= 1u << PBTN_KNOCKBACK;
        return;
    }
    if (foe && strstr(foe->name, "omber") && best > 9.0f && best < 70.0f) {   /* a bomber: shot before he is there */
        p->buttons |= 1u << PBTN_SHOOT;
        if (f % 16 < 3) p->buttons |= 1u << PBTN_SPEED;
        p->axis[0] *= 0.4f; p->axis[1] *= 0.4f;
        return;
    }
    if (foe) {                                  /* blows that do nothing for 10 s: 6 s with the bow */
        static const Obj *on;
        static int hp;
        static uint32_t since;
        if (on != foe || foe->health < hp || f < since) { on = foe; since = f; }
        hp = foe->health;
        if ((f - since) % 480 >= 300 && best < 40.0f) {
            p->buttons |= 1u << PBTN_SHOOT;
            if (f % 20 < 3) p->buttons |= 1u << PBTN_SPEED;
            if (best < 14.0f) { p->axis[0] *= 0.3f; p->axis[1] *= 0.3f; }
            return;
        }
    }
    if (foe && best < (wall ? 12.0f : 9.0f)) {
        uint32_t c = f % 90;
        if (best < 4.0f) { p->axis[0] *= 0.3f; p->axis[1] *= 0.3f; }
        /* down: the finishing blow; behind his guard: kicked, then the heavy blow (PBTN_SPEED: it breaks a shield, 40 points, in 2 or 3); else quick and fierce blows in turn */
        int b = foe->flags49c & 0x40 ? PBTN_KILL : (foe->flags49c & 0x420) && f % 360 < 90 && !wall ? PBTN_KNOCKBACK : (foe->flags49c & 0x420) ? PBTN_SPEED : c < (wall ? 30 : 50) ? PBTN_SPEED : PBTN_FIERCE;
        if (c % (wall ? 6 : 10) < 3) p->buttons |= 1u << b;
    }
}

static LevelPad hero_pad(uint32_t f)
{
    LevelPad p;
    memset(&p, 0, sizeof p);
    p.connected = 1;
    p.axis[1] = 1.0f;
    const Obj *h = world.player;
    if (h && h->room >= 0 && h->room < 32) seen_rooms |= 1u << h->room;
    if (f == 0) { seen_rooms = 0; stuck_since = turn_until = goal_since = 0; goal = NULL; nleave = 0; }
    if (blind || !h) p.axis[0] = 0.5f * sinf((float)f * 0.01f);
    if (h) {
        float dx = h->pos.x - stuck_at[0], dy = h->pos.y - stuck_at[1];
        if (f == 0 || dx * dx + dy * dy > 1.0f) {
            stuck_at[0] = h->pos.x; stuck_at[1] = h->pos.y; stuck_at[2] = h->pos.z;
            stuck_since = f;
        } else if (f - stuck_since > 240) {
            stuck_times++;                      /* wedged: off in another direction, longer each time */
            turn_until = f + 30 + (stuck_times % 8) * 30;
            turn_way += 2.4f;
            stuck_since = f;
        }
        if (!blind) seek(&p, h, f);
    }
    if (f < turn_until) { p.axis[0] = sinf(turn_way); p.axis[1] = cosf(turn_way); }
    if (blind && enc.nenemies > 0 && f % 60 < 12 && f % 4 < 2) p.buttons |= 1u << PBTN_SPEED;
    if (level_play.dead && f % 2 == 0) p.pad_buttons |= FE_BIT(FE_BTN_A);
    return p;
}

/* the part of the drawing the game needs: the characters on screen are posed (the game's own
 * animations, as in the game program's drawing) so that their weapons move with their hands and
 * their hit boxes with their bodies */
static float pose_skin[256][16];

static void follow_one(Obj *o, void *ctx)
{
    (void)ctx;
    if (!o->anim_ctl || !o->anim_ctl->fig || !o->record) return;
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x80)) return;     /* active and on screen */
    const uint8_t *d = o->record + 8 + (uint32_t)(o->record[4] | o->record[5] << 8 | o->record[6] << 16);
    uint32_t hash;
    memcpy(&hash, d + 0x20, 4);
    for (int i = 0; i < pose_chars.sets; i++) {
        const XbAnimSet *S = &pose_chars.set[i];
        if (S->hash != hash || S->bones > 255) continue;
        CharPose q = char_pose_now(o->anim_ctl->fig, S);
        anim_ctl_draw_matrix(o->anim_ctl);
        if (q.b) xbanim_skin_blend(S, q.a, q.ta, q.b, q.tb, q.w, pose_skin);
        else xbanim_skin(S, q.a, q.ta, pose_skin);
        char_attachments_follow(o, S, (const float (*)[16])pose_skin);
        return;
    }
}

/* no sound here, but the scripts wait for voice lines to end (PlayStreamingOneshot's object: a
 * door in 16ROHAN2 opens after Gandalf has spoken): every stream "plays" for 3 s of game time */
static struct { int on; uint32_t until; } fake_stream[64];
static uint32_t fake_now;
static int fake_play(const char *name)
{
    (void)name;
    for (int i = 0; i < 64; i++)
        if (!fake_stream[i].on || fake_now >= fake_stream[i].until) {
            fake_stream[i].on = 1;
            fake_stream[i].until = fake_now + 90;
            return i;
        }
    return -1;
}
static int fake_playing(int h) { return h >= 0 && h < 64 && fake_stream[h].on && fake_now < fake_stream[h].until; }
static void fake_stop(int h) { if (h >= 0 && h < 64) fake_stream[h].on = 0; }

/* -sound: the real banks and mixer. The platform's names start at the folder above the Xbox's files
 * ("xbox/SOUND/..."), the rest of this program's in it: the root is changed for the calls that open files. */
static const char *sound_to, *game_root;
static char sound_root[512];
static uint8_t *snd_tbl;
static FILE *wav;
static uint32_t wav_bytes;
static int snd_peak_max, snd_windows, snd_windows_full, snd_window_peak, snd_window_frames;
static int real_play(const char *name)
{
    plat_set_data_root(sound_root);
    int h = plat_stream_play(name);
    plat_set_data_root(game_root);
    return h;
}

static void wav_header(void)
{
    uint32_t h[11] = { 0x46464952u, 36 + wav_bytes, 0x45564157u, 0x20746d66u, 16, 0x00020001u, SND_RATE, SND_RATE * 4,
                       0x00100004u, 0x61746164u, wav_bytes };
    fseek(wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, wav);
    fseek(wav, 0, SEEK_END);
}

static void sound_level(int mf)
{
    if (!sound_to) return;
    char p[64];
    size_t n = 0;
    int waves = 0, streams = 0, names = 0;
    plat_set_data_root(sound_root);
    plat_sound_level(fe_level_names[mf]);
    snprintf(p, sizeof p, "xbox/SOUND/%s.tbl", fe_level_names[mf]);
    uint8_t *t = plat_file_load(p, &n);
    plat_set_data_root(game_root);
    snd_bank_info(&waves, &streams, &names);
    if (!t || !sound_bank_set(t, (uint32_t)n, waves)) { printf("  sound: no table %s\n", p); sound.bank_count = 0; plat_free(t); t = NULL; }
    plat_free(snd_tbl);
    snd_tbl = t;
    snd_stats(1);
    snd_peak();
    snd_peak_max = snd_windows = snd_windows_full = snd_window_peak = snd_window_frames = 0;
}

static void sound_frame(void)
{
    if (!sound_to) return;
    static int16_t buf[1600 * 2];
    snd_mix(buf, 1600);                          /* a frame is 1 / 30 s */
    int p = snd_peak();
    if (p > snd_peak_max) snd_peak_max = p;
    if (p > snd_window_peak) snd_window_peak = p;
    if (++snd_window_frames == 300) {            /* ten seconds, as the game program's log line */
        snd_windows++;
        if (snd_window_peak >= 32767) snd_windows_full++;
        snd_window_frames = snd_window_peak = 0;
    }
    if (wav) { fwrite(buf, 4, 1600, wav); wav_bytes += 1600 * 4; }
}

static void sound_log(void)
{
    if (!sound_to) return;
    SndStats st = snd_stats(1);
    printf("  SOUND: %.0f s, loudest sample %d; over the limit before limiting %.4f %% of the samples, clipped %.4f %%; "
           "%d of %d ten-second stretches at the limit; lowest gain of the limiter %.2f; mixing %.2f %% of one core here\n",
           (double)st.frames / SND_RATE, snd_peak_max, 50.0 * (double)st.over / (double)(st.frames ? st.frames : 1),
           50.0 * (double)st.clipped / (double)(st.frames ? st.frames : 1), snd_windows_full, snd_windows, (double)st.low_gain,
           (double)st.us / ((double)(st.frames ? st.frames : 1) / SND_RATE) / 1e4);
    if (wav) wav_header();
}

/* -finish: per mission file the object whose OnTrigger(1) is the win's last gate (found in the scripts:
 * docs/verification.md, "The levels end"); NULL: nothing to earn (the level runs to its end) */

static const char *const finish_object[14] = {
    NULL, "goToThirdCine", "expander9_outroCineANDmusic", "alternate_start_expander4", "expander29", "cineObj13",
    "expander_sound_trackvolume", "Charmod_expander2", "delayExpanderObj6", "expander112", "Uber111",
    "expander_EndBarricade", "Twenty_delayExpander", NULL
};

/* -fight: the deaths by who struck last (the actor's lock_target: StruckByWeapon's attacker) */
static int fight_on;
static struct { int hero, mate, other, hits_hero, hits_mate; } tally;
static void fight_watch(void)
{
    static struct { const Obj *o; int hp; } was[256];
    if (level_frames < 2) memset(was, 0, sizeof was);
    int up = 0, pool = 0, mates = 0, with_target = 0;
    for (Obj *o = world.lists[OBJT_ACTOR3]; o; o = o->next) {
        int k = 0;
        while (k < 256 && was[k].o && was[k].o != o) k++;
        if (k == 256) continue;
        if (!was[k].o) { was[k].o = o; was[k].hp = o->health; }
        const Obj *by = o->lock_target;
        int lost = was[k].hp - o->health;
        if (lost > 0) { if (by == world.player) tally.hits_hero++; else if (by && by->type == OBJT_ACTOR2) tally.hits_mate++; }
        if (was[k].hp > 0 && o->health <= 0) { if (by == world.player) tally.hero++; else if (by && by->type == OBJT_ACTOR2) tally.mate++; else tally.other++; }
        was[k].hp = o->health;
        if (o->in_pool || !(o->flags101 & 0x10)) pool++; else if (o->health > 0) up++;
    }
    if (level_frames % 1800) return;
    char line[700];
    int at = 0;
    for (Obj *o = world.lists[OBJT_ACTOR2]; o; o = o->next) {
        if (o->in_pool || !(o->flags101 & 0x10) || o->health <= 0) continue;
        mates++;
        const Obj *t = o->brain ? o->brain->target : NULL;
        with_target += t != NULL;
        if (mates <= 8) at += snprintf(line + at, sizeof line - (size_t)at, " %s(%.0f %.0f %.0f; %s; anim %d)", o->name, o->pos.x, o->pos.y, o->pos.z, t ? t->name : "-", o->anim_state ? o->anim_state->state : -1);
    }
    printf("  FIGHT %2u min: %d enemies up, %d waiting or gone, meter %d of %d; killed by the hero %d, by companions %d, otherwise %d; hits by the hero %d, by companions %d; "
           "%d companions, %d with a target:%s\n", level_frames / 1800, up, pool, (int)hud_17top_curr(), (int)hud_17top_max(), tally.hero, tally.mate, tally.other,
           tally.hits_hero, tally.hits_mate, mates, with_target, at ? line : "");
    memset(&tally, 0, sizeof tally);
}

/* -strong: what the hero's blow took from an enemy this frame, again N - 1 times */
static int strong = 1;
static void strong_hero(void)
{
    static struct { const Obj *o; int hp; } was[64];
    for (Obj *o = world.lists[OBJT_ACTOR3], *next; o; o = next) {
        next = o->next;
        int i = 0, k = -1;
        for (; i < 64 && was[i].o != o; i++) if (!was[i].o && k < 0) k = i;
        if (i == 64) { if (k < 0) continue; i = k; was[i].o = o; was[i].hp = o->health; }
        int lost = was[i].hp - o->health;
        if (lost > 0 && o->health > 0 && o->lock_target == world.player) obj_apply_damage(o, lost * (strong - 1), 0);
        was[i].hp = o->health;
        if (o->health <= 0 || !(o->flags101 & 0x10)) was[i].o = NULL;
    }
}

static void finish_level(void)
{
    if (!finish_on || finished || level_frames < 1200 || bard_playing() || !lv || lv->mf < 0 || lv->mf > 13) return;
    finished = 1;
    const char *n = finish_object[lv->mf];
    if (!n) return;
    Obj *o = get_obj(n);
    printf("  FINISH: frame %u, %s set off by the test%s\n", level_frames, n, o ? "" : " - NOT FOUND");
    /* (Weathertop's counts two wraiths) */
    for (int i = 0; o && i < (lv->mf == 1 ? 2 : 1); i++) msg_defer_simple(0, o, NULL, 1);
}

static int play_screen(int screen, int prev, const FeInput *in, int entering)
{
    (void)in; (void)prev;
    if (screen != FE_PLAY) {
        if (entering) printf("  (screen %d is not ported: the run stops)\n", screen);
        return entering ? 0 : FE_MAIN_MENU;
    }
    if (entering) { enter_level(); return 0; }
    if (failures || !lv) return 0;
    LevelPad pad = hero_pad(level_frames);
    fake_now++;
    finish_level();
    if (strong > 1) strong_hero();
    if (fight_on) fight_watch();
    if (skip_on && level_limit > 0 && ((int)level_frames >= level_limit || restarts_here >= 2) && world_status == PLAY_GOING &&
        !level_play.dead && !skipped) {
        printf("  SKIP: frame %u, the level's scripts have not ended the mission: the test does what "
               "EndMission(1) does (world_status = 1, won)\n", level_frames);
        world_status = PLAY_WON;
        skipped = 1;
    }
    if (self_test && nrec == 2 && level_frames == 100) {    /* the stops' own check, in level 2 */
        if (!strcmp(self_test, "crash")) { volatile int *p = NULL; *p = 1; }
        else if (!strcmp(self_test, "hang")) for (volatile int spin = 1; spin;) {}
        else if (!strcmp(self_test, "memory")) level_alloc((size_t)(heap_limit + 1) * 1048576u);
    }
    int r = level_frame(&pad, 1000.0f / 30.0f);
    sound_frame();
    if (have_chars && !r) world_foreach(0x80000Eu, follow_one, NULL);
    cur_level_frame = level_frames;
    if (lua_err.count - err_at_start > errors_shown) {
        if (errors_shown < 10) printf("  frame %u: script error: %s\n", level_frames, lua_err.msg);
        else if (errors_shown == 10) printf("  (more script errors in this level are only counted)\n");
        errors_shown = lua_err.count - err_at_start;
    }
    if (every > 0 && level_frames % (uint32_t)every == 0) log_progress();
    if (level_frames % 300 == 0) {
        size_t now = level_heap_stats().bytes;
        if (now > heap_at_load && (now - heap_at_load) / 1048576.0 > heap_limit) {
            char d[160];
            snprintf(d, sizeof d, "the level heap grew from %.1f MB to %.1f MB while the level ran",
                     heap_at_load / 1048576.0, now / 1048576.0);
            stop(6, "MEMORY", d);
            return 0;
        }
    }
    if (!r) {
        if (!skip_on && level_limit > 0 && (int)level_frames >= level_limit * 4) {
            stop(5, "STUCK", "the level did not end (and -no-skip)");
        }
        return 0;
    }
    int next = level_play.next;
    level_over_log(next);
    sound_log();
    if (lv->mf == 13 && lv->how <= 2) game_over = 1;
    level_end();
    free_level_data();
    LevelHeapStats hs = level_heap_stats();
    if (next != FE_BUY && next != FE_OPTIONS && hs.blocks) {
        char d[160];
        snprintf(d, sizeof d, "after leaving the level the level heap still holds %lu bytes in %lu blocks",
                 (unsigned long)hs.bytes, (unsigned long)hs.blocks);
        stop(6, "MEMORY", d);
    }
    static double first_heap = -1;
    double h = heap_mb();
    printf("  after leaving: level heap %lu bytes, C heap %.2f MB in use\n", (unsigned long)hs.bytes, h);
    if (first_heap < 0) first_heap = h;
    else if (h - first_heap > heap_limit) {
        char d[160];
        snprintf(d, sizeof d, "the C heap grew from %.2f MB (after the first level) to %.2f MB", first_heap, h);
        stop(6, "MEMORY", d);
    }
    cur_bundle[0] = '-'; cur_bundle[1] = 0;
    lv = NULL;
    if (max_levels > 0 && nrec >= max_levels && !failures) game_over = 2;
    return next;
}

/* ---- the menus' pad ---- */
static FeInput press(uint32_t buttons)
{
    FeInput in;
    memset(&in, 0, sizeof in);
    in.pressed = in.repeat = in.held = buttons;
    in.accept = (buttons & (FE_BIT(FE_BTN_A) | FE_BIT(FE_BTN_START))) != 0;
    in.back = (buttons & (FE_BIT(FE_BTN_B) | FE_BIT(FE_BTN_BACK))) != 0;
    in.any = buttons != 0;
    in.connected = 1;
    in.dt = 1.0f / 30.0f;
    return in;
}

#define A FE_BIT(FE_BTN_A)
#define B FE_BIT(FE_BTN_B)
#define UP FE_BIT(FE_BTN_UP)
#define DOWN FE_BIT(FE_BTN_DOWN)
#define LEFT FE_BIT(FE_BTN_LEFT)
#define RIGHT FE_BIT(FE_BTN_RIGHT)
#define START FE_BIT(FE_BTN_START)

/* the map: the place to start next. Normally the one the map opens on (the highest open
 * mission). After Helm's Deep's courtyard (mission 11) it is Aragorn's Orthanc tower (item 22,
 * mission file 12), which opens only at hero level 9 (ls_item_unlocked); a run that skips its
 * levels earns no experience, so the test types the map's own Orthanc cheat (all four
 * triggers held + B, fe_levelselect_tick: ls_orthanc_cheat). */
static int orthanc_cheat_logged;
static int map_target(int *cheat)
{
    *cheat = 0;
    if (gcfg_mission_complete(11, 1) == 1 && gcfg_mission_complete(12, 1) != 1) {
        if (!ls_item_unlocked(22)) *cheat = 1;
        return 22;
    }
    return ls_highest_unlocked();
}

/* the first direction on the shortest way from one map place to another (ls_nav) */
static uint32_t map_step(int from, int to)
{
    int prev[LS_ITEMS], dir[LS_ITEMS], queue[LS_ITEMS], head = 0, tail = 0;
    for (int i = 0; i < LS_ITEMS; i++) prev[i] = -1;
    prev[from] = from;
    queue[tail++] = from;
    while (head < tail) {
        int c = queue[head++];
        int nb[4] = { ls_nav[c].left, ls_nav[c].right, ls_nav[c].up, ls_nav[c].down };
        int d[4] = { FE_BTN_LEFT, FE_BTN_RIGHT, FE_BTN_UP, FE_BTN_DOWN };
        for (int k = 0; k < 4; k++) {
            int n = nb[k];
            if (n < 0 || n >= LS_ITEMS || prev[n] >= 0) continue;
            prev[n] = c;
            dir[n] = c == from ? d[k] : dir[c];
            queue[tail++] = n;
        }
    }
    if (prev[to] < 0) return 0;
    return FE_BIT(dir[to]);
}

/* the button for this frame on the current screen (0: wait); a screen takes input once its
 * fade is in (state 2) */
static uint32_t menu_choice(void)
{
    FeGame *g = &fe_game;
    switch (g->screen) {
    case FE_STARTUP:
        return g->startup.step == SU_LANGUAGE ? A : 0;
    case FE_MAIN_MENU: {
        FeMainMenu *m = &g->main_menu;
        if (m->fade.state != 2) return 0;
        if (m->state == MM_PRESS_START) return START;
        if (m->state == MM_MENU) return m->item != MM_NEW_GAME ? UP : A;
        if (m->state == MM_DIFFICULTY) return m->difficulty < 1 ? RIGHT : m->difficulty > 1 ? LEFT : A;
        return A;
    }
    case FE_END_MISSION: {
        FeResults *r = &g->results;
        if (r->fade.state != 2) return 0;
        if (r->dialog == RS_DLG_NONE) return r->done && r->choice != RS_CONTINUE ? RIGHT : A;
        if (r->dialog == RS_DLG_SAVE) return r->yesno.current != 1 ? DOWN : A;   /* No */
        return B;
    }
    case FE_BUY: {
        FeBuy *b = &g->buy;
        if (b->fade.state != 2 || b->level_up > 0 || b->level_up2 > 0) return 0;
        if (b->dialog == BUY_DLG_CONFIRM) return b->yesno.current != 0 ? UP : A;   /* Continue? Yes */
        if (b->dialog == BUY_DLG_SAVE) return b->yesno.current != 1 ? DOWN : A;    /* save? No */
        if (b->dialog != BUY_DLG_NONE) return B;
        if (b->in_list || b->focus != BUY_CONTINUE) return RIGHT;
        return A;
    }
    case FE_LEVEL_SELECT: {
        FeLevelSelect *s = &g->level_select;
        if (s->fade.state != 2) return 0;
        if (s->in_menu || s->step == LS_MENU || s->step == LS_CODES) return B;
        if (s->step == LS_CHARACTER) return s->character != 0 ? RIGHT : A;  /* Aragorn */
        if (s->step == LS_CONFIRM_NO) return RIGHT;
        if (s->step == LS_MAP) {
            int cheat, target = map_target(&cheat);
            if (cheat) {
                if (!orthanc_cheat_logged++)
                    printf("  CHEAT: the map's Orthanc cheat (triggers + B): Aragorn's Orthanc tower needs Aragorn "
                           "at level 9 (he is at %d: skipped levels give no experience)\n", gcfg_pre_mission_level(1));
                return FE_BIT(FE_BTN_LTRIG) | FE_BIT(FE_BTN_RTRIG) | FE_BIT(FE_BTN_WHITE) |
                       FE_BIT(FE_BTN_BLACK) | B;
            }
            if (s->item != target) { uint32_t d = map_step(s->item, target); if (d) return d; }
        }
        return A;
    }
    case FE_SAVE: case FE_LOAD: case FE_OPTIONS: case FE_STILLS: case FE_CREDITS:
        return B;
    }
    return 0;
}

static void write_empty_save(void)
{
    /* one saved game (a fresh one) so the start-up goes to the main menu */
    gcfg_init_curr_game_data();
    gcfg_save_slot(0);
    savegame_set_valid(1, 0);
    if (savegame_write(0) != SAVE_OK) printf("  (the save could not be written)\n");
}

int playthrough_run(int argc, char **argv)
{
    if (argc < 3) {
        printf("usage: playthrough <data root> <empty save folder> [options]\n");
        return 2;
    }
    int first_start = 0;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-level-frames") && i + 1 < argc) level_limit = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-no-skip")) skip_on = 0;
        else if (!strcmp(argv[i], "-no-cheat")) cheat_on = 0;
        else if (!strcmp(argv[i], "-first-start")) first_start = 1;
        else if (!strcmp(argv[i], "-levels") && i + 1 < argc) max_levels = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-every") && i + 1 < argc) every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-blind")) blind = 1;
        else if (!strcmp(argv[i], "-from") && i + 1 < argc) from_mf = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-finish")) finish_on = 1;
        else if (!strcmp(argv[i], "-fight")) fight_on = 1;
        else if (!strcmp(argv[i], "-strong") && i + 1 < argc) strong = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-seed") && i + 1 < argc) seed_no = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "-way") && i + 1 < argc) { way_no = atoi(argv[++i]); if (way_no < 0 || way_no > 4) way_no = 0; }
        else if (!strcmp(argv[i], "-events")) log_events = 1;
        else if (!strcmp(argv[i], "-hang") && i + 1 < argc) hang_seconds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-heap-mb") && i + 1 < argc) heap_limit = atof(argv[++i]);
        else if (!strcmp(argv[i], "-sound") && i + 1 < argc) sound_to = argv[++i];
        else if (!strcmp(argv[i], "-self-test") && i + 1 < argc) self_test = argv[++i];
        else { printf("unknown option %s\n", argv[i]); return 2; }
    }
    if (hang_seconds < 1) hang_seconds = 1;
#ifdef _WIN32
    SetUnhandledExceptionFilter(crashed);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CreateThread(NULL, 0, watcher, NULL, 0, NULL);
#endif
    signal(SIGABRT, aborted);
    plat_set_data_root(argv[1]);
    plat_set_save_root(argv[2]);
    xbe = plat_file_load("default.xbe", &xbe_len);
    if (!xbe) printf("(no default.xbe in the data folder: commands shown by number, no cheat codes)\n");
    for (int i = 0; i < SAVE_SLOTS; i++) savegame_delete(i);
    if (!first_start) write_empty_save();
    level_connect();
    script_event_hook = on_event;
    music_out.play = fake_play;
    music_out.playing = fake_playing;
    music_out.stop = fake_stop;
    if (sound_to) {
        game_root = argv[1];
        snprintf(sound_root, sizeof sound_root, "%s/..", argv[1]);
        music_out.play = real_play;
        music_out.playing = plat_stream_playing;
        music_out.stop = plat_stream_stop;
        if (strcmp(sound_to, "-") && (wav = fopen(sound_to, "wb"))) wav_header();
        if (xbe) { music_load_timing_xbe(xbe, xbe_len); sound_load_echoes_xbe(xbe, xbe_len); }
    }
    fe_other = play_screen;
    printf("play-through: %s, saves in %s; level limit %d frames%s%s\n", argv[1], argv[2], level_limit,
           skip_on ? "" : " (no SKIP)", cheat_on ? ", invulnerable" : "");
    uint64_t t0 = plat_ticks_us();
    fe_start(FE_STARTUP);
    cur_screen = fe_game.screen;
    printf("screen: %s\n", screen_name(fe_game.screen));
    uint32_t menu_frames = 0, menu_tick = 0;
    int last_screen = fe_game.screen;
    while (!failures && !game_over) {
        FeInput in;
        if (fe_game.screen == FE_PLAY) {
            in = press(0);
        } else {
            uint32_t b = (menu_tick++ % 6) ? 0 : menu_choice();   /* one press every 0.2 s */
            in = press(b);
        }
        int s = fe_tick(&in);
        progress++;
        cur_screen = s;
        if (s != last_screen) {
            printf("screen: %s -> %s", screen_name(last_screen), screen_name(s));
            if (s == FE_PLAY) printf(" (mission file %d, hero %d)", gcfg_mission_file, gcfg_hero());
            printf("\n");
            last_screen = s;
            menu_frames = 0;
            if (s == FE_CREDITS && !game_over) { printf("the credits: the game is over\n"); game_over = 1; }
        } else if (s != FE_PLAY && ++menu_frames > 30000) {
            char d[96];
            snprintf(d, sizeof d, "the %s screen took no step for 30000 frames", screen_name(s));
            stop(5, "STUCK", d);
        }
    }
    double secs = (double)(plat_ticks_us() - t0) / 1e6;
    printf("\n==== summary: %d levels started, %u frames, %.0f s of real time ====\n", nrec, progress, secs);
    int skips = 0;
    for (int i = 0; i < nrec; i++) {
        LevelRecord *r = &rec[i];
        printf("%2d  mf %2d  %-20s hero %d  %6u frames  %-26s errors %3d  unported commands %2d kinds (%u calls)\n",
               i + 1, r->mf, r->bundle, r->hero, r->frames, how_name(r->how), r->errors + r->reports,
               r->missing_kinds, r->missing_calls);
        if (r->how == 2) skips++;
    }
    if (failures) printf("result: STOPPED (exit %d)\n", failures);
    else if (game_over == 2) printf("result: stopped after %d levels (-levels), %d ended by SKIP\n", nrec, skips);
    else printf("result: the last level is over; %d of %d levels ended by SKIP\n", skips, nrec);
    return failures;
}

#ifndef PLAYTHROUGH_NO_MAIN
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (vm_init(0x400000) != 0) { printf("no script memory\n"); return 1; }
    return playthrough_run(argc, argv);
}
#endif
