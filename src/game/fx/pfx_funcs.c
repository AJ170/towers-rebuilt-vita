/* Particle effects: the emit / tick / kill functions (ClPfxMachineFuncs), Xbox build.
 *
 * Function blocks: {u16 id, u16, u32 (function pointer on the Xbox), parameters}; the
 * parameter offsets below are from the block start (docs/formats.md section 3d).
 *
 * Ported (PS2 / Xbox): emitFountain 0x1b1a40 / 0x30670, emitFountainNoPosVel 0x1b15d0 /
 * 0x30a30, emitFountainNoPos 0x1b0f90 / 0x30cc0, tickScale 0x1a8630 / 0x32f90, tickAlpha
 * 0x1a8550 / 0x33040, tickGeneral 0x1a83d0 / 0x330f0, tickGeneralGravity 0x1a7000 / 0x34050,
 * tickGeneralGravityNoChange 0x1a6d10 / 0x34600, tickGeneralGravityZGrav 0x1a6960 / 0x34910,
 * killAge 0x1a6910 / 0x34c70, killAlpha 0x1a68e0 / 0x34ca0, killScale 0x1a68b0 / 0x34cc0;
 * emitFountainQuad 0x1aa980 / 0x353f0, emitCircleQuad 0x1a90b0 / 0x359c0, tickGravityQuad
 * 0x1a7720 / 0x33e10, with their helpers: Euler angles -> matrix 0x30540 (and 0x25800 on the
 * identity), matrix x matrix 0xff246, matrix -> Euler angles 0x34ce0, the octant "atan2"
 * 0x189f0 and the CRT's asin 0xff698; SfRandf 0xf8980 (its double result),
 * ClWind::getWindVector 0x289a50 / 0x4ddc0 (hook).
 * emitFountainTrail 0x1ae790 / 0x31910 and tickGravityTrail 0x1a8180 / 0x33220 (a head with a
 * chain of points), emitFountainGeometry 0x1ad450 / 0x34d70 and tickGravityGeometry 0x1a7ee0 /
 * 0x33610 (props as particles).
 * emitEllipsoid 0x1af160 / 0x31500, emitLightning 0x1ac8a0 / 0x31d90 and tickLightning 0x1a78a0 /
 * 0x338c0 (a head with a chain of points from start to end, struck again every interval).
 * emitCircle 0x31040 (points on a turning circle) and emitLineSequence 0x32380 (points
 * stepping along a line, wrapping back to its start), Xbox.
 * tickGravity 0x32780, tickGravityNoChange 0x32b60 and tickGravityZGrav 0x32d60, Xbox (the
 * general gravity ticks without the colour / size ramps).
 * Unknown ids go to pfx_hook_func.
 *
 * sin / cos / atan2 / sqrt: the Xbox's fsincos / fpatan / fsqrt, which the recompiled build
 * (and this port) take from the C library in double precision; another libm (the Vita's)
 * can differ in the last bit of a double, which almost never survives the rounding to float.
 *
 * Each function follows the Xbox's x87 / SSE rounding step by step: `x87` values are the
 * ones the original keeps in registers, (float) casts are its stores.
 */
#include "pfx.h"

#include "world/machine.h"   /* sf_rand_seed: the one SfRandf seed (Xbox 0x1d80a0) */

#include <math.h>

typedef PFX_X87 x87;          /* (the Vita: pfx.h) */

#define K_RAND  4.65661287e-10f   /* 0x184bac: 2^-31 */
#define K_WIND  20.0f             /* 0x1709b0 */
#define K_2PI   6.28318548f       /* 0x1d9968 (start-up constant, 0x108840) */
#define K_DEG   0.0174532942f     /* 0x2a9678 = pi x (1 / 180) (start-up, 0x109c80) */
#define K_RAD   57.2957764f       /* 0x2a9664 = 180 / pi (start-up, 0x109ca0) */
#define K_MESH  2.0f            /* 0x1709b4: the half size a mesh particle counts with in the bounds */

double pfx_rand(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (double)(int32_t)(sf_rand_seed & 0x7FFFFFFFu) * (double)K_RAND;
}
#ifdef __vita__
float pfx_rand_single(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (float)(int32_t)(sf_rand_seed & 0x7FFFF000u) * K_RAND;
}
#define pfx_rand pfx_rand_single
#define sin sinf
#define cos cosf
#define atan2 atan2f
#define sqrt sqrtf
#endif

static float bp(const uint8_t *b, uint32_t o) { return pfx_f32(b, o); }   /* a block parameter */

/* vector x matrix with w = 1 (0x2f710 -> 0xff200: SSE, ((x r0 + y r1) + z r2) + r3) */
static void mat_point(const float m[4][4], const float v[4], float out[4])
{
    float x = v[0], y = v[1], z = v[2];
    for (int j = 0; j < 4; j++) {
        float a = x * m[0][j], b = y * m[1][j], c = z * m[2][j];
        float s = a + b;
        s = s + c;
        out[j] = s + m[3][j];
    }
}

/* ---- emitters ------------------------------------------------------------------------------- */

typedef struct EmitFrame {
    int n;                  /* particles this frame */
    float inv_rate;
    float cur[4], step[4];  /* where the next particle starts; the move per particle */
    float m[4][4];
    int no_rotate;
} EmitFrame;

/* the common head: emission count, the spread along the move, emitter space.
 * via_float: the count is truncated from a float (emitFountainNoPos) instead of the x87 value */
static int emit_begin(PfxPattern *p, float dt, int via_float, EmitFrame *f)
{
    const uint8_t *st = p->settings;
    if (p->stopped) return 0;
    uint16_t rate = pfx_u16(st, 0x18);
    if (!rate) return 0;
    x87 acc = (x87)dt + (x87)p->emit_acc;
    p->emit_acc = (float)acc;
    float rate_f = (float)rate;
    x87 want = (x87)rate_f * acc;
    int n = via_float ? (int)(float)want : (int)(int64_t)want;
    f->inv_rate = (float)(1.0 / (x87)rate_f);
    int live = p->count, max = pfx_u16(st, 0x1a);
    if (live + n > max) {
        n = max - live;
        p->emit_acc = (float)((x87)n * (x87)f->inv_rate);
    }
    f->n = n;
    for (int k = 0; k < 4; k++) f->cur[k] = p->pos[k];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) f->m[r][c] = p->matrix[r][c];
    if (n == 0) {
        f->step[0] = f->step[1] = f->step[2] = 0.0f;
        f->step[3] = 1.0f;
    } else {
        float d[4];
        for (int k = 0; k < 4; k++) d[k] = (float)((x87)p->pos[k] - (x87)p->prev_pos[k]);
        x87 inv = 1.0 / (x87)(float)n;
        for (int k = 0; k < 4; k++) f->step[k] = (float)(inv * (x87)d[k]);
    }
    if (pfx_u32(st, 0x1c) & PFX_F_LOCAL) {
        f->cur[0] = f->cur[1] = f->cur[2] = 0.0f;
        f->cur[3] = 1.0f;
        f->step[0] = f->step[1] = f->step[2] = 0.0f;
        f->step[3] = 1.0f;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) f->m[r][c] = r == c ? 1.0f : 0.0f;
    }
    f->no_rotate = (pfx_u32(st, 0x1c) & PFX_F_NO_ROTATE) != 0;
    return n > 0;
}

/* pos = cur + M x pos; then the next particle's start moves back along the step */
static void place(EmitFrame *f, PfxParticle *e)
{
    float t[4];
    mat_point(f->m, e->pos, t);
    for (int k = 0; k < 4; k++) e->pos[k] = (float)((x87)f->cur[k] + (x87)t[k]);
    for (int k = 0; k < 4; k++) f->cur[k] = (float)((x87)f->cur[k] - (x87)f->step[k]);
}

static void emit_fountain(PfxPattern *p, const uint8_t *b, float dt)   /* 1000 */
{
    EmitFrame f;
    if (!emit_begin(p, dt, 0, &f)) return;
    float dpx = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float dpy = (float)((x87)bp(b, 0x30) - (x87)bp(b, 0x24));
    float dpz = (float)((x87)bp(b, 0x34) - (x87)bp(b, 0x28));
    float dvx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float dvy = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float dvz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    for (int i = f.n; i > 0; i--) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        float rz = (float)(pfx_rand() * (x87)dpz);
        float ry = (float)(pfx_rand() * (x87)dpy);
        x87 rx = pfx_rand() * (x87)dpx;
        e->pos[0] = (float)((x87)bp(b, 0x20) + rx);
        e->pos[1] = (float)((x87)bp(b, 0x24) + (x87)ry);
        e->pos[2] = (float)((x87)bp(b, 0x28) + (x87)rz);
        e->pos[3] = 2.0f;
        place(&f, e);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        e->vel[0] = (float)((x87)bp(b, 0x08) + (x87)vx);
        e->vel[1] = (float)((x87)bp(b, 0x0c) + (x87)vy);
        e->vel[2] = (float)((x87)bp(b, 0x10) + (x87)vz);
        e->vel[3] = 2.0f;
        if (!f.no_rotate) {
            float t[4];
            mat_point(f.m, e->vel, t);
            for (int k = 0; k < 4; k++) e->vel[k] = t[k];
        }
    }
}

