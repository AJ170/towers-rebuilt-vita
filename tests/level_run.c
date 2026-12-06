/* Runs one level headless on the PC: loads it like ClGameModePlay, feeds pad input, runs N
 * frames of the game loop and logs what happens.
 *
 *   level_run <data root> <level bundle> [frames] [options]
 *   e.g. level_run disc/xbox Worlds/02gate2.bfa 600 -walk 60 300 -every 30
 *
 * Options:
 *   -walk F0 F1        push the left stick forward from frame F0 to F1
 *   -turn F0 F1 X      left stick x = X (-1 .. 1) in those frames
 *   -press F BUTTON    hold a game button (PBTN_* number) for frame F .. F+5
 *   -start F           press Start (the pause menu) at frame F
 *   -every N           log the hero and the camera every N frames (default 60)
 *   -ms MS             frame time in milliseconds (default 33.333, the game's 30 fps)
 *   -objects           list the level's objects by type after loading
 *   -respawn N HP      start from checkpoint N (the respawn data's order) with HP health
 *   -trigger F NAME N  at frame F send the object NAME a trigger message (OnTrigger(N), as a
 *                      trigger box does) - e.g. a level's ScreenFaderObj to see its fade
 * Frame log line: frame, hero position / heading / health / animation state / animation, the
 * camera's position and look-at point, the encounter's counts, active objects, script errors;
 * and a line whenever the HUD's in-game fader or letterbox changes state.
 */
#include "level.h"
#include "hud/hud.h"
#include "platform.h"
#include "player/player.h"
#include "script/lua.h"
#include "world/object.h"
#include "world/brain.h"
#include "world/encounter.h"
#include "world/gamedata.h"
#include "world/progression.h"
#include "anim/figure.h"
#include "anim/controller.h"
#include "anim/animstate.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
/* a crash: the faulting address and the return addresses found on the stack, as offsets in
 * the program (addr2line -e level_run.exe -f <offset + 0x140000000> names them) */
