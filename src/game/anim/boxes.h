/* A figure's hit boxes: the animation set's oriented boxes (ClAnimBin 0x25540), each on a bone. When
 * the figure is drawn the Xbox works out their matrices (0x28c30, figure +0x5dc, 0x80 bytes a box):
 * box to world and world to box. Blades, arrows and the targeting read them between frames. */
#ifndef LOTR_ANIM_BOXES_H
#define LOTR_ANIM_BOXES_H

#include <stdint.h>

struct AnimFigure;

/* the set's boxes: how many, 0xac bytes each (the bone first); NULL = none */
const uint8_t *anim_set_boxes(const uint8_t *set, unsigned *n);

/* 0x28c30: skin = the bones' skinning matrices of this frame (row-major, row vectors), world = the
 * character's matrix. Box to world = bone bind x skin[bone] x world; the other one its rigid inverse
 * (0x27a30). */
void anim_figure_pose_boxes(struct AnimFigure *f, const float (*skin)[16], const float world[16]);

/* 0x26650 / 0x26660: the box's matrices of the last pose; NULL = never posed or no such box (the
 * Xbox then has the zeros / old values of its array) */
const float *anim_figure_box_to_world(const struct AnimFigure *f, int box);
const float *anim_figure_world_to_box(const struct AnimFigure *f, int box);

#endif