static void emit_fountain_noposvel(PfxPattern *p, const uint8_t *b, float dt)   /* 1008 */
{
    EmitFrame f;
    (void)b;
    if (!emit_begin(p, dt, 0, &f)) return;
    for (int i = f.n; i > 0; i--) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        e->pos[0] = e->pos[1] = e->pos[2] = 0.0f;
        e->pos[3] = 1.0f;
        place(&f, e);
        e->vel[0] = e->vel[1] = e->vel[2] = 0.0f;
        e->vel[3] = 1.0f;
        if (!f.no_rotate) {
            float t[4];
            mat_point(f.m, e->vel, t);
            for (int k = 0; k < 4; k++) e->vel[k] = t[k];
        }
    }
}

static void emit_fountain_nopos(PfxPattern *p, const uint8_t *b, float dt)   /* 1009 */
{
    EmitFrame f;
    if (!emit_begin(p, dt, 1, &f)) return;
    float dvx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float dvy = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float dvz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    for (int i = f.n; i > 0; i--) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        static const float origin[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        mat_point(f.m, origin, e->pos);
        for (int k = 0; k < 4; k++) e->pos[k] = (float)((x87)f.cur[k] + (x87)e->pos[k]);
        for (int k = 0; k < 4; k++) f.cur[k] = (float)((x87)f.cur[k] - (x87)f.step[k]);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        x87 vx = pfx_rand() * (x87)dvx;
        float v[4];
        v[0] = (float)((x87)bp(b, 0x08) + vx);
        v[3] = 2.0f;
        v[1] = (float)((x87)bp(b, 0x0c) + (x87)vy);
        v[2] = (float)((x87)bp(b, 0x10) + (x87)vz);
        if (!f.no_rotate) mat_point(f.m, v, e->vel);
        /* (with "velocity not turned" the Xbox leaves the velocity as the pool held it) */
    }
}

/* ---- quads (cards turned by their own angles; kill mode 4) ---------------------------------------- */

/* Euler angles (radians) -> rotation matrix (0x30540; x87 fsincos, the recomp's sin / cos) */
static void euler_matrix(float a, float b, float c, float m[4][4])
{
    float sa = (float)sin((x87)a), ca = (float)cos((x87)a);
    float sb = (float)sin((x87)b), cb = (float)cos((x87)b);
    float sc = (float)sin((x87)c), cc = (float)cos((x87)c);
    m[0][0] = (float)((x87)cc * cb);
    m[0][1] = (float)((x87)sc * cb);
    m[0][2] = -sb;
    m[0][3] = 0.0f;
    x87 x = (x87)cc * sb, y = (x87)sc * sb;
    m[1][0] = (float)((x87)sa * x - (x87)sc * ca);
    m[1][1] = (float)((x87)sa * y + (x87)cc * ca);
    m[1][2] = (float)((x87)cb * sa);
    m[1][3] = 0.0f;
    m[2][0] = (float)(x * ca + (x87)sc * sa);
    m[2][1] = (float)(y * ca - (x87)cc * sa);
    m[2][2] = (float)((x87)cb * ca);
    m[2][3] = 0.0f;
    m[3][0] = m[3][1] = m[3][2] = 0.0f;
    m[3][3] = 1.0f;
}

/* a x b (0xff246, SSE: each row ((a0 b0 + a1 b1) + a2 b2) + a3 b3) */
static void mat_mul(const float a[4][4], const float b[4][4], float out[4][4])
{
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            float s0 = a[r][0] * b[0][c], s1 = a[r][1] * b[1][c], s2 = a[r][2] * b[2][c], s3 = a[r][3] * b[3][c];
            float s = s0 + s1;
            s = s + s2;
            out[r][c] = s + s3;
        }
}

/* the game's cheap "atan2" (0x189f0; x87): which eighth of the circle, plus the ratio of
 * the smaller to the larger component inside it, times pi / 4 (as octant_heading in
 * world/transform.c, here with the x87's unrounded result) */
static x87 octant(float p1, float p2)
{
    if (p2 == 0.0f && p1 == 0.0f) return 0.0;
    x87 a2 = (p2 < 0.0f || p2 != p2) ? -(x87)p2 : (x87)p2;
    x87 a1 = (p1 < 0.0f || p1 != p1) ? -(x87)p1 : (x87)p1;
    x87 h;
    if (p2 > 0.0f) {
        if (p1 > 0.0f) h = a2 < a1 ? (1.0 - a2 / a1) + 1.0 : a1 / a2;
        else h = a2 < a1 ? a2 / a1 + 6.0 : (1.0 - a1 / a2) + 7.0;
    } else {
        if (p1 > 0.0f) h = a2 < a1 ? a2 / a1 + 2.0 : (1.0 - a1 / a2) + 3.0;
        else h = a2 < a1 ? (1.0 - a2 / a1) + 5.0 : a1 / a2 + 4.0;
    }
    return h * ((x87)K_2PI * 0.125);
}

/* the CRT's asin (0xff698): fpatan(x, sqrt((1 + x)(1 - x))), +-pi/2 at +-1 */
static x87 crt_asin(float t)
{
    x87 x = t;
    if (x == 1.0) return 1.5707963267948966;
    if (x == -1.0) return -1.5707963267948966;
    return atan2(x, sqrt((1.0 + x) * (1.0 - x)));
}

/* rotation matrix -> Euler angles (0x34ce0) */
static void matrix_euler(const float m[4][4], float out[4])
{
    float t = -m[0][2];
    if (t < -1.0f) t = -1.0f;
    else if (t > 1.0f) t = 1.0f;
    out[2] = (float)octant(m[0][1], m[0][0]);
    out[0] = (float)octant(m[1][2], m[2][2]);
    out[1] = (float)crt_asin(t);
    out[3] = 1.0f;
}

/* the quad's starting angles: degrees -> matrix (via `euler_matrix_into`: identity x Euler on
 * the circle emitter, 0x25800), times the emitter's matrix, back to degrees */
static void quad_angles(float *rot, const EmitFrame *f, int via_identity)
{
    float r[4][4], rm[4][4], ang[4];
    euler_matrix((float)((x87)K_DEG * (x87)rot[0]), (float)((x87)rot[1] * (x87)K_DEG),
                 (float)((x87)rot[2] * (x87)K_DEG), r);
    if (via_identity) {
        static const float id[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
        float t[4][4];
        mat_mul(id, r, t);
        mat_mul(t, f->m, rm);
    } else mat_mul(r, f->m, rm);
    matrix_euler(rm, ang);
    rot[0] = (float)((x87)ang[0] * (x87)K_RAD);
    rot[1] = (float)((x87)ang[1] * (x87)K_RAD);
    rot[3] = 1.0f;
    rot[2] = (float)((x87)ang[2] * (x87)K_RAD);
}

static void emit_fountain_quad(PfxPattern *p, const uint8_t *b, float dt)   /* 1007 */
{
    EmitFrame f;
    if (!emit_begin(p, dt, 0, &f)) return;
    float dpx = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float dpy = (float)((x87)bp(b, 0x30) - (x87)bp(b, 0x24));
    float dpz = (float)((x87)bp(b, 0x34) - (x87)bp(b, 0x28));
    float dvx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float dvy = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float dvz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    float drx = (float)((x87)bp(b, 0x44) - (x87)bp(b, 0x38));
    float dry = (float)((x87)bp(b, 0x48) - (x87)bp(b, 0x3c));
    float drz = (float)((x87)bp(b, 0x4c) - (x87)bp(b, 0x40));
    float dsx = (float)((x87)bp(b, 0x5c) - (x87)bp(b, 0x50));
    float dsy = (float)((x87)bp(b, 0x60) - (x87)bp(b, 0x54));
    float dsz = (float)((x87)bp(b, 0x64) - (x87)bp(b, 0x58));
    for (int i = f.n; i > 0; i--) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        float rz = (float)(pfx_rand() * (x87)dpz);
        float ry = (float)(pfx_rand() * (x87)dpy);
        x87 rx = pfx_rand() * (x87)dpx;
        e->pos[0] = (float)((x87)bp(b, 0x20) + rx);
        e->pos[1] = (float)((x87)bp(b, 0x24) + (x87)ry);
        e->pos[2] = (float)((x87)bp(b, 0x28) + (x87)rz);
        e->pos[3] = 2.0f;
        place(&f, e);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        e->vel[0] = (float)((x87)bp(b, 0x08) + (x87)vx);
        e->vel[1] = (float)((x87)bp(b, 0x0c) + (x87)vy);
        e->vel[2] = (float)((x87)bp(b, 0x10) + (x87)vz);
        e->vel[3] = 2.0f;
        if (!f.no_rotate) {
            float t[4];
            mat_point(f.m, e->vel, t);
            for (int k = 0; k < 4; k++) e->vel[k] = t[k];
        }
        /* starting angles (degrees), turned by the emitter's matrix */
        float az = (float)(pfx_rand() * (x87)drz);
        float ay = (float)(pfx_rand() * (x87)dry);
        float ax = (float)(pfx_rand() * (x87)drx);
        e->rot[0] = (float)((x87)bp(b, 0x38) + (x87)ax);
        e->rot[1] = (float)((x87)bp(b, 0x3c) + (x87)ay);
        e->rot[2] = (float)((x87)bp(b, 0x40) + (x87)az);
        e->rot[3] = 2.0f;
        quad_angles(e->rot, &f, 0);
        float sz = (float)(pfx_rand() * (x87)dsz);
        float sy = (float)(pfx_rand() * (x87)dsy);
        float sx = (float)(pfx_rand() * (x87)dsx);
        e->spin[0] = (float)((x87)bp(b, 0x50) + (x87)sx);
        e->spin[1] = (float)((x87)bp(b, 0x54) + (x87)sy);
        e->spin[2] = (float)((x87)bp(b, 0x58) + (x87)sz);
        e->spin[3] = 2.0f;
    }
}

