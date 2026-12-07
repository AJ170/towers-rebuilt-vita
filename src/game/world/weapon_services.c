/* The last two services of the ServiceManager: Weapon2WorldCollisionService (slot 0x19) and
 * ClContainerService (slot 0x1e) - see service.h.
 *
 * Replaces (Xbox; PS2 in brackets):
 *   Weapon2WorldCollisionService::CreateRequest 0xba020 [0x13e1e0], HandleRequest 0xbe0d0
 *   [0x13c900], HandleOBBCollision 0xba110 [0x13bd70], the "is it facing the attacker" helper
 *   0xbe040, BoundingInfo::setObjectAligned(ClVector3d corners, normals) 0x6ba00 [0x26e7d0];
 *   ClContainerService::CreateRequest 0xb8670 [0x25a800], HandleRequest 0xb87a0 [0x25a710],
 *   the 4 x 4 inverse it uses 0xb8370 (Gauss-Jordan, full pivoting), the script command
 *   RegisterContainerService 0xac5b0 [0x1e2800] (command 210); the script command
 *   WeaponCollisionOn 0xaa540 [0x1e6df0] (command 49) with EventManager::
 *   EventWeaponCollisionOn 0xc6750 [0x140b70].
 *
 * On the Xbox the only code that files a Weapon2World request is EventManager::
 * EventWeaponCollisionOn 0xc6750, called only by the script command WeaponCollisionOn (49, run
 * in play in 9 of the 14 levels), and ClContainer requests
 * come only from RegisterContainerService (210), which no level calls.
 *
 * Weapon2World, each frame of a request (master = the attacker A, `weapon` = W):
 * - A not on screen (flags49c bit 8 clear): its brain's target T (T's damage proxy when T has
 *   flags114 bit 4 and one) is struck with a 40% chance (SfRandf < 0.4) - a character only when
 *   T is not on screen itself, otherwise a prop (bit 5) or bit 17 object - when T is active
 *   (+0x110 bit 6, +0x111 bits 4 and 6): StruckByWeapon(T, W, A, T's position, (0, 0, 0, 1),
 *   damage, kind, 0, 0) and YourWeaponCollided(A, T). The request ends either way.
 * - A on screen: the weapon trail goes on (hook), then - only while A's byte +0x466 is set - the
 *   swing is tested: W (A without a weapon) from its last matrix to its matrix now. A weapon
 *   lying in the level (type 0x16) splashes where its blade's middle (Y = MIN + (MAX - MIN) / 2
 *   of its weapon record) crosses A's water surface (+0x530): a droplet of 0.6 and particle 200.
 *   Test 2 / 4: a sphere of radius (MAX - MIN) / 2 swept from the blade middle then to now;
 *   test 3: a sphere of the request's radius swept from W's origin then to now
 *   (isSphereIntersectionObject, types of the request's mask, A left out). The player's test-2
 *   swings also take ClPlayer's forced list (5 objects, ForcePlayerWeaponObbTestOn). Every
 *   object found that was not hit yet (the request's list of 8) is hit: an object with OBB
 *   collision (flags114 bit 8) in a test-2 swing only when HandleOBBCollision finds its boxes
 *   hit (a box index; else it leaves the list again). The hit: YourWeaponCollided(A, T),
 *   StruckByWeapon(T, W, A, where, swing direction, damage, kind, box, box-hit flag) (enemy
 *   0x61 attacking: at T's position + (0, 0, 3)); a character T then shows sparks (enemy 0x26:
 *   EventSparks 0x5a / 0xab-0xad and the player's anim input 10) or, unless it blocks facing
 *   the attacker (flags49c bit 5 within 90 degrees; a warg: blocking and not stunned), the
 *   struck sparks and blood (the player: blood only for kinds other than 1 outside a KD attack).
 * HandleOBBCollision: the blade sampled at NUM_SAMPLES points from MAX to MIN; each sample's
 * swing (then -> now, 0.01 or longer) against each of T's animation boxes (its animation set's
 * oriented boxes, the figure's world-to-box matrices: hook), nearest first; the middle sample
 * that hit gives the point, the (normalized) swing and the box.
 *
 * ClContainer (props riding on an object): CreateRequest keeps each prop's matrix relative to
 * the owner (prop matrix x inverse(owner matrix)) after re-setting the prop's position, makes it
 * active and tints it from the owner's position; each frame the prop's matrix = that relative
 * matrix x the owner's matrix (SetMatrix), its bounding info updated, the tint again.
 *
 * Arithmetic as on the Xbox: D3DXVec3TransformCoord / Vec4Transform / Vec3TransformNormal in
 * SSE lane order, the x87 sums kept unrounded where the Xbox keeps them, D3DXVec3Normalize
 * (coll_normalize_xbox), the inverse's pivot as an unrounded reciprocal.
 */
