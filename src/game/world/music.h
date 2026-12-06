/* The level music: ClSound's music deck (Xbox ClSoundXbox multistream 0, allocStream'd into
 * ClGameSound 0x43bcf8; 0x4d4 bytes at 0x6b2d60). A deck holds the stream that plays ("cur")
 * and the one fading in over it ("next"), each a music cue <name>[_L] and its ambience
 * <name>_AMBIENT[_L] from the level's streaming wave bank, plus one request waiting for both to
 * be free. Streams change either at once (a crossfade: the old one fades out over the asked
 * time, the new one in over 250 ms) or at the old one's next cue point (the stream timing
 * table: each of 61 streams' length, cue times and the crossfade to use at each cue). Asking
 * for the stream that already plays moves to its next part ("<name>_<n>").
 *
 * NOT checked against the Xbox (the Xbox side needs a real XACT engine, which the test harness
 * cannot run): ported from reading Xbox 0xee310 (play), 0xee8b0 (play at the next cue), 0xeb8b0
 * (next -> cur), 0xebb30 / 0xeb7b0, 0xedaa0 / 0xedba0 / 0xebf10 (start), 0xebc60-0xebde0
 * (stop), 0xeeac0 / 0xeea00 (cue timers), 0xed960 / 0xecb90 (fades and levels), 0xeb280 (a
 * stream's level), 0xea0a0 / 0xea3d0 / 0xc3930 (track volumes), 0xe9f60 / 0xea000 (timing
 * lookup), 0xeded0 (the timing table's fix-up), 0xec940 (the bank is ready), ClGameSound
 * playStream 0xc31c0, playDeathStream 0xc38a0, endStreams 0xc3030. The PS2 has the same in
 * ClMStream / ClSound::tick (SPU streams, its timing in STRMHDRS.HDL).
 *
 * The second deck (ClGameSound 0x43bcfc, "spBardStream") holds cinematic streams
 * (loadBardStream 0xc3b60 / playBardStream 0xc3560) and streamed one-shots (playStreamingOneshot
 * 0xc3ac0: flat 0xebb30 or placed 0xebbb0, their own sound source whose level is the group volume
 * through calc3dParams; speech (type 2) one at a time and 5 dB quieter (Voice Over mB Cut 650 - 150);
 * a script object can be told when it ends, 0xedcb0 / 0xc7100). Plays asked for before the bank
 * is loaded wait and are started by 0xec940 without being kept track of (0xeb450).
 *
 * Not ported: XACT's per-category volume (here each stream gets its own level), pausing
 * streams on a fade to pause, the FMV streams (Bink plays its own sound).
 */
#ifndef LOTR_MUSIC_H
#define LOTR_MUSIC_H

#include <stddef.h>
#include <stdint.h>

/* one stream's timing (Xbox 0x1d7c80: 61 pointers to {start, name, length, count, times, fades}) */
typedef struct {
    char name[64];
    int32_t length;                /* ms (after the start offset is taken off) */
    int32_t count;
    int32_t times[64];             /* cue points, ms */
    int32_t fades[64];             /* the crossfade at each cue, ms */
} SndTiming;

typedef struct {
    char name[64];                 /* cur +0x04 / next +0x146 (what plays; may end "_<n>") */
    char base[64];                 /* +0x3f8 / +0x438: the name its timing is looked up by */
    int32_t type;                  /* +0x48 / +0x18c (ClGameSound passes 0; 5 = none) */
    uint8_t bank;                  /* +0x64 / +0x187: from the streaming bank (always 1 here) */
    uint8_t looped;                /* +0x65 / +0x188: the "_L" forms */
    uint8_t positional;            /* +0x66 / +0x186: a placed one-shot (its own sound source) */
    int32_t music, ambient;        /* +0x104 / +0x108 (next +0x13c / +0x140): plat handles, -1 */
    uint8_t music_off, ambient_off;/* +0x10c / +0x10d (+0x144 / +0x145): not playing */
    uint8_t fading;                /* +0x10e / +0x10f */
    int32_t fade_ms;               /* +0x114 / +0x118 */
    float volume, target, rate;    /* +0x11c +0x124 +0x12c (+0x120 +0x128 +0x130); rate per s */
    uint8_t has_level;             /* its level is set (type not 2 / 4) */
    int32_t pos, left, length, cue;/* +0x194 +0x19c +0x1a4 +0x1ac (next +0x198 ...): ms */
    const SndTiming *timing;       /* +0x1b4 / +0x1b8 */
    uint8_t queued;                /* +0x3dc / +0x3dd: a stream waits for the next cue */
    char queued_name[64];          /* +0x1c4 / +0x2d4 */
    uint8_t queued_looped;         /* +0x2c8 / +0x3d8 */
    int32_t part;                  /* +0x3f0 / +0x3f4: which "_<n>" part plays */
    float level_music, level_ambient;   /* +0x478 / +0x47c (+0x480 / +0x484) */
} SndSide;

