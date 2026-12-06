/* Heat haze: see haze_gl.h. */
#include "haze_gl.h"
#include "gl_api.h"
#include "blur_gl.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAXC 24                     /* columns / rows kept (the levels use 5 x 5 .. 5 x 11) */

typedef struct {
    float at[3], right[3];          /* the stand point; the camera-facing sideways axis */
    float base, top, height;
    int cols, rows;
    int box[4];                     /* screen box in pixels: x0 y0 x1 y1 */
} Haze;

static Haze list[HAZE_GL_MAX];
static int count;
static float phase[11], wave[11];
static int phases_set;

static unsigned prog, vbo, copy_tex;
static int copy_w, copy_h;         /* the screen copy's size (COPY, more when a box needs it) */
static int state;
#define COPY 512                    /* the screen copy's side at first */
static float vbuf[MAXC * MAXC * 6 * 6];
static float prev_vp[16];          /* the last frame's view (haze_gl_seen) */
static int have_prev;
static int have_prev;

static const char *VS =
    "attribute vec3 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute float a_a;\n"
    "varying vec2 v_uv;\n"
    "varying float v_a;\n"
    "void main()\n"
    "{\n"
    "  v_uv = a_uv;\n"
    "  v_a = a_a;\n"
    "  gl_Position = vec4(a_pos, 1.0);\n"
    "}\n";
/* The Vita has no quick copy of the picture being drawn (12 ms in 16ROHAN2: it waits for the GPU), so there the picture shown
   last wobbles instead, over the new one and half see-through (solid, nothing new would ever get into it). It is taken from
   where each point was in that picture (the last frame's view): taken where it is now, a turning camera brought in what
   stood there before (a rock's edge in steps). And it fades out to the grid's edge: the last picture holds the haze of the
   one before, and a solid edge showed as a smeared rectangle. */
#ifdef __vita__
#define HAZE_ALPHA "0.6"
#else
#define HAZE_ALPHA "1.0"
#endif
static const char *FS =
    "uniform sampler2D u_tex;\n"
    "varying vec2 v_uv;\n"
    "varying float v_a;\n"
    "void main()\n"
    "{\n"
    "  gl_FragColor = vec4(texture2D(u_tex, v_uv).rgb, v_a * " HAZE_ALPHA ");\n"
    "}\n";

