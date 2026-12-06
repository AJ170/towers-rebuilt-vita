/* CActor: characters (the heroes, their allies, enemies, animals). Built on CAnimObj.
 *
 * Xbox vtable 0x1741c0 (0x1743c8 the warg's, which only replaces Update): Init 0x82d70,
 * Update 0x843f0, HandleMessage 0x85340, Die 0x838e0, Ressurect 0x80e50, GetMaxHealth
 * 0x82670, applyDamage 0x84220. PS2: Update 0x1255e0, HandleMessage 0x11f350, Struck
 * 0x120e60, Die 0x120a80, Ressurect 0x120640, applyDamage 0x11d870, burstIntoFlames
 * 0x11db60, endShieldFlame 0x11dd30, ctor 0x1264d0, Init 0x126370.
 *
 * Ported so far: applyDamage with burstIntoFlames / the flames' end, Ressurect, Die (the port follows the
 * Xbox). The rest of CActor comes in steps (docs/actors.md).
 */
#ifndef LOTR_ACTOR_H
#define LOTR_ACTOR_H

#include "object.h"

/* what CActor reaches that is not ported yet (NULL: nothing happens) */
typedef struct {
    /* the camera's shake when the player is hurt (Xbox 0x685e0) */
    void (*player_hurt_shake)(void);
    /* the camera's death view for a type-2 character (0x695f0: the hero's?) */
    void (*death_camera)(Obj *o);
    /* a flame particle at the character, attached to a bone of kind 7: returns its handle
     * (0 = none; ClParticleManager::generateParticle 0x8e470 + attachToBone 0x86030) */
    int (*flame_start)(Obj *o, int particle, int bone);
    /* that particle's end (detachFromBone 0x860c0 + 0x8e1b0) */
    void (*flame_stop)(Obj *o, int handle);
    /* Ressurect, for what hangs on the character's bones: an object with flags +0x114 bit 4
     * comes back too (its Ressurect, vtable +0x94), a particle (bit 3) ends (hardKill 0x8e700) */
    void (*attachment_ressurect)(Obj *a);
    void (*particle_kill)(Obj *a);
    /* Die: the player's death camera and the HUD switched off (0x69130, ClHud::disableElement
     * x 0x15); a bad guy's pickup drop is ported (gameobj_drop_pickup, pickup.c) */
    void (*player_death)(Obj *o);
    /* Update: a breath cloud (particle `particle` on the head bone, kind 8: generateParticle
     * 0x8e470 + attach 0x826a0) */
    void (*breath)(Obj *o, int particle);
    /* the bounding boxes (CAnimObj::UpdateBoundingInfo 0x86900, then 0x8d070) */
    void (*update_bounds)(Obj *o);
    void (*check_pickups)(Obj *o);              /* ClPickupManager::checkPickups 0x8f0a0 */
    void (*move_light)(Obj *o, int light);      /* ClDynamicLightManager::setLightPosition 0x23260 */
    /* HandleMessage (0x85340): */
    /* Struck: a sound at the character (ClGameSound::playSfx 0xc3b90: sound, volume, pitch) */
    void (*sfx)(Obj *o, int sound, float volume, float pitch);
    /* Init: the starting tint from the ground under it (setInitialModulationColor 0x819d0) */
    void (*initial_tint)(Obj *o);
    void (*killed_by_player)(Obj *o);           /* 0x16: ClPlayer::killedByPlayer 0x99d40 */
    /* 0x2b on a triangle: the ground's tint under it (ClCollisionTriangle::modulationColor
     * 0x41dc0, then vtable +0x44 / +0x48) */
    void (*ground_tint)(Obj *o, const struct CollTri *tri, const float pos[4]);
    /* animation data triggers (0x2d kind 3): a particle at pos facing dir, ClCameraShake
     * (data 3), the rumble (data 8: ClRumbleManager::vibrate) */
    void (*trigger_particle)(Obj *o, int particle, const float pos[4], const float dir[4]);
    void (*camera_shake)(Obj *o, float amplitude, float f8, float fc, int frames);
    void (*rumble)(int kind, float strength, float seconds);
    /* sound triggers: footsteps (kind 4 = left, 5) - ClGameSound::playFootstep 0xc3c40 and the
     * footstep particles 0x81120; kind 6 playSfx 0xc3b90, 7 playShuffle 0xc3e50, 8 playBodyfall
     * 0xc3d80; tri = the ground triangle (its +0x4c word >> 12 = the material) */
    void (*footstep)(Obj *o, const struct CollTri *tri, uint32_t value, int left, const float vec[4]);
    void (*trigger_sound)(Obj *o, int sound, uint32_t word, float volume);
    void (*shuffle)(Obj *o, const struct CollTri *tri);
    void (*bodyfall)(Obj *o, const struct CollTri *tri);
    /* kind 9: a particle attached to a bone (generateParticle + attachToBone 0x86030) */
    void (*bone_particle)(Obj *o, int particle, const float pos[4], int bone);
} ActorHooks;
extern ActorHooks actor_hooks;

