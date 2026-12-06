/* The OpenGL 2 / GLSL ES 1.00 functions the renderer uses, the same names on both platforms.
 * Vita: vitaGL exports them. PC: Windows' opengl32 only exports OpenGL 1.1, so they are loaded
 * at start-up through SDL (plat_video_init calls gl_api_load). */
#ifndef LOTR_GL_API_H
#define LOTR_GL_API_H

#ifdef __vita__
#include <vitaGL.h>
#else
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <GL/gl.h>
#include <GL/glext.h>

#define GL_API_FUNCTIONS(X) \
    X(PFNGLCREATESHADERPROC, glCreateShader) X(PFNGLSHADERSOURCEPROC, glShaderSource) \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
    X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
    X(PFNGLUNIFORM1IPROC, glUniform1i) X(PFNGLUNIFORM1FPROC, glUniform1f) X(PFNGLUNIFORM1FVPROC, glUniform1fv) X(PFNGLUNIFORM2FPROC, glUniform2f) \
    X(PFNGLUNIFORM3FPROC, glUniform3f) X(PFNGLUNIFORM4FPROC, glUniform4f) X(PFNGLUNIFORM4FVPROC, glUniform4fv) \
    X(PFNGLUNIFORM3FVPROC, glUniform3fv) X(PFNGLBLENDEQUATIONPROC, glBlendEquation) \
    X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv) X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, glDisableVertexAttribArray) \
    X(PFNGLGENBUFFERSPROC, glGenBuffers) X(PFNGLBINDBUFFERPROC, glBindBuffer) \
    X(PFNGLBUFFERDATAPROC, glBufferData) X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) \
    X(PFNGLACTIVETEXTUREPROC, glActiveTexture) X(PFNGLDELETESHADERPROC, glDeleteShader) \
    X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) \
    X(PFNGLGENQUERIESPROC, glGenQueries) X(PFNGLDELETEQUERIESPROC, glDeleteQueries) \
    X(PFNGLBEGINQUERYPROC, glBeginQuery) X(PFNGLENDQUERYPROC, glEndQuery) \
    X(PFNGLGETQUERYOBJECTUIVPROC, glGetQueryObjectuiv) \
    X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers) \
    X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer) X(PFNGLRENDERBUFFERSTORAGEPROC, glRenderbufferStorage) \
    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) \
    X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers) X(PFNGLDELETERENDERBUFFERSPROC, glDeleteRenderbuffers)

#define GL_API_DECLARE(type, name) extern type gl_api_##name;
GL_API_FUNCTIONS(GL_API_DECLARE)
#undef GL_API_DECLARE
#define glCreateShader gl_api_glCreateShader
#define glShaderSource gl_api_glShaderSource
#define glCompileShader gl_api_glCompileShader
#define glGetShaderiv gl_api_glGetShaderiv
#define glGetShaderInfoLog gl_api_glGetShaderInfoLog
#define glCreateProgram gl_api_glCreateProgram
#define glAttachShader gl_api_glAttachShader
#define glLinkProgram gl_api_glLinkProgram
#define glGetProgramiv gl_api_glGetProgramiv
#define glGetProgramInfoLog gl_api_glGetProgramInfoLog
#define glUseProgram gl_api_glUseProgram
#define glGetUniformLocation gl_api_glGetUniformLocation
#define glUniform1i gl_api_glUniform1i
#define glUniform1f gl_api_glUniform1f
#define glUniform1fv gl_api_glUniform1fv
#define glBlendEquation gl_api_glBlendEquation
#define glUniform2f gl_api_glUniform2f
#define glUniform3f gl_api_glUniform3f
#define glUniform4f gl_api_glUniform4f
#define glUniform4fv gl_api_glUniform4fv
#define glUniform3fv gl_api_glUniform3fv
#define glUniformMatrix4fv gl_api_glUniformMatrix4fv
#define glBindAttribLocation gl_api_glBindAttribLocation
#define glVertexAttribPointer gl_api_glVertexAttribPointer
#define glEnableVertexAttribArray gl_api_glEnableVertexAttribArray
#define glDisableVertexAttribArray gl_api_glDisableVertexAttribArray
#define glGenBuffers gl_api_glGenBuffers
#define glBindBuffer gl_api_glBindBuffer
#define glBufferData gl_api_glBufferData
#define glDeleteBuffers gl_api_glDeleteBuffers
#define glActiveTexture gl_api_glActiveTexture
#define glDeleteShader gl_api_glDeleteShader
#define glDeleteProgram gl_api_glDeleteProgram
#define glGenQueries gl_api_glGenQueries
#define glDeleteQueries gl_api_glDeleteQueries
#define glBeginQuery gl_api_glBeginQuery
#define glEndQuery gl_api_glEndQuery
#define glGetQueryObjectuiv gl_api_glGetQueryObjectuiv
#define glGenFramebuffers gl_api_glGenFramebuffers
#define glBindFramebuffer gl_api_glBindFramebuffer
#define glFramebufferTexture2D gl_api_glFramebufferTexture2D
#define glGenRenderbuffers gl_api_glGenRenderbuffers
#define glBindRenderbuffer gl_api_glBindRenderbuffer
#define glRenderbufferStorage gl_api_glRenderbufferStorage
#define glFramebufferRenderbuffer gl_api_glFramebufferRenderbuffer
#define glCheckFramebufferStatus gl_api_glCheckFramebufferStatus
#define glDeleteFramebuffers gl_api_glDeleteFramebuffers
#define glDeleteRenderbuffers gl_api_glDeleteRenderbuffers

/* Load them with the window system's lookup (SDL_GL_GetProcAddress). 0 = all found. */
int gl_api_load(void *(*getproc)(const char *name));
#endif

/* A linked program from GLSL ES 1.00 sources written the way vitaGL takes them (no #version /
   precision lines; gl_api adds what desktop GL needs). attribs: NULL-terminated names, bound to
   attribute numbers 0, 1, 2... Logs errors; 0 = failed. */
unsigned gl_api_program(const char *vs, const char *fs, const char *const *attribs, const char *what);
/* The same, compiled once and kept for the whole run (the same sources give the same program;
   not to be deleted by the caller): the per-level programs. Compiling and deleting them with
   every level was followed by Vita3K going down at times at a level change. */
unsigned gl_api_program_shared(const char *vs, const char *fs, const char *const *attribs, const char *what);
/* Delete the shared programs (at the end, before the GL is shut down). */
void gl_api_free_shared(void);

#endif
