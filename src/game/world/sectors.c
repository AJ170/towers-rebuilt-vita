/* ClWorld's sector visibility and the ShowSector command (see sectors.h). */
#include "sectors.h"
#include "machine.h"
#include "script/lua.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *sector_visible;   /* Xbox 0x3c35cc (NULL: the world has portals, 0x3c35c8 = 0) */
static int sector_count;

/* the portals (header +0x14 count, +0x34 table of 0xf0-byte records): +0x10 box min, +0x1c box max, +0x28 / +0x2c the
   two sectors, +0x38 bit 0 on, +0x3c the name ("Portal_N"), two triangles at +0x50 and +0xa0 (three x, y, z, w each) -
   the quad of the opening; each sector's (its +0x3c count, +0x44 list of portal numbers). +0x30 / +0x34: how deep the walk
   may go through it (0x44ac0): into +0x2c's sector / +0x28's from the view's own; the sector reached is drawn when that is 1 or
   more and walked on when more than 1, each step beyond with one less */
typedef struct { float tri[2][3][3], min[3], max[3]; int sector[2], depth[2], on; } Portal;
static Portal *portal;
static int portal_count, portal_sectors;
static int *sec_first, *sec_count, *sec_list;
static float (*sec_box)[6];     /* each sector's box (its record +0x10 min, +0x20 max) */

#define VIEWS 8
#define PLANES 16
typedef struct { int n; float pl[PLANES][4]; } View;
static View *views;            /* [sector][VIEWS] */
static int *nviews;            /* per sector; -1: seen from inside (the camera's own sector: no planes) */

static uint8_t last_seen[256];
static int last_count;
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }

void world_sectors_reset(void)
{
    free(sector_visible);
    sector_visible = NULL;
    sector_count = 0;
    last_count = 0;
    free(portal); free(sec_first); free(sec_count); free(sec_list); free(views); free(nviews); free(sec_box);
    portal = NULL; sec_first = sec_count = sec_list = NULL; views = NULL; nviews = NULL; sec_box = NULL;
    portal_count = portal_sectors = 0;
}

static void portals_load(const uint8_t *w, uint32_t size, int n, int np)
{
    uint32_t pt = rd32(w + 0x34), st = rd32(w + 0x30);
    if (np <= 0 || (uint64_t)pt + 0xf0u * (uint32_t)np > size || (uint64_t)st + 4u * (uint32_t)n > size) return;
    int total = 0;
    for (int s = 0; s < n; s++) {
        uint32_t sec = rd32(w + st + 4 * s);
        if ((uint64_t)sec + 0x48 > size) return;
        total += (int)rd32(w + sec + 0x3c);
    }
    portal = calloc((size_t)np, sizeof *portal);
    sec_box = calloc((size_t)n, sizeof *sec_box);
    sec_first = calloc((size_t)n, sizeof *sec_first);
    sec_count = calloc((size_t)n, sizeof *sec_count);
    sec_list = calloc((size_t)(total > 0 ? total : 1), sizeof *sec_list);
    if (!portal || !sec_first || !sec_count || !sec_list || !sec_box) { world_sectors_reset(); return; }
    for (int i = 0; i < np; i++) {
        const uint8_t *r = w + pt + 0xf0u * (uint32_t)i;
        Portal *P = &portal[i];
        for (int k = 0; k < 3; k++) { P->min[k] = rdf(r + 0x10 + 4 * k); P->max[k] = rdf(r + 0x1c + 4 * k); }
        P->sector[0] = (int)rd32(r + 0x28);
        P->sector[1] = (int)rd32(r + 0x2c);
        P->depth[0] = (int)rd32(r + 0x34);          /* (into sector[0]) */
        P->depth[1] = (int)rd32(r + 0x30);
        P->on = (r[0x38] & 1) != 0;
        for (int t = 0; t < 2; t++)
            for (int v = 0; v < 3; v++)
                for (int k = 0; k < 3; k++) P->tri[t][v][k] = rdf(r + (t ? 0xa0 : 0x50) + 16 * v + 4 * k);
    }
    int at = 0;
    for (int s = 0; s < n; s++) {
        uint32_t sec = rd32(w + st + 4 * s), c = rd32(w + sec + 0x3c), l = rd32(w + sec + 0x44);
        for (int k = 0; k < 3; k++) { sec_box[s][k] = rdf(w + sec + 0x10 + 4 * k); sec_box[s][3 + k] = rdf(w + sec + 0x20 + 4 * k); }
        sec_first[s] = at;
        for (uint32_t k = 0; k < c && (uint64_t)l + 4 * k + 4 <= size; k++) {
            int q = (int)rd32(w + l + 4 * k);
            if (q >= 0 && q < np) sec_list[at++] = q;
        }
        sec_count[s] = at - sec_first[s];
    }
    portal_count = np;
    portal_sectors = n;
}

