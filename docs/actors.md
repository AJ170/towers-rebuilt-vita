# Actors and the frame

Status 2026-11-22: frame loop skeleton, brain state controller, CBrain, 14 services (all motion services incl. Throw and FaceZ, BrainFollow).

## One frame: CYoGameData::Update (PS2 0x11a0f0, 5.6 KB)

1. Debug keys, input (`ClPlayer` goodies, `CAnimStateController::Input` /
   `CBrainStateController::Input` for the player), pause handling.
2. `MessageManager::SortNextFrameList`, `ClBard::tick`, `ClScriptVM::tick`.
3. `ClPlayer::update`, `ClGameCameraObj::update`.
4. Managers: boulders, projectiles, pickups, particles, bodies, blasts, triggers, flocks,
   gibs; subtitles; rain / snow; decals; instanced animation; wind.
5. `CBrain::BrainsCommunicate` (not in Bard mode), scene registration pre-tick.
6. **Every object except the anim/brain machines (mask 0xffffcfff), in list order:
   `obj->Update(dt)` (vtable +0x0c), then `+0x101 &= 0x7f`.**
7. `ClEncounter::Update`, `HandleDeferredMessages`, `BrainsCommunicate`,
   `ServiceManager::HandleServices`, `HandleDeferredMessages` again (not in Bard mode).
8. A pass over the actor types (mask 0xc2000e: 1, 2, 3, 0x11?, 0x16, 0x17), path-room
   occupants, debug collision drawing, floating text.

## The actor block (~200 KB of MIPS)

| class | size | role |
|---|---:|---|
| CActor | 38 KB | Update 2.2 KB, HandleMessage 4.1 KB, Struck 4.6 KB, explosions, death, resurrect, movement checks, fire, blood/sparks |
| ClPlayer | 41 KB | the hero: input, camera, combos, upgrades |
| CBrain | 18 KB | AI: brains communicate, targets |
| ClTargetDetector | 22 KB | target choice |
| CPathRoom / PathMapManager | 24 KB | navigation |
| ClNoamFigure / ClNoamController | 38 KB | skeletal animation player |
| CAnimStateController / CBrainStateController | 3.9 KB | bridge from inputs to the state machines |
| EventManager | 7.5 KB | the binding-side "Event*" actions |
| MotionManager | 3.6 KB | object motion |
| CCollObj / ClCollision | 12.5 KB | collision |

## The state controllers (bridge between actors and machines)

`CBrainStateController` (0x44 bytes, same layout on PS2 and Xbox):
`+0x00` time limit of the state (random: state.f8 - state.f0c * SfRandf), `+0x08` actor,
`+0x10` inputs (u64), `+0x18` inputs last evaluated, `+0x20` inputs at the last change,
`+0x28` locked-out inputs, `+0x30` machine, `+0x34` brain, `+0x38` state, `+0x3c` previous
state, `+0x40` time in state. Update per frame: input 2 cleared when the actor's health < 1;
input 3 after state.f4 seconds, input 4 after the random limit (unless locked out); the
machine is evaluated only when the inputs changed (off screen only when the change hits
OFFSCREEN_CAUSEEVAL_BRAININPUTS); on a change the inputs keep PERSISTENT_BRAININPUTS only,
a new limit is drawn, the timer restarts; FRAMEWISE_BRAININPUTS are cleared every frame.
Masks (exe data): FRAMEWISE 0x0e8a07afff7ff9e6, PERSISTENT 0x0001400000000000,
OFFSCREEN_CAUSEEVAL 0x04008033ff4b81f6 (anim: 0x1d6c0090c3e00300 / 0x8000000000100080 /
0x4000d800d2000b6e).

`CAnimStateController` (~0x68 bytes): the same scheme plus the animation player
(`ClNoamController::SetNextAnim`) - ported with the animation system.

## Port order