static void emit_circle_quad(PfxPattern *p, const uint8_t *b, float dt)   /* 1010 */
{
    EmitFrame f;
    const uint8_t *st = p->settings;
    if (p->stopped || !pfx_u16(st, 0x18)) return;
    int go = emit_begin(p, dt, 0, &f);
    float dpx = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float dpy = (float)((x87)bp(b, 0x30) - (x87)bp(b, 0x24));
    float dpz = (float)((x87)bp(b, 0x34) - (x87)bp(b, 0x28));
    float dvx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float dvy = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float dvz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    float drx = (float)((x87)bp(b, 0x44) - (x87)bp(b, 0x38));
    float dry = (float)((x87)bp(b, 0x48) - (x87)bp(b, 0x3c));
    float drz = (float)((x87)bp(b, 0x4c) - (x87)bp(b, 0x40));
    float dsx = (float)((x87)bp(b, 0x5c) - (x87)bp(b, 0x50));
    float dsy = (float)((x87)bp(b, 0x60) - (x87)bp(b, 0x54));
    float dsz = (float)((x87)bp(b, 0x64) - (x87)bp(b, 0x58));
    float astep = f.n == 0 ? 0.0f : (float)((x87)dt * (x87)bp(b, 0x80) / (x87)f.n);
    float angle = p->circle_angle;
    for (int i = go ? f.n : 0; i > 0; i--) {
        angle = (float)((x87)angle + (x87)astep);
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        float rz = (float)(pfx_rand() * (x87)dpz);
        float ry = (float)(pfx_rand() * (x87)dpy);
        x87 rx = pfx_rand() * (x87)dpx;
        e->pos[0] = (float)((x87)bp(b, 0x20) + rx);
        e->pos[1] = (float)((x87)bp(b, 0x24) + (x87)ry);
        e->pos[2] = (float)((x87)bp(b, 0x28) + (x87)rz);
        e->pos[3] = 2.0f;
        float t[4];
        mat_point(f.m, e->pos, t);
        x87 sx = (x87)f.cur[0] + (x87)t[0];
        float cy = (float)((x87)f.cur[1] + (x87)t[1]);
        x87 sz = (x87)f.cur[2] + (x87)t[2];
        float cw = (float)((x87)f.cur[3] + (x87)t[3]);
        /* on the circle */
        x87 th = (x87)angle * (x87)K_DEG;
        x87 ox = cos(th) * (x87)bp(b, 0x78);
        float oy = (float)(sin(th) * (x87)bp(b, 0x7c));
        e->pos[0] = (float)(ox + sx);
        e->pos[1] = (float)((x87)oy + (x87)cy);
        e->pos[2] = (float)sz;
        e->pos[3] = (float)((x87)cw + 1.0);
        for (int k = 0; k < 4; k++) f.cur[k] = (float)((x87)f.cur[k] - (x87)f.step[k]);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        e->vel[0] = (float)((x87)bp(b, 0x08) + (x87)vx);
        e->vel[1] = (float)((x87)bp(b, 0x0c) + (x87)vy);
        e->vel[2] = (float)((x87)bp(b, 0x10) + (x87)vz);
        e->vel[3] = 2.0f;
        if (!f.no_rotate) {
            mat_point(f.m, e->vel, t);
            for (int k = 0; k < 4; k++) e->vel[k] = t[k];
        }
        float az = (float)(pfx_rand() * (x87)drz);
        float ay = (float)(pfx_rand() * (x87)dry);
        float ax = (float)(pfx_rand() * (x87)drx);
        e->rot[0] = (float)((x87)bp(b, 0x38) + (x87)ax);
        e->rot[1] = (float)((x87)bp(b, 0x3c) + (x87)ay);
        e->rot[2] = (float)((x87)bp(b, 0x40) + (x87)az);
        e->rot[3] = 2.0f;
        quad_angles(e->rot, &f, 1);
        float sz2 = (float)(pfx_rand() * (x87)dsz);
        float sy2 = (float)(pfx_rand() * (x87)dsy);
        float sx2 = (float)(pfx_rand() * (x87)dsx);
        e->spin[0] = (float)((x87)bp(b, 0x50) + (x87)sx2);
        e->spin[1] = (float)((x87)bp(b, 0x54) + (x87)sy2);
        e->spin[2] = (float)((x87)bp(b, 0x58) + (x87)sz2);
        e->spin[3] = 2.0f;
    }
    /* the circle turns on (angular speed +0x80, degrees per second), kept in 0..360 */
    x87 a = (x87)dt * (x87)bp(b, 0x80) + (x87)p->circle_angle;
    p->circle_angle = (float)a;
    if (a > 360.0) p->circle_angle = (float)(a - 360.0);
    if (p->circle_angle < 0.0f) p->circle_angle = (float)((x87)p->circle_angle + 360.0);
}

/* ---- ticks ------------------------------------------------------------------------------------ */

/* fade / grow in until `in_end`, out after `out_start` (fractions of the life). `cmp` is the
 * value the first test uses: the unrounded age / life (x87) or its stored float */
static void ramp(float *val, float v0, x87 cmp, float ff, float in_end, float out_start, float out_len)
{
    if (cmp < (x87)in_end) *val = (float)((x87)ff / (x87)in_end * (x87)v0);
    else *val = v0;
    if (ff > out_start) {
        x87 t = out_len == 0.0f ? 1.0 : ((x87)ff - (x87)out_start) / (x87)out_len;
        *val = (float)((1.0 - t) * (x87)v0);
    }
}

static void tick_scale(PfxPattern *p, const uint8_t *b, float dt)   /* 2001 */
{
    (void)dt;
    float out_len = (float)(1.0 - (x87)bp(b, 0xc)), in_end = bp(b, 8);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        x87 fd = (x87)e->age / (x87)e->life;
        ramp(&e->size, e->size0, fd, (float)fd, in_end, bp(b, 0xc), out_len);
    }
}

static void tick_alpha(PfxPattern *p, const uint8_t *b, float dt)   /* 2002 */
{
    (void)dt;
    float out_len = (float)(1.0 - (x87)bp(b, 0xc)), in_end = bp(b, 8);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        x87 fd = (x87)e->age / (x87)e->life;
        ramp(&e->alpha, e->alpha0, fd, (float)fd, in_end, bp(b, 0xc), out_len);
    }
}

/* tickGeneral's ramps (alpha +8 / +0xc, size +0x10 / +0x14), shared by tickGeneralGravity* */
typedef struct Ramps { float ain, aout, alen, sin, sout, slen; } Ramps;

static void ramps_load(const uint8_t *b, Ramps *r)
{
    r->alen = (float)(1.0 - (x87)bp(b, 0xc));
    r->slen = (float)(1.0 - (x87)bp(b, 0x14));
    r->ain = bp(b, 8);
    r->aout = bp(b, 0xc);
    r->sin = bp(b, 0x10);
    r->sout = bp(b, 0x14);
}

static void ramps_apply(PfxParticle *e, const Ramps *r)
{
    x87 fd = (x87)e->age / (x87)e->life;
    float ff = (float)fd;
    ramp(&e->alpha, e->alpha0, fd, ff, r->ain, r->aout, r->alen);
    ramp(&e->size, e->size0, (x87)ff, ff, r->sin, r->sout, r->slen);
}

static void tick_general(PfxPattern *p, const uint8_t *b, float dt)   /* 2003 */
{
    Ramps r;
    (void)dt;
    ramps_load(b, &r);
    for (PfxParticle *e = p->list; e; e = e->next) ramps_apply(e, &r);
}

/* "emitter space" particles: the pattern's matrix with its position as the last row */
static void local_matrix(const PfxPattern *p, float m[4][4])
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r][c] = p->matrix[r][c];
    m[3][0] = p->pos[0];
    m[3][1] = p->pos[1];
    m[3][2] = p->pos[2];
    m[3][3] = 1.0f;
}

