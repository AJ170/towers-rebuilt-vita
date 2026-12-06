/* Rain and snow drawing (see weather_gl.h). */
#include "weather_gl.h"
#include "gfx_gl.h"
#include "gl_api.h"
#include "blur_gl.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
static unsigned vbo_all, lens_vbo_all;   /* the drops' and lens drops' vertex buffers, kept for the whole program */

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

static const char *VS =
    "uniform mat4 u_mvp;\n"
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "  v_col = a_col;\n"
    "  v_uv = a_uv;\n"
    "}\n";

static const char *FS =
    "uniform sampler2D u_tex;\n"
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_FragColor = texture2D(u_tex, v_uv) * v_col;\n"
    "}\n";

typedef struct { float x, y, z; uint8_t r, g, b, a; float u, v; } WV;   /* 24 bytes */

static const char *LENS_VS =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec4 a_scr;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_scr;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "  v_uv = a_uv;\n"
    "  v_scr = a_scr;\n"
    "}\n";

static const char *LENS_FS =
    "uniform sampler2D u_tex;\n"
    "uniform vec2 u_px;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_scr;\n"
    "void main()\n"
    "{\n"
    "  vec2 q = v_uv * 2.0 - 1.0;\n"
    "  if (dot(q, q) > 1.0)\n"
    "    discard;\n"
    "  vec2 s = v_scr.xy;\n"
    "  vec4 c = texture2D(u_tex, s);\n"
    "  c = c + texture2D(u_tex, s + vec2(u_px.x, 0.0));\n"
    "  c = c + texture2D(u_tex, s - vec2(u_px.x, 0.0));\n"
    "  c = c + texture2D(u_tex, s + vec2(0.0, u_px.y));\n"
    "  c = c + texture2D(u_tex, s - vec2(0.0, u_px.y));\n"
    "  c = c + texture2D(u_tex, s + u_px);\n"
    "  c = c + texture2D(u_tex, s - u_px);\n"
    "  c = c + texture2D(u_tex, s + vec2(u_px.x, -u_px.y));\n"
    "  c = c + texture2D(u_tex, s + vec2(-u_px.x, u_px.y));\n"
    "  gl_FragColor = vec4(c.rgb / 9.0, v_scr.w);\n"
    "}\n";

typedef struct { float x, y, u, v, su, sv, z, a; } LV;   /* clip xy, circle uv, screen uv, -, alpha */

#define RAIN_GREY 204               /* 0.8 */
#define STREAK 0.5f                 /* estimate: one 60 Hz frame of a drop's fall */

int weather_gl_init(WeatherGL *g, const XbWorld *w, float fov_deg)
{
    static const char *const attribs[] = { "a_pos", "a_col", "a_uv", NULL };
    memset(g, 0, sizeof *g);
    double axis[3] = { 1, 0, 0 };
    if (weather_init(&g->sim, &w->rain, tan(fov_deg * 3.14159265358979 / 360.0), axis) != 0) return -1;
    g->program = gl_api_program_shared(VS, FS, attribs, "weather");
    if (!g->program) return -1;
    g->u_mvp = glGetUniformLocation(g->program, "u_mvp");
    g->u_tex = glGetUniformLocation(g->program, "u_tex");
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    g->white = gfx_gl_texture_rgba(1, 1, white);
    XbTexture t;
    if (g->sim.snow && (int)w->rain.snow_texture < w->textures && xbworld_texture(w, (int)w->rain.snow_texture, &t) == 0)
        g->snow_tex = gfx_gl_texture_xbox(&t, NULL);
    wind_init(&g->wind);
    g->wind_on = 1;
    g->alpha_k[0] = g->alpha_k[1] = 1.0f;
    g->grey[0] = g->grey[1] = g->grey[2] = RAIN_GREY;
    lens_init(&g->lens, 0.0, 0.0);
    if (!g->sim.snow) {
        static const char *const lattr[] = { "a_pos", "a_uv", "a_scr", NULL };
        g->lens_prog = gl_api_program_shared(LENS_VS, LENS_FS, lattr, "lens drops");
        if (g->lens_prog) {
            g->lu_tex = glGetUniformLocation(g->lens_prog, "u_tex");
            g->lu_px = glGetUniformLocation(g->lens_prog, "u_px");
            if (!lens_vbo_all) glGenBuffers(1, &lens_vbo_all);
            g->lens_vbo = lens_vbo_all;
        }
    }
    g->cap = WEATHER_MAX_DROPS * 6 + WEATHER_MAX_SPLASHES * 8 * 6;
    g->verts = malloc((size_t)g->cap * sizeof(WV));
    /* the vertex buffers are rewritten every frame: one for the whole program (deleted with each
       level, Vita3K went down at times at the next level change - see world_gl.c's water) */
    if (!vbo_all) glGenBuffers(1, &vbo_all);
    g->vbo = vbo_all;
    return g->verts ? 0 : -1;
}