#include "player/versus.h"
#include "service.h"
#include "brain.h"
#include "collision.h"
#include "scene.h"
#include "gamedb.h"
#include "machine.h"
#include "prop.h"
#include "../anim/controller.h"
#include "../anim/figure.h"
#include "../anim/animstate.h"
#include "../player/player.h"
#include "../fx/pfx.h"
#include "script/lua.h"
#include "script/ltable.h"

#include <math.h>
#include <string.h>
#include "inputs.h"

typedef double D;

Service weapon_services[0x28];
W2wHooks w2w_hooks;
Obj *player_force_obb[5];       /* ClPlayer::smForceWeaponObbTestList (Xbox 0x43b0e8) */
int w2w_allies_hittable;        /* gAlliesHittable (Xbox 0x43bac0) */

#define PI_F        3.14159274f     /* 0x17afc0 / 0x17afc4 */
#define RAND_HIT    0.4f            /* 0x1706c4 */
#define MIN_SWING   0.01f           /* 0x1702fc */
#define DROPLET     0.6f            /* 0x3f19999a */
#define SPLASH_PFX  200

static void head(Request *r, int type, int die)
{
    r->b0 = (uint8_t)(0x80 | type);
    r->b1 = (uint8_t)((r->b1 & 0xF1) | (die & 7) << 1);
}

static float pos_w(const Obj *o) { return o->coll ? o->coll->pos_w : 1.0f; }

static void obj_pos4(const Obj *o, float out[4])
{
    out[0] = o->pos.x; out[1] = o->pos.y; out[2] = o->pos.z; out[3] = pos_w(o);
}

/* D3DXVec3TransformCoord through ClMatrix (0x257b0 -> 0xff13d): SSE ((x r0 + r3) + y r1) + z r2,
 * divided by w unless w is within 1e-5 of 1 (the unrounded reciprocal); w = 1 */
static void transform_coord(const float m[4][4], const float v[4], float out[4])
{
    float o[4];
    for (int c = 0; c < 4; c++) {
        volatile float s = v[0] * m[0][c];
        s = s + m[3][c];
        volatile float b = v[1] * m[1][c];
        s = s + b;
        volatile float d = v[2] * m[2][c];
        o[c] = s + d;
    }
    D w1 = (D)o[3] - 1.0;
    if (!(w1 >= -9.999999747378752e-06 && w1 <= 9.999999747378752e-06)) {
        D inv = 1.0 / (D)o[3];
        for (int k = 0; k < 3; k++) o[k] = (float)(inv * (D)o[k]);
    }
    out[0] = o[0]; out[1] = o[1]; out[2] = o[2]; out[3] = 1.0f;
}

/* D3DXVec4Transform (0xff200): ((x r0 + y r1) + z r2) + w r3 */
void w2w_vec4_transform(const float m[4][4], const float v[4], float out[4])
{
    for (int c = 0; c < 4; c++) {
        volatile float a = v[0] * m[0][c], b = v[1] * m[1][c], d = v[2] * m[2][c], e = v[3] * m[3][c];
        volatile float s = a + b;
        s = s + d;
        out[c] = s + e;
    }
}

/* D3DXVec3TransformNormal (0xff1bb): (x r0 + y r1) + z r2, three lanes */
void w2w_transform_normal(const float m[4][4], const float v[4], float out[3])
{
    for (int c = 0; c < 3; c++) {
        volatile float a = v[0] * m[0][c], b = v[1] * m[1][c], d = v[2] * m[2][c];
        volatile float s = a + b;
        out[c] = s + d;
    }
}

/* the SSE length (lanes x, 0, y, z): sqrtss((x x + y y) + z z) */
static float sse_length(const float v[4])
{
    volatile float xx = v[0] * v[0], yy = v[1] * v[1], zz = v[2] * v[2];
    volatile float s = xx + yy;
    s = s + zz;
    return sqrtf(s);
}

/* +0x110 bit 6, +0x111 bits 4 and 6 (0x45b20) */
static int obj_live(const Obj *o)
{
    return (o->flags100 & 0x40) && (o->flags101 & 0x10) && (o->flags101 & 0x40);
}

static int is_warg(const Obj *o)                                            /* 0x86be0 */
{
    return o && (o->flags114 & OBJ_IS_ACTOR) && (o->enemy_id == 0x5e || o->enemy_id == 0x0b);
}

