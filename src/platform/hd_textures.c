/* see hd_textures.h */
#include "hd_textures.h"

#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int hd_textures_off;
static int chosen = 2;

static const char *const LEVEL[14] = { "00isul1", "01weat1", "02gate2", "04balin1", "13amon1", "14fang2", "16rohan1", "16rohan2", "16rohan3", "17top1",
                                       "18hole1", "20yard1", "21orth1", "21orth2" };
typedef struct { uint32_t key, offset, size; uint8_t factor, level, kind; } Entry;       /* (the kinds: tools/hd_textures.py) */
static Entry *list;                     /* of all the files, by the key */
static int count, asked;
static PlatFile *file;                  /* the one read last stays open */
static int file_level = -1;
static int used;
/* the level's file, read whole on another core (hd_textures_prefetch) */
static uint8_t *pre_buf;
static size_t pre_size;
static int pre_level = -1;
static volatile int pre_state;          /* 0 none, 1 being read, 2 there, -1 not there */
static char pre_path[40];
static uint32_t used_bytes;

static int by_key(const void *a, const void *b)
{
    uint32_t x = ((const Entry *)a)->key, y = ((const Entry *)b)->key;
    return x < y ? -1 : x > y;
}
static PlatFile *open_level(int l)
{
    if (file_level == l) return file;
    char p[40];
    if (file) plat_file_close(file);
    snprintf(p, sizeof p, chosen == 1 ? "hd/2x/%s.htp" : "hd/%s.htp", LEVEL[l]);
    file = plat_file_open(p);
    file_level = file ? l : -1;
    return file;
}

static void load_lists(void)
{
    asked = 1;
    for (int l = 0; l < 14; l++) {
        PlatFile *f = open_level(l);
        uint32_t h[2];
        if (!f || plat_file_read(f, h, 8) != 8 || memcmp(h, "HTP1", 4) || h[1] > 4096) continue;
        uint32_t *e = malloc(h[1] * 16u);
        Entry *more = realloc(list, ((size_t)count + h[1]) * sizeof *list);
        if (more) list = more;
        if (e && more && plat_file_read(f, e, h[1] * 16u) == h[1] * 16u)
            for (uint32_t i = 0; i < h[1]; i++) {
                Entry n = { e[4 * i], e[4 * i + 1], e[4 * i + 2], (uint8_t)e[4 * i + 3], (uint8_t)l, (uint8_t)(e[4 * i + 3] >> 8) };
                if (n.factor == 2 || n.factor == 4) list[count++] = n;
            }
        free(e);
    }
    if (count) qsort(list, (size_t)count, sizeof *list, by_key);
    plat_log(PLAT_LOG_INFO, "sharper textures: %d in the data folder (%s)", count, chosen == 1 ? "hd/2x" : "hd");
}

static void pre_read(void)
{
    size_t n = 0;
    uint64_t t0 = plat_ticks_us();
    uint8_t *d = plat_file_load(pre_path, &n);
    pre_buf = d;
    pre_size = d ? n : 0;
    __sync_synchronize();
    pre_state = d ? 2 : -1;
    plat_log(PLAT_LOG_INFO, "sharper textures: %s read whole in %u ms (%u KB)", pre_path, (unsigned)((plat_ticks_us() - t0) / 1000),
             (unsigned)(pre_size / 1024));
}
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
static void nap(void) { sceKernelDelayThread(1000); }
static int pre_main(SceSize args, void *argp) { (void)args; (void)argp; pre_read(); return sceKernelExitDeleteThread(0); }
#else
static void nap(void) {}       /* (the PC reads it at once: never waited for) */
#endif

void hd_textures_prefetch(const char *level)
{
    hd_textures_prefetch_free();
    if (hd_textures_off || chosen == 0) return;
    for (int l = 0; l < 14; l++) {
        if (strcmp(level, LEVEL[l])) continue;
        snprintf(pre_path, sizeof pre_path, chosen == 1 ? "hd/2x/%s.htp" : "hd/%s.htp", LEVEL[l]);
        pre_level = l;
        pre_state = 1;
#ifdef __vita__
        SceUID t = sceKernelCreateThread("lotr_hd_read", pre_main, 0x10000100, 0x4000, 0, 0x20000 /* core 1 */, NULL);
        if (t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0) return;
        if (t >= 0) sceKernelDeleteThread(t);
#endif
        pre_read();     /* (the PC: at once) */
        return;
    }
}

