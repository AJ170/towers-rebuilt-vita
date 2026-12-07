/* PS Vita: the videos (platform.h plat_movie_*) through the system's player, sceAvPlayer
 * (H.264 + AAC decoded in hardware; the MP4s of tools/formats/video.py).
 *   - picture: the decoder writes each picture into GPU-mapped memory (allocateTexture); a
 *     GL texture is pointed at it (sceGxmTextureInitLinear, the GPU's YUV 4:2:0 two-plane
 *     format with its own colour conversion), nothing is copied. The GL textures (4, used in
 *     turn, so that a picture still being drawn is not repointed) are made once and kept for
 *     the run: Vita3K went down with GL objects made and freed while it runs (docs/vita-testing.md);
 *     on close they get their own memory back.
 *   - sound: the decoder's 48 kHz stereo frames go to the sound mixer's feed (sound_mix.c).
 *   - the decoder's picture memory is freed only at the next open, when the GPU is surely done
 *     with it (no glFinish: it stalls Vita3K).
 */
#include "platform.h"
#include "sound_mix.h"

#include <psp2/avplayer.h>
#include <psp2/gxm.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <vitaGL.h>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOVIE_TEX 4
#define MOVIE_FREE_MAX 32

static SceAvPlayerHandle P;
static int open_, module_ok, tex_made, cur = -1, pw, ph, logged_audio, pictures;
static GLuint tex[MOVIE_TEX];
static SceGxmTexture own[MOVIE_TEX];      /* each texture's own memory, given back on close */
static uint64_t idle_since;
static void *to_free[MOVIE_FREE_MAX];
static int nfree;

/* The player's own memory: one 16 MB piece of the heap taken at open and given back at close
   (when the player has returned all of it; kept otherwise: 16 MB kept for the run left the
   later levels short of memory), handed out first-fit under a mutex (the player's threads call in). With memalign / free
   for each of its allocations Vita3K went down at the next level load after a player had been
   made, every time. (A memory block of its own: none of 24 MB is left beside the heap.) */
#define ARENA_SIZE (16u << 20)
typedef struct { uint32_t size, used; } Blk;    /* size with the header, a multiple of 16 */
static uint8_t *arena;
static uint32_t arena_peak, arena_now;
static SceKernelLwMutexWork arena_mtx;

static int arena_init(void)
{
    if (arena) return 0;
    arena_now = 0;
    arena = memalign(4096, ARENA_SIZE);
    if (!arena) { plat_log(PLAT_LOG_ERROR, "movie: no player memory"); return -1; }
    Blk *h = (Blk *)arena;
    h->size = ARENA_SIZE; h->used = 0;
    static int mtx_made;
    if (!mtx_made) { sceKernelCreateLwMutex(&arena_mtx, "lotr_movie_mem", 0, 0, NULL); mtx_made = 1; }
    return 0;
}

static void *mem_alloc(void *arg, uint32_t align, uint32_t size)
{
    (void)arg;
    if (align < 16) align = 16;
    /* room for the header, the alignment and the back pointer before the returned address */
    uint32_t need = (size + align + sizeof(Blk) + 4 + 15) & ~15u;
    void *ret = NULL;
    sceKernelLockLwMutex(&arena_mtx, 1, NULL);
    for (uint32_t off = 0; off < ARENA_SIZE;) {
        Blk *h = (Blk *)(arena + off);
        if (!h->used) {   /* join the free blocks after it */
            while (off + h->size < ARENA_SIZE && !((Blk *)(arena + off + h->size))->used)
                h->size += ((Blk *)(arena + off + h->size))->size;
            if (h->size >= need) {
                if (h->size - need >= 64) {   /* split */
                    Blk *n = (Blk *)(arena + off + need);
                    n->size = h->size - need; n->used = 0;
                    h->size = need;
                }
                h->used = 1;
                uintptr_t a = ((uintptr_t)(h + 1) + 4 + align - 1) & ~(uintptr_t)(align - 1);
                ((uint32_t *)a)[-1] = off;
                ret = (void *)a;
                arena_now += h->size;
                if (arena_now > arena_peak) arena_peak = arena_now;
                break;
            }
        }
        off += h->size;
    }
    sceKernelUnlockLwMutex(&arena_mtx, 1);
    if (!ret) plat_log(PLAT_LOG_ERROR, "movie: player memory full (%u bytes asked)", size);
    return ret;
}