static void project(const float m[16], const float p[3], float o[4])
{
    o[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
    o[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
    o[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
    o[3] = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
}

/* the grid point of row r, column c (row 0 = the top), moved sideways by dx */
static void grid_point(const Haze *H, int r, int c, float dx, float out[3])
{
    float f = (float)r / (float)H->rows;
    float w = H->top + (H->base - H->top) * f;          /* the width at this row */
    float z = H->height * (1.0f - f);
    float x = -0.5f * w + w * (float)c / (float)H->cols + dx;
    for (int k = 0; k < 3; k++) out[k] = H->at[k] + H->right[k] * x;
    out[2] += z;
}

void haze_gl_tick(float dt)
{
    if (!phases_set) {   /* 0x20030: SfRandf x pi - pi / 2 */
        for (int k = 0; k < 11; k++) phase[k] = (float)rand() / (float)RAND_MAX * 3.14159265f - 1.5707963f;
        phases_set = 1;
    }
    float step = 3.0f * 3.14159265f * dt;   /* 0x20790 */
    for (int k = 0; k < 11; k++) {
        phase[k] += phase[k] > 0 ? step : -step;
        wave[k] = sinf(phase[k]);
    }
}

void haze_gl_add(const float at[3], const float v[5], const float eye[3], const float vp[16], int fbw, int fbh)
{
    if (count >= HAZE_GL_MAX) return;
    Haze *H = &list[count];
    memcpy(H->at, at, sizeof H->at);
    H->base = v[0]; H->top = v[1]; H->height = v[2];
    float rows = v[4] < v[2] ? v[2] : v[4];   /* 0x200B0: the rows are at least the height */
    H->cols = (int)v[3]; H->rows = (int)rows;
    if (H->cols < 1 || H->rows < 1) return;
    if (H->cols > MAXC) H->cols = MAXC;
    if (H->rows > MAXC) H->rows = MAXC;
    /* facing the camera: sideways = across the horizontal line of sight */
    float dx = at[0] - eye[0], dy = at[1] - eye[1], l = sqrtf(dx * dx + dy * dy);
    if (l <= 0) return;
    H->right[0] = -dy / l; H->right[1] = dx / l; H->right[2] = 0;
    /* its screen box from the four corners (the Xbox: the four corner points) */
    int x0 = 100000, y0 = 100000, x1 = -100000, y1 = -100000;
    const int cr[4][2] = { { 0, 0 }, { 0, H->cols }, { H->rows, 0 }, { H->rows, H->cols } };
    for (int k = 0; k < 4; k++) {
        float p[3], c[4];
        grid_point(H, cr[k][0], cr[k][1], 0, p);
        project(vp, p, c);
        if (!(c[3] > 0)) return;
        int sx = (int)((c[0] / c[3] * 0.5f + 0.5f) * (float)fbw), sy = (int)((0.5f - c[1] / c[3] * 0.5f) * (float)fbh);
        if (sx < x0) x0 = sx;
        if (sx > x1) x1 = sx;
        if (sy < y0) y0 = sy;
        if (sy > y1) y1 = sy;
    }
    if (x1 < 0 || y1 < 0 || x0 > fbw || y0 > fbh) return;   /* not on the screen */
    H->box[0] = x0; H->box[1] = y0; H->box[2] = x1; H->box[3] = y1;
    count++;
}

int haze_gl_draw(const float vp[16], int fbw, int fbh)
{
    if (!count) return 0;
    if (!state) {
        static const char *const attribs[] = { "a_pos", "a_uv", "a_a", NULL };
        prog = gl_api_program(VS, FS, attribs, "heat haze");
        if (prog) glGenBuffers(1, &vbo);
        state = prog ? 1 : -1;
    }
    if (state < 0) { count = 0; return 0; }
#ifdef __vita__
    unsigned shown = blur_gl_shown(fbw, fbh);
    if (!shown) { count = 0; return 0; }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, shown);
    const float su = 1.0f, sv = -1.0f, ou = 0.0f, ov = -1.0f;       /* (its top row first) */
#else
    /* copy the boxes (2 pixels bigger, inside the screen): here their union in one copy */
    int x0 = fbw, y0 = fbh, x1 = 0, y1 = 0;
    for (int i = 0; i < count; i++) {
        const int *b = list[i].box;
        if (b[0] - 2 < x0) x0 = b[0] - 2;
        if (b[1] - 2 < y0) y0 = b[1] - 2;
        if (b[2] + 2 > x1) x1 = b[2] + 2;
        if (b[3] + 2 > y1) y1 = b[3] + 2;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fbw) x1 = fbw;
    if (y1 > fbh) y1 = fbh;
    /* the screen copy: a 512 x 512 texture for the whole program (vitaGL: freeing targets per
       level crashed Vita3K) holding the union of the effects' boxes (1 MB instead of the 2 MB of a
       screen-size one; Vita3K going down in the level tour with the haze on was not cured by it -
       docs/renderer.md "Heat haze"). It grows (powers of two) when the union is bigger: a 512-pixel
       copy left the rest of a close or big-window haze sampling the copy's empty part, a flat or
       smeared band (2026-11-28). haze_gl_free frees it. */
    int need_w = copy_w > 0 ? copy_w : COPY, need_h = copy_h > 0 ? copy_h : COPY;
    while (need_w < x1 - x0) need_w *= 2;
    while (need_h < y1 - y0) need_h *= 2;
    if (copy_tex && (need_w != copy_w || need_h != copy_h)) { glDeleteTextures(1, &copy_tex); copy_tex = 0; }
    if (!copy_tex) {
        copy_w = need_w; copy_h = need_h;
        glGenTextures(1, &copy_tex);
        glBindTexture(GL_TEXTURE_2D, copy_tex);
        void *zero = calloc((size_t)copy_w * copy_h, 4);   /* real pixels, not NULL */
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, copy_w, copy_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
        free(zero);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, copy_tex);
    if (x1 > x0 && y1 > y0)   /* into the texture's corner (0, 0) */
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x0, fbh - y1, x1 - x0, y1 - y0);
    /* a screen point (pixels from the top left) -> the copy's texture coordinates */
    float su = (float)fbw / copy_w, sv = (float)fbh / copy_h, ou = (float)x0 / copy_w, ov = (float)(fbh - y1) / copy_h;
#endif
    /* the grids: drawn with the copy, depth tested, not written, not blended */
    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "u_tex"), 0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
#ifdef __vita__
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
#else
    glDisable(GL_BLEND);
#endif
    glDisable(GL_CULL_FACE);
    int drawn = 0;
    for (int i = 0; i < count; i++) {
        const Haze *H = &list[i];
        static float P[MAXC + 1][MAXC + 1][6];   /* x y z (clip / w), u v, alpha */
        int ok = 1;
        for (int r = 0; r <= H->rows && ok; r++)
            for (int c = 0; c <= H->cols; c++) {
                float p[3], q[3], a[4], b[4];
                grid_point(H, r, c, 0, p);
                project(vp, p, a);
                float dx = 0;
                if (r > 0 && r < H->rows && c > 0 && c < H->cols) {   /* inner points move */
                    uint32_t h = (uint32_t)(r ^ c) * 0x19FB4787u + 0x37ED14FFu;
                    dx = 0.05f * wave[h % 11];
                }
                grid_point(H, r, c, dx, q);
                project(vp, q, b);
                if (!(a[3] > 0) || !(b[3] > 0)) { ok = 0; break; }
                P[r][c][0] = b[0] / b[3]; P[r][c][1] = b[1] / b[3]; P[r][c][2] = b[2] / b[3];
                int inner = r > 0 && r < H->rows && c > 0 && c < H->cols;
#ifdef __vita__
                if (have_prev) project(prev_vp, p, a);                /* where it was in the picture shown */
                if (!(a[3] > 0)) { ok = 0; break; }
                P[r][c][5] = inner ? 1.0f : 0.0f;
#else
                P[r][c][5] = 1.0f;
                (void)inner;
#endif
                P[r][c][3] = (a[0] / a[3] * 0.5f + 0.5f) * su - ou;   /* where the unmoved point is */
                P[r][c][4] = (a[1] / a[3] * 0.5f + 0.5f) * sv - ov;
            }
        if (!ok) continue;
        int n = 0;
        for (int r = 0; r < H->rows; r++)
            for (int c = 0; c < H->cols; c++) {
                const int q[6][2] = { { r, c }, { r, c + 1 }, { r + 1, c }, { r + 1, c }, { r, c + 1 }, { r + 1, c + 1 } };
                for (int k = 0; k < 6; k++) memcpy(&vbuf[6 * n++], P[q[k][0]][q[k][1]], sizeof(float) * 6);
            }
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(float) * 6 * (size_t)n), vbuf, GL_STREAM_DRAW);
        glEnableVertexAttribArray(0);
        glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, (const void *)0);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 24, (const void *)12);
        glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 24, (const void *)20);
        glDrawArrays(GL_TRIANGLES, 0, n);
        glDisableVertexAttribArray(0);
        glDisableVertexAttribArray(1);
        glDisableVertexAttribArray(2);
        drawn++;
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glUseProgram(0);
    count = 0;
    return drawn;
}

void haze_gl_seen(const float vp[16])
{
    memcpy(prev_vp, vp, sizeof prev_vp);
    have_prev = 1;
}

void haze_gl_free(void)
{
    if (vbo) glDeleteBuffers(1, &vbo);
    if (prog) glDeleteProgram(prog);
    if (copy_tex) glDeleteTextures(1, &copy_tex);
    vbo = prog = copy_tex = 0;
    copy_w = copy_h = 0;
    state = 0;
    count = 0;
    have_prev = 0;
}
