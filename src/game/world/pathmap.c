/* Navigation: PathMapManager, CPathRoom, CPathDoor (see pathmap.h). */
#include "pathmap.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

PathMap pathmap;
uint8_t pm_overlay[PM_OVERLAY_SIZE];
const OccupantShape *(*pm_occupant_shape)(const Obj *o);

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

/* Float -> int is a truncation on both machines (the Xbox code sets the x87 to chop around
 * each conversion, the PS2 uses cvt.w.s); the cell fraction x - cs * (int)(x / cs) equals the
 * Xbox's fmod for the 2-unit cells. */

/* ---- PathMapManager ------------------------------------------------------------------------ */

void pathmap_reset(PathMap *pm)
{
    memset(pm->room, 0, sizeof pm->room);
    pm->rooms = 0;
}

void pathmap_free(PathMap *pm)
{
    for (int i = 0; i < PM_MAX_ROOMS; i++) free(pm->room[i]);
    for (int i = 0; i < PM_MAX_DOORS; i++) free(pm->door[i]);
    for (int i = 0; i < PM_MAX_ROOMS; i++)
        for (int j = 0; j < PM_MAX_ROOMS; j++)
            for (RouteEntry *e = pm->route[i][j], *n; e; e = n) { n = e->next; free(e); }
    memset(pm, 0, sizeof *pm);
}

/* CPathDoor's 4 triangles: the door rectangle stands between p0 and p1 (x, y) from z0 to z1 */
static void door_init_triangles(PathDoor *d)
{
    float a[4] = { d->p0[0], d->p0[1], d->p0[2], 1.0f };   /* bottom at p0 */
    float b[4] = { d->p1[0], d->p1[1], d->p0[2], 1.0f };   /* bottom at p1 */
    float c[4] = { d->p1[0], d->p1[1], d->p1[2], 1.0f };   /* top at p1 */
    float e[4] = { d->p0[0], d->p0[1], d->p1[2], 1.0f };   /* top at p0 */
    colltri_init(&d->tri[0], a, b, c);   /* both windings of both halves */
    colltri_init(&d->tri[1], a, c, b);
    colltri_init(&d->tri[2], a, c, e);
    colltri_init(&d->tri[3], a, e, c);
}

/* BuildPathRooms (PS2 0x14ac40, Xbox 0x5dc10). The original allocates and does not check the
 * counts against its 32-entry arrays; the shipped maps stay within them. */
int pathmap_build(PathMap *pm, const uint8_t *data, uint32_t size)
{
    const uint8_t *p = data, *end = data + size;
    pathmap_free(pm);
    pm->rooms = (int32_t)rd32(p);
    p += 4;
    if (pm->rooms < 0 || pm->rooms > PM_MAX_ROOMS) return -1;
    for (int i = 0; i < pm->rooms; i++) {
        PathRoom *r = calloc(1, sizeof *r);
        if (!r) return -1;
        r->best_cost = 100000;
        r->cell_size = 0x18;    /* the constructor's defaults, overwritten below */
        r->cols = 0x20;
        r->rows = 0x20;
        pm->room[i] = r;
        r->cell_size = (int32_t)rdf(p);   /* stored as a float */
        if (r->cell_size == 0) {
            for (int k = 0; k < 3; k++) {
                r->box_min[k] = rdf(p + 4 + 4 * k);
                r->box_max[k] = rdf(p + 16 + 4 * k);
            }
            p += 28;
        } else {
            r->cols = (int32_t)rd32(p + 4);
            r->rows = (int32_t)rd32(p + 8);
            for (int k = 0; k < 3; k++) {
                r->box_min[k] = rdf(p + 12 + 4 * k);
                r->box_max[k] = rdf(p + 24 + 4 * k);
            }
            r->cells = p + 36;
            r->data_end = end;
            uint32_t n = (uint32_t)(r->cols * r->rows);
            p += 36 + n + ((4 - (n & 3)) & 3);
        }
        r->index = i;
        if (p > end) return -1;
    }
    pm->doors = (int32_t)rd32(p);
    p += 4;
    if (pm->doors < 0 || pm->doors > PM_MAX_DOORS) return -1;
    for (int i = 0; i < pm->doors; i++) {
        PathDoor *d = calloc(1, sizeof *d);
        if (!d) return -1;
        pm->door[i] = d;
        for (int k = 0; k < 3; k++) {
            d->p0[k] = rdf(p + 4 * k);
            d->p1[k] = rdf(p + 12 + 4 * k);
            d->normal[k] = rdf(p + 24 + 4 * k);
        }
        d->room_back = (int32_t)rd32(p + 36);
        d->room_front = (int32_t)rd32(p + 40);
        p += 44;
        door_init_triangles(d);
    }
    for (int i = 0; i < pm->rooms; i++, p += 4) pm->room[i]->links = (int32_t)rd32(p);
    for (int i = 0; i < pm->rooms; i++) {
        PathRoom *r = pm->room[i];
        if (r->links < 0 || r->links > 8) return -1;
        for (int k = 0; k < r->links; k++, p += 8) {
            r->link_door[k] = (int32_t)rd32(p);
            r->link_room[k] = (int32_t)rd32(p + 4);
        }
    }
    int32_t counts[PM_MAX_ROOMS][PM_MAX_ROOMS];
    for (int i = 0; i < pm->rooms; i++)
        for (int j = 0; j < pm->rooms; j++, p += 4) counts[i][j] = (int32_t)rd32(p);
    for (int i = 0; i < pm->rooms; i++)
        for (int j = 0; j < pm->rooms; j++)
            for (int k = 0; k < counts[i][j]; k++, p += 12) {
                RouteEntry *e = malloc(sizeof *e);
                if (!e) return -1;
                e->link = (int32_t)rd32(p);
                e->door = (int32_t)rd32(p + 4);
                e->distance = rdf(p + 8);
                e->next = pm->route[i][j];
                pm->route[i][j] = e;
            }
    return p <= end ? 0 : -1;
}

PathRoom *pathmap_get_room(const PathMap *pm, int i)
{
    return i < 0 ? NULL : pm->room[i];
}

int pathmap_which_room(const PathMap *pm, const float *p)
{
    if (!pm) return 0;
    for (int i = 0; i < pm->rooms; i++)
        if (pm->room[i] && room_point_in(pm->room[i], p)) return i;
    return -1;
}

/* the original walks rooms + 1 slots */
void pathmap_clear_occupants(PathMap *pm)
{
    for (int i = 0; i < pm->rooms + 1 && i < PM_MAX_ROOMS; i++)
        if (pm->room[i]) pm->room[i]->occupants = 0;
}

/* ---- CPathRoom: box, occupants ------------------------------------------------------------- */

int room_good(const PathRoom *r) { return r && r->cell_size != 0; }

