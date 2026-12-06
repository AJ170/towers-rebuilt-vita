/* Cut-scene motion blur: see blur_gl.h. */
#include "blur_gl.h"
#include "gl_api.h"
#include "screen2d_gl.h"
#ifdef __vita__
#include <vitaGL.h>
#endif

#include <stdlib.h>

int blur_gl_off;
static float amount;
static unsigned last;               /* the last frame (a screen-size texture) */
static int have_last;
#ifndef __vita__
static int last_w, last_h;
#endif

void blur_gl_set(float a) { amount = a < 0 ? 0 : a > 1 ? 1 : a; }
float blur_gl_amount(void) { return amount; }

#ifdef __vita__
/* vitaGL copies the screen with the processor, after waiting for the GPU: 80 ms a frame on the Vita. Nothing is copied here: the
   picture shown last is still in memory (vitaGL's display buffers, one after the other) and is used as the texture. It has the
   2D layer in it, the port's copy below has not: a subtitle leaves a short trail. */
extern void *gxm_color_surfaces_addr[];
extern unsigned int gxm_front_buffer_index;

unsigned blur_gl_shown(int fbw, int fbh)
{
    if (!last) {
        static const unsigned char px[16 * 16 * 4];
        glGenTextures(1, &last);
        glBindTexture(GL_TEXTURE_2D, last);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    void *shown = gxm_color_surfaces_addr[gxm_front_buffer_index];
    if (!shown) return 0;
    glBindTexture(GL_TEXTURE_2D, last);
    SceGxmTexture *t = vglGetGxmTexture(GL_TEXTURE_2D);
    if (!t || sceGxmTextureInitLinear(t, shown, SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR, (unsigned)fbw, (unsigned)fbh, 0) != 0) return 0;
    sceGxmTextureSetUAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(t, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetMinFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(t, SCE_GXM_TEXTURE_FILTER_LINEAR);
    return last;
}

void blur_gl_apply(int fbw, int fbh)
{
    if (!(amount > 0) || blur_gl_off) { have_last = 0; return; }
    if (have_last && blur_gl_shown(fbw, fbh)) {
        uint32_t a = (uint32_t)((0.2f + 0.8f * amount) * 255.0f);
        screen2d_begin(fbw, fbh);
        screen2d_quad(last, 0, 0, screen2d_width(), 480, 0, 0, 1, 1, a << 24 | 0xffffffu, 1);
        screen2d_end();
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    have_last = 1;
}
#else
void blur_gl_apply(int fbw, int fbh)
{
    if (!(amount > 0) || blur_gl_off) { have_last = 0; return; }
    if (!last || last_w != fbw || last_h != fbh) {
        if (!last) glGenTextures(1, &last);
        glBindTexture(GL_TEXTURE_2D, last);
        void *zero = calloc((size_t)fbw * (size_t)fbh, 4);   /* real pixels, not NULL */
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, fbw, fbh, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
        free(zero);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        last_w = fbw; last_h = fbh;
        have_last = 0;
    }
    if (have_last) {   /* 0x22840: the last frame, alpha (0.2 + 0.8 x amount) */
        uint32_t a = (uint32_t)((0.2f + 0.8f * amount) * 255.0f);
        screen2d_begin(fbw, fbh);
        /* the texture holds the screen bottom row first (a GL copy): v from 1 at the top */
        screen2d_quad(last, 0, 0, screen2d_width(), 480, 0, 1, 1, 0, a << 24 | 0xffffffu, 1);
        screen2d_end();
    }
    glBindTexture(GL_TEXTURE_2D, last);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, fbw, fbh);
    glBindTexture(GL_TEXTURE_2D, 0);
    have_last = 1;
}
#endif

void blur_gl_free(void)
{
    if (last) glDeleteTextures(1, &last);
    last = 0;
#ifndef __vita__
    last_w = last_h = 0;
#endif
    have_last = 0;
}
