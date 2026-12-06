/* Animated characters on the GPU (PC OpenGL and vitaGL, the same code): an Xbox model's parts
 * (xbox_chars.h) uploaded unchanged (48-byte vertices), skinned in the vertex shader with the
 * vertex's two bones (register = 3 x palette slot, as the game's own vertex shaders 12-29 index
 * their constants), the bone matrices from xbanim_skin.
 *
 * Lighting: the game's figure lighting (0x2D840 filling vertex shader 12's constants; decoded
 * 2026-11-21, docs/character-rendering.md): four directional lights + ambient, per vertex,
 *   light = min(ambient + sum_i max(N . dir_i, 0) x colour_i, 1)
 * with light 1 = the level's sun (world header +0xe0 direction as stored, +0xd0 colour),
 * light 2 = a fill light: the sun's direction turned 150 degrees about the vertical (matrix
 * 0x201230), 0.4 x the sun's colour; ambient = header +0xf0; lights 3 and 4 = the two nearest
 * point lights (torches; not drawn yet: no light list). The character's tint (+0x574) is 1.
 *
 * Shine (vertex shader 18's pass; decoded 2026-11-25, docs/character-rendering.md): with
 * L = normalize(25 sun.x, 25 sun.y, H) (H = the level's specular block +0x64, else 30),
 * V = minus the camera's viewing direction, R = 2 (N.L) N - L:
 *   shine = (R.V x clamp(3 N.L, 0, 1))^power x brightness x colour      (model header +0x18..)
 * added to the lit texture as 2 x shine x the gloss mask's alpha (pixel shader 21; the actor's
 * +0x50 texture, A8 - the game's character list 0x52090 pairs colour texture and gloss mask).
 * Characters without a gloss mask get no shine. */
#ifndef LOTR_CHARS_GL_H
#define LOTR_CHARS_GL_H

#include "xbox_chars.h"
#include "xbox_world.h"

typedef struct {
    unsigned program;
    int u_mvp, u_bones, u_tex, u_sun_dir, u_sun_col, u_ambient, u_fill_dir, u_pl_dir[2], u_pl_col[2];
    int u_model, u_fog, u_fogcol, u_eye;   /* fog_gl.h */
    int u_clipz;
    int u_spec_dir, u_view_dir, u_spec_col, u_spec_pow, u_gloss, u_fade;
    unsigned vbo[16], ibo[16];      /* per part */
    int holes;                      /* the colour texture is see-through in places (Treebeard, the elves): its soft edges blended */
    unsigned tex[2];                /* colour texture (every part), gloss mask (A8; 0 = none) */
    unsigned grey, black;
    unsigned shimmer_tex, shimmer_program;   /* char_gl_shimmer */
    const XbModel *model;
    const XbAnimSet *set;
    float (*skin)[16];              /* per bone, this frame */
    float sun_dir[3], sun_col[3], ambient[3], fill_dir[3];
    float spec_dir[3], view_dir[3], spec_col[3], spec_bright, spec_power;
    /* how much light the shadows keep (shadow_gl_darken): the level's specular block (+0x64)
       field +4 x 2 / 255, or 45 x 2 / 255 without one (0x515A0 -> 0x2FFD0) */
    float shadow_keep;
    float light_pos[3];             /* where the shine light stands from a character, in the world (shadows) */
    /* CPU skinning (chars_gl_cpu_skin): the skinned vertices of a part, 12 floats each, sent to
       its own stream buffer every frame */
    float *cpu_verts;
    int cpu_cap;                    /* vertices cpu_verts holds */
    unsigned svbo[16];              /* per part */
    /* SKIN_SPLIT: a part with more than CHAR_SPLIT_SLOTS palette entries drawn as pieces (triangle
       lists), each with its own palette of at most CHAR_SPLIT_SLOTS (0 pieces: the part as it is) */
    struct CharPiece *piece[16];
    int npiece[16];
} CharGL;

#define CHAR_SPLIT_SLOTS 32         /* 96 table rows: what the real Vita's GPU takes (129 did not) */
struct CharPiece {
    unsigned vbo, ibo;
    uint32_t ni;                    /* indices (a triangle list) */
    int slots;
    uint8_t slot_bone[CHAR_SPLIT_SLOTS];
};

