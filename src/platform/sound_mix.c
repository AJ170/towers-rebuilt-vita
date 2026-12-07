/* The platform's sound output: see sound_mix.h. */
#include "platform.h"
#include "sound_mix.h"

#include <ctype.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#endif

/* ---- Xbox ADPCM (IMA ADPCM, 36-byte blocks per channel, 65 samples) ---------------------- */

static const int IMA_STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73,
    80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494,
    544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499,
    2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const int IMA_IDX[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

/* one block (36 x ch bytes) -> 65 x ch interleaved samples */
static void adpcm_block(const uint8_t *b, int ch, int16_t *out)
{
    for (int c = 0; c < ch; c++) {
        int pred = (int16_t)(b[4 * c] | b[4 * c + 1] << 8), idx = b[4 * c + 2];
        if (idx > 88) idx = 88;
        out[c] = (int16_t)pred;
        int n = 1;
        for (int k = 0; k < 8; k++) {
            const uint8_t *q = b + 4 * ch + 4 * (k * ch + c);
            for (int j = 0; j < 4; j++)
                for (int h = 0; h < 2; h++) {
                    int nib = h ? q[j] >> 4 : q[j] & 15, st = IMA_STEP[idx], d = st >> 3;
                    if (nib & 1) d += st >> 2;
                    if (nib & 2) d += st >> 1;
                    if (nib & 4) d += st;
                    pred += nib & 8 ? -d : d;
                    pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred;
                    idx += IMA_IDX[nib & 7];
                    idx = idx < 0 ? 0 : idx > 88 ? 88 : idx;
                    out[n++ * ch + c] = (int16_t)pred;
                }
        }
    }
}

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* ---- the level's banks -------------------------------------------------------------------- */

typedef struct { int16_t *pcm; int frames, ch, rate, loop0, loopn; } Wave;
typedef struct { uint32_t off, len; int ch, rate; } StreamWave;
/* a cue: its name, its wave and how often that starts again after its end (-1: for ever) */
typedef struct { char name[40]; int wave, again; } StreamName;

static Wave *waves;
static int nwaves, nown;   /* nown: the bank's own, before the borrowed ones */
static StreamWave *swaves;
static int nswaves;
static StreamName *snames;
static int nsnames;
static char level_name[16];

/* ---- voices and streams --------------------------------------------------------------------- */

typedef struct {
    int on, paused, loop;
    const Wave *w;
    uint64_t pos, step;     /* 32.32 */
    float gl, gr, gs;       /* left, right, to the echo */
} Voice;

#define SBUF 8192   /* decoded frames buffered per stream */
typedef struct {
    int on, again, ended, eof;   /* again: starts left after this one, -1 for ever */
    PlatFile *f;
    StreamWave sw;
    uint32_t next;          /* the next block's byte offset in the wave */
    int16_t buf[SBUF * 2];
    int have, starved;      /* frames in buf; it ran out before the next came */
    uint64_t pos, step;     /* 32.32 frame position in buf */
    float gl, gr, gs;
} Stream;

static Voice V[SND_VOICES];
static Stream ST[SND_STREAMS];
static int muted, peak;
/* DirectSound's headroom: every 2D buffer and stream is played 600 (1/100 dB) quieter than its level says
 * (CDirectSoundBuffer's set-up, Xbox 0x12b1cd: 600 at +0x20, taken off the volume; neither the game nor
 * XACT changes it). The rest of the Xbox's room: see the limiter. */
#define VOICE_HEADROOM 0.50118723f
static PlatEcho echo_next;           /* set by the game, taken by the mixer */
static int echo_new;
static int16_t feed[SND_FEED_FRAMES * 2];
static int feed_rd, feed_n;          /* read position, frames waiting */
static float feed_gain = 1.0f;

/* Two locks. `lock`: the voices and streams the mixer reads, held for a block of 128 frames. `files_lock`: which
 * streams there are and their files, held while one is read; taken first when both are. Levels need only the first. */
#ifdef __vita__
/* a kernel mutex: the audio thread runs at a high priority, a spin lock could keep the game
   thread that holds it from ever running on the same core */
static SceKernelLwMutexWork mtx;
static int mtx_ready;
static void lock(void)
{
    if (!mtx_ready) { sceKernelCreateLwMutex(&mtx, "lotr_sound", 0, 0, NULL); mtx_ready = 1; }
    sceKernelLockLwMutex(&mtx, 1, NULL);
}
static void unlock(void) { sceKernelUnlockLwMutex(&mtx, 1); }
static SceKernelLwMutexWork files_mtx;
static int files_ready;
static void files_lock(void)
{
    if (!files_ready) { sceKernelCreateLwMutex(&files_mtx, "lotr_sound_files", 0, 0, NULL); files_ready = 1; }
    sceKernelLockLwMutex(&files_mtx, 1, NULL);
}
static void files_unlock(void) { sceKernelUnlockLwMutex(&files_mtx, 1); }
#else
static atomic_flag lock_flag = ATOMIC_FLAG_INIT;
static void lock(void) { while (atomic_flag_test_and_set_explicit(&lock_flag, memory_order_acquire)) {} }
static void unlock(void) { atomic_flag_clear_explicit(&lock_flag, memory_order_release); }
static atomic_flag files_flag = ATOMIC_FLAG_INIT;
static void files_lock(void) { while (atomic_flag_test_and_set_explicit(&files_flag, memory_order_acquire)) {} }
static void files_unlock(void) { atomic_flag_clear_explicit(&files_flag, memory_order_release); }
#endif

static uint64_t fixed(double x) { return (uint64_t)(x * 4294967296.0); }
static float gain(int32_t cb) { return cb <= -10000 ? 0.0f : powf(10.0f, (float)cb / 2000.0f); }

static void free_banks(void)
{
    for (int i = 0; i < nwaves; i++) free(waves[i].pcm);
    free(waves); free(swaves); free(snames);
    waves = NULL; swaves = NULL; snames = NULL;
    nwaves = nswaves = nsnames = 0;
}

/* an effects bank's file, checked: its wave count and where its data begins (the data offsets count from the data block at the
   end of the file); NULL = not one */
static uint8_t *bank_file(const char *lv, size_t *size, int *n, size_t *base)
{
    char p[96];
    snprintf(p, sizeof p, "xbox/SOUND/WB_%s.xwb", lv);
    uint8_t *d = (uint8_t *)plat_file_load(p, size);
    if (!d) return NULL;
    if (*size < 0x50 || memcmp(d, "WBND", 4) != 0 || rd32(d + 4) != 1) { plat_free(d); return NULL; }
    *n = (int)rd32(d + 12);
    if (*n <= 0 || 0x50 + (size_t)*n * 20 > *size) { plat_free(d); return NULL; }
    uint32_t end = 0;
    for (int i = 0; i < *n; i++) {
        const uint8_t *e = d + 0x50 + 20 * i;
        if (rd32(e + 4) + rd32(e + 8) > end) end = rd32(e + 4) + rd32(e + 8);
    }
    *base = *size - end;
    return d;
}

/* wave i of a bank's file, decoded */
static void bank_wave(const uint8_t *d, size_t size, size_t base, int i, Wave *w)
{
    const uint8_t *e = d + 0x50 + 20 * i;
    uint32_t fmt = rd32(e), off = rd32(e + 4), len = rd32(e + 8);
    int ch = (fmt >> 1) & 7, rate = (int)(fmt >> 4);
    if (!(fmt & 1) || ch < 1 || ch > 2 || base + off + len > size) return;
    int blocks = (int)(len / (36u * ch));
    w->pcm = (int16_t *)malloc((size_t)blocks * 65 * ch * sizeof(int16_t));
    if (!w->pcm) return;
    for (int b = 0; b < blocks; b++) adpcm_block(d + base + off + (size_t)b * 36 * ch, ch, w->pcm + (size_t)b * 65 * ch);
    w->frames = blocks * 65; w->ch = ch; w->rate = rate;
    /* the loop region, in bytes of ADPCM data (e.g. 0 / 17424 of 17460: all but the last block) */
    w->loop0 = (int)(rd32(e + 12) / (36u * ch)) * 65;
    w->loopn = (int)(rd32(e + 16) / (36u * ch)) * 65;
    if (w->loopn <= 0 || w->loop0 + w->loopn > w->frames) { w->loop0 = 0; w->loopn = w->frames; }
}

#define SND_BORROW 24   /* room after a bank's own waves for those taken from other banks (plat_sfx_borrow) */
static int load_effects(const char *lv)
{
    size_t size = 0, base = 0;
    int n = 0;
    uint8_t *d = bank_file(lv, &size, &n, &base);
    if (!d) return -1;
    waves = (Wave *)calloc((size_t)n + SND_BORROW, sizeof *waves);
    nwaves = waves ? n : 0;
    nown = nwaves;
    for (int i = 0; i < nwaves; i++) bank_wave(d, size, base, i, &waves[i]);
    plat_free(d);
    return 0;
}

/* Waves of another level's bank, added after the loaded bank's own (the extra heroes' voices): `index` their places in that bank,
   `longest` seconds kept of each (the rest faded out; 0 = all). wave[i] = the number plat_sfx_play takes, -1 = not there. The
   added waves go with the bank at the next plat_sound_level. Returns how many were added. */
int plat_sfx_borrow(const char *bank, const int *index, const float *longest, int count, int *wave)
{
    size_t size = 0, base = 0;
    int n = 0, got = 0;
    for (int i = 0; i < count; i++) wave[i] = -1;
    if (!waves) return 0;
    uint8_t *d = bank_file(bank, &size, &n, &base);
    if (!d) return 0;
    for (int i = 0; i < count; i++) {
        if (index[i] < 0 || index[i] >= n || nwaves >= nown + SND_BORROW) continue;
        Wave w;
        memset(&w, 0, sizeof w);
        bank_wave(d, size, base, index[i], &w);
        if (!w.pcm) continue;
        int keep = longest && longest[i] > 0.0f ? (int)(longest[i] * (float)w.rate) : w.frames;
        if (keep < w.frames) {
            int fade = w.rate / 10;                       /* a tenth of a second */
            if (fade > keep) fade = keep;
            for (int f = 0; f < fade; f++)
                for (int c = 0; c < w.ch; c++) {
                    int16_t *s = &w.pcm[(size_t)(keep - fade + f) * w.ch + c];
                    *s = (int16_t)((int)*s * (fade - f) / fade);
                }
            w.frames = keep;
        }
        w.loop0 = 0; w.loopn = w.frames;
        lock();                                           /* (the mixer reads nothing past nwaves; the place is free) */
        waves[nwaves] = w;
        wave[i] = nwaves++;
        unlock();
        got++;
    }
    plat_free(d);
    return got;
}

static int load_streams(const char *lv)
{
    char p[96];
    snprintf(p, sizeof p, "xbox/SOUND/S_WB_%s.xwb", lv);
    PlatFile *f = plat_file_open(p);
    if (!f) return -1;
    uint8_t h[0x40];
    if (plat_file_read(f, h, sizeof h) != sizeof h || memcmp(h, "WBND", 4) != 0 || rd32(h + 4) != 2) {
        plat_file_close(f);
        return -1;
    }
    uint32_t eo = rd32(h + 16), el = rd32(h + 20), d0 = rd32(h + 32);
    uint8_t *e = (uint8_t *)malloc(el);
    if (!e || plat_file_seek(f, (long)eo) != 0 || plat_file_read(f, e, el) != el) { free(e); plat_file_close(f); return -1; }
    plat_file_close(f);
    nswaves = (int)(el / 24);
    swaves = (StreamWave *)calloc((size_t)nswaves, sizeof *swaves);
    for (int i = 0; swaves && i < nswaves; i++) {
        uint32_t fmt = rd32(e + 24 * i + 4);
        swaves[i].off = d0 + rd32(e + 24 * i + 8);
        swaves[i].len = rd32(e + 24 * i + 12);
        swaves[i].ch = (fmt & 3) == 1 ? (int)((fmt >> 2) & 7) : 0;   /* 0: not ADPCM, not played */
        swaves[i].rate = (int)((fmt >> 5) & 0x3ffff);
    }
    free(e);
    /* the names: S_SB_<level>.xsb, "SDBK" (XACT's reading of it: Xbox 0x136540 Play, 0x139864, 0x13879d).
       Sounds counted at +0x1a, cues at +0x1c. Cues at 0x30, 16 bytes {u16 flags, u16 SOUND, u32 name
       offset, i32 variations (none: -1), u32}; the sounds after them, 20 bytes: u32 what it plays, ..., flags
       at +0xb. Flag 8: the first word is the wave, played once. Without: it is the offset of a track {u8
       1, u24 the event's offset}, the event {u32 time, u8 4, u8, u16 times to start again (0xffff: for
       ever), u16 wave, u16 bank}. Most cues' sound has its wave's number, which hid the step in between. */
    snprintf(p, sizeof p, "xbox/SOUND/S_SB_%s.xsb", lv);
    size_t size = 0;
    uint8_t *x = (uint8_t *)plat_file_load(p, &size);
    if (!x) return 0;
    if (size >= 0x30 && memcmp(x, "SDBK", 4) == 0) {
        int n = rd16(x + 0x1c), ns = rd16(x + 0x1a);
        size_t so = 0x30 + (size_t)n * 16;
        if (so + (size_t)ns * 20 <= size) {
            snames = (StreamName *)calloc((size_t)n, sizeof *snames);
            for (int i = 0; snames && i < n; i++) {
                const uint8_t *c = x + 0x30 + 16 * i;
                uint32_t no = rd32(c + 4);
                int snd = rd16(c + 2), wave = -1, again = 0;
                if (snd < ns) {
                    const uint8_t *q = x + so + 20 * snd;
                    uint32_t v = rd32(q);
                    if (q[0xb] & 8) wave = (int)v;
                    else if (v + 4 <= size) {
                        uint32_t ev = rd32(x + v) >> 8;
                        if (ev + 12 <= size) {
                            wave = rd16(x + ev + 8);
                            again = rd16(x + ev + 6) == 0xffff ? -1 : rd16(x + ev + 6);
                        }
                    }
                }
                if (no >= size) no = (uint32_t)size;   /* (no name: only its place counts) */
                int k = 0;
                for (const uint8_t *s = x + no; s < x + size && *s && k < 39; s++)
                    if (*s != ' ') snames[nsnames].name[k++] = (char)toupper(*s);   /* "01WEALT2 _AMBIENT" */
                snames[nsnames].name[k] = 0;
                snames[nsnames].wave = wave;
                snames[nsnames].again = again;
                nsnames++;
            }
        }
    }
    plat_free(x);
    return 0;
}

#ifdef __vita__
static int files_main(SceSize args, void *argp);
static int audio_port = -1;
static SceUID audio_thread = -1;

static int audio_main(SceSize args, void *argp)
{
    (void)args; (void)argp;
    plat_watch_me("sound mixer");
    static int16_t buf[2][1024 * 2];
    int k = 0;
    for (;;) {
        snd_mix(buf[k], 1024);
        sceAudioOutOutput(audio_port, buf[k]);   /* waits for the previous buffer */
        k ^= 1;
    }
    return 0;
}

static void audio_start(void)
{
    if (audio_port >= 0) return;
    audio_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, 1024, SND_RATE, SCE_AUDIO_OUT_MODE_STEREO);
    if (audio_port < 0) { plat_log(PLAT_LOG_ERROR, "sound: sceAudioOutOpenPort 0x%x", audio_port); return; }
    audio_thread = sceKernelCreateThread("lotr_audio", audio_main, 0x100000F0, 0x10000, 0, 0x40000 /* core 2: not the game's */, NULL);
    if (audio_thread >= 0) sceKernelStartThread(audio_thread, 0, NULL);
    /* the streams' reader: on the same core, mostly asleep or waiting for the card */
    SceUID t = sceKernelCreateThread("lotr_sound_files", files_main, 0x100000F8, 0x10000, 0, 0x40000, NULL);
    if (t >= 0) sceKernelStartThread(t, 0, NULL);
    else plat_log(PLAT_LOG_ERROR, "sound: no thread for the streams 0x%x", t);
}
#endif

