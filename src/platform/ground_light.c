/* see ground_light.h */
#include "ground_light.h"

#include "world/actor.h"
#include "world/crowds.h"
#include "world/prop.h"
#include "world/spawner.h"
#include "anim/controller.h"

#include <math.h>
#include <string.h>

static const XbWorld *world_;
static float ambient[3];
float ground_light_time;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

/* ClTexture's texel at (u, v) (0xe25b0): DXT1 0xe21a0, 8-bit grey 0xe20b0 */
static void texel(int tex, float u, float v, float out[3])
{
    XbTexture t;
    out[0] = out[1] = out[2] = 0.5f;
    if (xbworld_texture(world_, tex, &t) != 0 || t.w < 1 || t.h < 1) return;
    int x = (int)(u * (float)t.w), y = (int)(v * (float)t.h);
    x = x < 0 ? 0 : x >= t.w ? t.w - 1 : x;
    y = y < 0 ? 0 : y >= t.h ? t.h - 1 : y;
    if (t.format == XBFMT_LIN_L8 && (uint32_t)(y * t.w + x) < t.size) {
        out[0] = out[1] = out[2] = (float)t.pixels[y * t.w + x] * (1.0f / 255.0f);
        return;
    }
    uint32_t at = (uint32_t)((y >> 2) * (t.w >> 2) + (x >> 2)) * 8u;
    if (t.format != XBFMT_DXT1 || at + 8 > t.size) return;
    const uint8_t *b = t.pixels + at;
    uint32_t c0 = (uint32_t)b[0] | (uint32_t)b[1] << 8, c1 = (uint32_t)b[2] | (uint32_t)b[3] << 8;
    float a[3] = { (float)(c0 >> 11) / 32.0f, (float)(c0 >> 5 & 63) / 64.0f, (float)(c0 & 31) / 32.0f };
    float c[3] = { (float)(c1 >> 11) / 32.0f, (float)(c1 >> 5 & 63) / 64.0f, (float)(c1 & 31) / 32.0f };
    uint32_t k = rd32(b + 4) >> ((x & 3) + (y & 3) * 4) * 2 & 3;
    for (int i = 0; i < 3; i++)
        out[i] = k == 0 ? a[i] : k == 1 ? c[i] :
                 c0 > c1 ? (k == 2 ? (2 * a[i] + c[i]) / 3 : (a[i] + 2 * c[i]) / 3) : (k == 2 ? (a[i] + c[i]) * 0.5f : 0.0f);
}

/* the swaying shade at a place: its alpha (the nearest texel) */
static float shade(int tex, const float pos[4])
{
    XbTexture t;
    float m[2][3], c[2];
    if (xbworld_texture(world_, tex, &t) != 0 || t.format != XBFMT_A8 || !xbworld_shade_matrix(world_, ground_light_time, m)) return 0.5f;
    for (int k = 0; k < 2; k++) { c[k] = m[k][0] * pos[0] + m[k][1] * pos[1] + m[k][2]; c[k] -= floorf(c[k]); }
    int x = (int)(c[0] * (float)t.w), y = (int)(c[1] * (float)t.h);
    uint32_t at = xbtex_texel_at(&t, x >= t.w ? t.w - 1 : x, y >= t.h ? t.h - 1 : y);
    return at < t.size ? (float)t.pixels[at] * (1.0f / 255.0f) : 0.5f;
}

int ground_light_at(const CollTri *t, const float pos[4], float out[3])
{
    out[0] = out[1] = out[2] = 1.0f;
    if (!world_ || !t) return 0;
    const uint8_t *h = world_->data, *c = (const uint8_t *)t;
    int16_t i;
    memcpy(&i, c + 0x4e, 2);
    uint32_t n = rd32(h + 0x20), tab = rd32(h + 0x48);
    if (!tab || i < 0 || (uint32_t)i >= n || tab + 0x54 * (n ? n : 1) > world_->size) return 0;
    const uint8_t *r = h + tab + 0x54 * (uint32_t)i;
    int32_t map = (int32_t)rd32(r + 0xc), leaves = (int32_t)rd32(r + 0x50);
    if (map != -1) {
        float d[3], s[2];
        for (int k = 0; k < 3; k++) d[k] = pos[k] - rdf(r + 4 * k);
        for (int k = 0; k < 2; k++) {
            const uint8_t *a = r + 0x10 + 0x10 * k;
            float il = rdf(a + 0xc), f = il * il * (d[0] * rdf(a) + d[1] * rdf(a + 4) + d[2] * rdf(a + 8));
            f = f >= 0.0f ? (f > 1.0f ? 1.0f : f) : 0.0f;
            s[k] = (rdf(r + 0x30 + 4 * k) * f + rdf(r + 0x38 + 4 * k)) * rdf(r + 0x40 + 4 * k) + rdf(r + 0x48 + 4 * k);
        }
        texel(map, s[0], s[1], out);
    } else if (leaves != -1) {
        out[0] = out[1] = out[2] = shade(leaves, pos);       /* (0.5 x the picture x 2) */
        return 3;
    } else {
        float u, v;
        colltri_interp(t, pos, &u, &v);
        for (int k = 0; k < 3; k++) {
            float a = (float)c[0x30 + k], b = (float)c[0x34 + k], e = (float)c[0x38 + k], q = a + (e - a) * v;
            out[k] = (q + (b - q) * u) * (1.0f / 255.0f);
        }
    }
    for (int k = 0; k < 3; k++) out[k] = out[k] >= 0.2f ? (out[k] > 1.0f ? 1.0f : out[k]) : 0.2f;
    return map != -1 ? 2 : 1;
}

