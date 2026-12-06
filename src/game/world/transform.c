/* Object transforms - see object.h.
 *
 * Replaces (PS2 / Xbox): CEngineObj::SetPosition 0x13fc10 / 0x977a0, SetRotation 0x13fa00 /
 * 0x97860, SetMatrix 0x13f5c0 / 0x97980 (with ClMatrix's Euler angles, Xbox 0x34ce0). Rotation matrix from the Euler angles (x, y, z), rows (PS2 decompile):
 *   [ cy*cz,              cy*sz,              -sy   ]
 *   [ sy*cz*sx - cx*sz,   cx*cz + sz*sx*sy,   cy*sx ]
 *   [ sx*sz + sy*cx*cz,   sz*cx*sy - cz*sx,   cx*cy ]
 * then the position as row 3. Sine / cosine: standard sinf / cosf (docs/port-architecture.md;
 * the PS2 uses its SfSinf / SfCosf polynomials, the Xbox the x87).
 */
#include "object.h"
#include "prop.h"
#include "../anim/controller.h"

#include <math.h>
#include <string.h>

void obj_rebuild_matrix(Obj *o)
{
    float sx = sinf(o->rot.x), cx = cosf(o->rot.x);
    float sy = sinf(o->rot.y), cy = cosf(o->rot.y);
    float sz = sinf(o->rot.z), cz = cosf(o->rot.z);
    float (*m)[4] = o->matrix;
    m[0][0] = cy * cz;                m[0][1] = cy * sz;                m[0][2] = -sy;     m[0][3] = 0;
    m[1][0] = sy * cz * sx - cx * sz; m[1][1] = cx * cz + sz * sx * sy; m[1][2] = cy * sx; m[1][3] = 0;
    m[2][0] = sx * sz + sy * cx * cz; m[2][1] = sz * cx * sy - cz * sx; m[2][2] = cx * cy; m[2][3] = 0;
    m[3][0] = o->pos.x;               m[3][1] = o->pos.y;               m[3][2] = o->pos.z; m[3][3] = 1;
}

void engine_set_position(Obj *o, float x, float y, float z)
{
    o->pos = (Vec3){ x, y, z };
    obj_rebuild_matrix(o);
}

void engine_set_rotation(Obj *o, float x, float y, float z)
{
    o->rot = (Vec3){ x, y, z };
    obj_rebuild_matrix(o);
}

/* the cheap heading (octant_heading) as the Xbox's 0x189f0 works it out when called on its
 * own: the ratio, the sum and the product in x87 precision (double here), rounded once */
static float heading_x87(float dx, float dy)
{
    double a = dy, b = -(double)dx;
    if (a == 0.0 && b == 0.0) return 0.0f;
    double aa = fabs(a), ab = fabs(b), h;
    if (0.0 < a) {
        if (0.0 < b) h = aa < ab ? (1.0 - aa / ab) + 1.0 : ab / aa;
        else         h = aa < ab ? aa / ab + 6.0 : (1.0 - ab / aa) + 7.0;
    } else {
        if (0.0 < b) h = aa < ab ? aa / ab + 2.0 : (1.0 - ab / aa) + 3.0;
        else         h = aa < ab ? (1.0 - aa / ab) + 5.0 : ab / aa + 4.0;
    }
    return (float)(h * (double)0.7853982f);
}

/* ClMatrix's Euler angles (Xbox 0x34ce0): x and z by the cheap heading (0x189f0(p, q) =
 * the heading of (-p, q)) of rows 1 / 2 and row 0, y = asin of -m[0][2] (kept within
 * -1..1) through the x87's atan2(s, sqrt((1 + s)(1 - s))) */
static void matrix_euler(const float (*m)[4], Vec3 *r)
{
    float s = -m[0][2];
    if (s < -1.0f) s = -1.0f;
    else if (s > 1.0f) s = 1.0f;
    float z = heading_x87(-m[0][1], m[0][0]);
    r->x = heading_x87(-m[1][2], m[2][2]);
    r->y = (float)atan2((double)s, sqrt((1.0 + s) * (1.0 - s)));
    r->z = z;
}