int plat_sound_level(const char *lv)
{
    char up[16];
    int i = 0;
    for (; lv && lv[i] && i < 15; i++) up[i] = (char)toupper((unsigned char)lv[i]);
    up[i] = 0;
    files_lock();
    lock();
    for (int k = 0; k < SND_VOICES; k++) V[k].on = 0;
    for (int k = 0; k < SND_STREAMS; k++) {
        if (ST[k].f) plat_file_close(ST[k].f);
        memset(&ST[k], 0, sizeof ST[k]);
    }
    unlock();
    files_unlock();
    free_banks();
    snprintf(level_name, sizeof level_name, "%s", up);
    int r = load_effects(up);
    load_streams(up);
    plat_log(PLAT_LOG_INFO, "sound %s: %d effect waves, %d stream waves (%d names)", up, nwaves, nswaves, nsnames);
#ifdef __vita__
    audio_start();
#endif
    return r;
}

void snd_output_start(void)
{
#ifdef __vita__
    audio_start();
#endif
}

int snd_feed_room(void) { lock(); int r = SND_FEED_FRAMES - feed_n; unlock(); return r; }

int snd_feed_push(const int16_t *pcm, int frames)
{
    lock();
    if (frames > SND_FEED_FRAMES - feed_n) frames = SND_FEED_FRAMES - feed_n;
    int wr = (feed_rd + feed_n) % SND_FEED_FRAMES;
    for (int i = 0; i < frames; i++) {
        feed[2 * wr] = pcm[2 * i];
        feed[2 * wr + 1] = pcm[2 * i + 1];
        if (++wr == SND_FEED_FRAMES) wr = 0;
    }
    feed_n += frames;
    unlock();
    return frames;
}