static void tick_general_gravity(PfxPattern *p, const uint8_t *b, float dt)   /* 2010 */
{
    Ramps r;
    ramps_load(b, &r);
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float dax = (float)((x87)bp(b, 0x24) - (x87)bp(b, 0x18));
    float day = (float)((x87)bp(b, 0x28) - (x87)bp(b, 0x1c));
    float daz = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float lm[4][4];
    if (local) local_matrix(p, lm);
    float wv[4], wf = bp(b, 0x34);
    pfx_hook_wind(wv);
    float wx = (float)((x87)wf * (x87)wv[0] * (x87)K_WIND);
    x87 wy = (x87)wf * (x87)wv[1] * (x87)K_WIND;
    float wz = (float)((x87)wf * (x87)wv[2]);
    float ww = (float)((x87)(float)((x87)wf * (x87)wv[3]) * (x87)K_WIND);
    float wdt[4];
    wdt[0] = (float)((x87)wx * (x87)dt);
    wdt[1] = (float)(wy * (x87)dt);
    wdt[2] = (float)((x87)wz * (x87)K_WIND * (x87)dt);
    wdt[3] = (float)((x87)ww * (x87)dt);
    float drag = (float)((x87)dt * (x87)bp(b, 0x30));
    float bmin[3], bmax[3];
    for (int k = 0; k < 3; k++) { bmin[k] = p->bbox_min[k]; bmax[k] = p->bbox_max[k]; }
    float dt2 = (float)((x87)dt + (x87)dt);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        /* move */
        float tz = (float)((x87)dt * (x87)e->vel[2]), tw = (float)((x87)dt * (x87)e->vel[3]);
        e->pos[0] = (float)((x87)dt * (x87)e->vel[0] + (x87)e->pos[0]);
        e->pos[1] = (float)((x87)dt * (x87)e->vel[1] + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        /* drag */
        tz = (float)((x87)drag * (x87)e->vel[2]);
        tw = (float)((x87)drag * (x87)e->vel[3]);
        e->vel[0] = (float)((x87)drag * (x87)e->vel[0] + (x87)e->vel[0]);
        e->vel[1] = (float)((x87)drag * (x87)e->vel[1] + (x87)e->vel[1]);
        e->vel[2] = (float)((x87)tz + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)tw + (x87)e->vel[3]);
        /* random acceleration */
        float rz = (float)(pfx_rand() * (x87)daz);
        float ry = (float)(pfx_rand() * (x87)day);
        x87 ax = pfx_rand() * (x87)dax + (x87)bp(b, 0x18);
        x87 ay = (x87)bp(b, 0x1c) + (x87)ry;
        float az = (float)((x87)bp(b, 0x20) + (x87)rz);
        float axdt = (float)(ax * (x87)dt);
        e->vel[0] = (float)((x87)axdt + (x87)e->vel[0]);
        e->vel[1] = (float)(ay * (x87)dt + (x87)e->vel[1]);
        e->vel[2] = (float)((x87)az * (x87)dt + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)dt2 + (x87)e->vel[3]);
        /* wind */
        for (int k = 0; k < 4; k++) e->vel[k] = (float)((x87)wdt[k] + (x87)e->vel[k]);
        ramps_apply(e, &r);
        /* bounds */
        float cx, cy, cz;
        if (local) {
            float in[4] = { e->pos[0], e->pos[1], e->pos[2], 1.0f }, o[4];
            mat_point(lm, in, o);
            cx = o[0]; cy = o[1]; cz = o[2];
        } else {
            cx = e->pos[0]; cy = e->pos[1]; cz = e->pos[2];
        }
        float s = e->size;
        float lo[3] = { (float)((x87)cx - (x87)s), (float)((x87)cy - (x87)s), (float)((x87)cz - (x87)s) };
        float hix = (float)((x87)s + (x87)cx);
        x87 hiy = (x87)s + (x87)cy;
        float hiz = (float)((x87)s + (x87)cz);
        for (int k = 0; k < 3; k++)
            if (!(bmin[k] < lo[k])) bmin[k] = lo[k];
        if (!(bmax[0] > hix)) bmax[0] = hix;
        if (!((x87)bmax[1] > hiy)) bmax[1] = (float)hiy;
        if (!(bmax[2] > hiz)) bmax[2] = hiz;
    }
    for (int k = 0; k < 3; k++) { p->bbox_min[k] = bmin[k]; p->bbox_max[k] = bmax[k]; }
    p->bbox_min[3] = 1.0f;
    p->bbox_max[3] = 1.0f;
}

/* the bounds update of tickGeneralGravityNoChange / ZGrav (straight into the pattern);
 * cx may be an unrounded x87 value */
static void grow_bounds(PfxPattern *p, x87 cx, float cy, float cz, float s)
{
    float lo;
    lo = (float)(cx - (x87)s);
    if (!(p->bbox_min[0] < lo)) p->bbox_min[0] = lo;
    lo = (float)((x87)cy - (x87)s);
    if (!(p->bbox_min[1] < lo)) p->bbox_min[1] = lo;
    lo = (float)((x87)cz - (x87)s);
    if (!(p->bbox_min[2] < lo)) p->bbox_min[2] = lo;
    x87 hx = cx + (x87)s;
    if (!((x87)p->bbox_max[0] > hx)) p->bbox_max[0] = (float)hx;
    float hi = (float)((x87)cy + (x87)s);
    if (!(p->bbox_max[1] > hi)) p->bbox_max[1] = hi;
    hi = (float)((x87)cz + (x87)s);
    if (!(p->bbox_max[2] > hi)) p->bbox_max[2] = hi;
}

static void tick_general_gravity_nochange(PfxPattern *p, const uint8_t *b, float dt)   /* 2011 */
{
    Ramps r;
    ramps_load(b, &r);
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float ty = (float)((x87)dt * (x87)e->vel[1]);
        float tz = (float)((x87)dt * (x87)e->vel[2]);
        float tw = (float)((x87)dt * (x87)e->vel[3]);
        x87 sx = (x87)dt * (x87)e->vel[0] + (x87)e->pos[0];
        e->pos[0] = (float)sx;
        e->pos[1] = (float)((x87)ty + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        ramps_apply(e, &r);
        if (local) {
            float in[4] = { e->pos[0], e->pos[1], e->pos[2], 1.0f }, o[4];
            mat_point(lm, in, o);
            grow_bounds(p, (x87)o[0], o[1], o[2], e->size);
        } else grow_bounds(p, sx, e->pos[1], e->pos[2], e->size);
    }
}

static void tick_general_gravity_zgrav(PfxPattern *p, const uint8_t *b, float dt)   /* 2012 */
{
    Ramps r;
    ramps_load(b, &r);
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    float a0 = (float)((x87)dt * 0.0);
    float az = (float)((x87)bp(b, 0x18) * (x87)dt);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float tz = (float)((x87)dt * (x87)e->vel[2]), tw = (float)((x87)dt * (x87)e->vel[3]);
        e->pos[0] = (float)((x87)dt * (x87)e->vel[0] + (x87)e->pos[0]);
        e->pos[1] = (float)((x87)dt * (x87)e->vel[1] + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        e->vel[0] = (float)((x87)a0 + (x87)e->vel[0]);
        e->vel[1] = (float)((x87)a0 + (x87)e->vel[1]);
        e->vel[2] = (float)((x87)az + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)dt + (x87)e->vel[3]);
        ramps_apply(e, &r);
        if (local) {
            float in[4] = { e->pos[0], e->pos[1], e->pos[2], 1.0f }, o[4];
            mat_point(lm, in, o);
            grow_bounds(p, (x87)o[0], o[1], o[2], e->size);
        } else grow_bounds(p, (x87)e->pos[0], e->pos[1], e->pos[2], e->size);
    }
}

/* ---- the plain gravity ticks: the general ones without the colour / size ramps --------------- */

/* the bounds grow by each particle's (local -> world) centre +- its size */
static void grow_particle(PfxPattern *p, int local, const float lm[4][4], const PfxParticle *e, x87 cx)
{
    if (local) {
        float in[4] = { e->pos[0], e->pos[1], e->pos[2], 1.0f }, o[4];
        mat_point(lm, in, o);
        grow_bounds(p, (x87)o[0], o[1], o[2], e->size);
    } else grow_bounds(p, cx, e->pos[1], e->pos[2], e->size);
}

static void tick_gravity(PfxPattern *p, const uint8_t *b, float dt)   /* 2000 */
{
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float dax = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float day = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float daz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    float lm[4][4];
    if (local) local_matrix(p, lm);
    float wv[4], wf = bp(b, 0x24);
    pfx_hook_wind(wv);
    float wx = (float)((x87)wf * (x87)wv[0] * (x87)K_WIND);
    x87 wy = (x87)wf * (x87)wv[1] * (x87)K_WIND;
    float wz = (float)((x87)wf * (x87)wv[2]);
    float ww = (float)((x87)(float)((x87)wf * (x87)wv[3]) * (x87)K_WIND);
    float wdt[4];
    wdt[0] = (float)((x87)wx * (x87)dt);
    wdt[1] = (float)(wy * (x87)dt);
    wdt[2] = (float)((x87)wz * (x87)K_WIND * (x87)dt);
    wdt[3] = (float)((x87)ww * (x87)dt);
    float drag = (float)((x87)dt * (x87)bp(b, 0x20));
    float dt2 = (float)((x87)dt + (x87)dt);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float tz = (float)((x87)dt * (x87)e->vel[2]), tw = (float)((x87)dt * (x87)e->vel[3]);
        e->pos[0] = (float)((x87)dt * (x87)e->vel[0] + (x87)e->pos[0]);
        e->pos[1] = (float)((x87)dt * (x87)e->vel[1] + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        tz = (float)((x87)drag * (x87)e->vel[2]);
        tw = (float)((x87)drag * (x87)e->vel[3]);
        e->vel[0] = (float)((x87)drag * (x87)e->vel[0] + (x87)e->vel[0]);
        e->vel[1] = (float)((x87)drag * (x87)e->vel[1] + (x87)e->vel[1]);
        e->vel[2] = (float)((x87)tz + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)tw + (x87)e->vel[3]);
        float rz = (float)(pfx_rand() * (x87)daz);
        float ry = (float)(pfx_rand() * (x87)day);
        x87 ax = pfx_rand() * (x87)dax + (x87)bp(b, 0x08);
        x87 ay = (x87)bp(b, 0x0c) + (x87)ry;
        float az = (float)((x87)bp(b, 0x10) + (x87)rz);
        float axdt = (float)(ax * (x87)dt);
        e->vel[0] = (float)((x87)axdt + (x87)e->vel[0]);
        e->vel[1] = (float)(ay * (x87)dt + (x87)e->vel[1]);
        e->vel[2] = (float)((x87)az * (x87)dt + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)dt2 + (x87)e->vel[3]);
        for (int k = 0; k < 4; k++) e->vel[k] = (float)((x87)wdt[k] + (x87)e->vel[k]);
        grow_particle(p, local, lm, e, (x87)e->pos[0]);
    }
}

