/* Particle effects running (no GL): one effect instance = its emitters' particles, with the
 * rules the formats session decoded and tools/formats/pfxsim.py implements (docs/formats.md
 * section 3d):
 *   emit:  rate x accumulated time new particles a frame, at most max particles; fountain /
 *          fountain-quad: position and velocity uniform in their boxes; no-pos: velocity only;
 *          no-pos-vel: neither; ellipsoid: radius / yaw / pitch (degrees) in spherical
 *          coordinates around a centre, velocity in its box;
 *   particle: colour a random mix of start and end colour, size and lifetime random in range,
 *          a random frame of the emitter's frames;
 *   tick:  tickGeneral* ramps (fade in until alpha_in_end, out after alpha_out_start, grow until
 *          size_in_end, shrink after size_out_start, as fractions of the life); tickGeneralGravity
 *          v += v x drag x dt + random acceleration x dt; ...ZGrav v.z += gravity_z x dt;
 *          tickGravityQuad v += gravity x dt; then p += v x dt;
 *   kill:  age > lifetime, killAge age > max age, killAlpha alpha < min alpha.
 * Like pfxsim: the emitter stands still (positions relative to the instance's origin), no wind;
 * trails, lightning, circles, line sequences and mesh particles are not run yet, and the
 * free-turning cards (fountain-quad) are drawn as camera-facing billboards. */
#ifndef LOTR_PFX_H
#define LOTR_PFX_H

#include "xbox_pfx.h"

typedef struct {
    float p[3], v[3], col[4], a0, a, size0, size, age, life;
    uint32_t frame;
} PfxParticle;

typedef struct {
    const XbPfxEmitter *em;
    float acc;
    PfxParticle *part;
    int count, cap;
} PfxEmitterState;

typedef struct {
    const XbPfx *pfx;
    const XbPfxEffect *effect;
    PfxEmitterState em[8];
    int emitters;
    uint32_t rng;
    float origin[3];
} PfxInstance;

/* 0 = ok; -1 = no such effect. */
int  pfx_start(PfxInstance *in, const XbPfx *p, uint32_t effect_id, const float origin[3], uint32_t seed);
void pfx_tick(PfxInstance *in, float dt);
void pfx_stop(PfxInstance *in);
int  pfx_count(const PfxInstance *in);
/* emitters this simulation runs (the others stay empty) */
int  pfx_emitter_supported(const XbPfxEmitter *em);

#endif
