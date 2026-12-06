/* Xbox textures on the GPU (PC): every texture of a bundle uploaded with gfx_gl_texture_xbox (DXT
 * compressed when the driver takes S3TC, the rest decoded), shown as a gallery, or checked.
 *
 *   tex_view <bundle>                    gallery: arrows = page, Esc = quit
 *   tex_view <bundle> --check            draw every texture 1:1, read it back, compare with the
 *                                        CPU decode (xbtex_decode_rgba); exit 0 if all match
 *   tex_view <bundle> --shot <file.bmp>  save the first gallery page and quit
 */
#include "platform.h"
#include "gfx_gl.h"
#include "xbox_texture.h"
#include "tex_gallery.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <GL/gl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static TexGallery gal;

static void quad(unsigned tex, float x, float y, float w, float h)
{
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    GfxVertex2D q[4] = {
        { x, y, 0, 0, { 0 } }, { x + w, y, 1, 0, { 0 } }, { x, y + h, 0, 1, { 0 } }, { x + w, y + h, 1, 1, { 0 } } };
    for (int k = 0; k < 4; k++) memcpy(q[k].rgba, white, 4);
    gfx_gl_draw_quad(tex, q);
}

static void save_bmp(const char *path, int w, int h)
{
    uint8_t *px = malloc((size_t)w * h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    FILE *f = fopen(path, "wb");
    if (!f) { free(px); return; }
    uint32_t row = (uint32_t)w * 3 + (4 - (w * 3) % 4) % 4, size = 54 + row * h;
    uint8_t hd[54] = { 'B', 'M' };
    memcpy(hd + 2, &size, 4);
    hd[10] = 54; hd[14] = 40;
    memcpy(hd + 18, &w, 4); memcpy(hd + 22, &h, 4);
    hd[26] = 1; hd[28] = 24;
    fwrite(hd, 1, 54, f);
    uint8_t *line = calloc(1, row);
    for (int y = 0; y < h; y++) {     /* BMP rows bottom up = GL's order */
        for (int x = 0; x < w; x++) {
            const uint8_t *p = px + 4 * ((size_t)y * w + x);
            line[3 * x] = p[2]; line[3 * x + 1] = p[1]; line[3 * x + 2] = p[0];
        }
        fwrite(line, 1, row, f);
    }
    free(line);
    fclose(f);
    free(px);
}

/* Draw texture i at 1:1 in the corner, read it back, compare with the CPU decode. Returns the
   largest channel difference (alpha only where the format has alpha). */
static int check_one(int i, int fb_w, int fb_h)
{
    const XbTexture *t = &gal.tex[i];
    int w = t->w < 256 ? t->w : 256, h = t->h < 256 ? t->h : 256;   /* a corner of big ones */
    gfx_gl_begin_frame(fb_w, fb_h, 0, 0, 0);
    gfx_gl_set_2d(fb_w, fb_h, fb_w, fb_h);
    glViewport(0, 0, fb_w, fb_h);
    glDisable(GL_BLEND);
    quad(gal.gl[i], 0, 0, (float)t->w, (float)t->h);
    uint8_t *got = malloc((size_t)w * h * 4), *exp = malloc((size_t)t->w * t->h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, fb_h - h, w, h, GL_RGBA, GL_UNSIGNED_BYTE, got);
    xbtex_decode_rgba(t, 0, exp);
    int worst = 0;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *g = got + 4 * ((size_t)(h - 1 - y) * w + x), *e = exp + 4 * ((size_t)y * t->w + x);
            for (int c = 0; c < 4; c++) {
                int d = abs(g[c] - e[c]);
                if (d > worst) worst = d;
            }
        }
    free(got);
    free(exp);
    return worst;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: tex_view <bundle> [--check | --shot <file.bmp>]\n"); return 2; }
    int check = argc > 2 && !strcmp(argv[2], "--check");
    const char *shot = argc > 3 && !strcmp(argv[2], "--shot") ? argv[3] : NULL;
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "no %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)size);
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) return 1;
    fclose(f);
    if (plat_video_init("LOTR - Xbox textures", 960, 544) != 0) return 1;
    plat_log(PLAT_LOG_INFO, "OpenGL: %s; S3TC %s", gfx_gl_describe(), gfx_gl_has_s3tc() ? "yes" : "no");
    if (tex_gallery_load(&gal, buf, (size_t)size) != 0) { fprintf(stderr, "no textures\n"); return 1; }
    GLenum err = gal.error_tex < 0 ? GL_NO_ERROR : gal.gl_error;
    plat_log(PLAT_LOG_INFO, "%d textures uploaded (%d compressed) in %.2f s, GL error 0x%x (texture %d)",
             gal.count, gal.compressed, gal.upload_s, err, gal.error_tex);
    int ntex = gal.count;
    int w, h;
    plat_video_drawable_size(&w, &h);
    if (check) {
        int bad = 0, worst_all = 0;
        for (int i = 0; i < ntex; i++) {
            int worst = check_one(i, w, h);
            if (worst > worst_all) worst_all = worst;
            /* DXT decoders differ in rounding of the 1/3 and 2/3 colours */
            if (worst > (xbtex_is_dxt(gal.tex[i].format) ? 8 : 0)) {
                if (bad++ < 10)
                    printf("texture %d (%dx%d %s): differs by up to %d\n", i, gal.tex[i].w, gal.tex[i].h,
                           xbtex_format_name(gal.tex[i].format), worst);
            }
        }
        printf("%d textures drawn and read back: %d differ (largest difference %d of 255; DXT rounding allowed 8)\n",
               ntex, bad, worst_all);
        printf("tex_view check: %s\n", bad || err ? "FAILED" : "passed");
        plat_video_shutdown();
        return bad || err ? 1 : 0;
    }
    int page = 0, pages = gal.pages;
    PlatInput in = { 0 };
    int was_l = 0, was_r = 0;
    for (;;) {
        plat_poll_input(&in);
        if (in.quit) break;
        if (in.right && !was_r && page + 1 < pages) page++;
        if (in.left && !was_l && page > 0) page--;
        was_l = in.left; was_r = in.right;
        plat_video_drawable_size(&w, &h);
        tex_gallery_draw(&gal, page, w, h);
        if (shot) { save_bmp(shot, w, h); break; }
        plat_video_present();
    }
    plat_video_shutdown();
    return 0;
}
