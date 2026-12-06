/* The instanced background crowds (ClInstancedAnimationManager) - see crowds.h. Written from
 * the Xbox code (0x8d800 - 0x8df90, 0xf4fa0) and checked against it (oracle "crowds"). */
#include "world/crowds.h"
#include "world/level_heap.h"
#include "anim/pose.h"

#include <math.h>
#include <string.h>

#include "platform.h"

CrowdManager crowd_manager;
CrowdHooks crowd_hooks;

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

/* ---- the matrix helpers (the Xbox's own) -------------------------------------------------- */

static void mat_identity(float m[16])
{
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

/* m = m T(x, y, z) (0x1ff40 / 0x2b840: D3DXMatrixMultiply 0xff246 by a translation) */
static void mat_translate(float m[16], float x, float y, float z)
{
    float t[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1 };
    anim_mat_mul(m, m, t);
}

/* m = m R(x, y, z) (ClMatrix::rotate 0x25800: the sines and cosines rounded to floats, the
 * three-term entries on the x87) */
static void mat_rotate(float m[16], float x, float y, float z)
{
    typedef double D;
    float sx = (float)sin((D)x), cx = (float)cos((D)x);
    float sy = (float)sin((D)y), cy = (float)cos((D)y);
    float sz = (float)sin((D)z), cz = (float)cos((D)z);
    float r[16] = {
        cz * cy, sz * cy, -sy, 0.0f,
        (float)((D)sx * cz * sy - (D)sz * cx), (float)((D)cz * cx + (D)sx * sz * sy), cy * sx, 0.0f,
        (float)((D)sz * sx + (D)cz * sy * cx), (float)((D)sz * sy * cx - (D)cz * sx), cy * cx, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
    anim_mat_mul(m, m, r);
}

/* ---- the instance's box (BoundingInfo at +0x40: constructor 0x6aee0, setAxisAligned 0x6a1f0) */

static void bound_construct(BoundingInfo *b)
{
    memset(b, 0, sizeof *b);
    for (int i = 0; i < 6; i++) b->plane[i][3] = 1.0f;
    for (int i = 0; i < 8; i++) b->corner[i][3] = 1.0f;
    b->centre[3] = b->box_min[3] = b->box_max[3] = 1.0f;
}

static void bound_axis_aligned(CrowdInstance *in, float x0, float x1, float y0, float y1, float z0, float z1)
{
    BoundingInfo *b = &in->bound;
    b->centre[0] = (x0 + x1) * 0.5f;
    b->centre[1] = (y0 + y1) * 0.5f;
    b->centre[2] = (z0 + z1) * 0.5f;
    b->centre[3] = 1.0f;
    const float c[8][3] = {
        { x0, y0, z0 }, { x0, y0, z1 }, { x0, y1, z0 }, { x0, y1, z1 },
        { x1, y0, z0 }, { x1, y0, z1 }, { x1, y1, z0 }, { x1, y1, z1 },
    };
    for (int i = 0; i < 8; i++) {
        b->corner[i][0] = c[i][0];
        b->corner[i][1] = c[i][1];
        b->corner[i][2] = c[i][2];
        b->corner[i][3] = 1.0f;
    }
    double hx = ((double)x1 - x0) * 0.5, hy = ((double)y1 - y0) * 0.5;
    float hz = (float)(((double)z1 - z0) * 0.5);
    double xx = hx * hx, yy = hy * hy;
    in->radius_xy = (float)sqrt(xx + yy);
    b->sphere_radius = (float)sqrt(((double)hz * hz + xx) + yy);
    b->box_min[0] = x0; b->box_min[1] = y0; b->box_min[2] = z0; b->box_min[3] = 1.0f;
    b->box_max[0] = x1; b->box_max[1] = y1; b->box_max[2] = z1; b->box_max[3] = 1.0f;
}

/* the box round a position: -3..3 across, 0..6 up (the constants at 0x1b0c00 / 0x1b0c10) */
static void instance_box(CrowdInstance *in)
{
    float x = in->matrix[12], y = in->matrix[13], z = in->matrix[14];
    bound_axis_aligned(in, x + -3.0f, x + 3.0f, y + -3.0f, y + 3.0f, z + 0.0f, z + 6.0f);
}

/* the instance moved by the figure's root movement: T(move) x its matrix (0x2b840 on the
 * identity, then 0xff246) */
static void instance_move(CrowdInstance *in, const float move[4])
{
    float t[16];
    mat_identity(t);
    mat_translate(t, move[0], move[1], move[2]);
    anim_mat_mul(in->matrix, t, in->matrix);
}

/* the figure's root movement since the last call, cleared (+0x540 .. +0x54c) */
static void take_root_motion(CrowdGroup *g, float out[4])
{
    struct AnimFigure *f = g->ctl.fig;
    memcpy(out, f->root_motion, 16);
    f->root_motion[0] = f->root_motion[1] = f->root_motion[2] = 0.0f;
    f->root_motion[3] = 1.0f;
}

/* ---- the manager -------------------------------------------------------------------------- */

void crowd_manager_init(void)                                               /* 0x8d800 */
{
    for (int i = 0; i < crowd_manager.count && i < CROWD_GROUPS; i++) {
        CrowdGroup *g = &crowd_manager.group[i];
        g->id = -1;
        g->count = 0;
        g->list = NULL;
        g->texture = NULL;
        /* (the Xbox also clears a word at 0x439d44 + 4i - a table before the entries) */
    }
    crowd_manager.count = 0;
    instanced_characters_enabled = 1;
}

/* ClAnimation::addInstance (0x8db80) */
static void add_instance(CrowdGroup *g, const float matrix[16], int32_t n)
{
    CrowdInstance *in = level_alloc(sizeof *in);
    if (!in) return;
    memset(in, 0, sizeof *in);
    bound_construct(&in->bound);
    if (!g->list) g->list = in;
    else {
        CrowdInstance *t = g->list;
        while (t->next) t = t->next;
        t->next = in;
    }
    in->n = n;
    float move[4];
    take_root_motion(g, move);
    float t[16];
    mat_identity(t);
    mat_translate(t, move[0], move[1], move[2]);
    anim_mat_mul(in->matrix, t, matrix);
    instance_box(in);
    in->color[0] = in->color[1] = in->color[2] = 0.5f;
    in->color[3] = 1.0f;
    in->light = 0;
    in->uv[0] = in->uv[1] = 0.0f;
    /* the ground's light: a point query from 10 above down to 200 below (ClWorld::
     * isPointCollision 0x44760), then ClCollisionTriangle::modulationColor on what it hit */
    float x = in->matrix[12], y = in->matrix[13], z = in->matrix[14];
    CollArg a;
    memset(&a, 0, sizeof a);
    a.start[0] = x; a.start[1] = y; a.start[2] = z + 10.0f; a.start[3] = 2.0f;
    a.end[0] = x; a.end[1] = y; a.end[2] = z - 200.0f; a.end[3] = 2.0f;
    a.dir[0] = x - x; a.dir[1] = y - y; a.dir[2] = a.end[2] - a.start[2]; a.dir[3] = 0.0f;
    if (coll_world) {
        world_point_collision(coll_world, &a);
        if ((a.flags & 1) && a.tri && crowd_hooks.ground_color) {
            float pos[4] = { x, y, z, 1.0f };
            crowd_hooks.ground_color(a.tri, pos, &in->light, in->color, in->uv, &in->lit);
        }
    }
    in->next = NULL;
    g->count++;
}

void crowd_add(int32_t id, const float matrix[16], const uint8_t *mesh, const uint8_t *set,
               const uint8_t *texture, int32_t n, int32_t anim)            /* 0x8df90 */
{
    for (int i = 0; i < crowd_manager.count; i++)
        if (crowd_manager.group[i].id == id) {
            add_instance(&crowd_manager.group[i], matrix, n);
            return;
        }
    if (crowd_manager.count >= CROWD_GROUPS || !set) {   /* (port guards: the Xbox writes on) */
        plat_log(PLAT_LOG_WARN, "crowds: group %d not made (%s)", id, set ? "the table is full" : "no animation set");
        return;
    }
    CrowdGroup *g = &crowd_manager.group[crowd_manager.count++];
    g->id = id;
    g->count = 0;
    g->list = NULL;
    /* the controller was built once at start-up (0x26a30, a static object); init gives it a new
     * figure for the level */
    anim_ctl_construct(&g->ctl);
    if (!anim_ctl_init(&g->ctl, set, mesh, texture, NULL, NULL)) { crowd_manager.count--; return; }
    g->texture = texture;
    add_instance(g, matrix, n);
    anim_ctl_set_next_anim(&g->ctl, anim, 0, 0, 1.0f, 1, 0);   /* SetNextAnim(anim, 3, 0, 0, 1, 1, 0) */
}

/* the last asset of the tag with that name (CYoGameData's lists are filled newest first) */
static const uint8_t *find_asset(const Bundle *b, uint32_t tag, uint32_t name, uint32_t *hash)
{
    *hash = name;
    if (!b) return NULL;
    for (uint32_t i = b->count; i-- > 0;)
        if (bundle_tag(b, i) == tag && bundle_name(b, i) == name) return bundle_data(b, i);
    return NULL;
}

void crowd_record_matrix(const uint8_t *p, float m[16])
{
    int32_t n = (int32_t)rd32(p + 8);
    mat_identity(m);
    mat_translate(m, 0.0f, rdf(p + 0x10), 0.0f);
    mat_rotate(m, 0.0f, 0.0f, (float)(n + 1) * 3.14159274f);   /* (+8 + 1) x pi (0x184348) */
    mat_rotate(m, rdf(p + 0x20), rdf(p + 0x24), rdf(p + 0x28));
    mat_translate(m, rdf(p + 0x14), rdf(p + 0x18), rdf(p + 0x1c));
}

void crowd_create(const uint8_t *record, const Bundle *assets)             /* 0xf4fa0 */
{
    const uint8_t *d = record + 8 + rd32(record + 4);
    if (rd32(d)) return;                    /* (0xf5b90) */
    const uint8_t *p = d + 4;
    int32_t id = (int32_t)rd32(p + 4), n = (int32_t)rd32(p + 8), anim = (int32_t)rd32(p + 0xc);
    float m[16];
    crowd_record_matrix(p, m);
    uint32_t mh, sh, th;
    const uint8_t *mesh = find_asset(assets, 100, rd32(p + 0x38), &mh);
    const uint8_t *set = find_asset(assets, 150, rd32(p + 0x3c), &sh);
    const uint8_t *tex = find_asset(assets, 300, rd32(p + 0x40), &th);
    int before = crowd_manager.count;
    crowd_add(id, m, mesh, set, tex, n, anim);
    if (crowd_manager.count > before) {
        CrowdGroup *g = &crowd_manager.group[crowd_manager.count - 1];
        g->mesh_hash = mh;
        g->set_hash = sh;
        g->texture_hash = th;
    }
}

void crowd_manager_tick(uint32_t ms)                                        /* 0x8d860 */
{
    if (!instanced_characters_enabled) return;
    for (int i = 0; i < crowd_manager.count; i++) {
        CrowdGroup *g = &crowd_manager.group[i];
        anim_ctl_update(&g->ctl, ms);
        float move[4];
        take_root_motion(g, move);
        for (CrowdInstance *in = g->list; in; in = in->next) {
            instance_move(in, move);
            instance_box(in);
        }
    }
}