int room_point_in(const PathRoom *r, const float *p)
{
    return r && r->box_min[0] <= p[0] && p[0] <= r->box_max[0] && r->box_min[1] <= p[1] &&
           p[1] <= r->box_max[1] && r->box_min[2] <= p[2] && p[2] <= r->box_max[2];
}

int room_occupied_by(const PathRoom *r, const Obj *o)
{
    for (int i = 0; i < r->occupants; i++)
        if (r->occupant[i] == o) return 1;
    return 0;
}

void room_unoccupy(PathRoom *r, Obj *o)
{
    for (int i = 0; i < r->occupants; i++)
        if (r->occupant[i] == o) {
            r->occupants--;
            r->occupant[i] = r->occupant[r->occupants];   /* the last one takes its place */
            return;
        }
}

/* OccupyTile: objects that block movement (+0x114 bit 2), are not at the origin (x or y set)
 * and are active / collidable (+0x100 bit 5, +0x101 bits 4 and 6) join the room's list when
 * they stand in its box. No room for more than 64: the original does not check. */
void room_occupy(PathRoom *r, Obj *o)
{
    if (!(o->flags114 & OBJ_IS_COLL) || (o->pos.x == 0.0f && o->pos.y == 0.0f)) return;
    if (!(o->flags100 & 0x20) || !(o->flags101 & 0x10) || !(o->flags101 & 0x40)) return;
    float p[3] = { o->pos.x, o->pos.y, o->pos.z };
    if (!room_point_in(r, p)) return;
    if (room_occupied_by(r, o)) return;
    if (r->occupants < PM_MAX_OCCUPANTS) r->occupant[r->occupants++] = o;
}

/* ---- CPathRoom: the grid ------------------------------------------------------------------- */

static int weight_of(uint8_t b, int dir)
{
    switch (dir) {
    case PM_DIR_UP: return b >> 6;
    case PM_DIR_RIGHT: return (b >> 4) & 3;
    case PM_DIR_DOWN: return (b >> 2) & 3;
    case PM_DIR_LEFT: return b & 3;
    default: return -1;
    }
}

/* a cell byte. The original also reads "tile" 0xffff (MoveGrid's edge value) from the
 * neighbour tests: that byte lies past the room's cells, in later data; past the end of the
 * asset the port reads 0. */
static uint8_t cell_byte(const PathRoom *r, unsigned tile)
{
    return r->cells + tile < r->data_end ? r->cells[tile] : 0;
}

int room_weight(const PathRoom *r, unsigned tile, int dir, int use_overlay)
{
    tile &= 0xffff;
    if (use_overlay) {
        int w = weight_of(tile < PM_OVERLAY_SIZE ? pm_overlay[tile] : 0, dir);
        if (w != 0) return w;   /* (a bad direction returns -1 here already) */
    }
    return weight_of(cell_byte(r, tile), dir);
}

unsigned room_move(const PathRoom *r, int dir, unsigned tile)
{
    tile &= 0xffff;
    int row = (int)tile / r->cols, col = (int)tile % r->cols;
    switch (dir) {
    case PM_DIR_LEFT: return col == 0 ? PM_NO_TILE : (tile - 1) & 0xffff;
    case PM_DIR_DOWN: return row == 0 ? PM_NO_TILE : (tile - (unsigned)r->cols) & 0xffff;
    case PM_DIR_RIGHT: return col == r->cols - 1 ? PM_NO_TILE : (tile + 1) & 0xffff;
    case PM_DIR_UP: return row == r->rows - 1 ? PM_NO_TILE : (tile + (unsigned)r->cols) & 0xffff;
    default: return tile;
    }
}

/* FindTilesFromHere2There (PS2 0x14f900, Xbox 0x5ae10): a DDA over the cells.
 * Quirk (both builds): an end point left of the grid is clipped to x = box_min.x (a world
 * coordinate) instead of 0. The last tile is the cell of the unclipped end point.
 *
 * The body is built twice: in single precision (the port), and with the Xbox's x87 rounding
 * (double intermediates, rounded to float where the original stores to a float variable)
 * for the oracle, which uses it to check that the rare different cells at exact cell
 * corners come from the machines' rounding (docs/port-architecture.md). Operation order as
 * on the Xbox ((n / d) * m; the PS2 has (n * m) / d). */
#define PM_TILES_FN(NAME, R, ST)                                                                \
static int NAME(const PathRoom *r, const float *a, const float *b, uint16_t *tiles)            \
{                                                                                               \
    const int cs = r->cell_size, cols = r->cols;                                                \
    const R fcs = (R)cs, w = (R)(cols * cs), h = (R)(r->rows * cs);                             \
    R ax = a[0], ay = a[1], bx = b[0], by = b[1];                                               \
    const R dx = (R)b[0] - (R)a[0], dy = (R)b[1] - (R)a[1];                                     \
    unsigned last = (unsigned)(cols * (int)(by / fcs) + (int)(bx / fcs));                       \
    int a_in = 0 <= ax && ax <= w && 0 <= ay && ay <= h;                                        \
    int b_in = 0 <= bx && bx <= w && 0 <= by && by <= h;                                        \
    if (!a_in && !b_in) return 0;                                                               \
    if (!a_in) {                                                                                \
        if (ax < 0) { ay = ST((-ax / dx) * dy + ay); ax = 0; }                                  \
        else if (w < ax) { ay = ST(ay - ((ax - w) / dx) * dy); ax = w; }                        \
        if (ay < 0) { ax = ST((-ay / dy) * dx + ax); ay = 0; }                                  \
        else if (h < ay) { ax = ST(ax - ((ay - h) / dy) * dx); ay = h; }                        \
    }                                                                                           \
    if (!b_in) {                                                                                \
        if (bx < 0) { by = ST((-bx / dx) * dy + by); bx = r->box_min[0]; }                      \
        else if (w < bx) { by = ST(by - ((bx - w) / dx) * dy); bx = w; }                        \
        if (by < 0) { bx = ST((-by / dy) * dx + bx); by = 0; }                                  \
        else if (h < by) { bx = ST(bx - ((by - h) / dy) * dx); by = h; }                        \
    }                                                                                           \
    int n = 1;                                                                                  \
    tiles[0] = (uint16_t)((int16_t)cols * (int16_t)(int)(ay / fcs) + (int16_t)(int)(ax / fcs)); \
    if (dx == 0 && dy == 0) return 1;                                                           \
    if ((dy < 0 ? -dy : dy) < (dx < 0 ? -dx : dx)) {   /* mostly along x: one column a step */ \
        R frac = ax - fcs * (R)(int)(ax * (1 / fcs)), step;                                     \
        if (dx > 0) { frac = -frac; step = fcs; }                                               \
        else { frac = fcs - frac; step = -fcs; }                                                \
        R x = ST(ax + frac), y = ST((1 / dx) * frac * dy + ay), ylast = ay;                     \
        int steps = abs((int)(bx / fcs) - (int)(ax / fcs));                                     \
        for (int i = 0; i < steps && n < 64; i++) {                                             \
            x = ST(x + step);                                                                   \
            y = ST(y + step * (1 / dx) * dy);                                                   \
            if ((int)(y / fcs) != (int)(ylast / fcs)) {   /* crossed a row first */             \
                int16_t t = (int16_t)((int16_t)cols * (int16_t)(int)(y / fcs) +                 \
                                      (int16_t)(int)(x / fcs) - (int16_t)(int)(step / fcs));    \
                if (dx < 0) t--;                                                                \
                tiles[n] = (uint16_t)t;                                                         \
                if (tiles[n] != tiles[n - 1]) { n++; ylast = y; }                               \
            }                                                                                   \
            int16_t t = (int16_t)((int16_t)cols * (int16_t)(int)(y / fcs) + (int16_t)(int)(x / fcs)); \
            if (dx < 0) t--;                                                                    \
            tiles[n++] = (uint16_t)t;                                                           \
        }                                                                                       \
    } else {                                            /* mostly along y */                    \
        R frac = ay - fcs * (R)(int)(ay * (1 / fcs)), step;                                     \
        if (dy > 0) { frac = -frac; step = fcs; }                                               \
        else { frac = fcs - frac; step = -fcs; }                                                \
        R y = ST(ay + frac), x = ST((1 / dy) * frac * dx + ax), xlast = ax;                     \
        int steps = abs((int)(by / fcs) - (int)(ay / fcs));                                     \
        for (int i = 0; i < steps && n < 64; i++) {                                             \
            x = ST(x + step * (1 / dy) * dx);                                                   \
            y = ST(y + step);                                                                   \
            if ((int)(x / fcs) != (int)(xlast / fcs)) {   /* crossed a column first */          \
                int16_t t = (int16_t)((int16_t)cols * (int16_t)(int)(y / fcs) +                 \
                                      (int16_t)(int)(x / fcs) -                                 \
                                      (int16_t)cols * (int16_t)(int)(step / fcs));              \
                if (dy < 0) t = (int16_t)(t - cols);                                            \
                tiles[n] = (uint16_t)t;                                                         \
                if (tiles[n] != tiles[n - 1]) { n++; xlast = x; }                               \
            }                                                                                   \
            int16_t t = (int16_t)((int16_t)cols * (int16_t)(int)(y / fcs) + (int16_t)(int)(x / fcs)); \
            if (dy < 0) t = (int16_t)(t - cols);                                                \
            tiles[n++] = (uint16_t)t;                                                           \
        }                                                                                       \
    }                                                                                           \
    if (tiles[n - 1] != (uint16_t)last) tiles[n++] = (uint16_t)last;                            \
    return n;                                                                                   \
}

