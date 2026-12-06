/* Animation key streams: sampling one bone's rotation or translation at a time.
 *
 * An "anim" v3 block (docs/formats.md 3b) stores, per bone, a run of 8-byte rotation keys
 * {u16 time | sign of x, y, z and w << 15, i16 x, y, z / 32768} and a run of 8-byte translation keys
 * {u16 time, i16 x, y, z / 128}. Times are ticks (300 per second). The samplers keep a
 * per-stream cursor (index of the key after the current time) so a playing animation
 * doesn't search from the start every frame.
 *
 * PS2: SampleQuaternionStream 0x1a0d70, SampleTranslationStream 0x19f2b0.
 * Xbox: 0x18270 (decode helper 0x181e0), 0x27b70 (decode helper 0x27b00).
 */
#ifndef LOTR_ANIM_KEYS_H
#define LOTR_ANIM_KEYS_H

#include <stdint.h>

/* keys: the stream's first key (4 x u16 each); count: keys in the stream (0 = identity,
 * 1 = constant); end_time: the animation's end tick; loop: wrap from the last key to the
 * first. *cursor is updated. */
void anim_sample_quat(float out[4], uint16_t time, int end_time, const uint16_t *keys,
                      uint8_t count, int loop, uint8_t *cursor);

/* reverse: the animation is playing backwards (the cursor search runs down). */
void anim_sample_trans(float out[3], uint16_t time, int end_time, const uint16_t *keys,
                       uint8_t count, int loop, uint8_t *cursor, int reverse);

#endif
