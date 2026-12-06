/* The game's own particle drawing on the GPU (PC OpenGL and vitaGL, the same code): the
 * renderer side of src/game/fx/pfx_draw.c (the particles session's port of the Xbox's
 * ClPfxSystem::draw / endDrawing, 0x3b790 / 0x3a170). That code walks the systems and hands
 * over, through a PfxDrawSink, what the Xbox gives Direct3D; this file turns it into GL:
 *   - billboards (vertex shader 0x22): the static quad (-1, 1), (-1, -1), (1, -1), (1, 1)
 *     (Xbox 0x18d510, uv 0..1) times the size, in view space around the particle (camera-
 *     facing), uv x the flips;
 *   - quads (vertex shader 0x35): corner x half size -> the pattern's pivot -> the quad's
 *     rotation -> + position -> the pattern's matrix (emitter-local) -> world;
 *   - strips (vertex shader 0x28): trails and lightning, world-space vertices with colour;
 *   - blending per pattern (source SRC_ALPHA; destination INV_SRC_ALPHA or ONE; ADD or
 *     REVERSE_SUBTRACT), colour masks, no depth writes, no fog;
 *   - meshes (props as particles): the asset's own props (its prop table, xbprops_load_pfx),
 *     drawn at once by the props renderer with the particle's matrix and colour x alpha.
 * Everything of a frame is collected on the CPU and drawn with one buffer upload. The
 * 256 x 256 low-resolution pass of the normal billboards (0x18d561) is switched off
 * (pfx_draw_lowres = 0): they are drawn straight to the screen. */
#ifndef LOTR_PFXDRAW_GL_H
#define LOTR_PFXDRAW_GL_H

#include "xbox_texture.h"

#include <stdint.h>

struct PfxSystem;

typedef struct PfxDrawGL {
    unsigned program, vbo, ibo, white;
    int u_vp, u_tex;
    unsigned *tex;                  /* per texture of the game's block (pfx_texture_count) */
    int ntex;
    unsigned sheet; struct PfxCell *cell;   /* the same on one sheet, and where */
    struct PfxDrawCmd *cmd; int ncmd, cap_cmd;
    struct PfxDrawVert *v; int nv, cap_v;
    uint16_t *idx; int ni, cap_i;
    float plane[5][4];              /* what is out of the picture is not drawn */
    /* state while collecting */
    int cur_tex, dst, op, mask;
    float right[3], up[3];
    float pivot[4][4], local[4][4];
    /* last frame */
    int billboards, quads, strip_verts, meshes, draws, unseen;
    double us_collect, us_gl;       /* microseconds added up: the game code's drawing walk, the GL part */
    void *asset;                    /* the machine's copy of the tag-700 asset (pfxdraw_gl_load) */
    /* mesh particles: the asset's props (XbProps / PropsGL of pfxdraw_load.c) and how to draw one */
    void *mesh_props, *mesh_gl;
    void (*mesh_draw)(struct PfxDrawGL *g, int prop, const float model[16], const float rgba[4]);
    void (*mesh_free)(struct PfxDrawGL *g);
    struct PfxDrawMesh { int prop; float model[16], rgba[4]; } *mesh;   /* the frame's mesh particles */
    int nmesh, cap_mesh;
    float vp[16];                   /* this frame's view-projection */
    int reflected;                  /* 1: pfx_draw_end's reflected pass (0x3a940) */
} PfxDrawGL;

/* Textures: the asset's frames (xbox_pfx.c's frame_tex / frame_id / frame_count of the same
   asset pfx_machine_init was given), matched to the game's texture block through
   pfx_texture_frame. 0 = ok. */
int  pfxdraw_gl_init(PfxDrawGL *g, const XbTexture *frame_tex, const uint32_t *frame_id, int frame_count);
/* One frame of particles: the systems' patterns drawn with the camera (eye, its right / up /
   forward unit vectors in world space, Z up) and the view-projection. */
void pfxdraw_gl_frame(PfxDrawGL *g, struct PfxSystem *const *sys, int n, const float vp[16],
                      const float eye[3], const float right[3], const float up[3], const float fwd[3]);
/* The same in two steps: the systems walked and their vertices worked out (no OpenGL: on any thread,
   while nothing changes the systems), then drawn. */
void pfxdraw_gl_collect(PfxDrawGL *g, struct PfxSystem *const *sys, int n, const float vp[16],
                        const float eye[3], const float right[3], const float up[3], const float fwd[3]);
void pfxdraw_gl_draw(PfxDrawGL *g);
/* The same systems mirrored about the height z = h (a shiny floor), worked out and drawn at once with g's textures:
   not while another thread collects. Mesh particles are left out. */
void pfxdraw_gl_mirrored(PfxDrawGL *g, struct PfxSystem *const *sys, int n, const float mirrored_vp[16], float h,
                         const float eye[3], const float right[3], const float up[3], const float fwd[3]);
void pfxdraw_gl_free(PfxDrawGL *g);
/* All in one: the bundle's particle asset (tag 700) copied and handed to the game's machine
   (pfx_machine_init), its frame textures uploaded. 0 = ok. (pfxdraw_load.c) */
int  pfxdraw_gl_load(PfxDrawGL *g, const uint8_t *bundle, size_t size);
/* The same for a level the game has loaded (its own machine already has the asset: level_start
   -> pfx_level_asset): only the textures and the mesh particles' props. The texture block must
   be the game's (call after level_start). 0 = ok. */
int  pfxdraw_gl_load_level(PfxDrawGL *g, const uint8_t *bundle, size_t size);

/* A few running effects for viewers and tests, without the game's headers (up to
   PFXDRAW_EFFECTS at once): start effect `id` at a world position (returns a handle >= 0, or
   -1), run them all, draw them all, the particles alive, stop them all. */
#define PFXDRAW_EFFECTS 48
int  pfxdraw_effect_start(uint32_t id, const float pos[3]);
/* The same turned about x by rx radians (the front end's effects: 0xCB2A0 / 0x25800). */
int  pfxdraw_effect_start_rot(uint32_t id, const float pos[3], float rx);
void pfxdraw_effects_tick(float dt);
void pfxdraw_effects_draw(PfxDrawGL *g, const float vp[16], const float eye[3], const float right[3],
                          const float up[3], const float fwd[3]);
int  pfxdraw_effects_alive(void);
int  pfxdraw_effect_dead(int h);      /* finished (or not running) */
void pfxdraw_effect_stop(int h);
int  pfxdraw_effects_lights(void);   /* effect lights on (pfxdraw_gl_hook_lights) */
void pfxdraw_effects_stop(void);

/* The effects' lights (pfx_hook_light_*) go into light_gl_list slots 16..31, so props and
   characters are lit by fires and torches the effects make. */
void pfxdraw_gl_hook_lights(void);
void pfxdraw_gl_lights_step(float dt);      /* once a frame: torches and fires flicker (0x22eb0) */

#endif
