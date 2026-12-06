/* The level scripts' HUD commands (ClHud / ClHudData through the script table).
 *
 * Replaces (Xbox script functions, the command number in []): SetAuxHUD 0xad0a0 [262],
 * InitHelmsDeepHUDs 0xa7950 [361], ShowHelmsDeepHUDs 0xa7bb0 [362], HideHelmsDeepHUDs 0xa7c00
 * [363], IncHelmsDeepHUD 0xa7c50 [364], DecHelmsDeepHUD 0xa7ca0 [365], ShowVillagerRescue
 * 0xa7d00 [366], IncVillagerRescue 0xa7d20 [367], DecOrcHealth 0xa7d90 [368], InitOrcHealth
 * 0xa7db0 [370], ToggleLadderIndicator 0xa7f50 [381], SetHudMeterFlashRate 0xa7ea0 [395],
 * SetOrthancFloor 0xa7f10 [443], ToggleControllerButtonFlash 0xa8a60 [487], LetterBox 0xa3f20
 * [297], SetInGameFader 0xa6e40 [284] (and ClHud::setInGameFader 0xcf3b0). PS2: wSetAuxHUD
 * 0x1df830, wInitHelmsDeepHUDs 0x1dcf00, wDecHelmsDeepHUD 0x1dcd30, wLetterBox 0x2422f0, ...
 * The 17-top meter's wall damage: EventCreateHelmsDeepDamage 0xc68d0 (helms_deep_damage_create),
 * EventEnable / DisableHelmsDeepDamage 0xc68e0 / 0xc68f0 (helms_deep_damage_detection).
 *
 * Quirks kept: InitHelmsDeepHUDs reads its second argument and drops it, clamps the damage
 * fraction to 0..1, the delay to 1..100 and the flash time to 0.5..100; ShowHelmsDeepHUDs /
 * HideHelmsDeepHUDs look their object up and ignore it; SetAuxHUD's type names are compared
 * without case ("17Top", "Lurtz" ...), the bosses' other slots are emptied; SetInGameFader with
 * an unknown name hands the fade time's float BITS to setInGameFader as the mode (so 0.0 means
 * "all black"); ToggleControllerButtonFlash only takes buttons 0 - 2.
 * Deviations (the original writes through NULL / out of range): an aux bar (a SetAuxHUD type
 * that is not one of the named ones) for an unknown object is not made (logged); Inc /
 * DecHelmsDeepHUD with an
 * unknown name and ToggleLadderIndicator with an indicator outside 0 - 7 do nothing (logged);
 * LetterBox with an unknown name does nothing (the original jumps by a stale register).
 */
#include "hud.h"
#include "world/object.h"
#include "world/service.h"
#include "world/machine.h"   /* script_verify_* */
#include "script/lua.h"
#include "platform.h"

#include <string.h>

enum { TSTR = LUA_TSTRING, TNUM = LUA_TNUMBER };

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }
static Obj *arg_obj(vaddr L, int i) { return get_obj(arg_str(L, i)); }
static int arg_int(vaddr L, int i) { return lua_f2i(lua_tonumber(L, i)); }

/* the argument count, then each argument's type ('s' string, 'n' number) */
static int args(vaddr L, const char *types)
{
    if (!script_verify_num_args(L, (int)strlen(types))) return 0;
    for (int i = 0; types[i]; i++)
        if (!script_verify_arg_type(L, types[i] == 's' ? TSTR : TNUM, i + 1)) return 0;
    return 1;
}

/* setInGameFader 0xcf3b0 */
void hud_set_in_game_fader(float t, uint32_t mode)
{
    switch (mode) {
    case 0: hud.fader_mode = 0; hud.fader_alpha = 0.0f; break;
    case 1: hud.fader_mode = 1; hud.fader_alpha = 0.0f; hud.fader_rate = 1.0f / t; break;
    case 2: hud.fader_mode = 2; hud.fader_alpha = 1.0f; break;
    case 3: hud.fader_mode = 3; hud.fader_rate = 1.0f / t; hud.fader_alpha = 1.0f; break;
    default: break;
    }
}