void snd_feed_reset(void) { lock(); feed_rd = 0; feed_n = 0; unlock(); }
void snd_feed_level(int32_t cb) { lock(); feed_gain = gain(cb); unlock(); }

void plat_sound_mute(int m) { muted = m; }

void snd_bank_info(int *w, int *s, int *n) { *w = nwaves; *s = nswaves; *n = nsnames; }

static SndStats stats = { .low_gain = 1.0f };
SndStats snd_stats(int reset) { SndStats s = stats; if (reset) stats = (SndStats){ .low_gain = 1.0f }; return s; }

int snd_peak(void) { int p = peak; peak = 0; return p; }

int snd_wave_pcm(int wave, const int16_t **pcm, int *frames, int *ch, int *rate)
{
    if (wave < 0 || wave >= nwaves || !waves[wave].pcm) return -1;
    *pcm = waves[wave].pcm; *frames = waves[wave].frames; *ch = waves[wave].ch; *rate = waves[wave].rate;
    return 0;
}

/* ---- the game's calls ---------------------------------------------------------------------- */

void plat_sfx_play(int voice, int wave, const int32_t level[5], float pitch, int loop)
{
    if (voice < 0 || voice >= SND_VOICES) return;
    lock();
    Voice *v = &V[voice];
    v->on = 0;
    if (wave >= 0 && wave < nwaves && waves[wave].pcm) {
        v->w = &waves[wave];
        v->pos = 0;
        v->step = fixed((double)v->w->rate * pow(2.0, pitch) / SND_RATE);
        v->gl = gain(level[0]);
        v->gr = gain(level[1]);
        v->gs = gain(level[4]);
        v->loop = loop;
        v->paused = 0;
        v->on = 1;
    }
    unlock();
}

