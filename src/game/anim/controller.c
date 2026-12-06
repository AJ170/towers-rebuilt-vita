/* ClNoamController (see controller.h). Written from the PS2 functions and checked against
 * the Xbox. */
#include "world/level_heap.h"
#include "anim/controller.h"
#include "anim/pose.h"
#include "world/actor.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* m = m R(x, y, z) (Xbox 0x25800; the rows of CEngineObj's rotation, transform.c) */
static void rotate_euler(float m[16], float x, float y, float z)
{
    float cx = (float)cos((double)x), sx = (float)sin((double)x);
    float cy = (float)cos((double)y), sy = (float)sin((double)y);
    float cz = (float)cos((double)z), sz = (float)sin((double)z);
    float r[16] = {
        cz * cy, sz * cy, -sy, 0,
        sx * cz * sy - sz * cx, cz * cx + sx * sz * sy, cy * sx, 0,
        sz * sx + cz * sy * cx, sz * sy * cx - cz * sx, cy * cx, 0,
        0, 0, 0, 1,
    };
    anim_mat_mul(m, m, r);
}

/* m = m T(x, y, z) (Xbox 0x1ff40) */
static void translate(float m[16], float x, float y, float z)
{
    float t[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1 };
    anim_mat_mul(m, m, t);
}

void anim_ctl_get_position(struct AnimController *c, float out[3])
{
    struct AnimFigure *f = c->fig;
    if (c->linked) {
        /* between the linked animation's two positions by the blend, clamped to 0..1 */
        float t = (float)((double)f->blend_time / (double)f->blend_length);
        if (!(t <= 1.0f)) t = 1.0f;
        else if (t < 0.0f) t = 0.0f;
        float u = 1.0f - t;
        float x = u * c->link_from[0], y = u * c->link_from[1];
        c->pos[2] = u * c->link_from[2] + t * c->link_to[2];
        c->pos[3] = u * c->link_from[3] + t * c->link_to[3];
        c->pos[0] = x + t * c->link_to[0];
        c->pos[1] = y + t * c->link_to[1];
    }
    float m0 = f->root_motion[0], m1 = f->root_motion[1], m2 = f->root_motion[2];
    if (sqrtf(m0 * m0 + m1 * m1 + m2 * m2) != 0.0f) {
        /* the root bone's movement, turned like the character, added to its position */
        f->root_motion[0] = f->root_motion[1] = f->root_motion[2] = 0.0f;
        f->root_motion[3] = 1.0f;
        float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        rotate_euler(m, c->rot[0], c->rot[1], c->rot[2]);
        rotate_euler(m, 0.0f, 0.0f, c->facing);
        translate(m, c->pos[0], c->pos[1], c->pos[2]);
        /* point times matrix (Xbox 0xff13d; the w here is always 1) */
        c->pos[0] = m0 * m[0] + m[12] + m1 * m[4] + m2 * m[8];
        c->pos[1] = m0 * m[1] + m[13] + m1 * m[5] + m2 * m[9];
        c->pos[2] = m0 * m[2] + m[14] + m1 * m[6] + m2 * m[10];
        c->pos[3] = 1.0f;
    }
    out[0] = c->pos[0];
    out[1] = c->pos[1];
    out[2] = c->pos[2];
}

void anim_ctl_draw_matrix(struct AnimController *c)
{
    Obj *o = c->client;
    if (c->fig) {                       /* 0x25e10 */
        c->fig->root_motion[0] = c->fig->root_motion[1] = c->fig->root_motion[2] = 0.0f;
        c->fig->root_motion[3] = 1.0f;
    }
    if (o && o->parent) {
        memcpy(c->matrix, o->matrix, sizeof c->matrix);
        return;
    }
    static const float ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    float p[3];
    memcpy(c->matrix, ident, sizeof ident);
    rotate_euler(c->matrix, c->rot[0], c->rot[1], c->rot[2]);
    rotate_euler(c->matrix, 0.0f, 0.0f, c->facing);
    anim_ctl_get_position(c, p);
    translate(c->matrix, p[0], p[1], p[2]);
}

