/* The light of the ground under a character (ClCollisionTriangle::modulationColor, Xbox 0x41dc0; ClWorld's default 0x43f90):
 * a collision triangle keeps the number of one of the world's light-map records (+0x4e; world header +0x48, 0x54 bytes each).
 * - no light map: the triangle's three corner colours (+0x30, +0x34, +0x38) at the point;
 * - a light map: its texel at the point (DXT1, or 8-bit grey; anything else is 0.5);
 * - a picture laid over the whole level (00ISUL1, 13AMON1, 16ROHAN3: record +0x50, the swaying shade of xbox_world.h): 0.5,
 *   and the Xbox draws the character through that picture x 2: its alpha at the place.
 * Each channel is kept in 0.2 .. 1. The figure follows it a fifth of the way at a time (0x28e20), from 0.5.
 * Checked against pictures of the original (its recompilation, 00ISUL1). */
#ifndef LOTR_GROUND_LIGHT_H
#define LOTR_GROUND_LIGHT_H

#include "xbox_world.h"
#include "world/object.h"
#include "world/collision.h"

/* the level's world (NULL: none, every tint stays 1); connects the hooks */
void ground_light_level(const XbWorld *w);
/* the time of the swaying shade (world_gl_render's t) */
extern float ground_light_time;
/* 0 nothing to go by, 1 corner colours, 2 a light map, 3 the shade */
int  ground_light_at(const CollTri *t, const float pos[4], float out[3]);

#endif