#define PM_ST_NONE(v) (v)
#define PM_ST_FLOAT(v) ((double)(float)(v))
PM_TILES_FN(tiles_between_f, float, PM_ST_NONE)
PM_TILES_FN(tiles_between_x87, double, PM_ST_FLOAT)

int pm_x87;

int room_tiles_between(const PathRoom *r, const float *a, const float *b, uint16_t *tiles)
{
    return pm_x87 ? tiles_between_x87(r, a, b, tiles) : tiles_between_f(r, a, b, tiles);
}

/* the direction of the step from one tile of a list to the next */
static int step_dir(unsigned from, unsigned to)
{
    int d = (int)to - (int)from;
    if (d >= 1) return d < 2 ? PM_DIR_RIGHT : PM_DIR_UP;
    return d < -1 ? PM_DIR_DOWN : PM_DIR_LEFT;
}

/* walk a tile list until a wall: returns the index of the first tile whose exit is walled
 * (n = no wall), *w = that wall's weight */
static int first_wall(const PathRoom *r, const uint16_t *t, int n, int use_overlay, int *dir, int *w)
{
    int i = 1;
    *w = 0;
    for (; i < n; i++) {
        int d = step_dir(t[i - 1], t[i]);
        if (dir) *dir = d;
        *w = room_weight(r, t[i - 1], d, use_overlay);
        if (*w != 0) break;
    }
    return i;
}

/* the centre of a tile, room-local */
static void tile_centre(const PathRoom *r, unsigned tile, float *out)
{
    out[0] = (float)(r->cell_size * ((int)tile % r->cols) + r->cell_size / 2);
    out[1] = (float)(r->cell_size * ((int)tile / r->cols) + r->cell_size / 2);
    out[2] = 0.0f;
    out[3] = 1.0f;
}

int room_clear_to_tile(const PathRoom *r, const float *from_local, unsigned tile, int use_overlay)
{
    float c[4];
    uint16_t t[PM_MAX_TILES];
    int w;
    tile_centre(r, tile, c);
    int n = room_tiles_between(r, from_local, c, t);
    if (n < 2) return 1;
    return first_wall(r, t, n, use_overlay, NULL, &w) == n;
}

/* ClearPath (PS2 0x14f6c0, Xbox 0x5d240): from `from` to the centre of the cell `to` lies in */
int room_clear_path(const PathRoom *r, const float *from, const float *to)
{
    if (r->cell_size == 0) return 1;
    int tx = (int)floorf(to[0] - r->box_min[0]), ty = (int)floorf(to[1] - r->box_min[1]);
    unsigned tile = (unsigned)(tx / r->cell_size + r->cols * (ty / r->cell_size)) & 0xffff;
    float local[4] = { from[0] - r->box_min[0], from[1] - r->box_min[1],
                       from[2] - r->box_min[2], from[3] - r->box_min[3] };
    return room_clear_to_tile(r, local, tile, 1);
}

double room_collide_line_x(const PathRoom *r, const float *from, const float *to, int *dir,
                           uint8_t *soft)
{
    float a[4] = { from[0] - r->box_min[0], from[1] - r->box_min[1], 0.0f, 1.0f };
    float b[4] = { to[0] - r->box_min[0], to[1] - r->box_min[1], 0.0f, 1.0f };
    uint16_t t[PM_MAX_TILES];
    int w;
    int n = room_tiles_between(r, a, b, t);
    if (n < 2) return 0.0f;
    int i = first_wall(r, t, n, 0, dir, &w);
    if (i == n) return 0.0f;
    *soft = w == 2;
    const double cs = r->cell_size;
    const unsigned tile = t[i - 1];
    switch (*dir) {   /* (exact in double, as the x87 leaves them) */
    case PM_DIR_UP: return ((double)b[1] - cs * (double)((int)tile / r->cols)) - cs;
    case PM_DIR_DOWN: return cs * (double)((int)tile / r->cols) - b[1];
    case PM_DIR_RIGHT: return ((double)b[0] - cs * (double)((int)tile % r->cols)) - cs;
    case PM_DIR_LEFT: return cs * (double)((int)tile % r->cols) - b[0];
    default: return 0.0;
    }
}