static int warg_stunned(const Obj *o)                                       /* 0x86ca0 */
{
    return o->enemy_id == 0x5e && o->brain && o->brain->ctrl.state == 10;
}

/* 0xbe040: is the attacker within `half` of the target's heading (x87, unrounded) */
static int faces_attacker(const Obj *a, const Obj *t, float half)
{
    float p1 = -(float)((D)a->pos.x - (D)t->pos.x), p2 = (float)((D)a->pos.y - (D)t->pos.y);
    D h = player_heading_x87(p1, p2) - (D)t->rot.z, pi = PI_F;
    if (pi < h) h -= pi + pi;
    if (h < -pi) h += pi + pi;
    if (h < 0.0) h = -h;
    return h < (D)half;
}

/* ---- Weapon2WorldCollisionService --------------------------------------------------------- */

Request *weapon2world_create(Obj *attacker, Obj *weapon, int32_t damage, int32_t kind, float radius,
                             int32_t test, uint32_t trail_colour, float trail_length, int die)   /* 0xba020 */
{
    Request *r = service_new_request(&weapon_services[SVC_WEAPON2WORLD]);
    if (!r) return NULL;
    head(r, SVC_WEAPON2WORLD, die);
    r->master = attacker;
    r->lifetime = 0.0f;
    r->param = 0;
    r->u.weapon2world.weapon = weapon;
    r->u.weapon2world.damage = damage;
    r->u.weapon2world.kind = kind;
    r->u.weapon2world.radius = radius;
    r->u.weapon2world.test = test;
    r->u.weapon2world.trail_colour = trail_colour;
    r->u.weapon2world.trail_length = trail_length;
    r->u.weapon2world.hit_count = 0;
    r->u.weapon2world.w50 = 0;
    /* who the swing may hit: the vtable +0x20 is ClGameObj's "damages allies" (0x8cf50: the
     * enemy record's ENEMY_DAMAGE_ALLIES) */
    const EnemyRecord *e = attacker ? enemy_db_record(attacker->enemy_id) : NULL;
    int allies = (e && e->damage_allies) || w2w_allies_hittable;
    int t = attacker ? attacker->type : 0;
    if ((t == 1 || t == 2 || t == 0x17) && !allies) r->u.weapon2world.type_mask = 0x1000088u;
    else if (t == 3 && !allies) r->u.weapon2world.type_mask = 0x800086u;
    else r->u.weapon2world.type_mask = 0x80008eu;
    if (versus_on && t == 1) r->u.weapon2world.type_mask |= 2u;    /* (the port's Versus: a hero's swing lands on the other hero) */
    return r;
}

/* the animation set's oriented boxes (ClAnimBin::getOrientedBBoxArray 0x25540): 0xac bytes
 * each, eight corners (+4) and six face normals (+0x64) as ClVector3d */
static const uint8_t *obb_array(const Obj *t, unsigned *n)
{
    *n = 0;
    if (!t->anim_ctl || !t->anim_ctl->fig || !t->anim_ctl->fig->set) return NULL;
    const uint8_t *s = t->anim_ctl->fig->set;
    uint32_t o;
    memcpy(&o, s + 8, 4);
    const uint8_t *a = s + o;
    memcpy(&o, a + 0x14, 4);
    const uint8_t *c = a + o;
    uint16_t cnt;
    memcpy(&cnt, c + 0x14, 2);
    *n = cnt;
    if (!cnt) return NULL;
    memcpy(&o, c + 0x18, 4);
    return c + o;
}

/* BoundingInfo::setObjectAligned(ClVector3d *corners, ClVector3d *normals) (0x6ba00): the
 * corners with w = 1 summed from (0, 0, 0, 1) for the centre (x 0.125), the normals as the face
 * planes (w = 1), each face's distance = -(corner . normal) (SSE), then the box and radii */