/* SetAuxHUD(type, obj1, obj2, obj3, on) */
static int b_set_aux_hud(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "ssssn")) return 0;
    const char *type = arg_str(L, 1);
    Obj *o1 = arg_obj(L, 2), *o2 = arg_obj(L, 3), *o3 = arg_obj(L, 4);
    int on = arg_int(L, 5) != 0;
    static const struct { const char *name; int element, bosses; } T[] = {
        { "VillagerRescue", HUD_VILLAGERS, -1 }, { "OrcHealth", HUD_ORC_HEALTH, -1 },
        { "Controller", HUD_CONTROLLER, -1 }, { "Orthanc", HUD_ORTHANC, -1 },
        { "Saruman", HUD_SARUMAN, 1 }, { "Sharku", HUD_SHARKU, 1 }, { "Watcher", HUD_WATCHER, 1 },
        { "Troll", HUD_TROLL, 2 }, { "Lurtz", HUD_LURTZ, 2 }, { "Catapult", HUD_CATAPULT, 3 },
    };
    if (!strcasecmp(type, "17Top")) {
        hud_toggle_element(HUD_17TOP, on);
        helms_deep_damage_detection(on);
        return 0;
    }
    for (unsigned k = 0; k < sizeof T / sizeof *T; k++) {
        if (strcasecmp(type, T[k].name)) continue;
        if (T[k].bosses > 0) {
            hud_data.boss[0] = o1;
            hud_data.boss[1] = T[k].bosses >= 2 ? o2 : NULL;
            hud_data.boss[2] = T[k].bosses >= 3 ? o3 : NULL;
        }
        hud_toggle_element(T[k].element, on);
        return 0;
    }
    if (!o1) {   /* (an aux bar on nothing: the original's HUD then calls through NULL every frame) */
        plat_log(PLAT_LOG_WARN, "SetAuxHUD: no object '%s'", arg_str(L, 2));
        return 0;
    }
    hud_data_set_aux_obj(type, o1);
    hud_data_set_is_aux_on(on, o1);
    return 0;
}

/* InitHelmsDeepHUDs(master, -, meter max, damage fraction, number, full-meter object, its
 * target, delay, flash time, high-meter object) */
static int b_init_helms_deep_huds(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "snnnnssnns")) return 0;
    Obj *master = arg_obj(L, 1);
    (void)lua_tonumber(L, 2);
    int max = arg_int(L, 3);
    float frac = lua_tonumber(L, 4);
    if (frac > 1.0f) frac = 1.0f;
    else if (frac < 0.0f) frac = 0.0f;
    int number = arg_int(L, 5);
    Obj *o6 = arg_obj(L, 6), *o7 = arg_obj(L, 7);
    float delay = lua_tonumber(L, 8);
    if (delay > 100.0f) delay = 100.0f;
    else if (delay < 1.0f) delay = 1.0f;
    float flash = lua_tonumber(L, 9);
    if (flash > 100.0f) flash = 100.0f;
    else if (flash < 0.5f) flash = 0.5f;
    hud_set_17top_max_flash_time(flash);
    hud_set_17top_max(max);
    hud_set_17top_curr(0);
    Obj *o10 = arg_obj(L, 10);
    helms_deep_damage_create(master, frac, (uint32_t)number, o6, o7, delay, o10);
    return 0;
}

static int b_show_helms_deep_huds(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "s")) return 0;
    (void)arg_obj(L, 1);
    hud_enable_element(HUD_17TOP);
    helms_deep_damage_detection(1);
    return 0;
}

static int b_hide_helms_deep_huds(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "s")) return 0;
    (void)arg_obj(L, 1);
    hud_disable_element(HUD_17TOP);
    helms_deep_damage_detection(0);
    return 0;
}

/* Inc / DecHelmsDeepHUD(name): the object's +0x500 says it is counted on the 17-top meter */
static int b_inc_helms_deep_hud(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "s")) return 0;
    Obj *o = arg_obj(L, 1);
    if (!o) { plat_log(PLAT_LOG_WARN, "IncHelmsDeepHUD: no object '%s'", arg_str(L, 1)); return 0; }
    o->on_hud_meter = 1;
    hud_set_17top_curr(hud_17top_curr() + 1);
    return 0;
}

static int b_dec_helms_deep_hud(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "s")) return 0;
    Obj *o = arg_obj(L, 1);
    if (!o) { plat_log(PLAT_LOG_WARN, "DecHelmsDeepHUD: no object '%s'", arg_str(L, 1)); return 0; }
    if (o->on_hud_meter) {
        hud_set_17top_curr(hud_17top_curr() - 1);
        o->on_hud_meter = 0;
    }
    return 0;
}

static int b_show_villager_rescue(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 0)) hud_enable_element(HUD_VILLAGERS);
    return 0;
}

static int b_inc_villager_rescue(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 0)) hud_inc_villager_rescue();
    return 0;
}