uint32_t anim_ctl_whole_ms(struct AnimController *c, double ms)
{
    double t = ms + c->ms_rest;
    if (!(t > 0.0) || t > 1e6) { c->ms_rest = 0.0; return t > 1e6 ? (uint32_t)ms : 0; }   /* (none, or a stall: as it was) */
    uint32_t whole = (uint32_t)t;
    c->ms_rest = t - whole;
    return whole;
}

void anim_ctl_update(struct AnimController *c, uint32_t dt)
{
    /* no character, or one whose flags (PS2 +0x101 bit 7, Xbox +0x110 bit 15) say so: the
     * figure alone */
    if (!c->client || (c->client->flags101 & 0x80)) {
        anim_figure_update(c->fig, dt);
        return;
    }
    float a[3], b[3];
    anim_ctl_get_position(c, a);
    anim_figure_update(c->fig, dt);
    anim_ctl_get_position(c, b);
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    for (int i = 0; i < c->nattach; i++) {
        Obj *o = c->attach[i].obj;
        if ((o->flags114 & OBJ_IS_PARTICLE) || (o->flags114 & OBJ_IS_ACTOR))
            obj_set_position(o, d[0] + o->pos.x, d[1] + o->pos.y, d[2] + o->pos.z);
    }
}

int anim_ctl_attach(struct AnimController *c, Obj *o, int bone, int bard)
{
    for (int i = 0; i < c->nattach; i++)
        if (c->attach[i].obj == o) return 0;
    if (c->nattach == ANIM_ATTACH_MAX) return 0;
    struct AnimAttachment *e = &c->attach[c->nattach++];
    e->obj = o;
    e->bone = (uint16_t)bone;
    e->bard = (uint16_t)(bard != 0);
    return 1;
}

int anim_ctl_attach_to_point(struct AnimController *c, Obj *o, int point)
{
    if (!c->fig || !c->fig->set) return 0;   /* (the original reads through NULL) */
    uint32_t n;
    const uint32_t *bones = anim_set_bone_index(c->fig->set, point, &n);
    if (!bones) return 0;   /* 0x282e0: -1 */
    return anim_ctl_attach(c, o, (int)bones[0], 0);
}

void anim_ctl_handle_attachment(struct AnimController *c, int i, const float m[16])
{
    if (i < 0 || i >= c->nattach) return;
    Obj *o = c->attach[i].obj;
    if (c->attach[i].bard && (o->flags114 & OBJ_IS_PROP)) engine_set_matrix(o, m);   /* (an effect takes its own word for it) */
    else msg_attachment_update(o, m);
}

void anim_ctl_detach(struct AnimController *c, Obj *o)
{
    for (int i = 0; i < c->nattach; i++)
        if (c->attach[i].obj == o) {
            c->attach[i] = c->attach[--c->nattach];
            return;
        }
}

void anim_ctl_clear_bard(struct AnimController *c)
{
    for (int i = 0; i < c->nattach; i++)
        if (c->attach[i].bard) {
            c->attach[i] = c->attach[--c->nattach];
            i--;   /* look at the one moved in */
        }
}

int anim_ctl_set_next_anim(struct AnimController *c, int anim, int length, int sync,
                           float speed, int loop, int start)
{
    if (c->linked) return 0;
    if (length == 0) anim_figure_start(c->fig, anim, speed, loop);
    else anim_figure_blend(c->fig, anim, (uint32_t)length, sync, speed, loop, start);
    return 1;
}

void anim_ctl_set_position(struct AnimController *c, float x, float y, float z)
{
    c->pos[0] = x;
    c->pos[1] = y;
    c->pos[2] = z;
    c->pos[3] = 1.0f;
    if (c->fig) {
        c->fig->root_motion[0] = c->fig->root_motion[1] = c->fig->root_motion[2] = 0.0f;
        c->fig->root_motion[3] = 1.0f;
    }
}