static void tick_gravity_nochange(PfxPattern *p, const uint8_t *b, float dt)   /* 2008 */
{
    (void)b;
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float ty = (float)((x87)dt * (x87)e->vel[1]);
        float tz = (float)((x87)dt * (x87)e->vel[2]);
        float tw = (float)((x87)dt * (x87)e->vel[3]);
        x87 sx = (x87)dt * (x87)e->vel[0] + (x87)e->pos[0];
        e->pos[0] = (float)sx;
        e->pos[1] = (float)((x87)ty + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        grow_particle(p, local, lm, e, sx);
    }
}

static void tick_gravity_zgrav(PfxPattern *p, const uint8_t *b, float dt)   /* 2009 */
{
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    float az = (float)((x87)dt * (x87)bp(b, 0x08));
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float tz = (float)((x87)dt * (x87)e->vel[2]), tw = (float)((x87)dt * (x87)e->vel[3]);
        e->pos[0] = (float)((x87)dt * (x87)e->vel[0] + (x87)e->pos[0]);
        e->pos[1] = (float)((x87)dt * (x87)e->vel[1] + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        e->vel[2] = (float)((x87)az + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)e->vel[3] + 1.0);
        grow_particle(p, local, lm, e, (x87)e->pos[0]);
    }
}

static void tick_gravity_quad(PfxPattern *p, const uint8_t *b, float dt)   /* 2007 */
{
    if ((pfx_u32(p->settings, 0x1c) & 0xf) != 4) return;
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float tz = (float)((x87)dt * (x87)e->vel[2]), tw = (float)((x87)dt * (x87)e->vel[3]);
        e->pos[0] = (float)((x87)dt * (x87)e->vel[0] + (x87)e->pos[0]);
        e->pos[1] = (float)((x87)dt * (x87)e->vel[1] + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        tz = (float)((x87)dt * (x87)bp(b, 0x10));
        e->vel[0] = (float)((x87)dt * (x87)bp(b, 0x08) + (x87)e->vel[0]);
        e->vel[1] = (float)((x87)dt * (x87)bp(b, 0x0c) + (x87)e->vel[1]);
        e->vel[2] = (float)((x87)tz + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)e->vel[3] + 1.0);
        tz = (float)((x87)dt * (x87)e->spin[2]);
        tw = (float)((x87)dt * (x87)e->spin[3]);
        e->rot[0] = (float)((x87)dt * (x87)e->spin[0] + (x87)e->rot[0]);
        e->rot[1] = (float)((x87)dt * (x87)e->spin[1] + (x87)e->rot[1]);
        e->rot[2] = (float)((x87)tz + (x87)e->rot[2]);
        e->rot[3] = (float)((x87)tw + (x87)e->rot[3]);
        /* bounds: the centres only */
        float c[3];
        if (local) {
            float in[4] = { e->pos[0], e->pos[1], e->pos[2], 1.0f }, o[4];
            mat_point(lm, in, o);
            c[0] = o[0]; c[1] = o[1]; c[2] = o[2];
        } else {
            c[0] = e->pos[0]; c[1] = e->pos[1]; c[2] = e->pos[2];
        }
        for (int k = 0; k < 3; k++)
            if (!(p->bbox_min[k] < c[k])) p->bbox_min[k] = c[k];
        for (int k = 0; k < 3; k++)
            if (!(p->bbox_max[k] > c[k])) p->bbox_max[k] = c[k];
    }
}

/* ---- meshes and trails ------------------------------------------------------------------------- */

static void emit_fountain_trail(PfxPattern *p, const uint8_t *b, float dt)   /* 1003 */
{
    EmitFrame f;
    if (!emit_begin(p, dt, 0, &f)) return;
    float dpx = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float dpy = (float)((x87)bp(b, 0x30) - (x87)bp(b, 0x24));
    float dpz = (float)((x87)bp(b, 0x34) - (x87)bp(b, 0x28));
    float dvx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float dvy = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float dvz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    int32_t len = (int32_t)pfx_u32(b, 0x38);
    for (int i = 0; i < f.n; i++) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *h = pfx_pattern_new_trail_head(p, 0.0f);
        if (!h) return;   /* (the Xbox leaves the loop here, unlike the other emitters) */
        float rz = (float)(pfx_rand() * (x87)dpz);
        float ry = (float)(pfx_rand() * (x87)dpy);
        x87 rx = pfx_rand() * (x87)dpx;
        h->pos[0] = (float)((x87)bp(b, 0x20) + rx);
        h->pos[3] = 2.0f;
        h->pos[1] = (float)((x87)bp(b, 0x24) + (x87)ry);
        h->pos[2] = (float)((x87)bp(b, 0x28) + (x87)rz);
        place(&f, h);
        h->trail_next = 0;
        h->trail_last = 0;
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        h->vel[0] = (float)((x87)bp(b, 0x08) + (x87)vx);
        h->vel[1] = (float)((x87)bp(b, 0x0c) + (x87)vy);
        h->vel[2] = (float)((x87)bp(b, 0x10) + (x87)vz);
        h->vel[3] = 2.0f;
        if (!f.no_rotate) {
            float t[4];
            mat_point(f.m, h->vel, t);
            for (int k = 0; k < 4; k++) h->vel[k] = t[k];
        }
        /* the trail: `len` points at the head's position, straight from the pool */
        PfxParticle *prev = 0;
        int n = 0;
        for (int k = 0; k < len; k++) {
            PfxParticle *t = pfx_emit_element();
            if (!t) break;
            n++;
            if (prev) prev->trail_next = t;
            else h->trail_next = t;
            t->pos[0] = h->pos[0]; t->pos[1] = h->pos[1]; t->pos[2] = h->pos[2]; t->pos[3] = h->pos[3];
            t->trail_prev = prev;
            t->next = 0;
            t->trail_next = 0;
            prev = t;
        }
        h->trail_count = n;
        h->trail_last = prev;
    }
}

/* bounds of a trail / mesh: the point's centre, the head's size or a constant */
static void grow_point(PfxPattern *p, int local, const float lm[4][4], const float *pos, float s)
{
    if (local) {
        float in[4] = { pos[0], pos[1], pos[2], 1.0f }, o[4];
        mat_point(lm, in, o);
        grow_bounds(p, (x87)o[0], o[1], o[2], s);
    } else grow_bounds(p, (x87)pos[0], pos[1], pos[2], s);
}

static void tick_gravity_trail(PfxPattern *p, const uint8_t *b, float dt)   /* 2004 */
{
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    for (PfxParticle *h = p->list; h; h = h->next) {
        if (dt > 0.0f) {
            /* the last point becomes the first, at the head's old position */
            PfxParticle *last = h->trail_last, *first = h->trail_next;
            if (last && first && last != first) {
                last->trail_next = first;
                last->trail_prev->trail_next = 0;
                h->trail_last = last->trail_prev;
                last->trail_prev = 0;
                h->trail_next->trail_prev = last;
                h->trail_next = last;
            }
            if (h->trail_next)
                for (int k = 0; k < 4; k++) h->trail_next->pos[k] = h->pos[k];
        }
        float tz = (float)((x87)dt * (x87)h->vel[2]), tw = (float)((x87)dt * (x87)h->vel[3]);
        h->pos[0] = (float)((x87)dt * (x87)h->vel[0] + (x87)h->pos[0]);
        h->pos[1] = (float)((x87)dt * (x87)h->vel[1] + (x87)h->pos[1]);
        h->pos[2] = (float)((x87)tz + (x87)h->pos[2]);
        h->pos[3] = (float)((x87)tw + (x87)h->pos[3]);
        tz = (float)((x87)dt * (x87)bp(b, 0x10));
        h->vel[0] = (float)((x87)dt * (x87)bp(b, 0x08) + (x87)h->vel[0]);
        h->vel[1] = (float)((x87)dt * (x87)bp(b, 0x0c) + (x87)h->vel[1]);
        h->vel[2] = (float)((x87)tz + (x87)h->vel[2]);
        h->vel[3] = (float)((x87)h->vel[3] + 1.0);
        grow_point(p, local, lm, h->pos, h->size);
        for (PfxParticle *t = h->trail_next; t; t = t->trail_next) grow_point(p, local, lm, t->pos, h->size);
    }
}

