/* The Xbox level geometry ("XBWB" world asset, bundle tag 0) for the renderer.
 * Format as decoded by the formats session (docs/formats.md section 3, tools/formats/world.py on
 * branch claude/formats-d30f07); this is the C reader the port runs, checked against that tool
 * by tests/world_geom_check.c.
 *
 * Header: +0x10 sector count, +0x18 texture count, +0x30 sector table, +0x40 GPU resource table
 * {texture count, ?, vertex buffer count, index buffer count, texture headers, ?, vertex buffer
 * table, index buffer table, data base, ?}, +0x84 vertex count, +0x88 triangle count.
 * Sector: name[16], ..., +0x40 root node. Node (0x50 bytes): +0x20 children[8], +0x44 child
 * count, +0x48 draw data (leaves). Draw data: +0x20 vertex count, +0x24 triangle count, +0x30
 * "XBDD", +0x34 n, then n x 36-byte batches {i32 texture (bit 31 a flag), i32 light map or -1,
 * i32 texture, i32 -1, u32 render flags, u16 first vertex, u16 vertex count, u32 first index,
 * u32 index count, u32 0}.
 * One vertex buffer and one index buffer per texture; vertex = 32 bytes {float x, y, z; u32
 * colour (B, G, R, A bytes); float u, v; float u2, v2 (light map)}; 16-bit indices into the
 * texture's buffer; every batch is a triangle strip (strips joined by repeated indices).
 * World coordinates: Z up.
 */
#ifndef LOTR_XBOX_WORLD_H
#define LOTR_XBOX_WORLD_H

#include <stddef.h>
#include <stdint.h>

#include "xbox_texture.h"

typedef struct {
    int texture, lightmap;          /* lightmap -1 = lit by the vertex colours */
    int shade;                      /* the picture swaying over the ground (xbworld_shade_at), -1 none */
    uint32_t flags;                 /* render flags: bit 0 wrap U, bit 1 wrap V (else clamp), bit 2 two-sided */
    uint16_t first_vertex, vertex_count;
    uint32_t first_index, index_count;
    int leaf;                       /* index into XbWorld.leaves */
    int blended;                    /* texture word bit 31: drawn see-through after the solid ones
                                       (0x47170 -> 0x47E10; only 21ORTH1 has them) */
} XbBatch;

typedef struct {
    float min[3], max[3];           /* the leaf node's bounding box */
    int first_batch, batch_count;
    uint32_t header_vertices, header_triangles;
    int sector;                     /* the sector whose node tree holds it (ShowSector) */
} XbLeaf;

/* Water patch (leaf list 1, 0x74-byte records): a parallelogram origin, +edge1, +edge2, and
   its own mesh: a triangle strip of `nverts` vertices of 24 bytes at file offset `verts`
   (x y z, u v, wave number 0..31; the record's +0x1c count and +0x34 offset into the block at
   resource table +0x14 - the game draws these, 0x49810 / 0x49640 / 0x49fd0). */
typedef struct {
    int texture, texture2, kind, speed;  /* kind 2 = "procedural" (world-space UVs, no scroll) */
    float rgb[3], alpha;
    float uv_scale;                      /* +0xc: world.py's "uv scale"; the game's vertex shaders use it
                                            as the wave height (c102.z): z + it x wave(vertex) */
    float rotation_deg;
    float origin[3], edge1[3], edge2[3];
    int leaf;
    int nverts;                          /* 0 = no mesh (use the parallelogram) */
    uint32_t verts;
    /* the raw bytes the game's drawing uses (rgb / alpha above are world.py's reading):
       +0x18 colour (0x49810: byte 0 = red, 1 = green, 2 = blue, each / 128 x the sun colour),
       +0x8 byte 0 = alpha / 128, +0xa (16 bits) = the reflections' alpha / 256 (0x49fd0) */
    uint32_t colour_raw;
    int alpha_byte, refl_alpha_word;
    int alpha2_byte;                     /* +0x9: the second texture's alpha / 128 (0x49d60) */
} XbWater;

