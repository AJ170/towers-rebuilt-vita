/* Collision: triangles, the world collision tree and object-vs-object tests (ClCollision,
 * ClCollisionTriangle, ClWorldCollisionNode, CCollObj).
 *
 * Replaces (PS2 / Xbox): ClCollisionTriangle::initialize 0x17ffd0 / 0x410d0 (its normal
 * helper 0x3fca0), getInterpolationFactors 0x17f230 / 0x40cf0, isPointCollision 0x17ed50 (VU0
 * macro code) / 0x3fd30; ClCollision::isPointCollisionAll 0x204930 / 0x699c0 with
 * ClWorldCollisionNode beginCollision (Xbox 0x46010), isCollisionRecursive 0x25ca70 / 0x46120,
 * isLineInside 0x25e470 / 0x45ec0 + 0x45c10, the triangle part of endPointCollisionAll
 * 0x25d9f0 / 0x46b80 (Xbox list test 0x458d0); minimumPoint 0x17fab0 / 0x406a0;
 * isSpherePenetratingAll 0x204870 / 0x69aa0 (endSpherePenetratingAll 0x25d150 / 0x46d90, list
 * test 0x45a80, triangle test 0x41bd0); isSphereCollisionAll 0x2048d0 / 0x69a30
 * (endSphereCollisionAll 0x25d550 / 0x46ca0, list test 0x459a0, triangle test 0x41450 with
 * the edge test 0x40280).
 */
#ifndef LOTR_COLLISION_H
#define LOTR_COLLISION_H

#include <stdint.h>

#include "object.h"

/* ClCollisionTriangle (0x50 bytes on both machines): the three corners; each corner's w is
 * 1 / |edge normal| of the edge starting there (initialize), n.w = 1 / |face normal|.
 * The normal itself and the last 16 bytes come with the world data (initialize leaves them). */
typedef struct CollTri {
    float v0[4], v1[4], v2[4];  /* +0x00, +0x10, +0x20 */
    float n[4];                 /* +0x30 */
    float extra[4];             /* +0x40 */
} CollTri;

void colltri_init(CollTri *t, const float *a, const float *b, const float *c);
/* where p projects onto the triangle: *u along v0->v2, *v along the remaining edge to v1,
 * both clamped to 0..1 */
void colltri_interp(const CollTri *t, const float *p, float *u, float *v);
/* isPointCollision: does the segment pos .. pos + dir cross the triangle from its front side?
 * On a hit *t = the fraction along dir (-0.001 .. 1, clamped to 1) and normal = the face
 * normal (w = garbage, as in the original). Edges get a 0.005 tolerance. */
int colltri_hit(const CollTri *t, const float *pos, const float *dir, float *tout, float *normal);
/* minimumPoint: the point of the triangle nearest to p */
void colltri_closest(const CollTri *t, const float *p, float *out);
/* the penetration test: front-facing against dir and within r2 (squared) of the centre */
int colltri_penetrates(const CollTri *t, const float *centre, float r2, const float *dir, float *normal);
/* isSphereCollision of a triangle: a sphere of radius r moving from start along dir; *tout =
 * the fraction where it first touches (1 when it does not) */
int colltri_sphere(const CollTri *t, const float *start, float r, const float *dir, float *tout,
                   float *normal);
/* oracle only: 1 = the triangle test with the Xbox's x87 rounding (collision.c) */
extern int coll_x87;

/* ---- the world's collision tree (ClWorldCollisionNode; Xbox world asset, tag 0) ----------
 * Header +0x44 = the root node. Node (0x60 bytes): +0x00 box min, +0x10 box max (x, y, z, 0),
 * +0x20 children[8], +0x40 parent, +0x44 child count, +0x48 triangle lists, +0x4c..0x5c the
 * objects registered in the node at run time. Triangle lists: {u32 n, entries}, entry =
 * {u32 sector, list}, list = {u32 count, CollTri tris[count]}; a triangle's +0x4c byte holds
 * collision flags (ANDed with ClCollisionArg +0x44: a common bit = ignored). In the file all
 * pointers are offsets from the asset start; the port reads them as offsets. The PS2 world
 * keeps the same tree with VU0 data blocks instead (tested by VU0 microcode, not ported). */