void world_sectors_load(const uint8_t *w, uint32_t size)
{
    world_sectors_reset();
    if (!w || size < 0x18 || memcmp(w, "XBWB", 4) != 0) return;
    int32_t n, portals;
    memcpy(&n, w + 0x10, 4);
    memcpy(&portals, w + 0x14, 4);
    if (n <= 0) return;
    if (portals != 0) { portals_load(w, size, n, portals); return; }
    sector_visible = malloc((size_t)n);
    if (!sector_visible) return;
    memset(sector_visible, 1, (size_t)n);
    sector_count = n;
}

void world_show_sector(int sector, int on)                                   /* 0x43f70 */
{
    if (!sector_visible || sector < 0 || sector >= sector_count) return;
    sector_visible[sector] = (uint8_t)(on != 0);
}

const uint8_t *world_sector_visibility(int *count)
{
    if (count) *count = sector_count;
    return sector_visible;
}

int world_portal_count(void) { return portal_count; }

float world_portal_hit_t;

/* the line start .. start + dir through a triangle (either side), 0 <= t <= 1 (kept in world_portal_hit_t) */
static int crosses(const float tri[3][3], const float s[3], const float d[3])
{
    float e1[3], e2[3], p[3], q[3], t[3];
    for (int k = 0; k < 3; k++) { e1[k] = tri[1][k] - tri[0][k]; e2[k] = tri[2][k] - tri[0][k]; t[k] = s[k] - tri[0][k]; }
    p[0] = d[1] * e2[2] - d[2] * e2[1]; p[1] = d[2] * e2[0] - d[0] * e2[2]; p[2] = d[0] * e2[1] - d[1] * e2[0];
    float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (det > -1e-9f && det < 1e-9f) return 0;
    float inv = 1.0f / det, u = (t[0] * p[0] + t[1] * p[1] + t[2] * p[2]) * inv;
    if (u < 0.0f || u > 1.0f) return 0;
    q[0] = t[1] * e1[2] - t[2] * e1[1]; q[1] = t[2] * e1[0] - t[0] * e1[2]; q[2] = t[0] * e1[1] - t[1] * e1[0];
    float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (v < 0.0f || u + v > 1.0f) return 0;
    float h = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
    if (!(h >= 0.0f && h <= 1.0f)) return 0;
    world_portal_hit_t = h;
    return 1;
}

int world_portal_sector(int sector, const float start[4], const float dir[4])   /* 0x43b00 */
{
    if (!portal || sector < 0 || sector >= portal_sectors) return -1;
    for (int k = 0; k < sec_count[sector]; k++) {
        const Portal *P = &portal[sec_list[sec_first[sector] + k]];
        if (!P->on) continue;
        if (crosses(P->tri[0], start, dir) || crosses(P->tri[1], start, dir))
            return P->sector[0] == sector ? P->sector[1] : P->sector[0];
    }
    return -1;
}

/* the walk of ClWorld's draw (0x44ac0) from the camera's sector: a portal whose opening is on screen within what was
   seen so far leads on, the view narrowed to the opening (a screen rectangle, x0 y0 x1 y1 from -1 to 1). Each sector
   reached gets the union of the rectangles it was seen through. Corners behind the camera: the whole rectangle. */
static void project(const float m[16], const float v[3], float *x, float *y, int *behind)
{
    float cx = m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12];
    float cy = m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13];
    float cw = m[3] * v[0] + m[7] * v[1] + m[11] * v[2] + m[15];
    if (cw < 0.05f) { *behind = 1; return; }
    *x = cx / cw;
    *y = cy / cw;
}

