/* Check the translated Xbox pixel shaders (made by the build into <build>/shaders/xbox: tools/xbox/pixel_shaders.py)
 * on the PC's OpenGL:
 *   1. every xbox_ps_NN.frag compiles and links (as GLSL ES 1.00, the language vitaGL takes);
 *   2. drawn with fixed inputs (vertex colours, 1x1 textures, fog, constants), each shader's
 *      pixel equals what the independent evaluator in pixel_shaders.py computed
 *      (<build>/shaders/xbox/xbox_ps_expect.txt), within 8-bit rounding.
 *
 *   ps_check <shader dir> <expect file>
 */
#include "platform.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_opengl.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef APIENTRY
#define APIENTRY
#endif
typedef char GLch;
#define FN(ret, name, args) static ret (APIENTRY *name) args
FN(GLuint, pCreateShader, (GLenum));
FN(void, pShaderSource, (GLuint, GLsizei, const GLch *const *, const GLint *));
FN(void, pCompileShader, (GLuint));
FN(void, pGetShaderiv, (GLuint, GLenum, GLint *));
FN(void, pGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLch *));
FN(GLuint, pCreateProgram, (void));
FN(void, pAttachShader, (GLuint, GLuint));
FN(void, pLinkProgram, (GLuint));
FN(void, pGetProgramiv, (GLuint, GLenum, GLint *));
FN(void, pGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLch *));
FN(void, pUseProgram, (GLuint));
FN(GLint, pGetUniformLocation, (GLuint, const GLch *));
FN(void, pUniform1i, (GLint, GLint));
FN(void, pUniform1f, (GLint, GLfloat));
FN(void, pUniform3f, (GLint, GLfloat, GLfloat, GLfloat));
FN(void, pUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat));
FN(void, pBindAttribLocation, (GLuint, GLuint, const GLch *));
FN(void, pVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *));
FN(void, pEnableVertexAttribArray, (GLuint));
FN(void, pActiveTexture, (GLenum));
FN(void, pDeleteShader, (GLuint));
FN(void, pDeleteProgram, (GLuint));

static int load_gl(void)
{
#define L(v, n) if (!(*(void **)&v = SDL_GL_GetProcAddress(n))) { fprintf(stderr, "no %s\n", n); return -1; }
    L(pCreateShader, "glCreateShader") L(pShaderSource, "glShaderSource") L(pCompileShader, "glCompileShader")
    L(pGetShaderiv, "glGetShaderiv") L(pGetShaderInfoLog, "glGetShaderInfoLog") L(pCreateProgram, "glCreateProgram")
    L(pAttachShader, "glAttachShader") L(pLinkProgram, "glLinkProgram") L(pGetProgramiv, "glGetProgramiv")
    L(pGetProgramInfoLog, "glGetProgramInfoLog") L(pUseProgram, "glUseProgram")
    L(pGetUniformLocation, "glGetUniformLocation") L(pUniform1i, "glUniform1i") L(pUniform1f, "glUniform1f")
    L(pUniform3f, "glUniform3f") L(pUniform4f, "glUniform4f") L(pBindAttribLocation, "glBindAttribLocation")
    L(pVertexAttribPointer, "glVertexAttribPointer") L(pEnableVertexAttribArray, "glEnableVertexAttribArray")
    L(pActiveTexture, "glActiveTexture") L(pDeleteShader, "glDeleteShader") L(pDeleteProgram, "glDeleteProgram")
#undef L
    return 0;
}

/* Vertex shader for the test: a full-screen quad; every varying a constant from a uniform. */
static const char *VS =
    "attribute vec2 a_pos;\n"
    "uniform vec4 u_in[7];\n"
    "varying vec4 v_col0, v_col1, v_tex0, v_tex1, v_tex2, v_tex3;\n"
    "varying float v_fog;\n"
    "void main() {\n"
    "  gl_Position = vec4(a_pos, 0.0, 1.0);\n"
    "  v_col0 = u_in[0]; v_col1 = u_in[1];\n"
    "  v_tex0 = vec4(0.5, 0.5, 0.0, 1.0); v_tex1 = v_tex0; v_tex2 = v_tex0; v_tex3 = v_tex0;\n"
    "  v_fog = u_in[6].a;\n"
    "}\n";