typedef struct {
    const uint8_t *base;        /* the world asset */
    uint32_t size;
    uint32_t root;              /* offset of the root node */
} WorldColl;

#define WC_MAX_LEAVES 2048

/* ClCollisionArg (Xbox layout; the PS2's differs, see collision.c) */
struct CollObj;
typedef struct CollArg {
    float start[4];             /* +0x00 */
    float end[4];               /* +0x10: the segment's end (for the tree's box test) */
    float dir[4];               /* +0x20: end - start (for the triangle tests) */
    float radius;               /* +0x30 */
    float radius2;              /* +0x34 */
    const void *exclude[2];     /* +0x38, +0x3c: objects left out */
    uint32_t type_mask;         /* +0x40: object types tested (bit = type) */
    uint8_t tri_mask;           /* +0x44: triangle flags that make a triangle ignored */
    uint32_t coll_mask;         /* +0x48: ANDed with an object's +0x2a4 */
    float normal[4];            /* +0x4c: of the nearest hit */
    float t;                    /* +0x5c: its fraction of dir (1e7 before) */
    int32_t sector;             /* +0x60: the sector of a world hit, an object's material */
    const CollTri *tri;         /* +0x64 */
    const struct CollObj *obj;  /* +0x68: the object hit (NULL = the world) */
    uint32_t flags;             /* +0x6c: bit 0 = hit */
    /* ClCollisionIntersectionArg's extra part (isSphereIntersection) */
    int32_t count;              /* +0x70: objects found (at most 8) */
    const struct CollObj *hits[8]; /* +0x74 */
} CollArg;

int world_coll_open(WorldColl *w, const uint8_t *asset, uint32_t size);
/* the segment start..end, thickened by r + 0.1, touches the box (separating axes) */
int coll_segment_box(const float *bmin, const float *bmax, const float *a, const float *b, float r);
/* ClCollision::isPointCollisionAll: the nearest triangle the segment start + t * dir
 * (0 <= t <= 1) hits; objects are not tested yet (no CCollObj in the port) */
void world_point_collision_all(const WorldColl *w, CollArg *arg);
/* ClWorld::isPointCollision (Xbox 0x44760): the same over the world's triangles only */
void world_point_collision(const WorldColl *w, CollArg *arg);
/* the level's collision world (NULL = none loaded: the collision services do nothing) */
extern const WorldColl *coll_world;
/* ClCollision::isSpherePenetratingAll: the first triangle the sphere at `end` (squared
 * radius `radius2`, front faces against `dir`) touches; objects not yet */
void world_sphere_penetrating_all(const WorldColl *w, CollArg *arg);
/* ClCollision::isSphereCollisionAll: the nearest triangle a sphere (radius `radius`) moving
 * from start along dir touches; objects not yet */
void world_sphere_collision_all(const WorldColl *w, CollArg *arg);
extern uint32_t wc_leaf[WC_MAX_LEAVES];    /* the nodes a query visits (Xbox 0x3c3dac) */
extern int wc_leaves;                       /* (0x3c3da8) */

/* ---- objects (collobj.c) ---------------------------------------------------------------- */

/* BoundingInfo (0x12c bytes, the same on PS2 and Xbox) */
typedef struct BoundingInfo {
    float plane[6][4];          /* +0x00: the oriented box's face normals (outwards) */
    float corner[8][4];         /* +0x60 */
    float centre[4];            /* +0xe0 */
    float box_min[4];           /* +0xf0: axis-aligned bounds */
    float box_max[4];           /* +0x100 */
    float plane_d[6];           /* +0x110: n.p + d = 0 on each face, < 0 inside */
    float sphere_radius;        /* +0x128 */
} BoundingInfo;

