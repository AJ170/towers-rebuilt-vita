/* sound_view: the platform sound output (sound_mix.c) on the PC, without a sound device -
 * the mix goes to a WAV file (so automated runs make no noise).
 *
 *   sound_view <disc folder (holds xbox/SOUND)> <level, e.g. 01WEAT1> <out.wav> [options]
 *     --sfx <wave> <at s> [pitch]   play effect wave n at time s (more than once allowed)
 *     --loop <wave> <at s> <stop s> a looping effect, stopped at a time
 *     --stream <name> <at s>        play a stream (music / ambience) by its name
 *     --level <cB>                  the effects' level (1/100 dB, default 0)
 *     --seconds <s>                 length of the mix (default 8)
 *     --dump <wave> <out.wav>       also write effect wave n as decoded (mono / stereo, its rate)
 */
#include "platform.h"
#include "sound_mix.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void wav_header(FILE *f, int rate, int ch, uint32_t frames)
{
    uint32_t data = frames * (uint32_t)ch * 2, v;
    fwrite("RIFF", 1, 4, f); v = 36 + data; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f);
    uint16_t fmt = 1, c = (uint16_t)ch, ba = (uint16_t)(ch * 2), bits = 16;
    fwrite(&fmt, 2, 1, f); fwrite(&c, 2, 1, f); v = (uint32_t)rate; fwrite(&v, 4, 1, f);
    v = (uint32_t)rate * ch * 2; fwrite(&v, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

typedef struct { int kind, wave; float at, stop, pitch; const char *name; int handle, done; } Ev;

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: sound_view <disc> <level> <out.wav> [--sfx w t] [--stream name t] ...\n"); return 2; }
    plat_set_data_root(argv[1]);
    if (plat_sound_level(argv[2]) != 0) { fprintf(stderr, "no sound bank for %s\n", argv[2]); return 1; }
    int nw, ns, nn;
    snd_bank_info(&nw, &ns, &nn);
    printf("level %s: %d effect waves, %d stream waves, %d stream names\n", argv[2], nw, ns, nn);
    Ev ev[64];
    int nev = 0;
    float seconds = 8;
    int32_t lv = 0;
    for (int i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "--sfx") && i + 2 < argc && nev < 64) {
            ev[nev] = (Ev){ 0, atoi(argv[i + 1]), strtof(argv[i + 2], NULL), 0, 0, NULL, -1, 0 };
            if (i + 3 < argc && argv[i + 3][0] != '-') { ev[nev].pitch = strtof(argv[i + 3], NULL); i++; }
            nev++; i += 2;
        } else if (!strcmp(argv[i], "--loop") && i + 3 < argc && nev < 64) {
            ev[nev++] = (Ev){ 1, atoi(argv[i + 1]), strtof(argv[i + 2], NULL), strtof(argv[i + 3], NULL), 0, NULL, -1, 0 };
            i += 3;
        } else if (!strcmp(argv[i], "--stream") && i + 2 < argc && nev < 64) {
            ev[nev++] = (Ev){ 2, -1, strtof(argv[i + 2], NULL), 0, 0, argv[i + 1], -1, 0 };
            i += 2;
        } else if (!strcmp(argv[i], "--level") && i + 1 < argc) lv = (int32_t)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = strtof(argv[++i], NULL);
        else if (!strcmp(argv[i], "--dump") && i + 2 < argc) {   /* the decoded wave alone, at its rate */
            const int16_t *pcm;
            int fr, ch, rate;
            if (snd_wave_pcm(atoi(argv[i + 1]), &pcm, &fr, &ch, &rate) == 0) {
                FILE *d = fopen(argv[i + 2], "wb");
                if (d) { wav_header(d, rate, ch, (uint32_t)fr); fwrite(pcm, 2 * (size_t)ch, (size_t)fr, d); fclose(d); }
                printf("wave %s: %d frames, %d channel(s), %d Hz -> %s\n", argv[i + 1], fr, ch, rate, argv[i + 2]);
            }
            i += 2;
        }
    }
    FILE *f = fopen(argv[3], "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", argv[3]); return 1; }
    uint32_t total = (uint32_t)(seconds * SND_RATE), done = 0;
    wav_header(f, SND_RATE, 2, total);
    int16_t buf[480 * 2];
    int voice = 0, peak = 0;
    const int32_t level[5] = { lv, lv, lv, lv, -10000 };
    while (done < total) {
        float t = (float)done / SND_RATE;
        for (int e = 0; e < nev; e++) {
            Ev *E = &ev[e];
            if (!E->done && t >= E->at) {
                E->done = 1;
                if (E->kind == 2) {
                    E->handle = plat_stream_play(E->name);
                    printf("%.2f s: stream %s -> handle %d\n", t, E->name, E->handle);
                    if (E->handle >= 0) plat_stream_set_level(E->handle, level);
                } else {
                    E->handle = voice;
                    plat_sfx_play(voice, E->wave, level, E->pitch, E->kind == 1);
                    printf("%.2f s: wave %d on voice %d (status %d)\n", t, E->wave, voice, plat_sfx_status(voice));
                    voice = (voice + 1) % SND_VOICES;
                }
            }
            if (E->kind == 1 && E->done == 1 && t >= E->stop) { plat_sfx_stop(E->handle); E->done = 2; }
        }
        uint32_t n = total - done < 480 ? total - done : 480;
        snd_mix(buf, (int)n);
        int p = snd_peak();
        if (p > peak) peak = p;
        fwrite(buf, 4, n, f);
        done += n;
    }
    fclose(f);
    printf("wrote %s: %.1f s, peak %d of 32767\n", argv[3], seconds, peak);
    for (int e = 0; e < nev; e++)
        if (ev[e].kind == 2 && ev[e].handle >= 0)
            printf("stream %s still playing at the end: %d\n", ev[e].name, plat_stream_playing(ev[e].handle));
    return 0;
}