#define MUSIC_WAITS 0x10000

typedef struct Obj Obj;

typedef struct SndDeck {
    SndSide cur, next;
    float pos[4];                  /* +0xac: a placed one-shot's position */
    float dropoff;                 /* +0xbc */
    Obj *notify;                   /* +0xec: told (Trigger) when the stream ends */
    int32_t notify_param;          /* +0xf0 */
    uint8_t promote;               /* +0x110: next becomes cur once the fades are done */
    uint8_t pending;               /* +0x488: a request waiting for both sides to be free */
    char pending_name[64];         /* +0x489 */
    uint8_t pending_bank, pending_looped;  /* +0x4c9 / +0x4ca */
    int32_t pending_type, pending_fade;    /* +0x4cc / +0x4d0 */
} SndDeck;

typedef struct {
    SndDeck deck[2];               /* [0] music (0x43bcf8), [1] cinematics / one-shots (0x43bcfc) */
    uint8_t vo_playing;            /* ClSound + 0x2e98: a voice-over (type 2) plays */
    int32_t vo_handle;             /* + 0x2e9c */
    SndDeck *vo_deck;              /* + 0x2ea0 */
    struct { char name[64]; uint8_t looped, ambient; } waiting[4];   /* + 0x2ea4: plays before the bank
                                      (their handles until it is there: MUSIC_WAITS + 2 x which, + 1 the ambience) */
    int nwaiting;                  /* + 0x32e4 */
    uint8_t oneshot_blocked;       /* ClGameSound 0x43bd5c (no one-shots; never set here) */
    int32_t voice_cut;             /* 0x6b2d24: "SOUND/Voice Over mB Cut", 650 */
    SndTiming timing[64];
    int ntiming;
    uint8_t bank_ready;            /* ClSound + 0x32e8 (0xec940: the streaming bank is loaded) */
    struct { float volume, rate; int32_t mode, track; } queue[32];   /* + 0x32ec, count + 0x34ec */
    int nqueue;
    float track[2], track_target[2], track_rate[2];   /* 0x1d7e7c/80, 84/88, 8c/90: music, ambience */
    int32_t stream_cut;            /* 0x6b2d20: "SOUND/Stream mB Cut", 530 */
} Music;

extern Music music;

/* the platform side (default: the plat_stream_* functions; tests may replace them) */
typedef struct {
    int (*play)(const char *name);             /* a handle >= 0, -1 = no such stream */
    void (*stop)(int handle);
    void (*set_level)(int handle, const int32_t level[5]);
    int (*playing)(int handle);
} MusicOut;
extern MusicOut music_out;

void music_init(void);
/* the Xbox's stream timing table, read from the user's own Default.xbe (0 if it is not one) */
int music_load_timing_xbe(const uint8_t *xbe, size_t len);
void music_bank_ready(int ready);  /* 0xec940 (applies the queued track volumes) / 0xec... unload */

/* ClGameSound::playStream 0xc31c0: type 1 = now (crossfade over fade_ms), 2 = at the current
 * stream's next cue, 4 = now with both tracks fading to full at 0.75 / s. Spaces in the name
 * are dropped. looped: the "_L" forms. */
void music_play(const char *name, int type, int looped, int fade_ms);
void music_play_death(void);       /* playDeathStream 0xc38a0: "EYE"; the game's sounds stop */
void music_end(void);              /* endStreams 0xc3030 */
/* setTrackVolume 0xc3930: track 0 music, 1 ambience, 3 both; fades at rate / s */
void music_set_track_volume(int track, float volume, float rate);

/* playStreamingOneshot 0xc3ac0: name streamed on the second deck; pos NULL = flat, else placed
 * (dropoff as playSfx's); voice = speech (one at a time, the voice volume); notify / param: a
 * Trigger when it ends. Not while the sound is off (0x6b2d30) or the game's sounds are off. */
void music_oneshot(const char *name, const float pos[4], float dropoff, int voice, Obj *notify,
                   int32_t notify_param);
void music_stop_speech(void);     /* (the port's: a cinematic was skipped) its speech, or the line being said, ends */
int music_oneshot_playing(void);   /* isStreamingOneshotPlaying 0xc3b50: a voice-over plays */
void music_bard_load(const char *name);        /* loadBardStream 0xc3b60 */
void music_bard_play(void);                    /* playBardStream 0xc3560 */

/* from sound_tick (ClSound::tick 0xeec60): the decks' timers, fades and levels; then, after
 * the voices, the streams that have ended */
void music_tick(int32_t ms);
void music_check_ended(void);

#endif
