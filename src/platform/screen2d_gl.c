/* The 2D layer over the scene: see screen2d_gl.h. */
#include "screen2d_gl.h"
#include "gl_api.h"
#include "gfx_gl.h"

#include <string.h>

static const char *VS =
    "attribute vec2 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_uv;\n"
    "uniform vec2 u_scale;\n"            /* 640 x 480 space -> clip space */
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  v_col = a_col;\n"
    "  v_uv = a_uv;\n"
    "  gl_Position = vec4(a_pos.x * u_scale.x - 1.0, 1.0 - a_pos.y * u_scale.y, 0.0, 1.0);\n"
    "}\n";

static const char *FS =
    "uniform sampler2D u_tex;\n"
    "varying vec4 v_col;\n"
    "varying vec2 v_uv;\n"
    "void main()\n"
    "{\n"
    "  gl_FragColor = v_col * texture2D(u_tex, v_uv);\n"
    "}\n";

static unsigned prog, vbo, white;
static int u_scale, u_tex, state;   /* state: 0 untried, 1 ready, -1 failed */
static float vw = 640.0f, shift;    /* the screen's width in 480-line units; x offset */

/* Everything drawn between screen2d_begin and screen2d_end is collected and sent at the end with
 * one buffer upload (vitaGL: one upload per small box cost about 10 frames per second in part 7
 * of the Vita test); the draws keep their order, a run of the same texture and blending is one
 * draw call. One vertex: x y (game units), r g b a (0..1), u v. */
#define V2D 8
#define MAXV 4096
#define MAXC 256
static float vbuf[MAXV * V2D];
static int nv;
static struct { unsigned tex; int blend, first, count; } cmd[MAXC];
static int nc;

static void put(float *v, float x, float y, const float c[4], float u, float t)
{
    v[0] = x + shift; v[1] = y; v[2] = c[0]; v[3] = c[1]; v[4] = c[2]; v[5] = c[3]; v[6] = u; v[7] = t;
}

static void argb_rgba(uint32_t argb, float c[4])
{
    c[0] = (float)(argb >> 16 & 255) / 255.0f; c[1] = (float)(argb >> 8 & 255) / 255.0f;
    c[2] = (float)(argb & 255) / 255.0f;       c[3] = (float)(argb >> 24) / 255.0f;
}

/* send what was collected */
static void submit(void)
{
    if (state <= 0 || !nc) { nv = nc = 0; return; }
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(float) * V2D * (size_t)nv), vbuf, GL_STREAM_DRAW);
    for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * V2D, (const void *)0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 4 * V2D, (const void *)8);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 4 * V2D, (const void *)24);
    int blend = -1;
    for (int i = 0; i < nc; i++) {
        if (cmd[i].blend != blend) {
            blend = cmd[i].blend;
            if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, blend == 2 ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA); }
            else glDisable(GL_BLEND);
        }
        glBindTexture(GL_TEXTURE_2D, cmd[i].tex);
        glDrawArrays(GL_TRIANGLES, cmd[i].first, cmd[i].count);
    }
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    nv = nc = 0;
}

/* room for n more vertices of texture tex: returns where to write them (NULL: too many) */
static float *reserve(unsigned tex, int blend, int n)
{
    if (state <= 0 || n > MAXV) return NULL;
    if (!tex) tex = white;
    if (nv + n > MAXV || (nc == MAXC && (cmd[nc - 1].tex != tex || cmd[nc - 1].blend != blend))) submit();
    if (nc && cmd[nc - 1].tex == tex && cmd[nc - 1].blend == blend) cmd[nc - 1].count += n;
    else { cmd[nc].tex = tex; cmd[nc].blend = blend; cmd[nc].first = nv; cmd[nc].count = n; nc++; }
    float *v = vbuf + (size_t)nv * V2D;
    nv += n;
    return v;
}

void screen2d_begin(int w, int h)
{
    /* the game's 640 x 480 units kept square: a wider screen is wider than 640 units */
    vw = h > 0 && (float)w * 480.0f / (float)h > 640.0f ? (float)w * 480.0f / (float)h : 640.0f;
    shift = 0;
    nv = nc = 0;
    if (!state) {
        static const char *const attribs[] = { "a_pos", "a_col", "a_uv", NULL };
        prog = gl_api_program(VS, FS, attribs, "2D layer");
        if (prog) {
            static const uint8_t px[4] = { 255, 255, 255, 255 };
            u_scale = glGetUniformLocation(prog, "u_scale");
            u_tex = glGetUniformLocation(prog, "u_tex");
            glGenBuffers(1, &vbo);
            white = gfx_gl_texture_rgba(1, 1, px);
        }
        state = prog ? 1 : -1;
    }
    if (state < 0) return;
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glUseProgram(prog);
    glUniform2f(u_scale, 2.0f / vw, 2.0f / 480.0f);
    glUniform1i(u_tex, 0);
}

void screen2d_rect(float x, float y, float w, float h, int r, int g, int b, int a)
{
    if (state <= 0 || w <= 0 || h <= 0 || a <= 0) return;
    uint32_t argb = (uint32_t)(a & 255) << 24 | (uint32_t)(r & 255) << 16 | (uint32_t)(g & 255) << 8 | (uint32_t)(b & 255);
    /* 0xE11B0: blended unless the colour is opaque */
    screen2d_quad(0, x, y, x + w, y + h, 0, 0, 1, 1, argb, a < 255);
}

