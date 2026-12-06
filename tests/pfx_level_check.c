/* Particle effects running inside a level, through the game's own load and frame.
 *
 *   pfx_level_check <data root> <folder> [frames]     e.g. disc/xbox Worlds 900
 *
 * Per Xbox level bundle: world_load_level (which sets the particle manager up, initializes the
 * machine from the tag-700 asset and opens the world for the scene registration), then
 * `frames` frames of world_update at 30 frames a second; every 10 frames an effect of the
 * level starts at a random place inside the world's box (some with a lifetime, some until they
 * end, some ended early by id). Prints what ran: effects started, the most objects and
 * particles alive at once, how many objects the world tree held, and that everything ended
 * once the level stopped starting effects. Not an oracle check (tests/oracle has those).
 */
#include "platform.h"
#include "script/lua.h"
#include "world/object.h"
#include "world/machine.h"
#include "world/scene.h"
#include "fx/pfx.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int stub_lib(vaddr L, int index) { (void)L; (void)index; return 0; }

static uint32_t seed = 12345;
static uint32_t rnd(void) { seed = seed * 1103515245u + 12345u; return seed >> 8; }
static float rng(float a, float b) { return a + (b - a) * (float)(rnd() % 10000) / 10000.0f; }

static int count_registered(void)
{
    int n = 0;
    for (const SceneEntry *e = scene.head; e; e = e->next)
        for (int i = 0; i < PFX_MGR_OBJS; i++) n += e->obj == &pfx_objs[i].coll;
    return n;
}

/* the particles of the manager's 64 objects only: the level's own particle objects (record
 * type 9, levelobjs.c) are effects of their own that run for the whole level, as on the Xbox */
static int mgr_particles(void)
{
    int n = 0;
    for (int i = 0; i < PFX_MGR_OBJS; i++)
        for (int k = 0; k < PFX_SLOTS; k++)
            for (const PfxParticle *e = pfx_objs[i].patterns[k].list; e; e = e->next) n++;
    return n;
}

