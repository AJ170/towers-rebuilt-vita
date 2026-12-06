/* The level's smaller object kinds (record types 4, 8, 0x10, 0x12, 0x14, 0x15, 0x1b, 0x1f) -
 * see levelobjs.h for the Xbox functions.
 *
 * All but the collision plane are ClScriptObj with a few words of their own; four of them
 * (cinematic, patrol path, music change, effect) keep ClScriptObj's vtable, so their Init is
 * ClScriptObj::Init (the script handlers and OnInit) and they have no Update. Each constructor
 * sets its kind's bit in the +0x124 word (Xbox; Obj.flags114) on top of ClScriptObj's 2:
 * 0x1000 cinematic, 0x2000 patrol path, 0x10000 sound path, 0x40000 effect, 0x80000 music
 * change, 0x200000 look-at, 0x400000 collision plane (a CCollObj: | 4).
 *
 * Record data (after the name; words):
 *   look-at, music change  position 0-2, rotation 3-5, (1, 1, 1)
 *   cinematic              0 level-start, 1 its checkpoint (the respawn id), 2-3 blend in ("Cut" /
 *                          "Lerp"), 4 its time, 5-6 blend out, 7 its time, 8 bit 0 hide, 9 -,
 *                          10 the cinematic (tag 750), 11-13 the subtitles (905 / 906 / 907),
 *                          14 asset count, 15.. the assets {index, name}
 *   patrol path            0 -, 1 point count, then x y z each (at most 32 kept)
 *   sound path             0 -, position 1-3, rotation 4-6, 7 point count, x y z each, then
 *                          the sound id and its range (a float)
 *   effect                 position 0-2, rotation 3-5, (1, 1, 1), 9 texture count, 10.. names
 *   collision plane        position 0-2, four corners 3-14, 15 a word kept at +0x2f0
 *   light                  0 kind, 1-3 position, 4 colour, 5 radius, 6-7 (kinds 3 / 4)
 * Quirks kept: a light of kind 1 or 2 makes nothing (both of the Xbox levels' lights are);
 * a cinematic's hide flag is bit 0 of a float word (1.0 = 0x3f800000: not hidden); the look-at's
 * Update counts down from the first frame, so one that SetupLookAt never set (time 0) switches
 * itself off on its first frame.
 */
#include "world/level_heap.h"
#include "levelobjs.h"
#include "machine.h"
#include "service.h"
#include "brain.h"
#include "scene.h"
#include "sound.h"
#include "actor.h"
#include "../bard/bard.h"
#include "../player/player.h"
#include "../script/lua.h"
#include "gamedata.h"

#include <math.h>
#include <string.h>

#include "platform.h"

typedef double x87;   /* the Xbox's x87 runs with 53-bit precision */

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }
static const uint8_t *rec_data(const uint8_t *record) { return record + 8 + rd32(record + 4); }

LevelStartCine level_start_cine;
void (*level_light_hook)(const LevelLight *l);

/* CYoGameData's asset lists (+0x2784): newest first, so the last asset of the bundle with that
 * name; NULL when there is none */
static const uint8_t *find_asset(const Bundle *b, uint32_t tag, uint32_t name)
{
    if (!b) return NULL;
    for (uint32_t i = b->count; i-- > 0;)
        if (bundle_tag(b, i) == tag && bundle_name(b, i) == name) return bundle_data(b, i);
    return NULL;
}

/* CEngineObj's and ClScriptObj's constructors (0x97620 / 0xbf8e0), then the kind's bits */
static void *script_kind_alloc(size_t size, const uint8_t *record, uint32_t hash, const ObjClass *cls,
                               uint32_t kind_bits)
{
    Obj *o = level_alloc(size);
    script_object_init_fields(o, record, hash);
    o->cls = cls;
    o->flags114 |= kind_bits;
    o->pos = o->rot = (Vec3){ 0, 0, 0 };
    obj_rebuild_matrix(o);
    return o;
}

static const ObjClass script_kind_class = { "ClScriptObj", script_object_init, NULL,
                                            script_object_handle_message, NULL, NULL, NULL, NULL };

/* ---- look-at points ------------------------------------------------------------------------ */

/* Update (0x8e0c0): while active (+0x110 bits 0x1000 and 0x4000) the timer runs; past the time
 * (the unrounded sum, as the x87 compares it) the object switches itself off */
static void lookat_update(Obj *o, float dt)
{
    LookAtObj *l = (LookAtObj *)o;
    if (!(o->flags101 & 0x10) || !(o->flags101 & 0x40)) return;
    x87 sum = (x87)dt + (x87)l->timer;
    l->timer = (float)sum;
    if (sum > (x87)l->time) obj_set_active(o, 0);
}

static const ObjClass lookat_class = { "ClLookAtObj", script_object_init, lookat_update,
                                       script_object_handle_message, NULL, NULL, NULL, NULL };

