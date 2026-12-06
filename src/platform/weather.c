/* Rain and snow simulation: C port of tools/formats/rainfx.py (see weather.h). */
#include "weather.h"

#include <math.h>
#include <string.h>

#define SPLASH_INTERVAL 0.0005
#define SPLASH_LIFETIME 0.5
#define SPLASH_RADIUS 60.0
#define ROT 0.70710678

static double hgt(const XbRain *g, int ix, int iy)
{
    const uint8_t *p = g->heights + 2 * ((size_t)iy + (size_t)ix * (size_t)g->ny);
    return (double)(int16_t)(p[0] | p[1] << 8) / 12.0;
}

/* SfRandf: x = x * 0x19FB4787 + 0x37ED14FF, (x & 0x7FFFFFFF) / 2^31 */
static double randf(Weather *w)
{
    w->seed = w->seed * 0x19FB4787u + 0x37ED14FFu;
    return (double)(w->seed & 0x7FFFFFFFu) / 2147483648.0;
}

double weather_impact(const XbRain *g, double x, double y)
{
    int ix = (int)((x - g->x0) * g->cells_per_unit), iy = (int)((y - g->y0) * g->cells_per_unit);
    if (ix < 0) ix = 0;
    if (ix > g->nx - 1) ix = g->nx - 1;
    if (iy < 0) iy = 0;
    if (iy > g->ny - 1) iy = g->ny - 1;
    return hgt(g, ix, iy);
}

/* ClWorld::getRainImpactHeightFromOriginDirectionVU 0x205500 */
double weather_impact_along(const XbRain *g, const double p[3], const double d[3])
{
    double sc = g->cells_per_unit, x0 = g->x0, y0 = g->y0;
    double dx = d[0] != 0 ? d[0] : 1e-7, dy = d[1] != 0 ? d[1] : 1e-7;
    double cell = 1.0 / sc;
    int ix = (int)((p[0] - x0) * sc), iy = (int)((p[1] - y0) * sc);
    double x = p[0], y = p[1], z = p[2];
    for (int n = 0; n < 4 * (g->nx + g->ny); n++) {
        if (!(ix >= 0 && ix < g->nx && iy >= 0 && iy < g->ny)) break;
        double bx = x0 + (ix + (dx > 0 ? 1 : 0)) * cell, by = y0 + (iy + (dy > 0 ? 1 : 0)) * cell;
        double tx = fabs((bx - x) / dx), ty = fabs((by - y) / dy);
        double t = tx < ty ? tx : ty;
        double zexit = z + d[2] * t;
        double hc = hgt(g, ix, iy);
        if (zexit <= hc) return hc;
        x += dx * t; y += dy * t; z = zexit;
        if (tx < ty) ix += dx > 0 ? 1 : -1;
        else iy += dy > 0 ? 1 : -1;
    }
    return p[2];
}

int weather_init(Weather *w, const XbRain *grid, double tan_half_fov, const double axis[3])
{
    memset(w, 0, sizeof *w);
    if (!grid || !grid->present) return -1;
    w->grid = grid;
    w->snow = grid->type == 1;
    w->splashes_on = !w->snow;
    w->seed = 0x58CD5D1Bu;
    w->max_drops = w->snow ? 128 : 1536;
    w->V = w->snow ? 20.0 : 30.0;
    w->R = w->snow ? 45.0 : 60.0;
    w->drop_interval = 0.0006;
    w->splash_interval = SPLASH_INTERVAL;
    w->max_splashes = WEATHER_MAX_SPLASHES;
    w->straight[2] = -1.0;
    w->slant[0] = 0.1; w->slant[1] = 0.1; w->slant[2] = -0.99;
    w->F = tan_half_fov;
    double a0 = 3 * axis[0], a1 = 3 * axis[1];
    w->side[0] = -a1; w->side[1] = a0; w->side[2] = 0.0;
    return 0;
}

