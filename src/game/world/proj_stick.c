/* Arrows, axes and spears that stay in the body they hit and move with it.
 *
 * Replaces (Xbox): the body-part test and attachment 0xd7790 (called through 0xd9d80 by
 * handleLaunchedCollision), CAnimObj::attachToBone 0x86030 on a projectile, the second loop of
 * checkLaunchedCollision 0xdad20 (the hero's shots against ClPlayer's forced list),
 * ClProjectileObj::HandleMessage 0xd4f50.
 *
 * proj_body_hit: the shot's movement this frame, made `reach` long, against the target's animation
 * boxes as they were last drawn; the nearest box gives where (pos) and the movement (dir). The hero's
 * side (types 1 and 2) keeps nothing; others carry the shot from then on: its place is worked out in
 * the world - a point in the box, the shot's own length along its way, a little turned - and kept
 * relative to the box's bone (+0x570). Mode 0: a random point of the box hit; 2 (charged): the
 * middle of box 1, hung on the first bone of list 8; 1 (a shield): a place near the middle of the
 * shield, on the first bone of list 1. It lasts 10 more seconds.
 * Afterwards message 0x2e (the bone's matrix, when the character is drawn) puts the shot at its place
 * x the bone's matrix.
 *
 * The random numbers are taken in the Xbox's order; the sums follow its precision where they matter
 * (oracle test proj_stick). */
#include "projectile.h"

#include "collision.h"
#include "service.h"
#include "../anim/boxes.h"
#include "../anim/controller.h"
#include "../anim/figure.h"
#include "../fx/pfx.h"
#include "../player/player.h"

#include <math.h>
#include <string.h>

typedef double D;
#define PI_F 3.14159274f                /* 0x17bc7c */

static double rnd(void) { return pfx_rand(); }

static void identity(float m[4][4])
{
    memset(m, 0, 16 * sizeof(float));
    for (int k = 0; k < 4; k++) m[k][k] = 1.0f;
}

static void mul(float m[4][4], const float b[4][4])
{
    float r[4][4];
    pfx_mat_mul((const float (*)[4])m, b, r);
    memcpy(m, r, sizeof r);
}

/* m x a turn about x (0x24030), y (0x2b590), z (0x2b680) */
static void turn(float m[4][4], int axis, float a)
{
    float c = (float)cos((D)a), s = (float)sin((D)a), r[4][4];
    identity(r);
    int i = (axis + 1) % 3, j = (axis + 2) % 3;
    r[i][i] = c; r[i][j] = s;
    r[j][i] = -s; r[j][j] = c;
    mul(m, (const float (*)[4])r);
}

static void move(float m[4][4], float x, float y, float z)
{
    float t[4][4];
    identity(t);
    t[3][0] = x; t[3][1] = y; t[3][2] = z;
    mul(m, (const float (*)[4])t);
}

static int thrown_axe(const ProjectileObj *p) { return p->type >= 0x10 && p->type <= 0x12; }

/* the shot's axes in the world: x back along its way, y across (level), z */
static void shot_basis(const float dir[4], float b[4][4])
{
    float x[4] = { -dir[0], -dir[1], -dir[2], -dir[3] };
    float y[4] = { x[2] * 0.0f - x[1], x[0] - x[2] * 0.0f, x[1] * 0.0f - x[0] * 0.0f, 0.0f };
    float z[4] = { (float)((D)y[2] * x[1] - (D)y[1] * x[2]), (float)((D)y[0] * x[2] - (D)x[0] * y[2]),
                   (float)((D)x[0] * y[1] - (D)y[0] * x[1]), 0.0f };
    coll_normalize_xbox(x);
    coll_normalize_xbox(y);
    coll_normalize_xbox(z);
    identity(b);
    for (int k = 0; k < 3; k++) { b[0][k] = x[k]; b[1][k] = y[k]; b[2][k] = z[k]; }
}

