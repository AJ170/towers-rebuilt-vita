/* Placed scenery (xbox_props.h) on the GPU, PC OpenGL and vitaGL with the same code: each prop
 * model uploaded once (its parts' vertices unchanged, 32 bytes: position, normal, UV), each
 * placement drawn with its model matrix. Props carry no baked light (the game lights them at run
 * time, ClStaticPropData::SetupLights); until that code is ported they get
 * texture x (ambient + sun colour x max(N . sun direction, 0)) from the world header (+0xd0 sun
 * colour, +0xe0 sun direction, +0xf0 ambient). */
#ifndef LOTR_PROPS_GL_H
#define LOTR_PROPS_GL_H

#include "xbox_props.h"
#include "xbox_world.h"

typedef struct {
    const XbProps *props;
    unsigned program;
    struct PropsGLPlaces {          /* the uniforms: fog_gl.h; pl, plc: light_gl.h, two point lights; tint: colour x alpha */
        int mvp, model, tex, sun_dir, sun_col, ambient, alpha, fog, fogcol, eye, pl, plc, tint;
    } u, gu;
    unsigned gloss_program;         /* with a shine (gu); 0: none */
    int gu_gloss, gu_half;
    unsigned *vbo, *ibo;            /* per prop */
    float *radius, max_radius;      /* per prop: how far its vertices reach from its origin */
    unsigned *part_first;           /* per part: first index in its prop's index buffer */
    unsigned *tex;                  /* per texture (tag 300) */
    unsigned char *cutout;          /* per texture: format with alpha bits */
    unsigned white;
    float sun_dir[3], sun_col[3], ambient[3];
    int draws;                      /* last frame */
    /* the running game's say over each placement (NULL: all drawn where the level file puts
       them): 0 = not drawn (hidden by the game); otherwise drawn with model (column-major), which
       it may change (a prop the game moves); the ground's light on it goes in props_gl_ground, what
       all its light is multiplied with in whole (1, 1, 1 as it comes) */
    int (*placed_hook)(void *ctx, int placed, float model[16], float whole[3]);
    void *hook_ctx;
} PropsGL;

int  props_gl_init(PropsGL *g, const XbProps *p, const XbWorld *w);   /* w: for the light (may be NULL) */
void props_gl_draw(PropsGL *g, const float view_proj[16]);
/* Upload texture t (index into the props' textures) too: init uploads only the placed props'
   (a prop drawn with props_gl_draw_one by another texture, e.g. a game object's). */
void props_gl_add_texture(PropsGL *g, int t);
/* One prop with its own model matrix (column-major), texture (index, -1 none) and colour x
   alpha (blended when alpha < 1) - e.g. a mesh particle. */
void props_gl_draw_one(PropsGL *g, int prop, int texture, const float model[16], const float rgba[4],
                       const float view_proj[16]);
/* The same with a GL texture of the caller's (0: plain), cut out where its alpha is low. */
void props_gl_draw_tex(PropsGL *g, int prop, unsigned tex, const float model[16], const float rgba[4],
                       const float view_proj[16]);
/* Only part n of it (the pieces of a broken one, each with its own matrix). */
void props_gl_draw_part(PropsGL *g, int prop, int part, int texture, const float model[16], const float rgba[4],
                        const float view_proj[16]);
/* What the sun and the ambient light are multiplied with in the next draws (the ground's colour under the prop); set back
   to 1, 1, 1 by who sets it. */
extern float props_gl_ground[3];
/* 1: the next props_gl_draw_one gets no light from torches and fires: the game leaves out whatever is attached to something,
   a sword in a hand (0x503d0: object +0x11c). Set back to 0 by who sets it. */
extern int props_gl_attached;
/* The second picture (a texture index) whose alpha says where the next props_gl_draw_one shines; -1 none. After
   props_gl_gloss_ready. */
extern int props_gl_gloss;
void props_gl_gloss_ready(PropsGL *g);
void props_gl_free(PropsGL *g);

#endif
