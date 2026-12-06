/* Script commands for pickups and blasts, and ClGameObj::dropPickup.
 *
 * Replaces (PS2 / Xbox): wSpawnPickup 0x1e24f0 / 0xac830 (binding 215), wDropPickup 0x1e3210 /
 * 0xac2c0 (199), wHandPlacePickup 0x1d81c0 / 0xafd80 (468, HandPlacedPickup), wPlayerNeedsPickup
 * 0x1d8360 / 0xa8870 (464), wSetBlast 0x1e2910 / 0xb10d0 (206), wSetBlastThrowParams 0x1deed0 /
 * 0xad590 (293); ClGameObj::dropPickup 0x27fa60 / 0x8cad0.
 *
 * - SpawnPickup(name): a pickup object (flags114 bit 10) set up at its own place as its own type
 *   (a pickup class 10-13 resolved by ClPlayerStats::getPickupFromPickupClass; nothing for -1 / 9)
 *   and spawned. DropPickup(name): the object (flags114 bit 4) drops its pickup (dropPickup: its
 *   drop_type, resolved the same way, generated where it stands while gDropPickups is set).
 * - HandPlacedPickup(name, n): the pickup's flag bit 3 (never times out) = n != 0.
 * - PlayerNeedsPickup(name): 1 if the pickup is of use to the player now, else 0 (also 0 after
 *   wrong arguments).
 * - SetBlast(type, x, y, z, particle, blast[, name]): a blast of `type` at (x, y, z) when `blast`
 *   is not 0 (owned by the named object), and the particle effect there for 3 s. With a trigger
 *   (record type 5) named, the trigger is moved to the point instead (hook) and put back at the
 *   head of its list, and nothing else happens.
 * - SetBlastThrowParams(a, b, x, y, z): kept for CActor's blast reaction (Xbox 0x834b0).
 * Quirks kept: SetBlast with six arguments needs exactly six (with more it wants a seventh
 * string); every command checks its argument count and types like the others (VerifyNumArgs /
 * VerifyArgType report it). The Xbox reads through NULL for unknown names in HandPlacedPickup and
 * PlayerNeedsPickup; the port does nothing / answers 0.
 */
#include "pickup.h"
#include "blast.h"
#include "gamedata.h"
#include "machine.h"
#include "script/lua.h"
#include "../fx/pfx.h"

#include <string.h>

uint8_t pickup_drops_enabled = 1;   /* gDropPickups (Xbox 0x1b0bfd) */
BlastThrowParams blast_throw_params;
ItemHooks item_hooks;

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

/* a pickup class (10-13) resolved for the player now; -1 / 9 = none */
static int resolve_type(int t)
{
    if (t == 10 || t == 11 || t == 12 || t == 13) t = stats_pickup_from_class(t);
    return t;
}

void gameobj_drop_pickup(Obj *o)                                             /* 0x8cad0 */
{
    if (!pickup_drops_enabled) return;
    int t = resolve_type(o->drop_type);
    if (t == -1 || t == 9) return;
    float at[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    pickup_generate(at, at, t);
}

static int b_spawn_pickup(vaddr L, int idx)                                  /* 0xac830 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (!o || !(o->flags114 & OBJ_IS_PICKUP) || o->cls != &pickup_class) return 0;
    PickupObj *p = (PickupObj *)o;
    int t = resolve_type(p->type);
    if (t == -1 || t == 9) return 0;
    float at[4] = { o->pos.x, o->pos.y, o->pos.z, p->pos_w };
    pickup_setup(p, at, t);
    pickup_spawn(p);
    return 0;
}

static int b_drop_pickup(vaddr L, int idx)                                   /* 0xac2c0 */
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    if (o && (o->flags114 & OBJ_IS_GAME)) gameobj_drop_pickup(o);
    return 0;
}

static int b_hand_placed_pickup(vaddr L, int idx)                            /* 0xafd80 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    float n = lua_tonumber(L, 2);
    if (!o || o->cls != &pickup_class) return 0;   /* (the Xbox writes through NULL) */
    PickupObj *p = (PickupObj *)o;
    p->flags = (p->flags & ~8u) | (n != 0.0f ? 8u : 0u);
    return 0;
}

static int b_player_needs_pickup(vaddr L, int idx)                           /* 0xa8870 */
{
    (void)idx;
    float r = 0.0f;
    if (script_verify_num_args(L, 1) && script_verify_arg_type(L, LUA_TSTRING, 1)) {
        Obj *o = get_obj(arg_str(L, 1));
        if (o && o->cls == &pickup_class && pickup_is_useful((PickupObj *)o)) r = 1.0f;
    }
    lua_pushnumber(L, r);
    return 1;
}

static void blast_particle(int32_t id, const float at[4])
{
    static const float rot[3] = { 0.0f, 0.0f, 0.0f };
    if (item_hooks.particle) item_hooks.particle(id, at);
    else pfx_generate(id, at, rot, 3.0f);
}

static int b_set_blast(vaddr L, int idx)                                     /* 0xb10d0 */
{
    (void)idx;
    int with_name = lua_gettop(L) >= 7;
    if (!with_name && lua_gettop(L) != 6) return 0;
    for (int i = 1; i <= 6; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    if (with_name && !script_verify_arg_type(L, LUA_TSTRING, 7)) return 0;
    float at[4] = { lua_tonumber(L, 2), lua_tonumber(L, 3), lua_tonumber(L, 4), 1.0f };
    int type = lua_f2i(lua_tonumber(L, 1));
    int blast = lua_f2i(lua_tonumber(L, 6));
    if (!with_name) {
        int particle = lua_f2i(lua_tonumber(L, 5));
        if (blast) blast_create(type, at, NULL);
        blast_particle(particle, at);
        return 0;
    }
    Obj *o = get_obj(arg_str(L, 7));
    if (blast && o) {
        if (o->type == OBJT_TRIGGER) {   /* the trigger moves to the point: out of the lists and back */
            world_unregister(o, OBJT_TRIGGER);
            if (item_hooks.trigger_move) item_hooks.trigger_move(o, at);
            world_register(o);
            return 0;
        }
        blast_create(type, at, o);
    }
    blast_particle(lua_f2i(lua_tonumber(L, 5)), at);
    return 0;
}

static int b_set_blast_throw_params(vaddr L, int idx)                        /* 0xad590 */
{
    (void)idx;
    if (!script_verify_num_args(L, 5)) return 0;
    for (int i = 1; i <= 5; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    blast_throw_params.a = lua_tonumber(L, 1);
    blast_throw_params.b = lua_tonumber(L, 2);
    blast_throw_params.dir[0] = lua_tonumber(L, 3);
    blast_throw_params.dir[1] = lua_tonumber(L, 4);
    blast_throw_params.dir[2] = lua_tonumber(L, 5);
    blast_throw_params.dir[3] = 1.0f;
    return 0;
}

void item_bindings_install(void)
{
    lua_lib[215] = b_spawn_pickup;            /* SpawnPickup */
    lua_lib[199] = b_drop_pickup;             /* DropPickup */
    lua_lib[468] = b_hand_placed_pickup;      /* HandPlacedPickup */
    lua_lib[464] = b_player_needs_pickup;     /* PlayerNeedsPickup */
    lua_lib[206] = b_set_blast;               /* SetBlast */
    lua_lib[293] = b_set_blast_throw_params;  /* SetBlastThrowParams */
}