void anim_ctl_set_facing(struct AnimController *c, float facing)
{
    c->facing = facing;
}

/* trigger type -> message kind (Xbox 0x25e80's switch) */
static const int trigger_kind[10] = { 2, 1, 10, 3, 4, 5, 6, 7, 8, 9 };

void anim_ctl_handle_trigger(struct AnimController *c, const struct AnimTrigger *t)
{
    Obj *o = c->client;
    if (!o) return;   /* before anything else, also the linked-animation end */
    if (t->type < 0 || t->type > 9) return;
    if (t->type == ANIM_TRIG_END && c->linked) {
        if (c->link_anim != t->anim) return;
        c->link_anim = -1;
        c->linked = 0;
    }
    /* types 4 / 5 (the foot triggers): the water under a character (CActor 0x81b60) */
    if ((t->type == 4 || t->type == 5) && (o->flags114 & OBJ_IS_ACTOR)) actor_water_check(o, t->vec);
    if ((o->flags114 & OBJ_IS_ANIM) && o != world.player && o->script_controlled) return;
    Msg *m = msg_alloc();
    if (!m) return;
    m->type = 0x2d;
    m->target = o;
    m->trig.kind = trigger_kind[t->type];
    m->trig.frame = 0;   /* the frame counter (Xbox 0x4b8b94): not kept by the port yet */
    m->trig.value = t->value;
    memcpy(m->trig.vec, t->vec, sizeof m->trig.vec);
    m->trig.sound = t->sound;
    m->trig.sound_word = t->sound_word;
    m->trig.volume = t->volume;
    m->trig.anim = t->anim;
    m->trig.data = t->data;
    msg_defer(m);
}

static void figure_trigger(struct AnimFigure *f, const struct AnimTrigger *t)
{
    anim_ctl_handle_trigger((struct AnimController *)f->owner, t);
}

void anim_ctl_attach_figure(struct AnimController *c, struct AnimFigure *f)
{
    c->fig = f;
    f->owner = c;
    f->trigger = figure_trigger;
}

void (*anim_ctl_play_linked)(struct AnimController *, int second);

void anim_ctl_construct(struct AnimController *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < 4; i++) c->matrix[5 * i] = 1.0f;
    c->pos[3] = 1.0f;
}

int anim_ctl_init(struct AnimController *c, const uint8_t *set, const uint8_t *mesh,
                  const void *a454, const void *a458, const void *a45c)
{
    struct AnimFigure *f = level_alloc(sizeof *f);   /* (new: the level heap) */
    c->fig = f;
    if (!f) return 0;
    anim_figure_construct(f, c, set, mesh, a454, a458, a45c);
    anim_ctl_attach_figure(c, f);
    return 1;
}

void anim_ctl_free(struct AnimController *c)
{
    if (!c) return;
    struct AnimFigure *f = c->fig;
    if (f) {
        level_heap_free(f->st[0].streams);
        level_heap_free(f->st[1].streams);
        level_heap_free(f->lip.streams);
        level_heap_free(f->bone_fn);
        level_heap_free(f);
    }
    level_heap_free(c);
}

void anim_ctl_get_bbox(const struct AnimController *c, float mn[4], float mx[4], const float at[4])
{
    const struct AnimFigure *f = c->fig;
    memcpy(mn, f->bbox_min, 16);
    memcpy(mx, f->bbox_max, 16);
    if (mn[0] == FLT_MAX) {   /* not drawn yet: a 6 x 6 x 6 box standing on the spot */
        mn[0] = mn[1] = -3.0f; mn[2] = 0.0f; mn[3] = 1.0f;
        mx[0] = mx[1] = 3.0f; mx[2] = 3.0f + 3.0f; mx[3] = 1.0f;
    }
    if (!at) at = c->pos;
    for (int i = 0; i < 4; i++) {
        mn[i] = mn[i] + at[i];
        mx[i] = mx[i] + at[i];
    }
}
