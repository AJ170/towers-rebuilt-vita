/* The game side of the sound effects: ClGameSound's playSfx and ClSound's 48 voices, their
 * 3D gain and pan, voice stealing and the per-frame voice bookkeeping. Which sound plays,
 * how loud on each speaker, at what pitch and on which voice is decided here; the sound itself
 * comes out of the platform (plat_sfx_*, platform.h).
 *
 * The port follows the Xbox (TooTawersRecomp is the oracle): ClGameSound::playSfx 0xc3b90 ->
 * ClSound::playSfx 0xed2f0; calc3dParams 0xe9660, the speaker levels 0xe9870 / 0xe95c0 /
 * 0xe9840, playSfxLoop 0xed4e0, the 2D playSfx 0xed0e0 / 0xeced0, stopSfx 0xed6a0 / 0xec590,
 * the free voice 0xecae0, the voice's id 0xe9ae0, the bank lookup 0xeaa30, the voice
 * pool 0xeb630 / 0xec880, isSfxPlaying 0xea390, setListener 0xea620, the voice part of
 * ClSound::tick 0xeec60 with its 3D update 0xed800. PS2 names: playSfx__11ClGameSoundFiff8ClVectorfbb
 * 0x1f1240, playSfx__7ClSoundFiff8ClVectorfbbbb 0x1f4000, calc3dParams 0x1f9990, tick 0x1f5600.
 * The PS2 build does the same on the SPU's channels (0x50-byte records at 0x473da0); the
 * Xbox's voices differ in layout, so the Xbox is what is ported.
 */
#ifndef LOTR_SOUND_H
#define LOTR_SOUND_H

#include <stdint.h>

#include "object.h"
#include "platform.h"

#define SND_VOICES 48

/* one voice (Xbox 0x6b3708 + i * 0x4c) */
typedef struct SndVoice {
    uint32_t in_list;              /* +0x00 on the distance list */
    struct SndVoice *next, *prev;  /* +0x04 / +0x08 */
    int32_t index;                 /* +0x0c its number, 0..47 */
    uint32_t uid;                  /* +0x10 the handle playSfx returned (0 = free) */
    float gain;                    /* +0x1c the 3D gain (playSfx: 0..1; tick: x the volumes) */
    float pan_x;                   /* +0x20 left (-1) .. right (+1) */
    float pan_y;                   /* +0x24 behind (-1) .. in front (+1) */
    float volume;                  /* +0x28 as asked for */
    uint8_t is3d;                  /* +0x2c */
    uint8_t mono_rear;             /* +0x2d playSfx's 6th argument (rear speakers as front) */
    float pos[4];                  /* +0x30 */
    float dropoff;                 /* +0x40 */
    float dist;                    /* +0x44 to the player (tick) */
    uint8_t visible;               /* +0x48 its box is in the camera's view (tick) */
    uint8_t voice_group;           /* +0x49 7th argument: the voice volume, not the effects' */
} SndVoice;

/* a hardware voice of the pool (the Xbox's DirectSound wrappers, ClSound + 0x2ba4) */
typedef struct {
    int32_t index;                 /* +4 the voice it is */
    int32_t wave;                  /* +8 the wave playing on it, -1 none */
    int32_t slot;                  /* +0xc its place in Sound.pool */
} SndHw;

/* a script's sound emitter (ClGameSound 0x43bd80, 0x28 bytes): a looping sound at a place that
 * plays while it is on and the camera is within 7 x its dropoff */
#define SND_EMITTERS 50
typedef struct {
    float pos[4];                  /* +0x00 */
    int32_t id;                    /* +0x10 */
    uint32_t uid;                  /* +0x14 its loop while it plays */
    uint8_t on;                    /* +0x18 */
    float volume;                  /* +0x1c */
    float dropoff;                 /* +0x20 */
    uint8_t held;                  /* +0x24 left alone by the tick */
} SndEmitter;