/* How the characters are skinned. SKIN_GPU: in the vertex shader, the default on both platforms
   (the real Vita drew spikes until the shader floored the register before int(): its GPU rounds
   int() to the nearest even number, so every odd register read the next row; 44 fps in 00ISUL1
   against 30.5 with SKIN_GPU96 and four cores). SKIN_CPU: on the CPU into a stream buffer per
   part; SKIN_CLIENT: on the CPU, the vertices handed over from memory (no buffer per part);
   SKIN_GPU96: the shader with a smaller table ("gpu<rows>"; a bigger palette on the CPU);
   SKIN_SPLIT: the bigger palettes split at load into pieces of at most 32 entries ("split<n>"), all
   on the GPU - right on the PC, but spikes on the real Vita even with 8-entry pieces (see
   docs/vita-testing.md). Picked by the Vita's
   ux0:data/lotr/skin.txt or the PC's LOTR_SKIN; chars_gl_skin_us adds up the skinning's
   microseconds (the FPS lines). */
enum { SKIN_GPU = 0, SKIN_CPU = 1, SKIN_CLIENT = 2, SKIN_GPU96 = 3, SKIN_SPLIT = 4 };
extern int chars_gl_skin_mode;
extern uint64_t chars_gl_skin_us;
extern uint64_t chars_gl_pose_us;   /* the same for the posing (xbanim_skin: the bones' matrices) */
extern int chars_gl_split_slots;   /* SKIN_SPLIT: a piece's palette ("split<n>") */
extern int chars_gl_gpu_rows;   /* SKIN_GPU96: the shader table's rows ("gpu<rows>") */
void chars_gl_skin_decide(void);
const char *chars_gl_skin_mode_name(void);

/* bundle: the loaded bundle (for the model's textures, tag 300 by hash). 0 = ok. */
int  char_gl_init(CharGL *g, const XbChars *c, int model, const uint8_t *bundle, size_t size);
/* Pose with animation a (NULL = bind pose) at tick, draw with a view-projection and a model
   matrix (column-major). */
void char_gl_draw(CharGL *g, const XbAnim *a, float tick, const float view_proj[16], const float model[16]);
/* The same with animation b (at tick_b) blended in by w (0 .. 1; the figure's blend). */
void char_gl_draw_blend(CharGL *g, const XbAnim *a, float tick, const XbAnim *b, float tick_b, float w,
                        const float view_proj[16], const float model[16]);
/* For the figures of a level, which the game moves by their root bone: the pose without the root's
   translation (as in the menus, whose heroes are put back at their place every frame, 0x25dc0), b blended in by w when b is not NULL, drawn n
   times, at each model matrix - n 1 for a character; more for the instanced crowds, whose
   copies all show their group's one pose (the Xbox's 0x50fc0 draws the group's figure once each). The skinning (and the bone table) is done once. */
void char_gl_draw_many(CharGL *g, const XbAnim *a, float tick, const XbAnim *b, float tick_b, float w,
                       const float view_proj[16], const float (*models)[16], int n);
/* how solid the next ones are drawn (1 solid; below: blended) */
extern float char_gl_alpha;
/* the light of the ground under the next ones (the tint +0x574: the sun, the fill light, the ambient light and the shine
   times it; the point lights not) */
extern float char_gl_tint[3];
/* The pose given (skin: the set's bones, worked out elsewhere: xbanim_skin_blend), drawn n times. */
void char_gl_draw_skin(CharGL *g, const float (*skin)[16], const float view_proj[16], const float (*models)[16], int n);
/* A character that shimmers (Frodo with the Ring on: actorShimmer, ToggleShimmer) is not drawn but for a shine of
   its own, added to the picture: the shimmer picture (the actor record's third texture, +0x2c) loaded (0 = ok), and
   the character drawn so, after everything solid. */
int  char_gl_shimmer(CharGL *g, const uint8_t *bundle, size_t size, uint32_t hash);
void char_gl_draw_shimmer(CharGL *g, const float (*skin)[16], const float view_proj[16], const float model[16]);
/* The colour texture: the bundle's tag-300 texture with that name hash (kept as it was when there
   is none). For models no character record names (the crowds': their record names it). */
void char_gl_texture(CharGL *g, const uint8_t *bundle, size_t size, uint32_t hash);
/* Light the character with a level's sun and ambient (world header +0xd0 / +0xe0 / +0xf0);
   without it a neutral light from the upper front is used. */
void char_gl_level_light(CharGL *g, const XbWorld *w);
/* 1: fog the characters with the level's fog (fog_gl, as world_gl_render set it this frame);
   0 (default): no fog - for viewers that draw characters without a level */
extern int char_gl_fog;
/* what lies lower than this is left out (the lake's mirror images: only what is above the water; -3e38: all) */
extern float char_gl_clip_z;
/* The camera's viewing direction (unit; for the shine). Default: looking along +Y. */
void char_gl_sun(CharGL *g, const float dir[3]);             /* the light from there (a unit vector), its fill light and its shine too */
void char_gl_view(CharGL *g, const float fwd[3]);
void char_gl_free(CharGL *g);

#endif
