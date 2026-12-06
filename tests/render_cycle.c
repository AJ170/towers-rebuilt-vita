/* Part 8 of the Vita test app on the PC, with guarded memory: every Xbox level in turn (world,
 * props, water, weather, lens drops), N frames each, freed before the next - the same calls as
 * tests/vita/vita_test.c's LevelScene. Every malloc'd block of the renderer gets guard bytes
 * before and after it (linker --wrap); they are checked when the block is freed and, for all
 * live blocks, between levels. A write past a block's end is reported with the block's size
 * and where the program was.
 *
 *   render_cycle <xbox Worlds folder> [frames per level, default 240] [rounds, default 1]
 */
#include "platform.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "world_gl.h"
#include "props_gl.h"
#include "weather_gl.h"
#include "light_gl.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- guarded heap ------------------------------------------------------------------------ */

#define GUARD 64
#define FILLB 0xA5
typedef struct Blk { struct Blk *prev, *next; size_t size; uint32_t magic, pad; uint8_t front[GUARD]; } Blk;
static Blk *g_live;
static const char *g_where = "start";
static long g_bad;

void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t m);
void *__real_realloc(void *p, size_t n);
void __real_free(void *p);

static int check(const Blk *b, const char *how)
{
    int bad = b->magic != 0x5AFEB10C;
    for (int i = 0; i < GUARD && !bad; i++) bad |= b->front[i] != FILLB;
    const uint8_t *tail = (const uint8_t *)(b + 1) + b->size;
    int at = -1;
    for (int i = 0; i < GUARD; i++) if (tail[i] != FILLB) { at = i; break; }
    if (bad || at >= 0) {
        g_bad++;
        fprintf(stderr, "GUARD %s: block of %zu bytes at %p: %s%s (byte %d past the end) - during: %s\n", how, b->size,
                (void *)(b + 1), bad ? "front damaged " : "", at >= 0 ? "written past its end" : "", at, g_where);
        return -1;
    }
    return 0;
}

void *__wrap_malloc(size_t n)
{
    Blk *b = __real_malloc(sizeof *b + n + GUARD);
    if (!b) return NULL;
    b->size = n; b->magic = 0x5AFEB10C;
    memset(b->front, FILLB, GUARD);
    memset((uint8_t *)(b + 1) + n, FILLB, GUARD);
    b->prev = NULL; b->next = g_live;
    if (g_live) g_live->prev = b;
    g_live = b;
    return b + 1;
}

void __wrap_free(void *p)
{
    if (!p) return;
    Blk *b = (Blk *)p - 1;
    check(b, "at free");
    if (b->prev) b->prev->next = b->next; else g_live = b->next;
    if (b->next) b->next->prev = b->prev;
    b->magic = 0;
    __real_free(b);
}

void *__wrap_calloc(size_t n, size_t m)
{
    void *p = __wrap_malloc(n * m);
    if (p) memset(p, 0, n * m);
    return p;
}

void *__wrap_realloc(void *p, size_t n)
{
    if (!p) return __wrap_malloc(n);
    Blk *b = (Blk *)p - 1;
    void *q = __wrap_malloc(n);
    if (q) memcpy(q, p, b->size < n ? b->size : n);
    __wrap_free(p);
    return q;
}

static void check_all(const char *when)
{
    long n = 0;
    for (Blk *b = g_live; b; b = b->next, n++) check(b, when);
    printf("  [%s: %ld live blocks checked, %ld damaged so far]\n", when, n, g_bad);
}

/* ---- the level scene (as vita_test.c) ------------------------------------------------------ */

typedef struct {
    uint8_t *buf;
    size_t size;
    XbWorld world;
    WorldGL gl;
    XbProps props;
    PropsGL pgl;
    WeatherGL wx;
    int ok, have_props, have_wx;
    float eye[3], yaw, pitch, diag;
} Scene;

