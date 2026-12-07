/* Shared OpenGL drawing path (PC OpenGL 1.x / Vita vitaGL). See gfx_gl.h. */
#include "gfx_gl.h"
#include "hd_textures.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <vitaGL.h>
#include <psp2/gxm.h>
#else
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>   /* GL/gl.h on Windows needs APIENTRY / WINGDIAPI */
#endif
#include <GL/gl.h>
#endif

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

void gfx_gl_begin_frame(int fb_w, int fb_h, float r, float g, float b)
{
    glViewport(0, 0, fb_w, fb_h);
#ifndef __vita__
    glDisable(GL_SCISSOR_TEST);     /* (never on in this program; vitaGL draws a mask over the whole screen after every switch of it, also one that changes nothing) */
#endif
    glClearColor(r, g, b, 1.0f);
    glClearDepth(1.0);
    glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void gfx_gl_set_2d(int fb_w, int fb_h, int logical_w, int logical_h)
{
    int vw = fb_w, vh = fb_w * logical_h / logical_w;
    if (vh > fb_h) { vh = fb_h; vw = fb_h * logical_w / logical_h; }
    glViewport((fb_w - vw) / 2, (fb_h - vh) / 2, vw, vh);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, logical_w, logical_h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

unsigned gfx_gl_texture_rgba(int w, int h, const uint8_t *rgba)
{
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return 0;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
#ifndef __vita__   /* vitaGL: GL_UNPACK_ALIGNMENT is an unknown enum (GL_INVALID_ENUM); rows are packed */
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
#endif
#ifdef __vita__
    /* vitaGL: textures with a side under 16 pixels damage its memory pool (see
       gfx_gl_texture_xbox) - the 1 x 1 colours of the world, props, weather and characters
       included: made bigger by whole-pixel copies (the same picture, the same coordinates) */
    if (rgba && (w < 16 || h < 16)) {
        int fx = w < 16 ? (16 + w - 1) / w : 1, fy = h < 16 ? (16 + h - 1) / h : 1;
        uint8_t *big = (uint8_t *)malloc((size_t)w * fx * h * fy * 4);
        if (big) {
            for (int y = 0; y < h * fy; y++)
                for (int x = 0; x < w * fx; x++)
                    memcpy(big + ((size_t)y * w * fx + x) * 4, rgba + ((size_t)(y / fy) * w + x / fx) * 4, 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w * fx, h * fy, 0, GL_RGBA, GL_UNSIGNED_BYTE, big);
            free(big);
            return tex;
        }
    }
#endif
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return tex;
}

void gfx_gl_texture_free(unsigned tex)
{
    GLuint t = tex;
    if (t) glDeleteTextures(1, &t);
}

void gfx_gl_draw_quad(unsigned tex, const GfxVertex2D v[4])
{
    if (tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    } else {
        glDisable(GL_TEXTURE_2D);
    }
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof v[0], &v[0].x);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof v[0], v[0].rgba);
    if (tex) {
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, sizeof v[0], &v[0].u);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (tex) glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

void gfx_gl_read_pixel(int x, int y, uint8_t rgba[4])
{
#ifndef __vita__
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
#endif
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

/* ---- Xbox textures ------------------------------------------------------------------- */

#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_LINEAR_MIPMAP_LINEAR
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif

#ifdef __vita__
#define compressed_tex_image glCompressedTexImage2D
int gfx_gl_has_s3tc(void) { return 1; }
#else
typedef void (APIENTRY *CompressedTexImage2D)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);
static CompressedTexImage2D compressed_tex_image;

int gfx_gl_has_s3tc(void)
{
    static int known = -1;
    if (known < 0) {
        const char *ext = (const char *)glGetString(GL_EXTENSIONS);
#ifdef _WIN32
        compressed_tex_image = (CompressedTexImage2D)(void (*)(void))wglGetProcAddress("glCompressedTexImage2D");
#else
        extern void glCompressedTexImage2D(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *);
        compressed_tex_image = glCompressedTexImage2D;
#endif
        known = ext && strstr(ext, "GL_EXT_texture_compression_s3tc") && compressed_tex_image;
    }
    return known;
}
#endif

void gfx_gl_texture_filter(const XbTexture *t)
{
    static const GLenum min[6] = { GL_NEAREST, GL_LINEAR, GL_NEAREST_MIPMAP_NEAREST, GL_LINEAR_MIPMAP_LINEAR,
                                   GL_LINEAR_MIPMAP_NEAREST, GL_LINEAR_MIPMAP_LINEAR };
    uint32_t f = t->header[0x10], m = t->header[0x14];
    if (f > 5) f = 5;
    if (t->mips < 2) f = f == 0 || f == 2 ? 0 : 1;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min[f]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, m ? GL_LINEAR : GL_NEAREST);
}

