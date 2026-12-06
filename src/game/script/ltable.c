/* Lua tables of the game's script VM.
 *
 * Replaces (PS2 / Xbox):
 *   luaH_getstrfast(const Hash*, unsigned)  0x10c3a0 / 0x0b4b00  - GETGLOBAL by stored hash
 *   luaH_getstr(const Hash*, TString*)      0x10c400 / 0x0b4ac0
 *   luaH_get                                0x10c160 / 0x0b4a10 (?)
 *   luaH_set                                0x10b0d0 / 0x0b4db0 (?)
 *   luaH_setint                             0x10b0a0 / 0x0b4f20 (?)
 *   luaH_getglobal                          0x10afd0
 * (?) = Xbox pair not verified yet.
 *
 * Quirks kept from the original:
 * - luaH_get matches string keys by their stored hash only (like getstrfast).
 * - luaH_set never grows a table: when no free node is left it raises
 *   "This element would grow hash table" (the run-time VM cannot allocate).
 * - an inserted key keeps whatever value its free node held (free nodes hold nil).
 */
#include "lua.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static float node_num(vaddr o) { return vm_f32(o + 4); }

/* float -> int as the x86 original does (cvttss2si): out of range / NaN -> 0x80000000 */
int32_t lua_f2i(float f)
{
    if (!(f > -2147483648.0f && f < 2147483648.0f)) return INT32_MIN;
    return (int32_t)f;
}

/* luaH_mainposition: the node a key hashes to, or 0 for nil (or any other) keys */
static vaddr mainposition(vaddr t, vaddr key)
{
    uint32_t h;
    switch (vm_u32(key)) {
    case LUA_TFUNCTION: case LUA_TTABLE: case LUA_TUSERDATA:
        h = vm_u32(key + 4) >> 3;
        break;
    case LUA_TSTRING:
        h = vm_u32(vm_u32(key + 4) + TSTR_HASH);
        break;
    case LUA_TNUMBER:
        h = (uint32_t)lua_f2i(node_num(key));
        break;
    default:
        return 0;
    }
    return vm_u32(t + HASH_NODE) + (h & (vm_u32(t + HASH_SIZE) - 1)) * NODE_BYTES;
}

/* Walk the chain of the main position of hash `h`; `match` decides on each string key. */
static vaddr find(vaddr t, uint32_t h, int by_hash, vaddr key)
{
    uint32_t size = vm_u32(t + HASH_SIZE);
    vaddr n = vm_u32(t + HASH_NODE) + (h & (size - 1)) * NODE_BYTES;
    while (n) {
        if (vm_u32(n + NODE_KEY) == LUA_TSTRING) {
            vaddr ks = vm_u32(n + NODE_KEY + 4);
            if (by_hash ? vm_u32(ks + TSTR_HASH) == h : ks == key)
                return n + NODE_VAL;
        }
        n = vm_u32(n + NODE_NEXT);
    }
    return 0;
}

vaddr lua_hash_getstrfast(vaddr t, uint32_t h)
{
    return find(t, h, 1, 0);
}

vaddr lua_hash_getstr(vaddr t, vaddr key)
{
    return find(t, vm_u32(key + TSTR_HASH), 0, key);
}

vaddr lua_hash_get(vaddr L, vaddr t, vaddr key)
{
    switch (vm_u32(key)) {
    case LUA_TNIL:
        return lua_nilobject;
    case LUA_TSTRING: {
        vaddr s = vm_u32(key + 4);
        if (!s) return lua_nilobject;
        vaddr v = find(t, vm_u32(s + TSTR_HASH), 1, 0);
        return v ? v : lua_nilobject;
    }
    case LUA_TNUMBER: {
        float k = node_num(key);
        vaddr n = vm_u32(t + HASH_NODE) +
                  ((uint32_t)lua_f2i(k) & (vm_u32(t + HASH_SIZE) - 1)) * NODE_BYTES;
        for (; n; n = vm_u32(n + NODE_NEXT))
            if (vm_u32(n + NODE_KEY) == LUA_TNUMBER && node_num(n + NODE_KEY) == k)
                return n + NODE_VAL;
        return lua_nilobject;
    }
    default: {
        vaddr n = mainposition(t, key);
        if (!n) lua_error(L, "table index is nil");
        for (; n; n = vm_u32(n + NODE_NEXT))
            if (lua_obj_equal(key, n + NODE_KEY)) return n + NODE_VAL;
        return lua_nilobject;
    }
    }
}

