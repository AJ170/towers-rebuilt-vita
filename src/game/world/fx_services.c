/* The effect services - see service.h.
 *
 * Replaces (Xbox): ClHeatHazeService 0xbf160 (+ CreateRequest 0xbf000), ClSparksService 0xbf260
 * (+ 0xbf1f0), ClLightGlowService 0xbf6a0 (+ 0xbf650); the services' constructors 0xbf050 /
 * 0xbf070 (slots 0x20 / 0x21).
 *
 * - HeatHaze (0x1f) and LightGlow (0x21): while the request lives (the usual die conditions)
 *   their data goes to the renderer every frame (hooks: the heat haze at the master's position,
 *   a light glow).
 * - Sparks (0x20): one shot after a short delay (1e-4 s). With an actor whose flags114 bit 4 is
 *   set: the spark goes where its weapon's blade (ClWeaponRecord MIN / MAX_EXTENTS along the
 *   weapon's Y, through the actor's world matrix) comes nearest to `pos`, with the record's
 *   block speed particle (block damage / projectile particle when the request's master locks on
 *   the player and the hero's damage kind is 1 / 2), block sound and falloff. Without one (only
 *   when both a particle and a sound are given) at `pos` itself. The request's particle / sound
 *   ids win when given; with a second sound one of the two (or three) is picked by rand. The
 *   sound plays at 0.75 with a random pitch.
 * Arithmetic as on the Xbox: the blade's ends by D3DXVec3TransformCoord (SSE: (x row0 + row3) +
 * y row1 + z row2), the lanes' differences / products / sums in x87 rounded to floats, the dots
 * SSE ((x x' + y y') + z z').
 */
#include "service.h"
#include "gamedb.h"
#include "gamedata.h"
#include "../fx/pfx.h"

#include <string.h>

Service fx_services[0x28];
FxHooks fx_hooks;

typedef double D;

#define SPARK_DELAY   1e-4f    /* 0x38d1b717 */
#define SPARK_VOLUME  0.75f
#define PITCH_SCALE   0.1f     /* the pitch: SfRandf x this - PITCH_OFFSET (0x18ac68 / 0x17429c) */
#define PITCH_OFFSET  0.05f

static void head(Request *r, int type)
{
    r->b0 = (uint8_t)(0x80 | type);
    r->b1 &= 0xF1;
}

Request *heat_haze_create(Obj *master, const uint32_t v[5])                 /* 0xbf000 */
{
    Request *r = service_new_request(&fx_services[SVC_HEAT_HAZE]);
    if (!r) return NULL;
    head(r, SVC_HEAT_HAZE);
    memcpy(r->u.heat_haze.v, v, sizeof r->u.heat_haze.v);
    r->master = master;
    return r;
}

Request *sparks_create(Obj *master, Obj *actor, const float pos[4], int32_t particle,
                       const int32_t sound[3])                               /* 0xbf1f0 */
{
    Request *r = service_new_request(&fx_services[SVC_SPARKS]);
    if (!r) return NULL;
    head(r, SVC_SPARKS);
    r->master = master;
    r->u.sparks.actor = actor;
    r->lifetime = SPARK_DELAY;
    memcpy(r->u.sparks.pos, pos, sizeof r->u.sparks.pos);
    r->u.sparks.particle = particle;
    memcpy(r->u.sparks.sound, sound, sizeof r->u.sparks.sound);
    return r;
}

Request *light_glow_create(Obj *master, const void *light, const uint32_t v[5], uint8_t flag)   /* 0xbf650 */
{
    Request *r = service_new_request(&fx_services[SVC_LIGHT_GLOW]);
    if (!r) return NULL;
    head(r, SVC_LIGHT_GLOW);
    r->master = master;
    r->u.light_glow.light = light;
    memcpy(r->u.light_glow.v, v, sizeof r->u.light_glow.v);
    r->u.light_glow.flag = flag;
    return r;
}

void heat_haze_handle(Service *s, Request *r)                                 /* 0xbf160 */
{
    (void)s;
    if (request_is_dead(r, services.dt)) return;
    if (fx_hooks.heat_haze && r->master) {
        float at[3] = { r->master->pos.x, r->master->pos.y, r->master->pos.z };
        fx_hooks.heat_haze(at, r->u.heat_haze.v);
    }
}

void light_glow_handle(Service *s, Request *r)                                /* 0xbf6a0 */
{
    (void)s;
    if (request_is_dead(r, services.dt)) return;
    if (fx_hooks.light_glow) fx_hooks.light_glow(r->u.light_glow.light, r->u.light_glow.v, r->u.light_glow.flag);
}

/* ---- Sparks ------------------------------------------------------------------------------ */