void weather_gl_update(WeatherGL *g, float dt, const float eye[3], const float fwd[3])
{
    double P[3] = { eye[0], eye[1], eye[2] }, d[3] = { 0, 0, 0 };
    if (g->have_last)
        for (int k = 0; k < 3; k++) d[k] = P[k] - g->last_eye[k];
    memcpy(g->last_eye, P, sizeof P);
    g->have_last = 1;
    /* snow sway: side = (0, 0, 1) x (3 x the viewing direction) */
    g->sim.side[0] = -3.0 * fwd[1];
    g->sim.side[1] = 3.0 * fwd[0];
    g->sim.side[2] = 0.0;
    /* wind: base direction = minus the viewing direction (CYoGameData::Update 0x11a0f0) */
    double wdt = dt > 0.1f ? 0.1 : dt;
    for (int k = 0; k < 3; k++) g->wind.base[k] = -fwd[k];
    wind_tick(&g->wind, wdt);
    for (int k = 0; k < 3; k++) g->sim.wind[k] = g->wind.vec[k];
    g->sim.wind_strength = g->wind_on ? 1.0 : 0.0;
    weather_tick(&g->sim, dt, P, d);
    /* lens drops in rain levels: rate m x 60 during strong gusts, falling by 20 a second after */
    if (!g->sim.snow && g->lens_prog) {
        double rate = g->lens.rate;
        if (g->wind.m > 0.6) rate = g->wind.m * 60.0;
        else rate = rate - 20.0 * wdt > 0 ? rate - 20.0 * wdt : 0.0;
        if (rate > 0 && g->lens.rate <= 0) g->lens.last = g->lens.t;   /* no burst for the quiet time */
        g->lens.rate = rate;
        g->lens.fz = fwd[2] > 0 ? fwd[2] : 0.0;
        lens_tick(&g->lens, wdt);
    }
}

typedef struct { LV *v; int n; float sx, sy; } LensCtx;

static void lens_quad(void *ctx, int x, int y, int w, int h, double a)
{
    LensCtx *c = ctx;
    if (c->n + 6 > LENS_MAX * 6 || w <= 0 || h <= 0) return;
    /* picture pixels (128 x 128, y down) -> screen uv (y up) and clip coordinates */
    float x0 = x / 128.0f, x1 = (x + w) / 128.0f, y0 = 1.0f - y / 128.0f, y1 = 1.0f - (y + h) / 128.0f;
    static const int CX[6] = { 0, 1, 0, 0, 1, 1 }, CY[6] = { 0, 0, 1, 1, 0, 1 };
    for (int i = 0; i < 6; i++) {
        LV *o = &c->v[c->n++];
        o->su = CX[i] ? x1 : x0;
        o->sv = CY[i] ? y1 : y0;
        o->x = o->su * 2 - 1;
        o->y = o->sv * 2 - 1;
        o->u = (float)CX[i];
        o->v = (float)CY[i];
        o->z = 0;
        o->a = (float)a;
    }
}

/* The lens picture and its off-screen target: one for the whole program, kept between levels
   (remade only when the screen size changes, never freed: in Vita3K, freeing an off-screen target
   with a level and loading the next one crashed the emulator once a second target - the water
   reflections, world_gl.c - was in use too) */
static unsigned lens_tex_all, lens_fbo_all, lens_depth_all;
static int lens_w_all, lens_h_all, lens_state_all;

static void lens_target(WeatherGL *g, int width, int height)
{
    if (!(lens_tex_all && lens_w_all == width && lens_h_all == height)) {
        if (!lens_tex_all) glGenTextures(1, &lens_tex_all);
        glBindTexture(GL_TEXTURE_2D, lens_tex_all);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        lens_w_all = width; lens_h_all = height;
        if (lens_state_all >= 0) {
            /* an off-screen target with this texture as its colour: the scene is drawn into it
               while lens drops are possible, so the drops can read the frame without a copy back */
            if (!lens_fbo_all) { glGenFramebuffers(1, &lens_fbo_all); glGenRenderbuffers(1, &lens_depth_all); }
            glBindRenderbuffer(GL_RENDERBUFFER, lens_depth_all);
            /* depth and stencil: the character shadows need the stencil in this target too */
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
            glBindFramebuffer(GL_FRAMEBUFFER, lens_fbo_all);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, lens_tex_all, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, lens_depth_all);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, lens_depth_all);
            lens_state_all = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE ? 1 : -1;
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
        }
    }
    g->lens_tex = lens_tex_all;
    g->fbo = lens_fbo_all;
    g->fbo_depth = lens_depth_all;
    g->fbo_state = lens_state_all;
    g->lens_tw = lens_w_all; g->lens_th = lens_h_all;
}

