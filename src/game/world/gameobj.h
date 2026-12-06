/* ClGameObj: a game object with health (props, characters). Built on CCollObj.
 *
 * PS2: applyDamage 0x280060, Ressurect 0x2801e0, Die 0x280220, SetActive 0x280310,
 * HandleMessage 0x2803a0, Init 0x280480, ctor 0x2804c0, dropPickup 0x27fa60.
 * Xbox: applyDamage 0x8c6b0, Ressurect 0x8c690, Die 0x8c5a0, SetActive 0x8c550,
 * HandleMessage 0x8c4a0, Init 0x8c470.
 *
 * The port follows the Xbox, which differs from the PS2 in: the 10 % health floor
 * (flag +0x100 bit 2) applies to every kind of damage (the PS2 spares kind 6); Die does
 * nothing for an object with flag bit 0 or bit 2; the killing-blow message (0x16) is not
 * sent for a character of type 3 whose +0x49c bit 13 is set.
 */
#ifndef LOTR_GAMEOBJ_H
#define LOTR_GAMEOBJ_H

#include "object.h"

/* the parts of a death this code cannot do yet (NULL: nothing happens) */
typedef struct {
    /* ClParticleManager::generateParticle (Xbox 0x8e470), time -1 */
    void (*particle)(int id, const float pos[4], const float rot[4]);
    /* ClGameSound::playSfx (Xbox 0xc3b90): volume 1, pitch 0, -1 */
    void (*sound)(int id, const float pos[4]);
} GameObjHooks;
extern GameObjHooks gameobj_hooks;

void gameobj_init_fields(Obj *o);            /* the constructor's defaults */
void gameobj_init(Obj *o);                   /* Init: its path room */

/* applyDamage: the health left (0 if it already had none) */
int gameobj_apply_damage(Obj *o, int amount, int kind);
int obj_apply_damage(Obj *o, int amount, int kind);   /* virtual */
void gameobj_die(Obj *o);
void obj_die(Obj *o);                                  /* virtual */
void gameobj_ressurect(Obj *o);
void gameobj_set_active(Obj *o, int on);
void gameobj_handle_message(Obj *o, int type, Msg *m);

#endif