/* 0x28e20 */
static void follow(Obj *o, const float c[3])
{
    for (int k = 0; k < 3; k++) o->dim[k] = 1.0f - (0.8f * (1.0f - o->dim[k]) + 0.2f * c[k]);
}

static void ground_tint(Obj *o, const CollTri *t, const float pos[4])
{
    float c[3];
    ground_light_at(t, pos, c);
    if (world_) follow(o, c);
}

/* setInitialModulationColor 0x819d0: the ground up to 250 below */
static void initial_tint(Obj *o)
{
    if (!world_ || !coll_world) return;
    CollArg a;
    memset(&a, 0, sizeof a);
    float z = o->pos.z + 0.5f, c[3];
    a.start[0] = a.end[0] = o->pos.x;
    a.start[1] = a.end[1] = o->pos.y;
    a.start[2] = z;
    a.end[2] = z - 250.0f;
    a.start[3] = a.end[3] = 1.0f;
    a.dir[2] = -250.0f;
    world_point_collision(coll_world, &a);
    if ((a.flags & 1) && a.tri) {
        float at[4] = { o->pos.x, o->pos.y, z - 250.0f * a.t, 1.0f };
        ground_light_at(a.tri, at, c);
    } else
        memcpy(c, ambient, sizeof c);
    if (o->dim[0] == 0.0f && o->dim[1] == 0.0f && o->dim[2] == 0.0f) o->dim[0] = o->dim[1] = o->dim[2] = 0.5f;
    follow(o, c);
}

static void crowd_color(const CollTri *t, const float pos[4], int32_t *light, float color[4], float uv[2], uint8_t *lit)
{
    (void)light; (void)uv; (void)lit;
    ground_light_at(t, pos, color);
}

/* determineModulationColor: the ground up to 250 below a place. A prop (0x90f60) on a light map or in the swaying shade keeps
   its own light and is drawn through that picture's texel instead (`whole`, point lights and all) */
static int ground_below(const float pos[4], float out[3])
{
    if (!world_ || !coll_world) return 0;
    CollArg a;
    memset(&a, 0, sizeof a);
    a.start[0] = a.end[0] = pos[0];
    a.start[1] = a.end[1] = pos[1];
    a.start[2] = pos[2] + 1.0f;
    a.end[2] = a.start[2] - 250.0f;
    a.start[3] = a.end[3] = 1.0f;
    a.dir[2] = -250.0f;
    world_point_collision(coll_world, &a);
    if (!(a.flags & 1) || !a.tri) { memcpy(out, ambient, sizeof ambient); return 1; }
    float at[4] = { pos[0], pos[1], a.start[2] - 250.0f * a.t, 1.0f };
    return ground_light_at(a.tri, at, out);
}

static void prop_tint(Prop *p, const float pos[4])
{
    float c[3];
    int kind = ground_below(pos, c);
    for (int k = 0; k < 3; k++) {
        p->tint[k] = kind >= 2 ? 1.0f : kind ? c[k] : p->tint[k];
        p->light[k] = kind == 2 ? c[k] : kind == 3 ? 2.0f * c[k] : 1.0f;
    }
    p->light_flag = 1;
}

static void ladder_tint(Obj *o, const float pos[4])
{
    float c[3];
    if (o->spawner && ground_below(pos, c)) memcpy(o->spawner->tint, c, sizeof c);
}

static void first_prop_tint(Obj *o, void *ctx)
{
    (void)ctx;
    if (!is_prop(o)) return;
    const float at[4] = { o->pos.x, o->pos.y, o->pos.z, 1.0f };
    prop_tint((Prop *)o, at);
}

static void first_ladder_tint(Obj *o, void *ctx)
{
    (void)ctx;
    if (o->spawner) ladder_tint(o, o->spawner->end);
}

static void first_tint(Obj *o, void *ctx)
{
    (void)ctx;
    for (int i = 0; i < 12; i++) initial_tint(o);
}

void ground_light_level(const XbWorld *w)
{
    world_ = w;
    for (int k = 0; k < 3; k++) ambient[k] = w ? rdf(w->data + 0xf0 + 4 * k) : 1.0f;
    actor_hooks.ground_tint = ground_tint;
    actor_hooks.initial_tint = initial_tint;
    crowd_hooks.ground_color = crowd_color;
    prop_hooks.tint = prop_tint;
    spawner_hooks.tint = ladder_tint;
    if (!w) return;
    /* those the level's start has made already */
    world_foreach(0x80000Eu, first_tint, NULL);
    world_foreach(1u << OBJT_PROP | 1u << OBJT_PROP2 | 1u << OBJT_BARD_PROP, first_prop_tint, NULL);
    world_foreach(1u << OBJT_SIEGE_LADDER, first_ladder_tint, NULL);
    for (int i = 0; i < crowd_manager.count; i++)
        for (CrowdInstance *in = crowd_manager.group[i].list; in; in = in->next) {
            float at[4] = { in->matrix[12], in->matrix[13], in->matrix[14], 1.0f };
            CollArg a;
            memset(&a, 0, sizeof a);
            for (int k = 0; k < 2; k++) a.start[k] = a.end[k] = at[k];
            a.start[2] = at[2] + 10.0f; a.end[2] = at[2] - 200.0f;
            a.start[3] = a.end[3] = 2.0f;
            a.dir[2] = a.end[2] - a.start[2];
            if (!coll_world) break;
            world_point_collision(coll_world, &a);
            if ((a.flags & 1) && a.tri) ground_light_at(a.tri, at, in->color);
        }
}