/* the collision part of a CCollObj */
typedef struct CollObj {
    Obj *obj;                   /* flags100 / flags101 (Xbox +0x110), type (+0x114), pos (+0xf0) */
    float pos_w;                /* (the position's w, Xbox +0xfc) */
    int32_t coll_type;          /* +0x2a0: 0 sphere, 1 cylinder, 2 none, 3 oriented box */
    uint32_t coll_mask;         /* +0x2a4 */
    float radius;               /* +0x2ac */
    uint8_t material;           /* PS2 +0x10a / Xbox +0x11a */
    BoundingInfo bound;         /* getCollisionBoundingInfo() (Xbox CCollObj: this + 0x170) */
    float radius_xy;            /* Xbox +0x29c (the bounding info's +0x12c): its box's half
                                 * diagonal across (setAxisAligned) */
    uint32_t node;              /* port: the world tree node it is registered in */
    struct CollObj *next_in_node, *prev_in_node;   /* that node's list (its +0x4c list) */
    uint32_t scene_word;        /* Xbox +0x118: sector << 16 | scene entry (registerObject) */
    int32_t fixed_sector;       /* Xbox +0x128: keep the sector in `material` */
    /* the class's own tests (the vtable's +0x78 / +0x7c / +0x80) */
    int32_t coll_class;         /* COLL_CLASS_PLAIN (CCollObj's) or COLL_CLASS_WARG */
    int32_t char_kind;          /* the warg: its character kind (Xbox +0x2f0) */
    int32_t parts;              /* the warg: bodies in the penetration test (+0x550, 3) */
    float part_hit[4];          /* the warg: written by a hit, the part's position (+0x540) */
    float mass;                 /* Xbox +0x2a8 (CCollObj::GetMass 0xdd500; < 0 = never pushed) */
} CollObj;
enum { COLL_CLASS_PLAIN, COLL_CLASS_WARG };

void coll_normalize(float *v);
void coll_normalize_xbox(float *v);   /* D3DXVec3Normalize (Xbox 0xff0c2), bit-exact; see collobj.c */
int sf_sphere(const float *p1, const float *v1, float r1, const float *p2, const float *v2, float r2,
              float *t);
int sf_cylinder(float r, const float *start, const float *dir, const float *axis, const float *cyl,
                float *normal, float *t);
int sf_obb(const float *start, const float *dir, float r, const BoundingInfo *b, float *normal, float *t);
void collobj_point(const CollObj *o, CollArg *arg);         /* CCollObj::isPointCollision */
void collobj_sphere(const CollObj *o, CollArg *arg);        /* isSphereCollision */
void collobj_penetrating(const CollObj *o, CollArg *arg);   /* isSpherePenetrating */
void collobj_intersection(const CollObj *o, CollArg *arg);  /* isSphereIntersection */
/* BoundingInfo::setAxisAligned (Xbox 0x6a1f0, PS2 0x26ef80): the object's bounding info as the
 * box x0..x1, y0..y1, z0..z1 (corners, centre, box, the two radii; the face planes stay) */
void collobj_set_axis_aligned(CollObj *o, float x0, float x1, float y0, float y1, float z0, float z1);
/* BoundingInfo::setObjectAligned (Xbox 0x6b020): an oriented box from its eight corners */
void collobj_set_object_aligned(CollObj *o, const float corners[8][4]);

/* the objects registered in the tree's nodes: each node's run-time part (the original keeps
 * it at node +0x4c..+0x5c) */
typedef struct NodeRT {
    uint32_t node;              /* the node's offset (0 = free slot) */
    struct CollObj *head, *tail; /* +0x4c, +0x50: its objects, in filing order */
    int32_t count;              /* +0x54 */
    int32_t below_actors;       /* +0x58: objects filed below it (types 1, 2, 3, 0x17) */
    int32_t below_others;       /* +0x5c: the rest */
} NodeRT;
enum { WC_POINT, WC_SPHERE, WC_PENETRATING };
NodeRT *world_node_rt(uint32_t node);
void node_register(uint32_t node, CollObj *o);     /* ClWorldCollisionNode::registerObject */
void node_unregister(uint32_t node, CollObj *o);   /* unregisterObject */
/* every node's list and counts emptied */
void world_coll_clear_objects(void);
/* files o in `node` directly (what ClSceneRegistration does after finding the node) */
int world_coll_add_object(CollObj *o, uint32_t node);
/* the object part of the queries over the visited nodes (the non-dense registration mode) */
void world_coll_objects(const CollArg *arg, int kind);

#endif
