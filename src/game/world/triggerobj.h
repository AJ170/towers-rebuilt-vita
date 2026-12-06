/* The level's trigger objects (record type 5): CYoGameData::CreateTriggerObj and ClTriggerObj
 * (see triggerobj.c). The class itself, trigger_obj_class, is declared in triggers.h. */
#ifndef LOTR_TRIGGEROBJ_H
#define LOTR_TRIGGEROBJ_H

#include "triggers.h"

/* CreateTriggerObj (Xbox 0xf1990): the trigger of a record, handed to the trigger manager;
 * NULL for an unknown shape. Not registered in the world yet. */
Obj *trigger_object_create(const uint8_t *record, uint32_t hash);
/* buildPlaneNormalsForBox (0x968e0): a box's six face normals and points; 0 = not a box */
int trigger_box_planes(const TriggerObj *t, float n[6][4], float p[6][4]);
/* the inside test (0x970d0) */
int trigger_box_holds(const Obj *o, const float n[6][4], const float p[6][4]);

#endif