LookAtObj *lookat_of(Obj *o) { return o && o->cls == &lookat_class ? (LookAtObj *)o : NULL; }

Obj *lookat_create(const uint8_t *record, uint32_t hash)                       /* 0xf1f40 */
{
    const uint8_t *d = rec_data(record);
    LookAtObj *l = script_kind_alloc(sizeof *l, record, hash, &lookat_class, OBJ_IS_LOOKAT);
    l->time = 0.0f;
    l->timer = 0.0f;
    engine_set_position(&l->obj, rdf(d), rdf(d + 4), rdf(d + 8));
    engine_set_rotation(&l->obj, rdf(d + 12), rdf(d + 16), rdf(d + 20));
    return &l->obj;
}

/* wSetupLookAt's work (0x8e0a0 + the two fields): any object is switched on; the radius and
 * time go to a look-at (the Xbox writes those words whatever the object is) */
void lookat_setup(Obj *o, float radius, float time)
{
    if (!o) return;
    obj_set_active(o, 1);
    LookAtObj *l = lookat_of(o);
    if (!l) return;
    l->timer = 0.0f;
    l->radius = radius;
    l->time = time;
}

static float lookat_radius(const Obj *o)
{
    LookAtObj *l = lookat_of((Obj *)o);
    return l ? l->radius : 0.0f;
}

/* ---- cinematics ------------------------------------------------------------------------------ */

static const ObjClass cine_class = { "ClCinematicObj", script_object_init, NULL,
                                     script_object_handle_message, NULL, NULL, NULL, NULL };

CineObj *cine_obj_of(Obj *o) { return o && o->cls == &cine_class ? (CineObj *)o : NULL; }
static BardCine *cine_of(Obj *o) { CineObj *c = cine_obj_of(o); return c ? &c->cine : NULL; }

Obj *cinematic_create(const uint8_t *record, uint32_t hash, const Bundle *assets)   /* 0xf5810 */
{
    const uint8_t *d = rec_data(record);
    CineObj *c = script_kind_alloc(sizeof *c, record, hash, &cine_class, OBJ_IS_CINEMATIC);
    c->cine.obj = &c->obj;
    int32_t level_start = (int32_t)rd32(d);
    if (level_start) {   /* playLevelStartCinematic's parameters, for every level-start record */
        level_start_cine.flags = (level_start_cine.flags & ~6u) | (rd32(d + 0x20) & 1) << 2;
        level_start_cine.in = (const char *)d + 8;
        level_start_cine.out = (const char *)d + 0x14;
        level_start_cine.in_time = rdf(d + 0x10);
        level_start_cine.out_time = rdf(d + 0x1c);
    }
    /* setBRX: the cinematic (list 6) and the record's asset table */
    c->cine.brx = find_asset(assets, 750, rd32(d + 0x28));
    c->cine.assets = d + 0x3c;
    c->cine.asset_count = (int32_t)rd32(d + 0x38);
    /* setSubtitle: the three languages (lists 7 / 8 / 9), when named */
    for (int k = 0; k < 3; k++) {
        uint32_t name = rd32(d + 0x2c + 4u * (uint32_t)k);
        const uint8_t *s = name && name != 0xf ? find_asset(assets, 905u + (uint32_t)k, name) : NULL;
        if (s) c->cine.subtitle[k] = (void *)s;
    }
    /* the level-start one for the checkpoint the level starts from */
    if (level_start && (int32_t)rd32(d + 4) == gcfg_respawn_data.v[0]) level_start_cine.obj = c;
    if (!bard_cine_of) bard_cine_of = cine_of;
    return &c->obj;
}

int level_preload_start_cinematic(void)                                         /* 0xf2630 */
{
    CineObj *c = level_start_cine.obj;
    if (!c || !c->cine.brx) return 0;
    bard_preload(c->cine.brx, 1);   /* preloadCinematicAndWait (0x17730) */
    return 1;
}

int level_play_start_cinematic(void)                                            /* 0xf2640 */
{
    CineObj *c = level_start_cine.obj;
    if (!c || !c->cine.brx) return 0;
    BardCineParams p = { 0 };
    p.flags = (uint8_t)(level_start_cine.flags & 7);
    p.in = level_start_cine.in;
    p.out = level_start_cine.out;
    p.in_time = level_start_cine.in_time;
    p.out_time = level_start_cine.out_time;
    bard_cine_play(&c->cine, &p);
    return 1;
}

/* ---- patrol paths and sound paths ------------------------------------------------------------ */

static const ObjClass patrol_class = { "ClPatrolPath", script_object_init, NULL,
                                       script_object_handle_message, NULL, NULL, NULL, NULL };

