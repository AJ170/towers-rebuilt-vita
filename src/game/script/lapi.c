/* The Lua C API used by the game's script bindings (w*(lua_State*)) and ClScriptVM.
 *
 * Replaces (PS2 addresses; Xbox pairs to be verified by tests/oracle lua_api):
 *   lua_gettop 0x107f10, lua_settop 0x107ed0, lua_type 0x107e80, lua_tonumber 0x107db0,
 *   lua_tostring 0x107d20, lua_pushnil 0x107cd0, lua_pushnumber 0x107c70,
 *   lua_pushstring 0x107bd0, luaA_pushobject 0x107f40, lua_getglobal 0x107b50,
 *   lua_getglobalfast 0x107ad0, lua_gettable 0x107a60, lua_next 0x107990,
 *   lua_call 0x1094c0 (protected call), luaV_tostring 0x10dc30, luaH_next 0x10be60.
 *
 * Stack indices: < 0 counts from the top, > 0 from the C frame base (L->Cbase).
 * Quirks kept: lua_pushstring of a string that is not in the string table (the run-time
 * VM cannot create strings) pushes a string object with a NULL pointer; lua_tostring of a
 * number whose text is not interned returns the bogus address 0x14 (NULL + chars offset).
 */
#include "lua.h"

#include <stdio.h>
#include <string.h>

/* index -> TObject address; `strict`: positive indices at/above top give 0 */
static vaddr index2adr(vaddr L, int idx, int strict)
{
    if (idx < 0) return vm_u32(L + LS_TOP) + (uint32_t)idx * TOBJ_BYTES;
    vaddr o = vm_u32(L + LS_CBASE) + (uint32_t)(idx - 1) * TOBJ_BYTES;
    if (strict && o >= vm_u32(L + LS_TOP)) return 0;
    return o;
}

/* push helper: write, then grow top (checkstack when top hit stack_last) */
static void push(vaddr L, uint32_t tag, uint32_t value)
{
    vaddr top = vm_u32(L + LS_TOP);
    vm_w32(top, tag);
    vm_w32(top + 4, value);
    if (top == vm_u32(L + LS_STACK_LAST)) lua_checkstack(L, 1);
    vm_w32(L + LS_TOP, vm_u32(L + LS_TOP) + TOBJ_BYTES);
}

int lua_gettop(vaddr L)
{
    return (int32_t)(vm_u32(L + LS_TOP) - vm_u32(L + LS_CBASE)) >> 3;
}

void lua_settop(vaddr L, int idx)
{
    if (idx < 0) vm_w32(L + LS_TOP, vm_u32(L + LS_TOP) + (uint32_t)idx * TOBJ_BYTES + 8);
    else lua_adjusttop(L, vm_u32(L + LS_CBASE), idx);
}

int lua_type(vaddr L, int idx)
{
    vaddr o = index2adr(L, idx, 1);
    return o ? (int)vm_u32(o) : -1;
}

float lua_tonumber(vaddr L, int idx)
{
    vaddr o = index2adr(L, idx, 1);
    if (o && (vm_u32(o) == LUA_TNUMBER || lua_v_tonumber(o) == 0)) return vm_f32(o + 4);
    return 0.0f;
}

/* luaV_tostring: number -> string object (interned only); returns 0 if converted */
int lua_v_tostring(vaddr L, vaddr o)
{
    if (vm_u32(o) != LUA_TNUMBER) return 1;
    char buf[32];
    snprintf(buf, sizeof buf, "%.16g", (double)vm_f32(o + 4));
    vm_w32(o + 4, lua_string_find(L, buf));
    vm_w32(o, LUA_TSTRING);
    return 0;
}

vaddr lua_tostring(vaddr L, int idx)
{
    vaddr o = index2adr(L, idx, 1);
    if (!o) return 0;
    if (vm_u32(o) != LUA_TSTRING && lua_v_tostring(L, o) != 0) return 0;
    return vm_u32(o + 4) + TSTR_CHARS;
}