static void copy_words(vaddr dst, vaddr src, int n)
{
    for (int i = 0; i < n; i++) vm_w32(dst + 4 * i, vm_u32(src + 4 * i));
}

vaddr lua_hash_set(vaddr L, vaddr t, vaddr key)
{
    vaddr mp = mainposition(t, key);
    if (!mp) lua_error(L, "table index is nil");
    for (vaddr n = mp; n; n = vm_u32(n + NODE_NEXT))
        if (lua_obj_equal(key, n + NODE_KEY)) return n + NODE_VAL;

    vaddr dst = mp;
    if (vm_u32(mp + NODE_KEY) != LUA_TNIL) {          /* main position taken */
        vaddr n = vm_u32(t + 0x0C);                   /* firstfree */
        vaddr othern = mainposition(t, mp + NODE_KEY);
        if (n < mp && othern != mp) {
            /* the colliding node is out of its main position: move it to the free node */
            while (vm_u32(othern + NODE_NEXT) != mp) othern = vm_u32(othern + NODE_NEXT);
            vm_w32(othern + NODE_NEXT, n);
            copy_words(n, mp, 5);
            vm_w32(mp + NODE_NEXT, 0);
            dst = mp;
        } else {
            vm_w32(n + NODE_NEXT, vm_u32(mp + NODE_NEXT));
            vm_w32(mp + NODE_NEXT, n);
            dst = n;
        }
    }
    copy_words(dst + NODE_KEY, key, 2);
    for (;;) {
        vaddr ff = vm_u32(t + 0x0C);
        if (vm_u32(ff + NODE_KEY) == LUA_TNIL) return dst + NODE_VAL;
        if (ff == vm_u32(t + HASH_NODE)) break;
        vm_w32(t + 0x0C, ff - NODE_BYTES);
    }
    char msg[160];
    if (vm_u32(key) == LUA_TSTRING)
        snprintf(msg, sizeof msg, "This element would grow hash table: %s",
                 (const char *)(vm_base + vm_u32(key + 4) + TSTR_CHARS));
    else
        snprintf(msg, sizeof msg, "This element would grow hash table");
    lua_error(L, msg);
    return 0;
}

vaddr lua_hash_setint(vaddr L, vaddr t, int key)
{
    /* the key TObject lives on the C stack in the original; the port needs it in game
     * memory for lua_hash_set: use a scratch slot just above the Lua stack's top */
    vaddr k = vm_u32(L + LS_STACK_LAST);
    float f = (float)key;
    uint32_t bits;
    memcpy(&bits, &f, 4);
    uint32_t save0 = vm_u32(k), save1 = vm_u32(k + 4);
    vm_w32(k, LUA_TNUMBER);
    vm_w32(k + 4, bits);
    vaddr r = lua_hash_set(L, t, k);
    vm_w32(k, save0);
    vm_w32(k + 4, save1);
    return r;
}

vaddr lua_get_global(vaddr L, const char *name)
{
    vaddr s = lua_string_find(L, name);
    if (!s) return lua_nilobject; /* the original would dereference NULL */
    vaddr gt = vm_u32(L + LS_GT);
    vaddr v = find(gt, vm_u32(s + TSTR_HASH), 0, s);
    return v ? v : lua_nilobject;
}

vaddr lua_hash_next(vaddr L, vaddr t, vaddr key)
{
    /* luaH_next: the slot after the key's (found like luaH_get), skipping nil values */
    uint32_t i = 0, size = vm_u32(t + HASH_SIZE);
    vaddr nodes = vm_u32(t + HASH_NODE);
    if (vm_u32(key) != LUA_TNIL) {
        vaddr v = lua_hash_get(L, t, key);
        if (v == lua_nilobject) lua_error(L, "invalid key for `next'");
        i = (v - (nodes + NODE_VAL)) / NODE_BYTES + 1;
    }
    for (; i < size; i++)
        if (vm_u32(nodes + i * NODE_BYTES + NODE_VAL) != LUA_TNIL) return nodes + i * NODE_BYTES;
    return 0;
}
