/* The heat haze objects' sizes, read at run time from the level's own script data: each haze
 * object is a script table (heatHazeObj = { baseWidth = 4, topWidth = 2.5, height = 7, splitX = 5,
 * splitZ = 5, activeAtStart = 1, ... }) whose OnInit calls HeatHaze(name, baseWidth, topWidth,
 * height, splitX, splitZ) when activeAtStart is 1. The test programs do not run the levels' scripts,
 * so they load the bundle's script snapshot (asset tag 400) into game memory and read the tables.
 *
 *   haze_values_load(bundle, size)       once per level (needs game memory: vm_init)
 *   haze_values(name)                    that object's values, or NULL
 */
#ifndef LOTR_HAZE_VALUES_H
#define LOTR_HAZE_VALUES_H

#include "vm.h"
#include "script/lua.h"
#include "world/object.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char name[48]; float v[5]; int active; } HazeValues;

#define HAZE_VALUES_MAX 32
static HazeValues haze_found[HAZE_VALUES_MAX];
static int haze_count, haze_script_ok;

static uint32_t haze_rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* the level's script snapshot into game memory (ClScriptVM::SetScriptData); 0 = ok */
static int haze_values_load(const uint8_t *d, size_t size)
{
    haze_count = 0;
    haze_script_ok = 0;
    if (!vm_base || size < 8 || d[0] != 9) return -1;
    uint32_t tab = haze_rd32(d + 4);
    if ((size_t)tab + 4 > size) return -1;
    uint32_t n = haze_rd32(d + tab);
    if ((size_t)tab + 4 + (size_t)n * 12 > size) return -1;
    for (uint32_t i = 0; i < n; i++) {
        if (haze_rd32(d + tab + 4 + 12 * i) != 400) continue;
        uint32_t off = haze_rd32(d + tab + 8 + 12 * i), end = tab;
        for (uint32_t j = 0; j < n; j++) {
            uint32_t o = haze_rd32(d + tab + 8 + 12 * j);
            if (o > off && o < end) end = o;
        }
        if (off >= end || end > size) return -1;
        memset(vm_base, 0, vm_size);
        haze_script_ok = script_set_data(d + off, end - off) == 0;
        return haze_script_ok ? 0 : -1;
    }
    return -1;
}

/* a number field of the table at stack index t (0 if it is missing) */
static float haze_field(vaddr L, int t, const char *key, int *found)
{
    lua_pushstring(L, key);
    lua_gettable(L, t);
    int top = lua_gettop(L);
    float v = 0.0f;
    if (lua_type(L, top) == LUA_TNUMBER) { v = lua_tonumber(L, top); if (found) *found = 1; }
    lua_settop(L, top - 1);
    return v;
}

static const HazeValues *haze_values(const char *name)
{
    for (int i = 0; i < haze_count; i++)
        if (!strcmp(haze_found[i].name, name)) return &haze_found[i];
    if (!haze_script_ok || !name || haze_count >= HAZE_VALUES_MAX || strlen(name) >= sizeof haze_found[0].name)
        return NULL;
    vaddr L = script_state;
    int top = lua_gettop(L);
    lua_getglobal(L, name);
    int t = lua_gettop(L);
    const HazeValues *r = NULL;
    if (lua_type(L, t) == LUA_TTABLE) {
        static const char *const keys[5] = { "baseWidth", "topWidth", "height", "splitX", "splitZ" };
        HazeValues *h = &haze_found[haze_count];
        memset(h, 0, sizeof *h);
        strcpy(h->name, name);
        int any = 0;
        for (int k = 0; k < 5; k++) h->v[k] = haze_field(L, t, keys[k], &any);
        h->active = haze_field(L, t, "activeAtStart", NULL) == 1.0f;
        if (any) { haze_count++; r = h; }
    }
    lua_settop(L, top);
    return r;
}

#endif