typedef struct {
    SndVoice voice[SND_VOICES];
    struct { int32_t count; SndVoice *head, *tail; } list;  /* 0x6b7a7c: 3D voices, far first */
    SndHw hw[SND_VOICES];
    SndHw *pool[SND_VOICES];       /* 0x6b70f4: the busy ones first */
    int32_t busy, total;           /* 0x6b71b4 / 0x6b71b8 */
    /* the level's effect bank (SOUND/<level>.tbl): sound id of each wave, in wave order */
    const int32_t *bank_ids;       /* ClSound + 0x2880, pairs {id, ?} */
    int32_t bank_count;            /* + 0x287c */
    int32_t bank_waves;            /* + 0x34: the waves actually loaded */
    float listener_pos[4];         /* 0x1d7eac */
    float listener_dir[4];         /* 0x1d7ebc */
    float player_pos[4];           /* 0x1d7ecc */
    float master, music, sfx, ingame, voices;  /* 0x1d7e48 / 4c / 50 / 5c / 68 */
    int32_t output_mode;           /* 0x1d7e70: 2 = surround (four speakers) */
    uint8_t rear_quiet;            /* 0x1d7e40: sounds behind are 0.65 x quieter on all four */
    float rear_factor;             /* 0x1d7e44: 0.65 */
    float mb_per_decade;           /* 0x6b2d14: level (1/100 dB) = log10(gain) x this */
    float default_dropoff;         /* 0x6b2d50 */
    int32_t echo_index;            /* ClSound + 0x34f0: the last SetDfx's preset, */
    float echo_level;              /* + 0x34f4: its level */
    float echo;                    /* 0x6b2d34: the level used (0 when the master volume is down) */
    int32_t no_sound;              /* 0x1d7e74: 3000 */
    uint32_t uid_next, uid_start;  /* 0x6b2d4c / 0x1d7e78 */
    uint8_t disabled;              /* 0x6b2d30 */
    uint8_t game_off;              /* ClGameSound 0x43bd69 (the death stream is playing) */
    float footstep_volume;         /* sFootstepMasterVolume 0x1b1300: 0.5 */
    float ingame_target, ingame_rate;  /* 0x1d7e60 / 0x1d7e64: the in-game volume fades to it */
    float dt;                      /* ClClock's frame time (Xbox 0x4b8ba0), seconds */
    int32_t frame_ms;              /* 0x6b7a70: the frame in ms for the streams' cue timers */
    /* ClGameSound */
    SndEmitter emitter[SND_EMITTERS];
    int32_t emitters;              /* 0x43bd1c */
    uint32_t charge_uid;           /* 0x43bd44 the sword charge's loop (sound 0x12a) */
    uint8_t charge_stopping;       /* 0x43bd48 */
    float charge_level;            /* 0x43bd4c fades in at 0.8 / s, out at 3 / s */
    uint32_t wade_uid;             /* 0x43bd50 wading (sound 0x83), follows the player */
    uint8_t wade_stopping;         /* 0x43bd54 */
    float wade_level;              /* 0x43bd58 in at 2 / s, out at 0.6 / s */
    float player_at[4];            /* 0x1b139c */
    float cam_last[4], cam_dir[4]; /* 0x1b13ac / 0x1b13bc */
    float master_now, master_target;   /* 0x1b12f4 / 0x1b12fc */
    uint8_t pausing, paused;       /* 0x43bd21 / 0x43bd22 (fade to pause) */
    float master_saved;            /* 0x1b12f8: the master volume before the fade */
    Obj *music_enemy[30], *music_ally[30];   /* 0x43bc08 / 0x43bc80: combat-music objects */
    int32_t music_enemies, music_allies;     /* 0x43bd34 / 0x43bd38 */
} Sound;

extern Sound sound;
extern int sound_skipping;      /* a cinematic is being skipped: its effects (not those that loop) are not started */

/* what the sound code needs from systems ported elsewhere (NULL: as noted) */
typedef struct {
    /* ClFrustum::boxVisible (Xbox 0xf79c0 on CYoGameData [0x8d2484] + 0x20a8): non-zero when the box
     * lo..hi is in view. NULL: never in view. */
    int (*box_visible)(const float lo[4], const float hi[4]);
    void (*voice_line)(const char *stream);     /* displayVOSubtitle 0xdbb50: a spoken line starts */
} SoundHooks;
extern SoundHooks sound_hooks;

/* the platform side (default: the plat_sfx_* functions; tests may replace them) */
typedef struct {
    /* level: front-left, front-right, rear-left, rear-right, the echo's share (sound_echo_send) */
    void (*play)(int voice, int wave, const int32_t level[5], float pitch, int loop);
    void (*set_level)(int voice, const int32_t level[5]);
    void (*stop)(int voice);
    int (*status)(int voice);      /* bit 0 or 1: sounding, bit 2: looping */
    void (*pause)(int voice, int paused);
    void (*echo)(const PlatEcho *e);
} SoundOut;
extern SoundOut sound_out;

void sound_init(void);             /* ClSound's start-up values, all voices free */
/* the level's .tbl (0xdeadbeef, n, n x {id, wave}); waves = how many the bank holds. The
 * table is used in place (keep it loaded). Returns 0 if it is not a .tbl. */
