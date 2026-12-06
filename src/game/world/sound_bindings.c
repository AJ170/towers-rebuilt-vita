/* The scripts' sound commands (Lua bindings 101-121, 228, 315, 316, 425; Xbox binding table
 * 0x1755e0). Their arguments are checked as ClScriptVM's VerifyNumArgs / VerifyArgType do.
 *
 * A sound's handle (and an emitter's) goes to Lua as a number whose float bits ARE the handle
 * (the Xbox pushes the 32-bit value as the float argument of lua_pushnumber), and comes back the
 * same way. An emitter's handle is its Xbox address (0x43bd80 + 0x28 x its slot), so the scripts
 * see the same numbers as on the Xbox.
 *
 * Quirks kept: SetEmitterPos turns its handle into an integer (cut towards zero) instead of
 * taking its bits, so it never finds the emitter; SetMusicTrack, SetAmbientTrack,
 * SetCoreMusicTrack, SetCombatMusicTrack (109, 110, 114, 115) do nothing on the Xbox and are not
 * registered here. When an argument check fails the Xbox goes on with whatever was on its stack
 * (PlaySound's 8- and 6-argument forms, RegisterEmitter): here nothing is played.
 *
 * Not ported: ToggleSoundPath (108: ClSoundPath objects, 0xc54a0).
 */
#include "sound.h"
#include "music.h"
#include "machine.h"
#include "object.h"
#include "platform.h"
#include "script/lua.h"
#include "vm.h"

#include <string.h>

#define EMITTER_VA 0x0043BD80u     /* the Xbox address of emitter 0 (the handles scripts get) */

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

static uint32_t bits_of(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float float_of(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

static SndEmitter *emitter_of(uint32_t h)
{
    if (h < EMITTER_VA || (h - EMITTER_VA) % 0x28u) return NULL;
    uint32_t i = (h - EMITTER_VA) / 0x28u;
    return i < SND_EMITTERS ? &sound.emitter[i] : NULL;
}

static uint32_t handle_of(const SndEmitter *e)
{
    return e ? EMITTER_VA + 0x28u * (uint32_t)(e - sound.emitter) : 0;
}

static int nums(vaddr L, int from, int to)
{
    for (int i = from; i <= to; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    return 1;
}

/* PlaySound 0xb3760: (id, x, y, z, volume, dropoff, pitch lo, pitch hi) - a random pitch;
 * (id, x, y, z, volume, dropoff); (object, id, volume) - at the object. Sound 0x952 always loops.
 * Returns the sound's handle. */
static int b_play_sound(vaddr L, int idx)
{
    (void)idx;
    int n = lua_gettop(L);
    int id;
    float vol, pitch = 0.0f, drop = -1.0f, pos[4];
    if (n == 8 || n == 6) {
        if (!nums(L, 1, n)) { lua_pushnumber(L, 0.0f); return 1; }
        id = lua_f2i(lua_tonumber(L, 1));
        pos[0] = lua_tonumber(L, 2);
        pos[1] = lua_tonumber(L, 3);
        pos[2] = lua_tonumber(L, 4);
        pos[3] = 1.0f;
        vol = lua_tonumber(L, 5);
        drop = lua_tonumber(L, 6);
        if (n == 8) {
            float lo = lua_tonumber(L, 7), hi = lua_tonumber(L, 8);
            sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;   /* SfRandf 0xf8980 */
            double r = (double)(sf_rand_seed & 0x7FFFFFFFu) * (double)4.656612873077393e-10f;
            pitch = (float)(((double)hi - lo) * r + lo);
        }
    } else if (n == 3) {
        if (!script_verify_arg_type(L, LUA_TSTRING, 1) || !nums(L, 2, 3)) { lua_pushnumber(L, 0.0f); return 1; }
        Obj *o = get_obj(arg_str(L, 1));
        id = lua_f2i(lua_tonumber(L, 2));
        vol = lua_tonumber(L, 3);
        if (!o) {                       /* (the Xbox reads the position through NULL) */
            plat_log(PLAT_LOG_WARN, "PlaySound: no object '%s'\n", arg_str(L, 1));
            lua_pushnumber(L, 0.0f);
            return 1;
        }
        pos[0] = o->pos.x;
        pos[1] = o->pos.y;
        pos[2] = o->pos.z;
        pos[3] = 1.0f;
    } else {
        lua_pushnil(L);
        return 1;
    }
    if (id == 0x952) {
        lua_pushnumber(L, float_of(sound_play_sfx_loop(id, vol, pitch, pos, drop, 0)));
        return 1;
    }
    lua_pushnumber(L, float_of(sound_play_sfx(id, vol, pitch, pos, drop, 0, 0)));
    return 1;
}

static int b_stop_sound(vaddr L, int idx)                                 /* 0xb3200 */
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TNUMBER, 1))
        sound_stop(bits_of(lua_tonumber(L, 1)));
    return 0;
}

