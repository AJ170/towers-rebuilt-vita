/* Particle effects on the GPU (PC OpenGL and vitaGL, the same code): every particle a camera-
 * facing square of its size, textured with its frame (the bundle's "ptex" textures; a soft round
 * spot when a frame is missing), tinted by its colour and alpha; blending per emitter as the
 * render byte says (0: normal alpha, 1: additive - renderUnsortedBillboardParticles 0x228bd0),
 * depth-tested, depth not written, unsorted like the game. */
#ifndef LOTR_PFX_GL_H
#define LOTR_PFX_GL_H

#include "pfx.h"

typedef struct {
    const XbPfx *pfx;
    unsigned program, vbo, spot;
    unsigned *tex;                  /* per frame texture of pfx (same order) */
    int u_mvp, u_tex;
    float *verts;
    int cap;
    int drawn;                      /* particles drawn by the last pfx_gl_draw */
} PfxGL;

int  pfx_gl_init(PfxGL *g, const XbPfx *p);
/* Draw instances with a view-projection and the camera's right / up unit vectors. */
void pfx_gl_draw(PfxGL *g, const PfxInstance *const *inst, int count, const float vp[16],
                 const float right[3], const float up[3]);
void pfx_gl_free(PfxGL *g);

#endif
