/* Check the translated Xbox vertex shaders (<build>/shaders/xbox/xbox_vs_NN.vert, made by the build;
 * tools/xbox/vertex_shaders.py) on the PC's OpenGL:
 *   1. every shader compiles and links (as GLSL ES 1.00, the language vitaGL takes);
 *   2. run on the GPU for one vertex with fixed inputs and constants, every output (clip position,
 *      both colours, the four texture coordinates, the fog factor) equals what the independent
 *      evaluator in vertex_shaders.py computed (<build>/shaders/xbox/xbox_vs_expect.txt).
 * The outputs are read back exactly through a 1x1 float render target: the test drives one point
 * and a fragment shader that copies the chosen output; the shader's own gl_Position goes to a
 * spare varying (the only change made to the file).
 *
 *   vs_check <shader dir> <expect file>
 */
#include "platform.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_opengl.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef APIENTRY
#define APIENTRY
#endif
#define GL_FRAGMENT_SHADER_ 0x8B30
#define GL_VERTEX_SHADER_ 0x8B31
#define GL_COMPILE_STATUS_ 0x8B81
#define GL_LINK_STATUS_ 0x8B82
#define GL_RGBA32F_ 0x8814
#define GL_FRAMEBUFFER_ 0x8D40
#define GL_COLOR_ATTACHMENT0_ 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE_ 0x8CD5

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
FN(GLint, pGetAttribLocation, (GLuint, const GLch *));
FN(void, pUniform1i, (GLint, GLint));
FN(void, pUniform3f, (GLint, GLfloat, GLfloat, GLfloat));
FN(void, pUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat));
FN(void, pUniform4fv, (GLint, GLsizei, const GLfloat *));
FN(void, pBindAttribLocation, (GLuint, GLuint, const GLch *));
FN(void, pVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *));
FN(void, pEnableVertexAttribArray, (GLuint));
FN(void, pVertexAttrib4f, (GLuint, GLfloat, GLfloat, GLfloat, GLfloat));
FN(void, pDeleteShader, (GLuint));
FN(void, pDeleteProgram, (GLuint));
FN(void, pGenFramebuffers, (GLsizei, GLuint *));
FN(void, pBindFramebuffer, (GLenum, GLuint));
FN(void, pFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint));
FN(GLenum, pCheckFramebufferStatus, (GLenum));

static int load_gl(void)
{
#define L(v, n) if (!(*(void **)&v = SDL_GL_GetProcAddress(n))) { fprintf(stderr, "no %s\n", n); return -1; }
    L(pCreateShader, "glCreateShader") L(pShaderSource, "glShaderSource") L(pCompileShader, "glCompileShader")
    L(pGetShaderiv, "glGetShaderiv") L(pGetShaderInfoLog, "glGetShaderInfoLog") L(pCreateProgram, "glCreateProgram")
    L(pAttachShader, "glAttachShader") L(pLinkProgram, "glLinkProgram") L(pGetProgramiv, "glGetProgramiv")
    L(pGetProgramInfoLog, "glGetProgramInfoLog") L(pUseProgram, "glUseProgram")
    L(pGetUniformLocation, "glGetUniformLocation") L(pGetAttribLocation, "glGetAttribLocation")
    L(pUniform1i, "glUniform1i") L(pUniform3f, "glUniform3f") L(pUniform4f, "glUniform4f")
    L(pUniform4fv, "glUniform4fv") L(pBindAttribLocation, "glBindAttribLocation")
    L(pVertexAttribPointer, "glVertexAttribPointer") L(pEnableVertexAttribArray, "glEnableVertexAttribArray")
    L(pVertexAttrib4f, "glVertexAttrib4f") L(pDeleteShader, "glDeleteShader") L(pDeleteProgram, "glDeleteProgram")
    L(pGenFramebuffers, "glGenFramebuffers") L(pBindFramebuffer, "glBindFramebuffer")
    L(pFramebufferTexture2D, "glFramebufferTexture2D") L(pCheckFramebufferStatus, "glCheckFramebufferStatus")
#undef L
    return 0;
}