/* ---- ClSoundPathObj's Update (0xc5570) and its path helper (the {points, count} view at
 * 0xc44c0: 0xc50f0 nearest point, 0xc4aa0 per-segment projections, 0xc4990 point-line
 * distance, 0xc44d0 the bend ratio). x87 values are doubles (53-bit precision on the Xbox),
 * SSE lengths / dots single floats in the Xbox's order: (x x + y y) + z z.
 * Quirks kept: the projection's along-the-segment length is sqrt(dist^2 - |P - A|^2) (the
 * operands the wrong way round: NaN unless the point is on the line), so a segment the player
 * stands beside gives a NaN point; the bend ratio works in (x, y, w), with the player's raw z in
 * the third slot of its direction; a point past the 32 kept reads 0 here (the Xbox reads the
 * object's next words). */
static float len3(const float v[4])
{
    volatile float x = v[0] * v[0], y = v[1] * v[1], z = v[2] * v[2];
    volatile float s = x + y;
    volatile float t = s + z;
    return sqrtf(t);
}

static float dot3s(const float a[4], const float b[4])
{
    volatile float x = a[0] * b[0], y = a[1] * b[1], z = a[2] * b[2];
    volatile float s = x + y;
    return s + z;
}

static float fsub(float a, float b) { return (float)((x87)a - (x87)b); }

static x87 acos_x87(float x)   /* the C library's acos (0xff834), x87 form */
{
    x87 xd = x;
    return atan2(sqrt((1.0 + xd) * (1.0 - xd)), xd);
}

static const float *path_pt(const PathObj *p, int i)
{
    static const float zero[4];
    return i >= 0 && i < PATH_POINTS ? p->point[i] : zero;
}

/* 0xc4990: the distance from P to the line through a and b (x87) */
static x87 line_dist(const float a[4], const float b[4], const float P[4])
{
    x87 dxd = (x87)b[0] - a[0], dyd = (x87)b[1] - a[1], dzd = (x87)b[2] - a[2];
    float dxf = (float)dxd, dyf = (float)dyd, dzf = (float)dzd;
    x87 L = (dxd * dxd + dyd * dyd) + (x87)dzf * dzf;
    x87 X, Y, Z;
    if (L == 0.0) {
        X = a[0]; Y = a[1]; Z = a[2];
    } else {
        x87 t = (((x87)P[0] - a[0]) * dxf + ((x87)P[1] - a[1]) * dyf + ((x87)P[2] - a[2]) * dzf) / L;
        float tf = (float)t;
        X = (x87)dxf * tf + a[0];
        Y = (x87)dyf * tf + a[1];
        Z = (x87)dzf * tf + a[2];
    }
    float ez = (float)(Z - P[2]);
    x87 ey = Y - P[1], ex = X - P[0];
    return sqrt((ex * ex + ey * ey) + (x87)ez * ez);
}

/* 0xc4aa0: per point i, the nearest place on segment i -> i+1 (proj), its distance, the
 * fraction along it, whether it falls inside the segment */
static void path_project(const PathObj *p, const float P[4], float proj[][4], float *dist, float *t,
                         uint8_t *inside)
{
    for (int i = 0; i < p->count; i++) {
        const float *a = path_pt(p, i), *b = path_pt(p, i + 1);
        if (i == p->count - 1) {   /* the last point */
            inside[i] = 0;
            memcpy(proj[i], a, 16);
            float d[4] = { fsub(a[0], P[0]), fsub(a[1], P[1]), fsub(a[2], P[2]), fsub(a[3], P[3]) };
            dist[i] = len3(d);
            continue;
        }
        float S[4] = { fsub(b[0], a[0]), fsub(b[1], a[1]), fsub(b[2], a[2]), fsub(b[3], a[3]) };
        float U[4] = { fsub(P[0], a[0]), fsub(P[1], a[1]), fsub(P[2], a[2]), fsub(P[3], a[3]) };
        float V[4] = { fsub(P[0], b[0]), fsub(P[1], b[1]), fsub(P[2], b[2]), fsub(P[3], b[3]) };
        float Sn[4], Un[4], Vn[4];
        memcpy(Sn, S, 16); memcpy(Un, U, 16); memcpy(Vn, V, 16);
        coll_normalize_xbox(Sn);
        coll_normalize_xbox(Un);
        coll_normalize_xbox(Vn);
        float negS[4] = { -S[0], -S[1], -S[2], -S[3] };
        float d1 = dot3s(Sn, Un), d2 = dot3s(negS, Vn);
        if (!(d1 >= 0.0f) || !(d2 >= 0.0f)) {   /* (NaN counts as below) */
            inside[i] = 0;
            float lu = len3(U), lv = len3(V);
            int near_a = lu < lv;
            memcpy(proj[i], near_a ? a : b, 16);
            dist[i] = near_a ? lu : lv;
            t[i] = near_a ? 0.0f : 1.0f;
            continue;
        }
        inside[i] = 1;
        dist[i] = (float)line_dist(a, b, P);
        float lu = len3(U), ls = len3(S);
        float q = (float)((x87)dist[i] * dist[i] - (x87)lu * lu);
        x87 f = sqrt((x87)q) / ls;
        float y = (float)((x87)S[1] * f), z = (float)((x87)S[2] * f), w = (float)((x87)S[3] * f);
        proj[i][0] = (float)((x87)S[0] * f + a[0]);
        proj[i][1] = (float)((x87)y + a[1]);
        proj[i][2] = (float)((x87)z + a[2]);
        proj[i][3] = (float)((x87)w + a[3]);
        t[i] = (float)f;
    }
}