static int check_level(const char *rel, const char *shown, int frames)
{
    size_t size;
    uint8_t *d = plat_file_load(rel, &size);
    Bundle b;
    if (!d || bundle_open(&b, d, size) != 0) { printf("%s: cannot load\n", shown); return 1; }
    memset(vm_base, 0, vm_size);
    if (world_load_level(&b) != 0) { printf("%s: load failed\n", shown); plat_free(d); return 1; }
    int neff = pfx_effect_count();
    int wi = bundle_find(&b, 0);
    if (!pfx_machine_valid() || neff == 0 || wi < 0) {
        printf("%s: no Xbox particle effects (skipped)\n", shown);
        plat_free(d);
        return 0;
    }
    const uint8_t *w = bundle_data(&b, (uint32_t)wi);
    uint32_t root;
    memcpy(&root, w + 0x44, 4);
    float lo[3], hi[3];
    memcpy(lo, w + root, 12);
    memcpy(hi, w + root + 0x10, 12);
    long started = 0, failed = 0, ended_early = 0, max_objs = 0, max_parts = 0, max_reg = 0;
    int32_t ids[64];
    int nids = 0;
    const float dt = 1.0f / 30.0f;
    int stop_at = frames * 2 / 3;   /* the last third: nothing new, everything should end */
    for (int f = 0; f < frames; f++) {
        if (f < stop_at && f % 10 == 0) {
            float pos[3], rot[3] = { 0.0f, 0.0f, rng(-3.14f, 3.14f) };
            for (int k = 0; k < 3; k++) pos[k] = rng(lo[k], hi[k]);
            float life = rnd() % 3 ? -1.0f : rng(0.5f, 4.0f);
            int32_t id = pfx_generate((int32_t)pfx_effect_id((int)(rnd() % (uint32_t)neff)), pos, rot, life);
            if (id) { started++; ids[nids++ % 64] = id; } else failed++;
            if (nids && rnd() % 8 == 0) { pfx_destroy(ids[rnd() % (uint32_t)(nids < 64 ? nids : 64)], (int)(rnd() % 2)); ended_early++; }
        }
        if (f == stop_at)   /* effects that would run for ever (loops) are stopped softly */
            for (int i = 0; i < PFX_MGR_OBJS; i++) pfx_destroy_obj(&pfx_objs[i], 1);
        world_update(dt * 1000.0f);
        if (pfx_mgr.used.count > max_objs) max_objs = pfx_mgr.used.count;
        if (pfx_alive > max_parts) max_parts = pfx_alive;
        int r = count_registered();
        if (r > max_reg) max_reg = r;
    }
    /* then until the last particle has gone (at most 100 s more) */
    int extra = 0;
    while ((pfx_mgr.used.count || mgr_particles()) && extra < 3000) { world_update(dt * 1000.0f); extra++; }
    printf("%s: %d effects; %d frames: %ld started (%ld refused), %ld ended early; at most %ld objects, "
           "%ld particles, %ld objects in the world tree; %d frames more: %d objects, %d particles, %d in the tree\n",
           shown, neff, frames, started, failed, ended_early, max_objs, max_parts, max_reg, extra, pfx_mgr.used.count,
           (int)pfx_alive, count_registered());
    for (const PfxElem *el = pfx_mgr.used.head; el; el = el->next) {
        const PfxObj *o = el->obj;
        printf("  still running: effect %u, soft-killed %d, lifetime %g, patterns:", o->effect, o->soft_killed, el->lifetime);
        for (int k = 0; k < PFX_SLOTS; k++) {
            const PfxPattern *p = &o->patterns[k];
            if (!p->emit) continue;
            int n = 0;
            for (PfxParticle *e = p->list; e; e = e->next) n++;
            printf(" [%d: emit %u tick %u kill %u stopped %d, %d alive", k, p->id_emit, p->id_tick, p->id_kill, p->stopped, n);
            if (p->list) printf(", first age %g life %g", p->list->age, p->list->life);
            printf("]");
        }
        printf("\n");
    }
    /* what is left (killAlpha particles nothing fades keep living, as on the Xbox) ends hard */
    int kept = pfx_mgr.used.count;
    for (int i = 0; i < PFX_MGR_OBJS; i++) pfx_destroy_obj(&pfx_objs[i], 0);
    world_update(dt * 1000.0f);
    if (kept) printf("%s: %d kept running, ended hard: %d objects, %d particles, %d in the tree\n", shown, kept,
                     pfx_mgr.used.count, (int)pfx_alive, count_registered());
    int bad = started == 0 || max_parts == 0 || max_reg == 0 || pfx_mgr.used.count != 0 || mgr_particles() != 0 ||
              count_registered() != 0;
    if (bad) printf("%s: FAILED\n", shown);
    plat_free(d);
    return bad;
}

static int names_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: pfx_level_check <data root> <folder> [frames]\n");
        return 2;
    }
    int frames = argc > 3 ? atoi(argv[3]) : 900;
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
        if (l > 4 && e->d_name[l - 4] == '.' && (e->d_name[l - 3] | 32) == 'b' && (e->d_name[l - 2] | 32) == 'f' &&
            (e->d_name[l - 1] | 32) == 'a')   /* the levels (.bfa), not their language parts */
            names[n++] = strdup(e->d_name);
    }
    closedir(dp);
    qsort(names, n, sizeof *names, names_cmp);
    int bad = 0;
    for (int i = 0; i < n; i++) {
        char rel[1024];
        snprintf(rel, sizeof rel, "%s/%s", argv[2], names[i]);
        bad += check_level(rel, names[i], frames);
        free(names[i]);
    }
    printf("pfx_level_check: %d levels, %d failed\n", n, bad);
    return bad != 0;
}