void lua_pushnil(vaddr L)
{
    /* the tag only: the value word keeps what was there (see "dirty nils") */
    vaddr top = vm_u32(L + LS_TOP);
    vm_w32(top, LUA_TNIL);
    if (top == vm_u32(L + LS_STACK_LAST)) lua_checkstack(L, 1);
    vm_w32(L + LS_TOP, vm_u32(L + LS_TOP) + TOBJ_BYTES);
}

void lua_pushnumber(vaddr L, float n)
{
    uint32_t b;
    memcpy(&b, &n, 4);
    push(L, LUA_TNUMBER, b);
}

void lua_pushstring(vaddr L, const char *s)
{
    if (!s) { lua_pushnil(L); return; }
    push(L, LUA_TSTRING, lua_string_find(L, s));
}

void lua_pushobject(vaddr L, vaddr o)
{
    push(L, vm_u32(o), vm_u32(o + 4));
}

void lua_getglobal(vaddr L, const char *name)
{
    vaddr s = lua_string_find(L, name);
    vaddr v = s ? lua_hash_getstr(vm_u32(L + LS_GT), s) : 0; /* luaV_getglobal */
    lua_pushobject(L, v ? v : lua_nilobject);
}

void lua_getglobalfast(vaddr L, const char *name)
{
    vaddr v = lua_hash_getstrfast(vm_u32(L + LS_GT), lua_hash_string(name));
    lua_pushobject(L, v ? v : lua_nilobject);
}

void lua_gettable(vaddr L, int idx)
{
    vaddr t = index2adr(L, idx, 0);
    vaddr top = vm_u32(L + LS_TOP);
    vaddr v = 0;
    if (vm_u32(t) == LUA_TTABLE && vm_u32(vm_u32(t + 4) + HASH_HTAG) == LUA_TTABLE)
        v = lua_hash_get(L, vm_u32(t + 4), top - 8);
    else
        lua_error(L, "attempt to index a non-table value");
    vm_w32(top - 8, vm_u32(v));
    vm_w32(top - 4, vm_u32(v + 4));
    vm_w32(L + LS_TOP, top);
}

int lua_next(vaddr L, int idx)
{
    vaddr t = index2adr(L, idx, 0);
    vaddr n = lua_hash_next(L, vm_u32(t + 4), vm_u32(L + LS_TOP) - 8);
    if (!n) {
        vm_w32(L + LS_TOP, vm_u32(L + LS_TOP) - TOBJ_BYTES);
        return 0;
    }
    vaddr top = vm_u32(L + LS_TOP);
    vm_w32(top - 8, vm_u32(n + NODE_KEY));
    vm_w32(top - 4, vm_u32(n + NODE_KEY + 4));
    vm_w32(top, vm_u32(n + NODE_VAL));
    vm_w32(top + 4, vm_u32(n + NODE_VAL + 4));
    if (top == vm_u32(L + LS_STACK_LAST)) lua_checkstack(L, 1);
    vm_w32(L + LS_TOP, vm_u32(L + LS_TOP) + TOBJ_BYTES);
    return 1;
}

int lua_call(vaddr L, int nargs, int nresults)
{
    vaddr func = vm_u32(L + LS_TOP) - (uint32_t)(nargs + 1) * TOBJ_BYTES;
    uint32_t old_cbase = vm_u32(L + LS_CBASE), old_top = vm_u32(L + LS_TOP);
    uint32_t old_48 = vm_u32(L + 0x48);
    jmp_buf jb, *outer = lua_err.jb;
    volatile int status = 0;
    lua_err.jb = &jb;
    if (setjmp(jb) == 0) {
        lua_call_func(L, func, nresults);
    } else {
        status = 1;
        vm_w32(L + 0x48, old_48);
        vm_w32(L + LS_CBASE, old_cbase);
        vm_w32(L + LS_TOP, old_top);
        int used = (int32_t)(vm_u32(L + LS_TOP) - vm_u32(L + LS_STACK)) >> 3;
        int size = vm_i32(L + LS_STACKSIZE);
        if (used < size - 1)
            vm_w32(L + LS_STACK_LAST, vm_u32(L + LS_STACK) + (uint32_t)(size - 1) * TOBJ_BYTES);
    }
    lua_err.jb = outer;
    if (status) vm_w32(L + LS_TOP, func);
    return status;
}