static LONG WINAPI crashed(EXCEPTION_POINTERS *e)
{
    uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
    uintptr_t pc = (uintptr_t)e->ExceptionRecord->ExceptionAddress;
    fprintf(stderr, "CRASH: exception %08lx at +0x%llx\n", (unsigned long)e->ExceptionRecord->ExceptionCode,
            (unsigned long long)(pc - base));
#ifdef _M_X64
    uintptr_t *sp = (uintptr_t *)e->ContextRecord->Rsp;
#else
    uintptr_t *sp = (uintptr_t *)e->ContextRecord->Esp;
#endif
    int n = 0;
    for (int i = 0; i < 4096 && n < 24; i++) {
        uintptr_t v = sp[i];
        if (v > base && v < base + 0x1000000) { fprintf(stderr, "  stack +0x%llx\n", (unsigned long long)(v - base)); n++; }
    }
    fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

static int count_active(void)
{
    int n = 0;
    for (int t = 0; t < OBJT_COUNT; t++)
        for (Obj *o = world.lists[t]; o; o = o->next)
            if ((o->flags101 & 0x10) && (o->flags101 & 0x40)) n++;
    return n;
}

static void log_frame(uint32_t f)
{
    Obj *h = world.player;
    GameCamera *c = &level_camera;
    if (h) {
        int st = h->anim_state ? h->anim_state->state : -1;
        int an = (h->anim_ctl && h->anim_ctl->fig) ? h->anim_ctl->fig->st[0].anim : -1;
        printf("frame %4u: hero %.3f %.3f %.3f heading %.3f hp %d state %d anim %d room %d | "
               "camera %.2f %.2f %.2f -> %.2f %.2f %.2f module %d | enemies %d followers %d | "
               "active %d | script errors %u\n",
               f, h->pos.x, h->pos.y, h->pos.z, h->rot.z, h->health, st, an, h->room,
               c->pos[0], c->pos[1], c->pos[2], c->target[0], c->target[1], c->target[2],
               game_camera_module_type(c), enc.nenemies, enc.nfollowers, count_active(),
               lua_err.count);
    } else {
        printf("frame %4u: no hero | camera %.2f %.2f %.2f | active %d\n", f, c->pos[0], c->pos[1],
               c->pos[2], count_active());
    }
}

static const char *type_name(int t)
{
    static const char *n[OBJT_COUNT] = {
        [1] = "hero", [2] = "fellowship", [3] = "enemy", [4] = "look-at", [5] = "trigger",
        [6] = "camera", [7] = "prop", [8] = "light", [9] = "particle", [0xb] = "script",
        [0xc] = "anim machine", [0xd] = "brain machine", [0xf] = "spawner", [0x10] = "cinematic",
        [0x12] = "patrol path", [0x13] = "script 2", [0x14] = "sound path", [0x15] = "music change",
        [0x16] = "weapon", [0x17] = "enemy 2", [0x18] = "siege ladder", [0x1b] = "effect",
        [0x1d] = "script 3", [0x1f] = "collision plane" };
    return t >= 0 && t < OBJT_COUNT && n[t] ? n[t] : "?";
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: level_run <data root> <level bundle> [frames] [options]\n");
        return 2;
    }
    int frames = argc > 3 && argv[3][0] != '-' ? atoi(argv[3]) : 300;
    int walk0 = -1, walk1 = -1, turn0 = -1, turn1 = -1, press_f = -1, press_b = 0, start_f = -1;
    int every = 60, list_objects = 0, respawn = 0, respawn_hp = 0;
    float turn_x = 0, ms = 1000.0f / 30.0f;
    int trig_f = -1, trig_n = 0;
    const char *trig_name = NULL;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-walk") && i + 2 < argc) { walk0 = atoi(argv[i + 1]); walk1 = atoi(argv[i + 2]); i += 2; }
        else if (!strcmp(argv[i], "-turn") && i + 3 < argc) {
            turn0 = atoi(argv[i + 1]); turn1 = atoi(argv[i + 2]); turn_x = (float)atof(argv[i + 3]); i += 3;
        }
        else if (!strcmp(argv[i], "-press") && i + 2 < argc) { press_f = atoi(argv[i + 1]); press_b = atoi(argv[i + 2]); i += 2; }
        else if (!strcmp(argv[i], "-start") && i + 1 < argc) start_f = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-every") && i + 1 < argc) every = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-ms") && i + 1 < argc) ms = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "-objects")) list_objects = 1;
        else if (!strcmp(argv[i], "-respawn") && i + 2 < argc) { respawn = atoi(argv[i + 1]); respawn_hp = atoi(argv[i + 2]); i += 2; }
        else if (!strcmp(argv[i], "-trigger") && i + 3 < argc) {
            trig_f = atoi(argv[i + 1]); trig_name = argv[i + 2]; trig_n = atoi(argv[i + 3]); i += 3;
        }
    }
    if (every < 1) every = 1;
#ifdef _WIN32
    SetUnhandledExceptionFilter(crashed);
