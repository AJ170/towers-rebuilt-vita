/* The level music - see music.h. Not checked against the Xbox: read from its code only.
 *
 * Two decks: [0] the level music, [1] cinematic streams and streamed one-shots (speech).
 *
 * Arithmetic follows the Xbox's order (x87 in double, a float wherever it stores one), but no
 * bit-for-bit comparison has been made here.
 */
#include "music.h"
#include "sound.h"
#include "object.h"
#include "platform.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef double D;

Music music;
MusicOut music_out = { plat_stream_play, plat_stream_stop, plat_stream_set_level, plat_stream_playing };

static int same(const char *a, const char *b) { return strcmp(a, b) == 0; }

static void copy_name(char dst[64], const char *src)    /* (names are cut at 63) */
{
    int i = 0;
    for (; src[i] && i < 63; i++) dst[i] = src[i];
    dst[i] = 0;
}

/* "<name>_<part>" */
static void name_part(char dst[64], const char *name, int part)
{
    char t[96];
    char tmp[64];
    copy_name(tmp, name);
    snprintf(t, sizeof t, "%s_%d", tmp, part);
    copy_name(dst, t);
}

static void upper(char *s)                                    /* _strupr 0x107e70 */
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 'a' + 'A');
}

/* ---- the timing table --------------------------------------------------------------------- */

static int xbe_off(const uint8_t *x, size_t len, uint32_t va, uint32_t need)
{
    uint32_t base, n, sh;
    memcpy(&base, x + 0x104, 4);
    memcpy(&n, x + 0x11c, 4);
    memcpy(&sh, x + 0x120, 4);
    for (uint32_t i = 0; i < n; i++) {
        size_t h = (size_t)(sh - base) + 56u * i;
        if (h + 20 > len) return -1;
        uint32_t sva, svs, sra, srs;
        memcpy(&sva, x + h + 4, 4);
        memcpy(&svs, x + h + 8, 4);
        memcpy(&sra, x + h + 12, 4);
        memcpy(&srs, x + h + 16, 4);
        if (va >= sva && va - sva + need <= srs && va - sva < svs) {
            size_t o = (size_t)sra + (va - sva);
            return o + need <= len ? (int)o : -1;
        }
    }
    return -1;
}

static int xbe_u32(const uint8_t *x, size_t len, uint32_t va, uint32_t *v)
{
    int o = xbe_off(x, len, va, 4);
    if (o < 0) return 0;
    memcpy(v, x + o, 4);
    return 1;
}

int music_load_timing_xbe(const uint8_t *x, size_t len)
{
    if (!x || len < 0x200 || memcmp(x, "XBEH", 4) != 0) return 0;
    music.ntiming = 0;
    for (uint32_t i = 0; i < 61; i++) {                       /* 0x1d7c80 .. 0x1d7d74 */
        uint32_t e, f[6];
        if (!xbe_u32(x, len, 0x1d7c80u + 4 * i, &e)) return 0;
        for (uint32_t k = 0; k < 6; k++)
            if (!xbe_u32(x, len, e + 4 * k, &f[k])) return 0;
        SndTiming *t = &music.timing[music.ntiming];
        memset(t, 0, sizeof *t);
        int no = xbe_off(x, len, f[1], 1);
        if (no < 0) return 0;
        {
            int k = 0;
            for (; k < 63 && (size_t)no + (size_t)k < len && x[no + k]; k++) t->name[k] = (char)x[no + k];
            t->name[k] = 0;
        }
        /* ClSound::initialize takes the start off the length and the cue times */
        uint32_t start = f[0];
        t->length = (int32_t)(start <= f[2] ? f[2] - start : f[2]);
        t->count = (int32_t)(f[3] > 64 ? 64 : f[3]);
        for (int32_t k = 0; k < t->count; k++) {
            uint32_t tv = 0, fv = 0;
            if (!xbe_u32(x, len, f[4] + 4u * (uint32_t)k, &tv)) return 0;
            if (f[5] && !xbe_u32(x, len, f[5] + 4u * (uint32_t)k, &fv)) return 0;
            t->times[k] = (int32_t)(start <= tv ? tv - start : tv);
            t->fades[k] = (int32_t)fv;
        }
        music.ntiming++;
    }
    return 1;
}


