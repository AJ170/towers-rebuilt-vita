/* See gl_api.h. */
#include "gl_api.h"
#include "platform.h"

#ifndef __vita__
#define GL_API_DEFINE(type, name) type gl_api_##name;
GL_API_FUNCTIONS(GL_API_DEFINE)
#undef GL_API_DEFINE

int gl_api_load(void *(*getproc)(const char *name))
{
    int missing = 0;
#define GL_API_LOAD(type, name) \
    if (!(gl_api_##name = (type)getproc(#name))) { plat_log(PLAT_LOG_ERROR, "OpenGL: no %s", #name); missing++; }
    GL_API_FUNCTIONS(GL_API_LOAD)
#undef GL_API_LOAD
    return missing ? -1 : 0;
}
#endif

static GLuint compile(GLenum type, const char *src, const char *what)
{
#ifdef __vita__
    const char *parts[1] = { src };
    int n = 1;
#else
    const char *parts[3] = { "#version 100\n", type == GL_FRAGMENT_SHADER ? "precision mediump float;\n" : "", src };
    int n = 3;
#endif
    GLuint s = glCreateShader(type);
    glShaderSource(s, n, parts, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        plat_log(PLAT_LOG_ERROR, "%s: %s shader does not compile: %s", what,
                 type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

unsigned gl_api_program(const char *vs_src, const char *fs_src, const char *const *attribs, const char *what)
{
    GLuint vs = compile(GL_VERTEX_SHADER, vs_src, what), fs = compile(GL_FRAGMENT_SHADER, fs_src, what);
    if (!vs || !fs) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    for (int i = 0; attribs && attribs[i]; i++) glBindAttribLocation(p, (GLuint)i, attribs[i]);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        plat_log(PLAT_LOG_ERROR, "%s: program does not link: %s", what, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

/* programs kept for the whole run, by their sources */
static struct { const char *vs, *fs; unsigned prog; } shared[64];
static int nshared;

unsigned gl_api_program_shared(const char *vs, const char *fs, const char *const *attribs, const char *what)
{
    for (int i = 0; i < nshared; i++)
        if (shared[i].vs == vs && shared[i].fs == fs) return shared[i].prog;
    unsigned p = gl_api_program(vs, fs, attribs, what);
    if (p && nshared < 64) { shared[nshared].vs = vs; shared[nshared].fs = fs; shared[nshared].prog = p; nshared++; }
    return p;
}

void gl_api_free_shared(void)
{
    for (int i = 0; i < nshared; i++) glDeleteProgram(shared[i].prog);
    nshared = 0;
}