void plat_sfx_set_level(int voice, const int32_t level[5])
{
    if (voice < 0 || voice >= SND_VOICES) return;
    float l = gain(level[0]), r = gain(level[1]), s = gain(level[4]);
    lock();
    V[voice].gl = l;
    V[voice].gr = r;
    V[voice].gs = s;
    unlock();
}

void plat_sfx_stop(int voice)
{
    if (voice < 0 || voice >= SND_VOICES) return;
    lock(); V[voice].on = 0; unlock();
}

int plat_sfx_status(int voice)
{
    if (voice < 0 || voice >= SND_VOICES || !V[voice].on) return 0;
    return V[voice].loop ? 4 : 1;
}

void plat_sfx_pause(int voice, int paused)
{
    if (voice < 0 || voice >= SND_VOICES) return;
    lock(); V[voice].paused = paused; unlock();
}

static char language[8];
void plat_stream_language(const char *prefix) { snprintf(language, sizeof language, "%s", prefix ? prefix : ""); }

int plat_stream_play(const char *name)
{
    if (!name) return -1;
    char key[40];
    int k = 0;
    for (const char *s = name; *s && k < 39; s++)
        if (*s != ' ') key[k++] = (char)toupper((unsigned char)*s);
    key[k] = 0;
    /* six names are not looked up but have a fixed place in the bank, whatever the level (0xea990, table 0x1d7d78) */
    static const struct { const char *name; int cue; } PLACE[6] = {
        { "17T1BASE", 0 }, { "17T1BASE_AMBIENT", 1 }, { "14F2_SFX", 90 }, { "14F2_SFX_AMBIENT", 41 },
        { "13AMALT6", 9 }, { "13AMALT6_AMBIENT", 10 },
    };
    int cue = -1;
    for (int i = 0; i < nsnames && cue < 0 && language[0]; i++)
        if (!strncmp(snames[i].name, language, strlen(language)) && !strcmp(snames[i].name + strlen(language), key)) cue = i;
    for (int i = 0; i < 6 && cue < 0; i++) if (!strcmp(PLACE[i].name, key)) cue = PLACE[i].cue;
    for (int i = 0; i < nsnames && cue < 0; i++) if (!strcmp(snames[i].name, key)) cue = i;
    if (cue < 0 || cue >= nsnames) return -1;       /* not in the bank: silent on the Xbox too */
    int wave = snames[cue].wave;
    if (wave < 0 || wave >= nswaves || !swaves[wave].ch) {
        plat_log(PLAT_LOG_WARN, "sound: stream [%s] has no wave", name);
        return -1;
    }
    char p[96];
    snprintf(p, sizeof p, "xbox/SOUND/S_WB_%s.xwb", level_name);
    PlatFile *f = plat_file_open(p);
    if (!f) { plat_log(PLAT_LOG_WARN, "sound: stream [%s]: %s does not open", name, p); return -1; }
    files_lock();
    lock();
    int h = -1;
    for (int i = 0; i < SND_STREAMS && h < 0; i++) if (!ST[i].on) h = i;
    for (int i = 0; i < SND_STREAMS && h < 0; i++) if (ST[i].ended) h = i;   /* played out, never stopped by the game */
    if (h < 0) { unlock(); files_unlock(); plat_file_close(f); plat_log(PLAT_LOG_WARN, "sound: stream [%s]: %d play already", name, SND_STREAMS); return -1; }
    Stream *s = &ST[h];
    if (s->f) plat_file_close(s->f);
    memset(s, 0, sizeof *s);
    s->f = f;
    s->sw = swaves[wave];
    s->again = snames[cue].again;
    s->step = fixed((double)s->sw.rate / SND_RATE);
    s->gl = s->gr = 1.0f;
    s->on = 1;
    unlock();
    files_unlock();
    if (getenv("LOTR_SOUND_LOG")) plat_log(PLAT_LOG_INFO, "SOUND stream %s [%s] (%d, cue %d, wave %d, %d Hz x %d, %.1f s, again %d)", name, snames[cue].name, h, cue, wave, s->sw.rate, s->sw.ch, (double)s->sw.len / (36.0 * s->sw.ch) * 65.0 / s->sw.rate, s->again);
    return h;
}

