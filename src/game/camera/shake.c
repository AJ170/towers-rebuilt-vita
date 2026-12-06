/* ClCameraShake (PS2 0x28d610-0x28db50, Xbox 0x61750-0x61a30): the camera's shake, a set of
 * statics. "next" holds the parameters of the shake asked for (ClGameCameraObj::triggerShake
 * copies the current module's), "current" the one running.
 *
 * The Xbox's update computes each offset as (SfRandf() - 0.5) x amplitude x factor on the x87:
 * the random number keeps its 31 bits there (not rounded to a float), so the port forms it in
 * double.
 */
#include "camera.h"
#include "world/machine.h"

#include <math.h>
#include <string.h>

typedef double D;

CamShake cam_shake;

/* SfRandf (Xbox 0xf8980) as the x87 returns it: the 31-bit number times 2^-31, not rounded */
static D sf_randf_x87(void)
{
    sf_rand_seed = sf_rand_seed * 0x19FB4787u + 0x37ED14FFu;
    return (D)(sf_rand_seed & 0x7FFFFFFFu) * (1.0 / 2147483648.0);
}

void cam_shake_initialize(void)                                            /* 0x61750 */
{
    /* (the Xbox leaves the amplitudes' fourth word and the offset's fourth word alone) */
    float a3 = cam_shake.amp[3], v3 = cam_shake.vec[3], na3 = cam_shake.next_amp[3];
    float p3 = cam_shake.point[3], np3 = cam_shake.next_point[3];
    memset(&cam_shake, 0, sizeof cam_shake);
    cam_shake.amp[3] = a3;
    cam_shake.vec[3] = v3;
    cam_shake.next_amp[3] = na3;
    cam_shake.point[3] = p3;
    cam_shake.next_point[3] = np3;
}

void cam_shake_force_trigger(void)                                         /* 0x61980 */
{
    CamShake *s = &cam_shake;
    s->frames = s->next_frames;
    s->max_frames = s->next_max_frames;
    s->master = s->next_master;
    s->frequency = s->next_frequency;
    s->remain += s->next_frames;
    memcpy(s->amp, s->next_amp, sizeof s->amp);
    memcpy(s->point, s->next_point, sizeof s->point);
    s->cutoff = s->next_cutoff;
    if (s->remain > s->next_max_frames) s->remain = s->next_max_frames;
}

void cam_shake_trigger(void)                                               /* 0x61a30 */
{
    if (cam_shake.remain < 1) cam_shake_force_trigger();
}

void cam_shake_update(void)                                                /* 0x617f0 */
{
    CamShake *s = &cam_shake;
    if (!(0.0f < s->master) || s->remain < 1) {
        s->vec[0] = s->vec[1] = s->vec[2] = 0.0f;
        return;
    }
    if (s->frequency != 0 && s->counter % s->frequency == 0) {
        D ratio = (D)s->remain / (D)s->frames;
        if (!(ratio <= 1.0)) ratio = 1.0;
        float fac = (float)((D)s->master * ratio);
        if (0.0f < s->cutoff) {
            float cam[3] = { 0, 0, 0 };
            if (camera_hooks.view_position) camera_hooks.view_position(cam);
            float d[3] = { s->point[0] - cam[0], s->point[1] - cam[1], s->point[2] - cam[2] };
            float len = cam_len3(d);
            if (!(len <= s->cutoff)) fac = 0.0f;   /* (also when len is not a number) */
            else fac = (float)((1.0 - (D)len / s->cutoff) * fac);
        }
        D r = sf_randf_x87();
        s->vec[0] = (float)((r - 0.5) * s->amp[0] * fac);
        r = sf_randf_x87();
        s->vec[1] = (float)((r - 0.5) * s->amp[1] * fac);
        r = sf_randf_x87();
        s->vec[2] = (float)((r - 0.5) * s->amp[2] * fac);
    }
    s->counter++;
    s->remain--;
}