float room_collide_line(const PathRoom *r, const float *from, const float *to, int *dir,
                        uint8_t *soft)
{
    return (float)room_collide_line_x(r, from, to, dir, soft);
}

/* ---- circles against walls ------------------------------------------------------------- */

/* the Xbox's single-precision SSE dot product ((x + y) + z) */
static float sse_dot3(const float *a, const float *b)
{
    volatile float xx = a[0] * b[0], yy = a[1] * b[1], zz = a[2] * b[2];
    volatile float s = xx + yy;
    return s + zz;
}

/* how far a circle at (x, y) with radius rad overlaps the segment (ax, ay, az) - (bx, by, bz),
 * clamped at 0. As the Xbox (squared distance 0x5aaf0 with SSE dots and D3DXVec3Normalize
 * 0xff0c2, whose z is scaled by the unrounded 1 / length; then rad - sqrt at x87 precision);
 * the PS2 inlines its own version. */
static double segment_overlap(float x, float y, float rad, float ax, float ay, float az,
                              float bx, float by, float bz)
{
    float mid[3] = { (ax + bx) * 0.5f, (ay + by) * 0.5f, (az + bz) * 0.5f };
    float d[3] = { bx - ax, by - ay, bz - az };
    float l2 = sse_dot3(d, d);
    float half = (float)(sqrt((double)l2) * 0.5);
    double e = (double)l2 - 1.0;
    if (!((double)-1e-5f <= e && e <= (double)1e-5f)) {   /* D3DXVec3Normalize */
        if (l2 <= 1e-10f) {
            d[0] = d[1] = d[2] = 0.0f;
        } else {
            float len = (float)sqrt((double)l2);
            double inv = 1.0 / (double)len;
            float invf = (float)inv;
            d[2] = (float)(inv * d[2]);
            d[1] = invf * d[1];
            d[0] = invf * d[0];
        }
    }
    float p[3] = { x - mid[0], y - mid[1], 0.0f - mid[2] };
    float t = sse_dot3(p, d);
    if (t < -half) t = -half;
    else if (t > half) t = half;
    float q[3];
    for (int k = 0; k < 3; k++) {
        float s = d[k] * t;
        q[k] = p[k] - s;
    }
    double o = (double)rad - sqrt((double)sse_dot3(q, q));
    return o >= 0.0 ? o : 0.0;
}

/* (the corner's overlap unrounded, as the Xbox returns it) */
static double tile_collision_x(const PathRoom *r, unsigned tile, int *dir, float x, float y,
                               float rad, uint8_t *soft)
{
    int w[4], walls = 0;
    *soft = 1;
    for (int d = 0; d < 4; d++) {
        w[d] = room_weight(r, tile, d, 0);
        if (w[d] != 0) {
            if (w[d] == 3) *soft = 0;
            walls++;
        }
    }
    if (walls == 4) return 0.0f;
    if (walls == 3) {               /* a dead end: pushed out through the open side */
        for (int d = 0; d < 4; d++)
            if (w[d] == 0) { *dir = (d + 2) & 3; break; }
        return rad;
    }
    if (walls != 2) { *soft = 0; return 0.0f; }
    int d = 0;
    while (d < 4 && w[d] == 0) d++;
    if (d == 4) { *soft = 0; return 0.0f; }
    if (d == 0 && w[3] != 0) d = 3;
    if (w[(d + 1) & 3] == 0) { *soft = 0; return 0.0f; }    /* two opposite walls */
    /* two walls meeting in a corner: the tile's diagonal away from that corner */
    const float cs = (float)r->cell_size;
    float ay, by;
    if (d == 0 || d == 2) { ay = cs; by = 0.0f; *dir = d == 0 ? 4 : 6; }
    else { ay = 0.0f; by = cs; *dir = d == 1 ? 5 : 7; }
    return segment_overlap(x, y, rad, 0.0f, ay, 0.0f, cs, by, 0.0f);
}

float room_tile_collision(const PathRoom *r, unsigned tile, int *dir, float x, float y,
                          float rad, uint8_t *soft)
{
    return (float)tile_collision_x(r, tile, dir, x, y, rad, soft);
}

/* the overlap with the wall on side `dir` of a tile, the circle (x, y, rad) local to the tile */
static float side_overlap(const PathRoom *r, int dir, float x, float y, float rad)
{
    const float cs = (float)r->cell_size;
    switch (dir) {
    case PM_DIR_LEFT: return rad - x;
    case PM_DIR_DOWN: return rad - y;
    case PM_DIR_RIGHT: return rad - (cs - x);
    case PM_DIR_UP: return rad - (cs - y);
    default: return 0.0f;
    }
}

float room_overlap(const PathRoom *r, unsigned tile, int *dir, float x, float y, float rad,
                   uint8_t *soft)
{
    int w = room_weight(r, tile, *dir, 0);
    if (w != 0) {
        *soft = w == 2;
        return side_overlap(r, *dir, x, y, rad);
    }
    unsigned next = room_move(r, *dir, tile);
    if (room_weight(r, next, *dir, 0) == 0) return 0.0f;
    int wl = room_weight(r, next, (*dir + 1) & 3, 0), wr = room_weight(r, next, (*dir + 3) & 3, 0);
    if (wl != 0 && wr != 0) {       /* the next tile is a dead end: its wall counts */
        *soft = !(wl == 3 || wr == 3);
        return side_overlap(r, *dir, x, y, rad);
    }
    if (wl == 0 && wr == 0) return 0.0f;
    /* one side wall in the next tile: the corner segment between the two walls */
    const float cs = (float)r->cell_size;
    float a[3] = { 0, 0, 0 }, b[3] = { 0, 0, 0 };
    int d = *dir;
    if (wr == 0) {
        *soft = wl == 2;
        switch (d) {
        case PM_DIR_LEFT: a[1] = cs; b[0] = -cs; *dir = 7; break;
        case PM_DIR_DOWN: b[0] = cs; b[1] = -cs; *dir = 6; break;
        case PM_DIR_RIGHT: a[0] = cs; b[0] = 2 * cs; b[1] = cs; *dir = 5; break;
        default: a[0] = cs; a[1] = cs; b[1] = 2 * cs; *dir = 4; break;
        }
    } else {
        *soft = wr == 2;
        switch (d) {
        case PM_DIR_LEFT: b[0] = -cs; b[1] = cs; *dir = 6; break;
        case PM_DIR_DOWN: a[0] = cs; b[1] = -cs; *dir = 5; break;
        case PM_DIR_RIGHT: a[0] = cs; a[1] = cs; b[0] = 2 * cs; *dir = 4; break;
        default: a[1] = cs; b[0] = cs; b[1] = 2 * cs; *dir = 7; break;
        }
    }
    return (float)segment_overlap(x, y, rad, a[0], a[1], a[2], b[0], b[1], b[2]);
}

/* one overlap test of Collide: keeps the biggest; `code` replaces a side direction (< 4) for
 * a neighbour's wall (-1 = keep) */