void plat_stream_stop(int h)
{
    if (h < 0 || h >= SND_STREAMS) return;
    if (getenv("LOTR_SOUND_LOG") && ST[h].on) plat_log(PLAT_LOG_INFO, "SOUND stream %d stopped", h);
    lock();
    ST[h].on = 0;                       /* (silent at once, whatever is being read) */
    unlock();
    files_lock();
    if (!ST[h].on && ST[h].f) { plat_file_close(ST[h].f); ST[h].f = NULL; }
    files_unlock();
}

void plat_stream_set_level(int h, const int32_t level[5])
{
    if (h < 0 || h >= SND_STREAMS) return;
    float l = gain(level[0]), r = gain(level[1]), s = gain(level[4]);
    lock(); ST[h].gl = l; ST[h].gr = r; ST[h].gs = s; unlock();
}

void plat_sound_echo(const PlatEcho *e) { lock(); echo_next = *e; echo_new = 1; unlock(); }

int plat_stream_playing(int h) { return h >= 0 && h < SND_STREAMS && ST[h].on && !ST[h].ended; }

#include "sound_echo.h"

/* ---- mixing (the audio thread / the caller of snd_mix) ------------------------------------------ */

/* One read of a stream's file (64 ADPCM blocks, 4160 frames) decoded and put at the end of its buffer, if there is room
 * for it. Read and decoded without the mixer's lock: a read from the Vita's memory card takes 6 ms and now and then 27,
 * longer than the output's buffer lasts. files_lock keeps the stream and its file there meanwhile. */
