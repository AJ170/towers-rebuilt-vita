/* Navigation: the enemies' walk maps (PathMapManager, CPathRoom, CPathDoor).
 *
 * Data: bundle tag 950 (docs/formats.md section 3e). A level has up to 32 rooms; a room is a
 * box, usually with a grid of 2 x 2 unit cells whose byte holds four 2-bit wall weights
 * (bits 7-6 +y, 5-4 +x, 3-2 -y, 1-0 -x; 0 = open, 3 = solid, 2 = soft). Doors join rooms;
 * a room x room table of route entries is the next-hop table for path finding.
 *
 * Directions (the original's numbering): 0 = +y (next row), 1 = +x, 2 = -y, 3 = -x.
 *
 * Layout notes: the manager has the same layout on PS2 and Xbox (+0 room count, +4 door count,
 * +8 doors[32], +0x88 routes[32][32], +0x1088 rooms[32]); CPathRoom is 0x3b0 bytes on the PS2
 * and 0x3a8 on the Xbox (the Xbox fields from the box on are 8 bytes lower, no 16-byte
 * vector alignment); CPathDoor is 0x180 / 0x178 (its 4 collision triangles at +0x40 / +0x38).
 *
 * Replaces (PS2 / Xbox): PathMapManager::BuildPathRooms 0x14ac40 / 0x5dc10, GetRoom 0x14b230
 * / 0x5cc70, ClearAllPathRoomOccupants 0x14b260 / 0x5cc40, Reset 0x14b2b0 / 0x5cc20,
 * WhichRoomAmIIn 0x14b300 / 0x5cbd0; CPathRoom::GoodRoom 0x14b560 / 0x5c940,
 * CreateOccupiedOverlay 0x14b580 / 0x5c280, DoIOccupyRoom 0x14bf30 / 0x5c250, UnoccupyTile
 * 0x14bf80 / 0x5c200, OccupyTile 0x14bff0 / 0x5c160, MoveGrid 0x14dbc0 / 0x5bab0,
 * GetWeightFromMap 0x14e690 / 0x5b7f0, Collide(line) 0x14f380 / 0x5d320, ClearPath 0x14f6c0
 * / 0x5d240 (+ its tile test 0x5d140), FindTilesFromHere2There 0x14f900 / 0x5ae10, PointIsIn
 * 0x150650 / 0x5adb0, GetCollisionThisTile 0x14e2a0 / 0x5b890, GetCollisionOverlapFromMap
 * 0x14dca0 / 0x5d7d0, Collide(circle) 0x14e9b0 / 0x5dff0, CollideWithDoors 0x14e7a0 /
 * 0x5d630, PGPathFinding 0x150130 / 0x5f130, FindPath 0x14c840 / 0x5e930, Relax 0x14c170
 * / 0x5e7a0, FindATile 0x14d2e0 / 0x5bf30, KnockOnWall 0x14d650 / 0x5bd70 (+ Xbox 0x5bec0),
 * AddToNodeList 0x14d940 / 0x5bc80; BranchNode::WeAlreadyHaveTile 0x14c730 / 0x5c0f0;
 * CPathDoor::Initialize (Xbox 0x5c950, inlined on the PS2), Collide 0x14b410 / 0x5ca50.
 */
#ifndef LOTR_PATHMAP_H
#define LOTR_PATHMAP_H

#include <stdint.h>

#include "collision.h"
#include "object.h"

#define PM_MAX_ROOMS     32
#define PM_MAX_DOORS     32
#define PM_MAX_OCCUPANTS 64
#define PM_MAX_TILES     256     /* FindTilesFromHere2There's buffers (it stops at 64) */
#define PM_OVERLAY_SIZE  0x4000  /* gDynamicPathRoomOverlay (Xbox 0x418c00) */

enum { PM_DIR_UP = 0, PM_DIR_RIGHT = 1, PM_DIR_DOWN = 2, PM_DIR_LEFT = 3 };
#define PM_NO_TILE 0xffff

typedef struct PathDoor {
    float p0[4];            /* +0x00: one corner (x, y, z) */
    float p1[4];            /* +0x10: the opposite corner */
    float normal[4];        /* +0x20 */
    int32_t room_back;      /* +0x30: room behind the normal (file float slot 9) */
    int32_t room_front;     /* +0x34: room in front of it (slot 10) */
    CollTri tri[4];         /* PS2 +0x40 / Xbox +0x38: the door as 4 triangles */
} PathDoor;

/* path finding nodes (PS2 TileNode 12 bytes, BranchNode 16 bytes; same on the Xbox) */
typedef struct TileNode {
    int32_t cost;               /* +0x00: walking cost from the start */
    struct TileNode *next;      /* +0x04 */
    uint16_t tile;              /* +0x08 */
} TileNode;

typedef struct BranchNode {
    int32_t state;              /* +0x00: the FindPath result below it (3 = none) */
    struct BranchNode *left;    /* +0x04: round the wall on the left */
    struct BranchNode *right;   /* +0x08 */
    TileNode *tiles;            /* +0x0c */
} BranchNode;