/* copies one output (u_sel: 0 position, 1 col0, 2 col1, 3-6 tex0-3, 7 fog) to the float target */
static const char *FS =
    "#version 100\n"
    "precision highp float;\n"
    "varying vec4 t_pos;\n"
    "varying vec4 v_col0;\n"
    "varying vec4 v_col1;\n"
    "varying vec4 v_tex0;\n"
    "varying vec4 v_tex1;\n"
    "varying vec4 v_tex2;\n"
    "varying vec4 v_tex3;\n"
    "varying float v_fog;\n"
    "uniform int u_sel;\n"
    "void main() {\n"
    "  vec4 o = t_pos;\n"
    "  if (u_sel == 1) o = v_col0; else if (u_sel == 2) o = v_col1; else if (u_sel == 3) o = v_tex0;\n"
    "  else if (u_sel == 4) o = v_tex1; else if (u_sel == 5) o = v_tex2; else if (u_sel == 6) o = v_tex3;\n"
    "  else if (u_sel == 7) o = vec4(v_fog);\n"
    "  gl_FragColor = o;\n"
    "}\n";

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

/* The test's version of a shader: "#version 100", a point position attribute and the shader's own
   clip position into the varying t_pos. */
static char *test_source(const char *src)
{
    const char *g = strstr(src, "  gl_Position = ");
    if (!g) return NULL;
    const char *e = strchr(g, ';');
    size_t n = strlen(src) + 512;
    char *out = malloc(n);
    snprintf(out, n, "#version 100\nattribute vec2 a_tpos;\nvarying vec4 t_pos;\n%.*s  t_pos = %.*s;\n"
             "  gl_Position = vec4(a_tpos, 0.0, 1.0);\n  gl_PointSize = 1.0;%s",
             (int)(g - src), src, (int)(e - g - 16), g + 16, e + 1);
    return out;
}

static GLuint compile(GLenum type, const char *src, const char *what, int *ok)
{
    GLuint s = pCreateShader(type);
    pShaderSource(s, 1, &src, NULL);
    pCompileShader(s);
    GLint st = 0;
    pGetShaderiv(s, GL_COMPILE_STATUS_, &st);
    if (!st) {
        char log[4096];
        pGetShaderInfoLog(s, sizeof log, NULL, log);
        printf("%s: does not compile:\n%s\n", what, log);
        *ok = 0;
    }
    return s;
}

static int close_enough(float got, double exp)
{
    if (!isfinite(exp) || fabs(exp) > 1e30) return !isfinite(got) || fabsf(got) > 1e30f;
    return fabs(got - exp) <= 1e-3 * (fabs(exp) > 1.0 ? fabs(exp) : 1.0);
}

