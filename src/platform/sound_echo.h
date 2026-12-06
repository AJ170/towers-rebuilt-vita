/* The echo of the place, for sound_mix.c only: what the Xbox's sound chip does with the I3DL2
 * listener settings (PlatEcho, platform.h) that the game picks with SetDfx. The chip runs the console
 * maker's own effect program, which is not ported: this is a small reverberator of the usual kind set
 * from the same twelve numbers, so the place's echo has the right strength, start, length and colour,
 * not the same waveform.
 *
 * One mono input (what the voices send), stereo output, at half the output rate (24 kHz):
 *   input -> low-pass (room_hf) -> delay line -> four early taps a side (reflections)
 *                                            -> two all-passes -> eight delay lines that feed each
 *                                               other (a Hadamard matrix), each with the loss that
 *                                               gives `decay` seconds to -60 dB, more for the highs
 * The gains are set by energy: early and late reflections carry room x reflections and room x reverb of
 * the power of the sound sent, whatever the decay time. Asleep (no work at all) while nothing is sent and
 * the last echo has died away.
 */
#ifndef LOTR_SOUND_ECHO_H
#define LOTR_SOUND_ECHO_H

#define ECHO_RATE (SND_RATE / 2)
#define EP_SIZE 8192            /* the first delay line: 0.34 s */
#define EL_SIZE 2048
#define EL_N 8

static struct {
    int on;                     /* the place has an echo */
    int awake, quiet;           /* blocks since it was last heard */
    /* from the settings */
    float in_a;                 /* the low-pass */
    float early, late;          /* gains */
    int tap_l[4], tap_r[4], late_at;
    float ap;                   /* the all-passes' coefficient */
    float g[EL_N], a[EL_N];     /* the lines' loss and low-pass */
    /* what is in it */
    float in_z, early_now, late_now;
    float pre[EP_SIZE];
    float ap1[256], ap2[512];
    float line[EL_SIZE][EL_N];
    float lp[EL_N];
    uint32_t at;
    float last_in, last_l, last_r;   /* the neighbours for the two rate changes */
} E;

static const int EL_LEN[EL_N] = { 479, 557, 631, 743, 829, 937, 1033, 1151 };   /* 20 - 48 ms, no common factor */
#define AP1_LEN 113
#define AP2_LEN 337

static float echo_db(float mb) { return mb <= -10000.0f ? 0.0f : powf(10.0f, mb / 2000.0f); }

/* the one-pole low-pass y = (1 - a) x + a y with power gain `g2` at the angle whose cosine is cw */
static float echo_pole(float g2, float cw)
{
    if (g2 >= 0.9999f) return 0.0f;
    if (g2 < 1e-4f) g2 = 1e-4f;
    float b = 1.0f - g2 * cw, c = 1.0f - g2;
    float d = b * b - c * c;
    return (b - sqrtf(d > 0.0f ? d : 0.0f)) / c;
}

static int echo_frames(float seconds, int most)
{
    int n = (int)(seconds * ECHO_RATE + 0.5f);
    return n < 1 ? 1 : n > most ? most : n;
}

static void echo_set(const PlatEcho *p)
{
    float room = echo_db((float)p->room);
    E.on = p->room > -10000 && (p->reverb > -10000 || p->reflections > -10000);
    if (!E.on) { E.early = E.late = 0.0f; return; }   /* (what is in the air dies away with the old settings) */
    float hf = p->hf_reference > 0.0f ? p->hf_reference : 5000.0f;
    if (hf > 0.45f * ECHO_RATE) hf = 0.45f * ECHO_RATE;
    float cw = cosf(6.2831853f * hf / ECHO_RATE);
    float ghf = echo_db((float)p->room_hf);
    E.in_a = echo_pole(ghf * ghf, cw);
    /* half the power to each side; a side's early part in four taps */
    E.early = room * echo_db((float)p->reflections) * 0.70710678f * 0.5f;
    float span = p->reverb_delay > 0.005f ? p->reverb_delay : 0.005f;
    static const float spread_l[4] = { 0.0f, 0.31f, 0.58f, 0.93f }, spread_r[4] = { 0.09f, 0.23f, 0.71f, 0.86f };
    for (int i = 0; i < 4; i++) {
        E.tap_l[i] = echo_frames(p->reflections_delay + span * spread_l[i], EP_SIZE - 1);
        E.tap_r[i] = echo_frames(p->reflections_delay + span * spread_r[i], EP_SIZE - 1);
    }
    E.late_at = echo_frames(p->reflections_delay + p->reverb_delay, EP_SIZE - 1);
    E.ap = 0.65f * (p->diffusion < 0.0f ? 0.0f : p->diffusion > 100.0f ? 100.0f : p->diffusion) * 0.01f;
    float t = p->decay < 0.1f ? 0.1f : p->decay > 20.0f ? 20.0f : p->decay;
    float r = p->decay_hf_ratio < 0.1f ? 0.1f : p->decay_hf_ratio > 1.0f ? 1.0f : p->decay_hf_ratio;
    float left = 0.0f;                                        /* the power left after once round, all lines' mean */
    for (int i = 0; i < EL_N; i++) {
        float sec = (float)EL_LEN[i] / ECHO_RATE;
        float g = powf(10.0f, -3.0f * sec / t), gh = powf(10.0f, -3.0f * sec / (t * r));
        E.a[i] = echo_pole(gh * gh / (g * g), cw);
        E.g[i] = g * (1.0f - E.a[i]);
        left += g * g / EL_N;
    }
    E.late = room * echo_db((float)p->reverb) * sqrtf(1.0f - left);
}

