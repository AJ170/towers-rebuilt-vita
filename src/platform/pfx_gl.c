/* Particle effects drawing (see pfx_gl.h). */
#include "pfx_gl.h"
#include "gfx_gl.h"
#include "gl_api.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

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

typedef struct { float x, y, z, r, g, b, a, u, v; } PV;   /* 36 bytes */

int pfx_gl_init(PfxGL *g, const XbPfx *p)
{
    static const char *const attribs[] = { "a_pos", "a_col", "a_uv", NULL };
    memset(g, 0, sizeof *g);
    g->pfx = p;
    g->program = gl_api_program(VS, FS, attribs, "particles");
    if (!g->program) return -1;
    g->u_mvp = glGetUniformLocation(g->program, "u_mvp");
    g->u_tex = glGetUniformLocation(g->program, "u_tex");
    g->tex = calloc((size_t)p->frame_count + 1, sizeof *g->tex);
    for (int i = 0; i < p->frame_count; i++) g->tex[i] = gfx_gl_texture_xbox(&p->frame_tex[i], NULL);
    /* a soft round spot for particles whose frame the bundle does not keep */
    uint8_t spot[16 * 16 * 4];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            float dx = (x - 7.5f) / 8, dy = (y - 7.5f) / 8, d = sqrtf(dx * dx + dy * dy);
            uint8_t *o = spot + 4 * (y * 16 + x);
            o[0] = o[1] = o[2] = 255;
            o[3] = (uint8_t)(d < 1 ? (1 - d) * 255 : 0);
        }
    g->spot = gfx_gl_texture_rgba(16, 16, spot);
    glGenBuffers(1, &g->vbo);
    return 0;
}

static unsigned frame_tex(const PfxGL *g, uint32_t frame)
{
    for (int i = 0; i < g->pfx->frame_count; i++) if (g->pfx->frame_id[i] == frame) return g->tex[i] ? g->tex[i] : g->spot;
    return g->spot;
}

void pfx_gl_draw(PfxGL *g, const PfxInstance *const *inst, int count, const float vp[16],
                 const float right[3], const float up[3])
{
    g->drawn = 0;
    /* vertices for every particle (6 each), grouped later per (texture, blend) run */
    int need = 0;
    for (int i = 0; i < count; i++) need += pfx_count(inst[i]) * 6;
    if (!need) return;
    if (need > g->cap) {
        free(g->verts);
        g->cap = need + 1024;
        g->verts = malloc((size_t)g->cap * sizeof(PV));
        if (!g->verts) { g->cap = 0; return; }
    }
    glUseProgram(g->program);
    glUniformMatrix4fv(g->u_mvp, 1, GL_FALSE, vp);
    glUniform1i(g->u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBindBuffer(GL_ARRAY_BUFFER, g->vbo);
    for (int a = 0; a < 3; a++) glEnableVertexAttribArray((GLuint)a);
    static const float CU[6] = { -1, 1, -1, -1, 1, 1 }, CV[6] = { -1, -1, 1, 1, -1, 1 };
    /* one draw per (emitter, frame texture): the game draws emitter by emitter */
    for (int i = 0; i < count; i++) {
        const PfxInstance *I = inst[i];
        for (int e = 0; e < I->emitters; e++) {
            const PfxEmitterState *S = &I->em[e];
            if (!S->count) continue;
            /* particles of this emitter sorted by frame into runs (frames are few) */
            uint32_t frames[8];
            int nf = S->em->s.frame_count < 8 ? S->em->s.frame_count : 8;
            if (nf <= 0) { frames[0] = 0; nf = 1; } else memcpy(frames, S->em->s.frames, sizeof(uint32_t) * (size_t)nf);
            glBlendFunc(GL_SRC_ALPHA, S->em->s.blend == 1 ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            for (int f = 0; f < nf; f++) {
                int dup = 0;
                for (int q = 0; q < f; q++) dup |= frames[q] == frames[f];
                if (dup) continue;
                PV *v = (PV *)g->verts;
                int n = 0;
                for (int k = 0; k < S->count; k++) {
                    const PfxParticle *P = &S->part[k];
                    if (S->em->s.frame_count && P->frame != frames[f]) continue;
                    float h = P->size * 0.5f, c[3] = { I->origin[0] + P->p[0], I->origin[1] + P->p[1], I->origin[2] + P->p[2] };
                    for (int q = 0; q < 6; q++, n++) {
                        PV *o = &v[n];
                        o->x = c[0] + (right[0] * CU[q] + up[0] * CV[q]) * h;
                        o->y = c[1] + (right[1] * CU[q] + up[1] * CV[q]) * h;
                        o->z = c[2] + (right[2] * CU[q] + up[2] * CV[q]) * h;
                        o->r = P->col[0]; o->g = P->col[1]; o->b = P->col[2]; o->a = P->a;
                        o->u = (CU[q] + 1) * 0.5f; o->v = 1.0f - (CV[q] + 1) * 0.5f;
                    }
                }
                if (!n) continue;
                glBindTexture(GL_TEXTURE_2D, S->em->s.frame_count ? frame_tex(g, frames[f]) : g->spot);
                glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)n * sizeof(PV)), v, GL_STREAM_DRAW);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(PV), (const void *)0);
                glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(PV), (const void *)12);
                glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(PV), (const void *)28);
                glDrawArrays(GL_TRIANGLES, 0, n);
                g->drawn += n / 6;
            }
        }
    }
    for (int a = 0; a < 3; a++) glDisableVertexAttribArray((GLuint)a);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
}

void pfx_gl_free(PfxGL *g)
{
    if (g->tex) for (int i = 0; g->pfx && i < g->pfx->frame_count; i++) if (g->tex[i]) gfx_gl_texture_free(g->tex[i]);
    if (g->spot) gfx_gl_texture_free(g->spot);
    if (g->vbo) glDeleteBuffers(1, &g->vbo);
    if (g->program) glDeleteProgram(g->program);
    free(g->tex);
    free(g->verts);
    memset(g, 0, sizeof *g);
}