static int load(Scene *S, const char *path)
{
    memset(S, 0, sizeof *S);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    S->size = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    S->buf = malloc(S->size);
    if (fread(S->buf, 1, S->size, f) != S->size) { fclose(f); return -1; }
    fclose(f);
    g_where = "xbworld_load_bundle";
    if (xbworld_load_bundle(&S->world, S->buf, S->size) != 0) return -1;
    world_gl_cloud_far = world_gl_mission_far(path);
    g_where = "world_gl_init";
    if (world_gl_init(&S->gl, &S->world) != 0) return -1;
    S->ok = 1;
    S->diag = sqrtf((S->world.max[0] - S->world.min[0]) * (S->world.max[0] - S->world.min[0]) +
                    (S->world.max[1] - S->world.min[1]) * (S->world.max[1] - S->world.min[1]));
    g_where = "props";
    if (xbprops_load_bundle(&S->props, S->buf, S->size) == 0 && props_gl_init(&S->pgl, &S->props, &S->world) == 0) {
        S->gl.after_level = (void (*)(void *, const float *))props_gl_draw;
        S->gl.after_ctx = &S->pgl;
        S->have_props = 1;
    }
    g_where = "weather_gl_init";
    S->have_wx = weather_gl_init(&S->wx, &S->world, 60.0f) == 0;
    if (S->world.has_start) {
        for (int k = 0; k < 3; k++) S->eye[k] = S->world.start_pos[k];
        S->eye[2] += 1.5f;
        S->yaw = S->world.start_yaw;
    } else {
        S->eye[0] = (S->world.min[0] + S->world.max[0]) / 2;
        S->eye[1] = (S->world.min[1] + S->world.max[1]) / 2;
        S->eye[2] = S->world.min[2] + (S->world.max[2] - S->world.min[2]) * 0.6f;
    }
    S->pitch = -0.15f;
    return 0;
}

static void frame(Scene *S, float dt, float t, int w, int h)
{
    S->yaw += 0.2f * dt;
    float zn = S->diag * 0.0005f, zf = S->diag * 2.0f;
    g_where = "weather_gl_begin";
    if (S->have_wx) weather_gl_begin(&S->wx, w, h);
    gfx_gl_begin_frame(w, h, 0.45f, 0.55f, 0.7f);
    g_where = "world_gl_render";
    world_gl_render(&S->gl, S->eye, S->yaw, S->pitch, 60.0f, (float)w / h, zn, zf, t);
    if (S->have_wx) {
        float f[3], r[3], u[3], vp[16];
        world_gl_camera_basis(S->yaw, S->pitch, f, r, u);
        world_gl_camera(vp, S->eye, S->yaw, S->pitch, 60.0f, (float)w / h, zn, zf);
        g_where = "weather_gl_update";
        weather_gl_update(&S->wx, dt, S->eye, f);
        g_where = "weather_gl_draw";
        weather_gl_draw(&S->wx, vp, S->eye, r, u, 2.0f * tanf(30.0f * 3.14159265f / 180.0f) / (float)h);
        g_where = "weather_gl_draw_lens";
        weather_gl_draw_lens(&S->wx, w, h);
    }
    plat_video_present();
}

static void unload(Scene *S)
{
    g_where = "weather_gl_free";
    if (S->have_wx) weather_gl_free(&S->wx);
    g_where = "props free";
    if (S->have_props) { props_gl_free(&S->pgl); xbprops_free(&S->props); }
    g_where = "world_gl_free";
    if (S->ok) world_gl_free(&S->gl);
    g_where = "xbworld_free";
    xbworld_free(&S->world);
    g_where = "bundle free";
    free(S->buf);
    memset(S, 0, sizeof *S);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: render_cycle <Worlds folder> [frames] [rounds]\n"); return 2; }
    static const char *const L[] = { "00isul1.bfa", "01weat1.bfa", "02gate2.bfa", "04balin1.bfa", "13amon1.bfa",
        "14fang2.bfa", "16rohan1.bfa", "16rohan2.bfa", "16rohan3.bfa", "17top1.bfa", "18hole1.bfa", "20yard1.bfa",
        "21orth1.bfa", "21orth2.bfa" };
    int frames = argc > 2 ? atoi(argv[2]) : 240, rounds = argc > 3 ? atoi(argv[3]) : 1;
    if (plat_video_init("LOTR - level cycle", 960, 544) != 0) return 1;
    /* the Vita test's torch beside the courtyard barrels */
    light_gl_list[0] = (PointLightGL){ { 19.5f, -75.5f, 14.5f }, { 0.12f, 0.06f, 0.015f }, 4.0f };
    light_gl_count = 1;
    static Scene S;
    for (int r = 0; r < rounds; r++)
        for (int i = 0; i < (int)(sizeof L / sizeof L[0]); i++) {
            char path[1024];
            snprintf(path, sizeof path, "%s/%s", argv[1], L[i]);
            if (load(&S, path) != 0) { printf("%s: not loaded\n", L[i]); unload(&S); continue; }
            int w, h;
            plat_video_drawable_size(&w, &h);
            for (int k = 0; k < frames; k++) frame(&S, 1.0f / 60.0f, k / 60.0f, w, h);
            printf("%s: %d frames, %d draws, lens drops %d, GL error 0x%x\n", L[i], frames, S.gl.draws,
                   S.have_wx ? S.wx.drawn_lens : 0, glGetError());
            check_all("after drawing");
            unload(&S);
            check_all("after freeing");
        }
    plat_video_shutdown();
    printf("%ld damaged blocks\n", g_bad);
    return g_bad ? 1 : 0;
}