/* Plant (leaf list 3, 0xd0-byte records): a textured quad, corners in strip order */
typedef struct {
    int texture, kind;
    float pos[4][3], uv[4][2], rgba[4][4];
    int leaf;
} XbPlant;

/* Cloud layer (header +0x58) */
typedef struct {
    float tile_u, tile_v, height, size, speed, direction_deg;
    uint32_t texture;               /* texture header offset in the world asset */
} XbCloud;

/* Fog (header +0x50, 16 bytes; read by the world loader 0x437B5): u32 (low 16 bits: function,
   0 linear, 1 / 2 exponential; bit 17: a flag), float density, float start, R, G, B bytes */
typedef struct {
    int present, func, flag;
    float density, start;
    uint8_t rgb[3];
} XbFog;

/* Rain / snow (header +0x54; formats session, docs/formats.md "Rain and snow"): the impact-height
   grid where falling drops stop (nx x ny i16 heights x 12, index iy + ix x ny) */
typedef struct {
    int present;                    /* 0 = no weather in this level */
    int nx, ny, type;               /* type 0 rain, 1 snow */
    float cells_per_unit, top, x0, y0;
    const uint8_t *heights;         /* nx x ny little-endian i16 */
    uint32_t snow_texture, flake_texture;   /* numbers in the world's texture list (xbworld_texture) */
} XbRain;

typedef struct {
    const uint8_t *data;            /* the world asset (stays owned by the caller) */
    size_t size;
    int sectors, textures;          /* textures: the world's texture list (surfaces + light maps) */
    uint32_t header_vertices, header_triangles;
    int vertex_buffers, index_buffers;
    const uint8_t *base;            /* the GPU data block */
    XbBatch *batch;  int batch_count;
    XbLeaf *leaf;    int leaf_count;
    float min[3], max[3];           /* bounds of every vertex drawn */
    XbWater *water;  int water_count;
    XbPlant *plant;  int plant_count;
    uint32_t header_water, header_plants;   /* header +0x90 / +0x98 */
    uint32_t sky[12]; int sky_count;        /* sky box texture header offsets (0 = none); 6 or 12 */
    XbCloud cloud[8]; int cloud_count;
    XbRain rain;
    XbFog fog;
    /* the "CameraStart" marker (header +0x3c list: name[16], box min, box max, 3 x 3 rows):
       box centre and the first row's direction; has_start = 0 when the level has none */
    int has_start;
    float start_pos[3], start_yaw;
} XbWorld;

/* Find the world asset in a loaded bundle and read it. 0 = ok (free with xbworld_free). */
int  xbworld_load_bundle(XbWorld *w, const uint8_t *bundle, size_t size);
int  xbworld_load(XbWorld *w, const uint8_t *asset, size_t size);
void xbworld_free(XbWorld *w);

/* A texture header elsewhere in the world asset (sky, clouds: data offset from the header). */
int xbworld_texture_at(const XbWorld *w, uint32_t header_offset, XbTexture *t);

/* Texture number i of the world's list (surface or light map). 0 = ok. */
/* The shade that sways over the ground (leaves in 13AMON1, clouds in 00ISUL1 and 16ROHAN3; 0x471F0): an 8-bit alpha picture
   laid over the level from above, the surface x 2 its alpha. At time t its coordinates are m[k][0] x + m[k][1] y + m[k][2]:
   turned and moved by four sines, the world's block at header +0x64. 0: the level has no such block. */
int xbworld_shade_matrix(const XbWorld *w, float t, float m[2][3]);
int xbworld_texture(const XbWorld *w, int i, XbTexture *t);

/* The vertex buffer / index buffer of texture i: data and size in bytes (NULL if none). */
const uint8_t *xbworld_vertices(const XbWorld *w, int tex, uint32_t *bytes);
const uint8_t *xbworld_indices(const XbWorld *w, int tex, uint32_t *bytes);

#endif