int world_screen_rect(const float m[16], const float mn[3], const float mx[3], float r[4])
{
    r[0] = r[1] = 1e9f; r[2] = r[3] = -1e9f;
    int behind = 0;
    for (int c = 0; c < 8; c++) {
        float v[3] = { c & 1 ? mx[0] : mn[0], c & 2 ? mx[1] : mn[1], c & 4 ? mx[2] : mn[2] }, x = 0, y = 0;
        project(m, v, &x, &y, &behind);
        if (behind) { r[0] = r[1] = -1.0f; r[2] = r[3] = 1.0f; return 1; }
        if (x < r[0]) r[0] = x;
        if (y < r[1]) r[1] = y;
        if (x > r[2]) r[2] = x;
        if (y > r[3]) r[3] = y;
    }
    return 1;
}

/* the opening's rectangle on screen: each triangle clipped to what is in front of the camera (w >= a little), then projected;
   0 when nothing of it is in front */
static int portal_rect(const float m[16], const Portal *P, float r[4])
{
    const float near_w = 0.05f;
    r[0] = r[1] = 1e9f; r[2] = r[3] = -1e9f;
    int any = 0;
    for (int t = 0; t < 2; t++) {
        float c[3][4];
        for (int v = 0; v < 3; v++) {
            const float *p = P->tri[t][v];
            for (int k = 0; k < 4; k++) c[v][k] = m[k] * p[0] + m[4 + k] * p[1] + m[8 + k] * p[2] + m[12 + k];
        }
        for (int v = 0; v < 3; v++) {
            const float *a = c[v], *b = c[(v + 1) % 3];
            float pts[2][4];
            int n = 0;
            if (a[3] >= near_w) memcpy(pts[n++], a, sizeof pts[0]);
            if ((a[3] >= near_w) != (b[3] >= near_w)) {         /* the edge crosses the plane: where */
                float f = (near_w - a[3]) / (b[3] - a[3]);
                for (int k = 0; k < 4; k++) pts[n][k] = a[k] + (b[k] - a[k]) * f;
                n++;
            }
            for (int i = 0; i < n; i++) {
                float x = pts[i][0] / pts[i][3], y = pts[i][1] / pts[i][3];
                if (x < r[0]) r[0] = x;
                if (y < r[1]) r[1] = y;
                if (x > r[2]) r[2] = x;
                if (y > r[3]) r[3] = y;
                any = 1;
            }
        }
    }
    return any;
}

/* the views a sector was seen through: up to VIEWS per sector, each the edge planes (through the eye and an edge of each
   opening on the way, the last PLANES of them) - a box outside any one plane is not seen through that view */
static float eye_at[3];

/* the opening's edge planes from the eye, the inside positive */
static int portal_planes(const Portal *P, float out[4][4])
{
    float q[4][3], c[3] = { 0, 0, 0 };
    memcpy(q[0], P->tri[0][0], 12); memcpy(q[1], P->tri[0][1], 12); memcpy(q[2], P->tri[0][2], 12); memcpy(q[3], P->tri[1][0], 12);
    for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++) c[k] += q[i][k] * 0.25f;
    /* the corners in order round the middle: by angle in the opening's plane */
    float u[3], v[3], n[3];
    for (int k = 0; k < 3; k++) { u[k] = q[1][k] - q[0][k]; v[k] = q[2][k] - q[0][k]; }
    n[0] = u[1] * v[2] - u[2] * v[1]; n[1] = u[2] * v[0] - u[0] * v[2]; n[2] = u[0] * v[1] - u[1] * v[0];
    float ax[3] = { q[0][0] - c[0], q[0][1] - c[1], q[0][2] - c[2] };
    float ay[3] = { n[1] * ax[2] - n[2] * ax[1], n[2] * ax[0] - n[0] * ax[2], n[0] * ax[1] - n[1] * ax[0] };
    float ang[4];
    int ord[4] = { 0, 1, 2, 3 };
    for (int i = 0; i < 4; i++) {
        float d[3] = { q[i][0] - c[0], q[i][1] - c[1], q[i][2] - c[2] };
        ang[i] = atan2f(d[0] * ay[0] + d[1] * ay[1] + d[2] * ay[2], d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2]);
    }
    for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) if (ang[ord[j]] < ang[ord[i]]) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    int n_out = 0;
    for (int i = 0; i < 4; i++) {
        const float *a = q[ord[i]], *b = q[ord[(i + 1) % 4]];
        float e1[3] = { a[0] - eye_at[0], a[1] - eye_at[1], a[2] - eye_at[2] }, e2[3] = { b[0] - eye_at[0], b[1] - eye_at[1], b[2] - eye_at[2] };
        float pn[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        float len = sqrtf(pn[0] * pn[0] + pn[1] * pn[1] + pn[2] * pn[2]);
        if (len < 1e-6f) continue;
        float d = -(pn[0] * eye_at[0] + pn[1] * eye_at[1] + pn[2] * eye_at[2]);
        if (pn[0] * c[0] + pn[1] * c[1] + pn[2] * c[2] + d < 0) { pn[0] = -pn[0]; pn[1] = -pn[1]; pn[2] = -pn[2]; d = -d; }
        out[n_out][0] = pn[0] / len; out[n_out][1] = pn[1] / len; out[n_out][2] = pn[2] / len; out[n_out][3] = d / len;
        n_out++;
    }
    return n_out;
}