static void try_overlap(const PathRoom *r, unsigned tile, int dir, float x, float y, float rad,
                        int code, float *best, int *odir, uint8_t *osoft)
{
    uint8_t soft = 0;
    float o = room_overlap(r, tile & 0xffff, &dir, x, y, rad, &soft);
    if (code >= 0 && dir < 4) dir = code;
    if (*best < o) { *best = o; *odir = dir; *osoft = soft; }
}

double room_collide_circle_x(const PathRoom *r, const float *p, float rad, int *dir, uint8_t *soft)
{
    if (!room_point_in(r, p)) return 0.0;
    const int cs = r->cell_size;
    float x = p[0] - r->box_min[0], y = p[1] - r->box_min[1];
    int col = (int)(x / (float)cs), row = (int)(y / (float)cs);
    unsigned tile = (unsigned)(col + row * (int16_t)r->cols) & 0xffff;
    x -= (float)(col * cs);
    y -= (float)(row * cs);
    double own = tile_collision_x(r, tile, dir, x, y, rad, soft);
    if (own != 0.0) return own;   /* (unrounded; the neighbours' overlaps below are kept as floats) */
    float best = 0.0f;
    const float half = (float)cs / 2.0f;
    const unsigned cols = (unsigned)r->cols;
    int vy = y <= half ? PM_DIR_DOWN : PM_DIR_UP;   /* the nearer side in y and in x */
    int vx = x <= half ? PM_DIR_LEFT : PM_DIR_RIGHT;
    try_overlap(r, tile, vy, x, y, rad, -1, &best, dir, soft);
    try_overlap(r, tile, vx, x, y, rad, -1, &best, dir, soft);
    if (best > 0.0f) return best;
    /* the neighbours across the open sides: their walls along the other axis */
    int y_ok = vy == PM_DIR_DOWN ? row > 0 : row < r->rows - 1;
    int x_ok = vx == PM_DIR_LEFT ? col > 0 : col < r->cols - 1;
    if (y_ok && room_weight(r, tile, vy, 0) == 0)
        try_overlap(r, vy == PM_DIR_DOWN ? tile - cols : tile + cols, vx, x, y, rad,
                    vy == PM_DIR_DOWN ? (vx == PM_DIR_LEFT ? 0xf : 0xd) : (vx == PM_DIR_LEFT ? 0xe : 0xc),
                    &best, dir, soft);
    if (x_ok && room_weight(r, tile, vx, 0) == 0)
        try_overlap(r, vx == PM_DIR_LEFT ? tile - 1 : tile + 1, vy, x, y, rad,
                    vx == PM_DIR_LEFT ? (vy == PM_DIR_DOWN ? 0xb : 9) : (vy == PM_DIR_DOWN ? 10 : 8),
                    &best, dir, soft);
    return best;
}

float room_collide_circle(const PathRoom *r, const float *p, float rad, int *dir, uint8_t *soft)
{
    return (float)room_collide_circle_x(r, p, rad, dir, soft);
}

/* ---- doors --------------------------------------------------------------------------------- */

int door_collide(const PathDoor *d, const float *a, const float *b)
{
    float dir[4] = { b[0] - a[0], b[1] - a[1], b[2] - a[2], b[3] - a[3] }, t, n[4];
    for (int i = 0; i < 4; i++)
        if (colltri_hit(&d->tri[i], a, dir, &t, n)) return 1;
    return 0;
}

int room_collide_doors(const PathMap *pm, const PathRoom *r, const float *a, const float *b)
{
    for (int k = 0; k < r->links; k++) {
        const PathDoor *d = pm->door[r->link_door[k]];
        if (!door_collide(d, a, b)) continue;
        float vx = b[0] - d->p0[0], vy = b[1] - d->p0[1], vz = b[2] - d->p0[2];
        float l = 1.0f / sqrtf(vz * vz + vx * vx + vy * vy);
        float s = vz * l * d->normal[2] + vx * l * d->normal[0] + vy * l * d->normal[1];
        return s >= 0.0f ? d->room_front : d->room_back;
    }
    return r->index;
}

/* ---- path finding (FindPath and its helpers) ----------------------------------------------- */

TileNode pm_tile_pool[PM_TILE_POOL];
BranchNode pm_branch_pool[PM_BRANCH_POOL];
int pm_tile_count, pm_branch_count, pm_recursion, pm_branch_overflow;
uint8_t pm_org_tile_used;

/* gTilePool: no more than 512 nodes, NULL when full */
static TileNode *tile_alloc(void)
{
    if (pm_tile_count >= PM_TILE_POOL) return NULL;
    TileNode *t = &pm_tile_pool[pm_tile_count++];
    t->tile = PM_NO_TILE;
    t->next = NULL;
    t->cost = 0;
    return t;
}

/* gBranchPool (256 nodes): the original never checks the index; past the end it writes into
 * the next globals. The port's pool is larger and counts such cases in pm_branch_overflow. */
static BranchNode *branch_alloc(void)
{
    if (pm_branch_count >= 0x100) pm_branch_overflow++;
    BranchNode *b = &pm_branch_pool[pm_branch_count < PM_BRANCH_POOL ? pm_branch_count : PM_BRANCH_POOL - 1];
    pm_branch_count++;
    b->left = b->right = NULL;
    b->tiles = NULL;
    b->state = 3;
    return b;
}

/* the walking cost between two tiles: the distance in cells, rounded up (+ 0.999) */
static int tile_distance(const PathRoom *r, unsigned a, unsigned b)
{
    int dx = (int)fabsf((float)((int)a % r->cols - (int)b % r->cols));
    int dy = (int)fabsf((float)((int)a / r->cols - (int)b / r->cols));
    return (int)(sqrtf((float)(dx * dx + dy * dy)) + 0.999f);
}

/* BranchNode::WeAlreadyHaveTile (PS2 0x14c730, Xbox 0x5c0f0): is `t`'s tile already in the
 * tree at no more cost? (the end tile never counts) */
int branch_has_tile(const BranchNode *b, const TileNode *t, unsigned end)
{
    if (!b->tiles || t->tile == (uint16_t)end) return 0;
    for (const TileNode *n = b->tiles; n; n = n->next)
        if (n->tile == t->tile) return n->cost <= t->cost;
    int found = 0;
    if (b->left) found = branch_has_tile(b->left, t, end);
    if (!found && b->right) found = branch_has_tile(b->right, t, end);
    return found;
}

/* AddToNodeList (PS2 0x14d940, Xbox 0x5bc80): append `tile` to the left (side 3) or right
 * list; PM_NO_TILE when that makes the path dearer than the best one found */