/* 0xc44d0: at point idx, the share of the bend's angle the player's direction makes */
static x87 path_bend(const PathObj *p, int idx, const float P[4])
{
    const float *A = path_pt(p, idx - 1), *B = path_pt(p, idx), *C = path_pt(p, idx + 1);
    float v1[4] = { fsub(A[0], B[0]), fsub(A[1], B[1]), 0.0f, fsub(A[3], B[3]) };
    coll_normalize_xbox(v1);
    float v2[4] = { fsub(C[0], B[0]), fsub(C[1], B[1]), 0.0f, fsub(C[3], B[3]) };
    coll_normalize_xbox(v2);
    float pv[4] = { fsub(P[0], B[0]), fsub(P[1], B[1]), P[2], fsub(P[3], B[3]) };
    coll_normalize_xbox(pv);
    float n1[4] = { -v1[1], v1[0], 0.0f, 1.0f }, n2[4] = { -v2[1], v2[0], 0.0f, 1.0f };
    float s[4] = { (float)((x87)n1[0] + v2[0]), (float)((x87)n1[1] + v2[1]), v2[2], (float)((x87)v2[3] + 1.0) };
    float d[4] = { fsub(n1[0], v2[0]), fsub(n1[1], v2[1]), fsub(0.0f, v2[2]), fsub(1.0f, v2[3]) };
    if (len3(s) < len3(d))
        for (int k = 0; k < 4; k++) n1[k] = (float)((x87)n1[k] * -1.0);
    float s2[4] = { (float)((x87)n2[0] + v1[0]), (float)((x87)n2[1] + v1[1]), (float)((x87)n2[2] + v1[2]),
                    (float)((x87)n2[3] + v1[3]) };
    float d2[4] = { fsub(n2[0], v1[0]), fsub(n2[1], v1[1]), fsub(n2[2], v1[2]), fsub(n2[3], v1[3]) };
    if (len3(s2) < len3(d2))
        for (int k = 0; k < 4; k++) n2[k] = (float)((x87)n2[k] * -1.0);
    float a = dot3s(n2, pv), b = dot3s(n2, n1);
    return acos_x87(a) / acos_x87(b);
}

/* 0xc50f0: the nearest place on the path to P and its distance */
static void path_nearest(const PathObj *p, const float P[4], float out[4], float *dist)
{
    float proj[PATH_POINTS][4], d[PATH_POINTS], t[PATH_POINTS];
    uint8_t inside[PATH_POINTS + 2];
    memset(proj, 0, sizeof proj); memset(d, 0, sizeof d); memset(t, 0, sizeof t); memset(inside, 0, sizeof inside);
    path_project(p, P, proj, d, t, inside);
    int best = 0;
    for (int i = 1; i < p->count - 1; i++)
        if (d[i] < d[best]) best = i;
    int from = -1, idx = 0;
    if (best > 0 && inside[best - 1]) { from = best - 1; idx = best; }
    else if (best < p->count - 1 && inside[best + 1]) { from = best; idx = best + 1; }
    if (from < 0) {
        memcpy(out, proj[best], 16);
        *dist = d[best];
        return;
    }
    const float *b0 = proj[from], *b1 = proj[from + 1];
    float dv[4] = { fsub(b1[0], b0[0]), fsub(b1[1], b0[1]), fsub(b1[2], b0[2]), fsub(b1[3], b0[3]) };
    x87 u = path_bend(p, idx, P);
    float y = (float)((x87)dv[1] * u), z = (float)((x87)dv[2] * u), w = (float)((x87)dv[3] * u);
    out[0] = (float)((x87)dv[0] * u + b0[0]);
    out[1] = (float)((x87)y + b0[1]);
    out[2] = (float)((x87)z + b0[2]);
    out[3] = (float)((x87)w + b0[3]);
    float e[4] = { fsub(out[0], P[0]), fsub(out[1], P[1]), fsub(out[2], P[2]), fsub(out[3], P[3]) };
    *dist = len3(e);
}

/* Update (0xc5570): while on and there is a player, the sound plays at the path's nearest
 * place once the player is within +0x380 + 5 of it, follows that place, and stops beyond
 * +0x380 + 20 */