static int stream_fill(Stream *s)
{
    uint32_t bsz = 36u * (uint32_t)s->sw.ch;
    lock();
    int left = s->have - (int)(s->pos >> 32);
    unlock();
    if (s->eof || left + 65 * 64 > SBUF) return 0;
    if (s->next + bsz > s->sw.len) {
        if (!s->again || s->sw.len < bsz) { s->eof = 1; return 0; }   /* the wave's end */
        if (s->again > 0) s->again--;
        s->next = 0;
    }
    static uint8_t raw[36 * 2 * 64];
    static int16_t pcm[65 * 64 * 2];
    int16_t tmp[65 * 2];
    int ch = s->sw.ch;
    uint32_t nb = (s->sw.len - s->next) / bsz;
    if (nb > 64) nb = 64;
    uint64_t t0 = plat_ticks_us();
    int ok = plat_file_seek(s->f, (long)(s->sw.off + s->next)) == 0 && plat_file_read(s->f, raw, nb * bsz) == nb * bsz;
    t0 = plat_ticks_us() - t0;
    stats.read_us += t0;
    stats.reads++;
    if (t0 > stats.read_worst) stats.read_worst = t0;
    if (!ok) { s->eof = 1; return 0; }
    for (uint32_t b = 0; b < nb; b++) {
        adpcm_block(raw + b * bsz, ch, tmp);
        for (int i = 0; i < 65; i++) {
            pcm[(b * 65 + (uint32_t)i) * 2] = tmp[i * ch];
            pcm[(b * 65 + (uint32_t)i) * 2 + 1] = tmp[i * ch + (ch > 1)];
        }
    }
    s->next += nb * bsz;
    lock();
    int at = (int)(s->pos >> 32);
    if (at > s->have) at = s->have;
    if (at > 0) {   /* keep the frames not yet played, at the start */
        memmove(s->buf, s->buf + (size_t)at * 2, (size_t)(s->have - at) * 2 * sizeof(int16_t));
        s->have -= at;
        s->pos -= (uint64_t)at << 32;
    }
    memcpy(s->buf + (size_t)s->have * 2, pcm, (size_t)nb * 65 * 2 * sizeof(int16_t));
    s->have += (int)nb * 65;
    unlock();
    return 1;
}

/* every stream that has room for a read (a full buffer lasts 0.18 s). The Vita has a thread for it; elsewhere the mixer
 * calls it before each block, so a run without a sound device is the same every time. The lock is let go between two
 * streams: the game may want to start or stop one. */
static void streams_fill(void)
{
    for (int k = 0; k < SND_STREAMS; k++) {
        files_lock();
        if (ST[k].on && !ST[k].ended && ST[k].f) stream_fill(&ST[k]);
        files_unlock();
    }
}