/* 0xe9f60 / 0xea000 */
static void find_timing(SndSide *s)
{
    for (int i = 0; i < music.ntiming; i++)
        if (same(music.timing[i].name, s->base)) {
            const SndTiming *t = &music.timing[i];
            s->timing = t;
            s->length = t->length;
            s->cue = 0;
            s->left = t->count > 0 ? t->times[0] : 0;
            return;
        }
}

/* ---- starting and stopping ------------------------------------------------------------------- */

static void stop_handle(int32_t *h, uint8_t *off)                 /* 0xebc60 .. 0xebd80 */
{
    if (*off) return;
    if (*h >= 0 && *h < MUSIC_WAITS) music_out.stop(*h);
    *h = -1;
    *off = 1;
}

static void stream_name(char out[80], const char *name, int ambient, int looped)
{
    char n[64];
    copy_name(n, name);
    snprintf(out, 80, "%s%s", n, ambient ? (looped ? "_AMBIENT_L" : "_AMBIENT") : (looped ? "_L" : ""));
}

/* 0xebf10: the ambience, then the music. Before the streaming bank is loaded the play waits
 * (0xeb450) and is started by 0xec940. The Xbox's handles are the cues' numbers in the bank, so the
 * side already has them then; here it gets stand-ins that the start replaces. A name the bank does not
 * have plays nothing (the Xbox says so only in its debug output). */
static void start_side(SndDeck *d, SndSide *s)
{
    s->music = s->ambient = -1;
    if (s->type == 2 && music.vo_playing) return;     /* one voice-over at a time */
    if (!music.bank_ready) {
        if (music.nwaiting < 4) {
            copy_name(music.waiting[music.nwaiting].name, s->name);
            music.waiting[music.nwaiting].looped = s->looped;
            music.waiting[music.nwaiting].ambient = s->has_level;
            s->music = MUSIC_WAITS + 2 * music.nwaiting;
            if (s->has_level) s->ambient = s->music + 1;
            music.nwaiting++;
        }
        return;
    }
    char nm[80];
    if (s->has_level) {
        stream_name(nm, s->name, 1, s->looped);
        s->ambient = music_out.play(nm);
    }
    stream_name(nm, s->name, 0, s->looped);
    s->music = music_out.play(nm);
    if (s->music < 0) return;
    if (s->type == 2) {                               /* the voice-over now playing */
        music.vo_playing = 1;
        music.vo_handle = s->music;
        music.vo_deck = d;
    }
}

static void levels(SndDeck *d);

static void clear_timing(SndSide *s)
{
    s->timing = NULL;
    s->length = s->cue = s->left = s->pos = 0;
    s->queued = 0;
    s->queued_name[0] = 0;
    s->queued_looped = 0;
}

static void start(SndDeck *d, SndSide *s)                         /* 0xedaa0 / 0xedba0 */
{
    levels(d);
    start_side(d, s);
    clear_timing(s);
    find_timing(s);
    if (s->music != -1) s->music_off = 0;
    if (s->ambient != -1) s->ambient_off = 0;
    levels(d);   /* (the Xbox's levels belong to the cues' categories and hold before they start) */
}

static void set_cur(SndDeck *d, const char *name, int bank, int looped, int type)   /* 0xebb30 / 0xeb7b0 */
{
    char n[64];
    copy_name(n, name);
    upper(n);
    d->cur.bank = (uint8_t)bank;
    d->cur.looped = (uint8_t)looped;
    d->cur.positional = 0;
    d->cur.type = type;
    d->cur.volume = 1.0f;
    d->next.volume = 0.0f;
    d->cur.has_level = (uint8_t)(type != 2 && type != 4);
    copy_name(d->cur.name, n);
    copy_name(d->cur.base, n);
}