#define PM_TILE_POOL   0x200    /* gTilePool (PS2 0x3bf2d0 / Xbox 0x41cc18) */
#define PM_BRANCH_POOL 0x400    /* gBranchPool has 0x100 (PS2 0x3c0ad0 / Xbox 0x41e420) */

typedef struct PathRoom {
    int32_t link_door[8];   /* +0x00: door index of each link */
    int32_t link_room[8];   /* +0x20: the room on the other side */
    int32_t index;          /* +0x40 */
    int32_t links;          /* +0x44 */
    float box_min[4];       /* PS2 +0x50 / Xbox +0x48 */
    float box_max[4];       /* PS2 +0x60 / Xbox +0x58 */
    int32_t cell_size;      /* PS2 +0x70 / Xbox +0x68: 0 = a room without a grid */
    const uint8_t *cells;   /* PS2 +0x74 / Xbox +0x6c: cols x rows wall bytes (in the bundle) */
    const uint8_t *data_end; /* port: end of the asset (reads past it give 0, see pathmap.c) */
    int32_t cols, rows;     /* PS2 +0x78, +0x7c / Xbox +0x70, +0x74 */
    Obj *occupant[PM_MAX_OCCUPANTS]; /* PS2 +0x84 / Xbox +0x7c */
    int32_t occupants;      /* PS2 +0x184 / Xbox +0x17c */
    /* path finding state (FindPath), PS2 +0x388.. / Xbox +0x380.. */
    int32_t path_cost;      /* PS2 +0x388 / Xbox +0x380 */
    int32_t best_cost;      /* PS2 +0x394 / Xbox +0x38c: 100000 = none */
    BranchNode *root;       /* PS2 +0x398 / Xbox +0x390 */
    BranchNode *branch;     /* PS2 +0x39c / Xbox +0x394: the branch being searched */
    TileNode *tail;         /* PS2 +0x3a0 / Xbox +0x398 */
    TileNode *left_tail;    /* PS2 +0x3a4 / Xbox +0x39c */
    TileNode *right_tail;   /* PS2 +0x3a8 / Xbox +0x3a0 */
    uint8_t soft_walls_stop;    /* PS2 +0x3ac / Xbox +0x3a4 */
} PathRoom;

typedef struct RouteEntry {
    int32_t link;           /* which of the start room's links to take first */
    int32_t door;           /* the door through which the target room is finally entered */
    float distance;
    struct RouteEntry *next; /* +0x0c: list, newest first (the file order reversed) */
} RouteEntry;

typedef struct PathMap {
    int32_t rooms;          /* +0x00 */
    int32_t doors;          /* +0x04 */
    PathDoor *door[PM_MAX_DOORS];               /* +0x08 */
    RouteEntry *route[PM_MAX_ROOMS][PM_MAX_ROOMS]; /* +0x88: [from][to] */
    PathRoom *room[PM_MAX_ROOMS];               /* +0x1088 */
} PathMap;

extern PathMap pathmap;     /* the game's one manager (Xbox 0x41f428) */
/* gDynamicPathRoomOverlay: occupied cells of the room being path-found, same bit layout as a
 * cell byte (PS2 0x3c1ad0 / Xbox 0x418c00) */
extern uint8_t pm_overlay[PM_OVERLAY_SIZE];
extern int pm_overlay_stray;   /* port: overlay writes outside it that the original makes */

void pathmap_reset(PathMap *pm);                           /* Reset */
/* BuildPathRooms: parse a tag-950 asset (the room cells stay in `data`). 0 = ok. */
int pathmap_build(PathMap *pm, const uint8_t *data, uint32_t size);
void pathmap_free(PathMap *pm);
PathRoom *pathmap_get_room(const PathMap *pm, int i);      /* GetRoom: NULL for i < 0 */
int pathmap_which_room(const PathMap *pm, const float *p); /* WhichRoomAmIIn: -1 = none */
/* the newest route entry from room to room, as CActor::GetTraversalDistanceToGameObj (0x81820) reads
 * it: the door it leaves by, the door it comes in by (their first corners), the way between; 0 = none */
int pathmap_route(int from, int to, float out_door[3], float in_door[3], float *dist);
void pathmap_clear_occupants(PathMap *pm);                 /* ClearAllPathRoomOccupants */

int room_good(const PathRoom *r);                          /* GoodRoom: has a grid */
int room_point_in(const PathRoom *r, const float *p);      /* PointIsIn (the box, inclusive) */
int room_occupied_by(const PathRoom *r, const Obj *o);     /* DoIOccupyRoom */
void room_unoccupy(PathRoom *r, Obj *o);                   /* UnoccupyTile */
void room_occupy(PathRoom *r, Obj *o);                     /* OccupyTile */
/* GetWeightFromMap: the wall weight of `tile`'s side `dir`; with use_overlay, a non-zero
 * overlay weight wins. -1 for a bad direction. */