/* ClRain::tick 0x281a70 / spawnSplash 0x282b00 */
void weather_tick_splashes(Weather *w, double dt, const double cam[3])
{
    int n = 0;
    for (int i = 0; i < w->splash_count; i++) {
        w->splash[i].age += dt;
        if (w->splash[i].age <= SPLASH_LIFETIME) w->splash[n++] = w->splash[i];
    }
    w->splash_count = n;
    w->t_splash += dt;
    while (w->t_splash > w->splash_interval) {
        w->t_splash -= w->splash_interval;
        if (w->splash_count >= w->max_splashes || w->splash_count >= WEATHER_MAX_SPLASHES) continue;
        double r1 = randf(w), r2 = randf(w);
        WxSplash *s = &w->splash[w->splash_count++];
        s->x = cam[0] + (r1 - 0.5) * SPLASH_RADIUS;
        s->y = cam[1] + (r2 - 0.5) * SPLASH_RADIUS;
        s->z = weather_impact(w->grid, s->x, s->y);
        s->phase = randf(w) * 0.5;
        s->age = 0.0;
        double d2 = (s->x - cam[0]) * (s->x - cam[0]) + (s->y - cam[1]) * (s->y - cam[1]) + (s->z - cam[2]) * (s->z - cam[2]);
        s->count = d2 < 200 ? 8 : d2 < 900 ? 4 : 1;
    }
}

