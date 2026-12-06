/* Object helpers of the script VM.
 *
 * Replaces (PS2 / Xbox):
 *   luaO_equalObj   0x10ae10 / ?
 *   luaO_str2d      0x10ad70 / 0x0b4750
 *   luaV_strcomp    0x10dab0 / ?
 *   luaS_new        0x10af10 / ?        (look-up only: the run-time VM creates no strings)
 *   luaV_tonumber   0x10dcb0 / 0x0b4fc0
 */
#include "lua.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }

int lua_obj_equal(vaddr a, vaddr b)
{
    uint32_t t = vm_u32(a);
    if (t != vm_u32(b)) return 0;
    switch (t) {
    case LUA_TNUMBER: return as_float(vm_u32(a + 4)) == as_float(vm_u32(b + 4));
    case LUA_TFUNCTION: case LUA_TTABLE: case LUA_TUSERDATA: case LUA_TSTRING:
        return vm_u32(a + 4) == vm_u32(b + 4);
    default: return 1; /* nil (and marks) */
    }
}

int lua_str2d(vaddr s, float *out)
{
    const char *p = (const char *)(vm_base + s);
    char *end;
    double d = strtod(p, &end);
    if (end == p) return 0;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return 0;
    *out = (float)d;
    return 1;
}

int lua_strcomp(vaddr a, vaddr b)
{
    /* strings may contain '\0': compare piece by piece (strcoll in the "C" locale) */
    const char *l = (const char *)(vm_base + a + TSTR_CHARS);
    const char *r = (const char *)(vm_base + b + TSTR_CHARS);
    int ll = vm_i32(a + TSTR_LEN), lr = vm_i32(b + TSTR_LEN);
    for (;;) {
        int c = strcmp(l, r);
        if (c) return c;
        int n = (int)strlen(l);
        if (n == ll) return n == lr ? 0 : -1;
        if (n == lr) return 1;
        n++;
        l += n; ll -= n;
        r += n; lr -= n;
    }
}

uint32_t lua_hash_string(const char *s)
{
    uint32_t h = 0;
    for (; *s; s++) {
        int c = (signed char)*s;            /* the original hashes signed chars */
        h = h + (uint32_t)c + (h << (c & 7));
    }
    return h;
}

vaddr lua_string_find(vaddr L, const char *s)
{
    uint32_t h = lua_hash_string(s);
    vaddr ts = vm_u32(vm_u32(L + LS_STRT_HASH) + (h & (vm_u32(L + LS_STRT_SIZE) - 1)) * 4);
    while (ts && vm_u32(ts + TSTR_HASH) != h)  /* matched by hash only, like the original */
        ts = vm_u32(ts + TSTR_NEXT);
    return ts;
}

int lua_v_tonumber(vaddr o)
{
    if (vm_u32(o) != LUA_TSTRING) return 1;
    float f;
    if (!lua_str2d(vm_u32(o + 4) + TSTR_CHARS, &f)) return 2;
    uint32_t bits;
    memcpy(&bits, &f, 4);
    vm_w32(o, LUA_TNUMBER);
    vm_w32(o + 4, bits);
    return 0;
}
