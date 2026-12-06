/* Headless check of the script VM port on every level's script snapshot (no oracle):
 * loads the tag-400 asset like ClScriptVM::SetScriptData, then calls every Lua function
 * (globals and table fields, as tests/oracle lua_exec does) with the library calls stubbed.
 * Reports calls, instructions, script errors and library-call counts per binding index.
 *
 *   script_check <data root> <folder>      e.g. disc/ps2/files WORLDS  /  disc/xbox Worlds
 */
#include "bundle.h"
#include "platform.h"
#include "script/lua.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VM_SIZE   0x03000000u
#define SNAP_VA   0x02800000u
#define NIL_VA    0x00001000u

static uint32_t lib_calls[512];
static int stub_lib(vaddr L, int index)
{
    (void)L;
    if (index >= 0 && index < 512) lib_calls[index]++;
    return 0;
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static uint32_t img_len;
static uint8_t *pristine;

static int load_snapshot(const Bundle *b)
{
    int i = bundle_find(b, BFF_TAG_SCRIPT);
    if (i < 0) return 0;
    const uint8_t *blob = bundle_data(b, (uint32_t)i);
    uint32_t nfix = rd32(blob), size = bundle_asset_size(b, (uint32_t)i);
    img_len = size - 4 - 4 * nfix;
    memcpy(vm_base + SNAP_VA, blob + 4 + 4 * nfix, img_len);
    for (uint32_t k = 0; k < nfix; k++) {
        uint32_t slot = rd32(blob + 4 + 4 * k), v = vm_u32(SNAP_VA + slot);
        vm_w32(SNAP_VA + slot, v == 0xFFFFFFFFu ? 0 : SNAP_VA + v);
    }
    vm_w32(SNAP_VA + LS_500, 500);
    free(pristine);
    pristine = malloc(img_len);
    memcpy(pristine, vm_base + SNAP_VA, img_len);
    lua_valid_lo = SNAP_VA;
    lua_valid_hi = SNAP_VA + img_len;
    return 1;
}

static void push_obj(vaddr *top, uint32_t tag, uint32_t v)
{
    vm_w32(*top, tag);
    vm_w32(*top + 4, v);
    *top += 8;
}

static int check_level(const char *rel, const char *shown)
{
    size_t size;
    uint8_t *d = plat_file_load(rel, &size);
    Bundle b;
    if (!d || bundle_open(&b, d, size) != 0) { printf("%s: cannot load\n", shown); return 1; }
    if (!load_snapshot(&b)) { printf("%s: no scripts\n", shown); plat_free(d); return 0; }
    plat_free(d);

    vaddr L = SNAP_VA, gt = vm_u32(L + LS_GT);
    uint32_t funcs = 0, calls = 0, errors = 0, insns = 0;
    static const float nums[] = { 0, 1, 2, 3, 4, 5, 10, 40, 121, -1, 0.5f };
    for (uint32_t i = 0; i < vm_u32(gt + HASH_SIZE); i++) {
        vaddr nd = vm_u32(gt + HASH_NODE) + i * NODE_BYTES;
        uint32_t vt = vm_u32(nd + NODE_VAL), vv = vm_u32(nd + NODE_VAL + 4);
        /* targets: this global if a function, else the functions stored in it */
        uint32_t list_n = 0;
        vaddr fns[512], selfs[512];
        if (vt == LUA_TFUNCTION) { fns[list_n] = vv; selfs[list_n++] = 0; }
        else if (vt == LUA_TTABLE)
            for (uint32_t j = 0; j < vm_u32(vv + HASH_SIZE) && list_n < 512; j++) {
                vaddr n2 = vm_u32(vv + HASH_NODE) + j * NODE_BYTES;
                if (vm_u32(n2) != LUA_TNIL && vm_u32(n2 + NODE_VAL) == LUA_TFUNCTION) {
                    fns[list_n] = vm_u32(n2 + NODE_VAL + 4);
                    selfs[list_n++] = nd + NODE_VAL;
                }
            }
        for (volatile uint32_t f = 0; f < list_n; f++) {
            vaddr p = vm_u32(fns[f] + CL_F);
            if (p < SNAP_VA || p >= SNAP_VA + img_len) continue; /* build-tool closure */
            funcs++;
            for (volatile int v = 0; v < 4; v++) {
                memcpy(vm_base + SNAP_VA, pristine, img_len);
                vaddr top = vm_u32(L + LS_TOP), func = top;
                push_obj(&top, LUA_TFUNCTION, fns[f]);
                if (selfs[f]) push_obj(&top, vm_u32(selfs[f]), vm_u32(selfs[f] + 4));
                uint32_t r = (uint32_t)v * 2654435761u + 7;
                for (int a = 0; a < 3; a++) {
                    r = r * 1103515245u + 12345u;
                    uint32_t k = (r >> 16) % 13;
                    if (k < 11) { uint32_t bits; memcpy(&bits, &nums[k], 4); push_obj(&top, LUA_TNUMBER, bits); }
                    else if (k == 11) push_obj(&top, LUA_TNIL, 0);
                    else push_obj(&top, LUA_TTABLE, gt);
                }
                vm_w32(L + LS_TOP, top);
                jmp_buf jb;
                lua_err.jb = &jb;
                lua_num_operations = 0;
                lua_budget = 200000;
                calls++;
                if (setjmp(jb)) { errors++; insns += lua_num_operations; continue; }
                lua_call_func(L, func, -1);
                insns += lua_num_operations;
            }
        }
    }
    lua_err.jb = NULL;
    printf("%s: %u functions, %u calls, %u instructions, %u script errors\n", shown, funcs,
           calls, insns, errors);
    return 0;
}

static int names_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: script_check <data root> <folder>\n");
        return 2;
    }
    vm_base = plat_alloc(VM_SIZE);
    vm_w32(NIL_VA, LUA_TNIL);
    lua_nilobject = NIL_VA;
    for (int i = 0; i < 512; i++) lua_lib[i] = stub_lib;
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
    uint32_t used = 0, total = 0;
    for (int i = 0; i < 512; i++) { if (lib_calls[i]) used++; total += lib_calls[i]; }
    printf("library calls: %u in all, %u different bindings used\n", total, used);
    if (getenv("SCRIPT_CHECK_BINDINGS"))   /* per binding: "binding <index> <calls>" */
        for (int i = 0; i < 512; i++)
            if (lib_calls[i]) printf("binding %d %u\n", i, lib_calls[i]);
    plat_free(vm_base);
    return bad != 0;
}