static void emit_fountain_geometry(PfxPattern *p, const uint8_t *b, float dt)   /* 1004 */
{
    EmitFrame f;
    if (!emit_begin(p, dt, 0, &f)) return;
    float dpx = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float dpy = (float)((x87)bp(b, 0x30) - (x87)bp(b, 0x24));
    float dpz = (float)((x87)bp(b, 0x34) - (x87)bp(b, 0x28));
    float dvx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float dvy = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float dvz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    float drx = (float)((x87)bp(b, 0x44) - (x87)bp(b, 0x38));
    float dry = (float)((x87)bp(b, 0x48) - (x87)bp(b, 0x3c));
    float drz = (float)((x87)bp(b, 0x4c) - (x87)bp(b, 0x40));
    float dsx = (float)((x87)bp(b, 0x5c) - (x87)bp(b, 0x50));
    float dsy = (float)((x87)bp(b, 0x60) - (x87)bp(b, 0x54));
    float dsz = (float)((x87)bp(b, 0x64) - (x87)bp(b, 0x58));
    for (int i = f.n; i > 0; i--) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_particle(p, 0.0f);
        if (!e) continue;
        e->prop = (int32_t)pfx_u32(b, 0x68);
        float rz = (float)(pfx_rand() * (x87)dpz);
        float ry = (float)(pfx_rand() * (x87)dpy);
        x87 rx = pfx_rand() * (x87)dpx;
        e->pos[0] = (float)((x87)bp(b, 0x20) + rx);
        e->pos[1] = (float)((x87)bp(b, 0x24) + (x87)ry);
        e->pos[2] = (float)((x87)bp(b, 0x28) + (x87)rz);
        e->pos[3] = 2.0f;
        place(&f, e);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        e->vel[0] = (float)((x87)bp(b, 0x08) + (x87)vx);
        e->vel[1] = (float)((x87)bp(b, 0x0c) + (x87)vy);
        e->vel[2] = (float)((x87)bp(b, 0x10) + (x87)vz);
        e->vel[3] = 2.0f;
        if (!f.no_rotate) {
            float t[4];
            mat_point(f.m, e->vel, t);
            for (int k = 0; k < 4; k++) e->vel[k] = t[k];
        }
        float az = (float)(pfx_rand() * (x87)drz);
        float ay = (float)(pfx_rand() * (x87)dry);
        float ax = (float)(pfx_rand() * (x87)drx);
        e->mesh_rot[0] = (float)((x87)bp(b, 0x38) + (x87)ax);
        e->mesh_rot[1] = (float)((x87)bp(b, 0x3c) + (x87)ay);
        e->mesh_rot[2] = (float)((x87)bp(b, 0x40) + (x87)az);
        e->mesh_rot[3] = 2.0f;
        quad_angles(e->mesh_rot, &f, 1);
        float sz = (float)(pfx_rand() * (x87)dsz);
        float sy = (float)(pfx_rand() * (x87)dsy);
        float sx = (float)(pfx_rand() * (x87)dsx);
        e->mesh_spin[0] = (float)((x87)bp(b, 0x50) + (x87)sx);
        e->mesh_spin[1] = (float)((x87)bp(b, 0x54) + (x87)sy);
        e->mesh_spin[2] = (float)((x87)bp(b, 0x58) + (x87)sz);
        e->mesh_spin[3] = 2.0f;
    }
}

static void tick_gravity_geometry(PfxPattern *p, const uint8_t *b, float dt)   /* 2005 */
{
    if ((pfx_u32(p->settings, 0x1c) & 0xf) != 2) return;
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    float ax = (float)((x87)dt * (x87)bp(b, 0x08));
    float ay = (float)((x87)dt * (x87)bp(b, 0x0c));
    float az = (float)((x87)dt * (x87)bp(b, 0x10));
    for (PfxParticle *e = p->list; e; e = e->next) {
        PFX_AHEAD(e);
        float tz = (float)((x87)dt * (x87)e->vel[2]), tw = (float)((x87)dt * (x87)e->vel[3]);
        e->pos[0] = (float)((x87)dt * (x87)e->vel[0] + (x87)e->pos[0]);
        e->pos[1] = (float)((x87)dt * (x87)e->vel[1] + (x87)e->pos[1]);
        e->pos[2] = (float)((x87)tz + (x87)e->pos[2]);
        e->pos[3] = (float)((x87)tw + (x87)e->pos[3]);
        e->vel[0] = (float)((x87)ax + (x87)e->vel[0]);
        e->vel[1] = (float)((x87)ay + (x87)e->vel[1]);
        e->vel[2] = (float)((x87)az + (x87)e->vel[2]);
        e->vel[3] = (float)((x87)e->vel[3] + 1.0);
        tz = (float)((x87)dt * (x87)e->mesh_spin[2]);
        tw = (float)((x87)dt * (x87)e->mesh_spin[3]);
        e->mesh_rot[0] = (float)((x87)dt * (x87)e->mesh_spin[0] + (x87)e->mesh_rot[0]);
        e->mesh_rot[1] = (float)((x87)dt * (x87)e->mesh_spin[1] + (x87)e->mesh_rot[1]);
        e->mesh_rot[2] = (float)((x87)tz + (x87)e->mesh_rot[2]);
        e->mesh_rot[3] = (float)((x87)tw + (x87)e->mesh_rot[3]);
        grow_point(p, local, lm, e->pos, K_MESH);
    }
}

/* ---- the ellipsoid and lightning --------------------------------------------------------------- */

static void emit_ellipsoid(PfxPattern *p, const uint8_t *b, float dt)   /* 1002 */
{
    EmitFrame f;
    if (!emit_begin(p, dt, 0, &f)) return;
    float dvx = (float)((x87)bp(b, 0x3c) - (x87)bp(b, 0x30));
    float dvy = (float)((x87)bp(b, 0x40) - (x87)bp(b, 0x34));
    float dvz = (float)((x87)bp(b, 0x44) - (x87)bp(b, 0x38));
    for (int i = f.n; i > 0; i--) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        /* radii, then yaw and pitch (degrees; pitch from the z axis) */
        float rx = (float)(pfx_rand() * ((x87)bp(b, 0x14) - (x87)bp(b, 0x08)) + (x87)bp(b, 0x08));
        float ry = (float)(pfx_rand() * ((x87)bp(b, 0x18) - (x87)bp(b, 0x0c)) + (x87)bp(b, 0x0c));
        float rz = (float)(pfx_rand() * ((x87)bp(b, 0x1c) - (x87)bp(b, 0x10)) + (x87)bp(b, 0x10));
        x87 yaw = pfx_rand() * ((x87)bp(b, 0x28) - (x87)bp(b, 0x20)) + (x87)bp(b, 0x20);
        float yr = (float)((x87)K_DEG * yaw);
        x87 pitch = pfx_rand() * ((x87)bp(b, 0x2c) - (x87)bp(b, 0x24)) + (x87)bp(b, 0x24);
        e->pos[3] = 1.0f;
        x87 pr = pitch * (x87)K_DEG;
        x87 sp = sin(pr);
        float x = (float)(cos((x87)yr) * sp * (x87)rx);
        e->pos[0] = x;
        x87 y = sin((x87)yr) * sp * (x87)ry;
        e->pos[1] = (float)y;
        float z = (float)(cos(pr) * (x87)rz);
        e->pos[2] = z;
        e->pos[0] = (float)((x87)x + (x87)bp(b, 0x48));
        e->pos[1] = (float)(y + (x87)bp(b, 0x4c));
        e->pos[2] = (float)((x87)z + (x87)bp(b, 0x50));
        e->pos[3] = 2.0f;
        place(&f, e);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        e->vel[0] = (float)((x87)bp(b, 0x30) + (x87)vx);
        e->vel[1] = (float)((x87)bp(b, 0x34) + (x87)vy);
        e->vel[2] = (float)((x87)bp(b, 0x38) + (x87)vz);
        e->vel[3] = 2.0f;
        if (!f.no_rotate) {
            float t[4];
            mat_point(f.m, e->vel, t);
            for (int k = 0; k < 4; k++) e->vel[k] = t[k];
        }
    }
}

