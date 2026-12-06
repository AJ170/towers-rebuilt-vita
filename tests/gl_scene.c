/* The GL test picture drawn by gl_demo (PC) and the Vita test app, through gfx_gl.c:
   clear, a grey 640x480 panel (the Xbox's screen size, letterboxed), a turning textured
   quad in its middle. gl_scene_check reads pixels back to prove each part was drawn. */
#include "gl_scene.h"
#include "gfx_gl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOGICAL_W 640
#define LOGICAL_H 480
static const float CLEAR[3] = { 0.05f, 0.08f, 0.20f };
static const uint8_t PANEL[4] = { 60, 60, 60, 255 };

static unsigned g_tex;

int gl_scene_init(void)
{
    /* 64x64: 8x8 checker of white and a red-to-green gradient over blue */
    static uint8_t px[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            uint8_t *p = px + (y * 64 + x) * 4;
            if (((x >> 3) ^ (y >> 3)) & 1) { p[0] = p[1] = p[2] = 255; }
            else { p[0] = (uint8_t)(255 - x * 4); p[1] = (uint8_t)(y * 4); p[2] = 160; }
            p[3] = 255;
        }
    g_tex = gfx_gl_texture_rgba(64, 64, px);
    return g_tex ? 0 : -1;
}

void gl_scene_free(void)
{
    gfx_gl_texture_free(g_tex);
    g_tex = 0;
}

static void vtx(GfxVertex2D *v, float x, float y, float u, float t, const uint8_t c[4])
{
    v->x = x; v->y = y; v->u = u; v->v = t;
    memcpy(v->rgba, c, 4);
}

void gl_scene_draw(int frame, int fb_w, int fb_h)
{
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    GfxVertex2D q[4];
    gfx_gl_begin_frame(fb_w, fb_h, CLEAR[0], CLEAR[1], CLEAR[2]);
    gfx_gl_set_2d(fb_w, fb_h, LOGICAL_W, LOGICAL_H);

    vtx(&q[0], 0, 0, 0, 0, PANEL);
    vtx(&q[1], LOGICAL_W, 0, 0, 0, PANEL);
    vtx(&q[2], 0, LOGICAL_H, 0, 0, PANEL);
    vtx(&q[3], LOGICAL_W, LOGICAL_H, 0, 0, PANEL);
    gfx_gl_draw_quad(0, q);

    /* 240x240 square turning about the centre, texture repeated twice */
    float a = frame * 0.02f, c = cosf(a) * 120.0f, s = sinf(a) * 120.0f;
    float cx = LOGICAL_W / 2.0f, cy = LOGICAL_H / 2.0f;
    vtx(&q[0], cx + (-c + s), cy + (-s - c), 0, 0, white);
    vtx(&q[1], cx + (c + s), cy + (s - c), 2, 0, white);
    vtx(&q[2], cx + (-c - s), cy + (-s + c), 0, 2, white);
    vtx(&q[3], cx + (c - s), cy + (s + c), 2, 2, white);
    gfx_gl_draw_quad(g_tex, q);
}

/* Back-buffer pixel of logical point (lx, ly), as gfx_gl_set_2d places the picture. */
static void read_logical(int fb_w, int fb_h, float lx, float ly, uint8_t rgba[4])
{
    int vw = fb_w, vh = fb_w * LOGICAL_H / LOGICAL_W;
    if (vh > fb_h) { vh = fb_h; vw = fb_h * LOGICAL_W / LOGICAL_H; }
    int x = (fb_w - vw) / 2 + (int)(lx * vw / LOGICAL_W);
    int y = (fb_h - vh) / 2 + vh - 1 - (int)(ly * vh / LOGICAL_H);   /* GL: origin bottom */
    gfx_gl_read_pixel(x, y, rgba);
}

static int near(const uint8_t *p, int r, int g, int b)
{
    return abs(p[0] - r) <= 3 && abs(p[1] - g) <= 3 && abs(p[2] - b) <= 3;
}

int gl_scene_check(int fb_w, int fb_h, char *msg, int msg_size)
{
    uint8_t bg[4], panel[4], mid[4];
    gfx_gl_read_pixel(1, 1, bg);                            /* letterbox bar or corner */
    read_logical(fb_w, fb_h, 20, 20, panel);
    read_logical(fb_w, fb_h, LOGICAL_W / 2 + 0.5f, LOGICAL_H / 2 + 0.5f, mid);
    int cr = (int)(CLEAR[0] * 255 + 0.5f), cg = (int)(CLEAR[1] * 255 + 0.5f), cb = (int)(CLEAR[2] * 255 + 0.5f);
    /* (1,1) is a letterbox bar when the back buffer is wider or taller than 4:3 */
    int bars = fb_w * LOGICAL_H != fb_h * LOGICAL_W;
    int ok_bg = !bars || near(bg, cr, cg, cb);
    int ok_panel = near(panel, PANEL[0], PANEL[1], PANEL[2]);
    int ok_mid = !near(mid, PANEL[0], PANEL[1], PANEL[2]) && !near(mid, cr, cg, cb) &&
                 !near(mid, 0, 0, 0);   /* the texture has no black */
    if (near(bg, 0, 0, 0) && near(panel, 0, 0, 0) && near(mid, 0, 0, 0)) {
        /* nothing drawn is black: the read-back itself did not work (Vita3K does not copy
           the GPU's picture back to the memory the CPU reads) */
        snprintf(msg, msg_size, "pixels could not be read back (all black); judge the picture by eye");
        return 1;
    }
    snprintf(msg, msg_size, "clear %d,%d,%d %s; panel %d,%d,%d %s; textured quad %d,%d,%d %s",
             bg[0], bg[1], bg[2], ok_bg ? "ok" : "WRONG", panel[0], panel[1], panel[2],
             ok_panel ? "ok" : "WRONG", mid[0], mid[1], mid[2], ok_mid ? "ok" : "WRONG");
    return ok_bg && ok_panel && ok_mid ? 0 : -1;
}