static int b_is_sound_playing(vaddr L, int idx)                           /* 0xb3250 */
{
    (void)idx;
    int on = 0;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TNUMBER, 1))
        on = sound_is_playing(bits_of(lua_tonumber(L, 1)));
    lua_pushnumber(L, (float)on);
    return 1;
}

/* RegisterEmitter 0xb3ba0: (id, x, y, z, on, volume, dropoff) -> the emitter's handle */
static int b_register_emitter(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 7)) { lua_pushnil(L); return 1; }
    if (!nums(L, 1, 7)) { lua_pushnumber(L, 0.0f); return 1; }
    float pos[4] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), 1.0f };
    SndEmitter *e = sound_emitter_add(lua_f2i(lua_tonumber(L, 1)), pos, lua_f2i(lua_tonumber(L, 5)),
                                      lua_tonumber(L, 6), lua_tonumber(L, 7));
    lua_pushnumber(L, float_of(handle_of(e)));
    return 1;
}

static int b_start_emitter(vaddr L, int idx)                              /* 0xb32c0 */
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TNUMBER, 1))
        sound_emitter_on(emitter_of(bits_of(lua_tonumber(L, 1))), 1);
    return 0;
}

static int b_stop_emitter(vaddr L, int idx)                               /* 0xb3310 */
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TNUMBER, 1))
        sound_emitter_on(emitter_of(bits_of(lua_tonumber(L, 1))), 0);
    return 0;
}

static int b_is_emitter_playing(vaddr L, int idx)                         /* 0xb3360 */
{
    (void)idx;
    int on = 0;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TNUMBER, 1))
        on = sound_emitter_is_on(emitter_of(bits_of(lua_tonumber(L, 1))));
    lua_pushnumber(L, (float)on);
    return 1;
}

static int b_set_emitter_pos(vaddr L, int idx)                            /* 0xb3e60 */
{
    (void)idx;
    if (!script_verify_num_args(L, 4) || !nums(L, 1, 4)) return 0;
    float pos[4] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), 1.0f };
    /* (the handle cut to an integer, not its bits: a real handle is a tiny number -> 0) */
    sound_emitter_move(emitter_of((uint32_t)lua_f2i(lua_tonumber(L, 1))), pos);
    return 0;
}

static int b_set_sfx_volume(vaddr L, int idx)                             /* 0xb3450 */
{
    (void)idx;
    if (script_verify_num_args(L, 2) && nums(L, 1, 2))
        sound_set_ingame_volume(lua_tonumber(L, 1), lua_tonumber(L, 2));
    return 0;
}

static int b_set_dfx(vaddr L, int idx)                                    /* 0xb33d0 */
{
    (void)idx;
    if (script_verify_num_args(L, 2) && nums(L, 1, 2))
        sound_set_dfx(lua_f2i(lua_tonumber(L, 1)), lua_tonumber(L, 2));
    return 0;
}

static int b_set_sfx_dropoff(vaddr L, int idx)                            /* 0xb34c0 */
{
    (void)idx;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TNUMBER, 1))
        sound_set_default_dropoff(lua_tonumber(L, 1));
    return 0;
}

/* PlayStream 0xb3510: (name, at the next cue, looped, fade ms [, object to Trigger(40)]) */
static int b_play_stream(vaddr L, int idx)
{
    (void)idx;
    int n = lua_gettop(L);
    if (n != 4 && n != 5) {
        plat_log(PLAT_LOG_WARN, "Expected either 4 or 5 argument(s), got %d\n", n);
        script_error_reports++;
        return 0;
    }
    const char *oname = NULL;
    if (script_verify_num_args(L, 5) && lua_type(L, 5) == LUA_TSTRING) oname = arg_str(L, 5);
    if (!script_verify_arg_type(L, LUA_TSTRING, 1) || !nums(L, 2, 4)) return 0;
    int at_cue = lua_f2i(lua_tonumber(L, 2)), looped = lua_f2i(lua_tonumber(L, 3));
    int fade = lua_f2i(lua_tonumber(L, 4));
    if (oname) {
        Obj *o = get_obj(oname);
        if (o) msg_trigger(o, 0x28);
    }
    music_play(arg_str(L, 1), at_cue ? 2 : 1, looped != 0, fade);
    return 0;
}

/* SetTrackVolume 0xb3660: (index, track, volume, rate, flag); index and flag unused */
static int b_set_track_volume(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !nums(L, 1, 5)) return 0;
    music_set_track_volume(lua_f2i(lua_tonumber(L, 2)), lua_tonumber(L, 3), lua_tonumber(L, 4));
    return 0;
}

