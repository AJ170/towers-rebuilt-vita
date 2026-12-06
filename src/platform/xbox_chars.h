/* Xbox character models (" XBG   7", bundle tags 100 / 1050), skeletons and animations ("aniz"
 * v2, tags 150 / 1100, same layout on PS2 and Xbox), for the renderer. Formats decoded by the
 * formats session (docs/formats.md section 3b, tools/formats/chars.py and anims.py on branch
 * claude/formats-d30f07); this is the C reader the port runs, checked against those tools by
 * tests/chars_check.c.
 *
 * Model: +0xc vertex data offset, +0x2c part count, +0x30 part records {u32 vertex count, u32 0,
 * u32 runtime, 3 x u32 0, u32 index count, u32 index offset (from that field), u32 palette size n,
 * n x {u8 bone, u8 slot}} (4-byte aligned). Vertex = 48 bytes {float pos[3], normal[3], uv[2],
 * register0, weight0, register1, weight1} (register = 3 x palette slot). One u16 strip per part.
 * Skeleton "hier": +8 bone count, +0xc bone records (0x80 bytes: inverse bind, bind; row-major,
 * row vectors), +0x10 parent list (parent + 1). Animation "anim" v3: +8 end tick, +0x10 ticks per
 * second, +0x20 per-bone header table; bone header {u8 rotation keys, u8 translation keys, u16}
 * then 8-byte keys: rotation {u16 time | sign of x, y, z and w << 15, i16 x, y, z / 32768}, translation {u16
 * time, i16 x, y, z / 128}. Keys are changes from the bind pose:
 * skin(bone) = InvBind * (R(q), t) * Bind * skin(parent), row vectors.
 */
#ifndef LOTR_XBOX_CHARS_H
#define LOTR_XBOX_CHARS_H

#include <stddef.h>
#include <stdint.h>

#define XB_MAX_SLOTS 64

typedef struct {
    const uint8_t *vertices;        /* nv x 48 bytes */
    const uint8_t *indices;         /* ni x u16 strip, relative to the part's first vertex */
    uint32_t nv, ni;
    int slots;                      /* palette size */
    uint8_t slot_bone[XB_MAX_SLOTS];/* palette: slot -> bone (0xff = unused) */
} XbModelPart;

typedef struct {
    uint32_t hash;
    XbModelPart part[16];
    int parts;
    /* shine (specular) settings in the model header: +0x18 colour r, g, b and +0x24 brightness,
       +0x28 power (the figure code copies them into vertex-shader constants c20 / c21) */
    float spec_col[3], spec_bright, spec_power;
    /* shadow-volume mesh (model +0x5f8: {u32 nv, offset, u32 nt, offset, u32 ne, offset}; read by the
       figure's shadow code 0x2FA10..): vertices {float x, y, z, u32 bone} at +0x5fc + offset, triangles
       3 x u16 at +0x604 + offset, edges {u16 triangle 0, triangle 1, vertex 0, vertex 1} at +0x60c +
       offset. nv = 0: no shadow (44 of 677 models). */
    const uint8_t *shadow_verts, *shadow_tris, *shadow_edges;
    int shadow_nv, shadow_nt, shadow_ne;
} XbModel;

typedef struct {
    const uint8_t *header;          /* the bone's header in the animation (NULL = not animated) */
    int rot_keys, trans_keys;
} XbAnimBone;

typedef struct {
    uint32_t end, rate;             /* end tick, ticks per second */
    XbAnimBone *bone;               /* per bone */
} XbAnim;

typedef struct {
    uint32_t hash;
    int bones;
    float (*inv_bind)[16], (*bind)[16];   /* row-major, row vectors */
    int *parent;
    int slots;                      /* animation slots */
    XbAnim **anim;                  /* per slot, NULL = none */
} XbAnimSet;

int  xbmodel_load(XbModel *m, const uint8_t *asset, size_t size);
int  xbanimset_load(XbAnimSet *s, const uint8_t *asset, size_t size);
/* only its animations (a cinematic's sets, inside the cinematic: the skeleton is the character's own) */
int  xbanimset_load_anims(XbAnimSet *s, const uint8_t *asset, size_t size);
void xbanimset_free(XbAnimSet *s);

/* Per-bone skinning matrices (row-major 4x4, row vectors: v' = v * M) of animation a at a tick
   (a = NULL: bind pose). out: bones x 16 floats. */
/* The game never moves the root bone (0) by its translation keys when it poses a figure
   (ConfigureBoneJumpTable's last line, src/game/anim/bones.c): that movement is the figure's root motion
   and already in the character's position. 1: moved all the same (tests/chars_check, which
   compares with tools/formats/anims.py). */
extern int xbanim_root_moves;
void xbanim_skin(const XbAnimSet *s, const XbAnim *a, float tick, float (*out)[16]);
/* The same with animation b (at tick_b) blended in by w (0: all a, 1: all b; b NULL: a alone). */
void xbanim_skin_blend(const XbAnimSet *s, const XbAnim *a, float tick, const XbAnim *b, float tick_b,
                       float w, float (*out)[16]);
/* Rotation (x, y, z, w) and translation of one bone at a tick (the game's samplers). */
void xbanim_sample(const XbAnim *a, int bone, float tick, float q[4], float t[3]);

/* The characters of a bundle: models, animation sets, and which set / textures each model's
   actor record names (object tag 500: +0x44 model, +0x48 animation set, +0x4c / +0x50 textures). */
typedef struct {
    XbModel *model;      int models;
    XbAnimSet *set;      int sets;
    int *model_set;                 /* per model: index into set, -1 = none */
    uint32_t (*model_tex)[2];       /* per model: colour texture, gloss mask (A8; 0 = none) hashes */
    char (*model_name)[33];         /* per model: the first object record that uses it */
} XbChars;

int  xbchars_load_bundle(XbChars *c, const uint8_t *bundle, size_t size);
void xbchars_free(XbChars *c);

#endif