static int b_dec_orc_health(vaddr L, int idx)
{
    (void)idx;
    if (script_verify_num_args(L, 0)) hud_dec_orc_health();
    return 0;
}

/* InitOrcHealth(count, kill time) */
static int b_init_orc_health(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "nn")) return 0;
    int n = arg_int(L, 1);
    float t = lua_tonumber(L, 2);
    hud_set_orc_health_max(n);
    hud_set_orc_health_curr(n);
    hud_set_orc_kill_timer_max(t);
    hud_set_orc_kill_timer_curr(t);
    return 0;
}

/* ToggleLadderIndicator(indicator, on) */
static int b_toggle_ladder_indicator(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "nn")) return 0;
    int i = arg_int(L, 1), on = arg_int(L, 2) != 0;
    if (i < 0 || i > 7) { plat_log(PLAT_LOG_WARN, "ToggleLadderIndicator: no indicator %d", i); return 0; }
    hud_toggle_ladder_indicator(i, on);
    return 0;
}

static int b_set_hud_meter_flash_rate(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "nn")) return 0;
    int e = arg_int(L, 1);
    hud_set_meter_flash_rate(e, lua_tonumber(L, 2));
    return 0;
}

static int b_set_orthanc_floor(vaddr L, int idx)
{
    (void)idx;
    if (args(L, "n")) hud_set_orthanc_floor(arg_int(L, 1));
    return 0;
}

static int b_toggle_controller_button_flash(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "nn")) return 0;
    int button = arg_int(L, 1);
    int on = lua_tonumber(L, 2) != 0.0f;
    if (button >= 0 && button <= 2) hud_toggle_controller_flash(button, on);
    return 0;
}

/* LetterBox("slide on" | "slide off" | "pop on" | "pop off"): sliding takes a second */
static int b_letter_box(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "s")) return 0;
    const char *s = arg_str(L, 1);
    if (!strcasecmp("pop on", s)) hud_letterbox_on(-1.0f);
    else if (!strcasecmp("pop off", s)) hud_letterbox_off(-1.0f);
    else if (!strcasecmp("slide on", s)) hud_letterbox_on(1.0f);
    else if (!strcasecmp("slide off", s)) hud_letterbox_off(1.0f);
    else plat_log(PLAT_LOG_WARN, "LetterBox: unknown '%s'", s);
    return 0;
}

/* SetInGameFader(seconds, "fade in" | "no black" | "fade out" | "all black") */
static int b_set_in_game_fader(vaddr L, int idx)
{
    (void)idx;
    if (!args(L, "ns")) return 0;
    float t = lua_tonumber(L, 1);
    const char *s = arg_str(L, 2);
    uint32_t mode;
    if (!strcasecmp("fade in", s)) mode = 1;
    else if (!strcasecmp("no black", s)) mode = 2;
    else if (!strcasecmp("fade out", s)) mode = 3;
    else if (!strcasecmp("all black", s)) mode = 0;
    else memcpy(&mode, &t, 4);
    hud_set_in_game_fader(t, mode);
    return 0;
}

void hud_bindings_install(void)
{
    lua_lib[262] = b_set_aux_hud;                     /* SetAuxHUD */
    lua_lib[361] = b_init_helms_deep_huds;            /* InitHelmsDeepHUDs */
    lua_lib[362] = b_show_helms_deep_huds;            /* ShowHelmsDeepHUDs */
    lua_lib[363] = b_hide_helms_deep_huds;            /* HideHelmsDeepHUDs */
    lua_lib[364] = b_inc_helms_deep_hud;              /* IncHelmsDeepHUD */
    lua_lib[365] = b_dec_helms_deep_hud;              /* DecHelmsDeepHUD */
    lua_lib[366] = b_show_villager_rescue;            /* ShowVillagerRescue */
    lua_lib[367] = b_inc_villager_rescue;             /* IncVillagerRescue */
    lua_lib[368] = b_dec_orc_health;                  /* DecOrcHealth */
    lua_lib[370] = b_init_orc_health;                 /* InitOrcHealth */
    lua_lib[381] = b_toggle_ladder_indicator;         /* ToggleLadderIndicator */
    lua_lib[395] = b_set_hud_meter_flash_rate;        /* SetHudMeterFlashRate */
    lua_lib[443] = b_set_orthanc_floor;               /* SetOrthancFloor */
    lua_lib[487] = b_toggle_controller_button_flash;  /* ToggleControllerButtonFlash */
    lua_lib[297] = b_letter_box;                      /* LetterBox */
    lua_lib[284] = b_set_in_game_fader;               /* SetInGameFader */
}
