/* Checks the port's own parts of the sound output (not a comparison with the Xbox, whose effect processor
 * and headroom are not ported): the echo (src/platform/sound_echo.h) against the numbers of each of the
 * game's ten presets, and what the echo costs.
 *
 *   echo_check <path to the Xbox Default.xbe>
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "sound_mix.h"
#include "sound_echo.h"
#include "world/sound.h"

#define SECS 14
static float in[128], out[256], l[SND_RATE * SECS], r[SND_RATE * SECS];

static int bad;
static void check(int ok, const char *what) { if (!ok) { printf("FAIL %s\n", what); bad++; } }

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: echo_check <Default.xbe>\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    size_t len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *x = malloc(len);
    if (!x || fread(x, 1, len, f) != len) { printf("read failed\n"); return 2; }
    fclose(f);
    check(sound_load_echoes_xbe(x, len), "the ten presets read");
    for (int p = 0; p < SND_ECHOES; p++) {
        const PlatEcho *e = &sound_echoes[p];
        memset(&E, 0, sizeof E);
        echo_set(e);
        /* a second of noise without highs (under 300 Hz): its own power, then what comes back */
        uint32_t seed = 1;
        double sent = 0, back = 0, right = 0, lr = 0, most = 0;
        int n = SND_RATE * SECS / 128, first = -1;
        float low = 0.0f, low2 = 0.0f;
        for (int b = 0; b < n; b++) {
            for (int i = 0; i < 128; i++) {
                seed = seed * 1664525u + 1013904223u;
                low += 0.04f * ((b < 375 ? (float)((int32_t)seed >> 16) : 0.0f) - low);
                low2 += 0.04f * (low - low2);
                float s = b < 375 ? low2 : 0.0f;
                in[i] = s;
                sent += (double)s * s;
            }
            memset(out, 0, sizeof out);
            echo_run(in, out, 128);
            for (int i = 0; i < 128; i++) {
                int k = b * 128 + i;
                l[k] = out[2 * i];
                r[k] = out[2 * i + 1];
                back += (double)l[k] * l[k] + (double)r[k] * r[k];
                right += (double)r[k] * r[k];
                lr += (double)l[k] * r[k];
                if (fabsf(l[k]) > most) most = fabsf(l[k]);
                if (first < 0 && (l[k] != 0.0f || r[k] != 0.0f)) first = k;
            }
        }
        if (!E.on) { printf("%d: none\n", p); check(back == 0, "no echo: nothing comes back"); continue; }
        /* the time to -60 dB from the fall between -5 and -25 dB (Schroeder's sum from the end) */
        double sum = 0, left = 0;
        memmove(l, l + SND_RATE, sizeof l - SND_RATE * sizeof *l);   /* (from the noise's end) */
        memmove(r, r + SND_RATE, sizeof r - SND_RATE * sizeof *r);
        memset(l + SND_RATE * (SECS - 1), 0, SND_RATE * sizeof *l);
        memset(r + SND_RATE * (SECS - 1), 0, SND_RATE * sizeof *r);
        int t5 = -1, t25 = -1;
        for (int k = 0; k < SND_RATE * SECS; k++) sum += (double)l[k] * l[k] + (double)r[k] * r[k];
        left = sum;
        for (int k = 0; k < SND_RATE * SECS && t25 < 0; k++) {
            left -= (double)l[k] * l[k] + (double)r[k] * r[k];
            if (t5 < 0 && left < sum * 0.3162) t5 = k;
            if (left < sum * 0.003162) t25 = k;
        }
        double rt = 3.0 * (t25 - t5) / SND_RATE;
        double want = pow(10, e->room / 1000.0) * (pow(10, e->reflections / 1000.0) + pow(10, e->reverb / 1000.0));
        printf("%d: room %5d hf %5d, %5.2f s (highs x %.2f), reflections %5d after %2.0f ms, reverb %5d after %2.0f ms"
               " | first back after %4.1f ms, %.2f s to -60 dB, %5.1f dB (by the numbers %5.1f), right / all %.2f, "
               "left-right correlation %5.2f\n", p, e->room, e->room_hf, e->decay, e->decay_hf_ratio, e->reflections,
               e->reflections_delay * 1e3, e->reverb, e->reverb_delay * 1e3, 1e3 * first / SND_RATE, rt,
               10 * log10(back / sent), 10 * log10(want), right / back, lr / sqrt((back - right) * right));
        check(right / back > 0.35 && right / back < 0.65, "the same on both sides");
        check(rt < e->decay * 1.15 + 0.1 && rt > e->decay * e->decay_hf_ratio * 0.5, "the time it takes to die away");
        /* (a room that swallows the highs, -4000 and less at 5 kHz, takes most of 300 Hz too with a filter of one step: those
           are quieter than the plain numbers) */
        double off = 10 * log10(back / sent) - 10 * log10(want);
        check(off < 1.0 && (off > -3.0 || e->room_hf <= -4000), "as loud as the preset says (3 dB)");
        check(!E.awake || e->decay > 5, "asleep in the end");
    }
    /* the cost: every place, always awake */
    echo_set(&sound_echoes[5]);
    for (int i = 0; i < 128; i++) in[i] = (float)(i * 7919 % 2000 - 1000);
    uint64_t t0 = plat_ticks_us();
    for (int b = 0; b < SND_RATE * 100 / 128; b++) { echo_run(in, out, 128); out[0] *= 1e-3f; memset(out, 0, sizeof out); }
    printf("cost: %.3f %% of one core of this machine\n", (double)(plat_ticks_us() - t0) / 1e6);
    printf("echo_check: %d failed\n", bad);
    free(x);
    return bad != 0;
}