/* ClPlayer's closest attacking enemy (Xbox 0x43b1cc), its timer (0x1b0c50) and distance
 * (0x1b0c4c): reset when that enemy dies */
extern Obj *actor_closest_attacker;
extern float actor_closest_timer, actor_closest_dist;
/* the player is invulnerable (a cheat; Xbox 0x43b1c0) */
extern uint8_t actor_player_invulnerable;
/* the player's hurt animation plays every 10th fire hit (Xbox 0x438320) */
extern int32_t actor_player_fire_hits;

/* applyDamage (Xbox 0x84220): the difficulty's damage multiplier (bad guys = type 3),
 * fire (kind 7) sets the character alight, then ClGameObj's; 1000 for an invulnerable one */
int actor_apply_damage(Obj *o, int amount, int kind);
/* Attack (0x80410, actor_bindings_combat.c): kind 0 fierce, 1 quick, 2 the kick, 3 the killing blow,
 * 4 / 5 anim inputs 0x30 / 0x26; nothing without a target unless the brain is paused (the hero's
 * always is). The script command Attack and the player's buttons (player_hooks.attack). */
void actor_attack(Obj *o, int kind);
/* burstIntoFlames (0x840c0): anim input 0x14, flames on the bones of kind 7 (at most 8),
 * the timer message 0x37 after `seconds`; not for the player, wargs and enemies 0x21 / 0x0b */
void actor_burst_into_flames(Obj *o, float seconds, int particle);
/* the flames' end (0x81790) */
void actor_end_flames(Obj *o);
/* Ressurect (0x80e50): a new size (enemy record +0x144), the brain paused / unpaused by
 * flags +0x49c, the persistent inputs dropped, anim input 0x1c / brain input 0xb, alpha 1,
 * new Obj2Pathroom / Obj2World / FaceZ / DetectTarget / Range requests, then ClGameObj's
 * (full health); a bad guy (type 3) counts as spawned in the hero's stats */
void actor_ressurect(Obj *o);
/* endShieldFlame (0x816a0): the shield's flame particle ends; with `drop`, objects with flags
 * +0x114 bit 7 on the shield bone (kind 1) come off and get message 0 */
void actor_end_shield_flame(Obj *o, int drop);
/* gradual burning (gradual_burn.c): 0x81e50, 0x81eb0 (every frame), 0x82180 */
void actor_begin_gradual_burn(Obj *o);
void actor_update_gradual_burn(Obj *o);
void actor_end_gradual_burn(Obj *o);
/* electrify (0x825c0): lightning (particle 0x12a) on the bones of list 7, at most 8 */
void actor_electrify(Obj *o);
/* Die (0x838e0): every request it and what hangs on it own ends, no target, motion stopped,
 * brain input 0x2e cleared, ClGameObj's Die, the pickup drop (bad guys) or the player's death
 * view, the flames out */
void actor_die(Obj *o);
/* StruckBackAngleCalc::Update (0x82790): the recoil rotation for this frame - up over 0.15 s
 * and back over 0.4 s, about the axes the animation set names; a character turned to its
 * brain's target (flags +0x49c bit 17) also leans toward it, at most 10 units a second */
void actor_struck_back_update(Obj *o, float dt);
/* Update (0x843f0): the sector and scene checks, then for an active character the timers, the
 * recoil, breath, its path room, motion, the state controller, the brain, CAnimObj's Update,
 * blasts, pickups, the fire's damage, its light, a parent's bounding box. dt in seconds. */
void actor_update(Obj *o, float dt);
/* HandleMessage (0x85340): flames out (trigger 0x37), the shield flame (0x39), Ressurect (1),
 * Struck (3), anim input 10 (4) / 3 (0x36), a new position (0x0b / 0x2b), the hero's kill
 * (0x16), animation triggers (0x2d), off its parent (0x2f), a brain machine (0x31), bumps
 * (0x32 / 0x33); then CAnimObj's and, below 0x27, the brain's. Under script control (+0x464)
 * only Ressurect, the player's end trigger, footsteps and the brain's. */
void actor_handle_message(Obj *o, int type, Msg *m);
/* Init (0x82d70): CAnimObj's Init, the collision radius from the figure's box, the motion
 * reset, its fields' starting values, the collision scene registration */
