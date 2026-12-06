/* The level scripts' spawner commands (ClSpawner / ClSiegeLadder, spawner.c).
 *
 * Replaces (Xbox script functions, the command number in []): SpawnAnObject 0xab520 [156],
 * AddToSpawnPool 0xa6480 [157], IsSpawnedGuyAlive 0xa6690 [246], RemoveFromSpawnPool 0xa6520
 * [299]. PS2: wSpawnAnObject 0x1e4ac0, wAddToSpawnPool 0x1e49f0, wIsSpawnedGuyAlive 0x1e4620,
 * wRemoveFromSpawnPool 0x1e4930.
 *
 * Quirks kept: SpawnAnObject works on the CURRENT script object and takes an optional kind
 * (1 or 2, anything else 0); it answers the spawned object's name or nil. AddToSpawnPool and
 * IsSpawnedGuyAlive always answer 1 / 0 (0 when an argument is wrong). RemoveFromSpawnPool
 * pushes nothing: it returns 1 result when the object was removed, so the script gets the top
 * of the stack (its last argument), else none.
 * Deviations: the original calls the spawner's code on whatever object the name gives (and
 * IsSpawnedGuyAlive reads through NULL for an unknown spawner); here an object that is not a
 * spawner (or none) answers 0 / does nothing.
 */
#include "spawner.h"
#include "machine.h"   /* script_verify_* */
#include "script/lua.h"

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }
static Obj *arg_obj(vaddr L, int i) { return get_obj(arg_str(L, i)); }
static Obj *arg_spawner(vaddr L, int i)
{
    Obj *o = arg_obj(L, i);
    return o && o->spawner ? o : NULL;
}

static int two_names(vaddr L)
{
    return script_verify_num_args(L, 2) && script_verify_arg_type(L, LUA_TSTRING, 1) &&
           script_verify_arg_type(L, LUA_TSTRING, 2);
}

static int b_spawn_an_object(vaddr L, int idx)
{
    (void)idx;
    Obj *cur = script_current_obj;
    int kind = 0;
    if (lua_gettop(L) == 1 && script_verify_arg_type(L, LUA_TNUMBER, 1)) {
        int n = lua_f2i(lua_tonumber(L, 1));
        if (n == 1) kind = 1;
        else if (n == 2) kind = 2;
    }
    Obj *g = obj_spawn(cur, kind);
    if (g) lua_pushstring(L, g->name);
    else lua_pushnil(L);
    return 1;
}

static int b_add_to_spawn_pool(vaddr L, int idx)
{
    (void)idx;
    int ok = 0;
    if (two_names(L)) {
        Obj *sp = arg_spawner(L, 1);
        if (sp) {
            Obj *g = arg_obj(L, 2);
            if (g && spawner_add_to_pool(sp, g)) ok = 1;
        }
    }
    lua_pushnumber(L, (float)ok);
    return 1;
}

static int b_is_spawned_guy_alive(vaddr L, int idx)
{
    (void)idx;
    int alive = 0;
    if (two_names(L)) {
        Obj *sp = arg_spawner(L, 1);
        Obj *g = arg_obj(L, 2);
        if (sp) alive = spawner_obj_is_alive(sp, g) != 0;
    }
    lua_pushnumber(L, (float)alive);
    return 1;
}

static int b_remove_from_spawn_pool(vaddr L, int idx)
{
    (void)idx;
    if (!two_names(L)) return 0;
    Obj *sp = arg_spawner(L, 1);
    Obj *g = arg_obj(L, 2);
    return sp && spawner_remove_from_pool(sp, g) ? 1 : 0;
}

void spawner_bindings_install(void)
{
    lua_lib[156] = b_spawn_an_object;         /* SpawnAnObject */
    lua_lib[157] = b_add_to_spawn_pool;       /* AddToSpawnPool */
    lua_lib[246] = b_is_spawned_guy_alive;    /* IsSpawnedGuyAlive */
    lua_lib[299] = b_remove_from_spawn_pool;  /* RemoveFromSpawnPool */
}
