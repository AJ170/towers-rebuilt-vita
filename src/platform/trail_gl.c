/* Weapon trails: see trail_gl.h. */
#include "trail_gl.h"
#include "gl_api.h"
#include "fx/trails.h"

static unsigned prog, vbo;
static int state, u_mvp;
static TrailVert vert[TRAIL_VERTS];

static const char *VS =
    "attribute vec3 a_pos;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_mvp;\n"
    "varying vec4 v_col;\n"
    "void main()\n"
    "{\n"
    "  v_col = a_col;\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "}\n";
static const char *FS =
    "varying vec4 v_col;\n"
    "void main()\n"
    "{\n"
    "  gl_FragColor = v_col;\n"
    "}\n";

void trail_gl_ready(void)
{
    if (!state) {
        static const char *const attribs[] = { "a_pos", "a_col", NULL };
        prog = gl_api_program(VS, FS, attribs, "weapon trails");
        if (prog) { glGenBuffers(1, &vbo); u_mvp = glGetUniformLocation(prog, "u_mvp"); }
        state = prog ? 1 : -1;
    }
}

int trail_gl_draw(const float vp[16], int reflected)
{
    int nv = weapon_trails_build(vert, reflected);
    if (nv < 3) return 0;
    trail_gl_ready();
    if (state < 0) return 0;
    glUseProgram(prog);
    glUniformMatrix4fv(u_mvp, 1, GL_FALSE, vp);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    if (reflected) glDisable(GL_DEPTH_TEST); else { glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); }
    glDisable(GL_CULL_FACE);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof vert[0] * (size_t)nv), vert, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof vert[0], (const void *)0);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof vert[0], (const void *)12);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, nv);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(0);
    return nv;
}

void trail_gl_free(void)
{
    if (vbo) glDeleteBuffers(1, &vbo);
    if (prog) glDeleteProgram(prog);
    vbo = prog = 0;
    state = 0;
}