/* n frames at the output rate (even): mono in, added to the stereo out */
static void echo_run(const float *in, float *out, int n)
{
    float top = 0.0f;
    for (int i = 0; i < n; i++) { float x = fabsf(in[i]); if (x > top) top = x; }
    if (!E.awake) {
        if (top < 0.5f || !E.on) return;
        E.awake = 1;
        E.quiet = 0;
    }
    uint32_t at = E.at;
    float in_z = E.in_z, li = E.last_in, ll = E.last_l, lr = E.last_r, in_a = E.in_a, in_b = 1.0f - E.in_a, ap = E.ap;
    float de = (E.early - E.early_now) / (float)(n / 2), dl = (E.late - E.late_now) / (float)(n / 2);
    float ge = E.early_now, gl = E.late_now;
    float heard = 0.0f;
    for (int i = 0; i < n; i += 2, at++) {
        /* to half the rate: 1/4, 1/2, 1/4 */
        float x = 0.25f * (li + in[i + 1]) + 0.5f * in[i];
        li = in[i + 1];
        in_z = in_b * x + in_a * in_z;
        E.pre[at & (EP_SIZE - 1)] = in_z;
        ge += de;
        gl += dl;
        float l = 0.0f, r = 0.0f;
        l = E.pre[(at - E.tap_l[0]) & (EP_SIZE - 1)] - E.pre[(at - E.tap_l[1]) & (EP_SIZE - 1)]
          + E.pre[(at - E.tap_l[2]) & (EP_SIZE - 1)] - E.pre[(at - E.tap_l[3]) & (EP_SIZE - 1)];
        r = E.pre[(at - E.tap_r[0]) & (EP_SIZE - 1)] + E.pre[(at - E.tap_r[1]) & (EP_SIZE - 1)]
          - E.pre[(at - E.tap_r[2]) & (EP_SIZE - 1)] - E.pre[(at - E.tap_r[3]) & (EP_SIZE - 1)];
        l *= ge;
        r *= ge;
        /* the late part's input: gained here, so a new place's strength does not touch the old one's end */
        float y = E.pre[(at - E.late_at) & (EP_SIZE - 1)] * gl;
        float z = E.ap1[(at - AP1_LEN) & 255], w = y - ap * z;
        E.ap1[at & 255] = w;
        y = z + ap * w;
        z = E.ap2[(at - AP2_LEN) & 511];
        w = y - ap * z;
        E.ap2[at & 511] = w;
        y = (z + ap * w) * 0.35355339f;                      /* 1 / sqrt(8) into each line */
        float s[EL_N];
        for (int k = 0; k < EL_N; k++) {
            float v = E.line[(at - (uint32_t)EL_LEN[k]) & (EL_SIZE - 1)][k];
            s[k] = E.lp[k] = E.g[k] * v + E.a[k] * E.lp[k];
        }
        l += s[0] - s[2] + s[4] - s[6];
        r += s[1] - s[3] + s[5] - s[7];
        float a0 = s[0] + s[1], a1 = s[0] - s[1], a2 = s[2] + s[3], a3 = s[2] - s[3];
        float a4 = s[4] + s[5], a5 = s[4] - s[5], a6 = s[6] + s[7], a7 = s[6] - s[7];
        float b0 = a0 + a2, b1 = a1 + a3, b2 = a0 - a2, b3 = a1 - a3;
        float b4 = a4 + a6, b5 = a5 + a7, b6 = a4 - a6, b7 = a5 - a7;
        float *q = E.line[at & (EL_SIZE - 1)];
        const float h = 0.35355339f;
        q[0] = y + h * (b0 + b4); q[1] = y + h * (b1 + b5); q[2] = y + h * (b2 + b6); q[3] = y + h * (b3 + b7);
        q[4] = y + h * (b0 - b4); q[5] = y + h * (b1 - b5); q[6] = y + h * (b2 - b6); q[7] = y + h * (b3 - b7);
        /* back to the output rate: the value between two, then the value */
        out[2 * i] += 0.5f * (ll + l);
        out[2 * i + 1] += 0.5f * (lr + r);
        out[2 * i + 2] += l;
        out[2 * i + 3] += r;
        ll = l;
        lr = r;
        l = fabsf(l) + fabsf(r);
        if (l > heard) heard = l;
    }
    E.at = at;
    E.in_z = in_z;
    E.last_in = li;
    E.last_l = ll;
    E.last_r = lr;
    E.early_now = E.early;
    E.late_now = E.late;
    /* nothing sent and nothing heard for longer than anything can hide in the lines: asleep, and empty */
    if (top >= 0.5f || heard >= 0.5f) E.quiet = 0;
    else if (++E.quiet * n > SND_RATE / 2) {
        E.awake = 0;
        E.in_z = E.last_in = E.last_l = E.last_r = 0.0f;
        memset(E.pre, 0, sizeof E.pre);
        memset(E.ap1, 0, sizeof E.ap1);
        memset(E.ap2, 0, sizeof E.ap2);
        memset(E.line, 0, sizeof E.line);
        memset(E.lp, 0, sizeof E.lp);
    }
}

#endif