static void walk(const float m[16], int s, const float view[4], uint8_t *seen, float (*rect)[4], uint32_t path, int depth,
                 const View *through, int left)
{
    if (through && nviews[s] >= 0) {
        if (nviews[s] < VIEWS) views[s * VIEWS + nviews[s]++] = *through;
        else nviews[s] = -1;          /* (too many ways in: no planes for it) */
    }
    if (!seen[s]) { seen[s] = 1; memcpy(rect[s], view, sizeof rect[s]); }
    else {
        if (view[0] < rect[s][0]) rect[s][0] = view[0];
        if (view[1] < rect[s][1]) rect[s][1] = view[1];
        if (view[2] > rect[s][2]) rect[s][2] = view[2];
        if (view[3] > rect[s][3]) rect[s][3] = view[3];
    }
    if (depth >= 16 || left == 1) return;     /* (left: the steps the portal taken allowed; 0 = the view's own sector) */
    for (int k = 0; k < sec_count[s]; k++) {
        const Portal *P = &portal[sec_list[sec_first[s] + k]];
        int t = P->sector[0] == s ? P->sector[1] : P->sector[0];
        if (!P->on || t < 0 || t >= portal_sectors || (t < 32 && (path >> t & 1))) continue;
        int next = left > 0 ? left - 1 : P->depth[t == P->sector[0] ? 0 : 1];
        if (next < 1) continue;
        float r[4], n[4];
        /* the camera at the opening (within its box and a little more): the room beyond seen whole, as from inside -
           the edge planes from an eye in the opening's plane cut away what is plainly in view (14FANG2's hollow log) */
        const float near_m = 3.0f;
        if (eye_at[0] > P->min[0] - near_m && eye_at[0] < P->max[0] + near_m && eye_at[1] > P->min[1] - near_m &&
            eye_at[1] < P->max[1] + near_m && eye_at[2] > P->min[2] - near_m && eye_at[2] < P->max[2] + near_m) {
            if (!seen[t]) { seen[t] = 1; memcpy(rect[t], view, sizeof rect[t]); }
            else for (int k2 = 0; k2 < 2; k2++) { if (view[k2] < rect[t][k2]) rect[t][k2] = view[k2]; if (view[2 + k2] > rect[t][2 + k2]) rect[t][2 + k2] = view[2 + k2]; }
            nviews[t] = -1;
            walk(m, t, view, seen, rect, path | (t < 32 ? 1u << t : 0u), depth + 1, NULL, next);
            continue;
        }
        if (!portal_rect(m, P, r)) continue;
        n[0] = r[0] > view[0] ? r[0] : view[0];
        n[1] = r[1] > view[1] ? r[1] : view[1];
        n[2] = r[2] < view[2] ? r[2] : view[2];
        n[3] = r[3] < view[3] ? r[3] : view[3];
        if (n[0] >= n[2] || n[1] >= n[3]) continue;
        View nv;
        float pp[4][4];
        int np = portal_planes(P, pp);
        nv.n = 0;
        if (through) {                /* (the last ones of the way so far, then this opening's) */
            int keep = through->n + np > PLANES ? PLANES - np : through->n;
            memcpy(nv.pl, through->pl[through->n - keep], sizeof nv.pl[0] * (size_t)keep);
            nv.n = keep;
        }
        memcpy(nv.pl[nv.n], pp, sizeof pp[0] * (size_t)np);
        nv.n += np;
        walk(m, t, n, seen, rect, path | (t < 32 ? 1u << t : 0u), depth + 1, &nv, next);
    }
}

