/* Automatic input for the game program's test runs (game.txt "auto ..."; the way
 * tests/playthrough.c plays, see there): a scripted pad on the menus (Start on "press start", New
 * Game, Normal, the place the map opens on - Aragorn's Orthanc tower by the map's own cheat after
 * Helm's Deep's courtyard -, Aragorn, Continue and "No" to saving on the results and in the shop),
 * and in a level the left stick forward with a slow weave, a hard turn when the hero is stuck, a
 * few quick attacks while enemies are about, A on the death menu.
 */
#ifndef LOTR_APP_AUTOPLAY_H
#define LOTR_APP_AUTOPLAY_H

#include <stdint.h>

#include "level.h"

/* the pad buttons (FE_BIT(FE_BTN_x)) to press on the current menu screen this frame */
uint32_t autoplay_menu(float dt);
/* the hero's pad for level frame f */
void autoplay_hero(LevelPad *p, uint32_t f);

#endif