static void quad_at(float *v, float x0, float y0, float x1, float y1,
                    float u0, float v0, float u1, float v1, const float c[4])
{
    put(v,           x0, y0, c, u0, v0);
    put(v + V2D,     x1, y0, c, u1, v0);
    put(v + 2 * V2D, x0, y1, c, u0, v1);
    put(v + 3 * V2D, x0, y1, c, u0, v1);
    put(v + 4 * V2D, x1, y0, c, u1, v0);
    put(v + 5 * V2D, x1, y1, c, u1, v1);
}

void screen2d_quad(unsigned tex, float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1, uint32_t argb, int blend)
{
    if (state <= 0 || (argb >> 24) == 0) return;
    float c[4], *v = reserve(tex, blend < 0 ? 0 : blend > 2 ? 1 : blend, 6);
    if (!v) return;
    argb_rgba(argb, c);
    quad_at(v, x0, y0, x1, y1, u0, v0, u1, v1, c);
}

void screen2d_quads(unsigned tex, const float *q, int n, uint32_t argb)
{
    if (state <= 0 || (argb >> 24) == 0) return;
    float c[4];
    argb_rgba(argb, c);
    for (int i = 0; i < n; i++, q += 8) {
        float *v = reserve(tex, 1, 6);
        if (!v) return;
        quad_at(v, q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], c);
    }
}

void screen2d_fan(unsigned tex, const float *xyuv, int n, uint32_t argb)
{
    if (state <= 0 || n < 3 || (argb >> 24) == 0) return;
    float c[4], *v = reserve(tex, 1, 3 * (n - 2));   /* as triangles, to batch with the rest */
    if (!v) return;
    argb_rgba(argb, c);
    for (int i = 1; i + 1 < n; i++, v += 3 * V2D) {
        put(v,           xyuv[0], xyuv[1], c, xyuv[2], xyuv[3]);
        put(v + V2D,     xyuv[4 * i], xyuv[4 * i + 1], c, xyuv[4 * i + 2], xyuv[4 * i + 3]);
        put(v + 2 * V2D, xyuv[4 * i + 4], xyuv[4 * i + 5], c, xyuv[4 * i + 6], xyuv[4 * i + 7]);
    }
}

float screen2d_width(void) { return vw; }
void screen2d_shift(float dx) { shift = dx; }

void screen2d_end(void)
{
    if (state <= 0) return;
    submit();
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(0);
}

void screen2d_free(void)
{
    if (vbo) glDeleteBuffers(1, &vbo);
    if (prog) glDeleteProgram(prog);
    if (white) gfx_gl_texture_free(white);
    vbo = prog = white = 0;
    state = 0;
}

/* ---- ClFader --------------------------------------------------------------------------- */

void fader_fade_in(ScreenFader *f, float speed, int r, int g, int b)
{
    f->state = 1; f->level = 0.0f; f->speed = speed;
    f->rgb[0] = (uint8_t)r; f->rgb[1] = (uint8_t)g; f->rgb[2] = (uint8_t)b;
}

void fader_fade_out(ScreenFader *f, float speed, int r, int g, int b)
{
    f->state = 3; f->level = 1.0f; f->speed = speed;
    f->rgb[0] = (uint8_t)r; f->rgb[1] = (uint8_t)g; f->rgb[2] = (uint8_t)b;
}

void fader_tick(ScreenFader *f, float dt)
{
    switch (f->state) {   /* 0x3EC40 */
    case 1:
        f->level += dt * f->speed;
        if (f->level >= 1.0f) { f->level = 1.0f; f->state = 2; }
        break;
    case 3:
        f->level -= dt * f->speed;
        if (f->level <= 0.0f) { f->level = 0.0f; f->state = 4; }
        break;
    case 4: f->state = 5; break;
    case 5: f->state = 0; break;
    default: break;
    }
}

void fader_draw_state(int state, float level, int r, int g, int b)
{
    if (state == 2) return;   /* 0x3ECD0: fully faded in - nothing over the picture */
    float lv = level < 0 ? 0 : level > 1 ? 1 : level;
    int a = (int)((1.0f - lv) * 255.0f);
    if (a <= 0) return;       /* (the Xbox draws it fully see-through) */
    screen2d_rect(0, 0, screen2d_width(), 480, r, g, b, a);
}

void fader_draw(const ScreenFader *f) { fader_draw_state(f->state, f->level, f->rgb[0], f->rgb[1], f->rgb[2]); }

/* ---- the letterbox --------------------------------------------------------------------- */

void letterbox_on(Letterbox *l, float seconds)
{
    if (!(seconds > 0)) { l->state = 2; l->left = 0; return; }
    l->state = 0; l->left = l->total = seconds;
}

void letterbox_off(Letterbox *l, float seconds)
{
    if (!(seconds > 0)) { l->state = 3; l->left = 0; return; }
    l->state = 1; l->left = l->total = seconds;
}

void letterbox_tick(Letterbox *l, float dt)
{
    l->left -= dt;
    if (l->left <= 0.0f) {
        l->left = 0.0f;
        if (l->state == 0) l->state = 2;
        else if (l->state == 1) l->state = 3;
    }
}

void letterbox_draw(const Letterbox *l)
{
    if (l->state == 3) return;
    int hgt = 51;
    if (l->state == 0) hgt = (int)((1.0f - l->left / l->total) * 51.0f);
    else if (l->state == 1) hgt = (int)(l->left / l->total * 51.0f);
    screen2d_rect(0, 0, screen2d_width(), (float)hgt, 0, 0, 0, 255);
    screen2d_rect(0, (float)(480 - hgt), screen2d_width(), (float)hgt, 0, 0, 0, 255);
}
