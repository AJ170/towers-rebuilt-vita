/* The level's characters: CYoGameData::CreateActor, CActor's constructor and Init (see
 * actor_create.c). Kept apart from actor.c, which holds the rest of CActor. */
#ifndef LOTR_ACTOR_CREATE_H
#define LOTR_ACTOR_CREATE_H

#include "object.h"

extern const Bundle *actor_assets;      /* the level bundle the assets are looked up in */
extern int32_t actor_respawn_point;     /* the checkpoint the hero starts from (0 = the start) */

/* CreateActor (Xbox 0xf3430): the character of a record of type 1, 2, 3 or 0x17, with its
 * brain; NULL for a hero record of another respawn point. Not registered yet. */
Obj *actor_create(const uint8_t *record, uint32_t hash);
/* setEnemyDBID (ClGameObj 0x8c850 + CActor 0x86b30): the enemy database values, and a
 * random size for a character with a figure; the script command SetEnemyID */
void actor_set_enemy_db_id(Obj *o, int id);

#endif
