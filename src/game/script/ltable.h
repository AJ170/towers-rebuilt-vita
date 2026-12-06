/* Lua 4.0 tables as used by the game's script VM (Stormfront's modified Lua 4.0).
 * Layouts (game memory, 32-bit): see docs/lua-vm.md. */
#ifndef LOTR_LTABLE_H
#define LOTR_LTABLE_H

#include "../vm.h"

/* TObject tags */
enum { LUA_TUSERDATA = 0, LUA_TNIL = 1, LUA_TNUMBER = 2, LUA_TSTRING = 3, LUA_TTABLE = 4,
       LUA_TFUNCTION = 5 };

/* Hash */
#define HASH_NODE   0x00 /* Node *node */
#define HASH_HTAG   0x04
#define HASH_SIZE   0x08 /* power of two */
/* Node (20 bytes) */
#define NODE_KEY    0x00 /* TObject */
#define NODE_VAL    0x08 /* TObject */
#define NODE_NEXT   0x10 /* Node * */
#define NODE_BYTES  0x14
/* TString */
#define TSTR_HASH   0x00

/* Returns the value slot (TObject address) of the string key with hash `h`, or 0 when the key
 * is not in the table (the original returns &luaO_nilobject). */
vaddr lua_hash_getstrfast(vaddr t, uint32_t h);
/* Same, but the key must be this very TString. */
vaddr lua_hash_getstr(vaddr t, vaddr key);

#endif