/* where the middle of the shot lies from the point it went in (m turned a little, off) */
static void lie(ProjectileObj *p, const float dir[4], float m[4][4], float off[4], int charged)
{
    float v[4] = { 0, 0, 0, 1.0f };
    identity(m);
    if (thrown_axe(p)) {
        turn(m, 1, (float)((0.349999994f - rnd() * 0.150000006f) * PI_F));
        turn(m, 1, (float)((rnd() - 0.5) * PI_F * 0.150000006f));
        turn(m, 2, (float)((0.349999994f - rnd() * 0.150000006f) * PI_F));
        turn(m, 2, (float)((rnd() - 0.5) * PI_F * 0.150000006f));
        float back = charged ? -0.400000006f : -0.25f;
        for (int k = 0; k < 3; k++) v[k] = dir[k] * back;
        w2w_vec4_transform((const float (*)[4])m, v, off);
        off[2] = (float)((rnd() + 0.5) * (charged ? 0.166666672f : 0.333333343f) + (D)off[2]);
        return;
    }
    turn(m, 1, (float)((rnd() - 0.5) * PI_F * 0.150000006f));
    turn(m, 2, (float)((rnd() - 0.5) * PI_F * 0.150000006f));
    if (charged) {
        for (int k = 0; k < 3; k++) v[k] = (float)((D)(float)((D)p->length * dir[k]) * 0.649999976f);
    } else {
        double r = rnd();
        for (int k = 0; k < 3; k++) v[k] = (float)((D)(float)((D)(float)((D)p->length * dir[k]) * r) * 0.5);
    }
    w2w_vec4_transform((const float (*)[4])m, v, off);
}

/* CAnimObj::attachToBone (0x86030) for a projectile */
static int hang(Obj *t, ProjectileObj *p, int bone)
{
    struct AnimController *c = t->anim_ctl;
    p->obj.sector_index = (uint16_t)(t->sector_index & 0xff);
    if (p->obj.coll) p->obj.coll->material = (uint8_t)t->sector_index;
    p->obj.flags102 |= 1;               /* CEngineObj::SetParent 0x97a10 */
    p->obj.parent = t;
    if (!anim_ctl_attach(c, &p->obj, bone, 0)) return 0;
    engine_set_position(&p->obj, t->pos.x, t->pos.y, t->pos.z + 3.0f);
    if (proj_hooks.update_bounds) proj_hooks.update_bounds(p);
    return 1;
}

int proj_body_hit(ProjectileObj *p, Obj *t, float pos[4], float dir[4], int mode, float reach)   /* 0xd7790 */
{
    struct AnimFigure *f = t->anim_ctl ? t->anim_ctl->fig : NULL;
    if (!f) return -1;
    float d[4], best = 1.0f;
    for (int k = 0; k < 4; k++) d[k] = p->pos[k] - p->prev[k];
    coll_normalize_xbox(d);
    for (int k = 0; k < 4; k++) d[k] = d[k] * reach;
    unsigned n;
    const uint8_t *boxes = anim_set_boxes(f->set, &n);
    int box = -1;
    for (unsigned j = 0; boxes && j < n; j++) {
        const float *to_box = anim_figure_world_to_box(f, (int)j);
        if (!to_box) continue;          /* (never drawn) */
        BoundingInfo b;
        float rxy, ls[4], ld[4] = { 0, 0, 0, 1.0f }, nrm[4], at;
        w2w_bound_from_box(&b, &rxy, boxes + 0xac * j);
        const float s[4] = { p->prev[0], p->prev[1], p->prev[2], 1.0f };
        w2w_vec4_transform((const float (*)[4])to_box, s, ls);
        w2w_transform_normal((const float (*)[4])to_box, d, ld);
        if (!sf_obb(ls, ld, 0.0f, &b, nrm, &at) || !(at < best)) continue;
        best = at;
        for (int k = 0; k < 4; k++) {
            dir[k] = d[k];
            pos[k] = (float)((D)d[k] * at + p->prev[k]);
        }
        box = (int)j;
    }
    if (t->type == 1 || t->type == 2 || box < 0) return box;

    float m[4][4], off[4], local[4] = { 0, 0, 0, 1.0f }, at[4];
    int bone;
    if (mode == 1) {                    /* a shield: near its middle, sticking out of it */
        double x, y, z;
        identity(m);
        if (thrown_axe(p)) {
            turn(m, 0, PI_F * 0.5f);
            turn(m, 1, PI_F * -0.5f);
            turn(m, 0, (float)-((0.5 - rnd() * 0.300000012f) * PI_F));
            turn(m, 2, (float)((rnd() - 0.5) * PI_F * 0.200000003f));
            z = 0.600000024f;
        } else {
            turn(m, 1, (float)((rnd() - 0.5) * PI_F * 0.200000003f));
            turn(m, 2, (float)((rnd() - 0.5) * PI_F * 0.200000003f));
            turn(m, 1, PI_F * -0.5f);
            z = -rnd() - 0.5;
        }
        y = rnd() - 0.5;
        x = rnd() - 0.5;
        move(m, (float)x, (float)y, (float)z);
        uint32_t nb;
        const uint32_t *list = anim_set_bone_index(f->set, 1, &nb);
        bone = list ? (int)list[0] : -1;
    } else {
        const uint8_t *B;
        if (mode == 2) {                /* charged: through the middle */
            uint32_t nb;
            const uint32_t *list = anim_set_bone_index(f->set, 8, &nb);
            bone = list ? (int)list[0] : -1;
            box = 1;
            B = boxes + 0xac * 1;
            for (int k = 0; k < 3; k++) {
                double s = 0;
                float c[8];
                for (int i = 0; i < 8; i++) memcpy(&c[i], B + 4 + 12 * i + 4 * k, 4);
                for (int i = 7; i >= 0; i--) s += (D)c[i];
                local[k] = (float)(s * 0.125);
            }
        } else {                        /* a random point of the box: its corners, each up to 0.2 */
            B = boxes + 0xac * (unsigned)box;
            int32_t w;
            memcpy(&w, B, 4);
            bone = w;
            float sum = 0.0f;
            for (int i = 0; i < 8; i++) {
                double r = rnd();
                r = 0.200000003f <= r ? (D)0.200000003f : rnd();
                for (int k = 0; k < 3; k++) {
                    float c;
                    memcpy(&c, B + 4 + 12 * i + 4 * k, 4);
                    local[k] = (float)(r * c + local[k]);
                }
                sum = (float)(r + sum);
            }
            float s = 1.0f / sum;
            for (int k = 0; k < 3; k++) local[k] = local[k] * s;
        }
        const float *to_world = anim_figure_box_to_world(f, box), *to_box = anim_figure_world_to_box(f, box);
        if (!to_world || !to_box) return -1;
        w2w_vec4_transform((const float (*)[4])to_world, local, at);
        coll_normalize_xbox(dir);
        lie(p, dir, m, off, mode == 2);
        float b[4][4];
        shot_basis(dir, b);
        mul(m, (const float (*)[4])b);
        move(m, off[0] + at[0], off[1] + at[1], off[2] + at[2]);
        mul(m, (const float (*)[4])to_box);
    }
    memcpy(p->local, m, sizeof p->local);
    if (bone < 0 || !hang(t, p, bone)) return -1;
    p->lifetime = p->age + 10.0f;
    return box;
}

