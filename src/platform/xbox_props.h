/* Xbox static props ("prxb" v3, bundle tags 200 / 1200 / 1300) and the placed scenery (object
 * records of type 7 "propObj", tag 500), for the renderer. Formats decoded by the formats session
 * (docs/formats.md section 3c, tools/formats/props.py on branch claude/formats-d30f07); this is
 * the C reader the port runs, checked against that tool by tests/props_check.c.
 *
 * Prop: +0xc part count, +0x10 part record offsets, +0x11c GPU data block. Part record (0xec
 * bytes): +0xb4 vertex count, +0xb8 index count, +0xc0 vertex offset (in the data block),
 * +0xcc vertex bytes, +0xd4 index offset, +0xe0 index bytes. Vertex = 32 bytes {float pos[3],
 * normal[3], uv[2]}; one u16 triangle strip per part, relative to the part's first vertex.
 * propObj: +0x28 float position[3], +0x34 float rotation[3] (radians), +0x40 prop name hash,
 * +0x44 second prop, +0x50 texture name hash (a tag-300 texture asset).
 */
#ifndef LOTR_XBOX_PROPS_H
#define LOTR_XBOX_PROPS_H

#include <stddef.h>
#include <stdint.h>

#include "xbox_texture.h"

typedef struct {
    const uint8_t *vertices;        /* nv x 32 bytes */
    const uint8_t *indices;         /* ni x u16 */
    uint32_t nv, ni;
} XbPropPart;

typedef struct {
    uint32_t hash;                  /* the asset's name hash */
    int first_part, part_count;
    uint32_t vertices, indices;     /* totals */
} XbProp;

typedef struct {
    int prop;                       /* index into props */
    uint32_t prop_hash, texture_hash;
    int texture;                    /* index into textures, -1 = none */
    float pos[3], rot[3];
    char name[33];
} XbPlaced;

/* A glow object (object type 27; LightGlow's OnInit asks for a light glow at it with its first
   texture and its script table's size and perspectiveCorrect - Rohan 1's sun: 1 and 0). */
#define XBPROPS_GLOWS 8
typedef struct {
    char name[32];
    float pos[3];
    uint32_t texture_hash;
    int texture;                    /* index into textures, -1 none */
} XbGlowObj;

/* A heat haze object (object type 11 named ...heatHaze...): its position; the script's HeatHaze
   OnInit gives the size (baseWidth, topWidth, height, splitX, splitZ). */
#define XBPROPS_HAZES 24
typedef struct {
    char name[33];
    float pos[3];
} XbHazeObj;

typedef struct {
    XbProp *props;      int prop_count;
    XbPropPart *parts;  int part_count;
    XbPlaced *placed;   int placed_count;
    XbTexture *textures; uint32_t *texture_hash; int texture_count;   /* the tag-300 textures */
    int *prop_texture;  /* xbprops_load_pfx: per prop its texture (index into textures, -1 none) */
    XbGlowObj glows[XBPROPS_GLOWS]; int glow_count;
    XbHazeObj hazes[XBPROPS_HAZES]; int haze_count;
} XbProps;

/* Read every prop, the level's tag-300 textures and the placed props of a loaded bundle
   (the buffer must stay alive). 0 = ok (also when there are none). */
int  xbprops_load_bundle(XbProps *p, const uint8_t *bundle, size_t size);
void xbprops_free(XbProps *p);
/* The props a particle asset (tag 700, "arxb") carries for its mesh particles: +0x14 count,
   +0x18 table of {u32 hash, u32 prop offset, u32 texture offset} (offsets from the asset's
   start; docs/formats.md 3d; in these props the data block offset +0x11c counts from the asset's
   start too). props[i] = table entry i (the particles' prop number; an entry
   that does not read stays an empty prop), prop_texture[i] its texture. 0 = ok. */
int  xbprops_load_pfx(XbProps *p, const uint8_t *asset, size_t size);
int  xbprops_find(const XbProps *p, uint32_t hash);   /* prop index or -1 */

/* Model matrix (column-major) of a placed prop: translate(pos) * Rz * Ry * Rx (props.py). */
void xbprops_model_matrix(const XbPlaced *pl, float m[16]);

#endif