#ifdef __vita__
static int files_main(SceSize args, void *argp)
{
    (void)args; (void)argp;
    plat_watch_me("sound files");
    for (;;) {
        streams_fill();
        sceKernelDelayThread(5000);
    }
    return 0;
}
#endif

#define MIX_CHUNK 128   /* frames mixed under one lock (the game waits for it) */

/* positions are 32.32 fixed point: whole frames above, the part between two below */
#define POS_FRAC(pos) ((float)(int32_t)((uint32_t)(pos) >> 1) * 4.656612873077393e-10f)

static void mix_voice(Voice *v, float *acc, float *send, int n)
{
    const Wave *w = v->w;
    const int16_t *pcm = w->pcm;
    uint64_t pos = v->pos, step = v->step, loopn = (uint64_t)w->loopn << 32, loop0 = (uint64_t)w->loop0 << 32;
    uint64_t wrap = v->loop ? loop0 + loopn : UINT64_MAX;
    int ch = w->ch, last = w->frames - 1, loop = v->loop;
    float gl = v->gl, gr = v->gr, gs = v->gs;
    for (int i = 0; i < n; i++) {
        int p = (int)(pos >> 32);
        if (p >= last) {
            if (!loop || last < 1) { v->on = 0; break; }
            pos = pos - loopn < loop0 || pos < loopn ? loop0 : pos - loopn;
            p = (int)(pos >> 32);
            if (p >= last) { v->on = 0; break; }
        }
        float t = POS_FRAC(pos);
        const int16_t *a = pcm + (size_t)p * ch;
        float l = a[0] + (a[ch] - a[0]) * t;
        if (ch == 1) {
            acc[2 * i] += l * gl;
            acc[2 * i + 1] += l * gr;
            send[i] += l * gs;
        } else {
            float r = a[1] + (a[3] - a[1]) * t;
            acc[2 * i] += l * gl;
            acc[2 * i + 1] += r * gr;
            send[i] += (l + r) * 0.5f * gs;
        }
        pos += step;
        if (pos >= wrap) pos -= loopn;
    }
    v->pos = pos;
}

static void mix_stream(Stream *s, float *acc, float *send, int n)
{
    uint64_t pos = s->pos, step = s->step;
    float gl = s->gl, gr = s->gr, gs = s->gs * 0.5f;
    for (int i = 0; i < n; i++) {
        if ((int)(pos >> 32) + 2 > s->have) {
            if (s->eof) s->ended = 1;      /* played to the end */
            else if (s->have && !s->starved) { s->starved = 1; stats.late++; }   /* (the file was too slow; have 0: just started) */
            break;
        }
        s->starved = 0;
        float t = POS_FRAC(pos);
        const int16_t *a = s->buf + (size_t)(pos >> 32) * 2;
        float l = a[0] + (a[2] - a[0]) * t, r = a[1] + (a[3] - a[1]) * t;
        acc[2 * i] += l * gl;
        acc[2 * i + 1] += r * gr;
        send[i] += (l + r) * gs;
        pos += step;
    }
    s->pos = pos;
}

/* The limiter. The Xbox takes 6 dB off every voice (VOICE_HEADROOM) and another 6 dB off each of its
 * mix bins, so a sum up to twice full scale cannot clip there. 16 bits have no such room: here the sum
 * is let through as it is up to LIMIT, and turned down when it would go over. It looks one block
 * (2.7 ms) ahead: a block is held until the next one is mixed, and its gain runs in a straight line
 * between two values that both fit the blocks on either side - so nothing ever clips, and there is no step.
 * It comes back by 1.5 % of what is missing a block (two thirds of it in 0.2 s): too slow to flutter, too
 * quick for the music to be heard sinking behind a blow. */
#define LIMIT 32000.0f
#define RELEASE 0.015f

static struct { float block[MIX_CHUNK * 2]; float fits, gain; } L = { .fits = 1.0f, .gain = 1.0f };

