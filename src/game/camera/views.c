/* More ClConstraintFunctions (see follow.c for the conventions): the anchored camera (type 4:
 * AnchorPosition 0x63c30, AnchorLookAt 0x63c90), the frame-height pair of the prison camera
 * (TargetFrameHeight 0x64ef0, TargetFrameHeightNoFOV 0x65020) and two timed views
 * (CircleTarget 0x64c10, HeroCam 0x65270).
 */
#include "camera.h"
#include "world/object.h"

#include <math.h>
#include <string.h>

typedef double D;

#define PI_F 3.14159274f

float player_hero_cam_turn, player_hero_cam_raise;

static void v4cpy(float *d, const float *s) { memcpy(d, s, 16); }

/* the module's own camera position (+0xa00) / look-at point (+0xa10), as set */
int cam_solve_anchor_position(const float pos[4], const float target[4], float out_pos[4],
                              float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)dt;
    v4cpy(out_target, target);
    v4cpy(out_pos, m->pos);
    return 1;
}

int cam_solve_anchor_look_at(const float pos[4], const float target[4], float out_pos[4],
                             float out_target[4], float dt, CamModule *m)
{
    (void)target; (void)dt;
    v4cpy(out_target, m->target);
    v4cpy(out_pos, pos);
    return 1;
}

/* TargetFrameHeight (the "use the field of view" flag set, a frame height > 0): the field of
 * view that makes `frame height` fill the screen at the look-at point's distance -
 * asin(8 / height / distance) in degrees, at most 25 (nearer than that the asin is not a
 * number and so is the field of view, as on the Xbox) */
int cam_solve_target_frame_height(const float pos[4], const float target[4], float out_pos[4],
                                  float out_target[4], float dt, CamModule *m)
{
    (void)dt;
    if (m->p.use_fov_for_height == 0) return 0;
    if (!(m->p.frame_height > 0.0f)) return 0;
    float d3[3] = { target[0] - pos[0], target[1] - pos[1], target[2] - pos[2] };
    float d = cam_len3(d3);
    D a = asin((D)8.0f / m->p.frame_height / d) * ((D)180.0f / PI_F);
    if (a > 25.0f) a = 25.0f;
    m->p.fov = (float)a;
    v4cpy(out_pos, pos);
    v4cpy(out_target, target);
    return 1;
}

/* TargetFrameHeightNoFOV (the flag clear): the camera instead moves along the line from the
 * anchor (+0x9e0) to the look-at point to the distance at which the frame height fills the
 * current field of view: 8 / height / sin(fov) before the look-at point */
int cam_solve_target_frame_height_no_fov(const float pos[4], const float target[4],
                                         float out_pos[4], float out_target[4], float dt,
                                         CamModule *m)
{
    (void)pos; (void)dt;
    if (m->p.use_fov_for_height != 0) return 0;
    if (!(m->p.frame_height > 0.0f)) return 0;
    float k = (float)((D)8.0f / m->p.frame_height / sin((D)m->p.fov * cam_deg_to_rad));
    float n[4];
    for (int i = 0; i < 4; i++) n[i] = target[i] - m->anchor[i];
    /* (D3DX's normalize: x, y, z) */
    {
        float x = n[0] * n[0], y = n[1] * n[1], z = n[2] * n[2], lsq = (x + y) + z;
        D dd = (D)lsq - 1.0;
        if (!(-9.99999975e-06f <= dd && dd <= 9.99999975e-06f)) {
            if (lsq > 9.99999944e-11f) {
                float s = (float)sqrt((D)lsq);
                D rinv = 1.0 / s;
                float inv = (float)rinv;
                n[2] = (float)(rinv * n[2]);
                n[1] = (float)((D)inv * n[1]);
                n[0] = (float)((D)inv * n[0]);
            } else {
                n[0] = n[1] = n[2] = 0.0f;
            }
        }
    }
    /* x by the x87's product, y, z, w by the stored ones */
    float py = n[1] * k, pz = n[2] * k, pw = n[3] * k;
    out_pos[0] = (float)((D)target[0] - (D)n[0] * k);
    out_pos[1] = target[1] - py;
    out_pos[2] = target[2] - pz;
    out_pos[3] = target[3] - pw;
    v4cpy(out_target, target);
    return 1;
}

/* CircleTarget (0x64c10; ActivateCircleTargetCamera): one half turn round the point +0xa30 at
 * the minimum follow distance, starting from +0xa48 and bobbing up 3 + sin; the clock slows
 * from 0.1 to 0.6 over it; at the end the saved camera comes back */