int sound_bank_set(const uint8_t *tbl, uint32_t len, int waves);
/* (the port's) asked as a sound starts: another wave for it (a number of the platform's, >= 0) and / or another pitch; -1 = the
 * bank's own wave. NULL: nothing is changed. */
extern int (*sound_swap)(int id, float *pitch);
int sound_bank_find(int id);       /* 0xeaa30: the wave of a sound id, -1 none */

/* ClSound::setListener 0xea620: the camera's place and facing, and the player's place */
void sound_set_listener(const float pos[4], const float dir[4], const float player[4]);
/* (port) the other heroes' places (x y z 1), set by the level each frame: a sound is as loud as the nearest hero hears it */
extern float sound_ears[3][4];
extern int sound_ears_n;

/* ClSound::playSfx 0xed2f0 itself (ClGameSound's game-off check left out: ClSoundPathObj calls it) */
uint32_t sound_play_3d(int id, float volume, float pitch, const float pos[4], float dropoff,
                       int mono_rear, int voice_group);
/* ClGameSound::playSfx 0xc3b90: a sound at a place. dropoff < 0 = the default. Returns its
 * handle (0 = not played). */
uint32_t sound_play_sfx(int id, float volume, float pitch, const float pos[4], float dropoff,
                        int mono_rear, int voice_group);
/* ClGameSound::playSfxLoop 0xc3bf0 -> ClSound 0xed4e0: the same, looping, at the effects' volume */
uint32_t sound_play_sfx_loop(int id, float volume, float pitch, const float pos[4], float dropoff,
                             int mono_rear);
/* the 2D sounds (menus, the HUD): pan_x / pan_y -1..1. playSfx 0xc3640 (off with game_off);
 * forceSfx 0xc3680 and its looping form 0xc36b0 play even then; keep_level: the master volume
 * only (the loop: full volume). No voice is stolen for them. */
uint32_t sound_play_2d(int id, float volume, float pitch, float pan_x, float pan_y, int voice_group);
uint32_t sound_force_2d(int id, float volume, float pitch, float pan_x, float pan_y, int voice_group,
                        int keep_level);
uint32_t sound_force_2d_loop(int id, float volume, float pitch, float pan_x, float pan_y,
                             int voice_group, int keep_level);
/* setSfxVolume 0xea6a0 (0..1; the tick applies it) / setSfxPosition 0xea740 (3D sounds only) */
void sound_set_volume(uint32_t uid, float volume);
void sound_set_position(uint32_t uid, const float pos[4]);
/* a character's steps (CActor's foot triggers): char_id = its ClEnemyDB id, ground = the
 * material under it, gait 2 / 3 (others: as the previous step). playFootstep 0xc3c40,
 * playShuffle 0xc3d80, playBodyfall 0xc3e50. Each draws SfRandf twice. */
void sound_footstep(int char_id, int ground, int gait, const float pos[4]);
void sound_shuffle(int char_id, int ground, const float pos[4]);
void sound_bodyfall(int char_id, int ground, const float pos[4]);
extern int sound_last_id;          /* the id the last 3D play asked for (for the tests) */
void sound_stop(uint32_t uid);                 /* ClGameSound::stopSfx 0xc36e0 -> 0xed6a0 */
int sound_is_playing(uint32_t uid);            /* 0xea390 */
void sound_tick(void);                         /* ClSound::tick 0xeec60: in-game fade, voices */
/* ClGameSound::setIngameSfxVolume 0xc3060 -> 0xea550: target 0..1; rate < 0 = at once */
void sound_set_ingame_volume(float target, float rate);
void sound_set_default_dropoff(float d);       /* setSfxDropoff 0xc30d0 */
/* setDfx 0xc3580 -> 0xebed0 -> ClSound 0xeafe0: the place's echo, 0..9 of the game's list of
 * I3DL2 presets (none, stone corridor, bathroom, living room, ...), and how much of every sound
 * goes to it (0..1) */
void sound_set_dfx(int index, float level);
/* that list, read from the user's Default.xbe (0 if it is not one): 0x1d7da8, 0x1d7dd0 */
#define SND_ECHOES 10
extern PlatEcho sound_echoes[SND_ECHOES];
int sound_load_echoes_xbe(const uint8_t *xbe, size_t len);
/* level[4] from level[0] and [1]: a sound's share for the echo (in 0xec620, 0xec3c0, 0xea250) */
void sound_echo_send(int32_t level[5]);
/* ClGameSound::reset 0xc4010 without the streams (music_end): everything stopped, the volumes
 * and flags as at a level's start */
