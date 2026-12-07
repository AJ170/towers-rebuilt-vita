/* Calls, stack and errors of the script VM.
 *
 * Replaces (PS2 / Xbox):
 *   luaD_call        0x1095e0 / 0x0a02e0
 *   luaD_libcall     0x109780 / ?
 *   callCclosure     0x109940
 *   luaD_checkstack  0x10a090 / 0x09ff50
 *   luaD_adjusttop   0x109aa0 / 0x09fff0
 *   lua_error        0x10aa40 (-> luaD_breakrun 0x108f20: longjmp to L->errorJmp)
 *
 * Differences (documented, not silent):
 * - Errors jump to lua_err.jb (port-side jmp_buf); the original's message ring
 *   (simErrStrs) and CallStackTrace are not reproduced yet.
 * - Debug hooks (L->callhook / linehook, remote script debugger only) are not supported:
 *   they must be 0.
 * - A call mark (tag 6) holds a call-depth counter instead of the original's C-stack
 *   address of its CallInfo.
 * - Calling a C closure from Lua (CALL on a tag-5 value with isC != 0, never done by the
 *   shipped scripts' run-time code) raises an error: C functions live in the host.
 */
#include "lua.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

vaddr lua_nilobject;
LuaErr lua_err;
LuaLibFn lua_lib[512];
int lua_call_index = -1;
LuaLibFn lua_lib_default;
uint32_t lua_num_operations;
uint32_t lua_budget;
vaddr lua_valid_lo, lua_valid_hi;
static uint32_t call_depth;

void lua_error(vaddr L, const char *msg)
{
    (void)L;
    snprintf(lua_err.msg, sizeof lua_err.msg, "%s", msg ? msg : "(error with no message)");
    lua_err.count++;
    if (lua_err.jb) longjmp(*lua_err.jb, 1);
    plat_log(PLAT_LOG_ERROR, "script error with no handler: %s", lua_err.msg);
    abort();
}

static int stack_slots(vaddr L, uint32_t from, uint32_t to)
{
    return (int32_t)(vm_u32(L + to) - vm_u32(L + from)) >> 3;
}

void lua_checkstack(vaddr L, int n)
{
    /* free slots above top; the stack cannot grow at run time */
    if (stack_slots(L, LS_TOP, LS_STACK_LAST) <= n)
        lua_error(L, "stack overflow");
}

void lua_adjusttop(vaddr L, vaddr base, int n)
{
    int missing = n - ((int32_t)(vm_u32(L + LS_TOP) - base) >> 3);
    if (missing < 1) {
        vm_w32(L + LS_TOP, base + (uint32_t)n * TOBJ_BYTES);
        return;
    }
    lua_checkstack(L, missing);
    for (; missing; missing--) {
        vaddr top = vm_u32(L + LS_TOP);
        vm_w32(L + LS_TOP, top + TOBJ_BYTES);
        vm_w32(top, LUA_TNIL);
    }
}

/* Move the results (from `res` to L->top) down to `func` and fix their count. */
static void move_results(vaddr L, vaddr func, vaddr res, int nresults)
{
    vaddr top = vm_u32(L + LS_TOP);
    if (nresults == -1) {
        for (; res < top; res += TOBJ_BYTES, func += TOBJ_BYTES) {
            vm_w32(func, vm_u32(res));
            vm_w32(func + 4, vm_u32(res + 4));
        }
        vm_w32(L + LS_TOP, func);
        return;
    }
    for (; nresults > 0 && res < top; res += TOBJ_BYTES, func += TOBJ_BYTES) {
        nresults--;
        vm_w32(func, vm_u32(res));
        vm_w32(func + 4, vm_u32(res + 4));
    }
    vm_w32(L + LS_TOP, func);
    for (; nresults > 0; nresults--) {
        vaddr t = vm_u32(L + LS_TOP);
        vm_w32(t, LUA_TNIL);
        if (t == vm_u32(L + LS_STACK_LAST)) lua_checkstack(L, 0);
        vm_w32(L + LS_TOP, t + TOBJ_BYTES);
    }
}

void lua_call_func(vaddr L, vaddr func, int nresults)
{
    if (vm_u32(func) != LUA_TFUNCTION) return;        /* the original silently does nothing */
    if (vm_u32(L + LS_CALLHOOK) || vm_u32(L + LS_LINEHOOK))
        lua_error(L, "script debug hooks are not supported");
    vaddr cl = vm_u32(func + 4);
    vm_w32(func, LUA_TMARK);
    vm_w32(func + 4, ++call_depth);
    vaddr res;
    if ((int16_t)vm_u16(cl + CL_ISC) == 0) {
        vaddr p = vm_u32(cl + CL_F);
        if (lua_valid_hi && (p < lua_valid_lo || p >= lua_valid_hi))
            lua_error(L, "call of a build-tool closure (no Proto)");
        res = lua_execute(L, cl, func + TOBJ_BYTES);
    } else {
        lua_error(L, "call of a C closure from Lua");
        res = 0;
    }
    call_depth--;
    move_results(L, func, res, nresults);
}

static int libcall_default(vaddr L, int index)
{
    (void)L;
    plat_log(PLAT_LOG_WARN, "script library function %d not ported", index);
    return 0;
}

void lua_libcall(vaddr L, vaddr func, int nresults)
{
    int index = (int)vm_f32(func + 4);                /* the pushed binding index */
    vm_w32(func, LUA_TMARK);
    vm_w32(func + 4, ++call_depth);
    if (vm_u32(L + LS_CALLHOOK))
        lua_error(L, "script debug hooks are not supported");
    /* callCclosure: C frame starts after the function slot */
    uint32_t old_cbase = vm_u32(L + LS_CBASE);
    vm_w32(L + LS_CBASE, func + TOBJ_BYTES);
    lua_checkstack(L, 20);
    LuaLibFn fn = (index >= 0 && index < 512 && lua_lib[index]) ? lua_lib[index]
                  : (lua_lib_default ? lua_lib_default : libcall_default);
    extern int world_player_asked;
    extern int second_repeat(int index);
    int asked = world_player_asked;
    int index_was = lua_call_index;
    lua_call_index = index;
    int n = fn(L, index);
    if (world_player_asked != asked && second_repeat(index)) {     /* the hero's set-up once more, for the second hero */
        vm_w32(L + LS_TOP, vm_u32(L + LS_TOP) - (uint32_t)n * TOBJ_BYTES);
        n = fn(L, index);
        second_repeat(-1);
    }
    lua_call_index = index_was;
    {   /* (tests, LOTR_P2_TRACE: the commands a level's script gives its hero) */
        static int trace = -1;
        static uint8_t seen[512];
        if (trace < 0) trace = getenv("LOTR_P2_TRACE") != NULL;
        if (trace && world_player_asked != asked && index >= 0 && index < 512 && seen[index] < 3) {
            seen[index]++;
            plat_log(PLAT_LOG_INFO, "P2TRACE command %d on the hero", index);
        }
    }
    vm_w32(L + LS_CBASE, old_cbase);
    vaddr res = vm_u32(L + LS_TOP) - (uint32_t)n * TOBJ_BYTES;
    call_depth--;
    move_results(L, func, res, nresults);
}