int cam_solve_circle_target(const float pos[4], const float target[4], float out_pos[4],
                            float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)target;
    float t = m->timer, d = m->duration;
    if (m->terminated) return 0;
    float f = t / d;
    D he = (D)PI_F * f + m->heading;
    float h = (float)he;
    if (he > cam_death_spin) h = (float)((D)h - cam_death_spin);
    float c[4], o[4];
    v4cpy(c, m->centre);
    v4cpy(out_target, c);
    cam_orbit_point(out_target, m->p.min_follow, h, o);
    out_pos[3] = 1.0f;
    out_pos[0] = o[0];
    out_pos[1] = o[1];
    out_pos[2] = (float)(sin((D)PI_F * f) + 3.0f + o[2]);
    if (camera_hooks.clock_slow_multiplier)
        camera_hooks.clock_slow_multiplier((float)((D)f * 0.5f + 0.1f));
    m->timer = t + dt;
    if ((D)t + dt > d) cam_module_force_terminate_if_dynamic(m);
    return 1;
}

/* HeroCam (0x65270; the hero joins, m->actor): from behind the hero, turned by ClPlayer's
 * hero-camera input, pulling out from 6 to 16 round the midpoint of the player and the hero,
 * looking 3 above that midpoint; the field of view closes from 60 to 30, the clock slows from
 * 0.8 to 0.3 */
int cam_solve_hero_cam(const float pos[4], const float target[4], float out_pos[4],
                       float out_target[4], float dt, CamModule *m)
{
    (void)pos; (void)target;
    float t = m->timer, d = m->duration;
    if (m->terminated) return 0;
    float f = t / d;
    Obj *h = m->actor;
    if (!h) return 0;
    const Obj *pl = camera_player;
    D sx = (D)pl->pos.x + h->pos.x, sy = (D)pl->pos.y + h->pos.y;
    float sz = pl->pos.z + h->pos.z, sw = 1.0f + 1.0f;
    float mid[4] = { (float)(sx * 0.5), (float)(sy * 0.5), sz * 0.5f, sw * 0.5f };
    float hero_heading = h->rot.z;
    /* ClPlayer::getHeroCamHeading (0x98780): turn x (pi + pi) */
    D turn = (D)player_hero_cam_turn * (float)((D)PI_F + PI_F);
    float hd = (float)(turn + PI_F + hero_heading);
    float r = (float)((D)f * 10.0f + 6.0f);
    float o[4];
    cam_orbit_point(mid, r, hd, o);
    /* getHeroCamHeight (0x987c0): raise x 10 - 10 x 0.5 */
    float hh = (float)((D)10.0f * player_hero_cam_raise - (D)10.0f * 0.5f);
    float ox2 = cam_view_offset[0] + cam_view_offset[0], oy2 = cam_view_offset[1] + cam_view_offset[1];
    float oz2 = cam_view_offset[2] + cam_view_offset[2], ow2 = cam_view_offset[3] + cam_view_offset[3];
    float ry = o[1] + oy2, rz = o[2] + oz2, rw = o[3] + ow2;
    out_pos[0] = (float)((D)ox2 + o[0]);
    out_pos[1] = ry;
    out_pos[2] = (float)((D)rz + hh);
    out_pos[3] = rw + 1.0f;
    out_target[0] = mid[0];
    out_target[1] = mid[1];
    out_target[2] = mid[2] + 3.0f;
    out_target[3] = mid[3] + 1.0f;
    m->p.fov = (float)(60.0f - (D)f * 30.0f);
    if (camera_hooks.clock_slow_multiplier)
        camera_hooks.clock_slow_multiplier((float)(0.8f - (D)f * 0.5f));
    m->timer = t + dt;
    if ((D)t + dt > d) cam_module_force_terminate_if_dynamic(m);
    return 1;
}

/* BattleCam (0x65170, the battle camera type 0xb): TargetFrameHeight's field of view without
 * the flag check and without the 25-degree cap */
int cam_solve_battle_cam(const float pos[4], const float target[4], float out_pos[4],
                         float out_target[4], float dt, CamModule *m)
{
    (void)dt;
    if (!(m->p.frame_height > 0.0f)) return 0;
    float d3[3] = { target[0] - pos[0], target[1] - pos[1], target[2] - pos[2] };
    float d = cam_len3(d3);
    m->p.fov = (float)(((D)180.0f / PI_F) * asin((D)8.0f / m->p.frame_height / d));
    v4cpy(out_pos, pos);
    v4cpy(out_target, target);
    return 1;
}
