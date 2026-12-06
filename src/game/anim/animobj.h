/* CAnimObj: an object whose model is driven by the animation player (characters, animals,
 * animated props). Built on ClGameObj.
 *
 * PS2: Update 0x128130, HandleMessage 0x1286e0, SetPosition 0x1283c0, SetNextAnim 0x128420,
 * Get/SetModelOrientation 0x128350 / 0x128390, SetShadows 0x128330, ctor 0x128c20, Init
 * 0x128630. Xbox: Update 0x86680, HandleMessage 0x86160, SetPosition 0x865d0, SetNextAnim
 * 0x86580, SetModelOrientation 0x86610, GetModelOrientation 0x86630, SetShadows 0x86660,
 * Init 0x863a0. Same field offsets on both (+0x3d0 the controller, +0x3d8 the state
 * controller, +0x440-+0x466).
 *
 * Also Init (Xbox 0x863a0 / PS2 0x128630), UpdateBoundingInfo (0x86900 / 0x128080, vtable
 * +0x6c), message 0x2e (SetMatrix), and the step for an object under script control (+0x464:
 * CActor's virtual +0xc0, Xbox 0x821f0, puts it onto what is under it).
 *
 * Not here yet: AddToDisplayList and the lighting under script control (drawing: the
 * virtuals +0x44 / +0x48, Xbox 0x86120 / 0x86140, give the figure and the attached objects
 * the light found by 0x821f0).
 */
#ifndef LOTR_ANIM_ANIMOBJ_H
#define LOTR_ANIM_ANIMOBJ_H

#include "anim/animstate.h"
#include "anim/controller.h"

/* where every CAnimObj message goes on to: ClGameObj::HandleMessage (Xbox 0x8c4a0, world/
 * gameobj.c: the damage messages 0x34-0x36, then ClScriptObj's); a subclass may chain in */
extern void (*animobj_base_handler)(Obj *o, int type, Msg *m);

/* the CAnimObj constructor's defaults (Xbox the same): no controller yet, scale 1, 6 */
void animobj_init_fields(Obj *o);

/* Init (Xbox 0x863a0): ClGameObj::Init, the hit timer cleared, a new controller and figure
 * built from the character's assets (anim_ctl_init with +0x44c .. +0x45c) and put at the
 * object's position, facing its heading + pi, handed to the state controller; +0x464 off.
 * The figure's recoil points at struck_quat and its head switches are the character's. */
void animobj_init(Obj *o);

/* Update: dt in seconds. Only for an active object (flags +0x101 bits 4 and 6); under script
 * control (+0x464) animobj_script_ground after the controller's step. */
void animobj_update(Obj *o, float dt);

/* UpdateBoundingInfo (Xbox 0x86900, vtable +0x6c): the collision part's bounding info as the
 * figure's box (anim_ctl_get_bbox), at the object's position when it rides on something
 * (parent), else at the controller's. Nothing without a controller (or, in the port, without
 * the figure or the collision part). */
void animobj_update_bounding_info(Obj *o);

/* CActor's vtable +0xc0 (Xbox 0x821f0; the warg's is the same), the part that is not
 * drawing: a ray from 2 above the object 4 down (the world and objects of type bit 0,
 * the object itself left out); on a hit the object stands there (SetPosition), its fall
 * values become 0 / -0.1, its sector the one hit (SetSectorIndex(sector, 0)), and a
 * triangle hit is kept in ground_tri. */
void animobj_script_ground(Obj *o);
void animobj_handle_message(Obj *o, int type, Msg *m);
void animobj_set_position(Obj *o, float x, float y, float z);
void animobj_set_model_orientation(Obj *o, const float v[4]);
void animobj_get_model_orientation(const Obj *o, float v[4]);
void animobj_set_shadows(Obj *o, int on);
/* SetActive (0x869e0): ClGameObj's, then every attached object's */
void animobj_set_active(Obj *o, int on);

#endif