void engine_set_matrix(Obj *o, const float m[16])
{
    memcpy(o->prev_matrix, o->matrix, sizeof o->prev_matrix);
    memcpy(o->matrix, m, sizeof o->matrix);
    o->pos = (Vec3){ o->matrix[3][0], o->matrix[3][1], o->matrix[3][2] };
    matrix_euler((const float (*)[4])o->matrix, &o->rot);
}

void obj_set_rotation(Obj *o, float x, float y, float z)
{
    /* virtual (+0x34 PS2 / +0x2c Xbox); ClProp overrides it (its moving parts turn too) */
    if (is_prop(o)) prop_set_rotation(o, x, y, z);
    else engine_set_rotation(o, x, y, z);
}

void obj_set_active(Obj *o, int on)
{
    if (o->cls && o->cls->set_active) { o->cls->set_active(o, on); return; }
    /* CEngineObj::SetActive 0x112800 (ClScriptObj does not override it; CActor, CAnimObj,
     * props, triggers, particles do - ported with them): +0x101 bit 4 */
    o->flags101 = (uint8_t)((o->flags101 & 0xEF) | (on ? 0x10 : 0));
}

void obj_set_renderable(Obj *o, int on)
{
    /* CEngineObj::SetRenderable 0x11c110 (ClScriptObj keeps it): +0x102 bit 1 */
    o->flags102 = (uint8_t)((o->flags102 & 0xFD) | (on ? 2 : 0));
}

void obj_set_alpha(Obj *o, float alpha)
{
    /* CEngineObj::SetAlpha 0x11c050 is empty (render classes override it: ClProp 0x90b70 keeps
     * it at +0x570; its moving parts' figure takes it when drawn) */
    if (is_prop(o)) { ((Prop *)o)->alpha = alpha; return; }
    /* CActor's (0x86980 -> 0x264e0): the figure's, and what hangs on it */
    if (!(o->flags114 & OBJ_IS_ANIM)) return;
    o->faded = alpha < 0.0f ? 1.0f : alpha > 1.0f ? 0.0f : 1.0f - alpha;
    for (int i = 0; o->anim_ctl && i < o->anim_ctl->nattach; i++) obj_set_alpha(o->anim_ctl->attach[i].obj, alpha);
}

void obj_set_position(Obj *o, float x, float y, float z)
{
    if (o->cls && o->cls->set_position) o->cls->set_position(o, x, y, z);
    else engine_set_position(o, x, y, z);
}

/* the game's cheap heading (CBrain::HandleMessage and wGetHeadingObj2Obj inline it, the Xbox
 * calls 0x189f0): which eighth of the circle (a, b) = (dy, -dx) lies in, plus the ratio of the
 * smaller to the larger component inside it, times pi/4; 0 for a zero vector */
float octant_heading(float dx, float dy)
{
    /* x87 (0x189f0): the ratio, its octant and the scale by the run-time 2 pi x 1/8 stay in
     * extended precision, one rounding at the end (double here) */
    float a = dy, b = -dx;
    if (a == 0.0f && b == 0.0f) return 0.0f;
    double aa = fabs((double)a), ab = fabs((double)b), h;
    if (0.0f < a) {
        if (0.0f < b) h = aa < ab ? (1.0 - aa / ab) + 1.0 : ab / aa;
        else          h = aa < ab ? aa / ab + 6.0 : (1.0 - ab / aa) + 7.0;
    } else {
        if (0.0f < b) h = aa < ab ? aa / ab + 2.0 : (1.0 - ab / aa) + 3.0;
        else          h = aa < ab ? (1.0 - aa / ab) + 5.0 : ab / aa + 4.0;
    }
    return (float)(h * ((double)6.28318548f * 0.125));
}
