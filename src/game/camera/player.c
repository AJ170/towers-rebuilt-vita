/* ClPlayer, the parts the camera's hooks reach: usedAbility (PS2 0x152a50, Xbox 0x99ab0) and
 * the hook connections (camera_connect_hooks).
 *
 * usedAbility is what CActor::Cliffed's "cliff camera" hook really is: the player used an
 * ability (6 = knocking an enemy off a cliff) on an actor. The ability's kill-meter value goes
 * into the meter in the bands of its grades (the higher grades taxed by their rates), the HUD
 * shows it and the player's tally of that ability goes up.
 */
#include "camera.h"
#include "world/object.h"
#include "world/actor.h"
#include "world/service.h"
#include "world/progression.h"
#include "player/player.h"

#include <string.h>

/* usedAbility itself (0x99ab0) lives with the rest of ClPlayer: player_used_ability in
 * src/game/player/combat.c (its HUD call goes through player_hooks.hud_used_ability). */

static void player_cliffed_enemy(Obj *o) { player_used_ability(6, o); }

/* Connects the camera to the character code's hooks:
 *   actor_hooks.player_hurt_shake  -> ClGameCameraObj::triggerShake (0x685e0)
 *   actor_hooks.death_camera       -> activateFellowshipDeathCamera (0x695f0)
 *   actor_hooks.player_death       -> activatePlayerDeathCamera (0x69130); the HUD part of
 *                                     that hook (ClHud::disableElement x 0x15, resetAux) is
 *                                     added by hud_connect_hooks (src/game/hud), called after
 *   coll_hooks.cliff_camera        -> ClPlayer::usedAbility(6, actor) (0x99ab0)
 * StruckByExplosion's launch toward the camera (0x834b0) reads player_camera->pos (+0x50). */
void camera_connect_hooks(void)
{
    actor_hooks.player_hurt_shake = camera_player_hurt_shake;
    actor_hooks.death_camera = camera_death_view;
    actor_hooks.player_death = camera_player_death_view;
    coll_hooks.cliff_camera = player_cliffed_enemy;
}