static void reset_next(SndSide *n)
{
    n->music = n->ambient = -1;
    n->fading = 0;
    n->music_off = n->ambient_off = 1;
    n->bank = n->looped = n->positional = 0;
    n->type = 5;
    n->target = 0.0f;
    n->fade_ms = 0;
    n->rate = 0.0f;
    clear_timing(n);
    n->has_level = 0;
    n->name[0] = 0;
}

static void play(SndDeck *d, const char *name, int bank, int looped, int type, int fade_ms);

static void promote(SndDeck *d)                                           /* 0xeb8b0 */
{
    float vol = d->next.volume;
    d->cur = d->next;
    d->cur.volume = vol;
    d->promote = 0;
    reset_next(&d->next);
    if (d->pending) {
        d->pending = 0;
        char nm[64];
        copy_name(nm, d->pending_name);
        int b = d->pending_bank, l = d->pending_looped, t = d->pending_type, f = d->pending_fade;
        d->pending_name[0] = 0;
        d->pending_bank = d->pending_looped = 0;
        d->pending_type = 5;
        d->pending_fade = 0;
        play(d, nm, b, l, t, f);
    }
}

static void strip_part(char *s, const char *suffix)
{
    char *p = strstr(s, suffix);
    if (p) *p = 0;
}

/* 0xee310 */
static void play(SndDeck *d, const char *name, int bank, int looped, int type, int fade_ms)
{
    char n[64];
    copy_name(n, name);
    upper(n);
    if (d->cur.music_off && d->cur.ambient_off) {     /* nothing plays: start at full volume */
        if (same(n, d->next.name)) {
            promote(d);
            stop_handle(&d->cur.music, &d->cur.music_off);
            stop_handle(&d->cur.ambient, &d->cur.ambient_off);
        }
        d->cur.target = 1.0f;
        d->cur.fade_ms = 250;
        d->cur.rate = 4.0f;
        d->cur.fading = 1;
        d->promote = 0;
        d->cur.part = 0;
        set_cur(d, n, bank, looped, type);
        start(d, &d->cur);
        return;
    }
    if (d->next.music_off && d->next.ambient_off) {   /* crossfade into it */
        SndSide *x = &d->next;
        char nm[64];
        copy_name(nm, n);
        copy_name(x->base, n);
        strip_part(x->base, "_1");
        strip_part(x->base, "_2");
        if (same(nm, d->cur.name)) {                    /* the same stream: its next part */
            name_part(nm, nm, d->cur.part + 1);
            x->part = d->cur.part + 1;
        } else {
            x->part = 0;
        }
        x->has_level = (uint8_t)(type != 2 && type != 4);
        copy_name(x->name, nm);
        x->volume = 0.0f;
        x->target = 1.0f;
        x->fade_ms = 250;
        x->rate = 4.0f;
        d->cur.target = 0.0f;
        d->cur.fade_ms = fade_ms < 1 ? 100 : fade_ms;
        d->cur.rate = (float)((D)1000.0f / (D)(float)d->cur.fade_ms);
        x->looped = (uint8_t)looped;
        d->cur.fading = 1;
        x->fading = 1;
        d->promote = 1;
        x->positional = 0;
        x->bank = (uint8_t)bank;
        x->type = type;
        d->cur.queued = 0;
        d->cur.timing = NULL;
        start(d, x);
        return;
    }
    /* both sides busy: wait; the fades hurry up */
    if (same(n, d->cur.name))
        name_part(d->pending_name, n, d->cur.part + 1);
    else if (same(n, d->next.name))
        name_part(d->pending_name, n, d->next.part + 1);
    else
        copy_name(d->pending_name, n);
    d->pending_bank = (uint8_t)bank;
    d->pending_type = type;
    d->pending_fade = fade_ms;
    d->pending_looped = (uint8_t)looped;
    d->pending = 1;
    if (d->next.fade_ms > 250) { d->next.fade_ms = 250; d->next.rate = 4.0f; }
    if (d->cur.fade_ms > 250) { d->cur.fade_ms = 250; d->cur.rate = 4.0f; }
    d->cur.fading = 1;
    d->next.fading = 1;
}