1. Frame loop skeleton (`world_update`: step 6 + 7 with the ported parts) and the brain
   state controller (actor fields it reads: bit 15 of the word +0x494 points to = paused, GetHealth, +0x49c bit 8
   on screen).
2. CAnimObj / CEngineObj basics (position, rotation, matrices, SetActive), MotionManager.
3. EventManager actions used by the bindings (by call-site count).
4. CActor::Update / HandleMessage / damage, CBrain, ClTargetDetector.
5. The animation system (ClNoamFigure / ClNoamController) + CAnimStateController -
   depends on the animation data formats (formats session).
6. Collision and navigation (CCollObj, ClCollision, CPathRoom) - needs the world geometry
   format (formats session).
7. ClPlayer + input, camera.

## Services (2026-11-21)

MotionManager (+0x120 in script objects, +0x30 movement request, +0x34 heading request) only
files requests with the ServiceManager; the services do the work once per frame
(HandleServices: slots 1..0x27 in order). 42 service classes, ~87 KB: timers / countdowns,
motion (MoveToInTime, RotateToInTime, MoveForward, Follow, Face, FaceZ, Shake, Wobble, Jostle,
Throw, Component*), AI (BrainGoto, BrainFollow, PathFind, Range, DetectTarget), collision
(Obj2World, Weapon2World, Brain2World, Obj2Pathroom, LOS) and effects (damage, fades, burn).
Ported: the framework (src/game/world/service.c) + TimerService (slot 1) + CountdownService
(slot 0x25); `tests/services_check` scenarios. MoveToInTimeService (slot 0x10) + the
object transform, oracle `move_to`: 13 levels, 0 different (docs/verification.md).
RotateToInTimeService (slot 0x11, Xbox 0xc03e0) and FollowService (slot 0x13, Xbox
0xbff60), oracles `rotate_to` / `follow`. Xbox service handlers: the pointer table at
0x17b058 (13 handlers from 0xbf090 to 0xc2350).

### Service slots (ServiceManager::allocateServices; request type = slot)

| slot | service | slot | service | slot | service |
|---:|---|---:|---|---:|---|
| 0x01 | Timer | 0x0e | ComponentMotion | 0x1b | LOSCollision |
| 0x02 | ThrowMotion | 0x0f | ComponentRotation | 0x1c | ClAlphaFade |
| 0x03 | Range | 0x10 | MoveToInTime | 0x1d | ClDamage |
| 0x04 | Dir | 0x11 | RotateToInTime | 0x1e | ClContainer |
| 0x05 | Death | 0x12 | Shake | 0x1f | ClHeatHaze |
| 0x06 | BrainFollow | 0x13 | Follow | 0x20 | ClSparks |
| 0x07 | PathFind | 0x14 | MoveForward (never requested) | 0x21 | ClLightGlow |
| 0x08 | BrainGoto | 0x15 | Face (never requested) | 0x22 | Jostle |
| 0x09 | FaceLastDetected | 0x16 | FaceZ | 0x23 | Wobble |
| 0x0a | BrainAnim | 0x17 | Obj2PathroomCollision | 0x24 | ClRadiusDamage |
| 0x0b | BrainMaintainAnimState | 0x18 | Obj2WorldCollision | 0x25 | Countdown |
| 0x0c | DetectTarget | 0x19 | Weapon2WorldCollision | 0x26 | ClHelmsDeepDamage |
| 0x0d | Camera2WorldCollision | 0x1a | Brain2WorldCollision | 0x27 | ClGradualBurn |

"Never requested": no function in the PS2 executable files a request of that type (all
callers of Service::GetNewRequest checked); the services are registered and handled every
frame but their lists stay empty, so they are not ported. ComponentMotion is filed by
MotionManager::Move / Bump (Wobble and Jostle file their own services).
Ported so far: 0x01-0x0c (incl. all brain services), 0x0e (+ MotionManager),
0x0f, 0x10, 0x11, 0x12, 0x13, 0x16, 0x1c, 0x22, 0x23, 0x25.

