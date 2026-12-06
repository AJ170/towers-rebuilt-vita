/* The one OpenGL drawing path shared by the PC (OpenGL 1.x through SDL2) and the Vita
   (vitaGL). Only fixed-function GL that both support: client-side vertex arrays,
   glDrawArrays, RGBA8 textures, glOrtho. The renderer will grow from here
   (docs/renderer.md); the window / context comes from platform.h (plat_video_*). */
#ifndef LOTR_GFX_GL_H
#define LOTR_GFX_GL_H

#include <stdint.h>

#include "xbox_texture.h"

/* One vertex of a 2D draw: position in the current ortho space, texture coordinate,
   colour (bytes R, G, B, A; multiplied with the texture). */
typedef struct { float x, y, u, v; uint8_t rgba[4]; } GfxVertex2D;

/* Start a frame: viewport = whole back buffer, clear colour + depth. */
void gfx_gl_begin_frame(int fb_w, int fb_h, float r, float g, float b);

/* 2D drawing in a logical w x h space (origin top left), letterboxed into the back
   buffer with the logical aspect ratio; depth test off, alpha blending on. */
void gfx_gl_set_2d(int fb_w, int fb_h, int logical_w, int logical_h);

/* A w x h RGBA8 texture (rows top to bottom), linear filtering, repeat. 0 = failed. */
unsigned gfx_gl_texture_rgba(int w, int h, const uint8_t *rgba);
void     gfx_gl_texture_free(unsigned tex);

/* The bound texture's filter as its header says (+0x10 smaller, +0x14 bigger): the level's own textures are drawn so (0x471F0).
   Leaves and moss mostly say "nearest, no mip levels": no half see-through edges. */
void gfx_gl_texture_filter(const XbTexture *t);
/* An Xbox texture (xbox_texture.h) with all its mip levels: DXT1 / DXT3 / DXT5 uploaded as they
   are (S3TC: the Vita's GPU reads them natively; on the PC when the driver has
   GL_EXT_texture_compression_s3tc), every other format decoded to RGBA8. Trilinear filtering,
   repeat. *compressed (may be NULL) = 1 if uploaded compressed. 0 = failed. */
unsigned gfx_gl_texture_xbox(const XbTexture *t, int *compressed);
void gfx_gl_texture_times(uint64_t *read, uint64_t *up, uint64_t *wait, int *n);   /* (since the last call, microseconds) */
int      gfx_gl_has_s3tc(void);

/* A quad: 4 vertices in strip order (top left, top right, bottom left, bottom right).
   tex 0 = untextured (vertex colour only). */
void gfx_gl_draw_quad(unsigned tex, const GfxVertex2D v[4]);

/* Read one pixel of the back buffer (GL coordinates: origin bottom left). */
void gfx_gl_read_pixel(int x, int y, uint8_t rgba[4]);

const char *gfx_gl_describe(void);   /* "vendor / renderer / version" */

#endif