static unsigned add_to_node_list(PathRoom *r, int side, unsigned tile, unsigned end)
{
    TileNode *n = tile_alloc();
    if (!n) return PM_NO_TILE;
    n->tile = (uint16_t)tile;
    TileNode **tail = side == 3 ? &r->left_tail : &r->right_tail;
    if ((*tail)->tile != (uint16_t)tile) {      /* (else the new node stays unused) */
        n->cost = (*tail)->cost + tile_distance(r, tile, (*tail)->tile);
        (*tail)->next = n;
        *tail = n;
    }
    if (r->best_cost < (*tail)->cost) return PM_NO_TILE;
    if ((uint16_t)tile == (uint16_t)end) r->best_cost = (*tail)->cost;
    return tile & 0xffff;
}

/* the step in `dir` when the tile's side is open, else 0 (0xffff at the grid's edge) */
static unsigned open_step(const PathRoom *r, unsigned tile, int dir)
{
    return room_weight(r, tile, dir, 1) == 0 ? room_move(r, dir, tile) & 0xffff : 0;
}

/* KnockOnWall (PS2 0x14d650, Xbox 0x5bd70): follow the wall in front (direction `dir`) by
 * turning `side` (3 = left, 1 = right) until the way in `dir` opens again; at most 4 nested
 * turns and 32 steps each. Without `probe` the tiles walked are added to the side's list.
 * Quirk: a step to tile 0 counts as blocked. */
static unsigned knock_on_wall(PathRoom *r, int dir, unsigned tile, unsigned end, int side,
                              int *depth, int probe)
{
    if (*depth >= 4) return PM_NO_TILE;
    (*depth)++;
    unsigned t = tile & 0xffff;
    for (int i = 0; i < 0x20; i++) {
        int d = dir < 0 ? dir + 4 : dir;
        unsigned ahead = open_step(r, t, d);
        if (ahead != 0 && ahead != PM_NO_TILE) {   /* open again */
            if (!probe) return add_to_node_list(r, side, t, end) & 0xffff;
            return t;
        }
        int d2 = (dir + side) & 3;
        unsigned n = open_step(r, t, d2);
        if (n == 0xfffe) {          /* (only from "tile" 0xffff) */
            n = 0;
            if (r->soft_walls_stop) return add_to_node_list(r, side, t, end) & 0xffff;
        }
        if (n == 0) {
            n = knock_on_wall(r, d2, t, end, side, depth, probe) & 0xffff;
            if (n == PM_NO_TILE) { (*depth)--; return PM_NO_TILE; }
            if (n == (end & 0xffff)) return n;
        } else {
            if ((end & 0xffff) == n) return add_to_node_list(r, side, n, end) & 0xffff;
            unsigned m = open_step(r, n, dir < 0 ? dir + 4 : dir);
            if (m != 0) {
                if (!probe) add_to_node_list(r, side, n, end);
                (*depth)--;
                return m;
            }
        }
        t = n;
    }
    (*depth)--;
    return PM_NO_TILE;
}

/* KnockOnWall from `tile`, then one step back (the Xbox helper 0x5bec0) */
static unsigned knock_and_step_back(PathRoom *r, int dir, unsigned tile, unsigned end, int side_sel)
{
    int depth = 0, side = side_sel == 0 ? 3 : (side_sel == 1 ? 1 : 0);
    unsigned k = knock_on_wall(r, dir, tile, end, side, &depth, 0);
    if (k == PM_NO_TILE) return PM_NO_TILE;
    return room_move(r, (dir + 2) & 3, k) & 0xffff;
}

/* FindATile (PS2 0x14d2e0, Xbox 0x5bf30): the next tile along the wall, side 0 = left,
 * 1 = right, `it` turns so far; a tile already level with the end in that direction stays */
static unsigned find_a_tile(PathRoom *r, int dir, unsigned tile, unsigned end, int side, int it)
{
    int rot = side == 0 ? 3 : (side == 1 ? 1 : 0);
    int d = (dir + it * (4 - rot)) & 3;
    const int cols = r->cols;
    int tr = (int)(tile & 0xffff) / cols, tc = (int)(tile & 0xffff) % cols;
    int er = (int)(end & 0xffff) / cols, ec = (int)(end & 0xffff) % cols;
    int stay;
    switch (d) {
    case 3: stay = side == 0 ? er <= tr : tr <= er; break;
    case 2: stay = side == 0 ? tc <= ec : ec <= tc; break;
    case 1: stay = side == 0 ? tr <= er : er <= tr; break;
    default: stay = side == 0 ? ec <= tc : tc <= ec; break;
    }
    if (stay) return tile;
    unsigned next = room_move(r, d, tile);
    return knock_and_step_back(r, (d + 4 - rot) & 3, next, end, side);
}

/* is the line between the two points free of walls (overlay included)? */
static int line_clear(const PathRoom *r, const float *a, const float *b)
{
    uint16_t t[PM_MAX_TILES];
    int w;
    int n = room_tiles_between(r, a, b, t);
    return n <= 1 || first_wall(r, t, n, 1, NULL, &w) == n;
}

/* Relax (PS2 0x14c170, Xbox 0x5e7a0): shortcut the new branch's tiles that the parent's last
 * tile (or the start point, when that is the start tile) sees directly */
static void relax(PathRoom *r, int fx, int fy, BranchNode *b, int which)
{
    TileNode *last = b->tiles;
    while (last->next) last = last->next;
    BranchNode *child = which == 1 ? b->left : b->right;
    TileNode *cur = child->tiles;
    int changed = 0;
    const int cs = r->cell_size;
    unsigned start = (unsigned)(fx / cs + r->cols * (fy / cs));
    while (cur->next) {
        TileNode *nx = cur->next;
        float a[4], c[4];
        if (last->tile == start) { a[0] = (float)fx; a[1] = (float)fy; a[2] = 0.0f; a[3] = 1.0f; }
        else tile_centre(r, last->tile, a);
        tile_centre(r, nx->tile, c);
        int ok = line_clear(r, a, c);
        cur = nx;
        if (!ok) break;
        int cost = last->cost + tile_distance(r, last->tile, nx->tile);
        if (nx->cost < cost) break;
        changed = 1;
        child->tiles = nx;
        nx->cost = cost;
    }
    if (changed)
        for (; cur->next; cur = cur->next)
            cur->next->cost = cur->cost + tile_distance(r, cur->tile, cur->next->tile);
}

/* FindPath (PS2 0x14c840, Xbox 0x5e930): from (fx, fy) towards (tx, ty) (room-local units):
 * straight on until a wall, then both ways round it (left and right branches), recursively
 * (at most 33 deep). Returns the cost (100000 = no way), *state 0 = straight there, 1 = by
 * the left branch, 2 = by the right one, 3 = none. `max_gap`: a wall that close to the end
 * does not count. */