/* spawnRainParticle 0x282e60 (createSpawnLocation 0x280760) */
static void spawn_drop(Weather *w, const double P[3], const double centre[3])
{
    double r1 = randf(w), r2 = randf(w);
    double S[3] = { centre[0] + (r1 - 0.5) * w->R, centre[1] + (r2 - 0.5) * w->R, centre[2] - 0.25 };
    double r3 = randf(w);
    double d = sqrt((S[0] - P[0]) * (S[0] - P[0]) + (S[1] - P[1]) * (S[1] - P[1]) + (S[2] - P[2]) * (S[2] - P[2]));
    S[2] = P[2] + 2.0 + d * (r3 > 1.0 ? r3 : 1.0) * w->F;
    double base[3];
    if (w->tally == 3) { memcpy(base, w->slant, sizeof base); w->tally = 0; }
    else { memcpy(base, w->straight, sizeof base); w->tally++; }
    double dv[3];
    for (int k = 0; k < 3; k++) dv[k] = base[k] + (w->snow ? 0.0 : w->wind[k]) * w->wind_strength;
    double ln = sqrt(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
    if (ln == 0) ln = 1.0;
    for (int k = 0; k < 3; k++) dv[k] /= ln;
    double h = weather_impact_along(w->grid, S, dv);
    if (S[2] <= h) return;
    double vz = w->V * fabs(dv[2]);
    double life = (S[2] - h) / (vz != 0 ? vz : 1e-9);
    if (w->snow && life > M_PI) life = M_PI;
    WxDrop *o = &w->drop[w->drop_count++];
    memcpy(o->s, S, sizeof S);
    memcpy(o->dir, dv, sizeof dv);
    o->speed = w->V; o->age = 0.0; o->life = life;
}

void weather_tick_drops(Weather *w, double dt, const double P[3], const double centre[3], const double cam_delta[3])
{
    for (int i = 0; i < w->drop_count; i++) {
        w->drop[i].age += dt;
        if (w->snow)
            for (int k = 0; k < 3; k++) w->drop[i].s[k] += cam_delta[k];
    }
    int n = 0;
    for (int i = 0; i < w->drop_count; i++)
        if (w->drop[i].age <= w->drop[i].life) w->drop[n++] = w->drop[i];
    w->drop_count = n;
    w->t_drop += dt;
    if (w->t_drop > 1.0 / 15.0) w->t_drop = 1.0 / 15.0;     /* (0x1712c8: no catching up after a rate of 0) */
    while (w->t_drop > w->drop_interval) {
        w->t_drop -= w->drop_interval;
        if (w->drop_count < w->max_drops && w->drop_count < WEATHER_MAX_DROPS) spawn_drop(w, P, centre);
    }
}

void weather_tick(Weather *w, double dt, const double P[3], const double cam_delta[3])
{
    if (dt > 0.1) dt = 0.1;     /* the game caps a frame at 0.1 s */
    if (w->splashes_on) weather_tick_splashes(w, dt, P);
    weather_tick_drops(w, dt, P, P, cam_delta);
}

void weather_drop_pos(const Weather *w, int i, double out[3])
{
    const WxDrop *d = &w->drop[i];
    double sw = w->snow ? sin(d->age * d->speed) : 0.0;
    for (int k = 0; k < 3; k++) out[k] = d->s[k] + d->dir[k] * d->speed * d->age + w->side[k] * sw;
}

/* VU random: 23-bit R; RINIT / RXOR take the low 23 bits of a float; RNEXT -> [1, 2) */
static uint32_t f2bits(double f) { float x = (float)f; uint32_t u; memcpy(&u, &x, 4); return u; }
static double vu_next(uint32_t *r)
{
    *r = ((*r << 1) | (((*r >> 4) ^ (*r >> 22)) & 1u)) & 0x7FFFFFu;
    uint32_t u = 0x3F800000u | *r;
    float f;
    memcpy(&f, &u, 4);
    return f;
}

void weather_droplets(const Weather *w, void (*fn)(void *ctx, double x, double y, double z, double a), void *ctx)
{
    for (int i = 0; i < w->splash_count; i++) {
        const WxSplash *s = &w->splash[i];
        double alpha = 48 - 96 * s->age;
        alpha = (alpha > 0 ? alpha : 0.0) / 128;
        uint32_t r = f2bits(s->x) & 0x7FFFFFu;
        r ^= f2bits(s->y) & 0x7FFFFFu;
        for (int k = 0; k < s->count; k++) {
            double a = vu_next(&r), b = vu_next(&r);
            double u = ROT * (b - a), v = -ROT * (a + b), m = s->phase * s->age;
            fn(ctx, s->x + u * m, s->y + v * m, s->z + m, alpha);
        }
    }
}

/* ---- wind (ClWind) ------------------------------------------------------------------- */

void wind_init(WxWind *w)
{
    memset(w, 0, sizeof *w);
    w->gust = 1.0;
    w->base[0] = 1.0;
}

void wind_tick(WxWind *w, double dt)
{
    w->a += dt * 0.3;
    w->b += dt * 0.2 * w->gust;
    double m = sin(w->b);
    if (m < 0) m *= 0.2;
    w->m = m;
    w->gust = m > 0.6 ? 2.0 : 1.0;
    double yaw = sin(w->a) * 0.2 * (1.0 - m), c = cos(yaw), s = sin(yaw);
    double d[3] = { w->base[0] * c - w->base[1] * s, w->base[0] * s + w->base[1] * c, w->base[2] };
    double ln = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (ln == 0) ln = 1.0;
    for (int k = 0; k < 3; k++) w->vec[k] = d[k] / ln * m;
    if (w->a > 2 * M_PI) w->a = 0.0;
    if (w->b > 2 * M_PI) w->b = 0.0;
}

/* ---- lens drops (ClLenseWater) ------------------------------------------------------- */

#define LENS_OFF 128
#define LENS_SW 640
#define LENS_SH 448

void lens_init(WxLens *l, double rate, double forward_z)
{
    memset(l, 0, sizeof *l);
    l->rate = rate; l->life = 0.6; l->xy = 8.0; l->fz = forward_z > 0 ? forward_z : 0.0;
    l->rng = l->jit = 0x12345678u;
}

static int32_t lens_next(uint32_t *x)
{
    *x = *x * 0x19FB4787u + 0x37ED14FFu;
    return (int32_t)*x;
}

void lens_tick(WxLens *l, double dt)
{
    l->t += dt;
    if (l->rate > 0) {
        double step = l->life / l->rate;
        while (step <= l->t - l->last) {
            int32_t n1 = lens_next(&l->rng), n2 = lens_next(&l->rng), n3 = lens_next(&l->rng);
            if (l->n < LENS_MAX - 1) {
                WxLensDrop *d = &l->d[l->n++];
                d->x = (int)((double)LENS_OFF / LENS_SW * fmod((double)n1, LENS_SW));
                d->y = (int)((double)LENS_OFF / LENS_SH * fmod((double)n2, LENS_SH));
                d->size0 = (n3 & 15) + 8;
                d->age = 0.0;
            }
            l->last += step;
        }
    }
    int k = 0;
    for (int i = 0; i < l->n; i++) {
        l->d[i].age += dt;
        if (l->d[i].age <= l->life) l->d[k++] = l->d[i];
    }
    l->n = k;
    l->shake += dt;
}

void lens_quads(WxLens *l, void (*fn)(void *ctx, int x, int y, int w, int h, double a), void *ctx)
{
    for (int i = 0; i < l->n; i++) {
        const WxLensDrop *d = &l->d[i];
        double t = d->age / l->life, alpha = 1 - t * t;
        int s = (int)((0.5 * t * t + 0.5) * d->size0);
        double k = t * (l->xy - 1) * (1 - l->fz) + 1;
        double wq = s * 1.0 * k;                       /* scAspectRatio: 1 assumed */
        double ox = -s / 2.0, oy = -wq / 2 + (k - 1) * s / 2;
        if (l->shake > 1 / 65.0) {
            l->shake = 0.0;
            ox += fmod((double)lens_next(&l->jit), 3);
            oy += fmod((double)lens_next(&l->jit), 3);
        }
        fn(ctx, (int)(d->x + ox), (int)(d->y + oy), s, (int)wq, alpha);
    }
}
