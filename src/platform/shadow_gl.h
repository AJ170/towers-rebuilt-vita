/* Character shadows (PC OpenGL and vitaGL, the same code): the game's stencil shadow volumes
 * (decoded 2026-11-25, docs/character-rendering.md "Shadows"):
 *   - the model's shadow mesh (XbModel.shadow_*) moved by the bones (0x2FA10);
 *   - each triangle lit or not: (e1 x e2) . (p0 - L) >= 0 means facing away from the light L
 *     (0x2FAC0); L = the character's shine light point, (25 sun.x, 25 sun.y, H) above it;
 *   - silhouette edges = edges between a lit and an unlit triangle, oriented by which one is
 *     lit (0x2FCA0);
 *   - every vertex pushed away from L onto the plane z = -1 of the character's own space, one
 *     unit below its feet (0x2FD30);
 *   - drawn into the stencil buffer only (0x30360): lit triangles as they are and unlit ones
 *     pushed out (the caps) and a quad per silhouette edge; front faces add one, back faces
 *     take one (wrapping), where the depth test passes;
 *   - then the screen is darkened where the stencil is not 0 (0x2FFD0: a full-screen quad,
 *     stencil NOTEQUAL 0, colour x its alpha); the amount kept is the level's (CharGL.shadow_keep:
 *     the specular block's +4 x 2 / 255, 0.35 - 0.80). */
#ifndef LOTR_SHADOW_GL_H
#define LOTR_SHADOW_GL_H

#include "xbox_chars.h"

typedef struct {
    unsigned program, vbo, ibo;
    int u_mvp, u_col;
    float *tv;                      /* the characters' moved vertices (x y z 1) */
    unsigned char *lit;             /* per triangle: 1 = faces away from the light */
    /* the frame's volumes, in world coordinates, as one list of triangles */
    float *verts, vp[16];           /* x y z a vertex */
    uint16_t *idx;
    int nv, ni;                     /* vertices, indices kept for the volumes so far */
    struct ShadowSlot { int v, tv, lit, i, ni; } *slot;   /* per volume: where its parts start; its indices */
    int slots, ntv, nlit;
    int cap_v, cap_t, cap_verts, cap_idx, cap_slot;
    int triangles;                  /* the last volume's; after shadow_gl_darken the frame's */
    int stencil_bits;               /* of the screen (0: no shadows possible) */
} ShadowGL;

int  shadow_gl_init(ShadowGL *s);
/* One character's volume (collected; shadow_gl_darken draws them all, so that each is tested against
   everything drawn this frame): its model, the bone matrices it was just
   drawn with (row vectors, as xbanim_skin), its model matrix (column-major, no rotation assumed
   for the light), the light point in its own space, the view-projection. */
void shadow_gl_volume(ShadowGL *s, const XbModel *m, const float (*skin)[16], int bones,
                      const float model[16], const float light[3], const float vp[16]);
/* The same in two steps, for the other cores (jobs.h): room for a volume (-1: no shadow) - all of a
   frame's volumes first - then each worked out, on any thread. */
int  shadow_gl_reserve(ShadowGL *s, const XbModel *m, const float view_proj[16]);
void shadow_gl_build(ShadowGL *s, int slot, const XbModel *m, const float (*skin)[16], int bones,
                     const float model[16], const float light[3]);
/* The volumes into the stencil buffer, then darken where it is not 0 (after everything solid); amount 0..1 of the light kept. */
void shadow_gl_darken(ShadowGL *s, float keep);
/* 1: what is drawn from now on is left out of the darkening (a bit of its own in the stencil), 0: no more. The volumes
   count in the other seven. */
void shadow_gl_spare(int on);
/* Clear the stencil buffer: once a frame, before the first volume. */
void shadow_gl_begin(ShadowGL *s);
/* A flat square of ground (centre, half size) in one colour, for viewers without a level. */
void shadow_gl_ground(ShadowGL *s, const float vp[16], const float centre[3], float half, const float rgb[3]);
/* What is drawn so far nearer than the level square (its middle c, half its side h) wiped to nothing (0, 0, 0, 0): the part
   of a mirrored character that is above the water it is mirrored in. */
void shadow_gl_wipe_above(ShadowGL *s, const float vp[16], const float c[3], float h);
void shadow_gl_free(ShadowGL *s);

#endif
