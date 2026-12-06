/* Xbox texture gallery shared by tests/tex_view.c (PC) and tests/vita/vita_test.c: the textures
   of a bundle uploaded with gfx_gl_texture_xbox and drawn as pages of thumbnails. */
#ifndef LOTR_TEX_GALLERY_H
#define LOTR_TEX_GALLERY_H

#include "xbox_texture.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int count, compressed, pages;
    XbTexture *tex;           /* count of them (they point into the bundle's buffer) */
    unsigned *gl;             /* GL textures */
    double upload_s;
    unsigned gl_error;        /* first GL error during the uploads (errors before them cleared) */
    int error_tex;            /* the texture it came from, -1 = none */
} TexGallery;

/* List and upload every texture of a loaded bundle (the buffer must stay alive). 0 = ok. */
int  tex_gallery_load(TexGallery *g, const uint8_t *bundle, size_t size);
void tex_gallery_draw(const TexGallery *g, int page, int fb_w, int fb_h);
void tex_gallery_free(TexGallery *g);

#endif