int world_portal_view(const float m[16], const float eye[3], int sector, uint8_t *seen, float (*rect)[4], int max)
{
    if (!portal || sector < 0 || sector >= portal_sectors || max < portal_sectors) return 0;
    if (!views) {
        views = malloc(sizeof *views * VIEWS * (size_t)portal_sectors);
        nviews = malloc(sizeof *nviews * (size_t)portal_sectors);
        if (!views || !nviews) return 0;
    }
    memcpy(eye_at, eye, sizeof eye_at);
    memset(seen, 0, (size_t)portal_sectors);
    memset(nviews, 0, sizeof *nviews * (size_t)portal_sectors);
    nviews[sector] = -1;              /* (the camera's own: seen whole) */
    static const float all[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
    walk(m, sector, all, seen, rect, sector < 32 ? 1u << sector : 0u, 0, NULL, 0);
    /* (the port's) when the view's own sector's box does not hold the eye, also from every sector whose box does: the floor
       under the camera can be another room's than the space it is in (14FANG2's fallen log). Not when it does: the boxes of
       outdoor sectors reach far over others (16ROHAN2's Sector_01 over the barn's front, its picture of the barn door drawn
       whole there after Gandalf had blasted the door) */
    for (int t = 0; t < portal_sectors; t++)          /* a sector no portal leads to ("Default"): always whole */
        if (sec_count[t] == 0 && !seen[t]) { seen[t] = 1; memcpy(rect[t], all, sizeof rect[t]); nviews[t] = -1; }
    const float *own = sec_box[sector];
    int own_holds = eye[0] >= own[0] && eye[0] <= own[3] && eye[1] >= own[1] && eye[1] <= own[4] && eye[2] >= own[2] && eye[2] <= own[5];
    for (int t = 0; t < portal_sectors && !own_holds; t++) {
        const float *b = sec_box[t];
        if (t == sector || !(eye[0] >= b[0] && eye[0] <= b[3] && eye[1] >= b[1] && eye[1] <= b[4] && eye[2] >= b[2] && eye[2] <= b[5]))
            continue;
        nviews[t] = -1;
        walk(m, t, all, seen, rect, t < 32 ? 1u << t : 0u, 0, NULL, 0);
    }
    last_count = portal_sectors <= 256 ? portal_sectors : 0;
    if (last_count) memcpy(last_seen, seen, (size_t)last_count);
    return portal_sectors;
}


void world_portal_view_off(void) { last_count = 0; }

int world_portal_box_seen(int sector, const float mn[3], const float mx[3])
{
    if (last_count && sector >= 0 && sector < last_count && !last_seen[sector]) return 0;
    if (!views || sector < 0 || sector >= portal_sectors || nviews[sector] < 0) return 1;
    for (int v = 0; v < nviews[sector]; v++) {
        const View *V = &views[sector * VIEWS + v];
        int in = 1;
        for (int i = 0; i < V->n && in; i++) {
            const float *p = V->pl[i];
            in = (p[0] >= 0 ? mx[0] : mn[0]) * p[0] + (p[1] >= 0 ? mx[1] : mn[1]) * p[1] + (p[2] >= 0 ? mx[2] : mn[2]) * p[2] + p[3] >= 0.0f;
        }
        if (in) return 1;
    }
    return 0;
}

static int b_show_sector(vaddr L, int idx)                                  /* 0xb4220 */
{
    (void)idx;
    if (!script_verify_num_args(L, 2)) return 0;
    if (!script_verify_arg_type(L, LUA_TNUMBER, 1)) return 0;
    if (!script_verify_arg_type(L, LUA_TNUMBER, 2)) return 0;
    int sector = lua_f2i(lua_tonumber(L, 1));
    int on = lua_f2i(lua_tonumber(L, 2)) != 0;
    world_show_sector(sector, on);
    return 0;
}

void world_bindings_install(void)
{
    lua_lib[250] = b_show_sector;   /* ShowSector */
}