static void emit_lightning(PfxPattern *p, const uint8_t *b, float dt)   /* 1005 */
{
    EmitFrame f;
    if (!emit_begin(p, dt, 0, &f)) return;
    float dsx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
    float dsy = (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c));
    float dsz = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    float jr[3] = { (float)((x87)bp(b, 0x44) - (x87)bp(b, 0x38)), (float)((x87)bp(b, 0x48) - (x87)bp(b, 0x3c)),
                    (float)((x87)bp(b, 0x4c) - (x87)bp(b, 0x40)) };
    float dex = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float dey = (float)((x87)bp(b, 0x30) - (x87)bp(b, 0x24));
    float dez = (float)((x87)bp(b, 0x34) - (x87)bp(b, 0x28));
    int32_t segs = (int32_t)pfx_u32(b, 0x50) - 1;
    /* (no matrix here: the bolt is not turned with the emitter) */
    for (int i = 0; i < f.n; i++) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *h = pfx_pattern_new_trail_head(p, 0.0f);
        if (!h) return;
        h->bolt_time = 0.0f;
        float rz = (float)(pfx_rand() * (x87)dsz);
        float ry = (float)(pfx_rand() * (x87)dsy);
        x87 rx = pfx_rand() * (x87)dsx;
        h->pos[0] = (float)rx;
        h->pos[1] = ry;
        h->pos[2] = rz;
        h->pos[3] = 1.0f;
        h->pos[0] = (float)(rx + (x87)bp(b, 0x08) + (x87)f.cur[0]);
        h->trail_next = 0;
        h->trail_last = 0;
        h->pos[1] = (float)((x87)f.cur[1] + (x87)bp(b, 0x0c) + (x87)ry);
        h->pos[2] = (float)((x87)f.cur[2] + (x87)bp(b, 0x10) + (x87)rz);
        h->pos[3] = (float)((x87)f.cur[3] + 2.0);
        for (int k = 0; k < 4; k++) f.cur[k] = (float)((x87)f.cur[k] - (x87)f.step[k]);
        /* the end */
        float ez = (float)(pfx_rand() * (x87)dez);
        float ey = (float)(pfx_rand() * (x87)dey);
        x87 ex = pfx_rand() * (x87)dex + (x87)bp(b, 0x20);
        float end[4];
        end[2] = (float)((x87)bp(b, 0x28) + (x87)ez);
        end[0] = (float)(ex + (x87)f.cur[0]);
        end[1] = (float)((x87)bp(b, 0x24) + (x87)ey + (x87)f.cur[1]);
        end[2] = (float)((x87)end[2] + (x87)f.cur[2]);
        end[3] = (float)((x87)f.cur[3] + 2.0);
        h->bolt_a[0] = bp(b, 0x54); h->bolt_a[1] = bp(b, 0x58); h->bolt_a[2] = bp(b, 0x5c); h->bolt_a[3] = 1.0f;
        h->bolt_b[0] = bp(b, 0x60); h->bolt_b[1] = bp(b, 0x64); h->bolt_b[2] = bp(b, 0x68); h->bolt_b[3] = 1.0f;
        h->bolt_c = bp(b, 0x6c);
        float start[4] = { h->pos[0], h->pos[1], h->pos[2], h->pos[3] };
        PfxParticle *prev = 0;
        int n = 0;
        for (int j = 0; j < segs;) {
            PfxParticle *t = pfx_emit_element();
            if (!t) break;
            n++;
            if (prev) prev->trail_next = t;
            else h->trail_next = t;
            j++;
            x87 fr = (x87)j / (x87)segs;
            x87 dx = (x87)end[0] - (x87)start[0];
            x87 dyu = (x87)end[1] - (x87)start[1];
            float dz = (float)((x87)end[2] - (x87)start[2]);
            float dw = (float)((x87)end[3] - (x87)start[3]);
            /* x / y products rounded, their sums not; the z product not, its sum rounded */
            x87 pxu = (x87)(float)(dx * fr) + (x87)start[0];
            x87 pyu = (x87)(float)(dyu * fr) + (x87)start[1];
            float pz = (float)(fr * (x87)dz + (x87)start[2]);
            float pw = (float)((x87)(float)((x87)dw * fr) + (x87)start[3]);
            t->pos[2] = pz;
            t->pos[3] = pw;
            t->pos[0] = (float)pxu;
            t->pos[1] = (float)pyu;
            if (fr != 1.0) {
                float j3 = (float)(pfx_rand() * (x87)jr[2]);
                float j2 = (float)(pfx_rand() * (x87)jr[1]);
                x87 sx = pfx_rand() * (x87)jr[0] + (x87)t->pos[0];
                t->pos[0] = (float)sx;
                x87 sy = (x87)j2 + (x87)t->pos[1];
                t->pos[1] = (float)sy;
                float z = (float)((x87)j3 + (x87)t->pos[2]);
                t->pos[2] = z;
                float w = (float)((x87)t->pos[3] + 1.0);
                t->pos[3] = w;
                t->pos[0] = (float)(sx + (x87)bp(b, 0x38));
                t->pos[1] = (float)(sy + (x87)bp(b, 0x3c));
                t->pos[2] = (float)((x87)z + (x87)bp(b, 0x40));
                t->pos[3] = (float)((x87)w + 1.0);
            }
            t->next = 0;
            t->trail_next = 0;
            t->trail_prev = prev;
            prev = t;
        }
        h->trail_count = n;
        h->trail_last = prev;
    }
}

/* tickLightning's bounds: the point, the head's size and the jitter box */
static void bolt_bounds(PfxPattern *p, x87 cx, float cy, float cz, float s, const uint8_t *b)
{
    float lo;
    lo = (float)((cx - (x87)s) + (x87)bp(b, 0x08));
    if (!(p->bbox_min[0] < lo)) p->bbox_min[0] = lo;
    lo = (float)(((x87)cy - (x87)s) + (x87)bp(b, 0x0c));
    if (!(p->bbox_min[1] < lo)) p->bbox_min[1] = lo;
    lo = (float)(((x87)cz - (x87)s) + (x87)bp(b, 0x10));
    if (!(p->bbox_min[2] < lo)) p->bbox_min[2] = lo;
    x87 hx = (cx + (x87)s) + (x87)bp(b, 0x14);
    if (!((x87)p->bbox_max[0] > hx)) p->bbox_max[0] = (float)hx;
    float hi = (float)(((x87)bp(b, 0x18) + (x87)s) + (x87)cy);
    if (!(p->bbox_max[1] > hi)) p->bbox_max[1] = hi;
    hi = (float)(((x87)bp(b, 0x1c) + (x87)s) + (x87)cz);
    if (!(p->bbox_max[2] > hi)) p->bbox_max[2] = hi;
}

static void bolt_point_bounds(PfxPattern *p, int local, const float lm[4][4], const float *pos, float s, const uint8_t *b)
{
    if (local) {
        float in[4] = { pos[0], pos[1], pos[2], 1.0f }, o[4];
        mat_point(lm, in, o);
        bolt_bounds(p, (x87)o[0], o[1], o[2], s, b);
    } else bolt_bounds(p, (x87)pos[0], pos[1], pos[2], s, b);
}

static void tick_lightning(PfxPattern *p, const uint8_t *b, float dt)   /* 2006 */
{
    if ((pfx_u32(p->settings, 0x1c) & 0xf) != 3) return;
    int local = (pfx_u32(p->settings, 0x1c) & PFX_F_LOCAL) != 0;
    float lm[4][4];
    if (local) local_matrix(p, lm);
    for (PfxParticle *h = p->list; h; h = h->next) {
        PfxParticle *last = h->trail_last;
        if (!last || !h->trail_next) continue;
        x87 tt = (x87)dt + (x87)h->bolt_time;
        h->bolt_time = (float)tt;
        if (tt >= (x87)bp(b, 0x20)) {   /* strike again */
            h->bolt_time = 0.0f;
            float jr[3] = { (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08)), (float)((x87)bp(b, 0x18) - (x87)bp(b, 0x0c)),
                            (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10)) };
            int32_t n = h->trail_count;
            float start[4] = { h->pos[0], h->pos[1], h->pos[2], h->pos[3] };
            float end[4] = { last->pos[0], last->pos[1], last->pos[2], last->pos[3] };
            if (n > 0) {
                float nf = (float)n;
                float d[4];
                for (int k = 0; k < 4; k++) d[k] = (float)((x87)end[k] - (x87)start[k]);
                PfxParticle *t = h->trail_next;
                for (int j = 1; j <= n && t; j++) {
                    x87 fr = (x87)j / (x87)nf;
                    x87 px = (x87)d[0] * fr + (x87)start[0];
                    x87 py = (x87)(float)((x87)d[1] * fr) + (x87)start[1];
                    float pz = (float)((x87)(float)((x87)d[2] * fr) + (x87)start[2]);
                    float pw = (float)((x87)(float)((x87)d[3] * fr) + (x87)start[3]);
                    t->pos[2] = pz;
                    t->pos[0] = (float)px;
                    t->pos[3] = pw;
                    t->pos[1] = (float)py;
                    if (fr != 1.0) {
                        float j3 = (float)(pfx_rand() * (x87)jr[2]);
                        float j2 = (float)(pfx_rand() * (x87)jr[1]);
                        x87 sx = pfx_rand() * (x87)jr[0] + (x87)t->pos[0];
                        t->pos[0] = (float)sx;
                        x87 sy = (x87)j2 + (x87)t->pos[1];
                        t->pos[1] = (float)sy;
                        float z = (float)((x87)j3 + (x87)t->pos[2]);
                        t->pos[2] = z;
                        float w = (float)((x87)t->pos[3] + 1.0);
                        t->pos[3] = w;
                        t->pos[0] = (float)(sx + (x87)bp(b, 0x08));
                        t->pos[1] = (float)(sy + (x87)bp(b, 0x0c));
                        t->pos[2] = (float)((x87)z + (x87)bp(b, 0x10));
                        t->pos[3] = (float)((x87)w + 1.0);
                    }
                    t = t->trail_next;
                }
            }
        }
        bolt_point_bounds(p, local, lm, h->pos, h->size, b);
        for (PfxParticle *t = h->trail_next; t; t = t->trail_next) bolt_point_bounds(p, local, lm, t->pos, h->size, b);
    }
}

/* ---- the circle and the line ------------------------------------------------------------------ */

/* the circle's angle advances by speed x dt over the frame, kept in 0..360 */
static void circle_turn(PfxPattern *p, float dt, float speed)
{
    x87 a = (x87)dt * (x87)speed + (x87)p->circle_angle;
    p->circle_angle = (float)a;
    if (a > 360.0) p->circle_angle = (float)(a - 360.0);
    if (p->circle_angle < 0.0f) p->circle_angle = (float)((x87)p->circle_angle + 360.0);
}

