/* Weapon trails: see trails.h. */
#include "trails.h"

#include <math.h>
#include <string.h>

#include "pfx.h"
#include "world/gamedb.h"

typedef double D;

WeaponTrail weapon_trail[TRAIL_MAX];
int weapon_trail_live;
uint8_t weapon_trails_on = 1;
const float (*(*weapon_trail_drawn)(const Obj *))[4];

#define SAMPLE_TIME 0.0333333351f       /* 0x1706e0 */
#define TIME_MAX    0.25f               /* 0x170580 */
#define FADE_AHEAD  (SAMPLE_TIME * 0.1f)/* 0x201118 */
#define REFLECTED   0.3375f             /* 0x170740 */

void weapon_trails_reset(void)
{
    memset(weapon_trail, 0, sizeof weapon_trail);
    weapon_trail_live = 0;
}

WeaponTrail *weapon_trail_get(uint32_t owner, int hero)
{
    int first = hero ? 0 : 3;
    for (int i = first; i < TRAIL_MAX; i++)
        if (weapon_trail[i].live && !weapon_trail[i].dying && weapon_trail[i].owner == owner) return &weapon_trail[i];
    for (int i = first; i < TRAIL_MAX; i++) {
        WeaponTrail *t = &weapon_trail[i];
        if (t->live) continue;
        t->owner = owner;
        t->due = 0;
        t->acc = 0.0f;
        t->count = 0;
        t->live = 1;
        t->updated = t->dying = 0;
        for (int k = 0; k < TRAIL_SAMPLES; k++) t->s[k].age = 0.0f;
        return t;
    }
    return NULL;
}

void weapon_trail_add(WeaponTrail *t, const float base[3], const float tip[3])
{
    int k;
    if (!t->count) {
        t->s[0].age = 0.0f;
        memcpy(t->s[0].base, base, 12);
        memcpy(t->s[0].tip, tip, 12);
        t->count = 2;
        t->due = 0;
    } else if (t->due) {
        t->due = 0;
        t->count++;
        if (t->count == TRAIL_SAMPLES) t->dying = 1;
    }
    k = t->count - 1;
    t->s[k].age = 0.0f;
    memcpy(t->s[k].base, base, 12);
    memcpy(t->s[k].tip, tip, 12);
}

/* D3DXVec4Transform (0xff200) of (0, y, 0, 1): ((x r0 + y r1) + z r2) + w r3 */
static void along_y(const float m[4][4], float y, float out[3])
{
    for (int c = 0; c < 3; c++) {
        volatile float a = 0.0f * m[0][c], b = y * m[1][c], d = 0.0f * m[2][c];
        volatile float s = a + b;
        s = s + d;
        out[c] = s + m[3][c];
    }
}

static int hero_holds(const Obj *o) { return o->parent && (o->parent->type == 1 || o->parent->type == 2); }

static void one_colour(WeaponTrail *t, uint32_t c, uint32_t base_alpha)
{
    uint8_t v[4] = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16), (uint8_t)(c >> 24) };
    memcpy(t->tip_new, v, 4);
    memcpy(t->tip_old, v, 4);
    v[3] = (uint8_t)base_alpha;
    memcpy(t->base_new, v, 4);
    memcpy(t->base_old, v, 4);
}

void weapon_trail_update(const Obj *w, uint32_t colour, float seconds, float length)
{
    if (!weapon_trails_on || !w) return;
    int given = colour != 0 || seconds != 0.0f;
    const WeaponRecord *r = NULL;
    float from = 0.0f, to = length;
    if (!(length > 0.0f)) {
        r = weapon_db_record(w->weapon_id);
        if (!r) return;
        to = r->trail_max_extents;
        from = r->trail_min_extents;
        seconds = r->trail_duration;
    }
    if (!(seconds > 0.0f)) return;
    if (!given && !r) return;
    WeaponTrail *t = weapon_trail_get(w->hash, hero_holds(w));
    if (!t) return;
    t->updated = 1;
    if (given) one_colour(t, colour, (colour >> 24) / 10);
    else       /* (the record's colours are whole numbers: the low byte of each word) */
        for (int k = 0; k < 4; k++) {
            uint32_t v[4];
            for (int j = 0; j < 4; j++) memcpy(&v[j], &r->trail_rgba[j][k], 4);
            t->tip_new[k] = (uint8_t)v[0];
            t->base_new[k] = (uint8_t)v[1];
            t->tip_old[k] = (uint8_t)v[2];
            t->base_old[k] = (uint8_t)v[3];
        }
    t->time = seconds > TIME_MAX ? TIME_MAX : seconds;
    float base[3], tip[3];
    const float (*m)[4] = weapon_trail_drawn ? weapon_trail_drawn(w) : NULL;
    if (!m) m = (const float (*)[4])w->matrix;
    along_y(m, from, base);
    along_y(m, to, tip);
    weapon_trail_add(t, base, tip);
}