/* 0xee8b0: change at the current stream's next cue point (at once if it has no timing) */
static void play_at_cue(SndDeck *d, const char *name, int looped)
{
    char n[64];
    copy_name(n, name);
    upper(n);
    if (same(n, d->cur.name)) {
        copy_name(d->next.base, n);
        name_part(n, n, d->cur.part + 1);
        d->next.part = d->cur.part + 1;
    } else {
        d->next.part = 0;
    }
    if (!d->cur.timing) {
        copy_name(d->cur.base, d->next.base);
        play(d, n, 1, d->next.queued_looped, 0, 250);
        return;
    }
    d->cur.queued = 1;
    copy_name(d->cur.queued_name, n);
    d->cur.queued_looped = (uint8_t)looped;
}

/* 0xebde0: everything on the deck stops; a waiting script object is told */
static void stop_deck(SndDeck *d)
{
    stop_handle(&d->cur.music, &d->cur.music_off);
    stop_handle(&d->cur.ambient, &d->cur.ambient_off);
    stop_handle(&d->next.music, &d->next.music_off);
    stop_handle(&d->next.ambient, &d->next.ambient_off);
    if (d->notify) {
        msg_trigger(d->notify, d->notify_param);
        d->notify = NULL;
        d->notify_param = 0;
    }
    d->cur.name[0] = 0;
}

/* ---- per frame -------------------------------------------------------------------------------- */

static void fade(SndDeck *d, SndSide *s, int is_cur)
{
    if (!s->fading) return;
    float df = (float)((D)s->target - s->volume);
    float ad = df < 0.0f ? -df : df;
    if (ad > 0.005f) {
        D step = (D)sound.dt * s->rate;
        if ((D)ad < step) step = ad;
        if (df < 0.0f) step = -step;
        s->volume = (float)(step + s->volume);
    } else {
        s->fading = 0;
        if (is_cur && d->promote) {
            stop_handle(&s->music, &s->music_off);
            stop_handle(&s->ambient, &s->ambient_off);
            promote(d);
        }
    }
}

static int32_t mb(float v)
{
    if (!((D)v > (D)1e-5f)) return -6400;
    return (int32_t)(int64_t)(0.30102999566398119521 * log2((D)v) * (D)sound.mb_per_decade);
}

/* 0xeb280: a streaming-bank stream's level, 1/100 dB less the stream cut */
static int32_t stream_level(float v)
{
    int32_t l = mb(v);
    if (l > 0) l = 0;
    l += 0x8c - music.stream_cut;
    return l < -10000 ? -10000 : l;
}

static void set_level1(int32_t h, int32_t l)
{
    int32_t lv[5] = { l, l, l, l, -10000 };
    music_out.set_level(h, lv);
}

/* 0xea250: a one-shot's own sound source: the speakers and the echo */
static void set_source_levels(int32_t h, int32_t lv[5])
{
    for (int i = 0; i < 4; i++) lv[i] = lv[i] > 0 ? 0 : lv[i] < -10000 ? -10000 : lv[i];
    sound_echo_send(lv);
    music_out.set_level(h, lv);
}

static void side_levels(SndSide *s, float vol)
{
    Sound *so = &sound;
    s->level_music = (float)((D)music.track[0] * vol * so->master * so->music);
    s->level_ambient = (float)((D)music.track[1] * vol * so->ingame * so->sfx * so->master);
    if (!s->has_level) return;
    if (s->music >= 0 && !s->music_off) set_level1(s->music, stream_level(s->level_music));
    if (s->ambient >= 0 && !s->ambient_off) set_level1(s->ambient, stream_level(s->level_ambient));
}

/* the voice-over cut: a voice stream is 650 - 150 = 500 (1/100 dB) quieter */
static int32_t vo_cut(int32_t l)
{
    l = l - music.voice_cut + 0x96;
    return l < -10000 ? -10000 : l;
}

/* 0xecb90 (and the end of 0xed960). From the streaming bank: each stream its level; otherwise
 * (one-shots) the deck's one sound source: flat (the deck's volume x its group's) or placed (3D:
 * the group's volume through calc3dParams and the speaker levels) */