static unsigned upload_xbox(const XbTexture *t, int *compressed);
/* (how long the textures took since the last call, in microseconds: the sharper ones' reading, the uploads, the waits for the GPU; how many) */
static uint64_t tex_read_us, tex_up_us, tex_wait_us;
static int tex_n;
void gfx_gl_texture_times(uint64_t *read, uint64_t *up, uint64_t *wait, int *n)
{
    *read = tex_read_us; *up = tex_up_us; *wait = tex_wait_us; *n = tex_n;
    tex_read_us = tex_up_us = tex_wait_us = 0;
    tex_n = 0;
}
unsigned gfx_gl_texture_xbox(const XbTexture *t, int *compressed)
{
    XbTexture big;
    uint64_t t0 = plat_ticks_us();
    uint8_t *d = gfx_gl_has_s3tc() ? hd_texture(t, &big) : NULL;        /* (sharper, when the data folder has it) */
    uint64_t t1 = plat_ticks_us();
    unsigned id = upload_xbox(d ? &big : t, compressed);
    tex_read_us += t1 - t0;
    tex_up_us += plat_ticks_us() - t1;
    tex_n++;
    free(d);
    return id;
}
static unsigned upload_xbox(const XbTexture *t, int *compressed)
{
    GLuint tex = 0;
    int dxt = xbtex_is_dxt(t->format) && gfx_gl_has_s3tc();
#ifdef __vita__
    /* vitaGL: compressed textures with a side under 16 pixels (e.g. 8 x 32, 128 x 8 single-level
       DXT1 in 20YARD1) damaged its graphics memory - Vita3K stopped a few level loads later
       (Vita test part 8). They are unpacked to RGBA instead (small: at most 15 x 2048 pixels). */
    if (dxt && (t->w < 16 || t->h < 16)) dxt = 0;
#endif
    if (compressed) *compressed = dxt;
    int mips = t->mips;
#ifdef __vita__
    /* the same for the small levels of a mipmap chain (they go down to 4 x 4 or 1 x 1): uploading
       them damaged vitaGL's memory pool too, and the damage showed when a level's textures were
       freed - on the real Vita a data abort in glDeleteTextures (world_gl_free) on every level
       change, in Vita3K the "stop at a level change". Only the levels with both sides of 16 or
       more are uploaded (at least the first): the far-away detail of the smallest levels is lost */
    for (int m = 1; m < mips; m++) {
        int mw, mh;
        xbtex_mip_size(t, m, &mw, &mh);
        if (mw < 16 || mh < 16) { mips = m; break; }
    }
#endif
    glGenTextures(1, &tex);
    if (!tex) return 0;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
#ifndef __vita__
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, t->mips - 1);
#endif
#ifndef __vita__   /* vitaGL: GL_UNPACK_ALIGNMENT is an unknown enum (GL_INVALID_ENUM); rows are packed */
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
#endif
    uint8_t *rgba = dxt ? NULL : (uint8_t *)malloc((size_t)t->w * t->h * 4);
    if (!dxt && !rgba) { glDeleteTextures(1, &tex); return 0; }
    for (int m = 0; m < mips; m++) {
        int w, h;
        xbtex_mip_size(t, m, &w, &h);
        if (dxt) {
#ifdef __vita__
            /* vitaGL (gpu_alloc_compressed_texture), docs/vita-testing.md "Compressed mip levels":
               - a level under 4 x 4 pixels (2 x 2, 1 x 1) is copied by a GPU transfer w / 4 = 0
                 blocks wide; such levels are left out (the texture stops at its 4 x 4 level);
               - each further level re-allocates the texture's memory (vgl_realloc: copied by the
                 CPU and the old block freed at once) while the GPU transfer of the level before
                 may still be writing into it: the transfers are waited for first. */
            if (m > 0 && (w < 4 || h < 4)) break;
            if (m > 0) { uint64_t w0 = plat_ticks_us(); sceGxmTransferFinish(); tex_wait_us += plat_ticks_us() - w0; }
#endif
            GLenum f = t->format == XBFMT_DXT1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
                     : t->format == XBFMT_DXT3 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
            compressed_tex_image(GL_TEXTURE_2D, m, f, w, h, 0, (GLsizei)xbtex_mip_bytes(t, m), xbtex_mip_data(t, m));
        } else {
            if (xbtex_decode_rgba(t, m, rgba) != 0) break;
#ifdef __vita__
            /* vitaGL: plain textures with a side under 16 pixels (the HUD's 8 x 8 and 16 x 8) -
               with them Vita3K went down during part 8's level loads, as with the small DXT ones
               above; a single-level one is made bigger by whole-pixel copies (same picture, same
               texture coordinates) */
            if (mips == 1 && (w < 16 || h < 16)) {
                int fx = w < 16 ? (16 + w - 1) / w : 1, fy = h < 16 ? (16 + h - 1) / h : 1;
                uint8_t *big = (uint8_t *)malloc((size_t)w * fx * h * fy * 4);
                if (big) {
                    for (int y = 0; y < h * fy; y++)
                        for (int x = 0; x < w * fx; x++)
                            memcpy(big + ((size_t)y * w * fx + x) * 4, rgba + ((size_t)(y / fy) * w + x / fx) * 4, 4);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w * fx, h * fy, 0, GL_RGBA, GL_UNSIGNED_BYTE, big);
                    free(big);
                    continue;
                }
            }
#endif
            glTexImage2D(GL_TEXTURE_2D, m, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        }
    }
    free(rgba);
    return tex;
}

const char *gfx_gl_describe(void)
{
    static char buf[256];
    const char *ven = (const char *)glGetString(GL_VENDOR);
    const char *ren = (const char *)glGetString(GL_RENDERER);
    const char *ver = (const char *)glGetString(GL_VERSION);
    snprintf(buf, sizeof buf, "%s / %s / %s", ven ? ven : "?", ren ? ren : "?", ver ? ver : "?");
    return buf;
}
