/* ClWorld's sector visibility (ShowSector), for the renderer.
 *
 * Xbox: ClWorld::loadFromMemory 0x447e0 makes the table (one byte a sector, all 1) only for a
 * world without portals (its +0x14 = 0: sDrawBySectorFlags 0x3c35c8 = 1, the table 0x3c35cc);
 * a world with portals has none and is drawn through its portals. ClWorld::setSectorVisible
 * 0x43f70 sets one byte; ClWorld's draw (0x45430) draws, for a portal-less world, every sector
 * whose byte is not 0. The binding ShowSector (wSetSectorVisible, Xbox 0xb4220, PS2 0x2883f0):
 * ShowSector(sector, on).
 *
 * This is not ClWorld::isSectorActive (0x434b0, the sector table's +4 byte: world_sector_off in
 * actor.h): ShowSector only changes what is drawn.
 */
#ifndef LOTR_SECTORS_H
#define LOTR_SECTORS_H

#include <stdint.h>

/* the world asset's header (bundle tag 0, "XBWB"): +0x10 sectors, +0x14 portals */
void world_sectors_load(const uint8_t *world_asset, uint32_t size);
void world_sectors_reset(void);
/* setSectorVisible (0x43f70); nothing for a world with portals (the Xbox would write through
 * a null table) or a sector outside the table */
void world_show_sector(int sector, int on);
/* for the renderer: the per-sector bytes (1 = drawn) and their count, or NULL when the world
 * is drawn through its portals */
const uint8_t *world_sector_visibility(int *count);

/* the portals (a world with them is drawn through them) */
int world_portal_count(void);
/* isPortalCollision (0x43b00): the sector on the other side of the first portal of `sector` (switched on) that the line
   start .. start + dir crosses; -1 none */
int world_portal_sector(int sector, const float start[4], const float dir[4]);
extern float world_portal_hit_t;   /* where along dir the last crossing world_portal_sector found was (0 .. 1) */
/* the portal walk of ClWorld's draw (0x44ac0) from `sector` with the view-projection m (column-major): seen[s] = 1 for each
   sector reached and rect[s] the screen rectangle (x0, y0, x1, y1, -1..1) it was seen through; the sector count, or 0 (no
   portals, or no such sector: draw everything) */
int world_portal_view(const float m[16], const float eye[3], int sector, uint8_t *seen, float (*rect)[4], int max);
/* after it: whether a box of that sector lies within one of the openings it was seen through (planes through the eye and
   the openings' edges, as 0x44ac0 narrows the view); the camera's own sector always */
int world_portal_box_seen(int sector, const float mn[3], const float mx[3]);   /* (0 too for a sector the walk did not reach) */
/* off when the view is not drawn through portals (no portals, no sector) */
void world_portal_view_off(void);
/* a box's rectangle on screen (all of it when a corner is behind the camera) */
int world_screen_rect(const float m[16], const float mn[3], const float mx[3], float r[4]);

void world_bindings_install(void);   /* ShowSector (lua_lib[250]) */

#endif