static void levels(SndDeck *d)
{
    Sound *so = &sound;
    int type = d->cur.type;
    float group = 1.0f;
    switch (type) {
    case 0: group = (float)((D)so->master * so->music); break;
    case 1: group = (float)((D)so->ingame * so->sfx * so->master); break;
    case 2: group = (float)((D)so->voices * so->master); break;
    case 3: group = so->master; break;
    default: break;
    }
    if (d->cur.positional) {
        if (d->cur.bank) goto bank;
        float g, px, py;
        int32_t lv[5];
        sound_calc3d(d->pos, group, d->dropoff, &g, &px, &py);
        sound_levels(g, px, py, 0, lv);
        if (type == 2) for (int i = 0; i < 4; i++) lv[i] = vo_cut(lv[i]);
        if (d->cur.music >= 0 && !d->cur.music_off) set_source_levels(d->cur.music, lv);
        return;
    }
    if (!d->cur.bank) {
        float v = so->output_mode == 0 ? (float)((D)0.667f * d->cur.volume) : d->cur.volume;
        int32_t l = mb((float)((D)v * group));
        if (type == 2) l = vo_cut(l);
        int32_t lv[5] = { l, l, l, l };
        if (d->cur.music >= 0 && !d->cur.music_off) set_source_levels(d->cur.music, lv);
        return;
    }
bank:
    /* (the port's: a cinematic's stream, speech and its sounds in one, goes by the voices' volume too; the Xbox leaves it at full) */
    if (type == 4 && so->voices != 1.0f && d->cur.music >= 0 && d->cur.music < MUSIC_WAITS && !d->cur.music_off) set_level1(d->cur.music, mb(so->voices));
    side_levels(&d->cur, d->cur.volume);
    side_levels(&d->next, d->next.volume);
}

/* 0xeeac0 / 0xeea00 */
static void cue_timer(SndDeck *d, SndSide *s, int is_cur, int32_t ms)
{
    const SndTiming *t = s->timing;
    if (!t) return;
    uint32_t pos = (uint32_t)s->pos + (uint32_t)ms;
    if (s->length) pos %= (uint32_t)s->length;
    s->pos = (int32_t)pos;
    s->left -= ms;
    if (s->left >= 1) return;
    if (s->queued) {
        char n[64];
        copy_name(n, s->queued_name);
        int l = s->queued_looped, f = t->fades[s->cue];
        if (is_cur) clear_timing(s);                         /* 0xea180 */
        play(d, n, 1, l, 0, f);
        return;
    }
    if (t->count <= 0) return;
    s->cue = (int32_t)((uint32_t)(s->cue + 1) % (uint32_t)t->count);
    uint32_t at = (uint32_t)t->times[s->cue];
    s->left = (int32_t)(pos < at ? at - pos : at - pos + (uint32_t)s->length);
}

/* the track volumes' fades (0xea0a0) */
static void track_fade(int k)
{
    D diff = (D)music.track_target[k] - music.track[k];
    float df = (float)diff;
    float ad = (float)(diff < 0.0 ? -diff : diff);
    if (!((D)ad > (D)0.005f)) return;
    D step = (D)sound.dt * music.track_rate[k];
    if (step > (D)ad) step = ad;
    if (df < 0.0f) step = -step;
    music.track[k] = (float)(step + music.track[k]);
}

void music_tick(int32_t ms)
{
    track_fade(0);
    track_fade(1);
    for (int k = 0; k < 2; k++) {
        SndDeck *d = &music.deck[k];
        cue_timer(d, &d->cur, 1, ms);
        cue_timer(d, &d->next, 0, ms);
        fade(d, &d->cur, 1);
        fade(d, &d->next, 0);
        levels(d);
    }
}