void w2w_bound_from_box(BoundingInfo *b, float *radius_xy, const uint8_t *box)
{
    static const int8_t face_corner[6] = { 0, 4, 1, 5, 5, 3 };   /* 0x172568 */
    float c[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < 8; i++) {
        memcpy(b->corner[i], box + 4 + 12 * i, 12);
        b->corner[i][3] = 1.0f;
        for (int k = 0; k < 4; k++) c[k] = c[k] + b->corner[i][k];
    }
    for (int k = 0; k < 4; k++) b->centre[k] = c[k] * 0.125f;
    b->sphere_radius = 0.0f;
    for (int f = 0; f < 6; f++) {
        memcpy(b->plane[f], box + 0x64 + 12 * f, 12);
        b->plane[f][3] = 1.0f;
        const float *p = b->corner[face_corner[f]], *n = b->plane[f];
        volatile float xx = p[0] * n[0], yy = p[1] * n[1], zz = p[2] * n[2];
        volatile float s = xx + yy;
        s = s + zz;
        b->plane_d[f] = -s;
    }
    /* the box and the two radii (0x6a9d0) */
    float mn[3], mx[3];
    for (int k = 0; k < 3; k++) mn[k] = mx[k] = b->corner[0][k];
    for (int i = 1; i < 8; i++)
        for (int k = 0; k < 3; k++) {
            float v = b->corner[i][k];
            if (v < mn[k]) mn[k] = v;
            if (mx[k] < v) mx[k] = v;
        }
    for (int k = 0; k < 3; k++) { b->box_min[k] = mn[k]; b->box_max[k] = mx[k]; }
    b->box_min[3] = b->box_max[3] = 1.0f;
    float h[3];
    for (int k = 0; k < 3; k++) h[k] = (float)(((D)mx[k] - mn[k]) * 0.5);
    float xy = h[0] * h[0] + h[1] * h[1];
    *radius_xy = (float)sqrt((D)xy);
    b->sphere_radius = (float)sqrt((D)(xy + h[2] * h[2]));
}

/* HandleOBBCollision (0xba110): the box hit (as the Xbox's float, -1 = none), where and the
 * swing; *best = the nearest fraction so far (the caller starts it at 1) */
