/* The level scripts' commands about the hero's game: its stats, the checkpoint, the mission's
 * end and the hero-specific triggers.
 *
 * Replaces (Xbox script functions, the command number in []): ReportCurrentStance 0xac070
 * [181], SetStanceDamageMultipliers 0xac0b0 [182], GetCurStanceDamageMultiplier 0xa6920 [183],
 * SetRespawnId 0xb0fb0 [472], HeroSpecificTrigger 0xa6f60 [285], EndMission 0xa6370 [140].
 * PS2: wReportCurrentStance 0x1e35f0, wSetStanceDamageMultipliers 0x1e3520,
 * wGetCurStanceDamageMultiplier 0x1e3480, wSetRespawnId 0x1d7e70, wHeroSpecificTrigger
 * 0x1deff0, wEndMission 0x1e4c00. ClPlayer::getPlayerStats (0x98ee0) = the hero's ClPlayerStats.
 *
 * Quirks kept: ReportCurrentStance checks the argument count only; GetCurStanceDamageMultiplier
 * answers 0.25 unless asked about the player; SetRespawnId pushes nothing but returns 1 result
 * (the script gets its own argument back); the checkpoint keeps the player's maximum health
 * (vtable +0xa4), arrows (+0x304), this mission's experience (rounded down), its maximum,
 * the kills, the spawned count and the kills per grade. HeroSpecificTrigger triggers the name
 * given for the hero playing (Aragorn and Frodo the first, Legolas the second, Gimli the third)
 * with the number. EndMission takes 0, 1, 2, 5 and 6 (CYoGameData::setUpdateStatus 0xf1230 =
 * world_status); anything else is a script error.
 */
#include "player/player.h"
#include "world/gamedata.h"
#include "world/machine.h"   /* script_verify_*, script_error_reports */
#include "world/object.h"
#include "world/progression.h"
#include "world/service.h"
#include "script/lua.h"
#include "platform.h"

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }
static PlayerStats *player_stats(void) { return gcfg_stats(gcfg_hero()); }   /* 0x98ee0 */

static int b_report_current_stance(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1)) return 0;
    int kind = lua_f2i(lua_tonumber(L, 1));
    player_stats()->damage_kind = kind;
    return 0;
}

static int b_set_stance_damage_multipliers(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 3)) return 0;
    for (int i = 1; i <= 3; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    float a = lua_tonumber(L, 1), b = lua_tonumber(L, 2), c = lua_tonumber(L, 3);
    PlayerStats *s = player_stats();
    s->damage_mult[0] = a;
    s->damage_mult[1] = b;
    s->damage_mult[2] = c;
    return 0;
}

static int b_get_cur_stance_damage_multiplier(vaddr L, int idx)
{
    (void)idx;
    float m = 0.25f;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TSTRING, 1)) {
        Obj *o = get_obj(arg_str(L, 1));
        if (o == world.player) m = stats_damage_mult(player_stats());
    }
    lua_pushnumber(L, m);
    return 1;
}

void player_save_checkpoint(int id)
{
    RespawnData r;
    Obj *p = world.player;
    if (!p) return;
    r.v[0] = id;
    r.v[1] = actor_get_max_health(p);
    r.v[2] = p->arrow_count;
    PlayerStats *s = player_stats();
    r.v[3] = lua_f2i(s->mission_experience);
    r.v[4] = s->mission_max_experience;
    r.v[5] = s->enemies_killed;
    r.v[6] = s->enemies_spawned;
    for (int i = 0; i < 5; i++) r.v[7 + i] = s->grade_count[i];
    gcfg_set_respawn(&r);
}

static int b_set_respawn_id(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TNUMBER, 1))
        player_save_checkpoint(lua_f2i(lua_tonumber(L, 1)));
    return 1;
}

static int b_hero_specific_trigger(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TSTRING, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 4)) return 0;
    int hero = gcfg_hero();
    int which = hero == 2 ? 2 : hero == 3 ? 3 : 1;   /* (getHero answers 1 - 4) */
    const char *name = arg_str(L, which);
    int n = lua_f2i(lua_tonumber(L, 4));
    msg_trigger(get_obj(name), n);
    return 0;
}

static int b_end_mission(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    int n = lua_f2i(lua_tonumber(L, 1));
    if (n == 0 || n == 1 || n == 2 || n == 5 || n == 6) world_status = n;
    else {
        plat_log(PLAT_LOG_WARN, "Script: Unknown EndMission parameter");
        script_error_reports++;
    }
    return 0;
}

void player_bindings_install(void)
{
    lua_lib[181] = b_report_current_stance;              /* ReportCurrentStance */
    lua_lib[182] = b_set_stance_damage_multipliers;      /* SetStanceDamageMultipliers */
    lua_lib[183] = b_get_cur_stance_damage_multiplier;   /* GetCurStanceDamageMultiplier */
    lua_lib[472] = b_set_respawn_id;                     /* SetRespawnId */
    lua_lib[285] = b_hero_specific_trigger;              /* HeroSpecificTrigger */
    lua_lib[140] = b_end_mission;                        /* EndMission */
}