/* XACT's "cue stopped" notifications (in ClSound::tick) */
void music_check_ended(void)
{
    if (music.vo_playing && !music_out.playing(music.vo_handle)) {   /* the voice-over is over */
        SndDeck *d = music.vo_deck;
        music.vo_playing = 0;
        music.vo_handle = -1;
        d->cur.music_off = 1;
        if (d->notify) {
            msg_trigger(d->notify, d->notify_param);
            d->notify = NULL;
            d->notify_param = 0;
        }
        stop_handle(&d->cur.ambient, &d->cur.ambient_off);
        stop_handle(&d->next.music, &d->next.music_off);
        stop_handle(&d->next.ambient, &d->next.ambient_off);
        return;
    }
    for (int k = 0; k < 2; k++) {
        SndDeck *d = &music.deck[k];
        SndSide *s[2] = { &d->cur, &d->next };
        for (int i = 0; i < 2; i++) {
            if (!s[i]->music_off && s[i]->music >= 0 && s[i]->music < MUSIC_WAITS && !music_out.playing(s[i]->music)) {
                s[i]->music_off = 1;
                if (d->notify) {             /* the cue's notification object (+0xec / +0xf0) */
                    msg_trigger(d->notify, d->notify_param);
                    d->notify = NULL;
                    d->notify_param = 0;
                }
            }
            if (!s[i]->ambient_off && s[i]->ambient >= 0 && s[i]->ambient < MUSIC_WAITS && !music_out.playing(s[i]->ambient)) s[i]->ambient_off = 1;
        }
    }
}

/* ---- ClGameSound ---------------------------------------------------------------------------- */

static int strip_spaces(const char *in, char out[128])
{
    int n = 0;
    for (; *in; in++) {
        if (*in == ' ' || *in == '\t') continue;
        out[n++] = *in;
        if (n > 127) return 0;
    }
    out[n] = 0;
    return 1;
}

static void tracks_to_full(void)                              /* 0xea210 / 0xea230 (0.75, 1) */
{
    music.track_target[0] = 1.0f;
    music.track_rate[0] = 0.75f;
    music.track_target[1] = 1.0f;
    music.track_rate[1] = 0.75f;
}

void music_play(const char *name, int type, int looped, int fade_ms)   /* 0xc31c0 */
{
    char n[128];
    SndDeck *d = &music.deck[0];
    if (sound.game_off || !strip_spaces(name, n)) return;
    if (type == 1) play(d, n, 1, looped, 0, fade_ms);
    else if (type == 2) play_at_cue(d, n, looped);
    else if (type == 4) {
        tracks_to_full();
        play(d, n, 1, looped, 0, fade_ms);
    }
}

void music_play_death(void)                                               /* 0xc38a0 */
{
    if (!sound.game_off) {
        tracks_to_full();
        play(&music.deck[0], "EYE", 1, 1, 0, 500);
    }
    sound.game_off = 1;
}

void music_end(void)                                                      /* 0xc3030 */
{
    for (int k = 0; k < 2; k++) stop_deck(&music.deck[k]);
    music.vo_playing = 0;
}

/* playStreamingOneshot 0xc3ac0: a sound streamed from the bank on the second deck, flat
 * (0xebb30) or at a place (0xebbb0: its own sound source, the volume by distance) */
void music_oneshot(const char *name, const float pos[4], float dropoff, int voice, Obj *notify,
                   int32_t notify_param)
{
    SndDeck *d = &music.deck[1];
    if (music.oneshot_blocked || sound.disabled || sound.game_off) return;
    int type = voice ? 2 : 1;
    if (!pos) {
        set_cur(d, name, 1, 0, type);
    } else {
        set_cur(d, name, 0, 0, type);
        d->cur.positional = 1;
        memcpy(d->pos, pos, sizeof d->pos);
        d->dropoff = dropoff;
    }
    d->notify = notify;                                               /* 0xedcb0 */
    d->notify_param = notify_param;
    start(d, &d->cur);
}

void music_stop_speech(void)
{
    stop_deck(&music.deck[1]);
    music.vo_playing = 0;
    music.vo_handle = -1;
}

int music_oneshot_playing(void) { return music.vo_playing; }             /* 0xc3b50 */

/* loadBardStream 0xc3b60 / playBardStream 0xc3560: a cinematic's stream, named first, started
 * when the cinematic starts */
void music_bard_load(const char *name)
{
    if (!music.oneshot_blocked) set_cur(&music.deck[1], name, 1, 0, 4);
}

void music_bard_play(void)
{
    if (!music.oneshot_blocked) start(&music.deck[1], &music.deck[1].cur);
}

