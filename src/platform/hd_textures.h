/* Sharper textures: for a texture of the disc larger sizes on top of its own, from hd/<level>.htp in the data folder (tools/hd_textures.py).
 * Without the files everything is as on the disc. */
#ifndef LOTR_HD_TEXTURES_H
#define LOTR_HD_TEXTURES_H

#include "xbox_texture.h"

extern int hd_textures_off;             /* game.txt "no-hd" */
/* which: 0 the disc's own, 1 twice as sharp (hd/2x/<level>.htp), 2 four times (hd/<level>.htp); from the next texture asked for */
void hd_textures_choose(int which);
/* the level's file read whole on another core, from now until hd_textures_prefetch_free (name: as "02gate2"; the Vita reads it 1.5 - 2 times
   faster in one piece than texture by texture, and meanwhile the level's own file, sounds and objects are loaded) */
void hd_textures_prefetch(const char *level);
void hd_textures_prefetch_free(void);
/* t with larger sizes: *big describes it, its pixels are the caller's to free; NULL: none */
uint8_t *hd_texture(const XbTexture *t, XbTexture *big);
void hd_textures_stats(int *used, uint32_t *bytes);     /* since the last call */

#endif
