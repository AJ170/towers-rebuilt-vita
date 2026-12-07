/* ClProp (see prop.h). Written from the PS2 functions; where the Xbox differs the port follows
 * the Xbox (its fields are 0x10 further on from +0x410; its flags +0x5dc / +0x5dd are one word
 * +0x5ec; it reads the who-can-hit mask and the KD attack test as the PS2 does). */
#include "world/level_heap.h"
#include "prop.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bodies.h"
#include "blast.h"
#include "gameobj.h"
#include "machine.h"
#include "pathmap.h"
#include "pickup.h"
#include "progression.h"
#include "scene.h"
#include "sound.h"
#include "triggers.h"
#include "../fx/pfx.h"
#include "../player/player.h"
#include "platform.h"

typedef double D;

PropHooks prop_hooks;
const Bundle *prop_assets;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

int is_prop(const Obj *o) { return o && o->cls == &prop_class; }

/* the flags word: bit 0 lives in obj.targetable (the encounter and SetPropIsTargettable use it) */
static uint32_t pf(const Prop *p) { return (p->flags & ~1u) | (p->obj.targetable & 1u); }
static void pf_set(Prop *p, uint32_t f)
{
    p->flags = f & ~1u;
    p->obj.targetable = (uint8_t)((p->obj.targetable & ~1u) | (f & 1u));
}

static int prop_state(const Prop *p) { return (int)(pf(p) >> PROPF_STATE_SHIFT & 3); }

/* ---- ClStaticPropData ("prxb") ----------------------------------------------------------- */

int static_prop_parts(const uint8_t *d) { return d ? (int)rd32(d + 0xc) : 0; }

/* getSubObjectMatrix (0x3d9c0): the part's 3 x 3 rows and translation (part words 0-11), the
 * fourth column (0, 0, 0, 1) */
void static_prop_part_matrix(const uint8_t *d, int i, float m[4][4])
{
    if (!d || i >= static_prop_parts(d)) return;
    const uint8_t *part = d + rd32(d + 0x10 + 4u * (uint32_t)i);
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 3; c++) m[r][c] = rdf(part + 4u * (uint32_t)(3 * r + c));
        m[r][3] = r == 3 ? 1.0f : 0.0f;
    }
}

/* getBBox (0x3da30): the 8 corners at +0x90 in the order 5 4 0 1 7 6 2 3, w = 1 */
void static_prop_bbox(const uint8_t *d, float c[8][4])
{
    static const int order[8] = { 5, 4, 0, 1, 7, 6, 2, 3 };
    for (int k = 0; k < 8; k++) {
        const uint8_t *s = d + 0x90 + 0x10u * (uint32_t)order[k];
        c[k][0] = rdf(s); c[k][1] = rdf(s + 4); c[k][2] = rdf(s + 8); c[k][3] = 1.0f;
    }
}

float static_prop_scale(const uint8_t *d) { return rdf(d + 0x114); }

/* ---- the math the Xbox does with D3DX (single precision, SSE) ----------------------------- */

/* D3DXVec4Transform (0xff200): v (x, y, z, w) times the matrix rows */
static void vec4_transform(float out[4], const float v[4], const float m[4][4])
{
    float r[4];
    for (int c = 0; c < 4; c++) {
        volatile float a = v[0] * m[0][c];
        volatile float b = v[1] * m[1][c];
        volatile float s = a + b;
        volatile float e = v[2] * m[2][c];
        volatile float s2 = s + e;
        volatile float f = v[3] * m[3][c];
        r[c] = s2 + f;
    }
    memcpy(out, r, sizeof r);
}

/* ---- CEngineObj::SetPosition / SetRotation as the Xbox works them (0x977a0 / 0x97860): the
 * matrix starts as the identity, is multiplied by the rotation (0x25800: FSINCOS of each angle
 * stored as floats, the products in x87 registers - double here - rounded once per cell), then
 * by the translation (0x1ff40), both through D3DXMatrixMultiply (single precision, the zeros'
 * signs as it leaves them). transform.c's obj_rebuild_matrix is a float step off now and then. */