void weather_gl_begin(WeatherGL *g, int width, int height)
{
    g->in_fbo = 0;
#ifdef __vita__
    return;                         /* (weather_gl_draw_lens: the drops show the picture before) */
#endif
    if (!g->lens_prog || width <= 0 || height <= 0 || (g->lens.rate <= 0 && g->lens.n == 0)) return;
    lens_target(g, width, height);
    if (g->fbo_state <= 0) return;
    glBindFramebuffer(GL_FRAMEBUFFER, g->fbo);
    g->in_fbo = 1;
}

static void lens_pass(WeatherGL *g, const LV *v, int n, float blur)
{
    glUseProgram(g->lens_prog);
    glUniform1i(g->lu_tex, 0);
    glUniform2f(g->lu_px, blur, blur);
    glBindBuffer(GL_ARRAY_BUFFER, g->lens_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)n * sizeof(LV)), v, GL_STREAM_DRAW);
    for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(LV), (const void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(LV), (const void *)8);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(LV), (const void *)16);
    glDrawArrays(GL_TRIANGLES, 0, n);
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

void weather_gl_draw_lens(WeatherGL *g, int width, int height)
{
    g->drawn_lens = 0;
    static LV v[LENS_MAX * 6];
    LensCtx c = { v, 0, 0, 0 };
    if (g->lens_prog && g->lens.n && width > 0 && height > 0) lens_quads(&g->lens, lens_quad, &c);
    g->drawn_lens = c.n / 6;
    if (!g->in_fbo && !c.n) return;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
#ifdef __vita__
    /* what the drops show, blurred, is the picture shown last (blur_gl.h): drawing every picture aside and copying it to the screen
       took the graphics chip some ms in all the rain levels. Its top row is first */
    unsigned shown = blur_gl_shown(width, height);
    if (shown) {
        for (int i = 0; i < c.n; i++) v[i].sv = 1.0f - v[i].sv;
        glBindTexture(GL_TEXTURE_2D, shown);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        lens_pass(g, v, c.n, 1.0f / 128.0f);
        glDisable(GL_BLEND);
    }
    glEnable(GL_DEPTH_TEST);
    return;
#endif
    if (g->in_fbo) {
        /* the frame was drawn off-screen: put it on the screen unchanged (a full-screen quad,
           circle uv at its centre, no blur, opaque), then the drops read the same texture */
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, width, height);
        static const float Q[6][2] = { {0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1} };
        LV full[6];
        for (int i = 0; i < 6; i++) {
            full[i].x = Q[i][0] * 2 - 1; full[i].y = Q[i][1] * 2 - 1;
            full[i].u = full[i].v = 0.5f;
            full[i].su = Q[i][0]; full[i].sv = Q[i][1];
            full[i].z = 0; full[i].a = 1;
        }
        glBindTexture(GL_TEXTURE_2D, g->lens_tex);
        glDisable(GL_BLEND);
        lens_pass(g, full, 6, 0.0f);
        g->in_fbo = 0;
    } else {
        /* no off-screen target (or none this frame): copy the finished screen */
        lens_target(g, width, height);
        glBindTexture(GL_TEXTURE_2D, g->lens_tex);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
    }
    if (c.n) {
        glBindTexture(GL_TEXTURE_2D, g->lens_tex);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        lens_pass(g, v, c.n, 1.0f / 128.0f);   /* taps one texel of the game's 128 x 128 copy apart */
        glDisable(GL_BLEND);
    }
    glEnable(GL_DEPTH_TEST);
}

typedef struct { WeatherGL *g; WV *v; int n; const float *eye, *right, *up; float px; } DropCtx;

static void quad(WV *v, const float c[3], const float right[3], const float up[3], float half,
                 const uint8_t rgb[3], uint8_t alpha)
{
    static const float CU[6] = { -1, 1, -1, -1, 1, 1 }, CV[6] = { -1, -1, 1, 1, -1, 1 };
    for (int i = 0; i < 6; i++) {
        v[i].x = c[0] + (right[0] * CU[i] + up[0] * CV[i]) * half;
        v[i].y = c[1] + (right[1] * CU[i] + up[1] * CV[i]) * half;
        v[i].z = c[2] + (right[2] * CU[i] + up[2] * CV[i]) * half;
        v[i].r = rgb[0]; v[i].g = rgb[1]; v[i].b = rgb[2];
        v[i].a = alpha;
        v[i].u = (CU[i] + 1) * 0.5f;
        v[i].v = 1.0f - (CV[i] + 1) * 0.5f;
    }
}

