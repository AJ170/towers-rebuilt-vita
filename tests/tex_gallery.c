/* Xbox texture gallery: see tex_gallery.h. */
#include "tex_gallery.h"
#include "gfx_gl.h"
#include "platform.h"

#include <stdlib.h>
#ifdef __vita__
#include <vitaGL.h>
#else
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <GL/gl.h>
#endif
#include <string.h>

#define THUMB 120
#define COLS 8
#define ROWS 4

typedef struct { TexGallery *g; int cap; } Collect;

static void collect(const XbTexture *t, int asset, uint32_t tag, uint32_t offset, void *ctx)
{
    Collect *c = ctx;
    if (c->g->count == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 64;
        c->g->tex = realloc(c->g->tex, (size_t)c->cap * sizeof *c->g->tex);
    }
    c->g->tex[c->g->count++] = *t;
}

int tex_gallery_load(TexGallery *g, const uint8_t *bundle, size_t size)
{
    memset(g, 0, sizeof *g);
    Collect c = { g, 0 };
    xbtex_list_bundle(bundle, size, collect, &c);
    if (!g->count) return -1;
    g->gl = calloc((size_t)g->count, sizeof *g->gl);
    g->error_tex = -1;
    while (glGetError() != GL_NO_ERROR) {}   /* errors left by earlier work are not ours */
    uint64_t t0 = plat_ticks_us();
    for (int i = 0; i < g->count; i++) {
        int comp = 0;
        g->gl[i] = gfx_gl_texture_xbox(&g->tex[i], &comp);
        g->compressed += comp;
        GLenum e = glGetError();
        if (e != GL_NO_ERROR && g->error_tex < 0) { g->gl_error = e; g->error_tex = i; }
    }
    g->upload_s = (plat_ticks_us() - t0) / 1e6;
    g->pages = (g->count + COLS * ROWS - 1) / (COLS * ROWS);
    return 0;
}

void tex_gallery_draw(const TexGallery *g, int page, int fb_w, int fb_h)
{
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    gfx_gl_begin_frame(fb_w, fb_h, 0.15f, 0.15f, 0.18f);
    gfx_gl_set_2d(fb_w, fb_h, 960, 544);
    for (int k = 0; k < COLS * ROWS; k++) {
        int i = page * COLS * ROWS + k;
        if (i >= g->count) break;
        const XbTexture *t = &g->tex[i];
        float x = 4 + (float)(k % COLS) * THUMB, y = 4 + (float)(k / COLS) * (THUMB + 14);
        float s = (float)THUMB - 6;
        float w = t->w >= t->h ? s : s * t->w / t->h, h = t->h >= t->w ? s : s * t->h / t->w;
        GfxVertex2D q[4] = { { x, y, 0, 0, { 0 } }, { x + w, y, 1, 0, { 0 } },
                             { x, y + h, 0, 1, { 0 } }, { x + w, y + h, 1, 1, { 0 } } };
        for (int v = 0; v < 4; v++) memcpy(q[v].rgba, white, 4);
        gfx_gl_draw_quad(g->gl[i], q);
    }
}

void tex_gallery_free(TexGallery *g)
{
    for (int i = 0; i < g->count; i++) gfx_gl_texture_free(g->gl[i]);
    free(g->gl);
    free(g->tex);
    memset(g, 0, sizeof *g);
}