static int handle_obb(Request *r, Obj *t, float pos[4], float normal[4], float *best)
{
    Obj *w = r->u.weapon2world.weapon;
    if (!w) return -1;
    const WeaponRecord *rec = weapon_db_record(w->weapon_id);
    if (!rec) return -1;
    float mn = rec->min_extents, mx = rec->max_extents;
    int n = rec->num_samples;
    unsigned nbox;
    const uint8_t *boxes = obb_array(t, &nbox);
    if (!boxes) return -1;
    float hit_pos[8][4], hit_dir[8][4];
    int hit_box[8], k = 0, any = 0;
    float last = (float)(n - 1);
    for (int i = 0; i < n; i++) {
        D f = (D)i / (D)last;
        float len = (float)((1.0 - f) * (D)mx + f * (D)mn);
        const float v[4] = { 0.0f, len, 0.0f, 1.0f };
        float now[4], then[4], dir[4];
        transform_coord(w->matrix, v, now);
        transform_coord(w->prev_matrix, v, then);
        dir[0] = now[0] - then[0]; dir[1] = now[1] - then[1]; dir[2] = now[2] - then[2];
        dir[3] = 1.0f - 1.0f;
        then[3] = 1.0f;
        if (sse_length(dir) < MIN_SWING) continue;
        int sample_hit = 0;
        for (unsigned j = 0; j < nbox; j++) {
            const float *m = w2w_hooks.obb_matrix ? w2w_hooks.obb_matrix(t, (int)j) : NULL;
            if (!m) continue;
            BoundingInfo b;
            float rxy;
            w2w_bound_from_box(&b, &rxy, boxes + 0xac * j);
            const float (*M)[4] = (const float (*)[4])m;
            const float s4[4] = { then[0], then[1], then[2], 1.0f };
            float ls[4], ld[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, nrm[4], tt;
            w2w_vec4_transform(M, s4, ls);
            w2w_transform_normal(M, dir, ld);
            if (sf_obb(ls, ld, 0.0f, &b, nrm, &tt) && tt < *best && k < 8) {
                *best = tt;
                for (int c = 0; c < 4; c++) {
                    hit_dir[k][c] = dir[c];
                    hit_pos[k][c] = dir[c] * tt;
                    hit_pos[k][c] = hit_pos[k][c] + then[c];
                }
                hit_box[k] = (int)j;
                sample_hit = any = 1;
            }
        }
        if (sample_hit) k++;
    }
    if (!any) return -1;
    int m = k / 2;
    memcpy(pos, hit_pos[m], 16);
    memcpy(normal, hit_dir[m], 16);
    coll_normalize_xbox(normal);
    return hit_box[m];
}

/* the AI attacker's blow at its brain's target (the attacker off screen) */
static void ai_blow(Request *r)
{
    Obj *a = r->master;
    Obj *t = a->brain ? a->brain->target : NULL;
    if (!t) return;
    if ((t->flags114 & OBJ_IS_GAME) && t->damage_proxy) t = t->damage_proxy;
    if (t->flags114 & OBJ_IS_ACTOR) {
        if (t->flags49c & ACTOR_ON_SCREEN) return;
    } else if (!(t->flags114 & OBJ_IS_PROP) && !(t->flags114 & OBJ_IS_SIEGE_LADDER)) {
        return;
    }
    if (!(pfx_rand() < (D)RAND_HIT) || !obj_live(t)) return;
    float pos[4], dir[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    obj_pos4(t, pos);
    msg_struck_by_weapon(t, r->u.weapon2world.weapon, a, pos, dir, r->u.weapon2world.damage,
                         r->u.weapon2world.kind, 0, 0);
    msg_defer_simple(MSG_YOUR_WEAPON_COLLIDED, a, t, 0);   /* MessageManager::YourWeaponCollided 0xc7130 */
}

/* a character struck: sparks, or the struck sparks and blood */
static void hit_character(Request *r, Obj *t, const float hit[4], const float swing[4])
{
    Obj *a = r->master, *w = r->u.weapon2world.weapon;
    float away[4];
    memcpy(away, swing, sizeof away);
    if (a) {
        away[0] = a->pos.x - t->pos.x;
        away[1] = a->pos.y - t->pos.y;
        away[2] = 0.0f;
        away[3] = pos_w(a) - pos_w(t);
        coll_normalize_xbox(away);
    }
    Obj *wv = w && (w->flags114 & OBJ_IS_GAME) ? w : NULL;
    int32_t dmg = r->u.weapon2world.damage, kind = r->u.weapon2world.kind;
    if (t->enemy_id == 0x26) {
        static const int32_t snd[3] = { 0xab, 0xac, 0xad };
        sparks_create(a, w, hit, 0x5a, snd);   /* EventManager::EventSparks 0xc67e0 */
        if (a == world.player && a->anim_state) anim_state_input(a->anim_state, INP_RECOIL);
        return;
    }
    if (is_warg(t)) {
        if ((t->flags49c & ACTOR_BLOCKING) && !warg_stunned(t)) return;
    } else if ((t->flags49c & ACTOR_BLOCKING) && faces_attacker(a, t, (float)((D)PI_F * 0.5))) {
        return;
    }
    if (w2w_hooks.hit_spark) w2w_hooks.hit_spark(t, away, hit, a, wv, kind, dmg);
    if (a == world.player) {
        if (kind == 1 || player_is_in_kd_attack()) return;
    }
    if (w2w_hooks.hit_blood) w2w_hooks.hit_blood(t, away, hit, a, wv, kind, dmg, 0);
}

void weapon2world_handle(Service *s, Request *r)                          /* 0xbe0d0 */
{
    (void)s;
    Obj *a = r->master;
    if (!(a->flags49c & ACTOR_ON_SCREEN)) {
        ai_blow(r);
        r->b0 |= 0x40;
        return;
    }
    Obj *w = r->u.weapon2world.weapon;
    if (w2w_hooks.trail) w2w_hooks.trail(w, r->u.weapon2world.trail_colour, r->u.weapon2world.trail_length);
    if (!a->weapon_on) return;
    const Obj *src = w ? w : a;
    float now_m[4][4], then_m[4][4];
    memcpy(now_m, src->matrix, sizeof now_m);
    memcpy(then_m, src->prev_matrix, sizeof then_m);
    if (w && w->type == 0x16) {   /* a weapon lying in the level: the splash */
        const WeaponRecord *rec = weapon_db_record(w->weapon_id);
        if (rec) {
            float mid = (float)((D)rec->min_extents + ((D)rec->max_extents - rec->min_extents) * 0.5);
            const float v[4] = { 0.0f, mid, 0.0f, 1.0f };
            float now[4], then[4];
            transform_coord(now_m, v, now);
            transform_coord(then_m, v, then);
            float water = a->water_z;
            if ((now[2] <= water && then[2] > water) || (now[2] >= water && then[2] < water)) {
                const float at[4] = { now[0], now[1], water, 1.0f }, zero[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                if (w2w_hooks.droplet) w2w_hooks.droplet(now[0], now[1], DROPLET);
                if (w2w_hooks.particle) w2w_hooks.particle(SPLASH_PFX, at, zero);
                else pfx_generate(SPLASH_PFX, at, zero, -1.0f);
            }
        }
    }
    CollArg arg;
    memset(&arg, 0, sizeof arg);
    int tested = 0;
    int test = r->u.weapon2world.test;
    if ((test == 2 || test == 4) && w) {
        const WeaponRecord *rec = weapon_db_record(w->weapon_id);
        if (rec) {
            D hd = ((D)rec->max_extents - rec->min_extents) * 0.5;   /* kept on the x87 */
            float half = (float)hd, mid = (float)(hd + rec->min_extents);
            const float v[4] = { 0.0f, mid, 0.0f, 1.0f };
            float now[4], then[4];
            transform_coord(now_m, v, now);
            transform_coord(then_m, v, then);
            memcpy(arg.start, then, 16);
            memcpy(arg.end, now, 16);
            for (int k = 0; k < 4; k++) arg.dir[k] = now[k] - then[k];
            arg.radius = half;
            arg.radius2 = (float)((D)half * half);
            tested = 1;
        }
    } else if (test == 3) {
        const float v[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        float now[4], then[4];
        transform_coord(then_m, v, then);
        transform_coord(now_m, v, now);
        memcpy(arg.start, then, 16);
        memcpy(arg.end, now, 16);
        for (int k = 0; k < 4; k++) arg.dir[k] = now[k] - then[k];
        arg.radius = r->u.weapon2world.radius;
        arg.radius2 = (float)((D)arg.radius * arg.radius);
        tested = 1;
    }
    Obj *found[8];
    int nfound = 0, hit = 0;
    if (tested) {
        arg.exclude[0] = a->coll;   /* (its CollObj: the attacker itself is left out) */
        arg.exclude[1] = NULL;
        arg.type_mask = r->u.weapon2world.type_mask;
        arg.tri_mask = 0;
        arg.coll_mask = 1;
        if (coll_world) world_sphere_intersection_object(coll_world, &arg);
        hit = arg.flags & 1;
        for (int i = 0; i < arg.count && i < 8; i++) found[nfound++] = arg.hits[i]->obj;
    }
    if (a == world.player && test == 2)   /* the player's forced OBB list */
        for (int i = 0; i < 5; i++) {
            Obj *e = player_force_obb[i];
            if (!e) continue;
            if (!hit) { hit = 1; found[0] = e; nfound = 1; continue; }
            int k = 0;
            while (k < nfound && found[k] != e) k++;
            if (k == nfound && k < 8) found[nfound++] = e;
        }
    if (!hit) return;
    int listed = r->u.weapon2world.hit_count;
    for (int i = 0; i < nfound; i++) {
        Obj *t = found[i];
        int was = -1;
        for (int k = 0; k < listed; k++)
            if (r->u.weapon2world.hits[k] == t) { was = k; break; }
        float pos[4], swing[4], frac = 1.0f;
        int box = -1, obb = 0;
        if ((t->flags114 & OBJ_IS_ANIM) && test == 2) {
            box = handle_obb(r, t, pos, swing, &frac);
            if (box == -1) {
                if (was >= 0) r->u.weapon2world.hits[was] = NULL;
                continue;
            }
            obb = 1;
        } else {
            memcpy(pos, arg.start, 16);
            memcpy(swing, arg.dir, 16);
        }
        if (was >= 0) continue;
        if (versus_mates(a, t)) continue;       /* (the port's Team Deathmatch: not on a team-mate) */
        float at[4];
        memcpy(at, pos, sizeof at);
        if ((a->flags114 & OBJ_IS_GAME) && a->enemy_id == 0x61) {
            at[0] = t->pos.x; at[1] = t->pos.y;
            at[2] = t->pos.z + 3.0f; at[3] = pos_w(t) + 1.0f;
        }
        msg_defer_simple(MSG_YOUR_WEAPON_COLLIDED, a, t, 0);   /* MessageManager::YourWeaponCollided 0xc7130 */
        msg_struck_by_weapon(t, w, a, at, swing, r->u.weapon2world.damage, r->u.weapon2world.kind,
                             box, obb);
        if (t->flags114 & OBJ_IS_ACTOR) hit_character(r, t, at, swing);
        if (r->u.weapon2world.hit_count != 8)
            r->u.weapon2world.hits[r->u.weapon2world.hit_count++] = t;
    }
}

/* ---- ClContainerService ------------------------------------------------------------------- */

/* the 4 x 4 inverse 0xb8370 (Numerical Recipes' gaussj without a right-hand side): the pivot
 * the largest |a| of the rows and columns not used yet (later ones win ties), the reciprocal
 * kept unrounded, each product-difference rounded once */
void w2w_matrix_inverse(float a[4][4])
{
    int indxc[4], indxr[4], ipiv[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 4; i++) {
        float big = 0.0f;
        int irow = 0, icol = 0;
        for (int j = 0; j < 4; j++) {
            if (ipiv[j] == 1) continue;
            for (int k = 0; k < 4; k++)
                if (ipiv[k] == 0) {
                    float v = a[j][k] < 0.0f ? -a[j][k] : a[j][k];
                    if (!(v < big)) { big = v; irow = j; icol = k; }
                }
        }
        ipiv[icol]++;
        if (irow != icol)
            for (int l = 0; l < 4; l++) { float t = a[irow][l]; a[irow][l] = a[icol][l]; a[icol][l] = t; }
        indxr[i] = irow;
        indxc[i] = icol;
        D pivinv = 1.0 / (D)a[icol][icol];
        a[icol][icol] = 1.0f;
        for (int l = 0; l < 4; l++) a[icol][l] = (float)(pivinv * (D)a[icol][l]);
        for (int ll = 0; ll < 4; ll++) {
            if (ll == icol) continue;
            D dum = a[ll][icol];
            a[ll][icol] = 0.0f;
            for (int l = 0; l < 4; l++) a[ll][l] = (float)((D)a[ll][l] - dum * (D)a[icol][l]);
        }
    }
    for (int l = 3; l >= 0; l--)
        if (indxr[l] != indxc[l])
            for (int k = 0; k < 4; k++) {
                float t = a[k][indxr[l]]; a[k][indxr[l]] = a[k][indxc[l]]; a[k][indxc[l]] = t;
            }
}

static void tint_from(Prop *p, const Obj *owner)
{
    float at[4];
    obj_pos4(owner, at);
    if (prop_hooks.tint) prop_hooks.tint(p, at);   /* ClProp::setModulation 0x91d30 -> 0x90f60 */
}

Request *container_create(Obj *owner, int n, Obj *const *props)          /* 0xb8670 */
{
    Request *r = service_new_request(&weapon_services[SVC_CONTAINER]);
    if (!r) return NULL;
    head(r, SVC_CONTAINER, 0);
    r->lifetime = 0.0f;
    r->param = 0;
    r->u.container.count = n;
    r->master = owner;
    float inv[4][4];
    memcpy(inv, owner->matrix, sizeof inv);
    w2w_matrix_inverse(inv);
    for (int i = 0; i < n && i < 8; i++) {
        Obj *o = props[i];
        r->u.container.props[i] = o;
        Prop *p = prop_of(o);
        if (!p) continue;
        obj_set_position(o, o->pos.x, o->pos.y, o->pos.z);
        pfx_mat_mul((const float (*)[4])o->matrix, (const float (*)[4])inv, p->container_local);
        obj_set_active(o, 1);
        tint_from(p, owner);
    }
    return r;
}

void container_handle(Service *s, Request *r)                             /* 0xb87a0 */
{
    (void)s;
    if (request_is_dead(r, services.dt)) return;
    Obj *owner = r->master;
    float om[4][4];
    memcpy(om, owner->matrix, sizeof om);
    for (int i = 0; i < r->u.container.count && i < 8; i++) {
        Prop *p = prop_of(r->u.container.props[i]);
        if (!p) continue;
        float m[4][4];
        pfx_mat_mul((const float (*)[4])p->container_local, (const float (*)[4])om, m);
        engine_set_matrix(&p->obj, (const float *)m);
        prop_update_bounding_info(p);
        tint_from(p, owner);
    }
}

/* RegisterContainerService(owner, prop, ... up to 8) (0xac5b0, command 210): an owner with
 * flags114 bit 1, the named objects with bit 5 (props) */
static int b_register_container(vaddr L, int idx)
{
    (void)idx;
    if (!script_verify_num_args(L, 9) || !script_verify_arg_type(L, LUA_TSTRING, 1)) return 0;
    Obj *owner = get_obj((const char *)(vm_base + lua_tostring(L, 1)));
    if (!owner || !(owner->flags114 & OBJ_IS_SCRIPT)) return 0;
    Obj *list[8];
    int n = 0;
    for (int i = 2; i <= 9; i++) {
        if (lua_type(L, i) != LUA_TSTRING) continue;
        Obj *o = get_obj((const char *)(vm_base + lua_tostring(L, i)));
        if (o && (o->flags114 & OBJ_IS_PROP)) list[n++] = o;
    }
    container_create(owner, n, list);
    return 0;
}

/* the trail colour from four floats in [0, 1]: each x 255 (x87) cut toward zero, packed
 * r | g << 8 | b << 16 | a << 24 (the shifts and ORs in the Xbox's order) */
static uint32_t pack_colour(const float c[4])
{
    uint32_t v = (uint32_t)(int32_t)((D)c[3] * 255.0);
    v = (v << 8) | (uint32_t)(int32_t)((D)c[2] * 255.0);
    v = (v << 8) | (uint32_t)(int32_t)((D)c[1] * 255.0);
    v = (v << 8) | (uint32_t)(int32_t)((D)c[0] * 255.0);
    return v;
}

/* WeaponCollisionOn(attacker, weapon, damage, kind, test, radius [, r, g, b, a, length])
 * (0xaa540, command 49): the weapon's own damage added while its damage is on (none for the
 * player's kind-1 blows); the player's swing takes the trail colour (length 0.5), damage
 * multiplier and damage kind of its last attack type (0 / 1 / 2; type 4 sets its root movement
 * scale +0x444 to the knock-down translation multiplier); others may give a colour (each
 * clamped to [0, 1]) and the trail length; then EventWeaponCollisionOn (0xc6750): a
 * Weapon2World request with die condition 0 */
static int b_weapon_collision_on(vaddr L, int idx)
{
    (void)idx;
    if (lua_gettop(L) < 6) return 0;
    if (!script_verify_arg_type(L, LUA_TSTRING, 1) || !script_verify_arg_type(L, LUA_TSTRING, 2)) return 0;
    for (int i = 3; i <= 6; i++)
        if (!script_verify_arg_type(L, LUA_TNUMBER, i)) return 0;
    const char *an = (const char *)(vm_base + lua_tostring(L, 1));
    const char *wn = (const char *)(vm_base + lua_tostring(L, 2));
    int32_t damage = lua_f2i(lua_tonumber(L, 3)), kind = lua_f2i(lua_tonumber(L, 4));
    int32_t test = lua_f2i(lua_tonumber(L, 5));
    float radius = lua_tonumber(L, 6);
    Obj *a = get_obj(an), *w = get_obj(wn);
    if (!a || !w) return 0;   /* (the Xbox reads through NULL) */
    Obj *player = world.player;
    if (w->damage_on) {
        if (player == a && kind == 1) damage = 0;
        else damage = (int32_t)((D)w->weapon_damage + (D)damage);
    }
    uint32_t colour = 0;
    float length = 0.0f, c[5];
    int got = 0;
    if (a == player) {
        int t = player_last_attack_type;
        if (t == 0) { player_dev_trail_color(&c[0], &c[1], &c[2], &c[3]); got = 1; }
        else if (t == 1) { player_spd_trail_color(&c[0], &c[1], &c[2], &c[3]); got = 1; }
        else if (t == 2) { player_frc_trail_color(&c[0], &c[1], &c[2], &c[3]); got = 1; }
        if (got) { colour = pack_colour(c); length = 0.5f; }
    }
    if (lua_gettop(L) > 6 && !got) {
        for (int i = 0; i < 5; i++) {
            float v = lua_tonumber(L, 7 + i);
            if (v < 0.0f) v = 0.0f;
            else if (v > 1.0f) v = 1.0f;
            c[i] = v;
        }
        colour |= pack_colour(c);
        length = c[4];
    }
    if (a == player) {
        int t = player_last_attack_type;
        if (t >= 0 && t <= 2) damage = (int32_t)(player_attack_damage_mult_x87(t) * (D)damage);
        if (t == 0) kind = player_dev_damage_type(kind);   /* (1 / 2: 0x987e0 gives the kind back) */
        if (t == 4) a->anim_scale = player_kd_translation_mult();
    }
    weapon2world_create(a, w, damage, kind, radius, test, colour, length, 0);
    return 0;
}

void weapon_services_bindings_install(void)
{
    lua_lib[49] = b_weapon_collision_on;   /* WeaponCollisionOn */
    lua_lib[210] = b_register_container;   /* RegisterContainerService */
}

void weapon_services_register(void)
{
    static const struct { int slot; void (*h)(Service *, Request *); const char *name; } S[] = {
        { SVC_WEAPON2WORLD, weapon2world_handle, "Weapon2WorldCollisionService" },
        { SVC_CONTAINER, container_handle, "ClContainerService" },
    };
    for (unsigned i = 0; i < sizeof S / sizeof *S; i++) {
        weapon_services[S[i].slot] = (Service){ .handle = S[i].h, .name = S[i].name };
        services.services[S[i].slot] = &weapon_services[S[i].slot];
    }
    memset(player_force_obb, 0, sizeof player_force_obb);
}