static void emit_circle(PfxPattern *p, const uint8_t *b, float dt)   /* 1001 */
{
    EmitFrame f;
    const uint8_t *st = p->settings;
    if (p->stopped || !pfx_u16(st, 0x18)) return;
    int go = emit_begin(p, dt, 0, &f);
    float dvx = (float)((x87)bp(b, 0x1c) - (x87)bp(b, 0x10));
    float dvy = (float)((x87)bp(b, 0x20) - (x87)bp(b, 0x14));
    float dvz = (float)((x87)bp(b, 0x24) - (x87)bp(b, 0x18));
    float astep = f.n == 0 ? 0.0f : (float)((x87)dt * (x87)bp(b, 0x0c) / (x87)f.n);
    float angle = p->circle_angle;
    for (int i = go ? f.n : 0; i > 0; i--) {
        angle = (float)((x87)angle + (x87)astep);
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        /* (radius, 0, 0) turned about z (0x2b680: the identity times the turn) */
        float a = (float)((x87)K_DEG * (x87)angle);
        float c = (float)cos((x87)a), s = (float)sin((x87)a);
        static const float id[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
        float z[4][4] = { { c, s, 0, 0 }, { -s, c, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } }, r[4][4];
        mat_mul(id, z, r);
        float v[4] = { bp(b, 0x08), 0.0f, 0.0f, 1.0f };
        mat_point(r, v, e->pos);
        place(&f, e);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        e->vel[0] = (float)((x87)bp(b, 0x10) + (x87)vx);
        e->vel[1] = (float)((x87)bp(b, 0x14) + (x87)vy);
        e->vel[2] = (float)((x87)bp(b, 0x18) + (x87)vz);
        e->vel[3] = 2.0f;
        if (!f.no_rotate) {
            float t[4];
            mat_point(f.m, e->vel, t);
            for (int k = 0; k < 4; k++) e->vel[k] = t[k];
        }
    }
    circle_turn(p, dt, bp(b, 0x0c));
}

static void emit_line_sequence(PfxPattern *p, const uint8_t *b, float dt)   /* 1006 */
{
    EmitFrame f;
    const uint8_t *st = p->settings;
    if (p->stopped || !pfx_u16(st, 0x18)) return;
    int go = emit_begin(p, dt, 0, &f);
    float dvx = (float)((x87)bp(b, 0x2c) - (x87)bp(b, 0x20));
    float dvy = (float)((x87)bp(b, 0x30) - (x87)bp(b, 0x24));
    float dvz = (float)((x87)bp(b, 0x34) - (x87)bp(b, 0x28));
    float t = p->circle_angle;   /* how far along A -> B */
    for (int i = go ? f.n : 0; i > 0; i--) {
        p->emit_acc = (float)((x87)p->emit_acc - (x87)f.inv_rate);
        PfxParticle *e = pfx_pattern_new_billboard(p, 0.0f);
        if (!e) continue;
        float dx = (float)((x87)bp(b, 0x14) - (x87)bp(b, 0x08));
        x87 dy = (x87)bp(b, 0x18) - (x87)bp(b, 0x0c);
        x87 dz = (x87)bp(b, 0x1c) - (x87)bp(b, 0x10);
        float tx = (float)((x87)dx * (x87)t), ty = (float)(dy * (x87)t);
        x87 tz = dz * (x87)t;
        e->pos[3] = 1.0f;
        e->pos[2] = (float)(tz + (x87)bp(b, 0x10));
        e->pos[0] = (float)((x87)tx + (x87)bp(b, 0x08));
        e->pos[1] = (float)((x87)ty + (x87)bp(b, 0x0c));
        x87 nt = (x87)t + (x87)bp(b, 0x38);
        t = (float)nt;
        if (nt > 1.0) {
            do nt -= 1.0; while (nt > 1.0);
            t = (float)nt;
        }
        place(&f, e);
        float vz = (float)(pfx_rand() * (x87)dvz);
        float vy = (float)(pfx_rand() * (x87)dvy);
        float vx = (float)(pfx_rand() * (x87)dvx);
        e->vel[0] = (float)((x87)bp(b, 0x20) + (x87)vx);
        e->vel[1] = (float)((x87)bp(b, 0x24) + (x87)vy);
        e->vel[2] = (float)((x87)bp(b, 0x28) + (x87)vz);
        e->vel[3] = 2.0f;
        if (!f.no_rotate) {
            float tv[4];
            mat_point(f.m, e->vel, tv);
            for (int k = 0; k < 4; k++) e->vel[k] = tv[k];
        }
    }
    p->circle_angle = t;
}

void pfx_euler_matrix(float a, float b, float c, float m[4][4]) { euler_matrix(a, b, c, m); }
void pfx_mat_mul(const float a[4][4], const float b[4][4], float out[4][4]) { mat_mul(a, b, out); }
void pfx_matrix_euler(const float m[4][4], float out[4]) { matrix_euler(m, out); }

/* ---- the table ------------------------------------------------------------------------------- */

int pfx_func_ported(uint16_t id)
{
    switch (id) {
    case PFX_EMIT_FOUNTAIN: case PFX_EMIT_FOUNTAIN_NOPOSVEL: case PFX_EMIT_FOUNTAIN_NOPOS:
    case PFX_EMIT_FOUNTAIN_QUAD: case PFX_EMIT_CIRCLE_QUAD: case PFX_TICK_GRAVITY_QUAD:
    case PFX_EMIT_FOUNTAIN_TRAIL: case PFX_TICK_GRAVITY_TRAIL:
    case PFX_EMIT_ELLIPSOID: case PFX_EMIT_LIGHTNING: case PFX_TICK_LIGHTNING:
    case PFX_EMIT_CIRCLE: case PFX_EMIT_LINE_SEQUENCE:
    case PFX_EMIT_FOUNTAIN_GEOMETRY: case PFX_TICK_GRAVITY_GEOMETRY:
    case PFX_TICK_SCALE: case PFX_TICK_ALPHA: case PFX_TICK_GENERAL: case PFX_TICK_GENERAL_GRAVITY:
    case PFX_TICK_GENERAL_GRAVITY_NOCHANGE: case PFX_TICK_GENERAL_GRAVITY_ZGRAV:
    case PFX_TICK_GRAVITY: case PFX_TICK_GRAVITY_NOCHANGE: case PFX_TICK_GRAVITY_ZGRAV:
    case PFX_KILL_AGE: case PFX_KILL_ALPHA: case PFX_KILL_SCALE:
        return 1;
    default:
        return 0;
    }
}

void pfx_func_emit(PfxPattern *p, const uint8_t *block, float dt)
{
    switch (pfx_u16(block, 0)) {
    case PFX_EMIT_FOUNTAIN: emit_fountain(p, block, dt); break;
    case PFX_EMIT_FOUNTAIN_NOPOSVEL: emit_fountain_noposvel(p, block, dt); break;
    case PFX_EMIT_FOUNTAIN_NOPOS: emit_fountain_nopos(p, block, dt); break;
    case PFX_EMIT_FOUNTAIN_QUAD: emit_fountain_quad(p, block, dt); break;
    case PFX_EMIT_CIRCLE_QUAD: emit_circle_quad(p, block, dt); break;
    case PFX_EMIT_FOUNTAIN_TRAIL: emit_fountain_trail(p, block, dt); break;
    case PFX_EMIT_ELLIPSOID: emit_ellipsoid(p, block, dt); break;
    case PFX_EMIT_LIGHTNING: emit_lightning(p, block, dt); break;
    case PFX_EMIT_CIRCLE: emit_circle(p, block, dt); break;
    case PFX_EMIT_LINE_SEQUENCE: emit_line_sequence(p, block, dt); break;
    case PFX_EMIT_FOUNTAIN_GEOMETRY: emit_fountain_geometry(p, block, dt); break;
    default: pfx_hook_func(p, block, dt, 0); break;
    }
}

void pfx_func_tick(PfxPattern *p, const uint8_t *block, float dt)
{
    switch (pfx_u16(block, 0)) {
    case PFX_TICK_SCALE: tick_scale(p, block, dt); break;
    case PFX_TICK_ALPHA: tick_alpha(p, block, dt); break;
    case PFX_TICK_GENERAL: tick_general(p, block, dt); break;
    case PFX_TICK_GENERAL_GRAVITY: tick_general_gravity(p, block, dt); break;
    case PFX_TICK_GENERAL_GRAVITY_NOCHANGE: tick_general_gravity_nochange(p, block, dt); break;
    case PFX_TICK_GENERAL_GRAVITY_ZGRAV: tick_general_gravity_zgrav(p, block, dt); break;
    case PFX_TICK_GRAVITY: tick_gravity(p, block, dt); break;
    case PFX_TICK_GRAVITY_NOCHANGE: tick_gravity_nochange(p, block, dt); break;
    case PFX_TICK_GRAVITY_ZGRAV: tick_gravity_zgrav(p, block, dt); break;
    case PFX_TICK_GRAVITY_QUAD: tick_gravity_quad(p, block, dt); break;
    case PFX_TICK_GRAVITY_TRAIL: tick_gravity_trail(p, block, dt); break;
    case PFX_TICK_LIGHTNING: tick_lightning(p, block, dt); break;
    case PFX_TICK_GRAVITY_GEOMETRY: tick_gravity_geometry(p, block, dt); break;
    default: pfx_hook_func(p, block, dt, 0); break;
    }
}

int pfx_func_kill(PfxPattern *p, const uint8_t *block, PfxParticle *e)
{
    switch (pfx_u16(block, 0)) {
    case PFX_KILL_AGE: return e->age > bp(block, 8) || e->age > e->life;
    case PFX_KILL_ALPHA: return e->alpha < bp(block, 8);
    case PFX_KILL_SCALE: return e->size < bp(block, 8);
    default: return pfx_hook_func(p, block, 0.0f, e);
    }
}