static void prop_rebuild_matrix(Obj *o)
{
    float cx = (float)cos((D)o->rot.x), sx = (float)sin((D)o->rot.x);
    float cy = (float)cos((D)o->rot.y), sy = (float)sin((D)o->rot.y);
    float cz = (float)cos((D)o->rot.z), sz = (float)sin((D)o->rot.z);
    float r[4][4] = { { 0 } };
    r[0][0] = cz * cy;
    r[0][1] = sz * cy;
    r[0][2] = -sy;
    D czsy = (D)cz * sy, szsy = (D)sz * sy;
    r[1][0] = (float)((D)sx * czsy - (D)sz * cx);
    r[1][1] = (float)((D)sx * szsy + (D)cz * cx);
    r[1][2] = cy * sx;
    r[2][0] = (float)(czsy * cx + (D)sz * sx);
    r[2][1] = (float)(szsy * cx - (D)cz * sx);
    r[2][2] = cy * cx;
    r[3][3] = 1.0f;
    static const float id[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    float m1[4][4];
    pfx_mat_mul(id, (const float (*)[4])r, m1);
    float t[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { o->pos.x, o->pos.y, o->pos.z, 1.0f } };
    pfx_mat_mul((const float (*)[4])m1, (const float (*)[4])t, o->matrix);
}

static void prop_engine_set_position(Obj *o, float x, float y, float z)
{
    o->pos = (Vec3){ x, y, z };
    ((Prop *)o)->coll.pos_w = 1.0f;
    prop_rebuild_matrix(o);
}

static void prop_engine_set_rotation(Obj *o, float x, float y, float z)
{
    o->rot = (Vec3){ x, y, z };
    prop_rebuild_matrix(o);
}

/* ---- BoundingInfo ----------------------------------------------------------------------- */

/* the constructor (0x6aee0): planes, corners, centre, box (0, 0, 0, 1), the rest 0 */
static void bound_construct(BoundingInfo *b, float *radius_xy)
{
    memset(b, 0, sizeof *b);
    for (int i = 0; i < 6; i++) b->plane[i][3] = 1.0f;
    for (int i = 0; i < 8; i++) b->corner[i][3] = 1.0f;
    b->centre[3] = b->box_min[3] = b->box_max[3] = 1.0f;
    *radius_xy = 0.0f;
}

/* the corners' box and the two radii (0x6a9d0, the end of setObjectAligned) */
static void bound_box_from_corners(BoundingInfo *b, float *radius_xy)
{
    float mn[3], mx[3];
    for (int c = 0; c < 3; c++) {
        mn[c] = b->corner[0][c] < b->corner[1][c] ? b->corner[0][c] : b->corner[1][c];
        mx[c] = b->corner[0][c] < b->corner[1][c] ? b->corner[1][c] : b->corner[0][c];
        if (!(b->corner[1][c] < b->corner[0][c])) mn[c] = b->corner[0][c];
        if (!(b->corner[0][c] < b->corner[1][c])) mx[c] = b->corner[0][c];
        for (int k = 2; k < 8; k++) {
            float v = b->corner[k][c];
            if (v < mn[c]) mn[c] = v;
            if (mx[c] < v) mx[c] = v;
        }
    }
    b->box_min[0] = mn[0]; b->box_min[1] = mn[1]; b->box_min[2] = mn[2]; b->box_min[3] = 1.0f;
    b->box_max[0] = mx[0]; b->box_max[1] = mx[1]; b->box_max[2] = mx[2]; b->box_max[3] = 1.0f;
    /* the half sizes stored as floats, the sums of squares in SSE single precision */
    float hx = (mx[0] - mn[0]) * 0.5f, hy = (mx[1] - mn[1]) * 0.5f, hz = (mx[2] - mn[2]) * 0.5f;
    volatile float xx = hx * hx, yy = hy * hy, zz = hz * hz;
    volatile float xy = xx + yy;
    volatile float xyz = xy + zz;
    *radius_xy = (float)sqrt((D)xy);
    b->sphere_radius = (float)sqrt((D)xyz);
}

/* setObjectAligned (0x6b020): the corners as given, their mean as the centre (summed in
 * order), the six face planes from three corners each (0x172568), then the box */
void bound_set_object_aligned(BoundingInfo *b, float *radius_xy, const float c[8][4])
{
    static const uint8_t face[6][3] = { { 0, 1, 2 }, { 4, 5, 6 }, { 1, 4, 7 }, { 5, 0, 3 },
                                        { 5, 4, 1 }, { 3, 2, 7 } };
    float s[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int k = 0; k < 8; k++) {
        memcpy(b->corner[k], c[k], 16);
        for (int i = 0; i < 4; i++) s[i] = b->corner[k][i] + s[i];
    }
    for (int i = 0; i < 4; i++) b->centre[i] = s[i] * 0.125f;
    b->sphere_radius = 0.0f;
    for (int f = 0; f < 6; f++) {
        const float *p0 = b->corner[face[f][0]], *p1 = b->corner[face[f][1]], *p2 = b->corner[face[f][2]];
        float e1[3] = { p0[0] - p1[0], p0[1] - p1[1], p0[2] - p1[2] };
        float e2[3] = { p1[0] - p2[0], p1[1] - p2[1], p1[2] - p2[2] };
        float *n = b->plane[f];
        if (e2[0] + e1[0] == 0.0f && e2[1] + e1[1] == 0.0f && e2[2] + e1[2] == 0.0f) {
            n[0] = n[1] = n[2] = n[3] = 1.0f;
        } else {
            n[3] = 0.0f;   /* (the cross product in x87 registers, rounded once) */
            n[0] = (float)((D)e2[2] * e1[1] - (D)e2[1] * e1[2]);
            n[1] = (float)((D)e1[2] * e2[0] - (D)e2[2] * e1[0]);
            n[2] = (float)((D)e2[1] * e1[0] - (D)e1[1] * e2[0]);
            coll_normalize_xbox(n);
        }
        volatile float a = p0[0] * n[0], bb = p0[1] * n[1], cc = p0[2] * n[2];
        volatile float ab = a + bb;
        b->plane_d[f] = -(ab + cc);
    }
    bound_box_from_corners(b, radius_xy);
}

/* setAxisAligned(ClVector *) (0x6a3f0): the box round the 8 points, its corners, centre and
 * radii (the face planes stay) */
void bound_set_axis_aligned(BoundingInfo *b, float *radius_xy, const float c[8][4])
{
    float mn[3], mx[3];
    for (int i = 0; i < 3; i++) {
        mn[i] = c[0][i]; mx[i] = c[0][i];
        if (c[1][i] < c[0][i]) mn[i] = c[1][i];
        if (c[0][i] < c[1][i]) mx[i] = c[1][i];
        for (int k = 2; k < 8; k++) {
            if (c[k][i] < mn[i]) mn[i] = c[k][i];
            if (mx[i] < c[k][i]) mx[i] = c[k][i];
        }
    }
    b->centre[3] = 1.0f;
    b->centre[0] = (mx[0] + mn[0]) * 0.5f;
    b->centre[1] = (mx[1] + mn[1]) * 0.5f;
    b->centre[2] = (mn[2] + mx[2]) * 0.5f;
    const float cc[8][3] = {
        { mn[0], mn[1], mn[2] }, { mn[0], mn[1], mx[2] }, { mn[0], mx[1], mn[2] }, { mn[0], mx[1], mx[2] },
        { mx[0], mn[1], mn[2] }, { mx[0], mn[1], mx[2] }, { mx[0], mx[1], mn[2] }, { mx[0], mx[1], mx[2] },
    };
    for (int k = 0; k < 8; k++) {
        b->corner[k][0] = cc[k][0]; b->corner[k][1] = cc[k][1]; b->corner[k][2] = cc[k][2];
        b->corner[k][3] = 1.0f;
    }
    /* (as 0x6a1f0: the half sizes across stay in x87 registers, the one up is stored first) */
    D hx = ((D)mx[0] - mn[0]) * 0.5, hy = ((D)mx[1] - mn[1]) * 0.5;
    float hz = (float)(((D)mx[2] - mn[2]) * 0.5);
    D xx = hx * hx, yy = hy * hy;
    *radius_xy = (float)sqrt(xx + yy);
    b->sphere_radius = (float)sqrt(((D)hz * hz + xx) + yy);
    b->box_min[0] = mn[0]; b->box_min[1] = mn[1]; b->box_min[2] = mn[2]; b->box_min[3] = 1.0f;
    b->box_max[0] = mx[0]; b->box_max[1] = mx[1]; b->box_max[2] = mx[2]; b->box_max[3] = 1.0f;
}

/* setAxisAligned(6 floats) (0x6a1f0) on a bounding info that is not the collision part's */
static void bound_set_box(BoundingInfo *b, float *radius_xy, float x0, float x1, float y0,
                          float y1, float z0, float z1)
{
    CollObj tmp;
    memcpy(&tmp.bound, b, sizeof *b);
    collobj_set_axis_aligned(&tmp, x0, x1, y0, y1, z0, z1);
    memcpy(b, &tmp.bound, sizeof *b);
    *radius_xy = tmp.radius_xy;
}

/* ---- the asset lists (CYoGameData +0x2784: 0 textures, 1 static props, 2 meshes, 3
 * animation sets; newest first, so the last asset of the bundle with that name is found) --- */

static const uint8_t *find_asset(uint32_t tag, uint32_t name)
{
    const Bundle *b = prop_assets;
    if (!b) return NULL;
    for (uint32_t i = b->count; i-- > 0;)
        if (bundle_tag(b, i) == tag && bundle_name(b, i) == name) return bundle_data(b, i);
    return NULL;
}

/* ---- construction ---------------------------------------------------------------------- */

void prop_construct(Prop *p)
{
    Obj *o = &p->obj;
    /* CCollObj (0xde660) */
    o->flags102 &= (uint8_t)~0x08;
    o->flags114 |= OBJ_IS_SCRIPT | OBJ_IS_COLL;
    o->flags100 = (uint8_t)((o->flags100 & ~0x10) | 0x60);
    o->flags101 |= 0x0d;
    p->coll.obj = o;
    o->coll = &p->coll;
    p->coll.coll_type = 0;
    p->coll.coll_mask = 7;
    p->coll.radius = 0.0f;
    p->coll.coll_class = COLL_CLASS_PLAIN;
    p->coll.pos_w = 1.0f;
    bound_construct(&p->coll.bound, &p->coll.radius_xy);
    bound_construct(&p->draw_bound, &p->draw_radius_xy);
    o->grav = 0.0f;
    o->fall_speed = -2.0f;
    /* ClGameObj (0x8cf70) */
    gameobj_init_fields(o);
    o->turn_speed = 80.0f;
    o->water_height = FLT_MAX;
    o->weapon_damage = 1;
    for (int i = 0; i < 2; i++) {
        o->bounds_pt[i][0] = o->bounds_pt[i][1] = o->bounds_pt[i][2] = 0.0f;
        o->bounds_pt[i][3] = 1.0f;
    }
    /* ClProp (0x8fd80) */
    p->static_data = NULL;
    p->pending_stage = 0;
    memset(p->stage_data, 0, sizeof p->stage_data);
    p->destroyed_data = NULL;
    p->piece_matrix = NULL;
    p->piece_pfx = NULL;
    p->tint[0] = p->tint[1] = p->tint[2] = p->tint[3] = 1.0f;
    p->light[0] = 0.0f;
    p->coll.mass = -1.0f;
    p->alpha = 1.0f;
    p->ctl = NULL;
    p->anim_set = p->mesh = p->static_asset = p->destroyed_asset = NULL;
    memset(p->tex, 0, sizeof p->tex);
    p->piece_particle = -1;
    memset(p->stage_asset, 0, sizeof p->stage_asset);
    memset(p->diffuse_broken, 0, sizeof p->diffuse_broken);
    memset(p->gloss_broken, 0, sizeof p->gloss_broken);
    p->fade_time = p->fade_length = 0.0f;
    p->who_can_hit = 0x80000e;
    o->flags114 |= OBJ_IS_PROP;
    p->coll.coll_type = 1;      /* setCollisionType(1) */
    p->mesh_stage = p->tex_stage = 0;
    pf_set(p, (((0u & ~0x600u & ~2u) & ~0x1du) | 0x20u | 0x80u) & ~0x40u & ~0x100u);
    p->strike_pos[0] = p->strike_pos[1] = p->strike_pos[2] = 0.0f;
    p->strike_pos[3] = 1.0f;
    /* MotionManager (Xbox +0x130) */
    motion_set_master(&p->motion, o);
    o->motion = &p->motion;
}

Obj *prop_create(const uint8_t *record, uint32_t hash)
{
    int type = (int)rd32(record);
    const uint8_t *d = record + 8 + rd32(record + 4);
    Prop *p = level_alloc(sizeof *p);
    memset(p, 0, sizeof *p);
    Obj *o = &p->obj;
    script_object_init_fields(o, record, hash);
    o->type = type;
    prop_construct(p);
    o->cls = &prop_class;
    p->static_asset = find_asset(200, rd32(d + 0x18));
    if (rd32(d + 0x1c)) {
        p->destroyed_asset = find_asset(200, rd32(d + 0x1c));
        if (p->destroyed_asset && (int32_t)rd32(d + 0x68) != -1) p->piece_particle = (int32_t)rd32(d + 0x68);
    }
    if (rd32(d + 0x20)) p->mesh = find_asset(100, rd32(d + 0x20));
    if (rd32(d + 0x24)) p->anim_set = find_asset(150, rd32(d + 0x24));
    p->tex[0] = find_asset(300, rd32(d + 0x28));
    if (rd32(d + 0x2c)) p->tex[1] = find_asset(300, rd32(d + 0x2c));
    if (rd32(d + 0x30)) p->tex[2] = find_asset(300, rd32(d + 0x30));
    for (int i = 0; i < 3; i++)
        p->stage_asset[i] = rd32(d + 0x34 + 4u * (uint32_t)i) ? find_asset(200, rd32(d + 0x34 + 4u * (uint32_t)i)) : NULL;
    for (int i = 0; i < 4; i++) {
        if (rd32(d + 0x40 + 8u * (uint32_t)i)) p->diffuse_broken[i] = find_asset(300, rd32(d + 0x40 + 8u * (uint32_t)i));
        if (rd32(d + 0x44 + 8u * (uint32_t)i)) p->gloss_broken[i] = find_asset(300, rd32(d + 0x44 + 8u * (uint32_t)i));
    }
    /* SetPosition (+0x28), SetRotation (+0x2c), the MotionManager's position and rotation (+0x64 /
     * +0x68) */
    prop_set_position(o, rdf(d), rdf(d + 4), rdf(d + 8));
    prop_set_rotation(o, rdf(d + 12), rdf(d + 16), rdf(d + 20));
    p->motion.pos[0] = o->pos.x; p->motion.pos[1] = o->pos.y; p->motion.pos[2] = o->pos.z;
    p->motion.pos[3] = 1.0f;
    p->motion.rot[0] = o->rot.x; p->motion.rot[1] = o->rot.y; p->motion.rot[2] = o->rot.z;
    p->motion.rot[3] = 1.0f;
    o->drop_type = (int32_t)rd32(d + 0x64);
    pf_set(p, (pf(p) & ~(uint32_t)PROPF_RECORD_60) | (rd32(d + 0x60) ? PROPF_RECORD_60 : 0));
    return o;
}

/* ---- ClProp's virtual functions ---------------------------------------------------------- */

void prop_init(Obj *o)
{
    Prop *p = (Prop *)o;
    gameobj_init(o);
    /* ClGameObj::Init (0x8c470) goes on to ClScriptObj::Init (0x92250): MotionManager::SetMaster
     * (0xc2cd0: no requests, its record taken from the prop), then the script's event handlers
     * and OnInit (deferred; nothing without a loaded script VM: tests) - gameobj_init makes
     * that script call. */
    motion_set_master(&p->motion, o);
    p->static_data = NULL;
    p->ctl = NULL;
    p->destroyed_data = NULL;
    uint32_t f = pf(p) & ~(uint32_t)PROPF_DAMAGED;
    p->strike_pos[0] = o->pos.x; p->strike_pos[1] = o->pos.y; p->strike_pos[2] = o->pos.z;
    p->strike_pos[3] = p->coll.pos_w;
    pf_set(p, (f & ~(uint32_t)PROPF_LOCAL_DAMAGE) | PROPF_BARD_GRAVITY);
    p->static_data = p->static_asset;
    for (int i = 0; i < 3; i++) p->stage_data[i] = p->stage_asset[i];
    if (p->destroyed_asset) {
        p->destroyed_data = p->destroyed_asset;
        int n = static_prop_parts(p->destroyed_data);
        if (n) {
            p->piece_matrix = level_alloc((size_t)n * sizeof *p->piece_matrix);
            if (p->piece_particle != -1) p->piece_pfx = level_alloc((size_t)n * sizeof *p->piece_pfx);
        }
    }
    if (p->destroyed_data)
        for (int i = 0; i < static_prop_parts(p->destroyed_data); i++) {
            static_prop_part_matrix(p->destroyed_data, i, p->piece_matrix[i]);
            if (p->piece_particle != -1 && p->piece_pfx) p->piece_pfx[i] = NULL;
        }
    if (p->mesh && p->anim_set) {
        struct AnimController *c = level_alloc(sizeof *c);
        anim_ctl_construct(c);
        p->ctl = c;
        anim_ctl_init(c, p->anim_set, p->mesh, p->tex[0], p->tex[1], NULL);
        c->client = o;
        o->anim_ctl = c;
        anim_ctl_set_position(c, o->pos.x, o->pos.y, o->pos.z);
        anim_ctl_set_facing(c, o->rot.z + 3.14159274f);
    }
    if (o->type != OBJT_PROP2 && coll_world) p->coll.scene_word = scene_register(coll_world, &p->coll);   /* (no world: PS2 data in the checks) */
    p->mesh_stage = p->tex_stage = 0;
}

void prop_set_position(Obj *o, float x, float y, float z)
{
    Prop *p = (Prop *)o;
    /* CCollObj::SetPosition (0xde630): the engine's, then UpdateBoundingInfo */
    prop_engine_set_position(o, x, y, z);
    prop_update_bounding_info(p);
    if (!gcfg_in_front_end()) {
        float at[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
        if (prop_hooks.tint) prop_hooks.tint(p, at);
        if (p->ctl) anim_ctl_set_position(p->ctl, x, y, z);
    }
}

void prop_set_rotation(Obj *o, float x, float y, float z)
{
    Prop *p = (Prop *)o;
    prop_engine_set_rotation(o, x, y, z);
    if (p->ctl) {   /* ClNoamController::SetRotation (0x25e60): its Euler angles */
        p->ctl->rot[0] = x; p->ctl->rot[1] = y; p->ctl->rot[2] = z;
    }
}

void prop_set_active(Obj *o, int on)
{
    Prop *p = (Prop *)o;
    int was = o->flags101 >> 4 & 1;
    gameobj_set_active(o, on);
    if ((on != 0) == was) return;
    if (o->type == OBJT_PROP2 || !coll_world) return;
    if (!on) scene_unregister(coll_world, &p->coll);
    else p->coll.scene_word = scene_register(coll_world, &p->coll);
}

void prop_handle_message(Obj *o, int type, Msg *m)
{
    Prop *p = (Prop *)o;
    switch (type & 0xffff) {
    case MSG_WEAPON_COLLIDE:     /* StruckByWeapon */
        prop_struck(p, m);
        break;
    case MSG_ANIM_TRIGGER:  /* AnimTrigger: an animation's end triggers it (5) */
        if (m->trig.kind == 1) msg_trigger(o, 5);
        break;
    case MSG_ATTACHMENT_UPDATE:  /* SetMatrix */
        engine_set_matrix(o, m->matrix);
        prop_update_bounding_info(p);
        break;
    case 0x2f:  /* DetachFromEngineObj (0x97950) */
        if (o->flags102 & 1) {
            o->flags102 &= (uint8_t)~1;
            o->parent = NULL;
        }
        break;
    }
    gameobj_handle_message(o, type, m);
}

void prop_die(Obj *o)
{
    gameobj_die(o);
    gameobj_drop_pickup(o);
}

void prop_ressurect(Obj *o)
{
    Prop *p = (Prop *)o;
    gameobj_ressurect(o);
    pf_set(p, pf(p) & 0xfffff9ebu);
    p->pending_stage = 0;
    p->mesh_stage = p->tex_stage = 0;
}

int prop_apply_damage(Obj *o, int amount, int kind)
{
    Prop *p = (Prop *)o;
    if (!(pf(p) & PROPF_DAMAGEABLE) || (o->flags100 & 1)) return 0;
    const EnemyRecord *e = NULL;
    if (o->enemy_id >= 0) {
        e = enemy_db_record(o->enemy_id);
        if (e) {
            float at[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
            float rot[4] = { o->rot.x, o->rot.y, o->rot.z, 1.0f };
            if (pf(p) & PROPF_LOCAL_DAMAGE) memcpy(at, p->strike_pos, sizeof at);
            if (e->damage_particle[0] >= 0) pfx_generate(e->damage_particle[0], at, rot, -1.0f);
            if (kind != 0x10) {
                float pitch = 0.0f;
                int id = -1, play = 1;
                float r = sf_randf();
                for (int i = 0; i < 5; i++)
                    if (e->damage_sound[i] >= 0 && r < e->damage_sound_chance[i]) {
                        pitch = e->damage_sound_pitch[i];
                        id = e->damage_sound[i];
                        if (id == 0) play = 0;
                        break;
                    }
                if (play) {
                    pitch = (float)((D)sf_randf() * pitch);
                    if (sf_randf() < 0.5f) pitch = pitch * -1.0f;
                    float pos[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
                    sound_play_sfx(id, 1.0f, pitch, pos, -1.0f, 0, 0);
                }
            }
        }
    }
    int h = gameobj_apply_damage(o, amount, kind);
    prop_check_breakage(p, e, h);
    return h;
}

/* Struck (0x91920): a weapon's blow (message 3) */
void prop_struck(Prop *p, const Msg *m)
{
    Obj *o = &p->obj, *a = m->attacker, *pl = world.player;
    memcpy(p->strike_pos, m->pos, sizeof p->strike_pos);
    int dmg = m->w14.i, kind = m->w18.i;
    if (a && (a->flags114 & OBJ_IS_ACTOR) && a->enemy_id == 0x65) dmg /= 3;
    if (kind == 6) return;
    if (a && a == pl && (!m->sender || !(m->sender->flags114 & OBJ_IS_PROJECTILE)) && prop_hooks.rumble)
        prop_hooks.rumble(1.0f, 0.05f);
    if (dmg <= 0) return;
    if (a && a == pl && player_is_in_kd_attack()) {
        /* the knock-down attack only breaks what is in front of the player and close */
        float d = octant_heading(o->pos.x - pl->pos.x, o->pos.y - pl->pos.y) - pl->rot.z;
        if (3.14159274f < d) d -= 6.28318548f;
        if (d < -3.14159274f) d += 6.28318548f;
        if (!(fabsf(d) < 1.57079637f)) return;
        float dx = o->pos.x - pl->pos.x, dy = o->pos.y - pl->pos.y, dz = o->pos.z - pl->pos.z;
        if (6.0f < sqrtf(dx * dx + dy * dy + dz * dz)) return;
    }
    if (a) {
        if (!(p->who_can_hit & 1u << (a->type & 31))) return;
        if (kind == 4 && (pf(p) & PROPF_DEVASTATING)) {
            dmg = o->health;    /* vtable +0x98 GetHealth */
            kind = 6;
        } else if (a == pl) {
            dmg = (int)((D)dmg * stats_damage_mult(gcfg_stats(gcfg_hero())));
        }
    }
    obj_apply_damage(o, dmg, kind);
}

/* checkForBreakage (0x91dc0): the stage the health has reached (models 0-2 by DAMAGED_HP,
 * DAMAGEDMESH2/3_HP; textures 0-3 by DAMAGEDTEXTURE1-4_HP) */
void prop_check_breakage(Prop *p, const EnemyRecord *e, int health)
{
    Obj *o = &p->obj;
    if (!e) return;
    if ((pf(p) & PROPF_DAMAGED) && !p->stage_data[p->mesh_stage]) {
        prop_set_damage_state(p, 1, 0);
        return;
    }
    if ((pf(p) & PROPF_STATE_MASK) == 0x200) return;
    int old = p->mesh_stage + p->tex_stage;
    p->mesh_stage = p->tex_stage = -1;
    for (int i = 0; i < 3; i++)
        if (e->damaged_hp[i] >= 0 && health < e->damaged_hp[i]) p->mesh_stage = (int8_t)i;
    for (int i = 0; i < 4; i++)
        if (e->damaged_hp[3 + i] >= 0 && health < e->damaged_hp[3 + i]) p->tex_stage = (int8_t)i;
    if (old < p->mesh_stage + p->tex_stage) {
        const EnemyRecord *r = enemy_db_record(o->enemy_id);
        int k = p->pending_stage;
        if (r && k >= 1 && k <= 4) {
            float at[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
            float rot[4] = { o->rot.x, o->rot.y, o->rot.z, 1.0f };
            if (r->damage_particle[k] >= 0) pfx_generate(r->damage_particle[k], at, rot, -1.0f);
            if (r->damage_sound[k] >= 0) sound_play_sfx(r->damage_sound[k], 1.0f, 0.0f, at, -1.0f, 0, 0);
        }
    }
    if (p->mesh_stage < 0 && p->tex_stage < 0) {
        p->mesh_stage = p->tex_stage = 0;
        return;
    }
    pf_set(p, pf(p) | PROPF_DAMAGED);
    p->pending_stage = 0;
}

/* SetDamageState (0x91d40): 0 whole, 1 destroyed (its animation `anim`, the pieces) */
void prop_set_damage_state(Prop *p, int state, int anim)
{
    if (state == 0) {
        pf_set(p, pf(p) & ~(uint32_t)PROPF_STATE_MASK);
    } else if (state == 1) {
        pf_set(p, (pf(p) & ~0x400u) | 0x200u);
        if (p->ctl) anim_ctl_set_next_anim(p->ctl, anim, 0, 0, 1.0f, 0, 0);
        if (p->destroyed_data) prop_setup_destroyed(p);
    }
}

int prop_damage_state(const Prop *p) { return prop_state(p); }

/* setupDestroyedStaticProp (0x91bf0): each part of the destroyed model becomes a piece carried
 * by a body; the pieces fade out over 4 s */
void prop_setup_destroyed(Prop *p)
{
    Obj *o = &p->obj;
    if (!p->destroyed_data) return;
    o->flags100 &= (uint8_t)~0x20;
    p->fade_length = 4.0f;
    p->fade_time = 0.0f;
    int n = static_prop_parts(p->destroyed_data);
    for (int i = 0; i < n; i++) {
        static_prop_part_matrix(p->destroyed_data, i, p->piece_matrix[i]);
        float at[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
        TetraBody *b = body_generate(at);
        if (b) tetra_associate_prop(b, p, i);
        if (p->piece_particle != -1 && p->piece_pfx && p->piece_pfx[i] && prop_hooks.kill_particle)
            prop_hooks.kill_particle(p->piece_pfx[i]);
        float zero[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        int32_t id = pfx_generate(p->piece_particle, at, zero, -1.0f);
        PfxElem *el = id ? pfx_get_element(id) : NULL;
        if (el && el->obj) {
            if (p->piece_pfx) p->piece_pfx[i] = el->obj;
            if (prop_hooks.attach_particle) prop_hooks.attach_particle(el->obj, p, i);
        }
    }
    pf_set(p, pf(p) | PROPF_FADING);
}

/* UpdateBoundingInfo (0x91200): a whole static prop's box from its model (turned and moved
 * by its matrix; the collision box scaled by the model's factor), a destroyed animated one a
 * box round its position */
void prop_update_bounding_info(Prop *p)
{
    Obj *o = &p->obj;
    int st = prop_state(p);
    if (st == 0) {
        if (!p->static_data) return;
        float c[8][4], draw[8][4], coll[8][4];
        static_prop_bbox(p->static_data, c);
        float scale = static_prop_scale(p->static_data);
        for (int k = 0; k < 8; k++) {
            float v[4] = { c[k][0], c[k][1], c[k][2], 1.0f };
            vec4_transform(draw[k], v, (const float (*)[4])o->matrix);
            if (scale == 1.0f) {
                memcpy(coll[k], draw[k], 16);
            } else {
                float s[4] = { scale * c[k][0], scale * c[k][1], scale * c[k][2], 1.0f };
                vec4_transform(coll[k], s, (const float (*)[4])o->matrix);
            }
        }
        bound_set_object_aligned(&p->draw_bound, &p->draw_radius_xy, (const float (*)[4])draw);
        if (p->coll.coll_type == 3) {
            bound_set_object_aligned(&p->coll.bound, &p->coll.radius_xy, (const float (*)[4])coll);
            p->coll.radius = p->coll.radius_xy;
            o->pivot_height = p->coll.radius;
            return;
        }
        bound_set_axis_aligned(&p->coll.bound, &p->coll.radius_xy, (const float (*)[4])coll);
    } else if (st == 1 && p->ctl && p->coll.coll_type != 3) {
        float r = 3.0f;   /* GetBoundingSphereRadius (0x263f0), at most 4 */
        const struct AnimFigure *f = p->ctl->fig;
        if (f && f->bbox_min[0] != FLT_MAX) {
            float dx = f->bbox_min[0] - f->bbox_max[0], dy = f->bbox_min[1] - f->bbox_max[1],
                  dz = f->bbox_min[2] - f->bbox_max[2];
            r = (float)((D)sqrtf(dx * dx + dy * dy + dz * dz) * 0.5);
        }
        if (4.0f < r) r = 4.0f;
        float x = o->pos.x, y = o->pos.y, z = o->pos.z;
        float x0 = x - r, x1 = x + r, y0 = y - r, y1 = y + r, z1 = r + r + z;
        bound_set_box(&p->draw_bound, &p->draw_radius_xy, x0, x1, y0, y1, z, z1);
        collobj_set_axis_aligned(&p->coll, x0, x1, y0, y1, z, z1);
    }
    /* (an animated prop with an oriented box: the animation's boxes - not ported) */
    p->coll.radius = p->coll.radius_xy;
    o->pivot_height = p->coll.radius;
}

/* EndMovementChecks (0x90eb0): a moved prop in an active sector checks the triggers */
void prop_end_movement_checks(Prop *p)
{
    Obj *o = &p->obj;
    if (!(o->flags101 & 0x10)) return;
    float prev[4], cur[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
    memcpy(prev, p->motion.pos, sizeof prev);
    if (!(o->flags101 & 0x20)) return;
    if (prev[0] == cur[0] && prev[1] == cur[1] && prev[2] == cur[2] && prev[3] == cur[3]) return;
    trigger_check(o, cur, prev, 1u << (o->type & 31));
}

void prop_update(Obj *o, float dt)
{
    Prop *p = (Prop *)o;
    if (o->type == OBJT_PROP2) return;
    o->flags100 &= (uint8_t)~8;
    int sector_on = prop_hooks.sector_active ? prop_hooks.sector_active(p) != 0 : 1;
    o->flags101 = (uint8_t)((o->flags101 & ~0x20) | (sector_on ? 0x20 : 0));
    if (o->flags101 & 0x10) {
        int checked = 0;
        p->coll.scene_word = scene_tick(coll_world, &p->coll, &checked);
        o->flags101 = (uint8_t)((o->flags101 & ~0x40) | (checked ? 0x40 : 0));   /* SetSectorActive */
    }
    int go;
    if (!o->parent) {
        if (!(o->flags101 & 0x20) || !(o->flags101 & 0x10)) return;
        go = o->flags101 & 0x40;
    } else {
        if (!(o->parent->flags101 & 0x20)) return;
        go = o->parent->flags101 & 0x10;
    }
    if (!go) return;
    if (o->type == OBJT_PROP && (o->flags101 & 1) && (o->flags101 & 0x10) && (o->flags101 & 0x40)) {
        PathRoom *r = o->room >= 0 && o->room < PM_MAX_ROOMS ? pathmap.room[o->room] : NULL;
        if (r) {
            float now[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
            o->room = room_collide_doors(&pathmap, r, p->motion.pos, now);
            PathRoom *nr = o->room >= 0 && o->room < PM_MAX_ROOMS ? pathmap.room[o->room] : NULL;
            if (nr) room_occupy(nr, o);
        }
    }
    motion_update(&p->motion);
    o->flags100 |= 0x10;
    int st = prop_state(p);
    if (st == 0) {
        if (p->destroyed_data || p->stage_data[p->mesh_stage]) {
            float pressure = 0.0f, push[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, damage = dt;
            float at[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
            damage = 0.0f;
            blast_apply_to_pos(o, at, &pressure, push, &damage, NULL, NULL);
            if (0.0f < damage && blast_due) { blast_taken += damage; blast_takes++; obj_apply_damage(o, (int)damage, 0x10); }   /* (0x1fd70: fistp after a chop) */
        }
    } else if (st == 1) {
        if (p->ctl) {
            double ms = (D)dt * 1000.0f;
            anim_ctl_update(p->ctl, anim_ctl_whole_ms(p->ctl, ms));   /* (the rest carried on: anim_ctl_whole_ms) */
            float at[3];
            anim_ctl_get_position(p->ctl, at);
            obj_set_position(o, at[0], at[1], at[2]);
        }
        if (p->destroyed_data && (pf(p) & PROPF_FADING)) {
            float t = dt + p->fade_time;
            p->fade_time = t;
            if (p->fade_length < t) {
                obj_set_active(o, 0);
                pf_set(p, pf(p) & ~(uint32_t)PROPF_FADING);
                return;
            }
            float half = p->fade_length * 0.5f;
            p->alpha = t <= half ? 1.0f : 1.0f - (t - half) / half;
        }
    }
    /* (under the Bard's control the prop follows its cinematic: not ported) */
    if (o->flags100 & 0x10) {
        prop_update_bounding_info(p);
        prop_end_movement_checks(p);
    }
}

/* ---- the pieces and their bodies -------------------------------------------------------- */

int prop_get_sub_matrix(Prop *p, int i, float m[4][4])
{
    if (!p->destroyed_data || i >= static_prop_parts(p->destroyed_data)) return 0;
    memcpy(m, p->piece_matrix[i], 64);
    return 1;
}

void prop_set_sub_matrix(Prop *p, int i, const float m[4][4])
{
    if (!p->destroyed_data || i >= static_prop_parts(p->destroyed_data)) return;
    memcpy(p->piece_matrix[i], m, 64);
    if (p->piece_particle != -1 && p->piece_pfx && p->piece_pfx[i]) {
        float w[4][4];
        pfx_mat_mul(m, (const float (*)[4])p->obj.matrix, w);
        pfx_obj_set_matrix(p->piece_pfx[i], (const float (*)[4])w);
    }
}

/* ClTetraBody::associateProp (0xdcf10): the body takes the piece; its points are turned a
 * quarter about x round the prop's position, then by the piece's matrix */
void tetra_associate_prop(TetraBody *b, Prop *p, int piece)
{
    if (!p) return;
    Obj *o = &p->obj;
    b->prop = o;
    b->bone = piece;
    float m[4][4];
    {   /* 0x278f0 on the identity: the rotation (pi x 0.5, 0, 0) times it */
        float a = 3.14159274f * 0.5f;
        float cx = (float)cos((D)a), sx = (float)sin((D)a);
        const float r[4][4] = { { 1.0f, 0.0f, -0.0f, 0.0f }, { 0.0f, cx, sx, 0.0f },
                                { 0.0f, -sx, cx, 0.0f }, { 0.0f, 0.0f, 0.0f, 1.0f } };
        const float id[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
        pfx_mat_mul(r, id, m);
    }
    float c[4] = { o->pos.x, o->pos.y, o->pos.z, p->coll.pos_w };
    for (int k = 0; k < 4; k++) {
        float v[4] = { b->v[k][0] - c[0], b->v[k][1] - c[1], b->v[k][2] - c[2], 1.0f };
        float t[4];
        vec4_transform(t, v, (const float (*)[4])m);
        b->v[k][0] = t[0] + c[0]; b->v[k][1] = t[1] + c[1];
        b->v[k][2] = t[2] + c[2]; b->v[k][3] = t[3] + c[3];
    }
    float pm[4][4];
    if (!prop_get_sub_matrix(p, piece, pm)) memset(pm, 0, sizeof pm);
    for (int k = 0; k < 4; k++) {
        float v[4] = { b->v[k][0] - c[0], b->v[k][1] - c[1], b->v[k][2] - c[2], 1.0f };
        float t[4];
        vec4_transform(t, v, (const float (*)[4])pm);
        b->v[k][0] = t[0] + c[0]; b->v[k][1] = t[1] + c[1];
        b->v[k][2] = t[2] + c[2]; b->v[k][3] = t[3] + c[3];
    }
    b->active = 1;
    b->lifetime = p->fade_length;
}

/* ClTetraBody::updateProp (0xdc010): the piece follows the body - its frame from the body's
 * first three points, turned about the axis by the angle between the frame and up, moved by
 * the body's travel */
void tetra_update_prop(TetraBody *b)
{
    Prop *p = prop_of(b->prop);
    if (!p) return;
    Obj *o = &p->obj;
    /* (the x87 keeps the first edge's x unrounded; the rest are stored as floats) */
    D e1x = (D)b->v[2][0] - b->v[0][0];
    float e1[3] = { (float)e1x, b->v[2][1] - b->v[0][1], b->v[2][2] - b->v[0][2] };
    float e2[3] = { b->v[1][0] - b->v[0][0], b->v[1][1] - b->v[0][1], b->v[1][2] - b->v[0][2] };
    float n[4] = { (float)((D)e2[1] * e1[2] - (D)e2[2] * e1[1]), (float)((D)e2[2] * e1x - (D)e1[2] * e2[0]),
                   (float)((D)e1[1] * e2[0] - (D)e2[1] * e1x), 0.0f };
    coll_normalize_xbox(n);
    float dot = n[0] * 0.0f + n[1] * 1.0f + n[2] * 0.0f;   /* against up (0, 1, 0) */
    if (dot == 0.0f) {
        n[0] += 0.01f; n[1] += 0.01f; n[2] += 0.01f;
        dot = n[0] * 0.0f + n[1] * 1.0f + n[2] * 0.0f;
    }
    float ax[4] = { (float)((D)n[1] * 0.0f - (D)n[2] * 1.0f), (float)((D)n[2] * 0.0f - (D)n[0] * 0.0f),
                    (float)((D)n[0] * 1.0f - (D)n[1] * 0.0f), 0.0f };
    coll_normalize_xbox(ax);
    float m[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    {   /* 0x88330: rotation about the axis by 2 pi (0x4acfe0, set at start-up) - acos(dot) */
        D d = dot;   /* (the C library's acos on the x87, 0xff834: atan2(sqrt((1 + x)(1 - x)), x)) */
        float ang = (float)(-atan2(sqrt((1.0 + d) * (1.0 - d)), d) + (D)(3.14159274f + 3.14159274f));
        /* (the products in x87 registers - double here - with the few the Xbox stores as
         * floats on the way) */
        float cs = (float)cos((D)ang), sn = (float)sin((D)ang);
        D k = 1.0 - (D)cs;
        float x = ax[0], y = ax[1], z = ax[2];
        float r[4][4] = { { 0 } };
        r[0][0] = (float)((D)x * k * x + cs);
        D yk = (D)y * k, xyk = (D)x * yk, sz = (D)sn * z;
        r[0][1] = (float)(sz + xyk);
        float zk = (float)(k * z), kzx = (float)(k * z * x), sy = (float)((D)sn * y);
        r[0][2] = (float)((D)kzx - sy);
        r[1][0] = (float)(xyk - sz);
        r[1][1] = (float)(yk * y + cs);
        r[1][2] = (float)((D)sn * x + (D)zk * y);
        r[2][0] = (float)((D)sy + kzx);
        r[2][1] = (float)((D)zk * y - (D)sn * x);
        r[2][2] = (float)((D)zk * z + cs);
        r[3][3] = 1.0f;
        float id[4][4];
        memcpy(id, m, sizeof id);
        pfx_mat_mul((const float (*)[4])id, (const float (*)[4])r, m);
    }
    m[3][0] = b->centre[0] - o->pos.x;
    m[3][1] = b->centre[1] - o->pos.y;
    m[3][2] = b->centre[2] - o->pos.z;
    prop_set_sub_matrix(p, b->bone, (const float (*)[4])m);
}

/* ---- ClGameObj::setEnemyDBID (0x8c850; props keep it) ------------------------------------ */

void prop_set_enemy_db_id(Obj *o, int id)
{
    o->enemy_id = id;
    if (id == -1) return;
    const EnemyRecord *e = enemy_db_record(id);
    if (!e) return;
    o->health = o->max_health = e->max_hp;
    o->arrow_count = (int16_t)e->max_arrows;
    o->max_arrows = (int16_t)e->max_arrows;
    o->range_far = e->vision_range;
    o->dist_engage = e->hearing_range;
    o->dist_player_range = e->missile_range;
    o->dist_archer = e->far_engage_range;
    o->reach = e->near_engage_range;
    o->attacker_range = e->attacker_range;
    o->melee_range0 = e->melee_range[0];
    o->melee_range1 = e->melee_range[1];
    o->melee_range2 = e->melee_range[2];
    o->player_melee_range = e->melee_targeting_range;
    o->player_bow_range = e->ranged_targeting_range;
    o->dist_hold = e->nearest_range;
    o->lose_dist = e->leader_too_far;
    o->follow_near = e->leader_good;
    o->follow_close = e->leader_nearest;
    o->range_flat = e->ignore_height_diff;
    o->no_targeting = e->is_rider;
    o->kind2_dot = (float)cos((D)e->periph_range);
    o->kind3_dot = (float)cos((D)e->central_cone_range);
    o->react_delay = e->reaction_speed;
    o->engage_cost = e->attacker_value;
    o->pivot_height = e->collision_radius;
    o->turn_speed = e->turn_rate;
    o->anim_speed_var = e->anim_variance;
    o->anim_speed_base = e->anim_speed;
    o->bump_speed = e->kb_dist;
    o->max_attackers = e->max_attackers;
    uint32_t t = e->targeted_by[0] ? 0x800006u : 0u;
    t = e->targeted_by[1] ? t | 8u : t & ~8u;
    t = e->targeted_by[2] ? t | 4u : t & ~4u;
    t = e->targeted_by[4] ? t | 2u : t & ~2u;
    o->targeted_by = t;
    o->target_weight = e->target_value;
    o->attack_value = e->attack_value;
    if (o->coll) {
        o->coll->mass = e->mass;
        o->coll->radius = o->pivot_height;
    }
}

/* ---- the script setters ------------------------------------------------------------------ */

void prop_set_who_can_hit(Prop *p, int player, int fellowship, int enemies, int npcs)
{
    uint32_t m = p->who_can_hit;
    m = player ? m | 2u : m & ~2u;
    m = fellowship ? m | 4u : m & ~4u;
    m = enemies ? m | 8u : m & ~8u;
    m = npcs ? m | 0x800000u : m & ~0x800000u;
    p->who_can_hit = m;
}

void prop_set_devastating_breaks(Prop *p, int on)
{
    pf_set(p, (pf(p) & ~(uint32_t)PROPF_DEVASTATING) | (on ? PROPF_DEVASTATING : 0));
}

void prop_set_local_damage(Prop *p, int on)
{
    pf_set(p, (pf(p) & ~(uint32_t)PROPF_LOCAL_DAMAGE) | (on ? PROPF_LOCAL_DAMAGE : 0));
}

/* the class: name, Init, Update, HandleMessage, SetPosition, Die, applyDamage, SetActive */
const ObjClass prop_class = { "ClProp", prop_init, prop_update, prop_handle_message,
                              prop_set_position, prop_die, prop_apply_damage, prop_set_active };