static void add_droplet(void *ctx, double x, double y, double z, double a)
{
    DropCtx *c = ctx;
    if (c->n + 6 > c->g->cap || a <= 0) return;
    float p[3] = { (float)x, (float)y, (float)z };
    float dx = p[0] - c->eye[0], dy = p[1] - c->eye[1], dz = p[2] - c->eye[2];
    float dist = sqrtf(dx * dx + dy * dy + dz * dz);
    quad(c->v + c->n, p, c->right, c->up, c->px * dist, c->g->grey, (uint8_t)(a * 255.0 + 0.5));
    c->n += 6;
}

static uint8_t streak_alpha(float a) { return (uint8_t)((a > 1.0f ? 1.0f : a) * 255); }

void weather_gl_draw(WeatherGL *g, const float vp[16], const float eye[3], const float right[3],
                     const float up[3], float pixel_at_1)
{
    weather_gl_build(g, eye, right, up, pixel_at_1);
    weather_gl_submit(g, vp);
}

void weather_gl_build(WeatherGL *g, const float eye[3], const float right[3], const float up[3], float pixel_at_1)
{
    const Weather *w = &g->sim;
    WV *v = (WV *)g->verts;
    int n = 0;
    /* rain streaks (lines) first, then triangles (droplets or snow) */
    if (!w->snow) {
        uint8_t bottom = streak_alpha(0.275f * g->alpha_k[1]), top = streak_alpha(0.15f * g->alpha_k[0]);
        for (int i = 0; i < w->drop_count && n + 2 <= g->cap; i++) {
            double p[3];
            weather_drop_pos(w, i, p);
            const double *d = w->drop[i].dir;
            WV *a = &v[n], *b = &v[n + 1];
            a->x = (float)p[0]; a->y = (float)p[1]; a->z = (float)p[2];
            b->x = (float)(p[0] - d[0] * STREAK); b->y = (float)(p[1] - d[1] * STREAK); b->z = (float)(p[2] - d[2] * STREAK);
            a->r = b->r = g->grey[0]; a->g = b->g = g->grey[1]; a->b = b->b = g->grey[2];
            a->a = bottom;
            b->a = top;
            a->u = a->v = b->u = b->v = 0.5f;
            n += 2;
        }
    }
    g->n_lines = n;
    g->drawn_drops = w->drop_count;
    if (w->snow) {
        for (int i = 0; i < w->drop_count && n + 6 <= g->cap; i++) {
            double p[3];
            weather_drop_pos(w, i, p);
            float c[3] = { (float)p[0], (float)p[1], (float)p[2] };
            static const uint8_t white3[3] = { 255, 255, 255 };
            quad(v + n, c, right, up, 0.15f, white3, 255);
            n += 6;
        }
        g->drawn_droplets = 0;
    } else {
        DropCtx c = { g, v, n, eye, right, up, pixel_at_1 };   /* 2 x 2 pixels: half = 1 pixel */
        weather_droplets(w, add_droplet, &c);
        g->drawn_droplets = (c.n - n) / 6;
        n = c.n;
    }
    g->n_tris = n - g->n_lines;
}

void weather_gl_submit(WeatherGL *g, const float vp[16])
{
    const Weather *w = &g->sim;
    const WV *v = (const WV *)g->verts;
    int n = g->n_lines + g->n_tris;
    if (!n) return;
    glUseProgram(g->program);
    glUniformMatrix4fv(g->u_mvp, 1, GL_FALSE, vp);
    glUniform1i(g->u_tex, 0);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)n * sizeof(WV)), v, GL_STREAM_DRAW);
    for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(WV), (const void *)0);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(WV), (const void *)12);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(WV), (const void *)16);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g->white);
    if (g->n_lines) glDrawArrays(GL_LINES, 0, g->n_lines);
    if (g->n_tris) {
        glBindTexture(GL_TEXTURE_2D, w->snow && g->snow_tex ? g->snow_tex : g->white);
        glDrawArrays(GL_TRIANGLES, g->n_lines, g->n_tris);
    }
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(0);
}

void weather_gl_free(WeatherGL *g)
{
    /* g->vbo / g->lens_vbo: vbo_all / lens_vbo_all, kept (weather_gl_free_shared) */
    if (g->white) gfx_gl_texture_free(g->white);
    if (g->snow_tex) gfx_gl_texture_free(g->snow_tex);
    /* g->program / g->lens_prog: shared, kept for the whole run */
    /* the lens picture and target are kept for the next level (lens_target) */
    free(g->verts);
    memset(g, 0, sizeof *g);
}

void weather_gl_free_shared(void)
{
    if (vbo_all) glDeleteBuffers(1, &vbo_all);
    if (lens_vbo_all) glDeleteBuffers(1, &lens_vbo_all);
    vbo_all = lens_vbo_all = 0;
}
