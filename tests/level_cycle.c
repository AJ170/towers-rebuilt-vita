/* Plays every level of a data folder in a row, several rounds, and checks that leaving a level
 * gives its memory back (world_unload_level / the level heap).
 *
 *   level_cycle <data root> [rounds] [frames]      e.g. level_cycle disc/xbox 4 60
 *
 * Each level: loaded like ClGameModePlay (level_start), `frames` frames of the game loop with no
 * input (default 60), then level_end, which frees the level. Printed per level: the level heap
 * (what the level allocated) at its peak and after leaving; per round: the C heap's bytes in use
 * (all allocations of the program, counted by walking the heap) and the process's private memory.
 * Passes when every level leaves 0 bytes in the level heap and the last round ends with no more
 * memory in use than the first (64 KB of slack for the C library's own bits).
 * LOTR_NO_UNLOAD=1 skips the unload (the old behaviour, for the before/after comparison).
 */
#include "level.h"
#include "platform.h"
#include "script/lua.h"
#include "world/object.h"
#include "world/gamedata.h"
#include "world/level_heap.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <malloc.h>
#include <windows.h>
#include <psapi.h>
#endif

/* the C heap's bytes in use (every malloc of the program); 0 where it cannot be counted */
static double heap_mb(void)
{
#ifdef _WIN32
    _HEAPINFO hi;
    hi._pentry = NULL;
    size_t used = 0;
    int r;
    while ((r = _heapwalk(&hi)) == _HEAPOK)
        if (hi._useflag == _USEDENTRY) used += hi._size;
    return used / 1048576.0;
#else
    return 0.0;
#endif
}

static double private_mb(void)
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pm;
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof pm);
    return pm.PrivateUsage / 1048576.0;
#else
    return 0.0;
#endif
}

static int cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: level_cycle <data root> [rounds] [frames]\n"); return 2; }
    int rounds = argc > 2 ? atoi(argv[2]) : 4, frames = argc > 3 ? atoi(argv[3]) : 60;
    int unload = !getenv("LOTR_NO_UNLOAD");
    setvbuf(stdout, NULL, _IONBF, 0);
    if (vm_init(0x400000) != 0) { printf("no script memory\n"); return 1; }
    plat_set_data_root(argv[1]);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/Worlds", argv[1]);
    DIR *d = opendir(dir);
    if (!d) { printf("no %s\n", dir); return 1; }
    char *names[64];
    int n = 0;
    for (struct dirent *e; (e = readdir(d)) && n < 64;) {
        size_t l = strlen(e->d_name);
        if (l > 4 && !strcmp(e->d_name + l - 4, ".bfa")) names[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof *names, cmp);
    printf("%d levels, %d rounds, %d frames each%s\n", n, rounds, frames, unload ? "" : " (LOTR_NO_UNLOAD: no unload)");
    level_connect();
    double first = 0, last = 0, first_priv = 0, last_priv = 0;
    int bad = 0;
    for (int round = 1; round <= rounds; round++) {
        for (int i = 0; i < n; i++) {
            char rel[256];
            snprintf(rel, sizeof rel, "Worlds/%s", names[i]);
            size_t size;
            uint8_t *data = plat_file_load(rel, &size);
            Bundle b;
            if (!data || bundle_open(&b, data, size) != 0) { printf("cannot load %s\n", rel); return 1; }
            gcfg_init_curr_game_data();
            gcfg_set_hero(1);
            gcfg_clear_respawn();
            if (level_start(&b) != 0) { printf("%s: level start failed\n", rel); return 1; }
            int objects = world.count;
            LevelPad pad;
            memset(&pad, 0, sizeof pad);
            pad.connected = 1;
            for (int f = 0; f < frames; f++)
                if (level_frame(&pad, 1000.0f / 30.0f)) break;
            LevelHeapStats in = level_heap_stats();
            if (unload) level_end();
            LevelHeapStats out = level_heap_stats();
            plat_free(data);
            if (round == 1 || round == rounds)
                printf("round %d %-13s %4d objects, level heap %6.2f MB in %6zu blocks -> after leaving %zu bytes in %zu blocks\n",
                       round, names[i], objects, in.bytes / 1048576.0, in.blocks, out.bytes, out.blocks);
            if (unload && out.blocks) bad++;
        }
        double h = heap_mb(), p = private_mb();
        printf("round %d done: C heap %.2f MB in use, process private memory %.1f MB, level heap peak %.2f MB\n",
               round, h, p, level_heap_stats().peak_bytes / 1048576.0);
        if (round == 1) { first = h; first_priv = p; }
        last = h;
        last_priv = p;
    }
    printf("memory after round 1: %.2f MB (private %.1f MB); after round %d: %.2f MB (private %.1f MB); "
           "growth %.2f MB\n", first, first_priv, rounds, last, last_priv, last - first);
    if (last - first > 0.0625) bad++;
    printf("%s\n", bad ? "FAILED: memory is kept after leaving levels" : "passed: leaving a level gives its memory back");
    for (int i = 0; i < n; i++) free(names[i]);
    return bad ? 1 : 0;
}