static void sound_path_update(Obj *o, float dt)
{
    (void)dt;
    PathObj *p = (PathObj *)o;
    if (!p->on || !world.player) return;
    float P[4] = { world.player->pos.x, world.player->pos.y, world.player->pos.z, 1.0f };
    float at[4], dist;
    path_nearest(p, P, at, &dist);
    if (!p->voice) {
        if ((x87)p->f380 + 5.0 < (x87)dist) return;
        p->voice = sound_play_3d((int)p->sound, 1.0f, 0.0f, at, (float)p->range, 1, 0);
    } else if ((x87)p->f380 + 20.0 < (x87)dist) {
        sound_stop(p->voice);
        p->voice = 0;
        return;
    }
    sound_set_position(p->voice, at);
}

/* for the tests: the nearest place as the Update finds it */
void sound_path_nearest(const PathObj *p, const float P[4], float out[4], float *dist) { path_nearest(p, P, out, dist); }

static const ObjClass sound_path_class = { "ClSoundPathObj", script_object_init, sound_path_update,
                                           script_object_handle_message, NULL, NULL, NULL, NULL };

PathObj *patrol_path_of(Obj *o) { return o && o->cls == &patrol_class ? (PathObj *)o : NULL; }
PathObj *sound_path_of(Obj *o) { return o && o->cls == &sound_path_class ? (PathObj *)o : NULL; }

/* the patrol path's constructor sets every point to (0, 0, 0, 1); the sound path's leaves them 0 */
static PathObj *path_alloc(const uint8_t *record, uint32_t hash, const ObjClass *cls, uint32_t bits)
{
    PathObj *p = script_kind_alloc(sizeof *p, record, hash, cls, bits);
    if (cls == &patrol_class)
        for (int i = 0; i < PATH_POINTS; i++) p->point[i][3] = 1.0f;
    return p;
}

static void path_add(PathObj *p, float x, float y, float z)   /* 0x8ed10 / 0xc56c0 */
{
    if (p->count >= PATH_POINTS) return;
    float *q = p->point[p->count++];
    q[0] = x; q[1] = y; q[2] = z; q[3] = 1.0f;
}

Obj *patrol_path_create(const uint8_t *record, uint32_t hash)                    /* 0xf1ce0 */
{
    const uint8_t *d = rec_data(record) + 4;
    PathObj *p = path_alloc(record, hash, &patrol_class, OBJ_IS_PATROL_PATH);
    int32_t n = (int32_t)rd32(d);
    d += 4;
    for (int32_t i = 0; i < n; i++, d += 12) path_add(p, rdf(d), rdf(d + 4), rdf(d + 8));
    p->obj.type = OBJT_PATROL_PATH;
    return &p->obj;
}

Obj *sound_path_create(const uint8_t *record, uint32_t hash)                     /* 0xf1d80 */
{
    const uint8_t *d = rec_data(record) + 4;
    PathObj *p = path_alloc(record, hash, &sound_path_class, OBJ_IS_SOUND_PATH);
    p->f380 = 200;
    p->f384 = 0x14;
    p->on = 1;
    engine_set_position(&p->obj, rdf(d), rdf(d + 4), rdf(d + 8));
    engine_set_rotation(&p->obj, rdf(d + 12), rdf(d + 16), rdf(d + 20));
    d += 24;
    int32_t n = (int32_t)rd32(d);
    d += 4;
    for (int32_t i = 0; i < n; i++, d += 12) path_add(p, rdf(d), rdf(d + 4), rdf(d + 8));
    p->obj.type = OBJT_SOUND_PATH;
    p->sound = rd32(d);
    p->range = (int32_t)(int64_t)rdf(d + 4);   /* _ftol (0xff7bc): toward zero */
    return &p->obj;
}

void sound_path_toggle(PathObj *p)                                               /* 0xc54a0 */
{
    p->on = !p->on;
    if (!p->on && p->voice) {
        sound_stop(p->voice);
        p->voice = 0;
    }
}

/* ---- music changes and effects --------------------------------------------------------------- */

Obj *music_change_create(const uint8_t *record, uint32_t hash)                   /* 0xf1e90 */
{
    const uint8_t *d = rec_data(record);
    Obj *o = script_kind_alloc(sizeof *o, record, hash, &script_kind_class, OBJ_IS_MUSIC_CHANGE);
    engine_set_position(o, rdf(d), rdf(d + 4), rdf(d + 8));
    engine_set_rotation(o, rdf(d + 12), rdf(d + 16), rdf(d + 20));
    return o;
}

static const ObjClass effect_class = { "ClScriptObj", script_object_init, NULL,
                                       script_object_handle_message, NULL, NULL, NULL, NULL };

EffectObj *effect_of(Obj *o) { return o && o->cls == &effect_class ? (EffectObj *)o : NULL; }

