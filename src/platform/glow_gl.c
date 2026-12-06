/* Light glows: see glow_gl.h. */
#include "glow_gl.h"
#include "gl_api.h"
#include "screen2d_gl.h"

#include <string.h>

static struct { unsigned tex; float pos[3], size; int persp; } list[GLOW_GL_MAX];
static int count;

/* the visibility tests: 5 per list slot, issued in turn; the frame's issue slot starts 2 ahead
   of the read slot (0x18D284 = 2, 0x1EE304 = 0), so a result is read two frames later */
static unsigned query[GLOW_GL_MAX][5];
static unsigned char issued[GLOW_GL_MAX][5];   /* 0x1EE2CC */
static unsigned char shown[GLOW_GL_MAX];       /* 0x1EE2C0 */
static int issue_at = 2, read_at = 0, cover[GLOW_GL_MAX];
static unsigned prog, vbo;
static int state;

static const char *VS =
    "attribute vec3 a_pos;\n"
    "void main()\n"
    "{\n"
    "  gl_Position = vec4(a_pos, 1.0);\n"
    "}\n";
static const char *FS =
    "void main()\n"
    "{\n"
    "  gl_FragColor = vec4(1.0);\n"
    "}\n";

void glow_gl_add(unsigned tex, const float pos[3], float size, int perspective)
{
    if (count >= GLOW_GL_MAX) return;   /* addGlow: at most 10 */
    list[count].tex = tex;
    memcpy(list[count].pos, pos, sizeof list[count].pos);
    list[count].size = size;
    list[count].persp = perspective;
    count++;
}

int glow_gl_coverage(int i) { return i >= 0 && i < GLOW_GL_MAX ? cover[i] : 0; }

/* 0x23890: the light's square (16 of 480 lines) at its depth, counted by the GPU; the result of
   two frames ago is returned as 0..255 */
static int coverage(int i, float sx, float sy, float ndc_z, int fbw, int fbh)
{
    float half = 8.0f * (float)fbh / 480.0f;
    if (sx - half > (float)fbw || sy - half > (float)fbh || sx + half < 0 || sy + half < 0) return 0;
    int a = i;
    if (!query[a][0]) glGenQueries(5, query[a]);
    float x0 = (sx - half) / fbw * 2 - 1, x1 = (sx + half) / fbw * 2 - 1;
    float y0 = 1 - (sy - half) / fbh * 2, y1 = 1 - (sy + half) / fbh * 2;
    const float v[6][3] = { { x0, y0, ndc_z }, { x1, y0, ndc_z }, { x0, y1, ndc_z },
                            { x0, y1, ndc_z }, { x1, y0, ndc_z }, { x1, y1, ndc_z } };
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, (const void *)0);
    glBeginQuery(GL_SAMPLES_PASSED, query[a][issue_at]);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glEndQuery(GL_SAMPLES_PASSED);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    issued[a][issue_at] = 1;
    unsigned passed = 0;
    if (issued[a][read_at]) glGetQueryObjectuiv(query[a][read_at], GL_QUERY_RESULT, &passed);
    float total = (2 * half) * (2 * half);
    float c = (float)passed * 255.0f / total;
    return c > 255 ? 255 : (int)c;
}

void glow_gl_ready(void)
{
    if (!state) {
        static const char *const attribs[] = { "a_pos", NULL };
        prog = gl_api_program(VS, FS, attribs, "glow test");
        if (prog) glGenBuffers(1, &vbo);
        state = prog ? 1 : -1;
    }
}

void glow_gl_draw(const float m[16], float proj11, int fbw, int fbh)
{
    if (!count) return;
    glow_gl_ready();
    if (state < 0) { count = 0; return; }
    issue_at = (issue_at + 1) % 5;
    read_at = (read_at + 1) % 5;
    struct { float x, y; int a; } at[GLOW_GL_MAX];
    /* the tests: colour off, depth tested against the picture, not written */
    glUseProgram(prog);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    for (int i = 0; i < count; i++) {
        const float *p = list[i].pos;
        float cx = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
        float cy = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
        float cz = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
        float cw = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
        at[i].a = 0;
        if (!(cw > 0)) continue;   /* behind the camera */
        float sx = (cx / cw * 0.5f + 0.5f) * (float)fbw, sy = (0.5f - cy / cw * 0.5f) * (float)fbh;
        int a = coverage(i, sx, sy, cz / cw, fbw, fbh);
        if (a == 0) {
            if (shown[i]) memset(issued[i], 0, sizeof issued[i]);   /* went out of sight: start again */
            shown[i] = 0;
            continue;
        }
        /* the glow's square in the 2D layer's units (480 from top to bottom): half-side viewport x
           proj[0] x size x 0.5 of the Xbox's 640 x 480 = 120 x proj[1][1] x size (/ w) */
        float half = 120.0f * proj11 * list[i].size;
        if (list[i].persp) half /= cw;
        at[i].x = sx * 480.0f / (float)fbh;
        at[i].y = sy * 480.0f / (float)fbh;
        at[i].a = a;
        list[i].size = half;
        shown[i] = 1;
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
    /* the glows: white with the coverage as alpha, added, no depth test */
    screen2d_begin(fbw, fbh);
    for (int i = 0; i < count; i++) {
        cover[i] = at[i].a;
        if (!at[i].a) continue;
        float h = list[i].size;
        screen2d_quad(list[i].tex, at[i].x - h, at[i].y - h, at[i].x + h, at[i].y + h, 0, 0, 1, 1,
                      (uint32_t)at[i].a << 24 | 0xffffffu, 2);
    }
    screen2d_end();
    for (int i = count; i < GLOW_GL_MAX; i++) cover[i] = 0;
    count = 0;
}

void glow_gl_free(void)
{
    for (int i = 0; i < GLOW_GL_MAX; i++)
        if (query[i][0]) { glDeleteQueries(5, query[i]); memset(query[i], 0, sizeof query[i]); }
    memset(issued, 0, sizeof issued);
    memset(shown, 0, sizeof shown);
    if (vbo) glDeleteBuffers(1, &vbo);
    if (prog) glDeleteProgram(prog);
    vbo = prog = 0;
    state = 0;
    count = 0;
}