/* 0xea3d0: mode 0 = at rate 1, mode 1 = at the given rate */
static void track_volume(int track, float volume, float rate, int mode)
{
    float r = mode == 0 ? 1.0f : rate;
    if (mode != 0 && mode != 1) return;
    if (track == 3 || track == 0) { music.track_target[0] = volume; music.track_rate[0] = r; }
    if (track == 3 || track == 1) { music.track_target[1] = volume; music.track_rate[1] = r; }
}

void music_set_track_volume(int track, float volume, float rate)          /* 0xc3930 */
{
    if (!music.bank_ready) {                       /* kept until the bank is there (0xeb390) */
        if (music.nqueue < 32) {
            music.queue[music.nqueue].volume = volume;
            music.queue[music.nqueue].rate = rate;
            music.queue[music.nqueue].mode = 1;
            music.queue[music.nqueue].track = track;
            music.nqueue++;
        }
        return;
    }
    track_volume(track, volume, rate, 1);
}

void music_bank_ready(int ready)                                          /* 0xec940 */
{
    music.bank_ready = (uint8_t)(ready != 0);
    if (!ready) return;
    for (int i = 0; i < music.nqueue; i++)
        track_volume(music.queue[i].track, music.queue[i].volume, music.queue[i].rate, music.queue[i].mode);
    music.nqueue = 0;
    for (int i = 0; i < music.nwaiting; i++)       /* the plays that waited */
        for (int amb = music.waiting[i].ambient; amb >= 0; amb--) {
            int32_t wait = MUSIC_WAITS + 2 * i + amb, *h[8];
            char nm[80];
            int n = 0;
            for (int k = 0; k < 2; k++) {
                SndSide *sd[2] = { &music.deck[k].cur, &music.deck[k].next };
                for (int j = 0; j < 2; j++) if ((amb ? sd[j]->ambient : sd[j]->music) == wait) h[n++] = amb ? &sd[j]->ambient : &sd[j]->music;
            }
            if (!n) continue;                      /* (stopped while it waited: the Xbox would start it for good) */
            stream_name(nm, music.waiting[i].name, amb, music.waiting[i].looped);
            int r = music_out.play(nm);
            for (int k = 0; k < n; k++) *h[k] = r;
        }
    music.nwaiting = 0;
    for (int k = 0; k < 2; k++) levels(&music.deck[k]);
}

void music_init(void)
{
    /* everything but the timing table (read from the disc once) */
    memset(&music.deck, 0, sizeof music.deck);
    music.bank_ready = 0;
    music.nqueue = music.nwaiting = 0;
    music.vo_playing = 0;
    music.vo_handle = -1;
    music.vo_deck = NULL;
    music.oneshot_blocked = 0;
    for (int k = 0; k < 2; k++) {
        SndDeck *d = &music.deck[k];
        reset_next(&d->cur);
        reset_next(&d->next);
        d->pending_type = 5;
    }
    for (int k = 0; k < 2; k++) music.track[k] = music.track_target[k] = music.track_rate[k] = 1.0f;
    music.stream_cut = 0x212;
    music.voice_cut = 0x28a;
}

/* ---- the echo presets (SetDfx) ------------------------------------------------------------------ */

int sound_load_echoes_xbe(const uint8_t *x, size_t len)
{
    if (!x || len < 0x200 || memcmp(x, "XBEH", 4) != 0) return 0;
    for (uint32_t i = 0; i < SND_ECHOES; i++) {
        uint32_t which, at;                        /* 0x1d7da8: the game's ten of DirectSound's 26 presets */
        if (!xbe_u32(x, len, 0x1d7da8u + 4 * i, &which) || which > 25) return 0;
        if (!xbe_u32(x, len, 0x1d7dd0u + 4 * which, &at)) return 0;
        int o = xbe_off(x, len, at, 48);           /* an I3DL2 listener: PlatEcho's twelve values in this order */
        if (o < 0) return 0;
        memcpy(&sound_echoes[i], x + o, sizeof sound_echoes[i]);
    }
    return 1;
}