void hd_textures_prefetch_free(void)
{
    while (pre_state == 1) nap();       /* (its thread still reading) */
    free(pre_buf);
    pre_buf = NULL;
    pre_size = 0;
    pre_level = -1;
    pre_state = 0;
}

/* a piece of a level's file: from the whole file when it is read, else read */
static int piece(int level, uint32_t offset, void *dst, uint32_t n)
{
    if (level == pre_level) {
        while (pre_state == 1) nap();
        if (pre_state == 2 && (size_t)offset + n <= pre_size) { memcpy(dst, pre_buf + offset, n); return 0; }
    }
    PlatFile *f = open_level(level);
    return f && !plat_file_seek(f, (long)offset) && plat_file_read(f, dst, n) == n ? 0 : -1;
}

void hd_textures_choose(int which)
{
    if (which == chosen) return;
    chosen = which;
    free(list);
    list = NULL;
    count = asked = 0;
    if (file) plat_file_close(file);
    file = NULL;
    file_level = -1;
}

/* a texture stored with all its sizes */
static uint8_t *whole(const Entry *e, const XbTexture *t, XbTexture *big)
{
    XbTexture b = *t;
    b.w = t->w * e->factor;
    b.h = t->h * e->factor;
    b.format = e->kind == 1 ? XBFMT_DXT5 : XBFMT_LIN_A8R8G8B8;
    b.mips = e->kind == 1 ? t->mips + (e->factor == 4 ? 2 : 1) : 1;
    b.size = 0;
    for (int m = 0; m < b.mips; m++) b.size += xbtex_mip_bytes(&b, m);
    if (b.size != e->size) return NULL;
    uint8_t *d = malloc(b.size);
    if (!d || piece(e->level, e->offset, d, b.size)) { free(d); return NULL; }
    b.pixels = d;
    *big = b;
    used++;
    used_bytes += b.size;
    return d;
}

uint8_t *hd_texture(const XbTexture *t, XbTexture *big)
{
    if (hd_textures_off || chosen == 0 || t->w > 256 || t->h > 256 || t->w < 16 || t->h < 16) return NULL;
    if (t->format != XBFMT_DXT1 && t->format != XBFMT_A1R5G5B5 && t->format != XBFMT_A8R8G8B8 && t->format != XBFMT_DXT5) return NULL;
    if (!asked) load_lists();
    if (!count) return NULL;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < t->size; i++) h = (h ^ t->pixels[i]) * 0x01000193u;
    int lo = 0, hi = count;
    while (lo < hi) { int m = (lo + hi) >> 1; if (list[m].key < h) lo = m + 1; else hi = m; }
    if (lo == count || list[lo].key != h) return NULL;
    const int prefer = pre_level >= 0 ? pre_level : file_level;
    for (int k = lo; k < count && list[k].key == h; k++) if (list[k].level == prefer) lo = k;      /* (the level's own, or the open file's, if it has it) */
    const Entry *e = &list[lo];
    if (e->kind) return whole(e, t, big);
    if (t->format != XBFMT_DXT1) return NULL;
    uint32_t want = 0;
    for (int f = e->factor; f > 1; f >>= 1) want += (uint32_t)(t->w * f / 4) * (uint32_t)(t->h * f / 4) * 8u;
    if (want != e->size) return NULL;
    uint8_t *d = malloc((size_t)e->size + t->size);
    if (!d || piece(e->level, e->offset, d, e->size)) { free(d); return NULL; }
    memcpy(d + e->size, t->pixels, t->size);
    *big = *t;
    big->w = t->w * e->factor;
    big->h = t->h * e->factor;
    big->mips = t->mips + (e->factor == 4 ? 2 : 1);
    big->pixels = d;
    big->size = e->size + t->size;
    used++;
    used_bytes += e->size;
    return d;
}

void hd_textures_stats(int *n, uint32_t *bytes) { *n = used; *bytes = used_bytes; used = 0; used_bytes = 0; }