Obj *effect_create(const uint8_t *record, uint32_t hash, const Bundle *assets)   /* 0xf4dd0 */
{
    const uint8_t *d = rec_data(record);
    EffectObj *e = script_kind_alloc(sizeof *e, record, hash, &effect_class, OBJ_IS_EFFECT);
    e->obj.flags101 |= 0x10;   /* the constructor: +0x110 bit 0x1000 (on from the start) */
    int32_t n = (int32_t)rd32(d + 0x24);
    e->count = n;
    for (int32_t i = 0; i < n; i++) {   /* the textures (list 0) */
        const uint8_t *t = find_asset(assets, 300, rd32(d + 0x28 + 4u * (uint32_t)i));
        if (i < EFFECT_TEXTURES) e->texture[i] = t;
    }
    engine_set_position(&e->obj, rdf(d), rdf(d + 4), rdf(d + 8));
    engine_set_rotation(&e->obj, rdf(d + 12), rdf(d + 16), rdf(d + 20));
    /* vtable +0x64 / +0x68: the MotionManager's copy (ClScriptObj +0x140 / +0x150): the port's
     * plain script objects have none */
    return &e->obj;
}

/* ---- collision planes ------------------------------------------------------------------------- */

static int sector_on(const CollObj *k) { return !world_sector_off[k->material]; }

/* Init (0x895e0): CCollObj::Init (0xdd650), an oriented box (setCollisionType 3) from the four
 * corners and the same four pushed back along the plane's normal - the normalised cross
 * product of corner 0 - corner 1 and corner 0 - corner 3 - then the scene registration */
static void coll_plane_init(Obj *o)
{
    CollPlaneObj *c = (CollPlaneObj *)o;
    CollObj *k = &c->coll;
    script_object_init(o);
    o->flags100 &= (uint8_t)~8;
    k->radius = 0.0f;
    k->coll_type = 3;
    const float *c0 = c->corner[0], *c1 = c->corner[1], *c2 = c->corner[2], *c3 = c->corner[3];
    float a[3] = { c0[0] - c1[0], c0[1] - c1[1], c0[2] - c1[2] };
    float b[3] = { c0[0] - c3[0], c0[1] - c3[1], c0[2] - c3[2] };
    float n[3];
    n[0] = (float)((x87)b[1] * a[2] - (x87)b[2] * a[1]);
    n[1] = (float)((x87)b[2] * a[0] - (x87)a[2] * b[0]);
    n[2] = (float)((x87)a[1] * b[0] - (x87)b[1] * a[0]);
    coll_normalize_xbox(n);
    float w = 1.0f - 0.0f;
    float box[8][4] = {
        { c1[0], c1[1], c1[2], 1.0f }, { c0[0], c0[1], c0[2], 1.0f },
        { c3[0], c3[1], c3[2], 1.0f }, { c2[0], c2[1], c2[2], 1.0f },
        { c0[0] - n[0], c0[1] - n[1], c0[2] - n[2], w }, { c1[0] - n[0], c1[1] - n[1], c1[2] - n[2], w },
        { c2[0] - n[0], c2[1] - n[1], c2[2] - n[2], w }, { c3[0] - n[0], c3[1] - n[1], c3[2] - n[2], w },
    };
    collobj_set_object_aligned(k, box);
    if (coll_world) k->scene_word = scene_register(coll_world, k);
}

/* Update (0x89930): +0x110 bit 3 off; bit 0x2000 = its sector (before the move) is active; the
 * scene registration's tick; bit 0x4000 (vtable +0x34, 0x52520) = what the tick said */
static void coll_plane_update(Obj *o, float dt)
{
    (void)dt;
    CollPlaneObj *c = (CollPlaneObj *)o;
    CollObj *k = &c->coll;
    o->flags100 &= (uint8_t)~8;
    o->flags101 = (uint8_t)((o->flags101 & ~0x20) | (sector_on(k) ? 0x20 : 0));
    int seen = 0;
    if (coll_world) k->scene_word = scene_tick(coll_world, k, &seen);
    o->flags101 = (uint8_t)((o->flags101 & ~0x40) | (seen & 0xff ? 0x40 : 0));
}

static const ObjClass coll_plane_class = { "ClCollisionPlaneObj", coll_plane_init, coll_plane_update,
                                           script_object_handle_message, NULL, NULL, NULL, NULL };

CollPlaneObj *coll_plane_of(Obj *o) { return o && o->cls == &coll_plane_class ? (CollPlaneObj *)o : NULL; }

