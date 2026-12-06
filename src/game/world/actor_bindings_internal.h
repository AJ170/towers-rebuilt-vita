/* Shared by the actor_bindings*.c files only: the helpers more than one of them uses
 * (defined in actor_bindings.c). */
#ifndef LOTR_ACTOR_BINDINGS_INTERNAL_H
#define LOTR_ACTOR_BINDINGS_INTERNAL_H

#include <stdint.h>

#include "object.h"
#include "brain.h"
#include "script/lua.h"

#define RT_DEG2RAD 0.0174532942f  /* the run-time pi / 180 (0x43b98c, 0x43c604) */
#define RT_PI      3.14159274f    /* 0x17412c */
#define RT_TWO_PI  6.28318548f    /* the run-time 2 pi (0x4382ec) */

void actor_move_to_point(Obj *o, float x, float y, float z, float seconds, int easing, int trigger);
void anim_input_of(Obj *o, int input);
const char *arg_str(vaddr L, int i);
int args_nnn(vaddr L);
int args_s(vaddr L);
int args_sn(vaddr L);
int args_snum_checked(vaddr L);
int args_ss(vaddr L);
int args_types(vaddr L, const char *t);
void brain_face_plus(Brain *b, Obj *t, float offset);
int brain_flag(vaddr L, uint32_t bit, int on_when_zero, const char *who);
Brain *brain_of(Obj *o, const char *who);
void coll_flag(Obj *o, int bit110, uint32_t mask_bit, int on);
int input_ok(int n);
void lock_to_target(Obj *a, int how);
int max_health_of(const Obj *o);
Obj *named(vaddr L, int i, const char *who);
int push_bool(vaddr L, int b);
int set_machine(vaddr L, int type);
void set_targetable_mask(Obj *o, int player, int fellowship, int enemies, int npcs);

/* each topic file's part of actor_bindings_install */
void actor_bindings_install_combat(void);
void actor_bindings_install_brain(void);
void actor_bindings_install_anim(void);
void actor_bindings_install_bosses(void);

#endif