#endif
    setvbuf(stdout, NULL, _IONBF, 0);
    if (vm_init(0x400000) != 0) { printf("no script memory\n"); return 1; }
    plat_set_data_root(argv[1]);
    size_t size;
    uint8_t *data = plat_file_load(argv[2], &size);
    Bundle b;
    if (!data || bundle_open(&b, data, size) != 0) { printf("cannot load %s\n", argv[2]); return 1; }
    /* the hero from the bundle's letter (.bfa Aragorn, .bfg Gandalf, .bfi Isildur?, .bfl Legolas) */
    const char *dot = strrchr(argv[2], '.');
    int hero = 1;
    if (dot && strlen(dot) == 4) {
        char l = (char)(dot[3] | 0x20);
        hero = l == 'a' ? 1 : l == 'l' ? 2 : l == 'g' ? 3 : l == 'i' ? 4 : 1;
    }
    gcfg_init_curr_game_data();
    gcfg_set_hero(hero);
    gcfg_clear_respawn();
    if (respawn > 0) { gcfg_respawn_data.v[0] = respawn; gcfg_respawn_data.v[1] = respawn_hp; }
    level_connect();
    uint64_t t0 = plat_ticks_us();
    if (level_start(&b) != 0) { printf("%s: level start failed\n", argv[2]); return 1; }
    uint64_t t1 = plat_ticks_us();
    int per_type[OBJT_COUNT] = { 0 };
    for (int t = 0; t < OBJT_COUNT; t++)
        for (Obj *o = world.lists[t]; o; o = o->next) per_type[t]++;
    printf("%s: loaded in %.1f ms: %d objects, hero %s, %u script errors\n", argv[2],
           (double)(t1 - t0) / 1000.0, world.count, world.player ? world.player->name : "(none)",
           lua_err.count);
    if (list_objects)
        for (int t = 0; t < OBJT_COUNT; t++)
            if (per_type[t]) printf("  type 0x%02x %-15s %d\n", t, type_name(t), per_type[t]);
    if (world.player) {
        Obj *h = world.player;
        printf("hero: %.*s type %d at %.3f %.3f %.3f heading %.3f, hp %d/%d, anim set %s, mesh %s, "
               "machine %s, brain %s\n", 40, h->name, h->type, h->pos.x, h->pos.y, h->pos.z, h->rot.z,
               h->health, h->max_health, h->anim_set_data ? "yes" : "NO", h->anim_mesh_data ? "yes" : "NO",
               h->anim_state && h->anim_state->machine ? "yes" : "NO",
               h->brain && h->brain->ctrl.machine ? "yes" : "NO");
        printf("hero: script events %08x, flags %02x %02x %02x\n", h->handlers, h->flags100, h->flags101, h->flags102);
    }
    log_frame(0);
    int left = 0;
    int fader_was = hud.fader_mode, letterbox_was = hud.letterbox_state;
    uint32_t err0 = lua_err.count;
    for (int f = 1; f <= frames; f++) {
        LevelPad pad;
        memset(&pad, 0, sizeof pad);
        pad.connected = 1;
        if (f >= walk0 && f <= walk1) pad.axis[1] = 1.0f;
        if (f >= turn0 && f <= turn1) pad.axis[0] = turn_x;
        if (press_f >= 0 && f >= press_f && f < press_f + 6 && press_b >= 0 && press_b < 32)
            pad.buttons |= 1u << press_b;
        if (f == start_f) pad.pad_buttons |= FE_BIT(FE_BTN_START);
        if (f == trig_f) {
            Obj *t = get_obj(trig_name);
            printf("frame %4d: trigger %d to %s%s\n", f, trig_n, trig_name, t ? "" : " (no such object)");
            if (t) msg_trigger(t, trig_n);
        }
        int r = level_frame(&pad, ms);
        if (f % every == 0 || r) log_frame((uint32_t)f);
        if (hud.fader_mode != fader_was || hud.letterbox_state != letterbox_was) {   /* the 2D layer's state */
            printf("frame %4d: in-game fader state %d alpha %.3f rate %.3f, letterbox %d\n", f, hud.fader_mode,
                   (double)hud.fader_alpha, (double)hud.fader_rate, hud.letterbox_state);
            fader_was = hud.fader_mode;
            letterbox_was = hud.letterbox_state;
        }
        if ((uint32_t)lua_err.count != err0) {
            printf("frame %4d: script error: %s\n", f, lua_err.msg);
            err0 = lua_err.count;
        }
        if (r) {
            printf("frame %4d: the level is over (status %d, next screen %d)\n", f, world_status, level_play.next);
            level_end();
            left = 1;
            break;
        }
    }
    uint64_t t2 = plat_ticks_us();
    printf("%s: %u frames in %.1f ms (%.3f ms a frame)%s\n", argv[2], level_frames,
           (double)(t2 - t1) / 1000.0, level_frames ? (double)(t2 - t1) / 1000.0 / level_frames : 0.0,
           left ? ", left the level" : "");
    int missing = 0;
    for (int i = 0; i < 512; i++) if (level_missing_calls[i]) missing++;
    printf("script commands not ported: %d kinds used", missing);
    for (int i = 0, k = 0; i < 512 && k < 80; i++)
        if (level_missing_calls[i]) { printf("%s %d (x%u)", k ? "," : ":", i, level_missing_calls[i]); k++; }
    printf("\n");
    int used = 0;
    for (int i = 0; i < 512; i++) if (level_command_calls[i]) used++;
    printf("script commands called: %d kinds", used);
    for (int i = 0, k = 0; i < 512 && k < 200; i++)
        if (level_command_calls[i]) { printf("%s %d (x%u)", k ? "," : ":", i, level_command_calls[i]); k++; }
    printf("\n");
    return 0;
}