void weapon_trail_shot(const Obj *o, uint32_t colour, float seconds, float from, float to, float twist)
{
    if (!weapon_trails_on || !o) return;
    WeaponTrail *t = weapon_trail_get(o->hash, hero_holds(o));
    if (!t) return;
    one_colour(t, colour, colour >> 24);
    t->updated = 1;
    t->time = seconds > TIME_MAX ? TIME_MAX : seconds;
    /* move 3 along x, turn about x, the shot's matrix */
    float c = (float)cos((D)twist), s = (float)sin((D)twist);
    const float move[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 3, 0, 0, 1 } };
    const float turn[4][4] = { { 1, 0, 0, 0 }, { 0, c, s, 0 }, { 0, -s, c, 0 }, { 0, 0, 0, 1 } };
    float a[4][4], m[4][4];
    pfx_mat_mul(move, turn, a);
    pfx_mat_mul((const float (*)[4])a, (const float (*)[4])o->matrix, m);
    float base[3], tip[3];
    along_y((const float (*)[4])m, from, base);
    along_y((const float (*)[4])m, to, tip);
    weapon_trail_add(t, base, tip);
}

void weapon_trails_tick(float dt)
{
    weapon_trail_live = 0;
    for (int i = 0; i < TRAIL_MAX; i++) {
        WeaponTrail *t = &weapon_trail[i];
        if (!t->live) continue;
        if (t->count < 1 || !(t->s[t->count - 1].age < t->time)) { t->live = 0; continue; }
        if (!t->updated) t->dying = 1;
        t->acc = (float)((D)dt + t->acc);
        if (t->acc > SAMPLE_TIME) {
            t->due = 1;
            t->acc = (float)((D)t->acc - (D)(int32_t)((D)t->acc / SAMPLE_TIME) * SAMPLE_TIME);
        }
        for (int k = 0; k < t->count; k++) t->s[k].age = (float)((D)dt + t->s[k].age);
        weapon_trail_live++;
        t->updated = 0;
    }
}

/* ---- the strip ------------------------------------------------------------------------------ */

/* the curve's nodes for 1-4 samples: 0 .. 1 evenly (0x1706c4) */
static const float node[5][4] = {
    { 0 }, { 0 }, { 0, 1 }, { 0, 0.5f, 1 }, { 0, 0.333333343f, 0.666666687f, 1 },
};

/* the weights of the n samples back from the newest one at u (Lagrange) */
static void weights(int n, float u, float w[4])
{
    for (int j = 0; j < n; j++) {
        float p = 1.0f, q = 1.0f;
        for (int k = 0; k < n; k++)
            if (k != j) { p *= u - node[n][k]; q *= node[n][j] - node[n][k]; }
        w[j] = p / q;
    }
}

void weapon_trail_curve(const WeaponTrail *t, int i, float u, float tip[3], float base[3])
{
    float w[4];
    int n = i + 1 > 4 ? 4 : i + 1;
    weights(n, u, w);
    for (int c = 0; c < 3; c++) {
        tip[c] = base[c] = 0.0f;
        for (int j = 0; j < n; j++) {
            tip[c] += t->s[i - j].tip[c] * w[j];
            base[c] += t->s[i - j].base[c] * w[j];
        }
    }
}

static TrailVert *point(TrailVert *v, const float p[3], const uint8_t now[4], const uint8_t old[4], float f, float fade)
{
    memcpy(v->pos, p, 12);
    for (int k = 0; k < 3; k++) v->rgba[k] = (uint8_t)((float)now[k] * (1.0f - f) + (float)old[k] * f);
    v->rgba[3] = (uint8_t)(((float)now[3] * (1.0f - f) + (float)old[3] * f) * fade);
    return v + 1;
}

int weapon_trails_build(TrailVert *out, int reflected)
{
    if (!weapon_trail_live) return 0;
    TrailVert *v = out;
    for (int i = 0; i < TRAIL_MAX; i++) {
        const WeaponTrail *t = &weapon_trail[i];
        if (!t->live || t->count < 2) continue;
        float step = 1.0f / (float)(10 * t->count - 10);       /* (along the whole trail: its colours) */
        float ustep = t->count < 4 ? step : 1.0f / 30.0f;
        float f = 0.0f, u = 0.0f;
        int first = 1, sub = 0;
        for (int k = t->count - 1; k > 0;) {
            float fade = 1.0f - (FADE_AHEAD + t->s[k].age) / t->time;
            if (fade < 0.0f) fade = 0.0f;
            if (reflected) fade *= REFLECTED;
            if (v - out < 0xffd) {
                float tip[3], base[3];
                weapon_trail_curve(t, k, u, tip, base);
                if (first && v > out) { *v = v[-1]; v++; }      /* (from the last trail to this one) */
                v = point(v, tip, t->tip_new, t->tip_old, f > 1.0f ? 1.0f : f, fade);
                if (first && v > out) { *v = v[-1]; v++; }
                v = point(v, base, t->base_new, t->base_old, f > 1.0f ? 1.0f : f, fade);
            }
            first = 0;
            u += ustep;
            f += step;
            if (++sub > 10) { k--; sub = 0; u = 0.0f; }
            if (!(fade > 0.0f)) break;
        }
    }
    return (int)(v - out);
}