Ported 2026-11-22 (services-rest, all oracle-checked on the real Xbox ServiceManager):
- ThrowMotionService (0x02; PS2 0x142e00 / Xbox 0xc2350, MotionManager::Throw 0x142600 /
  0xc29e0): path point += velocity, model spin integrated twice, the object sits at the point
  plus (0, 0, -3) turned by the spin, minus (0, 0, -3). The model orientation lives in the
  animation controller (CAnimObj +0x3d0; ClNoamController +0x60 PS2 / +0x54 Xbox): the port
  reaches it through `anim_hooks` (service.h), which the animation code fills in.
- FaceZService (0x16; PS2 0x143c10 / Xbox 0xc1710) with FaceZSReq::Stab (0xc14d0),
  LockToTarget (0xc12b0), GetStabPos (0xc1340), MotionManager::FaceZ (0xc27d0) / Stab. The
  ClPlayer statics it reads (stick, camera heading, pause, ranged lock, last dt, closest enemy,
  the player's brain / lock targets, ClBard::playerCanTrigger, the hero) are in `player_state`
  until ClPlayer is ported; gForcedPosition / gForcedFacing and the stab statics are globals.
  New actor fields on `Obj`: state2f4 (+0x2f4 / Xbox +0x2f0), follow_close / follow_near.
  StruckByWeapon is filed as deferred message 3 (fields on `Msg`). PS2 / Xbox differ in the
  stab: the Xbox only pulls the hero to the stab point when the target is down and within 5 in
  height, and ends the stab when the target gets +0x49c bit 13; the port follows the Xbox.
- BrainFollowService (0x06; PS2 0x1316c0 / Xbox 0xb6330), filed by CBrain message 0x25:
  messages 0x20 / 0x22 / 0x23 / 0x24 by the distance from the follower's last position to its
  leader (body +0x354 / +0x350 / +0x34c; Xbox +0x350 / +0x34c / +0x348), input 0x37 when the
  brain's target is too far from the leader.
- The LockHeading / UnlockHeading bindings now act on real FaceZ requests (checked).

Xbox ServiceManager: global at 0x46c870, built by allocateServices 0xc7b20 (slot i at
+0x32008 + 4i; e.g. Timer 0x49e87c, Throw 0x49e880, BrainFollow 0x49e890, FaceZ 0x49e8d0,
ClAlphaFade 0x49e8e8). Xbox Service layout: +0 vtable (entry 0 = HandleRequest), +4 head,
+8 manager, +0xc count, +0x14 type. TimerService handler 0xc2e20 (mission clock 0x4b8bb0).

## ClTargetDetector (2026-11-22, src/game/world/target.c)

Once a frame ClEncounter::PickTargets (Xbox 0x5a920) hands the detector (Xbox global 0x411510)
its attackers (enemies, the player's followers, NPCs) and targets (those plus props):
InitForPass (0x57a70: last pass's final target, attack-position push blended 0.8 / 0.2, brains
with flags 17 / 18 get no target), CreateTargetListForAttacker per attacker (0x59ee0: each
target's fitness by the attacker's targeting flags - default / encounter / archer / berserker /
target list / leader range / player melee / player bow / boss specials - into a 5-entry best
list; the player's closest enemy on the way), PickTargets (0x5a330: each attacker grabs its
best target's attack slots, bumping weaker attackers down their lists; each target then hands
out its slots (AssignTargets: attackers' count / close count / centroid, NegotiateAttackPos
pushes attackers apart), unassigned attackers fall back to their best entry, the four best
become the brain's candidates, enemy records with +0x11f re-check the other attackers
(CheckForAnnoyingAllies), FinalizeTarget).

Layout: Xbox detector +0x000 attackers (64), +0x100 targets (128), +0x300 assigned, +0x340 /
+0x344 counts, +0x348 bump counts, +0x448 position, +0x458 flags, +0x460 slots (128 x 8 x 0x14),
+0x5460 lists (64 x 0x88); the PS2 is 8 higher from +0x448. New actor fields (`Obj`): room
+0x2f0, the distances +0x320-+0x368, targeted_by +0x3b0, target_weight +0x3b4, attack_value
+0x3b8 (a float), ctrl_hold (animation controller +0x184); brain: centroid +0xf0,
attackers_close +0x12c. ClEncounter's lists and weights are in `encounter`, the enemy database
and path-room routes come through `enemy_record` / `nav_route` (target.h).

PS2 / Xbox differences (the port follows the Xbox): the Xbox was reworked - weights moved into
debug-tweakable globals ("TARGET/Target Push" replaces max_space_multiplier), NegotiateAttackPos
uses the nearest point on the attacker-target line and a normalized push, the archer / position
tests gained a (no-op x 1.0) "behind the target" test, DefaultEncounterFitness's lost-brain
factors look at the target's brain, ClEncounter sets ATTACKING_ME / CONTINUITY to 1.35 / 1.05
(PS2 1.15 / 1.15). Quirk kept: the closest-enemy test reuses the previous target's distance
when a target is rejected straight away (the original's loop variable doubles as it).

## The brain services (2026-11-22, src/game/world/ai_services.c)

Ported and oracle-checked: RangeService (3: distance bands to the target -> brain inputs 0xb-0x13 /
0x36, the "behind the target" message 0x1b for kind 3, the target's last seen position for kinds 1 /
2, the target-type inputs 0x27-0x2a / 0x3b; no target: input 0x15 + message 6, a 21 s cap on the
time without one), DirService (4: anim input 0x15 / 0x16 = target to the left / right),
DeathService (5: input 0x3f when the target died), DetectTargetService (0xc: empty in both builds),
BrainAnimService (0xa) / BrainMaintainAnimStateService (0xb), FaceLastDetectedService (9, with
CBrain::Face) and BrainGotoService (8: steer to a point / an object / the leader's side spot,
leading moving targets, side-steps and backing up, the animation-timed final slide, arrival
input 0x16 + a next-frame message). New: MessageManager's next-frame list (DeferFrameMessage /
SortNextFrameList, called at the start of world_update), the anim controller's locked-out inputs,
brain goto_pos / last_seen / no_target_time, RangeService's bands on `Obj`, and anim_hooks
time_left / total_time (the animation player's).

PathFindService (7, PS2 0x130b80 / Xbox 0xb6550, ported 2026-11-23 on top of the navigation
code merged from claude/gracious-cerf-444a39): the goal's room (the goal object's when it is
registered in rooms, else the room of the point); in the master's room the room-grid search
(PGPathFinding) gives the next waypoint; elsewhere the nearest door on the route table is the
target - where the straight line crosses it (pushed 2 units through when that is clear), else its
middle at floor + 3; a follower chasing its leader tries the leader itself when that finds no
way. Both builds agree (the Xbox moved the line-crossing test into a helper, 0xb61b0).

Collision services (ported 2026-11-23, coll_services.c; the level's collision world is
`coll_world`, NULL = none):
- Obj2WorldCollisionService (0x18, PS2 0x13e410 / Xbox 0xb9530; CreateRequest 0x13f020 takes
  the object types to collide with): for an active collidable object (+0x101 bits 2, 4, 6) the
  fall acceleration +0x2b0 (-0.3 a second, down to -1) is added to the fall speed +0x2b4 (down
  to -2). Unless the object stands in a good path room (actor types 1, 2, 3, 0x17) or has
  +0x464 set - the player with smPlayerTrueWorldCol always - a sphere of radius +0x2ac is
  moved from the last position (+0x130 PS2 / +0x140 Xbox) to the new one: each wall or object
  it penetrates bends the move along it (up to 4 times); a wall sends Collided (0x2b), an object
  CollidedPathroomOccupant (0x0c) to both. With +0x101 bit 1 a ray from the sphere's top
  falls by fall speed x 30 dt: free -> SetPosition there (+ animation input 8 for actors),
  ground -> the fall stops (0 / -0.1), SetSectorIndex, Collided with the triangle. The object is
  never moved when it hits something: its Collided handler (CActor, not ported) does that.
- LOSCollisionService (0x1b, 0x139b60 / 0xbc340, die condition 3): rays from the actor (+4
  up, one unit to either side across its heading) to the target; blocked -> brain input 0x1e.
- Camera2WorldCollisionService (0x0d): the Xbox's shared empty handler.
- Brain2WorldCollisionService (0x1a, 0x13a1e0 / 0xbad10, CreateRequest 0x13bbd0, die
  condition 3; request: step vector, flags, an object to leave out): can the actor step
  forward (bit 0, blocked -> brain input 0x1e), back (bit 1 -> 0x1f), left (bit 2 -> 0x20),
  right (bit 3 -> 0x21)? Left / right go across the vector, or with bits 6-7 = 1 / 2 round the
  target / leader on the circle through the actor (the vector's length as the arc, at most a
  quarter turn). In a good path room: blocked when the step leaves the room, ClearPath fails
  (the actor and the other object off the tiles, an occupied overlay made), it takes the actor
  past its lose distance from its leader while moving away, or nearer the player than
  acceptableDist2Player while moving towards it (not when the player is its target / leader,
  its target is a prop, or the player is invisible). Outside one: a ray (objects 0x80008a; the
  other object does not count). Nothing blocked -> input 0x25.
Gameplay databases (ported 2026-11-25, gamedb.c): world_load_level loads the seven DBDB assets
(tags 910-940, 960-980); `enemy_db_record(id)` / `weapon_db_record(id)` are getEnemyRecord /
getWeaponRecord (the first record with that id; -1 = none). CActor's enemy_id (+0x2f4) indexes the
enemy table (ranges, targeting weights, allies, HP, sounds, particles); the weapon table has the
blade extents ClSparks and Weapon2World use.

Damage services (ported 2026-11-25, damage_services.c; unported systems via `damage_hooks`):
- ClDamageService (0x1d; CreateRequest(other, master, rate, kind, decay) ends the pair's old
  request): rate x dt piles up on the master; each whole point is dealt through TakeDamage
  (vtable +0xac PS2 / +0xa8 Xbox) with the kind; the rate (an int) falls by decay a second,
  past zero too. The request dies when the other object goes inactive (+0x101 bits 4 / 6).
- ClRadiusDamageService (0x24; CreateRequest(master, target, radius, amount, kind, outside),
  RemoveRequestWithSenderAndMaster): the squared distance master - target against `radius`;
  in the zone (or out of it, with `outside`) the target takes amount x seconds every second.
- ClHelmsDeepDamageService (0x26, 17TOP1; enable / disableDamageDetection): a full HUD meter
  for `delay` s triggers the request's number (1) on one object, every frame after that; 3/4
  or more triggers it on another every frame; nothing while the clock is frozen / slowed or the
  bard sings.
- ClGradualBurnService (0x27): CActor::updateGradualBurn every frame.
- Obj2PathroomCollisionService (0x17, 0x1377e0 / 0xbc750, CreateRequest 0x139a50): once a
  frame for an active actor in a good path room (+0x111 bits 3, 4, 6; not +0x464), off its
  tiles, up to 8 rounds: a sphere from the last position to the new one against objects
  (types 0x80; the player 0x81000080; +0x49c bit 8 adds the actors); a warg also two spheres
  2.5 / 5 ahead along its body (+0x540 = where one hit). An oriented box puts it back along
  the box; anything else is pushed apart (ObjectVObjectCollision: overlap of the radii + 0.05,
  x 1.01, across the flat line, split by mass +0x2a8 - negative = never moves, the player
  10000 when 0x43b1d1 is set; the moved other gets +0x110 bit 3 and its own request is handled
  again this frame), unless a cliff enemy (+0x124 bit 9 and +0x49c bit 6) may not be;
  CollidedPathroomOccupant (0x0c) both ways. Then its room's walls (line, else circle; height
  0.5 / 1.5 with +0x49c bit 6 / 1 for a warg) and the walls of the room behind a door it went
  through: SetPosition out (16 directions) + CollidedPathroom (0x29, at once) - not the player
  with true world collision - or Cliffed (message 0x16, +0x49c bit 13, animation input 0x2e;
  the camera when its +0x4bc is the player) for a type 3 actor with +0x49c bit 12 at a soft
  wall whose current motion (+0x160) runs at a cliff edge. 8 rounds -> back to the last
  position. Back on the tiles.
New on `Obj`: grav / fall_speed (+0x2b0 / +0x2b4), sector_index (Xbox +0x11a) and `coll`, the
object's CCollObj part (left out of its own queries); prev_rot (Xbox +0x150), lock_target
(+0x4bc), cliff_cam (+0x526). CollObj: mass (+0x2a8). Msg: coll_pos / coll_normal / coll_tri.
Hooks (service.h `coll_hooks`): current_motion (the actor's motion object, for the cliff
check), cliff_camera (the player camera's event 6). PlayerState: immovable (0x43b1d1).

## The hero's progression (2026-11-25, src/game/world/progression.c)

ClPlayerStats (experience, levels, damage multipliers, pickups, healing, arrows), ClKillMeter
(the kill meter in its first 0x64 bytes), ClPlayerAbilities (the 40 bought moves, now and at the
last Commit) and the ClGameConfig accessors that keep them per hero (heroes 1-4: stats at Xbox
0x4ab598 + hero x 0x348, moves at 0x4ac5b0 + hero x 0x50; the port's `game_config`).
- Experience: `mission_experience` (+0x90, a float) grows by incrementExperience / an enemy's
  ENEMY experience (+0xa4) on awardExperience; the level is the last table entry the banked
  (+0x6c) + mission experience reaches (table 0x1b10b0: 0, 5000, 15000, 30000, 45000, 60000,
  65000, 70000, 80000, 100000; 2000 skill points per level). A level up sets +0x7c and, outside
  the front end, calls ClPlayer::onLeveledUp. Commit banks the mission and unlocks the
  "first time" items 0xd-0xf (level 4) / 0x10-0x12 (level 9) by hero.
- loadDB (on the first update) replaces the table from the upgrade database: records 0x2c-0x2f
  (__ABILITIES_LEVELMULT_*: the 15 per-level experience multipliers, raw) and 0x30-0x32
  (__ABILITIES_LEVELUP_*: levels 2-10, floats cut to ints); each only if its name matches.
- The kill meter: kills add 1.5 each (most 100); it falls by 10 x the grade's decay rate a second
  (records 0x28-0x2b give the grades' kill levels, tax, decay and get-hit rates); at 98 or more
  it becomes "perfect" for 10 s (ClPlayer::setPerfect, Xbox 0x43b191 = `player_perfect`);
  being hit multiplies it by the grade's get-hit rate.
- getPickupFromPickupClass (pickup classes 10-13): a random draw (SfRandf) and the player's
  health / arrows fractions choose healing (0 / 1), arrows (6 / 7), 8 or nothing (9).
- Moves: Aragorn's (and every hero's) start with 0-5, 10 and 16; ClDevConfiguration would
  override them by name, but the Xbox game has no developer configuration (always NULL).
Hooks (`prog_hooks`): the player actor's HP (getHP / setHP / getMaxHP, vtable +0x98 / +0x9c /
+0xa4; healDamage's raw add to +0x2fc), its arrows (+0x304 / +0x306), ClPlayer::onLeveledUp
(the level-up effect 0x1b7), the developer configuration (NULL = retail). The save game reads /
writes `game_config` (ported 2026-11-26 in gamedata.c: new game, load / save slot, Commit and the
mission progress; its first 0x1450 bytes are the Xbox's sCurrentGameData). The HUD reads the stats
directly.

## Actor classes: what depends on what (2026-11-21)

Actors come from CYoGameData::CreateActor for record types 0, 1, 2, 3, 0x17 and 0x20
(loadObjectInstance's switch). CActor (57 functions, 38 KB) derives from CAnimObj, which
derives from CCollObj -> CEngineObj; its brain CBrain (35 functions, 18 KB) sits at actor
+0x494 and owns a CBrainStateController at +0x20 (ported).

- CActor::Init already needs the animation player (ClNoamController's bounding radius ->
  +0x2ac), ClSceneRegistration and the MotionManager at +0x120.
- CActor::Update needs, besides CAnimObj::Update / UpdateAnimController and the brain:
  PathMapManager / CPathRoom (which room, occupied tiles, doors), ClSceneRegistration::tick,
  the particle, pickup and blast managers, the dynamic lights, ClEnemyDB records,
  ClWorld sector activity.
- CBrain::Update needs only: its body (+0x04) and the body's +0x49c status bits, +0x334 /
  +0x34c distances and flags; the player actor's position and +0x100 bits; its target
  (+0x98, +0x9c, +0xb4); the controller; AddTarget.

Port order inside this stage:
1. CBrain: constructor, Update, the small actions (Pause, Unpause, Stop, Goto / Follow /
   Stalk requests, Face, targets: AddTarget / SetTarget / FinalizeTarget / ForceTarget),
   with an `Actor` struct carrying only the fields the brain reads.
2. CBrain::HandleMessage (7.8 KB) and BrainsCommunicate (2.3 KB).
3. CAnimObj without the animation player (fields, SetActive, model orientation), then
   ThrowMotionService.
4. CActor: ctor / Init, damage (applyDamage, Die, Ressurect), HandleMessage, Struck* -
   then Update once navigation (PathMapManager) and the animation player are in.

## Blasts (2026-11-26, src/game/world/blast.c)

ClBlastManager is one of the managers CActor::Update needs: actors (and debris) ask
`blast_apply_to_pos` for the summed pressure, push and damage at their position each frame;
ClGameObj::Die, projectiles (boulders, lava bombs), the game mode and the Lua command SetBlast
call `blast_create`; the game loop calls `blast_manager_update(dt)`. Hooks (`blast_hooks`):
CActor::electrify (blast type 8 on actors with flags114 bit 9), ClGameSound::playSfx, the C
library's rand. Obj fields read: type (record type, for IMMUNE), flags114 bit 9, flags49c bit
16 (electrified), pos.

## Saved game data (2026-11-26, src/game/world/gamedata.c)

The front end calls gcfg_init_curr_game_data (new game) / gcfg_load_slot / gcfg_save_slot; the
mission end calls gcfg_commit(hero, 1) (0 = quit without keeping); the level loader asks
gcfg_clip_planes and the difficulty multipliers; the FMV player gcfg_fmv_played /
gcfg_set_fmv_played; checkpoints gcfg_set_respawn / gcfg_clear_respawn. On disk: savegame_write /
savegame_read / savegame_read_all / savegame_delete (SLOT<n>.SAV through plat_save_*; the Vita
backend is still to be written).

## Pickups (2026-11-26, src/game/world/pickup.c)

CActor::Update calls pickup_check_all(actor, position) for the player; ClGameObj::Die /
dropPickup and the Lua commands SpawnPickup / DropPickup / HandPlacedPickup call
pickup_generate; the level loader constructs the pool (pickup_construct +
pickup_add_to_free_pool) and the hand-placed ones (CYoGameData::createPickupObject, not ported);
every frame the pickups' Update and pickup_manager_update. The effects go through prog_hooks
(the player's health and arrows) and the hero's ClPlayerStats.