void sound_reset(void);

/* ClGameSound::tick 0xc4090, once a frame: dt in seconds; player = the player's position (NULL:
 * none, the last one stays); cam_at / cam_pos = the camera's +0x40 point and +0x50 position (NULL:
 * none: the listener stands at 0,0,0 facing -y). Fades the master volume, the sword charge and
 * wading, sets the listener (facing = cam_at - the camera's previous position), runs ClSound's
 * tick and the emitters. The streams' parts are not ported. */
void sound_game_tick(float dt, const float player[4], const float cam_at[4], const float cam_pos[4]);
void sound_charge_start(void);                 /* playSwordCharge 0xc3f20 */
void sound_charge_stop(void);                  /* stopSwordCharge 0xc3700 (fades out) */
void sound_wade_start(void);                   /* playWadingSound 0xc3fa0 */
void sound_wade_stop(void);                    /* stopWadingSound 0xc3720 (fades out) */
/* registerEmitter 0xc3970 (NULL when all 50 are taken); start / stop / isEmitterPlaying
 * 0xc34f0 / 0xc3500 / 0xc3510 (the "on" flag); setEmitterPos 0xc39e0; releaseAll 0xc3a10 */
SndEmitter *sound_emitter_add(int id, const float pos[4], int on, float volume, float dropoff);
void sound_emitter_on(SndEmitter *e, int on);
int sound_emitter_is_on(const SndEmitter *e);
void sound_emitter_move(SndEmitter *e, const float pos[4]);
void sound_emitters_clear(void);
void sound_emitters_hold(void);    /* 0xc3520: every emitter held and its loop stopped */

/* ClGameSound::pause 0xc35b0 / resume 0xc35c0: the emitters held (resume frees them), the
 * sound "off" (0x6b2d30: no 3D sounds start, the streams' frames count 0 ms), every voice paused
 * through the platform (XACT's own pause and the reverb setting are the platform's). */
void sound_pause(void);
void sound_resume(void);
/* fadeToPause 0xc35e0 / fadeToResume 0xc3610: the master volume fades to 0 (10 / s, see
 * sound_game_tick) and comes back at once */
void sound_fade_to_pause(void);
void sound_fade_to_resume(void);
/* pauseSfx 0xc3750 -> 0xed720 / resumeSfx 0xc3760 -> 0xed790: one sound */
void sound_pause_sfx(uint32_t uid);
void sound_resume_sfx(uint32_t uid);

/* the pieces (for the tests) */
void sound_calc3d(const float pos[4], float volume, float dropoff, float *gain, float *pan_x,
                  float *pan_y);               /* 0xe9660 */
/* the four speaker levels (front-left, front-right, rear-left, rear-right; 1/100 dB) */
void sound_levels(float gain, float pan_x, float pan_y, int mono_rear, int32_t level[4]); /* 0xe9870 */
int sound_free_voice(const float pos[4]);      /* 0xecae0: -1 none */

/* the hooks: GameObjHooks.sound, BlastHooks.play_sfx (volume 1, pitch 0, default dropoff)
 * and DamageHooks.bard_playing */
void sound_play_at(int id, const float pos[4]);
/* CActor::HandleMessage's AnimTrigger (0x2d) of kind 6: the trigger's sound at the actor.
 * Xbox 0x85b3e: volume = the entry's second word (a float), pitch = Msg.trig.volume (the
 * random value between the entry's limits) */
void sound_anim_trigger(const Obj *actor, const Msg *m);
/* fills gameobj_hooks.sound, blast_hooks.play_sfx, damage_hooks.bard_playing and CActor's sound
 * triggers (actor_hooks.trigger_sound / footstep / shuffle / bodyfall) */
void sound_connect_hooks(void);
/* the sound half of CActor's footstep (for whoever ports the footstep particles 0x81120 and
 * takes over actor_hooks.footstep): the actor's ClEnemyDB id, the ground's material, the gait */
struct CollTri;
void sound_actor_footstep(Obj *o, const struct CollTri *tri, uint32_t gait);
void sound_bindings_install(void);   /* the scripts' sound commands (sound_bindings.c) */

/* ClBard::isPlaying (Xbox: 4 cinematics at 0x1d9984, 0x3100 apart, state +0xc; PS2 0x239370):
 * a cinematic in state 3. ClBard is not ported: whoever starts a cinematic sets the state. */
extern int32_t bard_state[4];
int bard_is_playing(void);

#endif
