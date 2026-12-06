/* Headless level start-up: objects + script objects + message queue + script VM.
 *
 *   world_check <data root> <folder>       e.g. disc/ps2/files WORLDS
 *
 * Per level bundle: load like CYoGameData (tag-500 objects in table order, script snapshot),
 * run the init walk (ClScriptObj::Init registers handlers and queues OnInit), deliver the
 * message queue (OnInit runs in the ported VM; bindings are stubs that only count). Prints
 * object counts, handler statistics and script errors; ends with a line per level that can
 * be compared with the original later.
 */
#include "platform.h"
#include "script/lua.h"
#include "world/object.h"
#include "world/machine.h"
#include "world/collision.h"
#include "world/pathmap.h"
#include "world/gamedb.h"

#include <dirent.h>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t lib_calls, lib_used[512];
static int stub_lib(vaddr L, int index)
{
    (void)L;
    lib_calls++;
    if (index >= 0 && index < 512) lib_used[index]++;
    return 0;
}

typedef struct { int scripts, with_handlers, events[25]; } Stats;

static void count_script(Obj *o, void *ctx)
{
    Stats *s = ctx;
    if (o->type != OBJT_SCRIPT && o->type != OBJT_SCRIPT2 && o->type != OBJT_SCRIPT3) return;
    s->scripts++;
    if (o->handlers) s->with_handlers++;
    for (int i = 0; i < 25; i++)
        if (o->handlers >> i & 1) s->events[i]++;
}

static int check_level(const char *rel, const char *shown)
{
    size_t size;
    uint8_t *d = plat_file_load(rel, &size);
    Bundle b;
    if (!d || bundle_open(&b, d, size) != 0) { printf("%s: cannot load\n", shown); return 1; }
    memset(vm_base, 0, vm_size);
    lib_calls = 0;
    uint32_t err0 = lua_err.count, load_ops0 = lua_num_operations, rep0 = script_error_reports;
    uint32_t un0 = machine_uninit_args;
    /* (world_load_level leaves the last level first: world_unload_level frees all it held) */
    if (world_load_level(&b) != 0) { printf("%s: load failed\n", shown); plat_free(d); return 1; }
#ifdef _WIN32
    if (getenv("LOTR_SHOW_MEMORY")) {   /* the process's memory after each load */
        PROCESS_MEMORY_COUNTERS_EX pm;
        GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof pm);
        printf("MEM %s %.1f MB\n", shown, pm.PrivateUsage / 1048576.0);
    }
#endif
    uint32_t ops0 = lua_num_operations;
    int grids = 0;
    for (int i = 0; i < pathmap.rooms; i++) grids += room_good(pathmap.room[i]);
    uint32_t tris = 0;
    if (coll_world) memcpy(&tris, coll_world->base + 0x8c, 4);
    printf("%s: collision world %s (%u triangles), path map %d rooms (%d with a grid), %d doors; "
           "databases: %d enemies, %d weapons, %d linked anims, %d blasts, %d pickups, %d projectiles, "
           "%d upgrades\n", shown, coll_world ? "loaded" : "none", tris, pathmap.rooms, grids, pathmap.doors,
           gamedb[GDB_ENEMY].count, gamedb[GDB_WEAPON].count, gamedb[GDB_LINKED_ANIM].count,
           gamedb[GDB_BLAST].count, gamedb[GDB_PICKUP].count, gamedb[GDB_PROJECTILE].count,
           gamedb[GDB_UPGRADE].count);
    int states = 0, masks = 0, rules = 0, trans = 0;
    for (int i = 0; i < as_manager.count; i++) {
        AnimMachine *m = (AnimMachine *)as_manager.machines[i];
        states += m->nstates; masks += m->nmasks;
        for (StateRule *r = m->rules; r; r = r->next) rules++;
        for (int a = 0; a < 64; a++) for (int c = 0; c < 64; c++) trans += m->trans[a][c] != 0;
    }
    for (int i = 0; i < bs_manager.count; i++) {
        BrainMachine *m = (BrainMachine *)bs_manager.machines[i];
        states += m->nstates; masks += m->nmasks;
        for (StateRule *r = m->rules; r; r = r->next) rules++;
    }
    printf("%s: %d anim + %d brain machines: %d states, %d masks, %d rules, %d transitions, "
           "%u load instructions, %u arg reports, %u uninit-arg cases\n", shown,
           as_manager.count, bs_manager.count, states, masks, rules, trans,
           ops0 - load_ops0, script_error_reports - rep0, machine_uninit_args - un0);
    msg_handle_deferred();
    Stats s;
    memset(&s, 0, sizeof s);
    world_foreach(0xFFFFFFFFu, count_script, &s);
    int per_type[OBJT_COUNT] = { 0 };
    for (int t = 0; t < OBJT_COUNT; t++)
        for (Obj *o = world.lists[t]; o; o = o->next) per_type[t]++;
    printf("%s: %d objects (%d script, %d with handlers; OnInit %d), %u instructions, "
           "%u library calls, %u script errors, Lua stack top %+d\n",
           shown, world.count, s.scripts, s.with_handlers, s.events[0x15],
           lua_num_operations - ops0, lib_calls, lua_err.count - err0,
           (int)(vm_u32(script_state + LS_TOP) - vm_u32(script_state + LS_STACK)) / 8);
    plat_free(d);
    return 0;
}

static int names_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: world_check <data root> <folder>\n");
        return 2;
    }
    if (vm_init(0x400000) != 0) return 1;
    for (int i = 0; i < 512; i++) lua_lib[i] = stub_lib;
    machine_bindings_install();
    event_bindings_install();
    plat_set_data_root(argv[1]);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/%s", argv[1], argv[2]);
    DIR *dp = opendir(dir);
    if (!dp) { printf("no folder %s\n", dir); return 1; }
    char *names[256];
    int n = 0;
    struct dirent *e;
    while ((e = readdir(dp)) && n < 256) {
        size_t l = strlen(e->d_name);
        if (l > 4 && e->d_name[l - 4] == '.' && (e->d_name[l - 3] | 32) == 'b' &&
            (e->d_name[l - 2] | 32) == 'f')
            names[n++] = strdup(e->d_name);
    }
    closedir(dp);
    qsort(names, n, sizeof *names, names_cmp);
    int bad = 0;
    for (int i = 0; i < n; i++) {
        char rel[1024];
        snprintf(rel, sizeof rel, "%s/%s", argv[2], names[i]);
        bad += check_level(rel, names[i]);
        free(names[i]);
    }
    int used = 0;
    for (int i = 0; i < 512; i++) used += lib_used[i] != 0;
    printf("bindings called during start-up (all levels): %d different\n", used);
    return bad != 0;
}
