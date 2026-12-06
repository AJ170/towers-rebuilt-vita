/* A one-line text label: see label_gl.h. */
#include "label_gl.h"
#include "gl_api.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* 5 x 7 font: 7 rows per character, bit 4 = left column */
static const struct { char c; unsigned char row[7]; } FONT[] = {
    { '0', { 14, 17, 19, 21, 25, 17, 14 } }, { '1', { 4, 12, 4, 4, 4, 4, 14 } },
    { '2', { 14, 17, 1, 2, 4, 8, 31 } },     { '3', { 31, 2, 4, 2, 1, 17, 14 } },
    { '4', { 2, 6, 10, 18, 31, 2, 2 } },     { '5', { 31, 16, 30, 1, 1, 17, 14 } },
    { '6', { 6, 8, 16, 30, 17, 17, 14 } },   { '7', { 31, 1, 2, 4, 8, 8, 8 } },
    { '8', { 14, 17, 17, 14, 17, 17, 14 } }, { '9', { 14, 17, 17, 15, 1, 2, 12 } },
    { 'A', { 14, 17, 17, 31, 17, 17, 17 } }, { 'B', { 30, 17, 17, 30, 17, 17, 30 } },
    { 'C', { 14, 17, 16, 16, 16, 17, 14 } }, { 'D', { 28, 18, 17, 17, 17, 18, 28 } },
    { 'E', { 31, 16, 16, 30, 16, 16, 31 } }, { 'F', { 31, 16, 16, 30, 16, 16, 16 } },
    { 'G', { 14, 17, 16, 23, 17, 17, 15 } }, { 'H', { 17, 17, 17, 31, 17, 17, 17 } },
    { 'I', { 14, 4, 4, 4, 4, 4, 14 } },      { 'J', { 7, 2, 2, 2, 2, 18, 12 } },
    { 'K', { 17, 18, 20, 24, 20, 18, 17 } }, { 'L', { 16, 16, 16, 16, 16, 16, 31 } },
    { 'M', { 17, 27, 21, 21, 17, 17, 17 } }, { 'N', { 17, 17, 25, 21, 19, 17, 17 } },
    { 'O', { 14, 17, 17, 17, 17, 17, 14 } }, { 'P', { 30, 17, 17, 30, 16, 16, 16 } },
    { 'Q', { 14, 17, 17, 17, 21, 18, 13 } }, { 'R', { 30, 17, 17, 30, 20, 18, 17 } },
    { 'S', { 15, 16, 16, 14, 1, 1, 30 } },   { 'T', { 31, 4, 4, 4, 4, 4, 4 } },
    { 'U', { 17, 17, 17, 17, 17, 17, 14 } }, { 'V', { 17, 17, 17, 17, 17, 10, 4 } },
    { 'W', { 17, 17, 17, 21, 21, 21, 10 } }, { 'X', { 17, 17, 10, 4, 10, 17, 17 } },
    { 'Y', { 17, 17, 10, 4, 4, 4, 4 } },     { 'Z', { 31, 1, 2, 4, 8, 16, 31 } },
    { '.', { 0, 0, 0, 0, 0, 12, 12 } },      { '/', { 1, 1, 2, 4, 8, 16, 16 } },
    { '-', { 0, 0, 0, 31, 0, 0, 0 } },       { ':', { 0, 12, 12, 0, 12, 12, 0 } },
    { '(', { 2, 4, 8, 8, 8, 4, 2 } },        { ')', { 8, 4, 2, 2, 2, 4, 8 } },
};

static const char *VS =
    "attribute vec2 a_pos;\n"
    "attribute vec3 a_col;\n"
    "varying vec3 v_col;\n"
    "void main()\n"
    "{\n"
    "  v_col = a_col;\n"
    "  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "}\n";

static const char *FS =
    "varying vec3 v_col;\n"
    "void main()\n"
    "{\n"
    "  gl_FragColor = vec4(v_col, 1.0);\n"
    "}\n";

static unsigned prog, vbo;
static int state;   /* 0 untried, 1 ready, -1 failed */

static const unsigned char *glyph(char c)
{
    c = (char)toupper((unsigned char)c);
    for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++)
        if (FONT[i].c == c) return FONT[i].row;
    return NULL;
}

typedef struct { float x, y, r, g, b; } LV;

static int add_box(LV *v, int n, float x0, float y0, float x1, float y1, const float c[3], int w, int h)
{
    float X0 = x0 / w * 2 - 1, X1 = x1 / w * 2 - 1, Y0 = 1 - y0 / h * 2, Y1 = 1 - y1 / h * 2;
    const float P[6][2] = { {X0, Y0}, {X1, Y0}, {X0, Y1}, {X0, Y1}, {X1, Y0}, {X1, Y1} };
    for (int k = 0; k < 6; k++) { v[n].x = P[k][0]; v[n].y = P[k][1]; v[n].r = c[0]; v[n].g = c[1]; v[n].b = c[2]; n++; }
    return n;
}

void label_gl_draw(const char *text, int x, int y, int px, int w, int h)
{
    if (!text || !*text || w <= 0 || h <= 0) return;
    if (!state) {
        static const char *const attribs[] = { "a_pos", "a_col", NULL };
        prog = gl_api_program(VS, FS, attribs, "label");
        if (prog) glGenBuffers(1, &vbo);
        state = prog ? 1 : -1;
    }
    if (state < 0) return;
    size_t len = strlen(text);
    if (len > 64) len = 64;
    int lit = 0;
    for (size_t i = 0; i < len; i++) {
        const unsigned char *g = glyph(text[i]);
        for (int r = 0; g && r < 7; r++)
            for (int b = 0; b < 5; b++) lit += (g[r] >> (4 - b)) & 1;
    }
    LV *v = malloc(sizeof *v * (size_t)(6 * (lit + 1)));
    if (!v) return;
    static const float dark[3] = { 0.0f, 0.0f, 0.0f }, white[3] = { 1.0f, 1.0f, 0.6f };
    int n = add_box(v, 0, (float)(x - px), (float)(y - px), (float)(x + (int)len * 6 * px), (float)(y + 8 * px), dark, w, h);
    for (size_t i = 0; i < len; i++) {
        const unsigned char *g = glyph(text[i]);
        for (int r = 0; g && r < 7; r++)
            for (int b = 0; b < 5; b++)
                if ((g[r] >> (4 - b)) & 1) {
                    float x0 = (float)(x + ((int)i * 6 + b) * px), y0 = (float)(y + r * px);
                    n = add_box(v, n, x0, y0, x0 + px, y0 + px, white, w, h);
                }
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glUseProgram(prog);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof *v * (size_t)n), v, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof *v, (const void *)0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof *v, (const void *)8);
    glDrawArrays(GL_TRIANGLES, 0, n);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(0);
    free(v);
}

void label_gl_free(void)
{
    if (vbo) glDeleteBuffers(1, &vbo);
    if (prog) glDeleteProgram(prog);
    vbo = prog = 0;
    state = 0;
}