Obj *coll_plane_create(const uint8_t *record, uint32_t hash)                     /* 0xf1ff0 */
{
    const uint8_t *d = rec_data(record);
    CollPlaneObj *c = level_alloc(sizeof *c);
    Obj *o = &c->obj;
    CollObj *k = &c->coll;
    script_object_init_fields(o, record, hash);
    /* CCollObj (0xde660): +0x110 &= ~0x10 | 0xd60, +0x112 bit 3 off, +0x124 |= 6, mask 7, fall
     * speed -2, the BoundingInfo's vectors (0, 0, 0, 1) */
    o->flags100 = (uint8_t)((o->flags100 & ~0x10) | 0x60);
    o->flags101 |= 0x0d;
    o->flags102 &= (uint8_t)~0x08;
    o->flags114 |= OBJ_IS_SCRIPT | OBJ_IS_COLL | OBJ_IS_COLL_PLANE;
    o->pos = o->rot = (Vec3){ 0, 0, 0 };
    obj_rebuild_matrix(o);
    k->obj = o;
    o->coll = k;
    k->pos_w = 1.0f;
    k->coll_mask = 7;
    k->coll_class = COLL_CLASS_PLAIN;
    BoundingInfo *bi = &k->bound;
    for (int i = 0; i < 6; i++) bi->plane[i][3] = 1.0f;
    for (int i = 0; i < 8; i++) bi->corner[i][3] = 1.0f;
    bi->centre[3] = bi->box_min[3] = bi->box_max[3] = 1.0f;
    o->grav = 0.0f;
    o->fall_speed = -2.0f;
    o->cls = &coll_plane_class;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 3; j++) c->corner[i][j] = rdf(d + 12 + 12u * (uint32_t)i + 4u * (uint32_t)j);
    /* SetPosition: CCollObj's (0xde630: CEngineObj's, then UpdateBoundingInfo - empty here) */
    engine_set_position(o, rdf(d), rdf(d + 4), rdf(d + 8));
    c->f2f0 = (int32_t)rd32(d + 0x3c);
    return o;
}

/* ---- lights ----------------------------------------------------------------------------------- */

void light_create(const uint8_t *record)                                         /* 0xf2810 */
{
    const uint8_t *d = rec_data(record);
    LevelLight l;
    memset(&l, 0, sizeof l);
    l.kind = (int32_t)rd32(d);
    if (l.kind != 0 && l.kind != 3 && l.kind != 4) return;
    for (int k = 0; k < 3; k++) l.pos[k] = rdf(d + 4 + 4u * (uint32_t)k);
    l.colour = rd32(d + 0x10);
    const float scale = 1.0f / 255.0f;   /* (0x170a60) */
    l.rgb[0] = (float)(l.colour >> 24) * scale;
    l.rgb[1] = (float)(l.colour >> 16 & 0xff) * scale;
    l.rgb[2] = (float)(l.colour >> 8 & 0xff) * scale;
    l.radius = rdf(d + 0x14);
    if (l.kind == 3 || l.kind == 4) l.extra[0] = rd32(d + 0x18);
    if (l.kind == 4) l.extra[1] = rd32(d + 0x1c);
    if (level_light_hook) level_light_hook(&l);
}

/* ---- the level, the hooks, the bindings --------------------------------------------------------- */

void level_objects_reset(void)
{
    level_start_cine.obj = NULL;
}

static const char *arg_str(vaddr L, int i) { return (const char *)(vm_base + lua_tostring(L, i)); }

/* SetupLookAt (276, 0xad450): (object, radius, seconds) */
static int b_setup_lookat(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 3) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3))
        return 0;
    Obj *o = get_obj(arg_str(L, 1));
    float radius = lua_tonumber(L, 2), time = lua_tonumber(L, 3);
    lookat_setup(o, radius, time);   /* (the Xbox does not check for a missing object) */
    return 0;
}

/* ToggleSoundPath (108, 0xb3d30): (object) - a sound path (+0x124 bit 16) only */
static int b_toggle_sound_path(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 1) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *o = get_obj(arg_str(L, 1));
    PathObj *p = sound_path_of(o);
    if (o && (o->flags114 & OBJ_IS_SOUND_PATH) && p) sound_path_toggle(p);
    return 0;
}

/* CBrain::Goto (0x53c50, through EventManager::EventGoto 0xc61d0): the brain's goto request
 * (and its path-finding helper) ended if they are its own, then a BrainGotoService request
 * (0xb71b0) to the object, path finding on, die condition 4 */
static void brain_goto(Brain *b, Obj *target, int walk, int trigger, float stop, int strafe, int snap)
{
    Request *g = b->goto_req;
    if (g) {
        Request *a = b->aux_req;
        if (!REQ_DEAD(g) && REQ_TYPE(g) == SVC_BRAIN_GOTO && a && a->master == b->body) a->b0 |= 0x40;
        if (g->u.brain_ai.brain == b && g->master == b->body) g->b0 |= 0x40;
    }
    b->goto_req = brain_goto_obj_create(stop, b, target, walk, 1, 4, trigger, strafe, snap);
}