static int find_path(PathRoom *r, int fx, int fy, int tx, int ty, unsigned org_tile, int *state,
                     int max_gap)
{
    int cost_l = 0, cost_r = 0;
    if (pm_recursion >= 0x21) {
        pm_recursion++;
        *state = 3;
        return 100000;
    }
    BranchNode *br = r->branch;
    const int cs = r->cell_size, cols = r->cols;
    float a[4] = { (float)fx, (float)fy, 0.0f, 1.0f }, b[4] = { (float)tx, (float)ty, 0.0f, 1.0f };
    pm_recursion++;
    uint16_t t[PM_MAX_TILES];
    int n = room_tiles_between(r, a, b, t);
    unsigned end = (unsigned)(tx / cs + cols * (ty / cs)) & 0xffff;
    if (n < 2) {
        if (r->tail->cost < r->best_cost) { r->best_cost = r->tail->cost; *state = 0; return r->best_cost; }
        *state = 3;
        return 100000;
    }
    int dir = 0, w, i = first_wall(r, t, n, 1, &dir, &w);
    TileNode *tn = tile_alloc();
    if (!tn) { *state = 3; return 100000; }
    tn->tile = t[i - 1];
    tn->cost = r->tail->cost + tile_distance(r, r->tail->tile, tn->tile);
    if (abs(i - n) <= max_gap) {        /* no wall before the end (or close enough) */
        r->tail->next = tn;
        if (tn->cost < r->best_cost) { r->best_cost = tn->cost; *state = 0; return r->best_cost; }
        *state = 3;
        return 100000;
    }
    unsigned wall = t[i - 1];
    TileNode *L = tile_alloc(), *R = tile_alloc();
    if (!L || !R) { *state = 3; return 100000; }
    L->tile = R->tile = (uint16_t)wall;
    L->cost = R->cost = tn->cost;
    r->left_tail = L;
    r->right_tail = R;
    int depth = 0;
    unsigned k = knock_on_wall(r, dir, wall, end, 3, &depth, 0);
    unsigned lt = k == PM_NO_TILE ? PM_NO_TILE : room_move(r, (dir + 2) & 3, k) & 0xffff;
    depth = 0;
    k = knock_on_wall(r, dir, wall, end, 1, &depth, 0);
    unsigned rt = k == PM_NO_TILE ? PM_NO_TILE : room_move(r, (dir + 2) & 3, k) & 0xffff;
    if (lt == end) { lt = PM_NO_TILE; cost_l = r->left_tail->cost; }
    if (rt == end) { rt = PM_NO_TILE; cost_r = r->right_tail->cost; }
    /* walk the left side along the wall */
    if (lt != PM_NO_TILE) {
        if (lt == (org_tile & 0xffff)) {
            if (!pm_org_tile_used) { r->left_tail->cost = 0; pm_org_tile_used = 1; }
            else lt = PM_NO_TILE;
        } else if (branch_has_tile(r->root, r->left_tail, end)) lt = PM_NO_TILE;
    }
    for (int it = 0; lt != PM_NO_TILE;) {
        unsigned t2 = find_a_tile(r, dir, lt, end, 0, it) & 0xffff;
        if (branch_has_tile(r->root, r->left_tail, end)) t2 = PM_NO_TILE;
        if (t2 == PM_NO_TILE) { L->tile = PM_NO_TILE; lt = PM_NO_TILE; break; }
        if (t2 == lt) break;
        int more = it < 0x21;
        it++;
        lt = t2;
        if (!more) { L->tile = PM_NO_TILE; break; }   /* (lt keeps its value) */
    }
    BranchNode *bl = branch_alloc();
    if (lt != PM_NO_TILE) { bl->tiles = L; br->left = bl; relax(r, fx, fy, br, 1); }
    /* the right side */
    if (rt != PM_NO_TILE) {
        if (rt == (org_tile & 0xffff)) {
            if (!pm_org_tile_used) { r->right_tail->cost = 0; pm_org_tile_used = 1; }
            else rt = PM_NO_TILE;
        } else if (branch_has_tile(r->root, r->right_tail, end)) rt = PM_NO_TILE;
    }
    for (int it = 0; rt != PM_NO_TILE;) {
        unsigned t2 = find_a_tile(r, dir, rt, end, 1, it) & 0xffff;
        if (branch_has_tile(r->root, r->right_tail, end)) t2 = PM_NO_TILE;
        if (t2 == PM_NO_TILE) { rt = PM_NO_TILE; R->tile = PM_NO_TILE; break; }
        if (t2 == rt) break;
        int more = it < 0x21;
        it++;
        rt = t2;
        if (!more) { rt = PM_NO_TILE; break; }        /* (unlike the left side: R keeps its tile) */
    }
    BranchNode *brr = branch_alloc();
    if (rt != PM_NO_TILE) { brr->tiles = R; br->right = brr; relax(r, fx, fy, br, 2); }
    TileNode *right_tail = r->right_tail;
    if (lt == PM_NO_TILE) {
        if (cost_l == 0) cost_l = 100000;
    } else {
        r->branch = br->left;
        r->tail = r->left_tail;
        float c[4];
        tile_centre(r, lt, c);
        cost_l = r->left_tail->cost;
        cost_l += find_path(r, (int)c[0], (int)c[1], tx, ty, org_tile, state, max_gap);
        pm_recursion--;
        r->branch->state = *state;
    }
    if (rt == PM_NO_TILE) {
        if (cost_r == 0) cost_r = 100000;
    } else {
        r->branch = br->right;
        r->tail = right_tail;
        float c[4];
        tile_centre(r, rt, c);
        TileNode *last = br->right->tiles;
        while (last->next) last = last->next;
        cost_r = last->cost;
        cost_r += find_path(r, (int)c[0], (int)c[1], tx, ty, org_tile, state, max_gap);
        pm_recursion--;
        r->branch->state = *state;
    }
    if (cost_l < 100000 || cost_r < 100000) {
        if (cost_l < cost_r) *state = 1;
        else if (cost_r < 100000) { *state = 2; cost_l = cost_r; }
        else { *state = 3; cost_l = 100000; }
    } else {
        *state = 3;
        cost_l = 100000;
    }
    return cost_l;
}

static void path_reset_pools(void)
{
    pm_recursion = 0;
    pm_org_tile_used = 0;
    pm_tile_count = 0;
    pm_branch_count = 0;
}

