/* Particle effects of an Xbox bundle (tag 700, "arxb" version 13), as the formats session decoded
 * them (docs/formats.md section 3d, tools/formats/pfx.py): effects -> up to 8 emitters ->
 * function blocks (emit, tick, second tick, kill) + settings; the frame textures ("ptex": one
 * Xbox texture per frame the effects use, header +0x44 = the frame number).
 * ClPfxMachine::initialize 0x22bd80. */
#ifndef LOTR_XBOX_PFX_H
#define LOTR_XBOX_PFX_H

#include "xbox_texture.h"

#include <stddef.h>
#include <stdint.h>

/* function ids (ClPfxMachineFuncs::getFunction 0x1a6680) */
enum {
    PFX_EMIT_FOUNTAIN = 1000, PFX_EMIT_CIRCLE, PFX_EMIT_ELLIPSOID, PFX_EMIT_FOUNTAIN_TRAIL,
    PFX_EMIT_FOUNTAIN_GEOMETRY, PFX_EMIT_LIGHTNING, PFX_EMIT_LINE_SEQUENCE, PFX_EMIT_FOUNTAIN_QUAD,
    PFX_EMIT_FOUNTAIN_NOPOSVEL, PFX_EMIT_FOUNTAIN_NOPOS, PFX_EMIT_CIRCLE_QUAD,
    PFX_TICK_GRAVITY = 2000, PFX_TICK_SCALE, PFX_TICK_ALPHA, PFX_TICK_GENERAL, PFX_TICK_GRAVITY_TRAIL,
    PFX_TICK_GRAVITY_GEOMETRY, PFX_TICK_LIGHTNING, PFX_TICK_GRAVITY_QUAD, PFX_TICK_GRAVITY_NOCHANGE,
    PFX_TICK_GRAVITY_ZGRAV, PFX_TICK_GENERAL_GRAVITY, PFX_TICK_GENERAL_GRAVITY_NOCHANGE,
    PFX_TICK_GENERAL_GRAVITY_ZGRAV,
    PFX_KILL_AGE = 3000, PFX_KILL_ALPHA, PFX_KILL_SCALE
};

typedef struct {
    int id;                         /* 0 = none */
    const uint8_t *block;           /* {u16 id, u16, u32, parameters at +8} */
    const uint8_t *end;             /* the end of the asset (parameter reads stop there) */
} XbPfxFunc;

typedef struct {
    uint8_t colour_start[4], colour_end[4];   /* RGBA */
    float size[2], lifetime[2];     /* min, max */
    int rate, max_particles;
    int blend;                      /* render byte high nibble: 0 alpha, 1 additive, 2 subtract */
    int props;                      /* low nibble 2: the emitter draws props */
    int flags, frame_flags, frame_count;
    uint32_t frames[8];
} XbPfxSettings;

typedef struct {
    int slot;
    XbPfxFunc emit, tick, extra, kill;
    XbPfxSettings s;
} XbPfxEmitter;

typedef struct {
    uint32_t id;                    /* the number generateParticle is called with */
    int first, count;               /* emitters */
} XbPfxEffect;

typedef struct {
    const uint8_t *data;
    size_t size;
    XbPfxEffect *effect;   int effect_count;
    XbPfxEmitter *emitter; int emitter_count;
    XbTexture *frame_tex;  uint32_t *frame_id; int frame_count;   /* "ptex" */
    int prop_count;
} XbPfx;

/* Find tag 700 in a loaded bundle and read it. 0 = ok (xbpfx_free). */
int  xbpfx_load_bundle(XbPfx *p, const uint8_t *bundle, size_t size);
int  xbpfx_load(XbPfx *p, const uint8_t *asset, size_t size);
void xbpfx_free(XbPfx *p);
/* the effect with this id, NULL if none */
const XbPfxEffect *xbpfx_find(const XbPfx *p, uint32_t id);
/* a function's float parameter at block offset off (8 = the first) */
float xbpfx_param(const XbPfxFunc *f, int off);
/* the texture standing for frame number id, NULL if none */
const XbTexture *xbpfx_frame(const XbPfx *p, uint32_t id);
/* the function's name as pfx.py prints it */
const char *xbpfx_func_name(int id);

#endif