/* MotionManager::Follow (0xc2940): the movement request kept when it is still the master's and a
 * FollowService one (its target and numbers replaced), else ended and a new one made
 * (0xbf760: lifetime 0, die condition 4) */
static void motion_follow(MotionManager *mm, Obj *target, float range, float max_speed, float accel,
                          int trigger)
{
    if (mm->move && mm->move->master != mm->master) mm->move = NULL;
    Request *r = mm->move;
    if (r && REQ_TYPE(r) != SVC_FOLLOW) {
        r->b0 |= 0x40;
        mm->move = NULL;
    }
    r = mm->move;
    if (!r) {
        if (target) mm->move = follow_create(target, accel, max_speed, range, mm->master, 0.0f, 4, trigger);
        return;
    }
    r->u.follow.target_obj = target;
    r->u.follow.accel = accel;
    r->u.follow.max_speed = max_speed;
    r->u.follow.range = range;
    r->u.follow.trigger = trigger;
}

/* ObjectGoto (18, 0xa5240): (object, target, walk, trigger number, stop distance, strafe, snap) -
 * the object's brain walks to the target (EventGoto). The Xbox does not check the object or its
 * brain (it reads through NULL); the port skips those. */
static int b_object_goto(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 7) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2))
        return 0;
    for (int i = 3; i <= 7; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    Obj *o = get_obj(arg_str(L, 1)), *t = get_obj(arg_str(L, 2));
    int walk = lua_f2i(lua_tonumber(L, 3)), trigger = lua_f2i(lua_tonumber(L, 4));
    float stop = lua_tonumber(L, 5);
    int strafe = lua_f2i(lua_tonumber(L, 6));
    float sn = lua_tonumber(L, 7);
    int snap = !(sn == 0.0f);   /* (NaN: 1) */
    if (!t) return 0;
    if (!o || !o->brain) { plat_log(PLAT_LOG_WARN, "ObjectGoto: '%s' has no brain", arg_str(L, 1)); return 0; }
    brain_goto(o->brain, t, walk, trigger, stop, strafe, snap);
    return 0;
}

/* PatrolToNextPoint (186, 0xac150): (patrol path, object, point index, walk, trigger number) -
 * the path object is moved to its point (its SetPosition; the index unchecked), then a character
 * (+0x124 bit 9) walks to it (EventGoto: stop 4, no strafing, snap on) and another script object
 * (+0x124 bit 1) follows it with its MotionManager (range 1, speed 20, acceleration 3); the
 * trigger number goes with either. Not checked on the Xbox: the path (the port skips a missing
 * one or an index past the 32 points). The port's plain script objects have no MotionManager:
 * nothing follows for them. */
static int b_patrol_to_next_point(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 5) || !script_verify_arg_type(L, LUA_TSTRING, 1) ||
        !script_verify_arg_type(L, LUA_TSTRING, 2) || !script_verify_arg_type(L, LUA_TNUMBER, 3) ||
        !script_verify_arg_type(L, LUA_TNUMBER, 5))
        return 0;
    Obj *path = get_obj(arg_str(L, 1)), *o = get_obj(arg_str(L, 2));
    int point = lua_f2i(lua_tonumber(L, 3));
    int walk = lua_f2i(lua_tonumber(L, 4));
    int trigger = lua_f2i(lua_tonumber(L, 5));
    if (!o) return 0;
    if (!path || point < 0 || point >= PATH_POINTS) {
        plat_log(PLAT_LOG_WARN, "PatrolToNextPoint: no point %d on '%s'", point, arg_str(L, 1));
        return 0;
    }
    /* getPoint (0x8ecd0) reads the object's +0x170 table whatever it is: a patrol path here */
    PathObj *p = patrol_path_of(path);
    if (!p) p = sound_path_of(path);
    if (!p) { plat_log(PLAT_LOG_WARN, "PatrolToNextPoint: '%s' is not a path", path->name); return 0; }
    const float *q = p->point[point];
    obj_set_position(path, q[0], q[1], q[2]);   /* (0x181c0: vtable +0x28) */
    if (o->flags114 & OBJ_IS_ACTOR) {
        if (o->brain) brain_goto(o->brain, path, walk, trigger, 4.0f, 0, 1);
        else plat_log(PLAT_LOG_WARN, "PatrolToNextPoint: '%s' has no brain", o->name);
    } else if ((o->flags114 & OBJ_IS_SCRIPT) && o->motion) {
        motion_follow(o->motion, path, 1.0f, 20.0f, 3.0f, trigger);
    }
    return 0;
}

void level_objects_bindings_install(void)
{
    lua_lib[276] = b_setup_lookat;
    lua_lib[108] = b_toggle_sound_path;
    lua_lib[18] = b_object_goto;
    lua_lib[186] = b_patrol_to_next_point;
    bard_cine_of = cine_of;
    player_hooks.lookat_radius = lookat_radius;
}
