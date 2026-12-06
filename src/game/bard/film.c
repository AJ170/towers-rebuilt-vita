/* Films and the scripts' cinematic objects (see film.h). Written from the PS2 functions
 * (names) and the Xbox ones: playModal 0xe8b70, setupSoundTrans 0xe8b30 (the cue table at
 * 0x17c730), playMidGameFmv 0x7c1a0, ClGameModePlay's film step 0x7c9f5, PlayFMV 0xac900;
 * ClCinematicObj PS2 0x241eb0-0x242430 (cinematicPlay 0x241f00, the bindings 0x242270 /
 * 0x2422b0 / 0x242430).
 *
 * Not like the Xbox: the Xbox's player is modal (it runs its own loop until the film ends);
 * here the game's frame loop calls bard_film_frame and draws plat_movie_texture. The time is
 * the platform's (where the video is) when it gives one, else the frames' sum.
 */
#include "bard/film.h"
#include "bard/bard.h"
#include "script/lua.h"
#include "world/gamedata.h"
#include "world/machine.h"
#include "world/object.h"
#include "vm.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

FilmHooks film_hooks;

/* the films' sound effects (Xbox 0x17c730: name, 4 x {effect, second, volume}; -1 none) */
static const struct { const char *name; struct { int id; float at, vol; } c[4]; } cues[] = {
    { "MONT", { { 2900, 179.0f, 1.0f }, { 2465, 179.0f, 1.0f }, { 513, 179.1f, 1.0f }, { 225, 179.0f, 1.0f } } },
    { "WEA1_2", { { 1714, 33.5f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "GAT1_1", { { 2910, 16.95f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "BAL1_1", { { 1570, 22.4f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "BAL1_2", { { 1424, 10.76f, 1.0f }, { 2918, 10.5f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "BAL1_3", { { 1429, 6.8f, 1.0f }, { 1406, 6.75f, 1.0f }, { 1427, 7.0f, 0.5f }, { -1, 0, 1 } } },
    { "HAL2_1", { { 42, 35.9f, 0.7f }, { 45, 36.87f, 0.7f }, { 2950, 36.6f, 0.5f }, { 2951, 36.8f, 0.14f } } },
    { "AMO1_2", { { 221, 6.6f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "FAN1_1", { { 2497, 32.8f, 0.4f }, { -1, 0, 1 }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "ROH2_1", { { 2960, 24.9f, 1.0f }, { 824, 25.8f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "ROH3_1", { { 2920, 7.0f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "TOP1_1", { { 2930, 106.8f, 1.0f }, { 513, 107.0f, 0.4f }, { 514, 107.0f, 0.5f }, { -1, 0, 1 } } },
    { "HOL1_1", { { 2930, 9.1f, 1.0f }, { -1, 0, 1 }, { -1, 0, 1 }, { -1, 0, 1 } } },
    { "YAR1_1", { { 2466, 8.0f, 1.0f }, { 2352, 8.5f, 1.0f }, { 2477, 8.0f, 1.0f }, { -1, 0, 1 } } },
};

void bard_film_path(char *out, int size, const char *name)
{
    int n = snprintf(out, (size_t)size, "video/%s.mp4", name);
    for (int i = 6; i < n && i < size; i++) out[i] = (char)tolower((unsigned char)out[i]);
}

int bard_film_open(BardFilm *f, const char *name, int skip, void *subtitle)
{
    memset(f, 0, sizeof *f);
    f->cue = -1;
    if (!name) return 0;   /* "ERROR: playModal() - null file name passed in." */
    for (int i = 0; i < (int)(sizeof cues / sizeof cues[0]); i++)
        if (!strcasecmp(cues[i].name, name)) f->cue = i;
    char path[96];
    bard_film_path(path, sizeof path, name);
    if (plat_movie_open(path) != 0) return 0;   /* "ERROR: BinkOpen()" */
    f->playing = 1;
    f->skip = skip;
    f->first = 1;
    f->subtitle = subtitle;
    f->held_sound = film_hooks.sound_held ? !film_hooks.sound_held() : 0;
    if (f->held_sound && film_hooks.hold_sound) film_hooks.hold_sound(1);
    return 1;
}

void bard_film_close(BardFilm *f)
{
    if (!f->playing) return;
    plat_movie_close();
    if (f->held_sound && film_hooks.hold_sound) film_hooks.hold_sound(0);
    f->playing = 0;
}

int bard_film_frame(BardFilm *f, float dt, int skip_pressed)
{
    if (!f->playing) return 0;
    if (f->skip != FILM_NO_SKIP && skip_pressed) {
        bard_film_close(f);
        return 0;
    }
    if (plat_movie_update() == 0) {   /* the last frame shown */
        bard_film_close(f);
        return 0;
    }
    uint64_t ms = plat_movie_time_ms();
    if (ms) f->time = (float)ms * 0.001f;
    else if (!f->first) f->time += dt;
    f->first = 0;
    if (f->subtitle && film_hooks.subtitle) film_hooks.subtitle(f->subtitle, f->time);
    if (f->cue >= 0)
        for (int i = 0; i < 4; i++) {
            int id = cues[f->cue].c[i].id;
            float at = cues[f->cue].c[i].at;
            if (id > 0 && at <= f->time && f->last < at && film_hooks.sfx) film_hooks.sfx(id, cues[f->cue].c[i].vol);
        }
    f->last = f->time;
    return 1;
}

/* ---- the level's mid-game films --------------------------------------------------------- */

char bard_mid_film[0x24];
struct Obj *bard_mid_film_obj;

void bard_film_request(const char *name, struct Obj *o)
{
    snprintf(bard_mid_film, sizeof bard_mid_film, "%s", name);   /* (the Xbox copies it whole) */
    bard_mid_film_obj = o;
}

int bard_film_mid_game_start(BardFilm *f)
{
    if (!bard_mid_film[0]) return 0;
    if (film_hooks.level_sound) film_hooks.level_sound(0);
    if (film_hooks.hold_sound) film_hooks.hold_sound(0);
    int seen = gcfg_fmv_played(bard_mid_film);
    if (!bard_film_open(f, bard_mid_film, seen ? FILM_SKIP_ANY : FILM_NO_SKIP, NULL)) {
        bard_film_mid_game_end();
        return 0;
    }
    return 1;
}

void bard_film_mid_game_end(void)
{
    gcfg_set_fmv_played(bard_mid_film);
    if (film_hooks.level_sound) film_hooks.level_sound(1);
    if (film_hooks.hold_sound) film_hooks.hold_sound(1);
    bard_mid_film[0] = 0;
    if (bard_mid_film_obj && film_hooks.mid_game_done) film_hooks.mid_game_done(bard_mid_film_obj);
}

/* ---- ClCinematicObj ---------------------------------------------------------------------- */

int bard_language_level;
BardCine *(*bard_cine_of)(struct Obj *o);
int (*bard_player_alive)(void);

static int32_t blend_kind(const char *s)
{
    if (s && !strcasecmp(s, "Cut")) return 0;
    if (s && !strcasecmp(s, "Lerp")) return 1;
    return 0;
}

/* cinematicPlay (0x241f00): not while an exclusive cinematic runs; the camera's blends in and
 * out, the subtitles of the language (English when it has none), then ClBard::start */
void bard_cine_play(BardCine *c, const BardCineParams *p)
{
    if (bard_exclusive_mode()) return;   /* "...cinematic while in exclusive mode!" */
    c->in_kind = blend_kind(p->in);
    c->in_time = p->in_time;
    c->out_kind = blend_kind(p->out);
    c->out_time = p->out_time;
    BardParams bp = { 0 };
    bp.flags = p->flags & 7;
    bp.brx = c->brx;
    bp.subtitle = bard_language_level == 1 ? c->subtitle[1] : bard_language_level == 2 ? c->subtitle[2] : NULL;
    if (!bp.subtitle) bp.subtitle = c->subtitle[0];
    bp.assets = c->assets;
    bp.asset_count = c->asset_count;
    bp.cine_obj = c;
    c->linked = p->linked;
    bard_start(&bp);
}

void bard_cine_stop(BardCine *c) { bard_stop_specific(c->brx); }
void bard_cine_preload(BardCine *c, int wait) { bard_preload(c->brx, wait); }

void bard_cine_ended(BardCine *c)
{
    if (c->obj) msg_defer_simple(MSG_CINEMATIC_END, c->obj, c->obj, 0);
}

/* ---- the scripts' commands --------------------------------------------------------------- */

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

static BardCine *current(void) { return bard_cine_of && script_current_obj ? bard_cine_of(script_current_obj) : NULL; }

/* CinematicPlay (0x242430): (exclusive, keep others, blend in, its time, blend out, its time,
 * hide, only with the player alive, [object]) */
static int b_cinematic_play(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 9)) return 0;
    static const int ty[8] = { LUA_TNUMBER, LUA_TNUMBER, LUA_TSTRING, LUA_TNUMBER, LUA_TSTRING, LUA_TNUMBER, LUA_TNUMBER, LUA_TNUMBER };
    for (int i = 0; i < 8; i++)
        if (!script_verify_arg_type(L, ty[i], i + 1)) return 0;
    if (lua_type(L, 9) != LUA_TNIL && !script_verify_arg_type(L, LUA_TSTRING, 9)) return 0;
    BardCine *c = current();
    BardCineParams p = { 0 };
    p.flags = (uint8_t)((lua_tonumber(L, 1) != 0.0f) | (lua_tonumber(L, 2) != 0.0f) << 1 | (lua_tonumber(L, 7) != 0.0f) << 2);
    p.in = arg_str(L, 3);
    p.in_time = lua_tonumber(L, 4);
    p.out = arg_str(L, 5);
    p.out_time = lua_tonumber(L, 6);
    p.linked = lua_type(L, 9) == LUA_TSTRING ? get_obj(arg_str(L, 9)) : NULL;
    if (lua_tonumber(L, 8) != 0.0f && bard_player_alive && !bard_player_alive()) return 0;
    if (c) bard_cine_play(c, &p);
    return 0;
}

static int b_cinematic_stop(vaddr L, int idx)
{
    (void)idx;
    BardCine *c = current();
    if (script_verify_num_args(L, 0) && c) bard_cine_stop(c);
    return 0;
}

static int b_cinematic_preload(vaddr L, int idx)
{
    (void)idx;
    BardCine *c = current();
    if (script_verify_num_args(L, 0) && c) bard_cine_preload(c, 0);
    return 0;
}

/* PlayFMV (0xac900): (name, [object name]) - the object (else the script's own) must have
 * +0x124 bit 1 */
static int b_play_fmv(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    if (lua_type(L, 2) != LUA_TNIL && !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    struct Obj *o = script_current_obj;
    if (lua_type(L, 2) == LUA_TSTRING) o = get_obj(arg_str(L, 2));
    if (o && (o->flags114 & OBJ_IS_SCRIPT)) bard_film_request(arg_str(L, 1), o);
    return 0;
}

void bard_bindings_install(void)
{
    lua_lib[173] = b_cinematic_play;      /* CinematicPlay */
    lua_lib[216] = b_play_fmv;            /* PlayFMV */
    lua_lib[300] = b_cinematic_stop;      /* CinematicStop */
    lua_lib[301] = b_cinematic_preload;   /* CinematicPreload */
}