int room_weight(const PathRoom *r, unsigned tile, int dir, int use_overlay);
unsigned room_move(const PathRoom *r, int dir, unsigned tile); /* MoveGrid: PM_NO_TILE at the edge */
/* FindTilesFromHere2There: the cells a line from a to b (room-local, i.e. minus box_min)
 * crosses, clipped to the grid; returns the count (0 when both ends are outside), at most 64. */
int room_tiles_between(const PathRoom *r, const float *a, const float *b, uint16_t *tiles);
/* oracle only: 1 = compute the tile lines with the Xbox's x87 rounding (pathmap.c) */
extern int pm_x87;
/* the line from tile list to the centre of `tile`, without crossing a wall (Xbox 0x5d140) */
int room_clear_to_tile(const PathRoom *r, const float *from_local, unsigned tile, int use_overlay);
int room_clear_path(const PathRoom *r, const float *from, const float *to); /* ClearPath */
/* Collide(const ClVector&, const ClVector&, float, int*, bool*): the first wall the line from
 * `from` to `to` hits; returns how far `to` lies beyond that wall (0 = no wall), *dir = the
 * crossing direction, *soft = the wall has weight 2 */
float room_collide_line(const PathRoom *r, const float *from, const float *to, int *dir,
                        uint8_t *soft);
/* GetCollisionThisTile: how far a circle (x, y room-local inside `tile`, radius r) reaches
 * into the tile's walls when the tile itself is walled on 2 or 3 sides; *dir = the push
 * direction (4-7 = a corner: the diagonal), *soft = no wall of weight 3. */
float room_tile_collision(const PathRoom *r, unsigned tile, int *dir, float x, float y,
                          float rad, uint8_t *soft);
/* GetCollisionOverlapFromMap: the same against the wall on side *dir (or, when that side is
 * open, the walls of the neighbouring tile there) */
float room_overlap(const PathRoom *r, unsigned tile, int *dir, float x, float y, float rad,
                   uint8_t *soft);
/* Collide(const ClVector&, float, int*, bool*): a circle at p (world) against the room's
 * walls; returns the overlap (0 = none), *dir = direction code (0-3 a side, 4-7 a corner,
 * 8-15 a neighbour's wall), *soft as above */
float room_collide_circle(const PathRoom *r, const float *p, float rad, int *dir, uint8_t *soft);
/* the same two as the Xbox returns them (unrounded x87 values; the float versions round them) */
double room_collide_line_x(const PathRoom *r, const float *from, const float *to, int *dir,
                           uint8_t *soft);
double room_collide_circle_x(const PathRoom *r, const float *p, float rad, int *dir, uint8_t *soft);
/* CPathDoor::Collide: the segment a..b crosses one of the door's 4 triangles */
int door_collide(const PathDoor *d, const float *a, const float *b);
/* CollideWithDoors: the room the segment a -> b ends in when it passes one of the room's
 * doors (by the side of the door b lies on), else the room's own index */
int room_collide_doors(const PathMap *pm, const PathRoom *r, const float *a, const float *b);

/* PGPathFinding: where to walk next from `from` to reach `to` (both in the room): `to`
 * itself when the way is straight, else the centre of the first tile round the wall in
 * between (z = from's). 0 = no way (or a point outside the room). `max_gap`: walls that
 * close to the end (in tiles) are ignored. Leaves the search tree in the pools below. */
int room_find_path(PathRoom *r, const float *from, const float *to, float *out, int max_gap);
int branch_has_tile(const BranchNode *b, const TileNode *t, unsigned end);
extern TileNode pm_tile_pool[PM_TILE_POOL];
extern BranchNode pm_branch_pool[PM_BRANCH_POOL];
extern int pm_tile_count, pm_branch_count;   /* gTilePoolIndex, gBranchPoolIndex */
extern int pm_recursion;                     /* gRecursionCounter */
extern uint8_t pm_org_tile_used;             /* gOrgTileUsed */
extern int pm_branch_overflow;               /* port: allocations past the original's 256 */

/* CreateOccupiedOverlay: mark the outlines of the room's occupants in pm_overlay */
void room_create_overlay(const PathRoom *r);

/* occupant fields read here (until CCollObj is ported); Xbox offsets in pathmap.c */
typedef struct {
    int coll_type;          /* CCollObj +0x2a0: 3 = OBB */
    float radius;           /* +0x2ac */
    int use_corners;        /* PS2 +0x102 bit 4: outline from the four corners below */
    float corner[4][2];     /* PS2 +0x2cc, +0x2d8, +0x308, +0x2fc (x, y) */
    float obb[4][4];        /* getCollisionBoundingInfo() +0x80, +0x90, +0xc0, +0xd0 */
} OccupantShape;
/* the shape of an occupant; set by whoever owns the objects (the oracle, later CCollObj) */
extern const OccupantShape *(*pm_occupant_shape)(const Obj *o);

#endif