void actor_init(Obj *o);
/* the water under it (0x81b60, the foot triggers 4 / 5): +0x530 = the water surface when its
 * ground triangle is water (material 6), flags +0x49c bit 11 when more than 2 deep */
void actor_water_check(Obj *o, const float foot[4]);
/* Sparks (0x80690): a ClSparksService request toward the last blow's point (at most 5 away),
 * with the particle and three sounds; for the hero `third` instead of `other` when `other` is
 * nearer the blow */
void actor_sparks(Obj *o, Obj *other, int particle, int s1, int s2, int s3, Obj *third);
/* the footstep's dust / splash (0x81120): a particle by the ground's material and the foot,
 * on the water's surface in water, only within 50 of the player camera (trigger_particle) */
void actor_footstep_particles(Obj *o, const float vec[4], int left);
/* SetActive (0x815f0): CAnimObj's, in / out of the collision scene on a change; switched off it
 * drops +0x49c bit 14 and goes back to its MotionManager's position and rotation */
void actor_set_active(Obj *o, int on);
/* the warg (ClActorWarg, Xbox vtable 0x1743c8): what it carries is active only while it is
 * (flags +0x111 bits 4 and 6), set before its Update (0x87760) and after its SetActive (0x87700) */
void warg_update(Obj *o, float dt);
void warg_set_active(Obj *o, int on);
extern const ObjClass warg_class;
/* CActor's class: Init, HandleMessage, SetPosition (CAnimObj's), Die, applyDamage */
extern const ObjClass actor_class;
/* Struck (0x849f0, message 3 = StruckByWeapon): the blow's direction / point, the back's
 * recoil, fire, the hero's hit bookkeeping (EnemyHit, usedAbility) and rumble, the anim
 * inputs for the blow's kind (6 the killing blow, 10 knocked back), then a zero-time update */
void actor_struck(Obj *o, Msg *m);
/* StruckByExplosion, the plain one (0x832f0) */
void actor_struck_by_explosion(Obj *o, int damage, float pressure, const float push[4]);
/* StruckByExplosion toward the camera (0x834b0), for a character hurt by a blast of type 9 / 10
 * (not the player, a type 2 or flags +0x110 bit 2) whose centre is hit_pos: nothing while
 * SetBlastThrowParams' speed is below 0, it is down (+0x49c bit 6) or already thrown (+0x4ee).
 * Near the blast (within 15 in x, y), with a speed above 0, the camera farther from the blast
 * than from it and the blast behind it as the camera sees it (under 45 degrees), it is thrown
 * at a point by the camera (6 to the side, 6 ahead or 3 up, at random) over speed / 4 seconds,
 * spinning (the params' spin), its speed scaled to the params' first value (less up to 10%),
 * anim input 0x2b; otherwise thrown along 1.5 x the push with gravity -2, input 0x2f. Then
 * input 0x13 when the push comes from behind, no lock target, message 0x16 to itself and the
 * rule argument 2000. */
void actor_struck_by_explosion_launch(Obj *o, const float push[4], const float hit_pos[4]);
/* SetStruckBackBoneRot (0x809f0): the recoil's tilt / twist toward `from` */
void actor_set_struck_back_rot(Obj *o, const float from[4], float tilt, float twist);
/* CActor::fireProjectile (Xbox 0x83a10): a shot of `type` from `start` (the player's own type for
 * the player); 1 when a projectile left (an arrow used) */
int actor_fire_projectile(Obj *a, const float start[4], int type);
/* its last call's working values, as the Xbox leaves them in its frame (for the oracle): path 0
 * nothing fired, 1 the straight shot (0xd4460), 2 the aimed one (0xd4500); the velocity, the aim */
typedef struct { int path; float vel[4], aim[4]; } ActorFireTrace;
extern ActorFireTrace actor_fire_trace;
/* EventManager::EventComboEndDamage (0xc6d10): every live, active bad guy within `radius`
 * of pos is struck by the player (StruckByWeapon, kind 4) */
void actor_combo_end_damage(const float pos[4], float radius, int damage);

/* ClWorld::isSectorActive (0x434b0; the sector table's +4 bytes), kept the other way round so
 * that every sector starts on: 1 = sector off. (ShowSector does not touch these: it only
 * switches what is drawn - sectors.h.) */
extern uint8_t world_sector_off[256];
extern uint8_t actor_breathing;     /* CActor::sbBreathing (Xbox 0x4382e8) */
extern uint32_t actor_ticks;        /* ClDisplayList::incrementActorTickCount (0x410540) */
extern float actor_clock;           /* ClClock::smTimeSec (0x4b8b9c) */

/* the figure's twice-pi used there (Xbox 0x438300, set at start-up) */
extern float actor_two_pi;

#endif
