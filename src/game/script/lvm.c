/* The script interpreter: luaV_execute with Stormfront's compact instruction set.
 *
 * Replaces (PS2 / Xbox): luaV_execute 0x10c460 / 0x0b5400, sVarISizes 0x33f430 / 0x1b11f8.
 * Opcode table: docs/lua-vm.md. Behaviour follows the PS2 decompile; quirks kept:
 * - NOT stores 1.0 as the value word whatever the result (nil or number).
 * - GETGLOBAL looks up by the constant's stored hash, SETGLOBAL by string identity.
 * - PUSHNILJMP skips one BYTE.
 * - vararg functions (they would build an "arg" table) raise an error: the run-time VM
 *   cannot create tables (none of the shipped run-time functions is vararg - checked by
 *   tools/formats/luadump.py).
 */
#include "lua.h"

#include <stdio.h>
#include <string.h>

/* instruction size per opcode (sVarISizes) */
static const uint8_t insn_size[53] = {
    1, 2, 4, 4, 2, 2, 4, 4, 4, 4, 2, 4, 2, 4, 2, 2, 2, 2, 4, 4, 4, 4, 1, 4, 1, 1, 1, 1, 1,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 1, 4, 4, 4, 4, 4, 4, 2, 2, 2, 2, 2, 4,
};

enum {
    OP_END, OP_RETURN, OP_CALL, OP_TAILCALL, OP_PUSHNIL, OP_POP, OP_PUSHINT, OP_PUSHSTRING,
    OP_PUSHNUM, OP_PUSHNEGNUM, OP_GETLOCAL, OP_GETGLOBAL, OP_GETTABLE, OP_GETDOTTED,
    OP_GETINDEXED, OP_PUSHSELF, OP_CREATETABLE, OP_SETLOCAL, OP_SETGLOBAL, OP_SETTABLE,
    OP_SETLIST, OP_SETMAP, OP_ADD, OP_ADDI, OP_SUB, OP_MULT, OP_DIV, OP_MINUS, OP_NOT,
    OP_JMPNE, OP_JMPEQ, OP_JMPLT, OP_JMPLE, OP_JMPGT, OP_JMPGE, OP_JMPT, OP_JMPF, OP_JMPONT,
    OP_JMPONF, OP_JMP, OP_PUSHNILJMP, OP_FORPREP, OP_FORLOOP, OP_LFORPREP, OP_LFORLOOP,
    OP_CLOSURE, OP_LIBCALL, OP_PUSHINT_S, OP_PUSHSTRING_S, OP_PUSHNUM_S, OP_PUSHNEGNUM_S,
    OP_ADDI_S, OP_GETLOCALDOTTED,
};

static uint32_t fbits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }

static void set_obj(vaddr dst, vaddr src)
{
    vm_w32(dst, vm_u32(src));
    vm_w32(dst + 4, vm_u32(src + 4));
}

static void set_num(vaddr o, float f)
{
    vm_w32(o, LUA_TNUMBER);
    vm_w32(o + 4, fbits(f));
}

static void set_str(vaddr o, vaddr ts)
{
    vm_w32(o, LUA_TSTRING);
    vm_w32(o + 4, ts);
}

/* `t[key]` where t is the TObject at `tobj` (luaV_gettable's check: a table whose htag is
 * TAG_TABLE); returns the value slot. */
static vaddr get_table(vaddr L, vaddr tobj, vaddr key)
{
    if (vm_u32(tobj) == LUA_TTABLE && vm_u32(vm_u32(tobj + 4) + HASH_HTAG) == LUA_TTABLE)
        return lua_hash_get(L, vm_u32(tobj + 4), key);
    lua_error(L, "attempt to index a non-table value");
    return 0;
}

/* operand must be a number (strings are converted in place, like luaV_tonumber) */
static void need_number(vaddr L, vaddr o, const char *what)
{
    if (vm_u32(o) == LUA_TNUMBER) return;
    if (lua_v_tonumber(o) != 0) {
        char msg[96];
        snprintf(msg, sizeof msg, "illegal operands to instruction (%s)", what);
        lua_error(L, msg);
    }
}