static float vin[2][16][4], cin[2][192][4];

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: vs_check <shader dir> <expect file>\n"); return 2; }
    if (plat_video_init("vs_check", 64, 64) != 0 || load_gl() != 0) return 1;

    /* 1x1 float render target */
    GLuint tex, fbo;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F_, 1, 1, 0, GL_RGBA, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    pGenFramebuffers(1, &fbo);
    pBindFramebuffer(GL_FRAMEBUFFER_, fbo);
    pFramebufferTexture2D(GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, GL_TEXTURE_2D, tex, 0);
    if (pCheckFramebufferStatus(GL_FRAMEBUFFER_) != GL_FRAMEBUFFER_COMPLETE_) { printf("no float target\n"); return 1; }
    glViewport(0, 0, 1, 1);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    FILE *ef = fopen(argv[2], "r");
    if (!ef) { fprintf(stderr, "no %s\n", argv[2]); return 1; }
    static char line[65536];
    float viewport[3], fog[4];
    if (!fgets(line, sizeof line, ef) ||
        sscanf(line, "viewport %f %f %f fog %f %f %f %f", &viewport[0], &viewport[1], &viewport[2],
               &fog[0], &fog[1], &fog[2], &fog[3]) != 7) { fprintf(stderr, "bad expect file\n"); return 1; }

    int compiled = 0, nprog = 0, checked = 0, bad = 0;
    GLuint prog[128] = { 0 };
    int ok_prog[128] = { 0 };
    for (int i = 0; i < 128; i++) {
        char path[1024], what[64];
        snprintf(path, sizeof path, "%s/xbox_vs_%02d.vert", argv[1], i);
        char *src = read_text(path);
        if (!src) break;
        nprog++;
        snprintf(what, sizeof what, "xbox_vs_%02d", i);
        char *tsrc = test_source(src);
        int ok = tsrc != NULL;
        if (!ok) printf("%s: no gl_Position line\n", what);
        GLuint vs = ok ? compile(GL_VERTEX_SHADER_, tsrc, what, &ok) : 0;
        GLuint fs = compile(GL_FRAGMENT_SHADER_, FS, "test fragment shader", &ok);
        free(src);
        free(tsrc);
        GLuint p = pCreateProgram();
        if (ok) {
            pAttachShader(p, vs);
            pAttachShader(p, fs);
            pBindAttribLocation(p, 0, "a_tpos");
            pLinkProgram(p);
            GLint st = 0;
            pGetProgramiv(p, GL_LINK_STATUS_, &st);
            if (!st) {
                char log[4096];
                pGetProgramInfoLog(p, sizeof log, NULL, log);
                printf("%s: does not link:\n%s\n", what, log);
                ok = 0;
            }
        }
        if (vs) pDeleteShader(vs);
        pDeleteShader(fs);
        prog[i] = p;
        ok_prog[i] = ok;
        compiled += ok;
        if (!ok) bad++;
    }
    printf("%d of %d vertex shaders compile and link (GLSL ES 1.00)\n", compiled, nprog);

    static const float point[2] = { 0, 0 };
    static const char *outname[8] = { "position", "col0", "col1", "tex0", "tex1", "tex2", "tex3", "fog" };
    while (fgets(line, sizeof line, ef)) {
        char *p = line;
        if (!strncmp(line, "set ", 4)) {
            int s = (int)strtol(p + 4, &p, 10);
            while (*p == ' ') p++;
            char kind = *p++;
            if (s < 0 || s > 1) continue;
            if (kind == 'v') for (int r = 0; r < 16; r++) for (int k = 0; k < 4; k++) vin[s][r][k] = strtof(p, &p);
            if (kind == 'c') for (int r = 0; r < 192; r++) for (int k = 0; k < 4; k++) cin[s][r][k] = strtof(p, &p);
            continue;
        }
        if (strncmp(line, "vs ", 3)) continue;
        int i = (int)strtol(p + 3, &p, 10), s = (int)strtol(p, &p, 10);
        double exp[8][4];
        for (int o = 0; o < 8; o++) for (int k = 0; k < 4; k++) exp[o][k] = strtod(p, &p);
        if (i < 0 || i >= nprog || !ok_prog[i] || s < 0 || s > 1) continue;
        GLuint pr = prog[i];
        pUseProgram(pr);
        pUniform4fv(pGetUniformLocation(pr, "u_c"), 192, &cin[s][0][0]);
        pUniform3f(pGetUniformLocation(pr, "u_viewport"), viewport[0], viewport[1], viewport[2]);
        pUniform4f(pGetUniformLocation(pr, "u_fog"), fog[0], fog[1], fog[2], fog[3]);
        for (int r = 0; r < 16; r++) {
            char name[16];
            snprintf(name, sizeof name, "a_v%d", r);
            GLint loc = pGetAttribLocation(pr, name);
            if (loc >= 0) pVertexAttrib4f((GLuint)loc, vin[s][r][0], vin[s][r][1], vin[s][r][2], vin[s][r][3]);
        }
        pEnableVertexAttribArray(0);
        pVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, point);
        int wrong = 0;
        for (int o = 0; o < 8; o++) {
            pUniform1i(pGetUniformLocation(pr, "u_sel"), o);
            float clear[4] = { -12345, -12345, -12345, -12345 };
            glClearColor(clear[0], clear[1], clear[2], clear[3]);
            glClear(GL_COLOR_BUFFER_BIT);
            glDrawArrays(GL_POINTS, 0, 1);
            float got[4];
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_FLOAT, got);
            for (int k = 0; k < 4; k++)
                if (!close_enough(got[k], exp[o][k])) {
                    if (wrong++ < 3)
                        printf("xbox_vs_%02d set %d %s.%c: got %.6g, expected %.6g\n", i, s, outname[o],
                               "xyzw"[k], got[k], exp[o][k]);
                }
        }
        checked++;
        if (wrong) bad++;
    }
    fclose(ef);
    printf("%d vertex runs checked against the evaluator (8 outputs each), %d problems in total\n", checked, bad);
    plat_video_shutdown();
    printf("vs_check: %s\n", bad ? "FAILED" : "passed");
    return bad ? 1 : 0;
}