static void limit_out(const float *acc, int16_t *out)
{
    float top = 0.0f;
    uint32_t over = 0;
    for (int i = 0; i < 2 * MIX_CHUNK; i++) {
        float a = fabsf(acc[i]);
        if (a > top) top = a;
        over += a > 32767.0f / VOICE_HEADROOM;
    }
    stats.over += over;
    top *= VOICE_HEADROOM;
    float fits = top > LIMIT ? LIMIT / top : 1.0f;
    float g0 = L.gain, g1 = g0 + (1.0f - g0) * RELEASE;
    if (g1 > 0.9999f) g1 = 1.0f;
    if (g1 > L.fits) g1 = L.fits;
    if (g1 > fits) g1 = fits;
    if (g1 < stats.low_gain) stats.low_gain = g1;
    float g = g0 * VOICE_HEADROOM, d = (g1 - g0) * VOICE_HEADROOM / MIX_CHUNK;
    int m = 0;
    for (int i = 0; i < MIX_CHUNK; i++) {
        g += d;
        int l = (int)(L.block[2 * i] * g), r = (int)(L.block[2 * i + 1] * g);
        if (l > 32767 || l < -32768 || r > 32767 || r < -32768) {   /* (cannot happen) */
            stats.clipped++;
            l = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
            r = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
        }
        int al = l < 0 ? -l : l, ar = r < 0 ? -r : r;
        if (al > m) m = al;
        if (ar > m) m = ar;
        out[2 * i] = (int16_t)l;
        out[2 * i + 1] = (int16_t)r;
    }
    if (m > peak) peak = m;
    if (muted) memset(out, 0, MIX_CHUNK * 4);
    L.gain = g1;
    L.fits = fits;
    memcpy(L.block, acc, sizeof L.block);
}

/* one block: the voices, the streams and the feed, then (without the lock) the echo and the limiter */
static void mix_block(int16_t *out)
{
#ifndef __vita__
    streams_fill();
#endif
    static float acc[MIX_CHUNK * 2], send[MIX_CHUNK];
    int n = MIX_CHUNK;
    memset(acc, 0, sizeof acc);
    memset(send, 0, sizeof send);
    lock();
    for (int k = 0; k < SND_VOICES; k++) if (V[k].on && !V[k].paused) mix_voice(&V[k], acc, send, n);
    for (int k = 0; k < SND_STREAMS; k++) if (ST[k].on && !ST[k].ended) mix_stream(&ST[k], acc, send, n);
    for (int i = 0; i < n && feed_n > 0; i++, feed_n--) {   /* the feed (a video's sound) */
        acc[2 * i] += feed[2 * feed_rd] * feed_gain;
        acc[2 * i + 1] += feed[2 * feed_rd + 1] * feed_gain;
        if (++feed_rd == SND_FEED_FRAMES) feed_rd = 0;
    }
    int set = echo_new;
    PlatEcho e = echo_next;
    echo_new = 0;
    unlock();
    if (set) echo_set(&e);
    echo_run(send, acc, n);
    limit_out(acc, out);
}

/* tests: the last seconds of what was put out, kept and written to a file when asked for (what the player hears) */
static int16_t *rec;
static uint32_t rec_len, rec_at;
void snd_record(int seconds)
{
    if (rec || seconds <= 0) return;
    rec_len = (uint32_t)seconds * SND_RATE;
    rec = (int16_t *)calloc(rec_len, 4);
}
int snd_record_save(const char *path)
{
    FILE *f = rec ? fopen(path, "wb") : NULL;
    if (!f) return -1;
    uint32_t at = rec_at, data = rec_len * 4, h[11] = { 0x46464952, 36 + data, 0x45564157, 0x20746d66, 16, 1 | 2 << 16, SND_RATE, SND_RATE * 4, 4 | 16 << 16, 0x61746164, data };
    fwrite(h, 4, 11, f);
    for (uint32_t i = 0; i < rec_len;) {
        uint32_t k = (at + i) % rec_len, n = rec_len - k < rec_len - i ? rec_len - k : rec_len - i;
        fwrite(rec + 2 * (size_t)k, 4, n, f);
        i += n;
    }
    fclose(f);
    return 0;
}

static void mix(int16_t *out, int frames);
void snd_mix(int16_t *out, int frames)
{
    mix(out, frames);
    for (int i = 0; rec && i < frames; i++) {
        memcpy(rec + 2 * (size_t)rec_at, out + 2 * i, 4);
        if (++rec_at == rec_len) rec_at = 0;
    }
}

static void mix(int16_t *out, int frames)
{
    static int16_t rest[MIX_CHUNK * 2];   /* of a block that did not fit the last call's buffer */
    static int rest_n;
    uint64_t t0 = plat_ticks_us();
    stats.frames += (uint64_t)frames;
    while (frames > 0) {
        if (!rest_n && frames >= MIX_CHUNK) {
            mix_block(out);
            out += 2 * MIX_CHUNK;
            frames -= MIX_CHUNK;
            continue;
        }
        if (!rest_n) { mix_block(rest); rest_n = MIX_CHUNK; }
        int n = frames < rest_n ? frames : rest_n;
        memcpy(out, rest + 2 * (MIX_CHUNK - rest_n), (size_t)n * 4);
        rest_n -= n;
        out += 2 * n;
        frames -= n;
    }
    t0 = plat_ticks_us() - t0;
    stats.us += t0;
    if (t0 > stats.us_worst) stats.us_worst = t0;
}