int room_find_path(PathRoom *r, const float *from, const float *to, float *out, int max_gap)
{
    path_reset_pools();
    if (!room_point_in(r, from) || !room_point_in(r, to)) {
        path_reset_pools();
        return 0;
    }
    if (r->cell_size == 0) {
        for (int k = 0; k < 4; k++) out[k] = to[k];
        return 1;
    }
    room_create_overlay(r);
    r->best_cost = 100000;
    int fx = (int)floorf(from[0] - r->box_min[0]), fy = (int)floorf(from[1] - r->box_min[1]);
    int tx = (int)floorf(to[0] - r->box_min[0]), ty = (int)floorf(to[1] - r->box_min[1]);
    TileNode *start = tile_alloc();
    if (!start) return 0;
    const int cs = r->cell_size;
    start->tile = (uint16_t)((int16_t)(fx / cs) + (int16_t)r->cols * (int16_t)(fy / cs));
    r->tail = start;
    BranchNode *root = branch_alloc();
    r->root = r->branch = root;
    root->tiles = start;
    int state = 3;
    r->path_cost = find_path(r, fx, fy, tx, ty, start->tile, &state, max_gap);
    r->root->state = state;
    unsigned tile;
    if (state == 0) tile = (unsigned)(tx / cs + r->cols * (ty / cs)) & 0xffff;
    else if (state == 1) tile = r->root->left->tiles->tile;
    else if (state == 2) tile = r->root->right->tiles->tile;
    else return 0;
    if (state == 0) {               /* straight there */
        for (int k = 0; k < 4; k++) out[k] = to[k];
        return 1;
    }
    out[0] = (float)cs / 2.0f + (float)(cs * ((int)tile % r->cols)) + r->box_min[0];
    out[1] = (float)cs / 2.0f + (float)(cs * ((int)tile / r->cols)) + r->box_min[1];
    out[2] = from[2];
    out[3] = 1.0f;
    return 1;
}

/* ---- CreateOccupiedOverlay ----------------------------------------------------------------- */

int pm_overlay_stray;

/* an overlay write. The original does not check the index: an outline's last tile (the cell
 * of an end point outside the grid) or a circle outside the room's box writes before or past
 * the overlay - into the path finder's globals and pools on the Xbox (0x418bf8..0x428c00).
 * The port skips such writes and counts them. */
static void overlay_or(long i, uint8_t bits)
{
    if (i >= 0 && i < PM_OVERLAY_SIZE) pm_overlay[i] |= bits;
    else pm_overlay_stray++;
}

/* wall in every tile of a list on all four sides from its neighbours' view */
static void overlay_mark_tiles(const PathRoom *r, const uint16_t *t, int n)
{
    for (int i = 0; i < n; i++) {
        long tile = t[i];
        unsigned col = (unsigned)tile % (unsigned)r->cols, row = (unsigned)tile / (unsigned)r->cols;
        if (col != 0) overlay_or(tile - 1, 0x30);                        /* left neighbour's +x */
        if (row != 0) overlay_or(tile - r->cols, 0xc0);                  /* lower one's +y */
        if (col < (unsigned)r->cols - 1u) overlay_or(tile + 1, 0x03);    /* right one's -x */
        if (row < (unsigned)r->rows - 1u) overlay_or(tile + r->cols, 0x0c); /* upper one's -y */
    }
}

static void overlay_outline(const PathRoom *r, float pts[4][4])
{
    uint16_t t[PM_MAX_TILES];
    for (int k = 0; k < 4; k++) {
        int n = room_tiles_between(r, pts[k], pts[(k + 1) & 3], t);
        overlay_mark_tiles(r, t, n);
    }
}

/* CreateOccupiedOverlay (PS2 0x14b580, Xbox 0x5c280). Only this room's cols x rows bytes are
 * cleared (the PS2 clears in 64-byte blocks, i.e. up to 63 bytes more): the rest keeps another
 * room's marks, and ClearPath / FindPath read the overlay without building it first. */
void room_create_overlay(const PathRoom *r)
{
    size_t n = (size_t)(r->cols * r->rows);
    memset(pm_overlay, 0, n < sizeof pm_overlay ? n : sizeof pm_overlay);
    for (int i = 0; i < r->occupants; i++) {
        const Obj *o = r->occupant[i];
        const OccupantShape *s = pm_occupant_shape ? pm_occupant_shape(o) : NULL;
        if (!s) continue;
        float pts[4][4];
        if (s->use_corners) {           /* a fixed outline (z 0, w 1 before the box) */
            for (int k = 0; k < 4; k++) {
                pts[k][0] = s->corner[k][0] - r->box_min[0];
                pts[k][1] = s->corner[k][1] - r->box_min[1];
                pts[k][2] = 0.0f - r->box_min[2];
                pts[k][3] = 1.0f - r->box_min[3];
            }
            overlay_outline(r, pts);
        } else if (s->coll_type == 3) { /* an oriented box: its corners pushed out by 1 */
            for (int k = 0; k < 4; k++)
                for (int c = 0; c < 4; c++) pts[k][c] = s->obb[k][c] - r->box_min[c];
            float cx = pts[0][0] + pts[2][0], cy = pts[0][1] + pts[2][1];
            float cw = pts[0][3] + pts[2][3];
            for (int k = 0; k < 4; k++) {
                float ex = pts[k][0] - cx * 0.5f, ey = pts[k][1] - cy * 0.5f;
                float l = 1.0f / sqrtf(ey * ey + ex * ex);
                pts[k][0] += ex * l * 1.0f;
                pts[k][1] += ey * l * 1.0f;
                pts[k][2] += 0.0f;
                pts[k][3] += (pts[k][3] - cw * 0.5f) * 1.0f;
            }
            overlay_outline(r, pts);
        } else {                        /* a circle: the square of cells around it */
            float rad = s->radius;
            float x = o->pos.x - r->box_min[0], y = o->pos.y - r->box_min[1];
            int c0 = (int)((x - rad) / 2.0f), c1 = (int)((x + rad) / 2.0f);
            int r0 = (int)((y - rad) / 2.0f), r1 = (int)((y + rad) / 2.0f);
            if (c0 < 0) c0 = 0;
            if (c1 > r->cols - 1) c1 = r->cols - 1;
            if (r0 < 0) r0 = 0;
            if (r1 > r->rows - 1) r1 = r->rows - 1;
            for (int c = c0; c < c1; c++)
                if (r0 > 0) overlay_or((long)(r0 - 1) * r->cols + c, 0xc0);
            for (int c = c0; c < c1; c++) overlay_or((long)r1 * r->cols + c, 0x0c);
            for (int k = r0; k < r1; k++)
                if (c0 > 0) overlay_or((long)k * r->cols + c0 - 1, 0x30);
            for (int k = r0; k < r1; k++) overlay_or((long)k * r->cols + c1, 0x03);
        }
    }
}

int pathmap_route(int from, int to, float out_door[3], float in_door[3], float *dist)
{
    if (from < 0 || to < 0 || from >= PM_MAX_ROOMS || to >= PM_MAX_ROOMS) return 0;
    const RouteEntry *e = pathmap.route[from][to];
    const PathRoom *r = pathmap_get_room(&pathmap, from);
    if (!e || !r || e->link < 0 || e->link >= 8 || e->door < 0 || e->door >= PM_MAX_DOORS) return 0;
    int d = r->link_door[e->link];
    if (d < 0 || d >= PM_MAX_DOORS || !pathmap.door[d] || !pathmap.door[e->door]) return 0;
    memcpy(out_door, pathmap.door[d]->p0, 12);
    memcpy(in_door, pathmap.door[e->door]->p0, 12);
    *dist = e->distance;
    return 1;
}
