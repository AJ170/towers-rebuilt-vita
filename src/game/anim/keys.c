/* Animation key streams (see keys.h). Ported from the PS2 SampleQuaternionStream /
 * SampleTranslationStream, checked against the Xbox 0x18270 / 0x27b70.
 *
 * Quirks kept from the original:
 * - The cursor reset test reads the key before keys[cursor]; with cursor 0 that is the 8
 *   bytes in front of the stream (another stream or the bone header in real data).
 * - Rotation search uses "time < key", translation "time <= key". Two translation keys
 *   with the same tick then divide 0 by 0.
 * - If the rotation search stops at cursor 0 the wrap pair (last -> first) is used and the
 *   cursor becomes count - 1.
 * - Past the last key the rotation blend factor is clamped to [0, 1], the translation one
 *   is not.
 */
#include "anim/keys.h"

#include <math.h>

#define KEY(k, i) ((k) + (i) * 4)          /* key i: [0] time, [1..3] x, y, z */
#define QSCALE    3.0517578e-05f           /* 1 / 32768 */
#define TSCALE    0.0078125f               /* 1 / 128 */

/* Rotation key -> quaternion: the time word's top bit turns all four round (w >= 0 stored). */
static void decode_quat(const uint16_t *key, float q[4])
{
    float s = (key[0] >> 15) == 1 ? -1.0f : 1.0f;
    float x = (float)(int16_t)key[1] * QSCALE * s;
    float y = (float)(int16_t)key[2] * QSCALE * s;
    float z = (float)(int16_t)key[3] * QSCALE * s;
    q[0] = x;
    q[1] = y;
    q[2] = z;
    q[3] = s * sqrtf(1.0f - (z * z + x * x + y * y));
}

static float clamp01(float f)
{
    if (!(f > 0.0f)) f = 0.0f;
    if (!(f < 1.0f)) f = 1.0f;
    return f;
}

void anim_sample_quat(float out[4], uint16_t time, int end_time, const uint16_t *keys,
                      uint8_t count, int loop, uint8_t *cursor)
{
    if (count == 0) {
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        return;
    }
    if (count == 1) {
        decode_quat(keys, out);
        return;
    }

    unsigned t = time;
    const uint16_t *a = 0, *b = 0;
    float f = 0.0f;

    if (t < (KEY(keys, *cursor - 1)[0] & 0x7fffu)) *cursor = 1;
    while (*cursor < count) {
        unsigned bt = KEY(keys, *cursor)[0] & 0x7fffu;
        if (t < bt) {
            unsigned at = KEY(keys, *cursor - 1)[0] & 0x7fffu;
            a = KEY(keys, *cursor - 1);
            b = KEY(keys, *cursor);
            f = (float)(int)(t - at) / (float)(int)(bt - at);
            break;
        }
        (*cursor)++;
    }
    if (*cursor == count || *cursor == 0) {
        /* wrap: from the last key back to the first */
        uint8_t next = *cursor == count ? 1 : (uint8_t)(count - 1);
        int lt = KEY(keys, count - 1)[0] & 0x7fff;
        a = KEY(keys, count - 1);
        b = keys;
        if (end_time == lt || !loop) f = 0.0f;
        else f = clamp01((float)(int)(t - lt) / (float)(end_time - lt));
        *cursor = next;
    }

    float qa[4], qb[4];
    decode_quat(a, qa);
    decode_quat(b, qb);
    float fa = 1.0f - f;                     /* before the sign flip, as in the original */
    if (qa[3] * qb[3] + qa[2] * qb[2] + qa[1] * qb[1] + qa[0] * qb[0] < 0.0f) f = -f;
    float x = f * qb[0] + fa * qa[0];
    float y = f * qb[1] + fa * qa[1];
    float z = f * qb[2] + fa * qa[2];
    float w = f * qb[3] + fa * qa[3];
    float inv = 1.0f / sqrtf(w * w + z * z + y * y + x * x);
    out[0] = x * inv;
    out[1] = y * inv;
    out[2] = z * inv;
    out[3] = w * inv;
}

void anim_sample_trans(float out[3], uint16_t time, int end_time, const uint16_t *keys,
                       uint8_t count, int loop, uint8_t *cursor, int reverse)
{
    if (count == 0) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    if (count == 1) {
        out[0] = (float)(int16_t)keys[1] * TSCALE;
        out[1] = (float)(int16_t)keys[2] * TSCALE;
        out[2] = (float)(int16_t)keys[3] * TSCALE;
        return;
    }

    unsigned t = time;
    const uint16_t *a = 0, *b = 0;
    float f = 0.0f;

    if (!reverse) {
        if (t < KEY(keys, *cursor - 1)[0]) *cursor = 1;
        while (*cursor < count) {
            unsigned bt = KEY(keys, *cursor)[0];
            if (t <= bt) {
                unsigned at = KEY(keys, *cursor - 1)[0];
                a = KEY(keys, *cursor - 1);
                b = KEY(keys, *cursor);
                f = (float)(int)(t - at) / (float)(int)(bt - at);
                break;
            }
            (*cursor)++;
        }
    } else {
        if (KEY(keys, *cursor)[0] < t) *cursor = (uint8_t)(count - 1);
        while (*cursor != 0) {
            unsigned at = KEY(keys, *cursor - 1)[0];
            if (at <= t) {
                a = KEY(keys, *cursor - 1);
                b = KEY(keys, *cursor);
                f = (float)(int)(t - at) / (float)(int)(KEY(keys, *cursor)[0] - at);
                break;
            }
            (*cursor)--;
        }
    }
    if (*cursor == count || *cursor == 0) {
        uint8_t next = *cursor == count ? 1 : (uint8_t)(count - 1);
        int lt = KEY(keys, count - 1)[0];
        a = KEY(keys, count - 1);
        b = keys;
        if (end_time == lt || !loop) f = 0.0f;
        else f = (float)(int)(t - lt) / (float)(end_time - lt);
        *cursor = next;
    }

    for (int i = 0; i < 3; i++) {
        float va = (float)(int16_t)a[1 + i] * TSCALE;
        float vb = (float)(int16_t)b[1 + i] * TSCALE;
        out[i] = va + f * (vb - va);
    }
}