/* a < b for the comparison jumps */
static int less_than(vaddr L, vaddr a, vaddr b)
{
    uint32_t ta = vm_u32(a), tb = vm_u32(b);
    if (ta == LUA_TNUMBER && tb == LUA_TNUMBER) return vm_f32(a + 4) < vm_f32(b + 4);
    if (ta == LUA_TSTRING && tb == LUA_TSTRING)
        return lua_strcomp(vm_u32(a + 4), vm_u32(b + 4)) < 0;
    lua_error(L, "attempt to compare values of different types");
    return 0;
}

vaddr lua_execute(vaddr L, vaddr cl, vaddr base)
{
    vaddr p = vm_u32(cl + CL_F);
    vaddr kstr = vm_u32(p + P_KSTR), knum = vm_u32(p + P_KNUM);
    vaddr pc = vm_u32(p + P_CODE);

    lua_checkstack(L, (int16_t)vm_u16(p + P_MAXSTACK) + 8);
    if ((int16_t)vm_u16(p + P_ISVARARG) != 0)
        lua_error(L, "vararg functions are not supported at run time");
    lua_adjusttop(L, base, (int16_t)vm_u16(p + P_NUMPARAMS));

    vaddr top = vm_u32(L + LS_TOP);
    uint32_t u2 = 0, u4 = 0; /* last 2-byte / 4-byte operand words (registers in the original) */
    for (;;) {
        uint8_t b = vm_base[pc];
        int op = b & 0x3F;
        int size = op < 53 ? insn_size[op] : 1;
        if (size == 2) u2 = vm_u16(pc);
        else if (size == 4) u4 = vm_u32(pc);
        pc += (uint32_t)size;
        lua_num_operations++;
        if (lua_budget && lua_num_operations >= lua_budget) lua_error(L, "budget");

        uint32_t U2 = (u2 & 0xFFFF) >> 6;       /* 10-bit operand */
        uint32_t U4 = u4 >> 6;                   /* 26-bit operand */
        uint32_t A = u4 >> 15, B = (u4 >> 6) & 0x1FF;
        int32_t S4 = (int32_t)(U4 + 0xFE000001u); /* U - 0x1FFFFFF */

        switch (op) {
        case OP_END:
            vm_w32(L + LS_TOP, top);
            return top;
        case OP_RETURN:
            vm_w32(L + LS_TOP, top);
            return base + U2 * TOBJ_BYTES;
        case OP_CALL:
            vm_w32(L + LS_TOP, top);
            lua_call_func(L, base + A * TOBJ_BYTES, B == 0xFF ? -1 : (int)B);
            top = vm_u32(L + LS_TOP);
            break;
        case OP_TAILCALL:
            vm_w32(L + LS_TOP, top);
            lua_call_func(L, base + A * TOBJ_BYTES, -1);
            return base + B * TOBJ_BYTES;
        case OP_PUSHNIL: {
            int n = (int)U2;
            do { vm_w32(top, LUA_TNIL); top += TOBJ_BYTES; } while (--n > 0);
            break;
        }
        case OP_POP:
            top -= U2 * TOBJ_BYTES;
            break;
        case OP_PUSHINT:
            set_num(top, (float)S4);
            top += TOBJ_BYTES;
            break;
        case OP_PUSHSTRING:
            set_str(top, vm_u32(kstr + U4 * 4));
            top += TOBJ_BYTES;
            break;
        case OP_PUSHNUM:
            vm_w32(top, LUA_TNUMBER);
            vm_w32(top + 4, vm_u32(knum + U4 * 4));
            top += TOBJ_BYTES;
            break;
        case OP_PUSHNEGNUM:
            set_num(top, -vm_f32(knum + U4 * 4));
            top += TOBJ_BYTES;
            break;
        case OP_GETLOCAL:
            set_obj(top, base + U2 * TOBJ_BYTES);
            top += TOBJ_BYTES;
            break;
        case OP_GETGLOBAL: {
            vm_w32(L + LS_TOP, top);
            vaddr v = lua_hash_getstrfast(vm_u32(L + LS_GT), vm_u32(vm_u32(kstr + U4 * 4)));
            set_obj(top, v ? v : lua_nilobject);
            top += TOBJ_BYTES;
            break;
        }
        case OP_GETTABLE: {
            vm_w32(L + LS_TOP, top);
            vaddr v = get_table(L, top - 16, top - 8);
            set_obj(top - 16, v);
            top -= TOBJ_BYTES;
            break;
        }
        case OP_GETDOTTED: {
            set_str(top, vm_u32(kstr + U4 * 4));
            vm_w32(L + LS_TOP, top + TOBJ_BYTES);
            vaddr v = get_table(L, top - 8, top);
            set_obj(top - 8, v);
            break;
        }
        case OP_GETINDEXED: {
            set_obj(top, base + U2 * TOBJ_BYTES);
            vm_w32(L + LS_TOP, top + TOBJ_BYTES);
            vaddr v = get_table(L, top - 8, top);
            set_obj(top - 8, v);
            break;
        }
        case OP_PUSHSELF: {
            uint32_t self_t = vm_u32(top - 8), self_v = vm_u32(top - 4);
            set_str(top, vm_u32(kstr + U2 * 4));
            vm_w32(L + LS_TOP, top + TOBJ_BYTES);
            vaddr v = get_table(L, top - 8, top);
            set_obj(top - 8, v);
            vm_w32(top, self_t);
            vm_w32(top + 4, self_v);
            top += TOBJ_BYTES;
            break;
        }
        case OP_CREATETABLE:
            lua_error(L, "Illegal instruction OP_CREATETABLE");
            break;
        case OP_SETLOCAL:
            set_obj(base + U2 * TOBJ_BYTES, top - 8);
            top -= TOBJ_BYTES;
            break;
        case OP_SETGLOBAL: {
            vm_w32(L + LS_TOP, top);
            vaddr name = vm_u32(kstr + U4 * 4);
            vaddr gt = vm_u32(L + LS_GT);
            vaddr slot = lua_hash_getstr(gt, name);
            if (!slot) {
                /* key TObject {string, name}: built in the free slot at top (the original
                 * uses a C local) */
                uint32_t s0 = vm_u32(top), s1 = vm_u32(top + 4);
                set_str(top, name);
                slot = lua_hash_set(L, gt, top);
                vm_w32(top, s0);
                vm_w32(top + 4, s1);
            }
            set_obj(slot, vm_u32(L + LS_TOP) - 8);
            top -= TOBJ_BYTES;
            break;
        }
        case OP_SETTABLE: {
            vm_w32(L + LS_TOP, top);
            vaddr t = top - A * TOBJ_BYTES;
            if (vm_u32(t) == LUA_TTABLE &&
                vm_u32(vm_u32(t + 4) + HASH_HTAG) == LUA_TTABLE) {
                vaddr v = vm_u32(L + LS_TOP);
                vaddr slot = lua_hash_set(L, vm_u32(t + 4), t + TOBJ_BYTES);
                set_obj(slot, v - 8);
            } else {
                lua_error(L, "attempt to index a non-table value");
            }
            top -= B * TOBJ_BYTES;
            break;
        }
        case OP_SETLIST: {
            uint32_t n = B;
            vaddr t = vm_u32(top - n * TOBJ_BYTES - 4);
            vm_w32(L + LS_TOP, top - n * TOBJ_BYTES);
            for (; n; n--) {
                vaddr slot = lua_hash_setint(L, t, (int)(n + A * 62));
                set_obj(slot, top - 8);
                top -= TOBJ_BYTES;
            }
            break;
        }
        case OP_SETMAP: {
            uint32_t n = U4;
            vaddr t = vm_u32(top - n * 2 * TOBJ_BYTES - 4);
            vm_w32(L + LS_TOP, top - n * 2 * TOBJ_BYTES);
            for (; n; n--) {
                vaddr slot = lua_hash_set(L, t, top - 16);
                set_obj(slot, top - 8);
                top -= 2 * TOBJ_BYTES;
            }
            break;
        }
        case OP_ADD: case OP_SUB: case OP_MULT: case OP_DIV: {
            static const char *names[] = { "addition", "", "subtraction", "multiplication",
                                           "division" };
            const char *what = names[op - OP_ADD];
            need_number(L, top - 16, what);
            need_number(L, top - 8, what);
            float a = vm_f32(top - 12), c = vm_f32(top - 4), r;
            if (op == OP_ADD) r = a + c;
            else if (op == OP_SUB) r = a - c;
            else if (op == OP_MULT) r = a * c;
            else r = a / c;
            vm_w32(top - 12, fbits(r));
            top -= TOBJ_BYTES;
            break;
        }
        case OP_ADDI:
            need_number(L, top - 8, "integer addition");
            vm_w32(top - 4, fbits(vm_f32(top - 4) + (float)S4));
            break;
        case OP_MINUS:
            need_number(L, top - 8, "unary minus");
            vm_w32(top - 4, fbits(-vm_f32(top - 4)));
            break;
        case OP_NOT:
            vm_w32(top - 8, vm_u32(top - 8) == LUA_TNIL ? LUA_TNUMBER : LUA_TNIL);
            vm_w32(top - 4, 0x3F800000u);
            break;
        case OP_JMPNE: case OP_JMPEQ: {
            int eq = lua_obj_equal(top - 16, top - 8);
            top -= 2 * TOBJ_BYTES;
            if ((op == OP_JMPEQ) == (eq != 0)) pc += (uint32_t)S4;
            break;
        }
        case OP_JMPLT: case OP_JMPLE: case OP_JMPGT: case OP_JMPGE: {
            vaddr a = top - 16, c = top - 8;
            int jump;
            if (op == OP_JMPLT) jump = less_than(L, a, c);
            else if (op == OP_JMPLE) jump = !less_than(L, c, a);
            else if (op == OP_JMPGT) jump = less_than(L, c, a);
            else jump = !less_than(L, a, c);
            top = a;
            if (jump) pc += (uint32_t)S4;
            break;
        }
        case OP_JMPT:
            top -= TOBJ_BYTES;
            if (vm_u32(top) != LUA_TNIL) pc += (uint32_t)S4;
            break;
        case OP_JMPF:
            top -= TOBJ_BYTES;
            if (vm_u32(top) == LUA_TNIL) pc += (uint32_t)S4;
            break;
        case OP_JMPONT:
            if (vm_u32(top - 8) == LUA_TNIL) top -= TOBJ_BYTES;
            else pc += (uint32_t)S4;
            break;
        case OP_JMPONF:
            if (vm_u32(top - 8) == LUA_TNIL) pc += (uint32_t)S4;
            else top -= TOBJ_BYTES;
            break;
        case OP_JMP:
            pc += (uint32_t)S4;
            break;
        case OP_PUSHNILJMP:
            vm_w32(top, LUA_TNIL);
            pc += 1;
            top += TOBJ_BYTES;
            break;
        case OP_FORPREP: case OP_FORLOOP: case OP_LFORPREP: case OP_LFORLOOP:
            lua_error(L, "For loops not allowed in runtime scripts");
            break;
        case OP_CLOSURE:
            lua_error(L, "No new closures allowed at runtime");
            break;
        case OP_LIBCALL:
            vm_w32(L + LS_TOP, top);
            lua_libcall(L, base + A * TOBJ_BYTES, B == 0xFF ? -1 : (int)B);
            top = vm_u32(L + LS_TOP);
            break;
        case OP_PUSHINT_S:
            set_num(top, (float)((int32_t)U2 - 0x1FF));
            top += TOBJ_BYTES;
            break;
        case OP_PUSHSTRING_S:
            set_str(top, vm_u32(kstr + U2 * 4));
            top += TOBJ_BYTES;
            break;
        case OP_PUSHNUM_S:
            vm_w32(top, LUA_TNUMBER);
            vm_w32(top + 4, vm_u32(knum + U2 * 4));
            top += TOBJ_BYTES;
            break;
        case OP_PUSHNEGNUM_S:
            set_num(top, -vm_f32(knum + U2 * 4));
            top += TOBJ_BYTES;
            break;
        case OP_ADDI_S:
            need_number(L, top - 8, "integer addition");
            vm_w32(top - 4, fbits(vm_f32(top - 4) + (float)((int32_t)U2 - 0x1FF)));
            break;
        case OP_GETLOCALDOTTED: {
            set_obj(top, base + A * TOBJ_BYTES);
            set_str(top + 8, vm_u32(kstr + B * 4));
            vm_w32(L + LS_TOP, top + 16);
            vaddr v = get_table(L, top, top + 8);
            set_obj(top, v);
            top += TOBJ_BYTES;
            break;
        }
        default:
            /* opcodes 53-63: the original's switch has no case and does nothing */
            break;
        }
    }
}