/* D3DXVec3TransformCoord (0x257b0 -> 0xff13d): row vector x the matrix, SSE lanes */
static void transform_coord(float out[4], const float v[4], const float m[4][4])
{
    float r[4];
    for (int k = 0; k < 4; k++) {
        volatile float a = v[0] * m[0][k];
        a = a + m[3][k];
        volatile float b = v[1] * m[1][k];
        a = a + b;
        volatile float c = v[2] * m[2][k];
        r[k] = a + c;
    }
    if (r[3] != 1.0f) {   /* (0xfef74; the actors' matrices have w = 1) */
        D inv = 1.0 / (D)r[3];
        for (int k = 0; k < 3; k++) r[k] = (float)((D)r[k] * inv);
    }
    out[0] = r[0]; out[1] = r[1]; out[2] = r[2]; out[3] = 1.0f;
}

static float dot3(const float a[4], const float b[4])    /* 0x1d800 */
{
    volatile float x = a[0] * b[0], y = a[1] * b[1], z = a[2] * b[2];
    volatile float s = x + y;
    return s + z;
}

void sparks_handle(Service *s, Request *r)                                    /* 0xbf260 */
{
    (void)s;
    D dt = services.dt;
    if (r->lifetime > 0.0f) {
        r->lifetime = (float)((D)r->lifetime - dt);
        return;
    }
    r->b0 |= 0x40;
    if (!r->master) return;
    Obj *a = r->u.sparks.actor;
    if (!(a && (a->flags114 & OBJ_IS_GAME))) {
        a = NULL;
        if (r->u.sparks.particle == -1 || r->u.sparks.sound[0] == -1) return;
    }
    float p[4];
    memcpy(p, r->u.sparks.pos, sizeof p);
    int32_t particle = 0, sound = 0;
    float falloff = -1.0f;
    if (a) {
        if (a->weapon_id == -1) return;
        const WeaponRecord *w = weapon_db_record(a->weapon_id);
        if (!w) return;                               /* (a NULL record crashes the Xbox) */
        float e0[4] = { 0.0f, w->min_extents, 0.0f, 1.0f }, e1[4] = { 0.0f, w->max_extents, 0.0f, 1.0f };
        float A[4], B[4], seg[4], d[4];
        transform_coord(A, e0, a->matrix);
        transform_coord(B, e1, a->matrix);
        for (int k = 0; k < 4; k++) seg[k] = (float)((D)B[k] - A[k]);
        for (int k = 0; k < 4; k++) d[k] = (float)((D)r->u.sparks.pos[k] - A[k]);
        float num = dot3(seg, d);
        D den = dot3(seg, seg);
        float t = den > 0.0 ? (float)((D)num / den) : 0.0f;
        for (int k = 0; k < 4; k++) {
            float st = (float)((D)t * seg[k]);
            p[k] = (float)((D)st + A[k]);
        }
        if (t < 0.0f) memcpy(p, A, sizeof p);
        if (t > 1.0f) memcpy(p, B, sizeof p);
        particle = w->block_speed_particle;
        Obj *m = r->master;
        if ((m->flags114 & OBJ_IS_ACTOR) && m->lock_target == world.player) {
            const PlayerStats *ps = gcfg_stats(gcfg_hero());
            if (ps->damage_kind == 1) particle = w->block_damage_particle;
            else if (ps->damage_kind == 2) particle = w->block_projectile_particle;
        }
        sound = w->block_sound;
        falloff = w->block_sound_falloff;
    }
    if (r->u.sparks.particle > -1) particle = r->u.sparks.particle;
    if (fx_hooks.particle) {
        fx_hooks.particle(particle, p);
    } else {
        static const float rot[3] = { 0.0f, 0.0f, 0.0f };
        pfx_generate(particle, p, rot, -1.0f);
    }
    const int32_t *snd = r->u.sparks.sound;
    if (snd[0] > -1) {
        sound = snd[0];
        if (snd[1] > -1) {
            int k = fx_hooks.rand ? fx_hooks.rand() : 0;
            k = snd[2] == -1 ? k % 2 : k % 3;
            if (k == 1) sound = snd[1];
            else if (k == 2) sound = snd[2];
        }
    }
    float pitch = (float)(pfx_rand() * (D)PITCH_SCALE - (D)PITCH_OFFSET);
    if (fx_hooks.play_sfx) fx_hooks.play_sfx(sound, SPARK_VOLUME, pitch, p, falloff);
}

void fx_services_register(void)
{
    static const struct { int slot; void (*h)(Service *, Request *); const char *name; } S[] = {
        { SVC_HEAT_HAZE, heat_haze_handle, "ClHeatHazeService" },
        { SVC_SPARKS, sparks_handle, "ClSparksService" },
        { SVC_LIGHT_GLOW, light_glow_handle, "ClLightGlowService" },
    };
    for (unsigned i = 0; i < sizeof S / sizeof *S; i++) {
        fx_services[S[i].slot] = (Service){ .handle = S[i].h, .name = S[i].name };
        services.services[S[i].slot] = &fx_services[S[i].slot];
    }
}