static void mem_free(void *arg, void *p)
{
    (void)arg;
    if (!p) return;
    sceKernelLockLwMutex(&arena_mtx, 1, NULL);
    Blk *h = (Blk *)(arena + ((uint32_t *)p)[-1]);
    h->used = 0;
    arena_now -= h->size;
    sceKernelUnlockLwMutex(&arena_mtx, 1);
}

/* picture memory: a CDRAM block mapped for the GPU - or, when vitaGL holds all of the CDRAM (the game program on a real
   Vita: 0x80024309), a piece of vitaGL's own (physically contiguous: in its CDRAM the real decoder never starts; mapped already). The last two are
   for Vita3K: a real Vita's decoder takes plain main memory without a word and stops after a few frames. */
#define POOL_MAX 16
static struct { void *at, *block; } pool[POOL_MAX];      /* vitaGL's pieces: the aligned address, the piece */
/* the player's events, logged; its warnings (0x20) once a film: a looped film (the death menu's eye) sends one each time it
   starts over (0x806a00a1, every 0.8 s: 968 lines for 13 minutes of the menu) - counted, the count logged at the close */
static int warnings;
static void on_event(void *p, int32_t event, int32_t source, void *data)
{
    (void)p; (void)source;
    if (event == 0x20 && warnings++) return;
    plat_log(PLAT_LOG_INFO, "movie: player event 0x%x (0x%x)%s", (unsigned)event, data ? *(unsigned *)data : 0u,
             event == 0x20 ? " - a warning: the next of them only counted" : "");
}
static void *pool_alloc(uint32_t align, uint32_t size)
{
    static const struct { vglMemType type; const char *name; } T[] = { { VGL_MEM_PHYCONT, "contiguous" }, { VGL_MEM_VRAM, "video" } };
    int i = 0;
    while (i < POOL_MAX && pool[i].block) i++;
    for (int k = 0; k < 2 && i < POOL_MAX; k++) {
        void *b = vglMemFree(T[k].type) > size + align ? vglAlloc(size + align, T[k].type) : NULL;
        if (!b) continue;
        pool[i].block = b;
        pool[i].at = (void *)(((uintptr_t)b + align - 1) & ~(uintptr_t)(align - 1));
        plat_log(PLAT_LOG_INFO, "movie: %u bytes of picture memory from vitaGL's %s memory", (unsigned)size, T[k].name);
        return pool[i].at;
    }
    return NULL;
}