/* PlayStreamingOneshot 0xb3f30: (name, x, y, z, dropoff, placed, voice, object or nil, trigger) */
static int b_play_streaming_oneshot(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 9) || !script_verify_arg_type(L, LUA_TSTRING, 1) || !nums(L, 2, 7) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 9)) return 0;
    if (music_oneshot_playing() || music.oneshot_blocked) return 0;
    float pos[4] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), 1.0f };
    float drop = lua_tonumber(L, 5);
    int placed = lua_tonumber(L, 6) != 0.0f, voice = lua_tonumber(L, 7) != 0.0f;
    Obj *o = NULL;
    if (lua_tostring(L, 8)) o = get_obj(arg_str(L, 8));
    int trig = lua_f2i(lua_tonumber(L, 9));
    music_oneshot(arg_str(L, 1), placed ? pos : NULL, drop, voice, o, trig);
    if (voice && sound_hooks.voice_line) sound_hooks.voice_line(arg_str(L, 1));
    return 0;
}

static int b_release_all_music_spawners(vaddr L, int idx)                 /* 0xb3440 -> 0xc3480 */
{
    (void)L; (void)idx;
    sound.music_enemies = sound.music_allies = 0;
    return 0;
}

/* RegisterMusicSpawner 0xb3d80: (object, enemy): actors and spawners join the combat-music
 * lists (registerMusicObject 0xc3490, 30 each); a music-change object gets Trigger(9) */
static int b_register_music_spawner(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    int enemy = lua_tonumber(L, 2) != 0.0f;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o) return 0;
    uint32_t f = o->flags114;
    if (!(f >> 9 & 1) && !(f >> 11 & 1)) {
        if (f >> 19 & 1) msg_trigger(o, 9);
        else plat_log(PLAT_LOG_WARN, "MusicChange object connected to object that is neither an actor, spawner, or other MusicChangeObject\n");
        return 0;
    }
    Sound *s = &sound;
    if (enemy) {
        if (s->music_enemies > 0x1d) plat_log(PLAT_LOG_WARN, "registerMusicObj: no more enemy objects\n");
        else s->music_enemy[s->music_enemies++] = o;
    } else {
        if (s->music_allies > 0x1d) plat_log(PLAT_LOG_WARN, "registerMusicObj: no more ally objects\n");
        else s->music_ally[s->music_allies++] = o;
    }
    return 0;
}

/* PlayBodyfallSound 0xb4150: an actor gets the AnimTrigger of kind 7 (0xc7690) */
static int b_play_bodyfall(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o || !(o->flags114 & OBJ_IS_ACTOR)) return 0;
    Msg *m = msg_alloc();
    if (!m) return 0;
    m->type = 0x2d;
    m->target = o;
    m->trig.kind = 7;
    m->trig.frame = 0;         /* (the frame counter 0x4b8b94: not kept by the port yet) */
    m->trig.value = 0;
    m->trig.vec[0] = m->trig.vec[1] = m->trig.vec[2] = 0.0f;
    m->trig.vec[3] = 1.0f;
    m->trig.sound = -1;
    m->trig.sound_word = 0;
    m->trig.volume = 1.0f;
    m->trig.anim = 0;
    m->trig.data = NULL;
    msg_defer(m);
    return 0;
}

/* Start / StopSwordPowerupSound 0xa7260 / 0xa72b0: only for the player */
static int b_sword_powerup(vaddr L, int start)
{
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    if (get_obj(arg_str(L, 1)) != world.player) return 0;
    if (start) sound_charge_start();
    else sound_charge_stop();
    return 0;
}
static int b_start_sword_powerup(vaddr L, int idx) { (void)idx; return b_sword_powerup(L, 1); }
static int b_stop_sword_powerup(vaddr L, int idx) { (void)idx; return b_sword_powerup(L, 0); }

void sound_bindings_install(void)
{
    lua_lib[101] = b_play_sound;                 /* PlaySound */
    lua_lib[102] = b_stop_sound;                 /* StopSound */
    lua_lib[103] = b_is_sound_playing;           /* IsSoundPlaying */
    lua_lib[104] = b_register_emitter;           /* RegisterEmitter */
    lua_lib[105] = b_start_emitter;              /* StartEmitter */
    lua_lib[106] = b_stop_emitter;               /* StopEmitter */
    lua_lib[107] = b_is_emitter_playing;         /* IsEmitterPlaying */
    lua_lib[111] = b_set_dfx;                    /* SetDfx */
    lua_lib[112] = b_release_all_music_spawners; /* ReleaseAllMusicSpawners */
    lua_lib[113] = b_register_music_spawner;     /* RegisterMusicSpawner */
    lua_lib[117] = b_play_streaming_oneshot;     /* PlayStreamingOneshot */
    lua_lib[118] = b_set_sfx_volume;             /* SetSfxVolume */
    lua_lib[119] = b_set_sfx_dropoff;            /* SetSfxDropoff */
    lua_lib[120] = b_play_stream;                /* PlayStream */
    lua_lib[121] = b_set_track_volume;           /* SetTrackVolume */
    lua_lib[228] = b_set_emitter_pos;            /* SetEmitterPos */
    lua_lib[315] = b_start_sword_powerup;        /* StartSwordPowerupSound */
    lua_lib[316] = b_stop_sword_powerup;         /* StopSwordPowerupSound */
    lua_lib[425] = b_play_bodyfall;              /* PlayBodyfallSound */
}
