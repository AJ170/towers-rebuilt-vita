/* The game's script VM: Stormfront's modified Lua 4.0, ported.
 *
 * All Lua objects live in game memory (vm.h) with their original 32-bit layouts: the script
 * snapshot of a level (docs/lua-vm.md) is used in place. Numbers are 32-bit floats.
 * The run-time VM never allocates (luaM_realloc returns 0 in the original; tables cannot
 * grow, new tables/closures are illegal instructions).
 *
 * Original functions are named in each .c file (PS2 address / Xbox address).
 */
#ifndef LOTR_LUA_H
#define LOTR_LUA_H

#include <setjmp.h>
#include <stdint.h>

#include "../vm.h"
#include "ltable.h"

/* ---- lua_State (Stormfront layout) ---------------------------------------------------- */
#define LS_TOP        0x00  /* StkId top: first free slot */
#define LS_STACK      0x04  /* StkId stack */
#define LS_STACK_LAST 0x08
#define LS_STACKSIZE  0x0C
#define LS_CBASE      0x10  /* base of the running C function's frame */
#define LS_ERRORJMP   0x14  /* struct lua_longjmp * (the port keeps its own, see lua_err) */
#define LS_500        0x18  /* set to 500 by ClScriptVM::SetScriptData */
#define LS_LIBFUNCS   0x1C  /* ClScriptVM::m_aLibFunctions: 40-byte {name[36], fn} entries */
#define LS_STRT_SIZE  0x2C  /* string table */
#define LS_STRT_HASH  0x34
#define LS_GT         0x38  /* globals table */
#define LS_CALLHOOK   0x40
#define LS_LINEHOOK   0x44

/* TObject: u32 tag + value (float / pointer). Tag 6 = call mark (ldo) */
#define TOBJ_BYTES 8
enum { LUA_TMARK = 6 };

/* Closure / Proto (stock Lua 4.0) */
#define CL_F       0x00  /* Proto * (Lua) or C function */
#define CL_ISC     0x0C  /* short */
#define P_KNUM     0x00
#define P_KSTR     0x08
#define P_CODE     0x18
#define P_NCODE    0x1C  /* bytes */
#define P_NUMPARAMS 0x20 /* short */
#define P_ISVARARG 0x22  /* short */
#define P_MAXSTACK 0x24  /* short */

/* TString */
#define TSTR_LEN   0x08
#define TSTR_NEXT  0x0C
#define TSTR_CHARS 0x14

#define LIBFUNC_BYTES 0x28
#define LIBFUNC_FN    0x24

/* ---- port-side state ------------------------------------------------------------------ */

/* Game address of a nil TObject (the original returns &luaO_nilobject). Set at start-up. */
extern vaddr lua_nilobject;

/* Error handling (original: lua_error -> luaD_breakrun -> longjmp(L->errorJmp)). The port
 * jumps to lua_err.jb when set; message in lua_err.msg. */
typedef struct {
    jmp_buf *jb;
    char msg[256];
    int count;
} LuaErr;
extern LuaErr lua_err;
void lua_error(vaddr L, const char *msg);

/* C functions called by LIBCALL: by binding index (the 500-entry table). Return the number
 * of results pushed, like a lua_CFunction. NULL -> lua_lib_default. */
typedef int (*LuaLibFn)(vaddr L, int index);
extern LuaLibFn lua_lib[512];
extern LuaLibFn lua_lib_default;

/* Instruction counter (original: gNumOperations / Xbox 0x43ba58) and an optional budget:
 * when lua_budget > 0 and the count reaches it, lua_error("budget"). */
extern uint32_t lua_num_operations;
extern uint32_t lua_budget;
/* Optional range of valid game addresses for Protos; a call of a closure whose Proto is
 * outside (the snapshot's ~60 build-tool closures) raises an error instead of crashing. */
extern vaddr lua_valid_lo, lua_valid_hi;

/* ---- lobject / lstring ---------------------------------------------------------------- */
int lua_obj_equal(vaddr a, vaddr b);                 /* luaO_equalObj */
int lua_str2d(vaddr s, float *out);                  /* luaO_str2d (game string) */
int lua_strcomp(vaddr a, vaddr b);                   /* luaV_strcomp */
uint32_t lua_hash_string(const char *s);             /* luaS_new's hash */
vaddr lua_string_find(vaddr L, const char *s);       /* luaS_new (look-up only) */
int lua_v_tonumber(vaddr o);                           /* luaV_tonumber: 0 ok, 1 not str, 2 bad str */

/* ---- ltable --------------------------------------------------------------------------- */
vaddr lua_hash_get(vaddr L, vaddr t, vaddr key);     /* luaH_get -> value slot or nilobject */
vaddr lua_hash_set(vaddr L, vaddr t, vaddr key);     /* luaH_set -> value slot (key inserted) */
vaddr lua_hash_setint(vaddr L, vaddr t, int key);    /* luaH_setint */
vaddr lua_get_global(vaddr L, const char *name);     /* luaH_getglobal */

/* ---- ldo / lvm ------------------------------------------------------------------------ */
void lua_checkstack(vaddr L, int n);                 /* luaD_checkstack */
void lua_adjusttop(vaddr L, vaddr base, int n);      /* luaD_adjusttop */
void lua_call_func(vaddr L, vaddr func, int nresults); /* luaD_call */
void lua_libcall(vaddr L, vaddr func, int nresults); /* luaD_libcall */
vaddr lua_execute(vaddr L, vaddr cl, vaddr base);    /* luaV_execute */

/* ---- lapi (the C API of the bindings) -------------------------------------------------- */
int   lua_gettop(vaddr L);
void  lua_settop(vaddr L, int idx);
int   lua_type(vaddr L, int idx);              /* -1 = no value */
float lua_tonumber(vaddr L, int idx);
vaddr lua_tostring(vaddr L, int idx);          /* game address of the chars, or 0 */
int   lua_v_tostring(vaddr L, vaddr o);        /* luaV_tostring */
void  lua_pushnil(vaddr L);
void  lua_pushnumber(vaddr L, float n);
void  lua_pushstring(vaddr L, const char *s);
void  lua_pushobject(vaddr L, vaddr o);        /* luaA_pushobject */
void  lua_getglobal(vaddr L, const char *name);
void  lua_getglobalfast(vaddr L, const char *name);
void  lua_gettable(vaddr L, int idx);
int   lua_next(vaddr L, int idx);
int   lua_call(vaddr L, int nargs, int nresults); /* protected: returns 1 after an error */
vaddr lua_hash_next(vaddr L, vaddr t, vaddr key); /* luaH_next: next node or 0 */
int32_t lua_f2i(float f);                     /* float -> int like x86 cvttss2si */

#endif