static void *gpu_alloc(void *arg, uint32_t align, uint32_t size)
{
    (void)arg;
    plat_log(PLAT_LOG_INFO, "movie: asks for %u, aligned %u", (unsigned)size, (unsigned)align);
    static const struct { uint32_t type, step; const char *name; } KIND[] = {
        { SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 0x40000, "video RAM" },
        { SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, 0x100000, "contiguous main memory" },
        { SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, 0x1000, "main memory" } };
    SceUID b = -1;
    uint32_t want = size;
    int k;
    for (k = 0; k < 3 && b < 0; k++) {
        uint32_t a = align > KIND[k].step ? align : KIND[k].step;
        size = (want + a - 1) & ~(a - 1);
        b = sceKernelAllocMemBlock("lotr_movie", KIND[k].type, size, NULL);
        if (b < 0 && k == 2) {
            void *q = pool_alloc(a > 0x1000 && align < 0x1000 ? 0x1000 : align, want);
            if (q) return q;
        }
        if (b < 0) plat_log(k == 0 ? PLAT_LOG_INFO : PLAT_LOG_WARN, "movie: no picture memory in %s (0x%x, %u bytes)%s", KIND[k].name, b, size,
                            k == 0 ? " - as expected in the game: vitaGL holds the video RAM; the next kind is tried" : "");
        else if (k > 0) plat_log(PLAT_LOG_INFO, "movie: picture memory from %s (%u bytes)", KIND[k].name, size);
    }
    if (b < 0) { plat_log(PLAT_LOG_ERROR, "movie: no picture memory (%u bytes)", want); return NULL; }
    void *p = NULL;
    sceKernelGetMemBlockBase(b, &p);
    sceGxmMapMemory(p, size, SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
    return p;
}

static void gpu_free_now(void *p)
{
    for (int i = 0; i < POOL_MAX; i++)
        if (pool[i].block && pool[i].at == p) { vglFree(pool[i].block); pool[i].block = pool[i].at = NULL; return; }
    SceUID b = sceKernelFindMemBlockByAddr(p, 0);
    sceGxmUnmapMemory(p);
    if (b >= 0) sceKernelFreeMemBlock(b);
}

static void gpu_free(void *arg, void *p)
{
    (void)arg;
    if (!p) return;
    if (nfree < MOVIE_FREE_MAX) to_free[nfree++] = p;
    else gpu_free_now(p);   /* should not happen: a player has a few picture buffers */
}

static void make_textures(void)
{
    if (tex_made) return;
    glGenTextures(MOVIE_TEX, tex);
    for (int i = 0; i < MOVIE_TEX; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        /* 256 x 256: not a tiny texture (those took Vita3K down); replaced by the pictures */
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        own[i] = *vglGetGxmTexture(GL_TEXTURE_2D);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    tex_made = 1;
}

int plat_movie_open(const char *rel)
{
    if (open_) plat_movie_close();
    for (int i = 0; i < nfree; i++) gpu_free_now(to_free[i]);   /* the last video's pictures */
    nfree = 0;
    if (!module_ok) {
        int r = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
        if (r < 0) { plat_log(PLAT_LOG_ERROR, "movie: player module 0x%x", r); return -1; }
        module_ok = 1;
    }
    char path[512];
    snprintf(path, sizeof path, "%s/%s", plat_data_root(), rel);
    SceIoStat st;
    if (sceIoGetstat(path, &st) < 0) { plat_log(PLAT_LOG_ERROR, "movie: no %s", path); return -1; }
    if (arena_init() != 0) return -1;
    make_textures();
    SceAvPlayerInitData d;
    memset(&d, 0, sizeof d);
    d.memoryReplacement.allocate = mem_alloc;
    d.memoryReplacement.deallocate = mem_free;
    d.memoryReplacement.allocateTexture = gpu_alloc;
    d.memoryReplacement.deallocateTexture = gpu_free;
    d.eventReplacement.eventCallback = on_event;
    d.basePriority = 0xA0;
    d.numOutputVideoFrameBuffers = 2;
    d.autoStart = SCE_TRUE;
    d.defaultLanguage = "en";
    P = sceAvPlayerInit(&d);
    /* the handle can look negative (Vita3K: an address such as 0x8b77cfc0); errors are 0x806Axxxx */
    if (P == 0 || ((uint32_t)P & 0xFFFF0000u) == 0x806A0000u) {
        plat_log(PLAT_LOG_ERROR, "movie: sceAvPlayerInit 0x%x", (unsigned)P);
        return -1;
    }
    int r = sceAvPlayerAddSource(P, path);
    if (r < 0) { plat_log(PLAT_LOG_ERROR, "movie: %s: 0x%x", path, r); sceAvPlayerClose(P); return -1; }
    snd_feed_reset();
    snd_output_start();
    open_ = 1; cur = -1; pw = ph = 0; logged_audio = 0; pictures = 0; idle_since = 0; warnings = 0;
    return 0;
}

int plat_movie_update(void)
{
    if (!open_) return 0;
    if (!sceAvPlayerIsActive(P)) {
        /* not yet, or no longer: a real Vita takes half a second and more from the source to the first picture */
        if (!idle_since) idle_since = plat_ticks_us();
        return plat_ticks_us() - idle_since < (pictures ? 300000u : 8000000u);
    }
    idle_since = 0;
    SceAvPlayerFrameInfo fi;
    /* the sound: whole decoder frames while the feed has room */
    for (int k = 0; k < 8 && snd_feed_room() >= 4096; k++) {
        memset(&fi, 0, sizeof fi);
        if (!sceAvPlayerGetAudioData(P, &fi)) break;
        int ch = fi.details.audio.channelCount, rate = (int)fi.details.audio.sampleRate;
        if (!logged_audio) {
            logged_audio = 1;
            plat_log(PLAT_LOG_INFO, "movie: sound %d channel(s), %d Hz, %u bytes a frame", ch, rate, fi.details.audio.size);
        }
        if (rate != SND_RATE || ch < 1 || ch > 2 || !fi.pData) continue;
        int frames = (int)(fi.details.audio.size / (2u * (unsigned)ch));
        const int16_t *s = (const int16_t *)fi.pData;
        if (ch == 2) snd_feed_push(s, frames);
        else {
            int16_t st2[2048 * 2];
            for (int i = 0; i < frames && i < 2048; i++) st2[2 * i] = st2[2 * i + 1] = s[i];
            snd_feed_push(st2, frames < 2048 ? frames : 2048);
        }
    }
    memset(&fi, 0, sizeof fi);
    if (!sceAvPlayerGetVideoData(P, &fi) || !fi.pData) return 1;
    cur = (cur + 1) % MOVIE_TEX;
    pictures++;
    pw = (int)fi.details.video.width; ph = (int)fi.details.video.height;
    glBindTexture(GL_TEXTURE_2D, tex[cur]);
    SceGxmTexture *t = vglGetGxmTexture(GL_TEXTURE_2D);
    sceGxmTextureInitLinear(t, fi.pData, SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC1, (unsigned)pw, (unsigned)ph, 0);
    sceGxmTextureSetMinFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
    glBindTexture(GL_TEXTURE_2D, 0);
    return 2;
}

unsigned plat_movie_texture(int *w, int *h)
{
    if (!open_ || cur < 0) return 0;
    if (w) *w = pw;
    if (h) *h = ph;
    return tex[cur];
}

void plat_movie_loop(int on) { if (open_) sceAvPlayerSetLooping(P, on ? SCE_TRUE : SCE_FALSE); }

uint64_t plat_movie_time_ms(void) { return open_ ? sceAvPlayerCurrentTime(P) : 0; }

void plat_movie_close(void)
{
    if (!open_) return;
    for (int i = 0; i < MOVIE_TEX; i++) {   /* the textures' own memory back */
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        *vglGetGxmTexture(GL_TEXTURE_2D) = own[i];
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    plat_log(PLAT_LOG_INFO, "movie: %d pictures shown, at %u ms, %s; %d player warning(s)", pictures, (unsigned)sceAvPlayerCurrentTime(P),
             sceAvPlayerIsActive(P) ? "skipped" : "ended", warnings);
    plat_crumb("film: player stop");
    if (sceAvPlayerIsActive(P) || !getenv("LOTR_MOVIE_NOSTOP")) sceAvPlayerStop(P);   /* (tests: one that ended by itself is not stopped again) */
    plat_crumb("film: player close");
    sceAvPlayerClose(P);
    if (getenv("LOTR_MOVIE_REST")) sceKernelDelayThread((SceUInt)atoi(getenv("LOTR_MOVIE_REST")) * 1000u);   /* (tests) */
    plat_crumb("film: sound feed reset");
    snd_feed_reset();
    plat_crumb("film: player closed");
    plat_log(PLAT_LOG_INFO, "movie: closed; player memory %u KB at most, %u KB still taken", arena_peak >> 10, arena_now >> 10);
    if (arena_now == 0 && !getenv("LOTR_MOVIE_KEEP")) { free(arena); arena = NULL; }   /* (tests: kept) */
    open_ = 0; cur = -1;
}