static GLuint compile(GLenum type, const char *src, const char *what, int *ok)
{
    /* the files are GLSL ES 1.00 without a #version line (vitaGL); desktop GL needs it */
    const char *parts[3] = { "#version 100\n",
                             type == GL_FRAGMENT_SHADER ? "precision mediump float;\n" : "", src };
    GLuint s = pCreateShader(type);
    pShaderSource(s, 3, parts, NULL);
    pCompileShader(s);
    GLint st = 0;
    pGetShaderiv(s, GL_COMPILE_STATUS, &st);
    if (!st) {
        char log[2048];
        pGetShaderInfoLog(s, sizeof log, NULL, log);
        printf("%s: does not compile:\n%s\n", what, log);
        *ok = 0;
    }
    return s;
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    b[n] = 0;
    fclose(f);
    return b;
}

static void argb(uint32_t c, float o[4])
{
    o[0] = ((c >> 16) & 255) / 255.0f; o[1] = ((c >> 8) & 255) / 255.0f;
    o[2] = (c & 255) / 255.0f; o[3] = (c >> 24) / 255.0f;
}

static float q8(float x) { return floorf(x * 255.0f + 0.5f) / 255.0f; }

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: ps_check <shader dir> <expect file>\n"); return 2; }
    if (plat_video_init("ps_check", 64, 64) != 0 || load_gl() != 0) return 1;

    /* expectations */
    FILE *ef = fopen(argv[2], "r");
    if (!ef) { fprintf(stderr, "no %s\n", argv[2]); return 1; }
    uint32_t c0[8], c1[8], fc0, fc1;
    char line[2048];
    if (!fgets(line, sizeof line, ef) || strncmp(line, "const ", 6)) { fprintf(stderr, "bad expect file\n"); return 1; }
    {
        char *p = line + 6;
        for (int k = 0; k < 8; k++) c0[k] = (uint32_t)strtoul(p, &p, 16);
        for (int k = 0; k < 8; k++) c1[k] = (uint32_t)strtoul(p, &p, 16);
        fc0 = (uint32_t)strtoul(p, &p, 16);
        fc1 = (uint32_t)strtoul(p, &p, 16);
    }

    /* the textures: one 1x1 texture per stage, recreated per test set */
    GLuint tex[4];
    glGenTextures(4, tex);
    static const float quad[8] = { -1, -1, 1, -1, -1, 1, 1, 1 };

    int compiled = 0, checked = 0, bad = 0;
    GLuint prog[64] = { 0 };
    int ok_prog[64] = { 0 };
    for (int i = 0; i < 64; i++) {
        char path[1024], what[64];
        snprintf(path, sizeof path, "%s/xbox_ps_%02d.frag", argv[1], i);
        char *src = read_text(path);
        if (!src) break;
        snprintf(what, sizeof what, "xbox_ps_%02d", i);
        int ok = 1;
        GLuint vs = compile(GL_VERTEX_SHADER, VS, "test vertex shader", &ok);
        GLuint fs = compile(GL_FRAGMENT_SHADER, src, what, &ok);
        free(src);
        GLuint p = pCreateProgram();
        pAttachShader(p, vs);
        pAttachShader(p, fs);
        pBindAttribLocation(p, 0, "a_pos");
        pLinkProgram(p);
        GLint st = 0;
        pGetProgramiv(p, GL_LINK_STATUS, &st);
        if (!st) {
            char log[2048];
            pGetProgramInfoLog(p, sizeof log, NULL, log);
            printf("%s: does not link:\n%s\n", what, log);
            ok = 0;
        }
        pDeleteShader(vs);
        pDeleteShader(fs);
        prog[i] = p;
        ok_prog[i] = ok;
        compiled += ok;
        if (!ok) bad++;
        else if (i == 0) {}
    }
    int nprog = 0;
    while (nprog < 64 && prog[nprog]) nprog++;
    printf("%d of %d pixel shaders compile and link (GLSL ES 1.00)\n", compiled, nprog);

    while (fgets(line, sizeof line, ef)) {
        if (line[0] == '#') continue;
        char *p = line;
        int i = (int)strtol(p, &p, 10), set = (int)strtol(p, &p, 10);
        float in[7][4], exp[4];
        for (int r = 0; r < 7; r++) for (int c = 0; c < 4; c++) in[r][c] = q8(strtof(p, &p));
        for (int c = 0; c < 4; c++) exp[c] = strtof(p, &p);
        if (i < 0 || i >= nprog || !ok_prog[i]) continue;
        GLuint pr = prog[i];
        pUseProgram(pr);
        char name[32];
        for (int r = 0; r < 7; r++) {
            snprintf(name, sizeof name, "u_in[%d]", r);
            pUniform4f(pGetUniformLocation(pr, name), in[r][0], in[r][1], in[r][2], in[r][3]);
        }
        for (int k = 0; k < 8; k++) {
            float v[4];
            argb(c0[k], v);
            snprintf(name, sizeof name, "u_c0[%d]", k);
            pUniform4f(pGetUniformLocation(pr, name), v[0], v[1], v[2], v[3]);
            argb(c1[k], v);
            snprintf(name, sizeof name, "u_c1[%d]", k);
            pUniform4f(pGetUniformLocation(pr, name), v[0], v[1], v[2], v[3]);
        }
        float v[4];
        argb(fc0, v); pUniform4f(pGetUniformLocation(pr, "u_fc0"), v[0], v[1], v[2], v[3]);
        argb(fc1, v); pUniform4f(pGetUniformLocation(pr, "u_fc1"), v[0], v[1], v[2], v[3]);
        pUniform3f(pGetUniformLocation(pr, "u_fog_color"), in[6][0], in[6][1], in[6][2]);
        for (int k = 0; k < 4; k++) {
            uint8_t px[4];
            for (int c = 0; c < 4; c++) px[c] = (uint8_t)(in[2 + k][c] * 255.0f + 0.5f);
            pActiveTexture(GL_TEXTURE0 + k);
            glBindTexture(GL_TEXTURE_2D, tex[k]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            snprintf(name, sizeof name, "u_tex%d", k);
            pUniform1i(pGetUniformLocation(pr, name), k);
        }
        int w, h;
        plat_video_drawable_size(&w, &h);
        glViewport(0, 0, w, h);
        glDisable(GL_BLEND);
        glDisable(GL_DEPTH_TEST);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        pEnableVertexAttribArray(0);
        pVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        uint8_t got[4];
        glReadPixels(w / 2, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got);
        float worst = 0;
        for (int c = 0; c < 4; c++) {
            float d = fabsf(got[c] / 255.0f - exp[c]);
            if (d > worst) worst = d;
        }
        checked++;
        /* tolerance: inputs and the result are 8-bit; an x4 output scale multiplies the rounding */
        if (worst > 6.0f / 255.0f) {
            bad++;
            printf("xbox_ps_%02d set %d: got %d %d %d %d, expected %.0f %.0f %.0f %.0f (x255)\n", i, set,
                   got[0], got[1], got[2], got[3], exp[0] * 255, exp[1] * 255, exp[2] * 255, exp[3] * 255);
        }
    }
    fclose(ef);
    printf("%d pixel checks against the evaluator, %d problems in total\n", checked, bad);
    for (int i = 0; i < nprog; i++) pDeleteProgram(prog[i]);
    plat_video_shutdown();
    printf("ps_check: %s\n", bad ? "FAILED" : "passed");
    return bad ? 1 : 0;
}
