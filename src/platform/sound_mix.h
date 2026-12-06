/* The platform's sound output (PC and Vita, the same code): the game's 48 effect voices and its
 * music / ambience streams (platform.h plat_sfx_* / plat_stream_*, as the sound session's game
 * code calls them), mixed into 48 kHz stereo 16-bit.
 *   - plat_sound_level("01WEAT1") loads the level's Xbox banks: SOUND/WB_<level>.xwb (the
 *     effects, "WBND" v1, decoded whole to PCM at load), SOUND/S_WB_<level>.xwb (the streams,
 *     "WBND" v2, read from the file while they play) and SOUND/S_SB_<level>.xsb (the streams'
 *     names: the cue table at 0x30, 16-byte entries {u16, u16 wave, u32 name offset, ...}, the
 *     count at +0x14). Xbox ADPCM = IMA ADPCM in 36-byte blocks per channel, 65 samples each
 *     (docs/formats.md, tools/formats/sound.py).
 *   - levels: 1/100 dB per speaker (front-left, front-right, rear-left, rear-right); stereo uses
 *     the first two. pitch in octaves.
 *   - the output: snd_mix() fills a buffer; the Vita build runs it in its own audio thread
 *     (sceAudioOut, started by the first plat_sound_level), a PC program opens its own device
 *     and calls it (tests/sound_view.c), or writes it to a file.
 */
#ifndef LOTR_SOUND_MIX_H
#define LOTR_SOUND_MIX_H

#include <stdint.h>

#define SND_RATE 48000
#define SND_VOICES 48
#define SND_STREAMS 12   /* (XACT on the Xbox: 16) */

/* Mix `frames` stereo frames (interleaved left / right) into out. */
void snd_mix(int16_t *out, int frames);

/* What was loaded (for logs): effect waves, stream waves, named streams. */
void snd_bank_info(int *waves, int *streams, int *names);
/* Effect wave n as decoded (interleaved int16): 0 = ok. For tests. */
int  snd_wave_pcm(int wave, const int16_t **pcm, int *frames, int *ch, int *rate);
/* The loudest sample written since the last call (0..32767): for tests. */
int  snd_peak(void);
/* What was mixed since the last reset: stereo frames; samples that were over the 16-bit range before
   the limiter and after it; the limiter's lowest gain; the time mixing took (us; the longest call: us_worst); the time the streams' files took
   (read_us: not in `us` on the Vita, where a thread of its own reads them; reads times, the longest one) and how often a stream's file was too slow (late). For tests and logs. */
typedef struct { uint64_t frames, over, clipped, us, us_worst, read_us, read_worst; uint32_t reads, late; float low_gain; } SndStats;
SndStats snd_stats(int reset);

/* A feed of ready 48 kHz stereo samples mixed in with the rest (a video's sound): room in
   frames, then push (returns the frames taken); reset empties it. Level in 1/100 dB. */
#define SND_FEED_FRAMES 16384
int  snd_feed_room(void);
int  snd_feed_push(const int16_t *pcm, int frames);
void snd_feed_reset(void);
void snd_feed_level(int32_t cb);
/* Start the output (the Vita's audio port and thread; plat_sound_level does it too). */
void snd_output_start(void);

/* tests: keep the last `seconds` of the output; write them as a WAV file */
void snd_record(int seconds);
int snd_record_save(const char *path);

#endif