/* the hero's shot against the characters ClPlayer forces the blades' box test on (0xdafa0) */
void proj_forced_hits(ProjectileObj *p)
{
    Obj *par = p->obj.parent;
    for (int i = 0; i < 5; i++) {
        Obj *t = player_force_obb[i];
        if (!t || !(t->flags114 & OBJ_IS_ACTOR)) continue;
        float mult = 1.0f;
        if (p->obj.parent == world.player && p->type >= 0xd && p->type <= 0x17 && proj_thrown_damage) {
            const EnemyRecord *er = enemy_db_record(world.player->enemy_id);
            if (er) mult = er->perfect_mult;
        }
        float v[3] = { p->pos[0] - p->prev[0], p->pos[1] - p->prev[1], p->pos[2] - p->prev[2] };
        volatile float s = v[0] * v[0] + v[1] * v[1];
        s = s + v[2] * v[2];
        float pos[4] = { 0 }, dir[4] = { 0 };
        int box = proj_body_hit(p, t, pos, dir, 0, sqrtf(s));
        if (box == -1 || p->type == 10 || p->type == 8) continue;
        p->state = PROJ_STUCK;
        if (proj_hooks.destroy_particle) proj_hooks.destroy_particle(p->particle, 0);
        msg_struck_by_weapon(t, &p->obj, par, pos, dir, (int32_t)((D)p->rec->damage * mult), 5, box, 1);
    }
}

void proj_handle_message(Obj *o, int type, Msg *m)                         /* 0xd4f50 */
{
    ProjectileObj *p = (ProjectileObj *)o;
    switch (type & 0xffff) {
    case MSG_TRIGGER:
    case MSG_COLLIDED:
        p->done = 1;
        break;
    case MSG_ATTACHMENT_UPDATE: {                        /* the bone it hangs on moved */
        float r[4][4];
        pfx_mat_mul((const float (*)[4])p->local, (const float (*)[4])m->matrix, r);
        engine_set_matrix(o, (const float *)r);
        break;
    }
    }
    script_object_handle_message(o, type, m);
}
