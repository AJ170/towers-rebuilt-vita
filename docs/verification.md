# Verification: port vs original

Rule (same as in an earlier port): a ported function is "done" only when it gives the same results
as the original on many random and real inputs. Two independent oracles are available.

## Oracle 1: TooTawersRecomp (Xbox code, native on the PC)

`recomp/` (git-ignored) holds the user's own build of TooTawersRecomp: every x86 function of
`Default.xbe` lifted to C by xboxrecomp. Lifted functions have the shape `void f(void)` and
work on global guest registers (`eax`, `ecx`, `edx`, ..., `g_esp`) and a guest address space
(4 GB reservation; Xbox addresses map 1:1). `recomp_lookup(xbox_va)` returns any function
from the dispatch table (~22k entries).

Harness (`tests/oracle/oracle.c`, built on the PC only), working since 2026-11-20 - see
"Running the oracle" below:
1. Compile the test entry into the user's recomp build; `main()` hands over before the game
   starts (local patch).
2. Start the runtime's memory (guest RAM, kernel stubs) and load the bundle(s) a test needs
   into guest memory exactly as the game would (or call the original loader).
3. Per test case: write inputs into guest memory, push stack arguments, set `ecx` for
   `__thiscall` methods, call `recomp_lookup(va)()`, read back `eax` / `st0` and the memory
   the function may touch.
4. Run the port's function on a copy of the same memory image (`vmem` in an earlier port's
   terms: game structures keep their original 32-bit layout) and compare.

What needs mapping first: PS2 function (named) -> Xbox VA. See "Function matching" below.

## Oracle 2: Ghidra emulator (PS2 MIPS code)

As in an earlier port (`EmuScriptAsm.java`, `EmuObjUpdate.java`...), Ghidra's PCode emulator can
run single PS2 functions with the r5900 language from ghidra-emotionengine-reloaded. Useful
where the PS2 and Xbox builds differ, and for code the recomp replaced by hand. Slower,
and EE vector/VU0 instructions may not all be emulated - check per function.

## Function matching (PS2 named <-> Xbox VA)

Evidence, strongest first:
1. Debug/format strings referenced by both functions ("BFF size is...", error texts).
2. Same calls to already-matched functions (call-graph propagation from matched anchors).
3. Lua bindings: each `w*` function is registered with its script name string; the Xbox
   registration table gives the VA for the same name.
4. Constants, float literals, switch sizes, structure offsets.

Output: `tools/ghidra/ps2_xbox_map.csv` (`ps2_addr,ps2_name,xbox_va,evidence`).

## Running the oracle

```bash
python -I tools/recomp_patches.py recomp          # once per fresh clone (then generate.py)
export PATH=/c/msys64/ucrt64/bin:$PATH
cmake -S recomp/twotowers -B recomp/build-oracle -G Ninja -DCMAKE_BUILD_TYPE=Release -DLOTR_ORACLE_DIR=$PWD
cmake --build recomp/build-oracle
cd recomp/build-oracle     # its own folder: recomp/build may be in use (someone running the game)
LOTR_ORACLE=lua_table LOTR_BUNDLE="$(cygpath -w ../../disc/xbox/Worlds/01weat1.bfa)" ./twotowers_recomp.exe
grep lua_table: twotowers_log.txt                  # results go to the recomp's log file
```

The recomp sets up guest memory, kernel and stack, then `main()` hands over to
`lotr_oracle_main()`; the game never starts. Game data a test needs is loaded into free
guest RAM (script snapshot at 0x02800000, pointers patched like SetScriptData). The port
reads the same bytes through `src/game/vm.h` (`vm_base` = guest memory).

| test | original (Xbox) | port | result |
|---|---|---|---|
| lua_table | luaH_getstrfast 0xb4b00, luaH_getstr 0xb4ac0 | src/game/script/ltable.c | 14/14 levels, ~57,000 cases, 0 different |

Lesson from the first run: the call-graph matcher had paired these two PS2 functions with
the wrong Xbox functions (0xb4fc0 = tonumber helper, 0xb52b0 = less-than). Single-vote
("weak") pairs in `ps2_xbox_map.csv` are only hints; every pair used for a test is checked
first and then recorded in `tools/ghidra/verified_pairs.csv`, which the matcher applies
before anything else.
| lua_exec | luaD_call 0xa02e0 (-> luaV_execute 0xb5400, table/object helpers) | src/game/script/{lvm,ldo,ltable,lobject}.c | 14/14 levels, ~119,000 calls (every Lua function x 4 argument sets), 0 different |

`lua_exec` details: library calls (LIBCALL) go to a stub returning 0 on both sides (the
original's table points at Xbox 0xd3ba0 `xor eax,eax; ret`). Compared: whole snapshot image
(dead stack excluded), L->top, instruction counter (Xbox 0x43ba58). Accepted difference:
value words of nil / call-mark objects (the original stores C-stack addresses of its
CallInfo in marks; PUSHNIL writes only the tag, so "dirty nils" carry them into tables -
never read). **Gap:** ~2,000 cases where the port raises a script error are not run on the
original (its error path exits the program without a handler); most are caused by the
test's own arguments (e.g. a class table passed as `self`).

Without the oracle: `build/pc/script_check <root> WORLDS` runs every function of every
level bundle through the port alone (PS2 and Xbox; ~520,000 calls in 8 s).
| lua_api | lua_gettop/type/tonumber/tostring/pushnil/pushnumber/pushstring/getglobalfast (Xbox 0x9f210-0x9f420, paired by votes over the 462 binding call lists) | src/game/script/lapi.c | 14/14 levels x 20,000 random 12-call sequences (3.36 M calls), 0 different |

`lua_api` limits: number-to-text conversion (luaV_tostring) is not run on the original - its
sprintf needs the Xbox C runtime start-up (locale tables), which never runs in oracle mode;
random indices are kept inside the Lua stack and pushes below stack_last (outside both
sides read the lua_State header / overflow without a protected call - same crash in both).
Not covered yet: lua_settop, lua_gettable, lua_next, lua_getglobal, lua_call (no binding
calls them; ClScriptVM does - tested with the event dispatch).
| script_dispatch | ClScriptVM::RegisterEventHandlers 0x9e0b0, CallEventHandler 0x9e9d0 (Xbox-layout objects and CMsg built in guest memory) | src/game/world/scriptobj.c | 14/14 levels: 4,154 registrations, 13,776 event calls (random message contents, all 3 callback kinds for events 9/10), 0 different |

Not oracle-tested (native structures with no byte twin): the object registry and the
MessageManager queue - covered by `build/pc/world_check <root> WORLDS` (all levels start:
objects created, handlers registered, OnInit delivered and run, 0 script errors).
| machine_build | the whole construction: Xbox ctors (0xf1c60 / 0xf1ca0), CAnimMachine::Init 0x526a0, brain Init (vtable), the scripts' OnInitAnim/BrainMachine and the 13 real construction bindings, memory from the Xbox bump allocator pointed at a test arena | src/game/world/machine.c | 14/14 levels: ~9,400 states, ~22,000 rules (bytecode + branch lists), ~141,000 transitions compared field by field, 0 different |

`machine_build` notes: 31 branch probabilities differ by 1 ulp - the Xbox's x87 sums the
weights in extended precision, the PS2 (and the port) in single precision; accepted and
counted. The test sets the Xbox "in front end" flag (0x1bb2a8) to 0, as a running level has.
Machine field offsets are the same on PS2 and Xbox (+0x170...), except the handler mask
(PS2 +0x160, Xbox +0x16c).
| machine_eval | CAnimMachine::EvaluateStateRules 0x528a0, EvaluateGeneralRules 0x52960, CBrainMachine::Evaluate 0x55980 (-> EvaluateRuleFull 0xc8810, SfRandf 0xf8980) on the machines built by machine_build | src/game/world/machine_eval.c | 14/14 levels: 480,000 evaluations (random state, sparse random 64-bit inputs, same SfRandf seed), 0 different; ~37% changed state, ~3,000 drew a random number |

`machine_eval` runs without an animated object, so the state-change messages (which need
actors) are not compared yet; the general rules' messages are queued with a NULL target on
both sides and not compared.
| brain_ctrl | CBrainStateController::Update 0x55d20 (-> CBrainMachine::Evaluate) on the machines built by machine_build, with a fake Xbox-layout actor (status pointer at +0x494, vtable slot +0x98 = 0xd3ba0 / 0xfa737 for health 0 / 1) and brain (+4 -> body, +0x49c on-screen bit) | src/game/world/controller.c | 14/14 levels: ~436,000 controller frames (12-frame runs, random inputs injected, random dt, paused / health / on-screen varied), 0 different |

`brain_ctrl` notes: ~19,000 random time limits (`state.f8 - SfRandf() * state.f0c`) differ
between the Xbox (x87 extended precision; near zero this can be many ulps) and the PS2 /
port (single precision); each such case is checked exactly - the Xbox value must equal the
extended-precision result and the port's the single-precision one for the same random
number. Both message queues are cleared between runs (every frame queues a state message).
The oracle now builds in `recomp/build-oracle` so that `recomp/build` can be in use.

| test | original | port | result |
|---|---|---|---|
| move_to | MoveToInTimeService::HandleRequest 0xbfc90 on a hand-built Xbox request (layout in service.h), the level's script objects built by createScriptObject 0xf1b00, positions set via the Xbox vtable SetPosition +0x28 | src/game/world/service.c, transform.c | 13/13 levels with objects (21orth2 has one script object): 3,000 requests each (own random cases per level), ~108,000-113,000 frames, 0 different in position, matrix, velocity, elapsed time, dead flag |

`move_to` notes: random start / target / duration (incl. 0) / easing 0, 1 and an unknown
value 2 / die condition / trigger, point and follow-an-object targets, random dt. ~16-20
requests per level finish one frame earlier on the Xbox: the finish test
`duration < elapsed + dt` is added in x87 extended precision and is true there while the
single-precision sum is exactly equal; each such case is checked exactly. Positions use a
2e-5 relative tolerance (sinf vs x87 fsin for easing 1).

| test | original | port | result |
|---|---|---|---|
| rotate_to | RotateToInTimeService::HandleRequest 0xc03e0 (found through the Xbox service handler table at 0x17b058; Ghidra had not made it a function), rotations set via SetRotation +0x2c | src/game/world/service.c | 14/14 levels: 3,000 turns each (about half wrapping round through +-pi), ~103,000-110,000 frames each, 0 different in rotation, matrix, velocity (incl. w), elapsed time, dead flag; 13-27 finish-boundary cases per level checked exactly |
| follow | FollowService::HandleRequest 0xbff60, target objects and target points, moving targets | src/game/world/service.c | 13/13 levels with objects: 3,000 requests each (~600 to a point), ~267,000-276,000 frames each, 0 different in position, matrix, speed, dead flag; 2 arrivals in all one frame apart with the distance on the stop line (accepted, counted) |

`rotate_to` notes: random start and target angles in [-3.5, 3.5] (about half the turns wrap
round through +-pi), w 0 / 1, the same duration / easing / die / trigger mix as move_to.
Rotation and matrix 2e-5 relative. The velocity of sine-eased turns in their last frame is
sin(~pi) ~ 0 and is compared with an error bound for a few ulps of pi in the argument
(2 pi * 1000 * 1e-6 * pi/2 / duration); turns of duration 0 give the same inf / NaN velocity on
both sides. Neither side's CreateRequest clears the velocity, so the test zeroes both.
The rotation's w (CEngineObj +0xdc / +0xec) is 1 on every object.

`follow` notes: random accel 0.5-50, top speed 0.5-20, range 0-5, lifetime, die conditions
0 / 1 / 4, 1 in 5 to a fixed point, 1 in 3 with a target that moves every 1-10 frames.
Position 1e-4 relative; the speed 1e-4 relative or, near arrival where it becomes
(distance left) / dt, within the position tolerance divided by dt. Positions drift apart
inside the tolerance over a long follow, so an arrival can come one frame apart when the
distance sits on the stop line (range + 0.1): accepted only when the arriving side's
distance is within that tolerance of the line (2 cases in ~3.5 million frames).
All three motion tests seed their random cases from the level name.

| test | original | port | result |
|---|---|---|---|
| comp_motion | ComponentMotionService::HandleRequest 0xbfa60 (requests as MotionManager::Move files them) | src/game/world/service.c | 14/14 levels: 3,000 requests each (~20% stopped midway), ~222,000-230,000 frames each, 0 different in position, matrix, velocity, acceleration, stop bit, dead flag |
| comp_rotation | ComponentRotationService::HandleRequest 0xc0230 | src/game/world/service.c | 14/14 levels: 3,000 requests each, ~222,000-230,000 frames each, 0 different in rotation, matrix, velocity, acceleration, stop bit, dead flag |

`comp_motion` / `comp_rotation` notes: random velocity, acceleration (1 in 3 zero), w 0 / 1,
speed cap 2000 or 1-40, lifetime 0.05-4 s, die condition 0 / 1, trigger, "stop" at a random
frame. Positions 1e-4 relative (a coordinate passing near 0 keeps the rounding of large
steps). The velocity's w is reset to 1 only when the cap applies; with no acceleration the
speed stays exactly on the cap and the x87 vs single-precision length decides - 40-70 such
frames per level, accepted only when x, y, z agree and the speed is on the cap.
The matrix tolerance (all motion tests) is scaled by the largest angle: the matrix holds
sin / cos of the angles, and after fast spins (hundreds of radians) the angle's relative
rounding becomes an absolute error of that size in the matrix.

| test | original | port | result |
|---|---|---|---|
| shake | ShakeService::HandleRequest 0xc0f00 (offset matrix at Xbox +0x20) | src/game/world/service.c | 14/14 levels: 3,000 requests each (~14% stopped), ~119,000-126,000 frames each, 0 different in offset matrix, amplitude, elapsed time, dead flag; every object's starting offset matrix is the identity on both sides |
| wobble | WobbleService::HandleRequest 0xc0b90 | src/game/world/service.c | 14/14 levels: 3,000 requests each, ~159,000-165,000 frames each, 0 different |
| jostle | JostleService::HandleRequest 0xc07c0 | src/game/world/service.c | 14/14 levels: 3,000 requests each (half with a pivot height), ~38,800 frames each, 0 different; 69-101 finish-boundary cases per level |

`shake` / `wobble` / `jostle` notes: random starting offset matrices (1 in 3 not the identity,
to check the restore), random object rotations, directions and strengths. Offset matrices
1e-5 (shake) / 1e-4 (sine-based) relative. Wobble and jostle need three Xbox start-up
constants (2 pi at 0x43bb54, pi/180 at 0x43bb58 / 0x43bb5c) that the game's static
initializers set; the oracle now runs those initializers (0x110ed0, 0x110f30, 0x110f70).
Jostle always lasts 0.25 s, so at 60 frames per second the finish test lands on the x87
boundary (as in move_to) in ~3% of the runs; each such case is checked exactly.

| test | original | port | result |
|---|---|---|---|
| events | the Xbox binding functions from m_aLibFunctions (Trigger 0xa6300, ObjGetPosition 0xaaf90, Activate 0xa4330, Deactivate 0xa4390, GetGlobal 0xa6810, Bump 0xa46c0, EnableZLockHeading 0xd3ba0, GetRotation, GetHeadingObj2Obj 0xb07e0, Random 0xa6260, SetRenderOffset 0xb2320, SetAlpha, SetRenderable, SetInvisible) called on the level's script snapshot, objects registered in both object tables (Xbox: CYoGameData* at 0x8d2484, table +0x84, keyed by the name hash at object +0x14) | src/game/world/events.c | 14/14 levels: 20,000 calls each (14 bindings), 0 different in results, stack size, active / renderable / invisible bits, offset matrices, the random seed and queued messages (type, target, sender, number) |

`events` notes: random object names (1 in 12 unknown, except where the original
reads through NULL), random numbers, 1 in 15 calls with a wrong argument count, random
active bits before each call. Not compared yet: Wait / MissionTimeWait (they file a timer
in the Xbox ServiceManager, which the oracle does not build) and Lock / UnlockHeading (they
only change a FaceZ request, not ported). DisableZLockHeading is the same empty function as
EnableZLockHeading.

`events` (batch 2) notes: the Xbox again needs start-up constants - 180/pi at 0x43b974
(GetRotation) and 0x43b97c, pi/180 at 0x43b9a8 (SetRenderOffset), 2 pi at 0x1d9968 (the
heading helper 0x189f0); the oracle runs their initializers (0x1104d0, 0x110510, 0x110590,
0x108840). Both builds compute GetHeadingObj2Obj with the same cheap octant approximation,
not a real arc tangent. Names are drawn only from objects that have one: many script objects
have an empty name and are found by hash only. A test bug found on the way: the Xbox object
table was first placed on top of the copied records (the earlier `events` run is
superseded by this one).
| test | original | port | result |
|---|---|---|---|
| alpha_fade | ClAlphaFadeService::HandleRequest 0xbf090 (Xbox vtable 0x17b03c, installed at ServiceManager +0x32078 by the ctor 0xbef70) | src/game/world/service.c | 14/14 levels: 3,000 requests each, ~126,000-130,000 frames each, 0 different in alpha, lifetime, dead flag and trigger messages |

`alpha_fade` notes: random start (-0.5..1.5), rate (-2..2), duration (incl. 0), trigger
(incl. 0, which is still sent), and the "shows alpha" flag bits 8 / 5 at random. Alpha 2e-5
relative (the x87 sums the rate in extended precision frame after frame). The AlphaFade
binding itself is not called through the Xbox here: like Wait, it files the request in the
Xbox ServiceManager, which the oracle does not build.

| test | original | port | result |
|---|---|---|---|
| brain_update | CBrain::Update 0x54450 (found as the only caller of the brain controller update) on an Xbox-layout brain with its controller at +0x20, fake body / player / target / leader actors, the player at 0x43b15c and acceptableDist2Player at 0x43b1c4 | src/game/world/brain.c | 14/14 levels: ~290,000 brain frames (12-frame runs on every brain machine, random targets, leader, timers, flags, distances), 0 different in controller inputs / state, distance to the player, lost flag, delayed input and its target, keep-target timer and value, weighting timer, alert timer and the target candidates (AddTarget) |

`brain_update` notes: the CBrain layout matches the PS2 up to +0xb4 and is 8 bytes lower on
the Xbox from +0xd0 on. The actor's +0x494 is the brain itself: the "controllers paused" bit
found for brain_ctrl is the brain's own paused flag (bit 15 of its first word). The target
setters (SetTarget / FinalizeTarget / ForceTarget ...), Pause / Stop and WantedTarget /
MaxAttackers are ported but only AddTarget is compared so far (through the delayed target).

`brain_update` (messages): the test now also delivers a random brain message before every
other frame (0x1a, 0x1b, 0x1c SwungAt, 0x1d, 0x20, 0x22, 0x23, 0x24, 0x26, 0x2d; random
sender, leader moving or not, brain flag bits 17 / 18 / 21) to CBrain::HandleMessage on
both sides (Xbox 0x552d0): ~145,000 messages over the 14 levels, 0 different (leader,
attacker, target weighting, delayed input / target, keep / force flags, target values,
the 0x26 counter, FinalizeTarget's counter). Not compared: 0x25 (it files a
BrainFollowService request in the Xbox ServiceManager). Two helper checks were added on the
way: `octant` (the Xbox heading helper 0x189f0, 100,000 headings) and `side` (the Xbox
leader-side test 0x541e0, 20,000 cases), both 0 different. The brain test must run the
2 pi start-up initializer too - without it every Xbox heading is 0.

| test | original | port | result |
|---|---|---|---|
| brains_comm | CBrain::BrainsCommunicate 0x54e70 (found by its stores of the side choice into brain +0x110) on synthetic actors of types 1-3 in Xbox-layout type lists (CYoGameData* 0x8d2484, list heads at +type*4, +0x10 links to the next object's +0x10) | src/game/world/brain.c | 20,000 rounds, ~22,800 leader groups, ~30,000 side choices, 0 different in every brain's side value (told or not). The test builds its own actors, so the level does not matter. |

`brains_comm` notes: random leaders (actor or not, any heading), 4-13 actors with random
types, active / health / +0x464 flags and leaders, at most two followers per leader. The
original writes its distance tables one slot off: harmless with up to two followers (both
builds agree), but with a third the Xbox overruns into its own group count and loops over
garbage groups - in the oracle it crashes reading a group leader from its return address
(LOTR_BC3=1 reproduces it). The PS2 instead lets the 3rd / 4th followers' left distances
overwrite its right-hand table; the port follows the PS2. A first reading of the Xbox
decompile suggested the two builds also differ with two followers - wrong: the decompiler
showed the start value 100 where the real distances are read.

| test | original | port | result |
|---|---|---|---|
| anim_keys | SampleQuaternionStream (Xbox 0x18270, PS2 0x1a0d70) and SampleTranslationStream (Xbox 0x27b70, PS2 0x19f2b0) | src/game/anim/keys.c | 4,000,000 samples on random streams (unit-quaternion keys, sorted ticks, some equal ticks, 0 / 1 / 2-61 keys), 40 per stream with the cursor carried over (forward, reverse, jumps, loop on / off): cursors always identical, 0 different. |

`anim_keys` notes: about 60 % of the values are not bit-identical because the Xbox decodes
and blends in x87 extended precision while the PS2 and the port use single precision.
Rotation components are compared with an absolute 1e-4 (largest difference seen 6.5e-6;
the rebuilt w = sqrt(1 - x^2 - y^2 - z^2) magnifies rounding when w is near 0).
Translations: absolute 1e-4, or relative 2e-6 for the values past the last key, which the
original does not clamp and so extrapolates to thousands of units. Equal key ticks give NaN
on both sides (~1 % of components in the test). The test uses its own streams, so the level
does not matter; real animation data is checked with the pose step.

| test | original | port | result |
|---|---|---|---|
| anim_pose | per-bone rotation (Xbox 0x2bcd0) and translation (0x2c640) with the plain flags; whole skeleton through the hierarchy 0x2ca60 on a figure built in guest memory, its wrapper table filled at random from the plain wrappers 0x2dff0-0x2e450 | src/game/anim/pose.c | 14 levels, 174 animation sets (every tag-150 set of each level), ~1,265,000 bone samples and 13,368 whole skeletons, two random animations of the set at random times, random blend weight, 1 or 2 states, loop and reverse flags: 0 different, cursors always identical. |

`anim_pose` notes: largest relative difference 4.2e-6 for rotations, 1e-6 for translations,
1.3e-4 for bone matrices (tolerance 1e-4 / 1e-4 / 1e-3; the matrices multiply five 4x4
matrices down chains of up to ~60 bones, in double-backed x87 on the Xbox side). About 40 %
of bone samples are not bit-identical (same cause as `anim_keys`). The stream tables are
built in the test the way the samplers read them ({rotation keys, rotation cursor,
translation cursor, rotation count, translation count}); the real builder,
ClNoamFigure::StartAnimation, is the next step. To check: the Xbox's R(q) is the transpose
of `quat_mat` in tools/formats/anims.py, so the glTF export may turn bones the other way.

| test | original | port | result |
|---|---|---|---|
| anim_figure | ClNoamFigure StartAnimation (Xbox 0x29da0), BlendAnimation (0x2a200), UpdateTime (0x28310, the recomp's unpatched copy), UpdateBlending (0x28600) on a figure in guest memory | src/game/anim/figure.c | 14 levels, 176 animation sets, 417,600 calls (about 83,000 starts, 84,000 blends, 250,000 frames) in random sequences: all sync modes, forward and reverse speeds, loop on / off, empty and missing slots, the second-set bit, overlay timers; every playback field, both states and both stream tables compared after each call: 0 different. |

`anim_figure` notes: the recomp replaces 0x28310 with a version that keeps tick fractions
between frames (smoother play at other frame rates); the test calls the original
generated code instead. The Xbox works out ticks and blend-sync times in x87 precision
(double in the port) and cuts them through a 64-bit integer keeping the low 32 bits, so a
huge out-of-range sync value gives the same odd tick as the original. The PS2 uses single
precision here and can be one tick off the Xbox (20 x 1.3: 26 against 25); the port follows
the Xbox. Root positions at the start and end of each animation match to 1e-5.

| test | original | port | result |
|---|---|---|---|
| anim_lip | BlendLipAnimation (Xbox 0x2a0a0); per-bone rotation 0x2bcd0 and translation 0x2c640 with the lip flag (as the jaw wrappers 0x2c4f0 / 0x2c9a0 call them), slerp 0xf8680; with StartAnimation / BlendAnimation / UpdateTime / UpdateBlending in between | src/game/anim/lip.c | 14 levels, 128 animation sets with jaw bones, 409,600 calls in random sequences (20,619 lip starts, 143,090 frames, 163,826 jaw-bone poses, 109,002 of them driven by a lip animation: 60,250 fading in, 48,254 full, 498 fading out); figure, both states, body and lip stream tables and the posed values compared after every call: 0 different. |

`anim_lip` notes: largest relative rotation difference 2.4e-7 (tolerance 1e-4), translations
bit-identical. Lip starts are steered to animations that have keys for a jaw bone, and half
of them start near the animation's end so the fade-out is reached. The second animation set
is the same set in the test, so it does not show which set the jaw lists are read from (the
Xbox reads them from the first set, +0x58, in the start function).

| test | original | port | result |
|---|---|---|---|
| anim_head | calculateHeadBoneQuat (Xbox 0x28ff0), the turn-speed limit 0x29970, canDoHeadTracking 0x29c40, and the head bone's rotation through 0x2bcd0 with flag 13 during real playback (start / blend / frames in between) | src/game/anim/head.c | 14 levels, 59 animation sets with a head block and a head bone; 34,793 aims (9,668 inside the limits), 34,793 turn limits (20,656 slowed), 11,731 canDoHeadTracking, 10,879 head-bone poses (6,927 changed the remembered rotation): 0 different. |

`anim_head` notes: the character is a stand-in object in guest memory (flag bit 9 at +0x124,
the "frozen" byte at +0x464, the look-at target through +0x494 -> +0x98 -> +0xf0, the
plain case of CActor::getHeadTargetPos); the world, parent and skin matrices are random
rigid transforms. Half of the aims use the skeleton's own axis codes and limits, half
random valid codes and limits up to 200 degrees (written into the set, read by both
sides), so every axis combination and the +-60 / +-90 degree clamps are reached. The test
first runs the game's start-up routine 0x109930 for the degree factor (0 until then) and
checks it equals the port's. Largest relative differences: aim 3.3e-5 (tolerance 1e-3: an
acos near 1 amplifies rounding), turn limit 1.2e-7, head bone 4.0e-7.

| test | original | port | result |
|---|---|---|---|
| anim_twist | per-bone rotation 0x2bcd0 with flags 14 / 15 (attack twist, axis code figure +0x88, angle +0x8c) and 12 (the character's recoil rotation +0x514) on the back bones during real playback | src/game/anim/pose.c, head.c | 14 levels, 105 animation sets with back bones, 65,673 back-bone poses (10,439 twisted, every axis code 1,669-1,831 times; 15,778 with the recoil; 23,111 on a second back bone): 0 different. |
| anim_bones | ConfigureBoneJumpTable 0x2e6d0 (the per-bone wrapper table at +0x5e4) and every bone posed through it | src/game/anim/bones.c | 14 levels, 174 animation sets, 69,600 tables (3,070,000 bone entries: 2,858,971 plain, 38,561 lip, 59,775 back, 3,626 head, 109,067 rest rotation; 493,868 without translation) during random playback with the lip / character / "simplified" switches changed; 1,026,472 bones posed through both tables: 0 different. |

`anim_twist` / `anim_bones` notes: largest relative differences 1.8e-7 and 2.7e-6. The
attack twist's axis and angle come from canDoAttackRotation, which needs the character, so
`anim_bones` clears the animations' attack byte (+0x3c) in its copy of the set and the
twist branch of the table is checked by reading only (its wrappers' flags were read from
the code: 0x2e450 / 0x2e490 one animation, 0x2e4d0-0x2e690 two). A looping blend into an
empty animation slot (length 0 or -1) never finishes its frame, in the original and the
port alike; the tests do not loop empty slots (the game never does).

| test | original | port | result |
|---|---|---|---|
| anim_root | CalculateRootBoneTranslation (Xbox 0x286b0) after UpdateTime / UpdateBlending, as ClNoamFigure::Update runs them | src/game/anim/figure.c | 14 levels, 174 animation sets, 250,304 frames (3,281 with a looping animation wrapping round, 9,091 blending two) during random playback (all speeds and sync modes, looping or not, the second-set bit, some blends started near the end); the movement total at +0x540, the remembered root positions and the key cursors compared every frame: 0 different. |

`anim_root` notes: largest relative difference 6.1e-5 (tolerance 1e-4; the total grows
frame by frame, so the test copies the Xbox's total back to the port each frame and checks
one frame's step). The root-motion scale +0x538 is 1 in two thirds of the runs, random
0.2-2 otherwise.

| test | original | port | result |
|---|---|---|---|
| anim_update | ClNoamFigure::Update (Xbox 0x2b420: UpdateTime, UpdateBlending, UpdateTriggers 0x2a610, the sound triggers 0x2ab50, CalculateRootBoneTranslation), run with TT_NO_ANIMCARRY=1 | src/game/anim/triggers.c | 14 levels, 172 animation sets, 123,969 frames of random playback; every trigger compared in order with the type-0x2d messages HandleAnimTrigger (0x25e80) posted to the Xbox MessageManager: 15,645 blend done, 10,446 end, 15,950 near end, 2,941 data, 28,257 sound (random pick and volume), 2,072 marked tick; also the data-trigger list, the random seed, the root movement and all playback fields: 0 different. |

`anim_update` notes: the triggers are read back from the Xbox message pool (0x43C628 + 8,
0x80 bytes a slot; trigger type at +0x30, value +0x38, sound id +0x24, its second word
+0x28, volume +0x2c, anim +0x3c, data +0x40). Only real animations are played: an empty
slot makes the original read an animation header at address 0 (unmapped on a real
Xbox). The tick-list trigger (type 8) never came up. A frame's root step is allowed
4e-6 of the root positions' size on top of the usual tolerance: a blended-in animation
whose time went negative samples far past its last key, where the two sides round the
extrapolated position differently (as in `anim_keys`).

| test | original | port | result |
|---|---|---|---|
| anim_ctl | ClNoamController GetPosition (Xbox 0x25a80), Update (0x26ae0) with attached objects moved through CEngineObj::SetPosition (0x977a0), attach / detach / clear-bard (0x26140 / 0x261c0 / 0x26210); run with TT_NO_ANIMCARRY=1 | src/game/anim/controller.c | 14 levels, 172 animation sets: 13,957 GetPosition calls (13,481 with root movement, 3,436 during a linked-animation blend; random position, rotation, facing), 83,311 controller frames during random playback (15,142 attached-object moves, the character's skip flag now and then, no character at all in a fifth of the runs), 12,691 list operations: 0 different. |

`anim_ctl` notes: largest relative difference 3.8e-6 (tolerance 1e-5). The attached
objects are bare engine objects in guest memory whose vtable points at the real
CEngineObj::SetPosition.

| test | original | port | result |
|---|---|---|---|
| anim_state | CAnimStateController Update (Xbox 0x53170), SetAnimMachine (0x53560), ForceState (0x53000), each anim machine of the level driving a controller, a stand-in character (actor / on-screen flags, speed base and variation) and a real figure through CAnimObj::SetNextAnim (0x86580) | src/game/anim/animstate.c | 14 levels, 25,800 controller steps (random inputs, lock-outs, time limits, waits, parry index), 2,975 animations started or blended into; the controller, the figure, the AnimStateCallBack messages in order, the random seed and the parry index compared after every step: 0 different. |

`anim_state` notes: ForceState and SetAnimMachine pass the state's animation to the figure
unchecked, and the game's machines only name animations of their own set, so the test forces
only states the chosen set can play (an unplayable one makes the original read past the set
and crash). The state's Update / OnEnter / change callbacks are compared field by field; this
found the port's AnimStateCallBack sending them to the animated object instead of the machine.

| test | original | port | result |
|---|---|---|---|
| anim_trigmsg | ClNoamController::HandleAnimTrigger (Xbox 0x25e80) | src/game/anim/controller.c | 100,000 rounds of random triggers, controllers (linked or not) and characters (none, animated object, under script control, the player): 176,751 trigger messages compared field by field in queue order, 1,270 linked animations ended, the linked state after each round: 0 different. |
| anim_obj | CAnimObj Update (0x86680, its SetPosition 0x865d0 through the vtable) and HandleMessage (0x86160) on a real controller and figure, with a stand-in anim machine and brain | src/game/anim/animobj.c | 14 levels, 172 animation sets: 61,537 frames (activity flags, root-movement scale, facing, playback) and 30,879 messages (end / data / near-end triggers incl. the parry and linked cases, 0x2b, 0x30); the object's position and matrix, the controller's position and facing, the hit timer, the state controller's inputs and the brain's input 5 compared after every step: 0 different. |

`anim_obj` notes: largest relative difference 2.4e-7. The bounding-box virtual
CCollObj::SetPosition calls is a stub on the Xbox side, and the port's object has no
collision part, so its UpdateBoundingInfo does nothing (that is checked by `anim_bounds`);
ClGameObj::HandleMessage after CAnimObj's own cases runs on the Xbox (the stand-in object has
no script handlers) and is a NULL hook in the port.

| test | original | port | result |
|---|---|---|---|
| anim_init | CAnimObj::Init (Xbox 0x863a0) with ClGameObj::Init 0x8c470, the controller's constructor 0x26a30 and init 0x25980, the figure's constructors 0x2b9a0 / 0x29ca0 and set-up 0x28030 (with the real ConfigureBoneJumpTable 0x2e6d0), on the game's allocator | src/game/anim/animobj.c, controller.c, figure.c | 14 levels, 174 animation sets: 696 inits (random position, heading, flags, leftovers in +0x448 / +0x464; 392 of the optional assets missing): the object's fields, the controller (client, matrix, facing, angles, position, attachments), the state controller's link, the figure's fields (set, bones, states, speed, root scale and movement, head rotations, box, owner, mesh and assets, the tables there and empty) and 61,376 per-bone table entries, also after a first animation (142 figures with a tracking head): 0 different. |
| anim_bounds | CAnimObj::UpdateBoundingInfo (Xbox 0x86900) with ClNoamController::getBBox 0x262b0 and BoundingInfo::setAxisAligned 0x6a1f0; CAnimObj::SetPosition 0x865d0 through CCollObj::SetPosition 0xde630 | src/game/anim/animobj.c, controller.c, src/game/world/collobj.c | 20,000 characters (6,660 never drawn, 6,745 riding on something), 100,080 UpdateBoundingInfo and 99,920 SetPosition calls: the corners, centre, box and both radii, the object's and the controller's positions after every call: 0 different (radii exact). |
| anim_setmatrix | CAnimObj message 0x2e (HandleMessage 0x86160) -> CEngineObj::SetMatrix 0x97980 with ClMatrix's Euler angles 0x34ce0 (the cheap heading 0x189f0, asin through fpatan) | src/game/anim/animobj.c, src/game/world/transform.c | 20,000 characters, 61,576 matrices taken (15,964 of random numbers: clamped pitch, odd headings), 18,424 dropped by +0x464 / +0x465: the matrix, the one before it, the position and the three angles: 0 different (the pitch exact too). |

`anim_init` notes: the script half of CCollObj::Init (Lua look-ups of the object's handlers and
message 0x15) is switched off on the Xbox side (0x1bb2a8); the room ClGameObj::Init looks up is
not compared (no path map in this test). The figure's drawing fields (skin matrices, light) are
not ported. The attack twist is off (it needs canDoAttackRotation). `anim_setmatrix`: the Xbox
works the cheap heading out in x87 precision when it is called on its own (0x189f0); the port's
octant_heading (single precision) differs from it by an ulp at times, so SetMatrix uses a
double version of it.

| test | original | port | result |
|---|---|---|---|
| gameobj | ClGameObj applyDamage (Xbox 0x8c6b0 through the vtable), Die 0x8c5a0, Ressurect 0x8c690, SetActive 0x8c550, HandleMessage 0x8c4a0 on the real Xbox ServiceManager | src/game/world/gameobj.c | 3 x 20,000 rounds, 720,000 calls (27,580 deaths, 65,537 stops at the 10 % floor, 18,135 last-stand saves; props and characters, the killing-blow exception, Begin / End / SingleDamage): health, flags, the death inputs (anim and brain input 1), position, the queued messages in order and 396,501 ClDamage requests compared: 0 different. |

`gameobj` notes: the object uses a copy of the real ClGameObj vtable with its bounding-box
entry stubbed. Die's enemy-record effects (particle, sound, explosion) need the enemy
database on both sides, so the test's objects have enemy id -1; they are hooks / blast_create
in the port.

| test | original | port | result |
|---|---|---|---|
| actor_dmg | CActor::applyDamage (Xbox 0x84220, the generated original) with burstIntoFlames 0x840c0 / the flames' end 0x81790, on the real Xbox ServiceManager | src/game/world/actor.c | 3 x 20,000 rounds, 480,000 calls (27,581 deaths, 164,511 fire hits, 124,019 returning 1000 for the cheat / flag; types 3 and 7, every difficulty, last stands, the kill-award flag): result, health, the anim and brain inputs, the burning flag, 406,497 TimerService requests and the queued messages compared: 0 different. |
| actor_ress | CActor::Ressurect (Xbox 0x80e50) on the real Xbox ServiceManager | src/game/world/actor.c | 20,000 revivals (types 1, 3 and 7; random flags +0x49c, inputs, a paused or running brain, the true-world-collision flag, every hero): health, the cleared fields, flags, the anim and brain inputs, the brain's pause bit / delay / alert time / targets, 100,000 new requests (Obj2Pathroom, Obj2World with its mask, FaceZ with its speeds, DetectTarget, Range) and the hero's enemies-spawned count compared: 0 different. |
| actor_die | CActor::Die (Xbox 0x838e0) with endShieldFlame 0x816a0 and the end-of-life particles 0x82180, each character first revived by the original Ressurect | src/game/world/actor.c | 20,000 deaths (types 1, 3 and 7; 6,555 the player's closest attacker; the shield and particle flags set at random): everything actor_ress compares plus each request's dead mark (100,000 requests), the brain's target and attacker, the closest-attacker globals, the queued messages (9,977): 0 different. |
| actor_recoil | CActor::StruckBackAngleCalc::Update (Xbox 0x82790) on every animation set of the level | src/game/world/actor.c | 5 levels (02gate2 with 200 rounds a set, 00isul1 / 01weat1 / 16rohan2 / 20yard1 with 100): 280,000 frames over 59 animation sets (31 with recoil axes), random hits, frame times, the active bit, a parent, a brain target (2,577 characters turned to it, 1,399 frames at the speed limit): the rotation after every frame, largest difference 1.2e-7: 0 different. |
| actor_update | CActor::Update (Xbox 0x843f0) for a character in a real room of the level, filed in the world collision scene, with a MotionManager, a real animation set and a state controller, on the real ServiceManager and blast manager | src/game/world/actor.c | 5 levels (02gate2, 00isul1, 16rohan2, 20yard1, 01weat1) x 1,000 rounds: 100,000 frames (15,480 stopped at the sector / active checks, 2,245 room changes, 6,778 timers started; sectors switched off at random, moves across doors): flags, +0x49c, +0x120, the room and every room's occupants, the scene word, the timers, the age, the recoil, the anim inputs, the position and the tick count after every frame: 0 different. Since 2026-11-27 also the warg's Update 0x87760 (a quarter of the rounds on its vtable 0x1743c8) and SetActive (vtable +0x30: CActor 0x815f0, the warg's 0x87700, CAnimObj 0x869e0, ClGameObj 0x8c550) switched at random before frames: 02gate2, 00isul1, 16rohan2, 20yard1, 01weat1 x 300 rounds, 30,000 frames (406 warg rounds, about 3,700 SetActive calls): 0 different. |
| actor_msg | CActor::HandleMessage (Xbox 0x85340) on a copy of the real CActor vtable (bounding-box virtuals stubbed), with a MotionManager, a figure, a state controller and a brain, on the real ServiceManager | src/game/world/actor.c | 5 levels (02gate2, 00isul1, 16rohan2, 20yard1, 21orth2) x 3,000 rounds: 150,000 messages (the timer triggers 0x37 / 0x39, Ressurect, anim inputs 4 / 0x36, new positions 0x0b / 0x2b, the kill award when it does not fire, data triggers 0 / 1 with messages 0x11 / 0x12 at once, the sound triggers without a ground triangle, off-parent 0x2f, 30,008 bumps 0x32 / 0x33 with and without a sender, script control +0x464 / +0x465): flags, the anim and brain inputs, the cleared flags, the kill award, the parent, position, 67,755 CompMotion requests (bump velocity and time) and the queued messages compared: 0 different. |
| actor_struck | CActor::Struck (Xbox 0x849f0) with SetStruckBackBoneRot 0x809f0, and the plain StruckByExplosion 0x832f0 on the actor_msg character (a stand-in machine, a stand-in hero kept out of the fight) | src/game/world/actor.c | 5 levels (02gate2, 00isul1, 16rohan2, 20yard1, 21orth2) x 3,000 rounds: 90,000 calls (22,429 plain explosions with random pushes, pressures 0-9 and damage; the rest blows of kinds 0-5, 7-10, 0x0c, 0x0d, 0x0f), with and without an attacker (its brain aimed at the character or not), a weapon, a direction, flags +0x49c bits 5 / 6, a fresh lock target: the anim inputs and state after the zero-time update, the rule arguments, the blow's fields, the lock target, the back's recoil, burning, the attacker's brain input 0x38, the Timer / Throw requests and the queued messages: 0 different. |
| actor_water | the water under a character (Xbox 0x81b60, from the foot triggers 4 / 5) | src/game/world/actor.c, anim/controller.c | 200,000 rounds (66,622 standing in water, 12,542 deep; ground triangles none / water / other, water levels incl. FLT_MAX, random feet): the water surface +0x530 and flags +0x49c: 0 different. |
| actor_sparks | CActor::Sparks (Xbox 0x80690) on the real ServiceManager | src/game/world/actor.c | 4 levels (02gate2, 00isul1, 16rohan2, 20yard1) x 20,000 rounds (half as the hero, blows near and beyond 5 away, a second / third object or none): the ClSparksService requests (master, actor, point, particle, sounds): 0 different. Not covered: the hero with a third object but no second one (the original reads the missing one). |
| actor_footpfx | the footstep's dust / splash (Xbox 0x81120) | src/game/world/actor.c | 3 levels (02gate2, 00isul1, 16rohan2) x 20,000 rounds (all 16 ground materials, both feet, the player camera near and beyond 50 away; the Xbox's ClParticleManager put back every round): whether a particle was started on each side: 0 different. The effect numbers per material come from the code as read. |
| spawner | ClSpawner (Xbox vtable 0x174b60: ctor 0x934c0, Init 0x934a0, Update 0x92fe0, SpawnObject 0x930f0, AddToPool 0x93250, RemoveFromPool 0x93320, spawnedObjIsAlive 0x93460, ClLinkedList 0xd0990 / 0xd09d0 / 0xd0ab0) and ClSiegeLadder (0x174a90: ctor 0x92ee0, Init 0x92d20, Update 0x92390, SetActive 0x92a60, UpdateBoundingInfo 0x92df0 with BoundingInfo::setObjectAligned 0x6b020 / 0x6a9d0, SpawnObject 0x92a40, getStatus 0x92ce0), made as CreateSpawner 0xf1bb0 / createSiegeLadder 0xf4ba0 make them, in a real room, filed in the world collision scene, on the real ServiceManager and message queue | src/game/world/spawner.c, siege_ladder.c, collobj.c | 13 levels (all Xbox levels with a path map; 21orth2 has none) x 2,000 rounds x 30 random steps: 780,000 steps (about 164,000 AddToPool, 137,000 SpawnObject of which 92,000 put an object out, 69,000 RemoveFromPool, 137,000 Update with sectors switched off at random, 68,000 moves, 68,000 questions), two thirds ladders (the level's own ladder prop in 17top1 / 18hole1, another prop elsewhere), up to 12 pooled objects, a third of them characters with a brain and a state controller: after the construction, Init and every step the spawner's flags, scene word, room, both lists node by node and the pool count, a ladder's end and targeting points, last spawned, the oriented box (all 0x12c bytes), radii, collision type, targeting, the rooms' occupants, every object's position, rotation, matrix, flags, pool byte, room, MotionManager record, brain goto point and state inputs, the deferred messages: 0 different. Matrices from SetRotation may be a float step off (transform.c; about 1,000 comparisons a level); the port takes the Xbox's matrix after the spawner's SetRotation / SetPosition, so all that comes from it is compared bit for bit. A deliberately wrong constant (1.4 for 1.5 in the box) is caught in the first round. Not compared: the ladder's tint (determineModulationColor 0x92b00, drawing). |

`actor_dmg` notes: not covered, because they reach the camera, which is not ported: the hero
being hurt (the shake) and a type-2 character's death (the death view); the flame particles are
hooks and the test's character has no bones of kind 7. `actor_ress`: the new size needs the
enemy database (enemy id -1 here) and no objects hang on the bones (both hooks then). `actor_die`: the pickup drop (now gameobj_drop_pickup)
runs with gDropPickups off on both sides, the player's death view is a hook (no player); no particle handles, no shield bone. `actor_update`: no brain, no breath / pickups / light /
fire / parent, no blasts; a character under script control (+0x464) is left out (CAnimObj's
script-control step is not ported); the bounding-box virtuals are hooks (stubbed on the Xbox).
Since then (2026-11-26) +0x464 is on (one character in five, three quarters of those placed
near the floor), the bounding-box virtual +0x6c is the real UpdateBoundingInfo on the Xbox and
animobj_update_bounding_info in the port's hook, the character's SetPosition is CAnimObj's,
and the fall values, +0x128, the ground triangle +0x53c and the bounding info are compared
too: 13 levels with a path map x 300 rounds, 78,000 frames, 14,680 under script control (9,328
of them on the ground): 0 different. The ground ray's fraction is compared with the Xbox's x87
rounding (`coll_x87`) in those frames: in single precision it differs by an ulp in 3,342 of
them (the landing height then differs by ~2e-7), the near-ties the worldcoll test describes.
### services-rest (2026-11-22): on the REAL Xbox ServiceManager

These tests build the game's own global ServiceManager (0x46c870) with its allocateServices
(0xc7b20), so the Xbox CreateRequest functions, bindings and CBrain::HandleMessage file their
requests exactly where the game does (earlier tests used a stand-in manager). Objects that
need actor fields are 0x600-byte copies of the level's Xbox script objects (vtable copied so
+0xd4 SetFacing can point at the CEngineObj heading setter 0x85e90). Note: a build folder also
needs `twotowers_recomp.ini` (game_dir) beside the exe.

| test | original (Xbox) | port | result |
|---|---|---|---|
| throw | ThrowMotionService CreateRequest 0xc2240 / HandleRequest 0xc2350 (fake animation controllers at +0x3d0, model orientation at +0x54) | src/game/world/service.c | 14/14 levels: 3,000 throws each, ~139,000-146,000 frames, 0 different in position, model orientation, velocity / spin / orientation / path point, lifetime, dead flag, triggers |
| facez | FaceZService CreateRequest 0xc1620 / HandleRequest 0xc1710, FaceZSReq::Stab 0xc14d0, LockToTarget 0xc12b0 | src/game/world/service.c | 14/14 levels: 3,000 requests each (about half for the player), ~131,000-138,000 frames, ~8,000 Stab and ~6,700 LockToTarget calls, 8-16 StruckByWeapon messages per level, 0 different; 2-12 snap-boundary frames per level (x87 precision, see notes) |
| brain_follow | CBrain::HandleMessage 0x552d0 with message 0x25 (files the request), BrainFollowService HandleRequest 0xb6330 | src/game/world/brain.c, service.c | 14/14 levels: 3,000 messages 0x25, ~59,000-61,000 frames each (all four distance bands, input 0x37 ~1,400 times, leader lost ~1,800 times), 0 different in the request, leader, follower count, messages, controller inputs, dead flag |
| svc_bindings | the Wait / MissionTimeWait / AlphaFade / LockHeading / UnlockHeading binding functions (binding table 0x1755e0), TimerService 0xc2e20 | src/game/world/events.c, service.c | 14/14 levels: 20,000 calls each, ~11,000 filed requests compared field by field, ~1,400 timer triggers run on both sides, heading-lock fields of every object's FaceZ request, 0 different |

`facez` notes: the port follows the Xbox where the builds differ (the PS2 pulls the hero to
the stab point every frame at any height; the Xbox only when the target is down and within 5
in height, and it ends the stab when the target gets +0x49c bit 13). Accepted rounding: the
player's speed limit is (30 - distance moved / smLastDt) x max, computed in x87 extended
precision - the stab slide's position rounding comes out of it multiplied by max / smLastDt,
so speed / step / heading are compared within that propagated amount, and after each matching
frame the port continues from the Xbox's floats. A frame where the remaining turn equals the
step to the last bits may snap (and trigger) on one side only: counted as "snap-boundary",
not as a difference. Targets are never the player itself in the test: GetStabPos divides by
the distance (0 -> NaN); the port's comparison is written like the Xbox's so a NaN behaves
the same anyway.

`throw` notes: the (0, 0, -3) offset holds sin / cos of spin angles that grow large (fsin vs
sinf), so positions are compared with the angle-scaled tolerance used by rotate_to, and each
frame continues from the Xbox's request floats (the x87 adds rate x dt with one rounding).
The Xbox request is packed differently from the PS2 (-0x0c to +0x40, -0x18 from +0x50).

`svc_bindings` notes: only known object names (for an unknown one the original reads through
NULL in Lock / UnlockHeading and files a request without an object in AlphaFade). The Xbox
script objects' MotionManager (+0x130) has no master set by the constructor; the lock bindings
only read its heading slot (+0x164), so this does not matter. Regression after these changes:
events, alpha_fade, brain_update on two levels and tests/services_check, 0 different / failed.

| test | original (Xbox) | port | result |
|---|---|---|---|
| targeting | ClTargetDetector on the game's own detector object 0x411510: InitForPass 0x57a70, CreateTargetListForAttacker 0x59ee0 (per attacker), PickTargets 0x5a330 (with the enemy-database lookup 0x6cab0 on a fake 4-record database, ClEncounter's lists / weights set on both sides) | src/game/world/target.c | 14/14 levels: 2,000 random groups each (3-24 objects: actors of types 1 / 2 / 3 / 0x17 with brains, props of types 7 / 0x18), 3 passes per group, ~29,500 attack slots assigned and ~34,000 brain targets per level, 0 different in every attacker's sorted best-targets list (fitness, target, distance, kind) and, after PickTargets, every brain's target / final target / value / kind / fitness, 4 candidates, attack-position push and its blend, attackers / close attackers / centroid, FinalizeTarget fields, controller inputs, the actors' +0x101 flags and the player's closest enemy |
| negotiate | NegotiateAttackPos 0x57050 | td_negotiate_attack_pos | 100,000 random attacker / other / target triples (two levels' seeds), 0 different |

`targeting` notes: the brains' targeting flags are drawn from all 13 tests (default,
encounter, archer, berserker, target list, leader range, distance, 1/distance, player melee /
bow, three boss specials), with random weightings (both CBrainTargetingInfo sets, active or
not), keep / lost / lock flags, leaders, rooms (no path-room routes on either side: the route
table is navigation's), down / on-screen bits and the animation controller's hold byte.
The game always has a player (one is always in the group): several tests read the player
actor without a check. Precision: NegotiateAttackPos's push direction is the difference of
two nearly equal points when the other attacker stands near the line to the target, so the
port follows the original's roundings there (the nearest-point fraction in double, the
D3DX-style normalize that leaves a vector within 1e-5 of unit length alone); everything else
compares within a few ulps (1e-4 relative for fitness products). Found on the way: the
closest-enemy test reuses the previous target's distance after a rejected target (the
original's index parameter doubles as the distance variable); the Xbox detector differs from
the PS2 in several weightings (docs/actors.md). Regression: brain_update, brains_comm, facez,
throw, brain_follow on 01weat1 and tests/services_check, 0 different / failed; the new code
also compiles with the VitaSDK compiler.

| test | original (Xbox) | port | result |
|---|---|---|---|
| ai_services | the brain services' handlers on the game's own ServiceManager: Range 0xb7da0, Dir 0xb6f00, Death 0xb7090, BrainAnim 0xb6e40, BrainMaintainAnimState 0xb6ec0, FaceLastDetected 0xb6d80, BrainGoto 0xb7420 (requests from Service::GetNewRequest 0xc7950, filled like the port's CreateRequests) | src/game/world/ai_services.c | 14/14 levels: ~3,000 requests each (~420 per service), ~61,000-64,000 frames, ~34,000 frames with brain / animation inputs, 25-160 animation-timed slides, ~1,850 finished requests, 0 different in brain and animation inputs, brain flags, final target, time without a target, goto position, the body's position, the goto / path requests, request state and messages (incl. the next-frame list) |

`ai_services` notes: 6 fake actors with brains (types 1 / 2 / 3 / 0x17 / 7, some dead, random
range bands, locked-out brain and animation inputs, paused / skip-a-frame / bit-17 / 18 / 20
flags, leaders and follower sides); BrainGoto to points and objects, walk / strafe / snap /
path finding (PathFind requests set by hand: have_path, waypoint) and die condition 4; objects
move between frames. The animation player's GetTimeLeft / GetTotalTimeInMostRecentAnimation are
fed through a stand-in ClNoamFigure (+0x528 = 1, no animation set: left = -1 - elapsed, total =
-1) and the same values through anim_hooks. Not covered: siege-ladder (type 0x18) targets in
RangeService (they need the collision bounding box, which comes with collision) and
PathFindService's handler (with navigation). Found on the way: BrainGoto's stop test uses the
moving target's position before the half-frame lead; its arrival message goes on
MessageManager's next-frame list (DeferFrameMessage), now in message.c. Regression (16ROHAN2):
targeting, brain_update, brain_follow, facez, svc_bindings, events, 0 different;
tests/services_check 0 failed; builds with VitaSDK.
## Collision and navigation (2026-11-22, step 6 of docs/actors.md)

Tests in the "collision / navigation" block at the end of tests/oracle/oracle.c. The path-map
tests build the level's tag-950 asset on both sides (the original's BuildPathRooms 0x5dc10 on
its own manager at 0x41f428, where CollideWithDoors expects it); the world tests copy the
collision part of the Xbox world asset (tag 0) into free guest RAM and let the original fix
its pointers (0x45ba0), while the port reads the untouched bundle (offsets).

| test | original (Xbox) | port | result |
|---|---|---|---|
| pathmap | BuildPathRooms 0x5dc10, WhichRoomAmIIn 0x5cbd0, PointIsIn 0x5adb0, GoodRoom 0x5c940, GetWeightFromMap 0x5b7f0, MoveGrid 0x5bab0, FindTilesFromHere2There 0x5ae10, ClearPath 0x5d240 (+0x5d140), Collide(line) 0x5d320, OccupyTile 0x5c160, UnoccupyTile 0x5c200, DoIOccupyRoom 0x5c250, CreateOccupiedOverlay 0x5c280 | src/game/world/pathmap.c | 13/13 levels with a path map (21ORTH2 has none): every room / door / door triangle / route entry of the build, then 10,000 rounds each (~80,000 weights and grid moves, 10,000 tile lines with ~95,000 tiles, 10,000 ClearPath and Collide, 16,000 occupy operations, 400 overlays): 0 different |
| pathcoll | GetCollisionThisTile 0x5b890, GetCollisionOverlapFromMap 0x5d7d0, Collide(circle) 0x5dff0, CPathDoor::Collide 0x5ca50, CollideWithDoors 0x5d630 | pathmap.c | 13/13 levels, 10,000 rounds each (overlap, direction code and soft flag; segments across each room's doors, ~half of them hitting): 0 different |
| pathfind | PGPathFinding 0x5f130 -> FindPath 0x5e930, Relax 0x5e7a0, FindATile 0x5bf30, KnockOnWall 0x5bd70, AddToNodeList 0x5bc80, WeAlreadyHaveTile 0x5c0f0 | pathmap.c | 13/13 levels x 5,000 searches with random occupants: result, target point, room state (costs, root / branch / tail), the recursion counter and every node of the tile pool (up to 512) and branch pool: 0 different; 15 searches in all match only with the Xbox's rounding (below) |
| colltri | ClCollisionTriangle initialize 0x410d0, isPointCollision 0x3fd30, getInterpolationFactors 0x40cf0, minimumPoint 0x406a0, the penetration test 0x41bd0, the moving-sphere test 0x41450 (+ edge test 0x40280) | src/game/world/collision.c | 50,000 random triangles and segments (a third aimed at the triangle's edges), also run with 200,000: 0 different. Each routine gets the triangle the original set up (in the game they come from the level data); thin triangles, grazing segments and points on a region boundary of minimumPoint (a handful in 200,000) match with the Xbox rounding; nearly flat triangles (|e0 x e1|^2 < 0.001 |e0|^2 |e1|^2, ~0.1 %) are compared at 1e-2 in minimumPoint |
| worldcoll | ClCollision::isPointCollisionAll 0x699c0 (beginCollision 0x46010, isCollisionRecursive 0x46120, isLineInside 0x45ec0 / 0x45c10, triangle lists 0x458d0) | collision.c | 14/14 levels x 20,000 rays (half aimed at real triangles, a quarter with a triangle-flag mask): 0 different in hit, triangle, sector, fraction, normal and the list of visited nodes; 2-9 near-ties per level are decided by the Xbox's rounding (below) |
| worldpen | ClCollision::isSpherePenetratingAll 0x69aa0 (0x46d90, 0x45a80, 0x41bd0) | collision.c | 14/14 levels x 20,000 spheres: 0 different |
| worldsph | ClCollision::isSphereCollisionAll 0x69a30 (0x46ca0, list test 0x459a0, triangle test 0x41450 with the edge test 0x40280) | collision.c | 14/14 levels x 20,000 moving spheres (radius 0.2-3, one in 8 of radius 0): 0 different in hit, triangle, sector, fraction, normal and visited nodes; 14-274 per level (0.1-1.4 %, most in the small flat 21ORTH2) are decided by the Xbox rounding: the edge part solves a quadratic and is more sensitive than the ray test |
| collobj | CCollObj::isPointCollision 0xde710 (vtable +0x78), isSphereCollision 0xde900, isSpherePenetrating 0xdef00 (+0x7c) with SfIsSphereCollision 0xdd870 (+ 0xdd7d0), SfIsCylinderCollision 0xdde00, SfIsOBBCollision 0xde380; isSphereIntersection 0xdf6d0 (+0x80) with SfIsSphereIntersection 0xdda80, SfIsCircleIntersection 0xddc50, SfClipLine 0xde150, SfIsCylinderIntersection 0xdf430 | src/game/world/collobj.c | 500,000 random objects (spheres, cylinders, none, oriented boxes; on the Xbox side real CCollObj vtables, bounding info at +0x170), 1.5 million calls, about half hitting, with earlier hits to beat: 0 different (1 near-tangent ray matches with the Xbox rounding) |
| scene | ClSceneRegistration::registerObject 0x42ed0, unregisterObject 0x430a0, tick 0x42f40; ClData ctor 0x42900, addObject 0x42970, removeObject 0x42dd0, the re-filing step 0x42d80; ClObjectNode::forceUpdateSector 0x427c0 (ClWorld::isPointCollision 0x44760, getDefaultSectorIndex 0x44620), findContainingNodeRecursive 0x42710; ClWorldCollisionNode::registerObject 0x462e0 / unregisterObject 0x46320; ClCollision::isSpherePenetratingObject 0x69920 (0x463a0) and isSphereIntersectionObject 0x6a160 (0x464a0) | src/game/world/scene.c, collobj.c | 14/14 levels x 10,000 random operations on 48 objects of 9 types (about 4,000 registrations, 1,000 unregistrations, 2,500 moves of 2-60 units with a tick; a quarter with a fixed sector), the queries in between; every 10th operation the whole state is compared: the entry list (entry, object, node, sector, flags, stored position and box), the free list, the count, each object's +0x118 word and material byte, and every node's object list and three counts. 0 different; ~2,600 object queries per level, ~160 objects found by isSphereIntersectionObject |
| wargobj | the warg's overrides (vtable 0x1743c8, built by 0x877d0 for character kinds 0x0b and 0x5e): isPointCollision 0x87440, isSpherePenetrating 0x86cc0, isSphereIntersection 0x87080 (with the Euler rotation 0x25800 and the SSE vector-matrix product 0xff200) | src/game/world/collobj.c | 200,000 random wargs (both kinds, sphere / cylinder / other shapes, 0-4 parts, yaw and some pitch / roll), each queried by the three tests aimed at one of its parts, a third with a hit before: hit, object, sector, fraction, normal, the query given back bit for bit and the part position written at +0x540: 0 different. A deliberately wrong constant in the port is caught at once |
| worldcollobj / worldsphobj / worldpenobj | the three world queries with objects in the tree's node lists (0x46b80 / 0x46ca0 / 0x46d90 object part) | collision.c, collobj.c | 14/14 levels x 20,000 queries each with up to 4 objects along the query (in the deepest node holding them, or the root; left-out objects and projectile queries included), 2,600-7,900 queries per level ending on an object: 0 different |

Rounding (docs/port-architecture.md): the port computes in single precision. Where a result
depends on the last bit, the oracle repeats the port's computation in an "Xbox rounding"
build of the same code and requires the original to equal that: FindTilesFromHere2There
(pm_x87: double arithmetic, rounded to float where the original stores) for lines that pass
exactly through a cell corner (the path finder's integer start points and tile centres hit
them), and the triangle test (coll_x87) for grazing rays and rays through an edge shared by
two triangles. Reading the lifted code showed what the Xbox really does: float -> int is a
truncation (the code sets the x87 to chop around each conversion, like the PS2's cvt.w.s),
dot products are single-precision SSE ((x x' + y y') + z z'), cross products, the hit
fraction and the hit point go through the x87.

Quirks found (kept, documented in the code):
- the original never bounds-checks the occupied-cells overlay: an outline's last cell (the
  cell of an end point outside the grid) or a circle outside its room writes before / past
  the 16 KB buffer, on the Xbox into the path finder's globals and pools (0x418bf8..). The
  port skips such writes (pm_overlay_stray). In the test a room's stale occupant reproduced
  the Xbox overwriting its own recursion counter, which then aborted the next search.
- the 256-entry branch pool is never checked either (the port's is larger and counts it);
- CreateOccupiedOverlay clears only cols x rows bytes (the PS2 in 64-byte blocks), and
  ClearPath / FindPath read the overlay without building it first, i.e. what the last
  overlay of any room left there;
- FindTilesFromHere2There clips an end point left of the grid to x = box min x (a world
  coordinate) instead of 0; MoveGrid's edge value 0xffff is used as a tile by the wall
  tests (reads past the cells; the port reads 0 past the asset);
- KnockOnWall treats a step to tile 0 as blocked; FindPath's left and right wall walks end
  differently when they run out of turns;
- CollideWithDoors returns the room number through the x87 (an int's bits as a float); the
  real return is in eax.

The moving sphere (0x41450): the sphere's leading point (start - r n) crosses the plane at
t; inside all three edges (0.5 of slack) that is the hit, else the first edge it lies outside
of: the centre's path against the point of that edge nearest the crossing, |start + t dir -
C|^2 = r^2 + 0.1, smaller root; t in -0.1 .. 1.1, clamped to 1 (constants read from the
Xbox image with the oracle test `collconst`). The decompiler had lost the "inside: return the
hit" exit; the assembly shows it. A sliver triangle of 17TOP1 (area ~3e-6) gives a normal
0.1 % apart between the two roundings; the box test is built twice as well (one node of
20YARD1 sits exactly on the boundary).

Objects: a CCollObj collides as a sphere (type 0, around the bounding info's centre), an
upright cylinder (type 1; types 1-3 for the moving sphere), nothing (2) or an oriented box
(3, six planes of the bounding info). Quirks kept: the cylinder test takes the start's height
relative to the cylinder's z min but compares it with the absolute z range, and returns the
normalised hit position as its "normal"; a movement straight up or down gives NaN there,
which the callers reject only because they test !(t <= 1); the penetration walk stops at the
first hit, so after a triangle hit the first eligible object of the first node is still
tested and may replace it. ClSceneRegistration files each object in the deepest node whose box holds its bounding box
(the "dense" mode, one flat list, is not used by the levels and not ported). Quirks kept: a
node's counts of objects below are raised on the way down but only taken back on
unregistering, so a moving object inflates them (the object queries only use them to skip
empty branches); the free list's last entry points back to entry 998; the sector shares the
object's +0x11a byte with its material. The sector comes from a ray 10 above to 900 below the
object, else the sector named "Default". On the Xbox only one class overrides the object tests: the
warg (vtable 0x1743c8; ClActorWarg on the PS2). The point test is three spheres of radius
1.35 r, 1.35 r apart along the warg's own y axis at height 3.5; the penetration and pass-through
tests run CCollObj's test with the query moved by -2.5 per part (+0x550 parts, 3 for the
pass-through) and record the hit part's position at +0x540 - so the two kinds of test see
different bodies. Quirks kept: none of the parts is tested once the query already holds a hit
(a wall hit before the warg hides it); the point test's normal points from the bounding
centre, not from the sphere hit; +0x540 is written also for a hit made before the call. Kind
0x5e tests points as a plain object. (One other class, vtable 0x174980, only keeps its
bounding info at +0x440 instead of +0x170; the port holds it in the CollObj either way.)

Not ported yet: ClSceneRegistration (which node an object is filed in), CCollObj::
isSphereIntersection (0xdf6d0), the overrides of the object tests, and the collision services
Obj2Pathroom and Weapon2World (Obj2World, LOS, Brain2World: see `obj2world` / `los` / `b2w_room` / `b2w_ray` below).

| test | original (Xbox) | port | result |
|---|---|---|---|
| pathfind_svc | PathFindService::HandleRequest 0xb6550 on the game's own PathMapManager (0x41f428, BuildPathRooms 0x5dc10 on the level's tag-950 asset) and ServiceManager | src/game/world/ai_services.c (+ pathmap.c from the navigation branch) | 13/13 levels with a path map (21ORTH2 has none): 3,000 requests each, 900-1,370 per multi-room level routed through doors, ~1,000 follower cases, 0 different in have-path, the waypoint and every room's occupant list; 1 search (17TOP1) equal only with the x87 rounding re-check the navigation tests use |

`pathfind_svc` notes: masters / goals / other occupants are the navigation tests' fake
occupants (pm_fake_occupant); goals are points or objects (in the room or another, room -1,
registered in rooms or not, leader of the master or not), start points on the master or near
it, smPlayerTrueWorldCol (0x1b0c58) both ways. The line-crossing test (0xb61b0) follows the
original's roundings (slopes and the crossing in x87 precision): with near-vertical lines a
single-precision version moved the door target in 2 of 3,000 cases in 16ROHAN2.

| test | original (Xbox) | port | result |
|---|---|---|---|
| obj2world | Obj2WorldCollisionService::HandleRequest 0xb9530 on the Xbox ServiceManager, the level's own collision tree (copied after the test arena, fixed up by 0x45ba0) and random CCollObjs in its nodes; MessageManager::Collided 0xc7480 / CollidedPathroomOccupant 0xc7520 | src/game/world/coll_services.c, message.c (msg_collided*), collision.c (world_point_collision = ClWorld::isPointCollision 0x44760) | 14/14 levels: 2,000 objects x 6 frames each (90-810 world push-outs, ~1,000-1,180 object collisions, 2,700-4,500 landings, 2,400-3,800 free falls, ~1,100-1,350 frames of the player's "true world collision" stretch per level), 0 different in the messages (type, target, sender, point, normal, triangle), position, fall values, sector index and animation inputs; 0-6 frames per level equal only with the triangle tests' x87 re-check |
| los | LOSCollisionService::HandleRequest 0xbc340, same world and objects | src/game/world/coll_services.c | 14/14 levels: 5,000 requests each (89-3,059 blocked), 0 different in brain input 0x1e and the request state |

`obj2world` / `los` notes: the master is an ai_services fake actor (a script object's vtable,
whose SetPosition at +0x28 the service calls when the object falls freely); types 1, 2, 3,
0x17 and 7; flags with and without each of +0x101 bits 1, 2, 4, 6; +0x464 set or not (the
push-out skipped); smPlayerTrueWorldCol (0x1b0c58) both ways. The recompiled game wraps
0xb9530 with a frame-rate fix of its own (twotowers_manual.c: the fall speed's per-frame add
scaled to the frame time, the 0.01 minimum move scaled too), so the oracle runs with
TT_NO_FALLFIX=1 to compare against the original code; at 30 fps both are the same. The state is
put into both sides before every frame (the Xbox's own SetPosition can differ in the last bit,
which then decides a sphere that only just touches). The port mirrors the Xbox's roundings:
lengths and dot products in single-precision SSE ((x + y) + z), the move's bend and the ground
ray in the x87 order of the assembly (one sum of the ray's end is rounded before the next is
added - without that, objects landing exactly at the ray's end differed).
Correction (2026-11-25): a later run with more cases found 3 differences in ~18,000 frames on
17TOP1, all on one sliver triangle (area ~3e-6): the penetration test's normal
(colltri_penetrates, Xbox 0x41bd0) was worked out in plain single precision, while the Xbox
keeps (v1 - v0).y / .z unrounded and rounds each cross term before scaling by n.w - for a
sliver that moved the normal 0.1 % and its w (carried along in the push-out) further. The
port now does the Xbox's arithmetic there; obj2world 14 levels x 3,000 objects and 17TOP1
x 5,000, worldpen / worldpenobj 14 levels: 0 different.

| test | original (Xbox) | port | result |
|---|---|---|---|
| b2w_room | Brain2WorldCollisionService::HandleRequest 0xbad10 in good path rooms, on the game's own PathMapManager (as pathfind_svc) | src/game/world/coll_services.c | 13/13 levels with a path map: 5,000 requests each (2,100-3,100 with a step blocked, ~1,950 round the target / leader), 0 different in the brain inputs (0x1e-0x21, 0x25), the request's flags and every room's occupant list |
| b2w_ray | the same handler outside good rooms: rays against the level's collision tree and random CCollObjs (as obj2world) | src/game/world/coll_services.c | 14/14 levels: 5,000 requests each (770-1,630 with a step blocked), 0 different |

`b2w_room` / `b2w_ray` notes: the master, its target, its leader and the player are fake
occupants (target / leader / player in the room or not, a prop target, an invisible player,
the leader being the player); steps of 0.3-10 units forward / back / left / right, the round-the-
target / leader modes, the request's other object (one of the occupants) or none. The test
needs the startup initializer of 2 pi (0x108840, at 0x1d9968): without it the Xbox's heading
helper 0x189f0 returns 0. It always has a player: with none, the Xbox reads a "player" at
address 0 (the game always has one). Roundings mirrored: the circle's radius and the step's
length are single-precision SSE (0x1d800 / 0x1cc10), the heading 0x189f0 is x87 (the port's
shared octant_heading can be one ulp off - which flipped one "moving away from the leader" test
in 65,000, for a step running almost round the leader).

| test | original (Xbox) | port | result |
|---|---|---|---|
| dmg_services | ClDamageService 0xb8a10, ClRadiusDamageService 0xb8ae0, ClHelmsDeepDamageService 0xb8c50 on the Xbox ServiceManager | src/game/world/damage_services.c | 14/14 levels: 3,000 requests each (~1,000 per service, 30 frames each, ~77,000 frames), 13,000-15,000 damage calls and ~9,000 triggers per level, 0 different in the damage dealt (who, amount, kind), the Trigger messages, the requests' state and whether they ended |

`dmg_services` notes: the Xbox's TakeDamage (vtable +0xa8) is pointed at
CEngineObj::SetSectorIndex (0x97920, thiscall (a, b) writes a to +0x11a and b to +0x128), so
the damage each frame can be read back from the fake actor. Random rates (negative too),
decays, radii (inside / outside), meters (empty to full), bard songs (a voice in state 3 at
0x1d9990), frozen / slowed clocks (0x4b8b80 / 84 / 8c), objects going inactive, timed
requests. scApplyDamageInterval is 1 s (0x1b12d0), the meter threshold 0.75 (0x171338).
ClGradualBurnService only calls CActor::updateGradualBurn (a hook; not compared).

| test | original (Xbox) | port | result |
|---|---|---|---|
| gamedb | the seven DBDB loaders from CYoGameData's asset switch: ClEnemyDB 0x6c1f0 / 0x6c270, ClWeaponDB 0x6d970 / 0x6d9f0, linked animations 0x6cd50 / 0x6ce30, blasts 0x6be20 / 0x6bf00, pickups 0x6d220 / 0x6d2a0, projectiles 0x6d480 / 0x6d490, upgrades 0x6d730 / 0x6d7b0 | src/game/world/gamedb.c | all 56 Xbox level bundles (14 levels x 4 heroes): 104 enemies, 41 weapons, 130 linked animations, 12 blasts, 1 pickup, 27 projectiles, 51 upgrades, every record byte for byte the same; every enemy / weapon id looked up |
| gamedb_fuzz | the same loaders | src/game/world/gamedb.c | 14 levels x 2,000 altered databases (~100,000 records each run: fields dropped, reordered, doubled, unknown, randomised; texts replaced), 0 different |

`gamedb` notes: every bundle carries the same seven databases (one version of each on the
disc), hence the fuzz test. It found two quirks of the linked-animation loader that the real
data never triggers: FROM_ANIM_ID's numbers are written with no limit (past 8 they run over
the record's later fields and into the next record), and a record without the field parses
the previous record's text again (the first record would parse stack garbage, so the fuzz
keeps that field in the first record). The pickup field at 0x17329c is "CAKE".
Not ported here: the collision services (Obj2World, Obj2Pathroom, Brain2World, LOS, Weapon2World), which are
being ported on another branch (claude/sweet-tesla-6a2365).

## Obj2PathroomCollisionService (2026-11-25)

| test | original (Xbox) | port | result |
|---|---|---|---|
| obj2pathroom | Obj2PathroomCollisionService::HandleRequest 0xbc750 (with ObjectVObjectCollision 0xb9140, the room-edge crossing 0xb8f90, the cliff check 0xbc540, CActor::Cliffed 0x81bf0, the Service re-queue 0xc77e0) on the game's own PathMapManager and the level's collision tree, objects filed by the real ClSceneRegistration | src/game/world/coll_services.c | 13/13 levels with a path map: 5,000 requests each (1,650-2,060 object hits, 1,000-5,650 wall pushes, up to 313 of them in the room behind a door, up to 11 Cliffed, 70-100 requests handled again, ~1,250 warg masters), 0 different |

`obj2pathroom` notes: the master and up to 4 objects along its move are fake CCollObjs (0x600
apart at 0x3fc0000; CCollObj's vtable 0x17bdf0 or the warg's 0x1743c8; the master's
HandleMessage is CCollObj's 0x895d0, which ignores message 0x29). Objects: spheres, cylinders,
none, oriented boxes; masses positive / 0 / negative; +0x110 bit 3; "cliff" enemies (+0x124
bit 9, +0x49c bit 6, kind 4); wargs (parts 0-3, rotated). The master: types 1, 2, 3, 0x17, 7,
+0x49c bits 6, 8, 12, 13, a current motion at +0x160 or none, a warg or not, moves of 0-8
units in its room, out of it, or through one of its doors. The player is one of the objects
(the player's "immovable" byte 0x43b1d1 both ways), smPlayerTrueWorldCol both ways. Its
request sits among others on the real Xbox service list (cursor at +0x10). Compared: all
positions (bit-exact), +0x110 / +0x49c / +0x526, the warg's hit point, animation inputs, every
message slot (CollidedPathroom is handled at once and freed, but its slot keeps its contents),
the request order and every room's occupant list. Not covered: Cliffed telling the player
camera (0x99ab0; needs the camera) - the test never makes the master's +0x4bc the player.
Found / fixed on the way (all bit-level):
- the Xbox's D3DXVec3Normalize (0xff0c2) scales x and y by 1 / length rounded to a float but z
  by the unrounded x87 one; CCollObj::isSpherePenetrating's normals (collobj.c,
  `coll_normalize_xbox`) now do the same (they were one bit off in z). The swept tests keep
  `coll_normalize`: switching them too made obj2world differ twice on 17top1;
- CPathRoom's corner overlap (0x5aaf0 + callers) is the Xbox's own: SSE dots, that normalize,
  then radius - sqrt at x87 precision; `segment_overlap` (pathmap.c) mirrored it (it had the
  PS2's arithmetic; the navigation tests compared it within 2e-5);
- both Collide versions return x87 values unrounded; `room_collide_line_x` /
  `room_collide_circle_x` give them (the handler adds the height to them unrounded, and behind
  a door also the 0.05);
- the cliff test's threshold is a double, -0.5 (0x17aff0), not 0.

Re-run on this branch after the change (all 14 levels): obj2pathroom, los, b2w_room, b2w_ray,
pathfind_svc, pathcoll, collobj, worldpenobj, worldsphobj, scene, wargobj, worldpen all 0
different; obj2world (TT_NO_FALLFIX=1, 2,000 objects) 0 different on 13 levels and 2 of 11,994
frames on 17top1 (a message normal / position). Those 2 are older than this work: the same two
appear when the oracle is built from 952e4e7 (Brain2World, before the collision merge) and from
the merge 1f005df - not looked into yet.

## The hero's progression (2026-11-25)

Test `progression` (tests/oracle/oracle.c, services-rest block; build folder
recomp/build-oracle-prog): ClPlayerStats, ClKillMeter, ClPlayerAbilities and the ClGameConfig
hero accessors (Xbox 0x9ca90-0x9e0a0, 0xd2270-0xd27f0) run on the Xbox's own game-config memory
(stats 0x4ab8e0 + hero x 0x348, moves 0x4ac600, Aragorn's saved moves 0x4aca88, the buying
globals 0x4ab678 / 0x4ab67c / 0x4ab270, first-time items 0x4ab8cc) next to src/game/world/
progression.c's `game_config`. The level's enemy and upgrade databases are loaded by the Xbox's
loaders and by gamedb.c; a fake player actor (0x43b15c) has the real CActor getHP / setHP /
getMaxHP (0x61240 / 0x61250 / 0x61270) in its vtable. 50,000 random operations per level
(initialize / setup / missionInit (both) / Commit with heroes 0-5 and odd arguments /
incrementExperience (also -3000 .. 3e10) / incCurrExperience / awardExperience (real and
missing enemy ids) / update (the lazy loadDB, the kill meter's decay and perfect time) / the
kill meter's add / damage / every getter / getPickupFromPickupClass (classes 8-14, max HP or
arrows 0 too) / giveArrows / healDamage / all ability calls with indices -3 .. 42 /
getKillMeterValue / every ClGameConfig accessor / buying skill points / Aragorn's moves saved
and restored / loadDB again). Halfway, upgrade records 0x28-0x32 get other values on both
sides (every level's database holds the .xbe's own numbers, so this is what exercises the
loaders; 1 in 8 also gets a name that no longer matches) and the tables are loaded again.
Compared after every operation: all 4 x 0x348 stats bytes, all moves, the level table and
multipliers, mDBLoaded, the perfect flag (0x43b191), SfRandf's seed, the player's HP / arrows,
the hero / front-end / buying / first-time bytes and the return value (x87 returns bit-exact).

| levels | operations | level changes | result |
|---|---|---|---|
| 14 / 14 | 50,000 each | e.g. 17top1: 3,296 (946 perfect frames, 4,084 pickups) | 0 different |

Not covered: ClPlayer::onLeveledUp (the test keeps the front-end flag set: it would start a
particle effect); ClDevConfiguration overrides (the Xbox has none). A planted bug (Commit's
level-9 item for hero 3) was caught at once. Earlier tests re-run on this branch (14 levels):
gamedb, dmg_services, ai_services 0 different.

## Blasts (2026-11-26, src/game/world/blast.c, oracle `blast`)

ClBlast / ClBlastManager (Xbox 0x877f0-0x87e66) against the Xbox code, on each level's own
blast database (12 records: Smash ... Bomber_Gibs). Random operations on both sides: create a
blast (any record, also type 8; at a random place, w now and then not 1; owner none or one of
6 fake objects of record types 1, 2, 3, 23, 0, 5, some electrifiable), update all (dt 0-0.1 s,
1 in 10 up to 2 s), and the summed pressure / push / damage at a point (often near a blast,
sometimes its exact centre; for no object or one of the six; with a random list of types).
Compared after every operation: the return value, pressure, push (all 4 lanes), damage, the
hit position, the object's +0x49c, and every active blast in list order (type, position,
active, frame count, age, front time, owner) plus the list count and smNumBlasts.

| levels | operations | result |
|---|---|---|
| 14 / 14 | 20,000 each (about 13,000 applies, 5,400 with damage, up to 32 blasts) | 0 different |

The Xbox's sound (ClGameSound off, 0x43bd69 = 1) and the C library's rand (types 1 / 2 pick
their sound with it; it needs the Xbox's thread data, so the Xbox side makes them as type 0 and
then gets the real type) are left out: which explosion sound plays is not compared. The Xbox's
CActor::electrify ran on the fake objects (harmless there). A planted change (each blast's
pressure / push reset instead of left over from the previous blast, the Xbox's quirk for
immune objects) gave 16,263 differences.

## The current game's data and the save slots (2026-11-26, src/game/world/gamedata.c, oracle `gamedata`)

ClGameConfig's game data (sCurrentGameData, Xbox 0x4ab698, 0x1450 bytes; the port's
`game_config` now starts with the same bytes) and ClSaveGame's 10 slots (0x4a9170, 0x328 bytes
each) against the Xbox code. Random operations on both sides: new game, everything unlocked
(1 in 4 of its draws), difficulty and controller settings, setMaxUnlockedMission,
setMissionComplete, the mission complete / grade getters, random kill-grade counts / levels /
mission experience for a hero with calculateGrade, Commit at a random mission file (1, 2 and 14
more often; sometimes after buying skill points; commit values as in `progression`), save to /
load from a random slot, the save time, FMVs by name (also unknown and differently cased
names), the stills index, respawn data, clip planes, setHero, setMissionFile. Compared after
every operation: all 0x1450 bytes of the game data, all 10 slots, the respawn data, the mission
file, everything `progression` compares and the return values.

| levels | operations | result |
|---|---|---|
| 14 / 14 | 20,000 each (about 1,900 Commits, 900 saves and 900 loads) | 0 different |

`progression` re-run on all 14 levels after GameConfig's new layout: 0 different. Left out:
the developer overrides and the debug tweak registration of initCurrGameData (0x1bb384 kept
0), Commit with large values (the Xbox writes wherever ClPlayerStats::Commit's index points),
writing a slot to the memory unit. A planted change (Commit's grade slot for mission file 14)
was caught.

## Sound effects, the game side (2026-11-26, src/game/world/sound.c, oracle `sound`)

ClGameSound::playSfx / ClSound's voices against the Xbox code, on each level's own
SOUND/<level>.tbl. Part 1, random inputs (random listener, facing, player, volumes, output
mode, rear setting, level scale): calc3dParams 0xe9660 (positions near and far, up to 60 units,
sometimes the listener's own place; dropoffs 0.5-40), the four speaker levels 0xe9870 (its pans
or random ones, gains down to 0 and around the 1e-5 floor, both values of the 6th argument),
the bank lookup 0xeaa30 (ids from the table and random ones, any loaded-wave count). Compared:
the gain and both pans bit for bit, the four levels, found / wave.

Part 2, random operations on both sides from the same start: playSfx through 0xc3b90 (ids from
the table, 3000, unknown ones; default or own dropoff; both flags), playSfxLoop 0xc3bf0, the 2D
playSfx 0xc3640 / forceSfx 0xc3680 / its loop 0xc36b0 (pans and volumes also out of range),
stopSfx 0xc36e0 (real handles, damaged ones, 0; the fake voices read stopped meanwhile), footsteps /
shuffles / body falls 0xc3c40 / 0xc3d80 / 0xc3e50 (ClEnemyDB ids with and without feet, grounds
-1..15, gaits 2 / 3; SfRandf's seed compared), setSfxVolume 0xea6a0 / setSfxPosition 0xea740, ClGameSound::tick 0xc4090 (random frame times
0.005-0.2 s, a fake player (+0xf0) and camera (+0x40 / +0x50) or none; in-game volume fades),
the sword charge / wading start and stop 0xc3f20 / 0xc3700 / 0xc3fa0 / 0xc3720, the script
emitters (register 0xc3970 up to the 50 limit, on / off / isOn, move, releaseAll 0xc3a10), runs of up to 24 free-voice
picks 0xecae0 (voices taken by something else: fills all 48, so voices get stolen), hardware
status changes, isSfxPlaying 0xea390 (real and damaged handles) with ClBard::isPlaying 0x17580
(random cinematic states at 0x1d9990), the whole ClSound::tick 0xeec60. The 48 DirectSound
voices are fakes (the wrapper's buffer + 4 -> a voice whose flags +0x12 GetStatus 0x12f10a
reads; the port's status hook reads the same flags the same way); the camera's frustum
(0xf79c0 on [0x8d2484] + 0x20a8) a random box with always-passing planes, the port's hook the
same box; the XACT engine the tick polls has an empty notification list. Compared after every
operation: all 48 voices (list links, index, handle, gain, pans, volume, 3D flag, both flags,
position, dropoff, distance, in-view flag), the pool order and every wrapper's voice / wave /
slot, the busy count, the distance list's count / head / tail, the handle counter, the in-game
volume and every return value.

| levels | part 1 | part 2 | result |
|---|---|---|---|
| 14 / 14 | 20,000 x 3 each | 5,000 steps each (about 2,500 playSfx, 2,400 picks, 200 voices stolen, 1,000 ticks, 2,000 3D level updates) | 0 different |
| 14 / 14 (with loops, 2D, stopSfx) | 20,000 x 3 each | 5,000 steps each (about 1,900 playSfx, 770 loops / 2D, 400 stopSfx, 2,000 picks, 150 stolen, 800 ticks) | 0 different |
| 14 / 14 (with footsteps, volume / place) | 20,000 x 3 each | 5,000 steps each (about 330 footsteps / shuffles / body falls, 140 of them id probes, 640 volume / place changes) | 0 different |
| 14 / 14 (with ClGameSound::tick, sword charge, wading, emitters) | 20,000 x 3 each | 5,000 steps each (about 260 game ticks, 260 charge / wading, 250 emitter operations) | 0 different |
| 14 / 14 (with holdEmitters 0xc3520, fadeToPause 0xc35e0) | 20,000 x 3 each | 5,000 steps each (about 90 hold / fadeToPause) | 0 different |
| 14 / 14 (with the scripts' sound commands) | 20,000 x 3 each | 5,000 steps each (about 690 script commands) | 0 different |

Not covered: starting a wave (the Xbox side keeps its bank's loaded-wave count at 0, so every
playSfx takes the "not in the bank" path there; the port's found path - the levels clamped to
-10000..0 and handed to plat_sfx_play - is the same code up to that call), DirectSound's
own stop of a stolen voice (the fake voices read "stopped" while playSfx runs), the mix-bin
levels ec620 / ec3c0 derive for DirectSound (the platform's business), the volume fades and
streams of the tick. A planted change (steal the nearest instead of the farthest) gave 18
differences at once; another (stopSfx not returning the voice to the pool) gave 22. The sound a footstep chooses is not
stored anywhere the test can see (the Xbox only looks it up in its bank), so in half the
footstep cases the port's choice is made the "no sound" id (0x1d7e74) on both sides first: the
Xbox then plays only if it chose another id. A planted change in the footstep id (ground x 9)
gave 22 differences; without the probes it gave none. A planted change in wading's fade-in
speed gave 16. Not compared: ClGameSound's master-volume fade (setMasterVolume 0xedcd0 calls
XACT's category volume, which needs a real XACT engine: the fake one hangs or crashes), so the
test keeps the master volume's target equal to it. Oracle gotcha: a dropoff of 0 (or a huge distance / dropoff ratio) sends
the Xbox CRT's pow into its error path, which crashes without the game's thread data.

## The level music (2026-11-26, src/game/world/music.c) - NOT compared with the original

The music deck drives XACT for everything it does (starting, stopping and setting the level of
streams). The oracle's fake DirectSound voices do not reach that far: a fake XACT engine hangs
or crashes in its volume and play calls, and the Xbox's own ClSound::initialize (0xeded0) hangs
when called in the harness. So this part was ported from reading the Xbox code and is checked
only by tests/music_check.c: on the Xbox's real stream timing table (read from Default.xbe) and a
fake streaming bank with a clock it checks that 61 timings are read with their start offset taken
off, track volumes wait for the bank, a stream starts at once at full volume (-390 = 0 dB less
the stream cut), a cue-point change waits until 01WEALT1's cue at 70.724 s and crossfades over
that cue's 4 s (half volume half way), the same name plays its next part, a third request waits
and starts once the fades (cut to 250 ms) are done, a missing stream leaves the deck free, the
end stops everything, and the death music shuts the game's sounds; and for the second deck: a
speech one-shot plays its stream only, keeps the voice-over flag, gets no level (the Xbox sets
none for flat speech), a second speech one-shot is refused while it plays, the flag clears when it
ends; a placed effect one-shot is quieter by distance; a one-shot asked for before the bank
waits and starts with the bank untracked. 27 / 27. The `sound` oracle
(14 levels) still gives 0 different with the music hooked into ClSound::tick.

### The scripts' sound commands (in the `sound` oracle)

The object-free sound commands (PlaySound's 8- and 6-argument forms with sound 0x952 among the
ids, StopSound, IsSoundPlaying, RegisterEmitter, Start / Stop / IsEmitterPlaying,
SetEmitterPos, SetSfxVolume, SetSfxDropoff, SetTrackVolume) are called with the same arguments on
one Lua state (the level's script snapshot), the port's binding and then the Xbox's (binding
table 0x1755e0). Compared: the result count, the stack top and every value left (bit for bit),
SfRandf's seed, the queued track volumes (ClSound + 0x32ec), the dropoff, the in-game volume
and its target / rate, and everything the voice part compares. One in 12 calls has an extra
argument. Damaged emitter handles are not sent: the Xbox then reads and writes wherever the
broken handle points (seen: another emitter's position changed). SetEmitterPos only gets real emitter handles (which it
turns into 0, so nothing moves): given a small integer instead, the Xbox writes the position at
that low address (seen: a crash later in 00isul1). Harness fixes needed: the fake
DirectSound objects have no voice where the level and stop calls look (object + 0xc), so the
Xbox's DirectSound writes that voice through NULL into the low guest page and, reading it back
later, sent the emulated audio chip into a divide by zero; the test now restores the low page
after every step. A planted change (SetTrackVolume taking its first argument as the track) gave
16 differences.

### The sound commands that take an object (oracle `snd_objects`)

On the level's own objects (both object tables as in `events`, the Xbox's CYoGameData one filled
with the same objects) and the fake sound hardware of `sound`: PlaySound(object, id, volume),
Start / StopSwordPowerupSound (the player one of the objects or none), PlayBodyfallSound (an
AnimTrigger of kind 7), RegisterMusicSpawner / ReleaseAllMusicSpawners. The objects' +0x124
bits 9 / 11 / 19 (actor, spawner, music change) are drawn at random on both sides, 1 in 10 names
is unknown, 1 in 15 calls has an extra argument, and now and then a ClSound tick runs on both
sides. Compared: the result count, the stack (arguments and result, bit for bit), the messages
sent (type, target, sender, +0xc), the combat-music lists and counts, and everything `sound`'s
voice part compares.

| levels | rounds | result |
|---|---|---|
| 14 / 14 | 5,000 each (about 800 of each command, 760 sounds played at an object, 450 messages) | 0 different |

Harness lessons: 0x8d2484, which `sound` had been using as "the camera", is the CYoGameData
pointer (the tick's view box is its ClFrustum at +0x20a8; the name lookups use its object table
at +0x84), so here the view box is written into the fake game data; the fake Xbox objects' position
w is set to 1 as in the game (the port's objects keep no w). A planted change (PlayBodyfallSound
sending message 0x2c) gave 16 differences. Not compared: PlayStream and PlayStreamingOneshot (the
Xbox's stream decks are not allocated in the harness).
## Save games on disk (2026-11-26, tests/save_check.c)

`save_check <empty folder>` (PC): three games played a little (missions, grades, moves,
experience, skill, levels, FMVs), saved into slots 0 / 4 / 8, written as SLOT<n>.SAV, everything
cleared, read back and loaded; then a missing file, one changed byte, a file cut short, a wrong
version, writing over a file (no .tmp left), deleting, slots outside 0-9 and file names with
folders. 19 checks, 0 failed. The Vita backend of plat_save_* is not written yet (the Vita
platform session's part).

## Pickups (2026-11-26, src/game/world/pickup.c, oracle `pickups`)

ClPickupObj and ClPickupManager (Xbox 0x8edd0-0x8fd80) against the Xbox code, with the Xbox's
real scene registration (the level's collision tree as in `scene`), a stand-in CYoGameData
(lists, count, name table), ClWorld's sector table (3 in 4 sectors active, flipped now and then),
the hero's game data and the `progression` stand-in player. 80 pickup objects on each side
(random types 0-8; 8 hand placed: set up, spawned and in the object lists, half never timing
out; 72 in the manager's pool). Random operations: generatePickup near the player (types 0-13),
the manager's update, every pickup's Update (dt up to 0.1 s, 1 in 8 up to 40 s), checkPickups at
a point for the player (or another actor) followed by delivering the Pickup messages to both
sides' HandleMessage, the player's health / arrows / experience, isPickupUseful, despawn /
spawn, the hero. Compared after every operation: every pickup's fields (type, flags, duration,
timer, spawn position, record values, radius / height, position, rotation, particle, the
active-sector / rendered / +0x124 bits), the manager's counts, active list and pool in order,
the element times, the pickup object list in order, the object count, all 2048 name-table
slots, the number of deferred messages, everything `progression` compares, the return values.

| levels | operations | result |
|---|---|---|
| 14 / 14 | 10,000 each (about 2,000 generated, 250-970 taken, 570-2,780 messages delivered) | 0 different |

Not covered: the particle effects and the animated / static models (no assets: the particle ids
stay -1), the sound (off). Since the merge of master (2026-11-26) the pickup's HandleMessage goes
on to ClGameObj::HandleMessage (gameobj.c) on both sides, and the test still gives 0 different. A planted
change (the oldest of a type released at 7 instead of 6) was caught.

## Particles (2026-11-25): ClPfxMachine / ClPfxSystem / ClPfxPattern

Test `pfx` in the "particles" block at the end of tests/oracle/oracle.c. Both sides load the
level's tag-700 asset: the Xbox runs its own ClPfxMachine::initialize (0x36740) on a copy in
guest memory (its first-time block - dev menu, buffers - skipped; textures and props are
registered for real); the port runs pfx_machine_init on a host copy. Then 12 systems on each
side (Xbox: ctor 0x3b440 + 8 zeroed patterns each) run random scenarios: initializeSystem
(0x36c50) with a random effect (a third of the time after release 0x3b5d0), startSystem with a
random position and matrix (0x3b820; identity, rotations, sometimes a translation), then 20-220
frames of random dt (0, 0.005-0.05, 0.1-0.5) with a random wind vector (ClWind 0x40f9c8), and per
system per frame random moves (0x3ba00), turns (0x3ba90), soft kills (0x3b510), hard kills
(0x3b580), restarts (0x3b910) and pauses before tick (0x3bbe0). After every frame: the SfRandf
seed, the pool's free list and counters, every field of the 12 systems and 96 patterns, and
every live particle of every pattern list (index in the pool and all fields, stale bytes
included); every 10 rounds and at the end the whole 4096-entry pool. The Xbox's light pool is
emptied (0x1ee220 = 0) so getLightObject returns -1 without touching the scene; the light state
machine (wait / fade in / on / fade out / off, timer, level) is compared, the light calls are not.

Effects whose slots use a function that is not ported yet (or trail heads) are left out:
45-66 of 108-191 effects per level.

| level | effects run / all | frame numbers fixed up | systems started (with a light) | system ticks | particles compared | result |
|---|---|---|---|---|---|---|
| 00ISUL1 | 51 / 130 | 572 | 1328 (290) | 159,569 | 1,850,246 | 0 different |
| 01WEAT1 | 49 / 108 | 417 | 1328 (295) | 159,569 | 2,627,186 | 0 different |
| 02GATE2 | 49 / 147 | 625 | 1328 (321) | 159,569 | 2,939,204 | 0 different |
| 04BALIN1 | 49 / 123 | 468 | 1328 (332) | 159,569 | 2,870,696 | 0 different |
| 13AMON1 | 49 / 135 | 529 | 1328 (320) | 159,569 | 2,678,573 | 0 different |
| 14FANG2 | 52 / 150 | 609 | 1328 (285) | 159,569 | 2,785,685 | 0 different |
| 16ROHAN1 | 65 / 183 | 959 | 1328 (246) | 159,569 | 2,684,859 | 0 different |
| 16ROHAN2 | 66 / 191 | 953 | 1328 (231) | 159,569 | 2,333,394 | 0 different |
| 16ROHAN3 | 64 / 175 | 833 | 1328 (233) | 159,569 | 3,069,561 | 0 different |
| 17TOP1 | 59 / 169 | 851 | 1328 (246) | 159,569 | 3,452,050 | 0 different |
| 18HOLE1 | 61 / 178 | 971 | 1328 (267) | 159,569 | 2,379,880 | 0 different |
| 20YARD1 | 62 / 172 | 826 | 1328 (220) | 159,569 | 2,499,856 | 0 different |
| 21ORTH1 | 45 / 136 | 624 | 1328 (321) | 159,569 | 2,960,446 | 0 different |
| 21ORTH2 | 52 / 146 | 644 | 1328 (294) | 159,569 | 3,336,923 | 0 different |
| all 14 | | 9881 | 18592 (3901) | 2,233,966 | 38,468,559 | 0 different |

Each level runs 200 rounds (LOTR_VARIANTS=200); the pool runs full (4096 particles alive) on
every level, so emitElement's "no particle left" path is covered.

Found on the way:
- **A recompiler bug in the PC build (recomp/twotowers):** in ClPfxSystem::tick three
  conditional jumps share a target with other comparisons (0x3bd12, 0x3bfdc, 0x3c191), and the
  lifted code tests a stale `_flags` variable there instead of the comparison. So in the
  recompiled game a pattern with start rule 3 (start after a time), 5 or 6 (after another
  pattern stops / dies) starts on its first frame, and lights with those start / stop rules
  switch at once. The port follows the Xbox (the assembly); `pfx_recomp_quirks = 1`
  reproduces the recompiled build for the oracle. Other `if (_flags ...)` sites exist in the
  generated code (30 in recomp_0000.c alone) and may hide similar bugs elsewhere.
- emitFountainNoPos with "velocity not turned" leaves the particle's velocity as the pool held
  it (the Xbox only writes it in the turned case); the port keeps the stale value the same way.
- The emission count is truncated from the x87 product in emitFountain / NoPosVel but from its
  float in emitFountainNoPos.
- A pattern's start / stop rule 4-6 index 0 would read the system's time field as a pattern
  pointer on the Xbox; no level uses it (the port treats it as "none").

### Particles, second slice: quads (2026-11-25)

emitFountainQuad (0x353f0), emitCircleQuad (0x359c0) and tickGravityQuad (0x33e10), with the
Euler-angle helpers (0x30540, 0x25800, 0xff246, 0x34ce0, the octant "atan2" 0x189f0 written
again with the x87's unrounded result, the CRT asin 0xff698). Same test `pfx`, which now also
compares each particle's angles (+0x50) and spin (+0x60) and the pattern's circle angle
(+0x8c); the oracle runs the start-up initializers of the constants these read (2 pi 0x108840,
degrees <-> radians 0x109c80 / 0x109ca0 / 0x109cc0).

| level | effects run / all | systems started (with a light) | quad / circle-quad emitters started | particles compared | result |
|---|---|---|---|---|---|
| 00ISUL1 | 105 / 130 | 1328 (282) | 1356 / 9 | 3,484,759 | 0 different |
| 01WEAT1 | 92 / 108 | 1328 (328) | 1113 / 15 | 3,811,367 | 0 different |
| 02GATE2 | 113 / 147 | 1328 (280) | 1484 / 15 | 4,255,114 | 0 different |
| 04BALIN1 | 97 / 123 | 1328 (347) | 1142 / 16 | 3,536,928 | 0 different |
| 13AMON1 | 105 / 135 | 1328 (288) | 1165 / 9 | 2,824,602 | 0 different |
| 14FANG2 | 119 / 150 | 1328 (263) | 1405 / 17 | 3,687,339 | 0 different |
| 16ROHAN1 | 140 / 183 | 1328 (227) | 1327 / 14 | 5,185,469 | 0 different |
| 16ROHAN2 | 141 / 191 | 1328 (216) | 1305 / 7 | 3,931,865 | 0 different |
| 16ROHAN3 | 133 / 175 | 1328 (221) | 1309 / 11 | 2,329,343 | 0 different |
| 17TOP1 | 119 / 169 | 1328 (287) | 1241 / 14 | 2,987,057 | 0 different |
| 18HOLE1 | 123 / 178 | 1328 (266) | 1294 / 10 | 3,302,964 | 0 different |
| 20YARD1 | 123 / 172 | 1328 (258) | 1116 / 10 | 3,593,710 | 0 different |
| 21ORTH1 | 100 / 136 | 1328 (326) | 1443 / 17 | 3,515,520 | 0 different |
| 21ORTH2 | 111 / 146 | 1328 (303) | 1403 / 19 | 3,801,060 | 0 different |
| all 14 | | 18592 (3892) | 18103 / 183 | 50,247,097 | 0 different |

Notes: the circle emitter builds its angle matrix on an identity first (0x25800 = identity x
Euler), which can turn a -0 into +0 before the angles are read back, so the port does the same
multiplication. Before this slice 45-66 effects per level could run, now 92-141 of 108-191.

### Particles, third slice: ClParticleManager and ClParticleObj (2026-11-25)

Test `pfxmgr`. Both sides get the level's collision tree (as test `scene`, for
ClSceneRegistration), a sector table (0x3c35c0, a random eighth of the sectors off and some
switching during the run), a stand-in CYoGameData (lists, count, hash table) and the level's
particle file; the Xbox builds its 64 particle objects with its own ClParticleManager::
initialize (0x8e270, allocator arena at 0x03c00000). Then random steps: generateParticle (a
runnable effect, sometimes -1 or an unknown id; random position in the level's box, rotation,
lifetime -1 or 0.05-3 s), destroyParticle by id (sometimes unknown) or by object, hard or soft,
SetActive / SetSectorActive on a random object, and frames (random dt and wind; every object of
the level's type-9 list updates - 0x8e9a0, with its "seen" flag 0x8000 toggled at random - then
the manager's update 0x8e360). After every step: both lists of the manager (order, counts,
tails), every entry (id, start, lifetime), all 64 objects (flags +0x110, position, rotation, the
effect, soft-kill bit, scene word +0x118 and sector, the bounding info from the effect's box,
+0x2c0), each object's system, patterns and particles, the level's type-9 list, object count
and hash table, the pool's free list and the random seed.

| level | steps | effects started (with all 64 busy) | destroys (soft) | object updates | particles compared | result |
|---|---|---|---|---|---|---|
| 00ISUL1 | 3000 | 831 (277) | 401 (204) | 94,627 | 5,649,058 | 0 different |
| 01WEAT1 | 3000 | 830 (209) | 404 (202) | 90,874 | 5,085,501 | 0 different |
| 02GATE2 | 3000 | 824 (111) | 413 (209) | 78,235 | 5,122,625 | 0 different |
| 04BALIN1 | 3000 | 829 (214) | 382 (184) | 92,717 | 5,176,491 | 0 different |
| 13AMON1 | 3000 | 855 (100) | 365 (188) | 61,491 | 3,537,636 | 0 different |
| 14FANG2 | 3000 | 844 (177) | 370 (178) | 92,792 | 5,901,461 | 0 different |
| 16ROHAN1 | 3000 | 869 (266) | 380 (191) | 92,168 | 5,830,515 | 0 different |
| 16ROHAN2 | 3000 | 865 (152) | 402 (211) | 70,812 | 4,234,895 | 0 different |
| 16ROHAN3 | 3000 | 829 (1) | 373 (174) | 69,404 | 4,044,837 | 0 different |
| 17TOP1 | 3000 | 847 (0) | 396 (186) | 4,701 | 166,875 | 0 different |
| 18HOLE1 | 3000 | 836 (264) | 392 (205) | 94,787 | 5,223,709 | 0 different |
| 20YARD1 | 3000 | 849 (282) | 367 (166) | 95,722 | 4,848,282 | 0 different |
| 21ORTH1 | 3000 | 875 (158) | 388 (204) | 89,087 | 4,124,161 | 0 different |
| 21ORTH2 | 3000 | 830 (229) | 368 (190) | 95,694 | 5,537,033 | 0 different |
| all 14 | 42000 | 11813 (2440) | 5401 (2692) | 1,123,111 | 64,483,079 | 0 different |

Found:
- The recompiled PC build wraps generateParticle (twotowers_manual.c, "1.8.2 more particle
  effects at once"): it grows the pool up to 512 objects (RECOMP_FX_MAX) instead of ending the
  oldest effect at 64. The test calls the original underneath (sub_0008E470_gen); the port keeps
  the Xbox's 64.
- The particle objects' names are not hashed (CObj +0x14 stays 0), so all 64 share hash 0 in the
  level's table (slots 0, 1, 2, ...); world_unregister (new, CYoGameData::RemoveObject 0x198d0)
  clears the first slot with the same hash, not necessarily the object's own.
- CCollObj::SetPosition (0xde630) also refreshes the bounding info from the (old) effect's box.
- An object's effect only ticks while it is "seen" (+0x110 bit 15), the first byte of its
  header's light word (+0x20) is non-zero, or it is being soft-killed; otherwise it follows
  its object but stands still.

### Particles, fourth slice: meshes and trails (2026-11-25)

emitFountainGeometry (0x34d70) / tickGravityGeometry (0x33610) - props flying as particles -
and emitFountainTrail (0x31910) / tickGravityTrail (0x33220) - a head particle with a chain of
points taken straight from the pool, the last point recycled to the front each frame;
initializeTrailHead (0x3b410). Test `pfx` (200 rounds per level) with trail heads now included;
the particle comparison follows the kind (billboard / quad: frames and flips, quads also angles
and spin; meshes: angles at +0x48, spin at +0x58, prop index +0x68; trail heads: the head word
+0x48, first / last point and count, then every point's position and links), and the free
pool entries are compared on the fields every particle has (the Xbox's overlapping fields hold
stale bytes of earlier kinds there). Test `pfxmgr` was run again (the particle record changed).

| level | effects run / all | trail / mesh emitters started | particles compared (pfx) | pfx | pfxmgr (3,000 steps) |
|---|---|---|---|---|---|
| 00ISUL1 | 121 / 130 | 149 / 114 | 3,125,851 | 0 different | 0 different |
| 01WEAT1 | 103 / 108 | 212 / 61 | 4,221,762 | 0 different | 0 different |
| 02GATE2 | 135 / 147 | 157 / 203 | 3,990,300 | 0 different | 0 different |
| 04BALIN1 | 115 / 123 | 165 / 130 | 3,342,938 | 0 different | 0 different |
| 13AMON1 | 125 / 135 | 153 / 202 | 3,525,515 | 0 different | 0 different |
| 14FANG2 | 142 / 150 | 165 / 277 | 3,794,283 | 0 different | 0 different |
| 16ROHAN1 | 161 / 183 | 151 / 151 | 3,804,238 | 0 different | 0 different |
| 16ROHAN2 | 167 / 191 | 197 / 288 | 3,460,448 | 0 different | 0 different |
| 16ROHAN3 | 156 / 175 | 210 / 190 | 3,117,153 | 0 different | 0 different |
| 17TOP1 | 145 / 169 | 166 / 233 | 4,278,801 | 0 different | 0 different |
| 18HOLE1 | 153 / 178 | 207 / 260 | 3,982,098 | 0 different | 0 different |
| 20YARD1 | 150 / 172 | 156 / 226 | 2,704,038 | 0 different | 0 different |
| 21ORTH1 | 115 / 136 | 202 / 102 | 3,432,380 | 0 different | 0 different |
| 21ORTH2 | 128 / 146 | 146 / 129 | 3,815,090 | 0 different | 0 different |
| all 14 | | 2436 / 2566 | 50,594,895 | 0 different | |

Notes: the trail emitter leaves its loop when the pool is empty (the others skip the particle
and go on); the mesh bounds count each particle as a box of half size 2 (0x1709b4); both ticks
only act on their own render kind (meshes 2; trails do not check).

### Particles, fifth slice: lightning and the ellipsoid (2026-11-25)

emitEllipsoid (0x31500) and emitLightning (0x31d90) / tickLightning (0x338c0): a lightning head
(initializeTrailHead) with (segments - 1) points from the pool spread from the head to a random
end point with random jitter (the last point exactly at the end); every interval the bolt is
struck again (points placed afresh between the head and the last point). Tests `pfx` (200
rounds per level, lightning heads now compared with their bolt fields +0x58..+0x7c and their
points) and `pfxmgr` (3,000 steps per level).

| level | effects run / all | ellipsoid / lightning emitters started | particles compared (pfx) | pfx | pfxmgr (3,000 steps) |
|---|---|---|---|---|---|
| 00ISUL1 | 128 / 130 | 87 / 0 | 2,875,403 | 0 different | 0 different |
| 01WEAT1 | 108 / 108 | 104 / 0 | 3,337,598 | 0 different | 0 different |
| 02GATE2 | 146 / 147 | 67 / 102 | 3,211,336 | 0 different | 0 different |
| 04BALIN1 | 121 / 123 | 41 / 120 | 2,876,215 | 0 different | 0 different |
| 13AMON1 | 134 / 135 | 51 / 124 | 3,489,773 | 0 different | 0 different |
| 14FANG2 | 149 / 150 | 114 / 18 | 3,465,775 | 0 different | 0 different |
| 16ROHAN1 | 183 / 183 | 209 / 93 | 3,653,381 | 0 different | 0 different |
| 16ROHAN2 | 188 / 191 | 224 / 52 | 3,317,533 | 0 different | 0 different |
| 16ROHAN3 | 174 / 175 | 194 / 74 | 4,155,314 | 0 different | 0 different |
| 17TOP1 | 166 / 169 | 198 / 121 | 2,748,951 | 0 different | 0 different |
| 18HOLE1 | 177 / 178 | 184 / 92 | 3,803,247 | 0 different | 0 different |
| 20YARD1 | 171 / 172 | 241 / 76 | 4,020,893 | 0 different | 0 different |
| 21ORTH1 | 130 / 136 | 94 / 186 | 3,165,968 | 0 different | 0 different |
| 21ORTH2 | 144 / 146 | 106 / 164 | 3,807,793 | 0 different | 0 different |
| all 14 | | 1914 / 1222 | 47,929,180 | 0 different | |

Notes: the lightning emitter places its bolt without the emitter's matrix (only the emitter's
position and move); the ellipsoid's pitch is measured from the z axis (x = rx sin p cos y, y =
ry sin p sin y, z = rz cos p), not from the plane as docs/formats.md first had it; tickLightning
only acts on render kind 3 and its bounds add the jitter box to each point.

### Particles, sixth slice: the circle and the line (2026-11-25)

emitCircle (0x31040): each particle at (radius, 0, 0) turned about z by the pattern's circle
angle (+0x8c, degrees), which advances by speed x dt over the frame (a share per particle) and
is kept in 0..360. emitLineSequence (0x32380): each particle at A + t (B - A), t (also +0x8c)
stepping by +0x38 per particle and wrapping back past 1. Tests `pfx` (200 rounds per level) and
`pfxmgr` (3,000 steps per level).

| level | effects run / all | circle / line emitters started | particles compared (pfx) | pfx | pfxmgr (3,000 steps) |
|---|---|---|---|---|---|
| 00ISUL1 | 128 / 130 | 0 / 0 | 2,875,403 | 0 different | 0 different |
| 01WEAT1 | 108 / 108 | 0 / 0 | 3,337,598 | 0 different | 0 different |
| 02GATE2 | 146 / 147 | 0 / 0 | 3,211,336 | 0 different | 0 different |
| 04BALIN1 | 121 / 123 | 0 / 0 | 2,876,215 | 0 different | 0 different |
| 13AMON1 | 134 / 135 | 0 / 0 | 3,489,773 | 0 different | 0 different |
| 14FANG2 | 149 / 150 | 0 / 0 | 3,465,775 | 0 different | 0 different |
| 16ROHAN1 | 183 / 183 | 0 / 0 | 3,653,381 | 0 different | 0 different |
| 16ROHAN2 | 189 / 191 | 0 / 6 | 3,530,031 | 0 different | 0 different |
| 16ROHAN3 | 174 / 175 | 0 / 0 | 4,155,314 | 0 different | 0 different |
| 17TOP1 | 166 / 169 | 0 / 0 | 2,748,951 | 0 different | 0 different |
| 18HOLE1 | 177 / 178 | 0 / 0 | 3,803,247 | 0 different | 0 different |
| 20YARD1 | 171 / 172 | 0 / 0 | 4,020,893 | 0 different | 0 different |
| 21ORTH1 | 134 / 136 | 42 / 0 | 3,109,195 | 0 different | 0 different |
| 21ORTH2 | 145 / 146 | 15 / 0 | 3,180,631 | 0 different | 0 different |
| all 14 | 2125 / 2143 | 57 / 6 | 47,457,743 | 0 different | |

Notes: the line's x offset is rounded to a float before the multiply, y and z are not (x87
order kept); emitCircle's second box (+0x10 / +0x1c) is the velocity min / max, like the
fountain's.

### Particles, seventh slice: the plain gravity ticks (2026-11-25)

tickGravity (0x32780: random acceleration in a box, drag, wind), tickGravityNoChange (0x32b60:
move only) and tickGravityZGrav (0x32d60: constant z gravity): the general gravity ticks
without the colour / size ramps; all three grow the pattern's bounds by each particle's
centre +- its size. Tests `pfx` (200 rounds per level) and `pfxmgr` (3,000 steps per level).

| level | effects run / all | particles compared (pfx) | pfx | pfxmgr (3,000 steps) |
|---|---|---|---|---|
| 00ISUL1 | 130 / 130 | 3,228,623 | 0 different | 0 different |
| 01WEAT1 | 108 / 108 | 3,337,598 | 0 different | 0 different |
| 02GATE2 | 147 / 147 | 3,440,011 | 0 different | 0 different |
| 04BALIN1 | 123 / 123 | 3,346,542 | 0 different | 0 different |
| 13AMON1 | 135 / 135 | 3,014,085 | 0 different | 0 different |
| 14FANG2 | 150 / 150 | 3,681,138 | 0 different | 0 different |
| 16ROHAN1 | 183 / 183 | 3,653,381 | 0 different | 0 different |
| 16ROHAN2 | 191 / 191 | 3,466,943 | 0 different | 0 different |
| 16ROHAN3 | 175 / 175 | 2,955,703 | 0 different | 0 different |
| 17TOP1 | 169 / 169 | 3,611,796 | 0 different | 0 different |
| 18HOLE1 | 178 / 178 | 3,249,579 | 0 different | 0 different |
| 20YARD1 | 172 / 172 | 3,307,976 | 0 different | 0 different |
| 21ORTH1 | 136 / 136 | 3,370,842 | 0 different | 0 different |
| 21ORTH2 | 146 / 146 | 3,814,243 | 0 different | 0 different |
| all 14 | 2143 / 2143 | 47,478,460 | 0 different | |

### Particles: the particle object's message 0x2e (2026-11-25)

ClParticleObj::HandleMessage (0x8eaa0): message 0x2e carries the parent's matrix (+0x20); the
object's place on the parent (+0x2c0) times it becomes the object's matrix through
CEngineObj::SetMatrix (0x97980: the old matrix kept at +0xa0, the position from row 3, the
angles from 0x34ce0), and with a parent (+0x11c) the object takes the parent's sector
(SetSectorIndex 0x97920). Other messages go to ClScriptObj::HandleMessage (0x922a0), which does
nothing for these objects. Test `pfxmgr` (3,000 steps per level) now also sends message 0x2e
(random parent matrix, sometimes a random place on the parent, half of them with a stand-in
parent whose sector is random) and compares the object's matrix and previous matrix once a
message has set them (the matrix SetPosition / SetRotation build uses the world's sinf / cosf,
not bit-exact by design), the rotation's w and the fixed-sector word.

| level | messages 0x2e | with a parent | pfxmgr (3,000 steps) |
|---|---|---|---|
| 00ISUL1 | 191 | 91 | 0 different |
| 01WEAT1 | 183 | 90 | 0 different |
| 02GATE2 | 182 | 100 | 0 different |
| 04BALIN1 | 196 | 84 | 0 different |
| 13AMON1 | 187 | 94 | 0 different |
| 14FANG2 | 180 | 101 | 0 different |
| 16ROHAN1 | 176 | 79 | 0 different |
| 16ROHAN2 | 168 | 97 | 0 different |
| 16ROHAN3 | 211 | 117 | 0 different |
| 17TOP1 | 176 | 95 | 0 different |
| 18HOLE1 | 201 | 112 | 0 different |
| 20YARD1 | 181 | 88 | 0 different |
| 21ORTH1 | 182 | 100 | 0 different |
| 21ORTH2 | 192 | 98 | 0 different |
| all 14 | 2606 | 1346 | 0 different |

### Particles in the game loop (2026-11-25)

world_load_level now does the particle parts of CYoGameData::initAndLoad / parseBFFEntries
(src/game/fx/pfx_level.c): at the start ClPfxMachine::setHeaderInvalid and
ClParticleManager::initialize; in table order the tag-0 world (its collision opened, the scene
registration initialized: the particle objects register in the world tree there) and the
tag-700 asset (copied, ClPfxMachine::initialize). world_update calls
ClParticleManager::update before the object walk, as CYoGameData::Update does; the particle
objects (type 9) update in that walk. `tests/pfx_level_check` (not an oracle): every Xbox
level loaded the normal way, 900 frames at 30 a second, an effect of the level started every
10 frames at a random place in the world's box for the first 600 (a third with a lifetime,
some ended early by id), then all stopped softly and run until the last particle has gone.

| level | effects started | most objects at once | most particles at once | most in the world tree | frames to empty after the 900 | all ended |
|---|---|---|---|---|---|---|
| 00ISUL1 | 60 | 28 | 1,047 | 28 | 0 | yes |
| 01WEAT1 | 60 | 31 | 1,005 | 31 | 24 | yes |
| 02GATE2 | 60 | 22 | 927 | 22 | > 3,000 | yes (1 ended hard) |
| 04BALIN1 | 60 | 29 | 1,159 | 29 | 0 | yes |
| 13AMON1 | 60 | 28 | 1,170 | 28 | 0 | yes |
| 14FANG2 | 60 | 23 | 1,316 | 23 | 0 | yes |
| 16ROHAN1 | 60 | 28 | 1,230 | 28 | > 3,000 | yes (1 ended hard) |
| 16ROHAN2 | 60 | 24 | 880 | 24 | 0 | yes |
| 16ROHAN3 | 60 | 17 | 953 | 17 | 0 | yes |
| 17TOP1 | 60 | 31 | 1,040 | 31 | 180 | yes |
| 18HOLE1 | 60 | 34 | 1,301 | 34 | 4 | yes |
| 20YARD1 | 60 | 23 | 750 | 23 | > 3,000 | yes (1 ended hard) |
| 21ORTH1 | 60 | 29 | 1,121 | 29 | 0 | yes |
| 21ORTH2 | 60 | 28 | 1,416 | 28 | 139 | yes |

The one effect left on 02GATE2, 16ROHAN1 and 20YARD1 (effects 441, 373, 133) keeps particles
whose kill rule is killAlpha with nothing fading them, so they live on after a soft stop - as
on the Xbox (killAlpha is oracle-checked); the game ends such effects hard (level end, sector
off). The test then ends them hard: 0 objects, 0 particles, 0 in the tree on every level.
world_check (PS2 and Xbox data) still loads every level; PS2 levels get no effects (their
asset is not the Xbox format the port follows).

### Particle drawing, first slice: trails and lightning (2026-11-25)

src/game/fx/pfx_draw.c: the trail pass 0x38590 and the lightning pass 0x38d00, which build
their strips on the CPU and hand them to DrawVerticesUP. The port hands the same to a
PfxDrawSink (blend states, texture number, vertices). Test `pfxdraw` = test `pfx` (60 rounds per
level) with every running trail / lightning pattern drawn after each frame on both sides, with a
random camera, a quarter of the draws as the reflected pass. The Xbox side runs against a
stand-in Direct3D device (a pushbuffer in guest memory; no pending state, a pixel shader set, the
strip vertex layout); its pushbuffer is decoded (render states 0x348 / 0x350, texture offset
0x1b00, Begin 0x17fc, inline vertices 0x1818) and compared event by event and word by word with
the port's sink; the random seed and the strip counter 0x2a968c are compared after each draw.

| level | trail draws | lightning draws | vertices compared | result |
|---|---|---|---|---|
| 00ISUL1 | 9,136 | 0 | 243,404 | 0 different |
| 01WEAT1 | 6,368 | 0 | 42,688 | 0 different |
| 02GATE2 | 6,426 | 6,086 | 181,066 | 0 different |
| 04BALIN1 | 7,959 | 3,352 | 102,094 | 0 different |
| 13AMON1 | 7,024 | 4,271 | 139,666 | 0 different |
| 14FANG2 | 3,366 | 238 | 27,160 | 0 different |
| 16ROHAN1 | 6,462 | 2,730 | 142,230 | 0 different |
| 16ROHAN2 | 7,414 | 2,757 | 164,678 | 0 different |
| 16ROHAN3 | 6,322 | 1,875 | 117,464 | 0 different |
| 17TOP1 | 6,069 | 4,230 | 136,776 | 0 different |
| 18HOLE1 | 7,076 | 2,975 | 141,614 | 0 different |
| 20YARD1 | 6,403 | 2,616 | 117,326 | 0 different |
| 21ORTH1 | 9,967 | 8,367 | 334,920 | 0 different |
| 21ORTH2 | 5,092 | 7,456 | 207,454 | 0 different |
| all 14 | 95,084 | 46,953 | 2,098,540 | 0 different |

Notes: one texture per pattern (the first head's frame; SetTexture is outside the head loop);
a trail is widened by its head's size along its whole length; lightning draws a curve through
the head and its points (de Casteljau, the compiler's two rounding shapes kept), N steps (head
+0x7c, an integer), each step's point jittered by three SfRandf draws (z, y, x) in the box
bolt_a..bolt_b - drawing a bolt advances the shared random sequence, as on the Xbox.

### Particle drawing, second slice: billboards (2026-11-25)

pfx_draw_collect (0x39dd0: a 0x3c-byte record per particle - colour, position, size, frame,
flips, a 16-bit depth key = view z x 12 through camera +0x670 - and a second record for the
next frame when the pattern blends frames), pfx_draw_sort (0x37180: two stable counting passes
on the key's bytes) and pfx_draw_sorted (0x38400: back to front, the vertex shader constants
c68..c6b and DrawVertices of the static quad per record, the texture changed with the frame);
pfx_draw_additive (0x37f10: additive / subtractive patterns one at a time, the same constants).
Test `pfxdraw` (40 rounds per level) now also collects every normal-blend pattern each frame on
both sides and compares the record array after collecting and after sorting, then the sorted
draw and every additive / subtractive pattern through the pushbuffer (constants 0x1ea4 /
0x0b80, DrawVertices 0x17fc / 0x1810).

| level | records compared | billboards compared | additive pattern draws | result |
|---|---|---|---|---|
| 00ISUL1 | 388,360 | 425,544 | 24,174 | 0 different |
| 01WEAT1 | 303,858 | 383,584 | 23,276 | 0 different |
| 02GATE2 | 547,270 | 391,617 | 17,482 | 0 different |
| 04BALIN1 | 392,514 | 351,150 | 19,155 | 0 different |
| 13AMON1 | 298,398 | 307,158 | 18,249 | 0 different |
| 14FANG2 | 510,516 | 346,116 | 14,579 | 0 different |
| 16ROHAN1 | 574,116 | 497,862 | 21,710 | 0 different |
| 16ROHAN2 | 437,296 | 405,958 | 17,432 | 0 different |
| 16ROHAN3 | 346,634 | 369,356 | 16,373 | 0 different |
| 17TOP1 | 539,688 | 470,520 | 20,589 | 0 different |
| 18HOLE1 | 394,070 | 383,236 | 18,804 | 0 different |
| 20YARD1 | 384,652 | 495,614 | 24,628 | 0 different |
| 21ORTH1 | 171,928 | 368,218 | 25,297 | 0 different |
| 21ORTH2 | 368,234 | 432,778 | 20,608 | 0 different |
| all 14 | 5,657,534 | 5,628,711 | 282,356 | 0 different |

Notes: for particles that do not animate, +0x4b / +0x4d (next frame, blend) are not set on the
Xbox - they hold what the pool element's earlier use left (the port keeps those overlapping
fields apart) - yet a frame-blending pattern reads them; the test takes those two bytes from the
Xbox as inputs. Patterns with a particle count but an empty list (about 25,000 a level in the
test) are skipped by the additive check: 0x37f10 would read its first particle from address 0
(the port draws nothing). Not yet ported: the pass order of 0x3a170 with its offscreen
256x256 pass (0x365b0 / 0x362b0) and render states, quads 0x37860, meshes.

### Particle drawing, third slice: quads and the pass order (2026-11-25)

pfx_draw_quads (0x37860: per pattern c60 = the pivot offset, c64 = the pattern's matrix when
emitter-local, transposed; per quad c68 position, c69 half sizes from the block's +0x6c /
+0x68, c6a colour, c6b flips, c6c..c6f the rotation matrix built from the three angles with
the x87 sin / cos; the degrees -> radians constant 0x3a3118 is set at start-up by 0x109d60),
the frame queue (pfx_draw_begin / pfx_draw_system / pfx_draw_pattern: startDrawing 0x36d60,
ClPfxSystem::draw 0x3b790, drawPattern 0x36e00 - at most 0x400 patterns) and pfx_draw_end (the
pass order of endDrawing 0x3a170: preset, quads, billboards collected and sorted, the 256 x 256
pass or the direct sorted draw, additive patterns, lightning, trails; the debug counters
cleared). PfxDrawSink gained quad_space / quad, render_state (source blend, destination blend,
blend op, colour mask) and pass markers (what the renderer sets up at each pass).

Test `pfxdraw` (40 rounds per level): every frame also runs the Xbox's whole endDrawing on the
stand-in device with the same queue as the port and compares the complete decoded stream (render
states, textures, every billboard and quad, the order) with pfx_draw_end; the per-pass checks
remain. The event log now fails the test when it fills up (its old limits, 256 events / 4,096
words per draw, cut the comparison of large sorted draws short in the billboard slice: the
counts in that table were events seen, not all compared; this run compares them in full).

| level | whole frames | quads | records | billboards | additive draws | trail draws | lightning draws | result |
|---|---|---|---|---|---|---|---|---|
| 00ISUL1 | 5,676 | 415,258 | 403,262 | 989,472 | 24,275 | 5,411 | 0 | 0 different |
| 01WEAT1 | 4,903 | 330,778 | 346,534 | 879,172 | 21,228 | 3,139 | 0 | 0 different |
| 02GATE2 | 4,928 | 491,228 | 554,924 | 801,758 | 17,209 | 6,237 | 3,016 | 0 different |
| 04BALIN1 | 4,491 | 365,990 | 433,814 | 832,328 | 19,660 | 5,727 | 1,365 | 0 different |
| 13AMON1 | 5,090 | 406,294 | 328,186 | 690,768 | 20,109 | 4,666 | 4,251 | 0 different |
| 14FANG2 | 5,302 | 482,850 | 556,098 | 926,656 | 21,266 | 3,736 | 1,396 | 0 different |
| 16ROHAN1 | 4,810 | 289,014 | 698,060 | 1,203,364 | 18,985 | 4,960 | 2,853 | 0 different |
| 16ROHAN2 | 3,771 | 315,410 | 341,878 | 657,900 | 11,602 | 1,864 | 436 | 0 different |
| 16ROHAN3 | 4,367 | 377,306 | 686,186 | 1,033,368 | 15,701 | 4,233 | 2,654 | 0 different |
| 17TOP1 | 5,076 | 456,316 | 463,342 | 812,336 | 16,972 | 8,217 | 2,112 | 0 different |
| 18HOLE1 | 4,331 | 331,222 | 444,588 | 778,600 | 16,655 | 4,083 | 2,135 | 0 different |
| 20YARD1 | 5,696 | 262,462 | 399,184 | 949,916 | 21,482 | 4,601 | 2,960 | 0 different |
| 21ORTH1 | 4,907 | 547,270 | 162,594 | 584,500 | 23,640 | 5,648 | 2,720 | 0 different |
| 21ORTH2 | 5,080 | 350,098 | 418,188 | 765,846 | 19,992 | 4,541 | 5,207 | 0 different |
| all 14 | 68,428 | 5,421,496 | 6,236,838 | 11,905,984 | 268,776 | 67,063 | 31,105 | 0 different |

Limits of the whole-frame check: trail and lightning patterns are left out of its queue (the
vertex shader switch before them needs the game's shader table, which the stand-in device does
not have; they are checked by their own calls), and the 256 x 256 pass is switched off on both
sides (0x18d561; its composite draws through fixed-function state the stand-in cannot do) - its
two sorted draws are the checked pfx_draw_sorted, its states follow the code. Meshes are not
ported yet.

### Particle drawing, fourth slice: mesh particles (2026-11-26)

drawPattern 0x36e00 for render kind 2: per particle a matrix - the identity times scale(size,
size, size) (0x2b770), rotation x, y, z by mesh_rot x the degrees constant (0x24030 / 0x2b590 /
0x2b680, D3DX-style, each M = M x R through 0xff246), the position as the last row, times the
pattern's matrix when emitter-local - handed with the particle's colour and the emitter block's
+0x6c / +0x6d flags to the prop drawing 0x3d8a0 (which files it in the display list). The model
is looked up once per pattern from the first particle's prop number in the table at 0x32aeb8
(entries {prop number, model, ...}; the asset's props). Port: pfx_draw_pattern -> sink->mesh
(PfxMesh: prop, matrix, colour, flags), pfx_draw_mesh_matrix. Test `pfxdraw`: every mesh
particle's matrix built with the Xbox's own helpers in drawPattern's order and compared word for
word with the port's.

| level | mesh table entries | mesh matrices compared | whole frames | result |
|---|---|---|---|---|
| 00ISUL1 | 3 | 13,640 | 5,676 | 0 different |
| 01WEAT1 | 3 | 2,734 | 4,903 | 0 different |
| 02GATE2 | 3 | 21,562 | 4,928 | 0 different |
| 04BALIN1 | 3 | 10,899 | 4,491 | 0 different |
| 13AMON1 | 3 | 16,686 | 5,090 | 0 different |
| 14FANG2 | 3 | 30,245 | 5,302 | 0 different |
| 16ROHAN1 | 3 | 19,482 | 4,810 | 0 different |
| 16ROHAN2 | 3 | 21,530 | 3,771 | 0 different |
| 16ROHAN3 | 3 | 9,501 | 4,367 | 0 different |
| 17TOP1 | 3 | 29,874 | 5,076 | 0 different |
| 18HOLE1 | 3 | 15,516 | 4,331 | 0 different |
| 20YARD1 | 3 | 17,415 | 5,696 | 0 different |
| 21ORTH1 | 3 | 6,179 | 4,907 | 0 different |
| 21ORTH2 | 3 | 13,258 | 5,080 | 0 different |
| all 14 | | 228,521 | | 0 different |

Not ported (renderer side): the prop drawing itself (0x3d8a0 -> 0x503d0: lights near the
object, display-list buckets), and the Xbox's skip while its display list is nearly full
(0x505d0: fewer than 30 of 300 slots).

Resolved (2026-11-26): the patterns "with a particle count but an empty list" skipped by the
drawing checks come only from the test. ClPfxPattern::initialize (pfx_pattern_initialize, as
the Xbox's) clears the list but keeps the count, and test `pfx` re-initializes running systems
without releasing them first in two restarts out of three. The game always releases first
(ClParticleObj::createParticleSystem after destroyParticleSystem; the manager's objects come
released), so the count is 0 there and the drawing passes never read address 0. The additive
check's skip also counted ordinary empty patterns (count 0, nothing drawn on either side); it
now counts only the real case (about 4,000-6,000 a level at 30 rounds).

## The effect services: HeatHaze, Sparks, LightGlow (2026-11-26, src/game/world/fx_services.c, oracle `fx_services`)

ClHeatHazeService (0x1f), ClSparksService (0x20) and ClLightGlowService (0x21) against the Xbox
handlers 0xbf160 / 0xbf260 / 0xbf6a0 on the real Xbox ServiceManager (as `dmg_services`), with
the level's weapon database on both sides. Per round three stand-in actors (random rotation +
translation matrices, weapons from the database or none, flags114 bits 4 / 9 at random, the
master locking on the player or not, the hero's damage kind 0-3) and one request: Sparks (with or
without the actor, random point near it, particle / sound ids given or not), LightGlow or
HeatHaze (random values; a third of them with a lifetime). Up to 12 frames each (dt 1/30 s or
1-60 ms). Compared every frame: the request's dead flag and delay / lifetime, SfRandf's seed;
when a spark fires, its position, sound id, falloff and pitch (the Xbox handler's final stack
locals) and whether a particle was asked for (the Xbox's generateParticle count 0x43ac00);
each light glow's entry in the renderer's list (0x1ee300: the light's +0x10, the five values,
the flag).

| levels | requests | result |
|---|---|---|
| 14 / 14 | 3,000 each (about 630 sparks fired, 500 on a blade, 190 clamped to its end; 10,500 glows) | 0 different |

Not compared: the spark's particle id (the Xbox keeps no copy: its stack slot becomes the pitch)
- so the block damage / projectile particle choice is unchecked; the heat haze's renderer side
(0x200b0, a hook here); rand's sound pick (the C library's rand needs the Xbox's thread data:
the tests give one sound). A planted change (the dot product's sum in another order) was caught.

## The pickup / blast script commands (2026-11-26, src/game/world/item_bindings.c, oracle `item_bindings`)

SpawnPickup (215), DropPickup (199), HandPlacedPickup (468), PlayerNeedsPickup (464), SetBlast
(206) and SetBlastThrowParams (293), and ClGameObj::dropPickup, against the Xbox's own script
functions (from its function table 0x1755e0) on the same Lua stack, with the `pickups` stand-ins
(scene, object lists, pool, player) plus the blast database and manager and six plain objects
(droppers of random pickup types, a trigger). The Lua VM can only push strings it already has,
so the test objects borrow the level's object names (a small level shares them). Random calls:
the commands with fitting arguments, one in fifteen with one argument too few or too many or of
the wrong type; gDropPickups and the player's health / arrows changed now and then; the manager's
update in between. Compared after every call: everything `pickups` compares, every object list
in order and the name table, the blasts (type, place, owner), the throw values, gDropPickups,
the results and the stack, and whether a particle was asked for.

| levels | calls | result |
|---|---|---|
| 14 / 14 | 5,000 each (about 680 particles, 35 triggers moved) | 0 different |

Found on the way: ClGameObj's constructor gives +0x2f4 (weapon) -1 and +0x2f8 (dropped pickup
type) 9 = none, and the position's w 1 - pickup_construct now does the same. Not compared: the
particle ids (as in `fx_services`); HandPlacedPickup / PlayerNeedsPickup with unknown names (the
Xbox reads and writes through NULL). A planted change (DropPickup without the flags114 bit 4
check) was caught.

## The actor / object field commands (2026-11-27, src/game/world/actor_bindings.c, oracle `actor_bindings`)

55 commands (batch 1 of the level commands still missing: see RECON.md) against the Xbox's own
script functions (its function table 0x1755e0) on the same Lua stack. Twelve stand-in objects on
both sides: the player and five characters (types 2 / 3) with brains, two props, a weapon (type
0x16) and an arrow (0x11), two triggers; real CActor / ClGameObj vtable copies on the Xbox side
(GetHealth / GetMaxHealth / SetHealth / SetAlpha go through them), named after the level's
objects (shared on a small level) in both registries. Every round draws all their fields afresh
(the same on both sides): flags, health and maximum, the weapon's stats, arrows, masks, the
pointers (last stand, damage proxy, parent, brain target and leader), the brain's flags, its two
targeting sets and inputs, the trigger masks, the player / encounter switches, the hero and its
health upgrades now and then (the weapon database is loaded on both sides). Then one command
with fitting arguments (1 in 10 names unknown where the Xbox checks), and everything is compared,
with what the command returned (a number, a name or nil, and the stack).

| levels | calls | result |
|---|---|---|
| 14 / 14 | 5,000 each (all 55 commands drawn, about 1,150 results) | 0 different |

Found on the way: Ghidra's decompiles of SetHealth / SetProjectiles (every mode is capped, and
"Percent" scales the maximum), NoDie and UnFlagAttacking (shown as empty) were wrong - the
assembly says otherwise; DistanceBetween uses the single-precision SSE length (1 ulp off with
doubles). Not compared: wrong argument counts or types (the Xbox's report of one walks the VM's
call stack, which these direct calls do not have, and crashes - the other binding tests cover
the checks), Print (the Xbox's console printf needs the game set up), unknown names where the
Xbox reads or writes through NULL. A planted change (SetTargetableMask's fellowship bit 0x10 for
8) was caught.

Batches 2 and 3 (2026-11-27) added 28 commands to the same test - the collision switches, the
animation / brain inputs, StandUp, Block / Unblock, the display lists, EndDamaging and
OnShieldBroken. It now also compares each object's collision type and mask (+0x2a0 / +0x2a4),
its CAnimStateController's inputs, locked and remembered inputs, +0x52c, the shield flame, the
brain's +0xfc, the player's blocking flag and timer, and the queued messages (type and target).
Input numbers are mostly 0 - 69 with some from -100 to 500.

| levels | calls | result |
|---|---|---|
| 14 / 14 | 5,000 each (83 commands, all drawn) | 0 different |

Found on the way: inputs of 64 or more (by the low byte) do nothing on the Xbox. Not covered:
OnShieldBroken on a character with an animation set (the stand-ins have none, so no flame
particle is dropped); WeaponCollisionOff with live Weapon2World requests (not ported).

Batches 4 and 5 (2026-11-27): SetAnimMachine / SetBrainMachine, DetachFromBone, SetCameraShakeParams,
SetAragornArrow, ToggleShadow and GetFacingVector. The six characters now carry attachment lists
(up to four props / weapons / triggers on random bones; not characters, whose SetAlpha would
recurse), and the test also compares the lists, the messages' sender and +0x0c, the shot-shake
block (0x4acd40), +0x460 (shadows) and the last three results of a command.

| levels | calls | result |
|---|---|---|
| 14 / 14 | 5,000 each (90 commands, all drawn) | 0 different |

A planted change (the machine message's state + 1) was caught.

Batch 6 (2026-11-27): StopActor, FaceLastDetected, DetectTargetDeath, TrackTargetDir. The test
now runs the real ServiceManager on both sides (requests kept for 40 rounds, then both pools
emptied), with the Xbox's run-time constants set as `motion_objects` sets them, and compares every
service's requests (flags, die condition, master, trigger, the brain, FaceLastDetected's heading),
the brains' goto / helper requests and the characters' +0x4a4 / +0x4a8 (as places in the service
lists), the brains' +0x10 goto point and +0xb8 last-seen point.

| levels | calls | result |
|---|---|---|
| 14 / 14 | 5,000 each (95 commands, all drawn) | 0 different |

Found on the way: the port's octant heading and CBrain::Face were 1 ulp off the Xbox (float
arithmetic where the Xbox keeps x87 precision) - both fixed, the tests that use them rerun. (A
first run without the run-time 2 pi made the Xbox's headings 0.)

## Service-filing and experience commands (2026-11-26, src/game/world/svc_bindings.c)

Jostle (290), Wobble (294), HeatHaze (218), CreateTimerTrigger (356) and RotTo (9) were added to
oracle `svc_bindings` (the Xbox's own script functions on the same Lua stack, with its real
ServiceManager and the level's objects): each round the objects get random headings and one in
five a random parent, the MotionManagers' move / heading requests are cleared, and SfRandf's seed
is set on both sides. Compared after every call, besides the earlier lists (timers, fades, heading
locks): the jostle, wobble, heat haze, countdown and rotate-to request lists in order - header,
master, lifetime, trigger and every field (direction, saved matrix, amount / degrees, the five
heat haze values, the countdown's times / flags / target, the rotate-to duration / easing /
target / start) bit for bit - and the seed. GiveExperience (465) and AddToMaxExperience (466)
were added to oracle `item_bindings` (the hero's stats compared after every call).

| test | levels | calls | result |
|---|---|---|---|
| svc_bindings | 14 / 14 | 5,000 each (about 500 of each new command) | 0 different |
| item_bindings | 14 / 14 | 5,000 each (about 630 of each experience command) | 0 different |

Found: the direction Jostle / Wobble use is (0, 1, 0) turned by the Xbox's own Euler matrix
(0x25800: x87 sin / cos of the angles, products unrounded until stored) and D3DXMatrixMultiply's
SSE lanes, then D3DXVec3Normalize (coll_normalize_xbox, now shared); the run-time constants
2 pi (0x43b984 = pi + pi) and pi / 180 (0x43b98c = 0x3c8efa36, one ulp above the exact value) come
from start-up functions 0x110450 / 0x1104f0; the test had to give the Xbox MotionManagers their
master, as the game does. A planted sign change in the rotation was caught.

## ClPlayer, the hero the player controls (2026-11-26, src/game/player/, oracle `player`)

A fake player actor with a brain, four enemies with brains, a fake player camera (only what
ClPlayer reads: the module's mode and radius, the stick, the requested mode, +0x2c, the heading,
the user angle, +0x8d / +0x8e, the eye and look-at points), the level's enemy and upgrade
databases and the four heroes' stats and bought moves. Each round puts the same random state on
both sides - every ClPlayer static (98 fields, the Xbox address of each in `pl_map`), the hit
list, the closest attacker, the debug target, the objects (position, heading, flags +0x124 /
+0x49c, enemy id, arrows, anim inputs and lock-out, root scale, link / lock targets, the body
ranges), the brains (flags, goto point, inputs and lock-out, targets, +0x114, the weighting
sets), the camera, the hero, the mission, the moves, the kill meters, and the pad's memory
(0x6b2740.., pad 0 present) - then runs one of 69 ClPlayer functions on the Xbox and in the port
and compares all of that again, the pad memory and the return value. The port's pad hooks call
the Xbox's own pad layer on the same memory (put back between the two runs).

| test | levels | calls | result |
|---|---|---|---|
| player | 14 / 14 | 20,000 each (about 550 of each handler, 150-350 of each other function) | 0 different |

On 21orth2 (the last level run): 3,799 return values compared, 1,081 calls changed the hero's anim
inputs, 1,304 its heading point, 963 the kill meter, 1,346 the camera mode, 1,778 the combos,
107 gave experience. A planted change (onExitKBAttack's fierce-fierce-knockback step 3 -> 4) was
caught at once.

Not compared (hooks in the port, real code on the Xbox): the HUD, rumble, particles (the Xbox's
particle manager is empty in the test, so no weapon effect starts; their stop and slot
bookkeeping is compared), CActor's attack start 0x80410 (rounds that can reach it keep the
player's brain idle, so the Xbox's returns at once), the linked-attack check 0x26d20 (its
controller says no: the killing move's success path - the link, the two anim inputs, the hero
camera - is checked by reading), SwungAt (the enemies' brains are deaf). update (0x9c380) itself
calls the real camera update, so it is checked by reading; every function it calls is in the
test. drawTargetSymbol (added 2026-11-27, on in half the rounds) can start no particle here, so its
timer, its stop and the target checks are compared, not the marker's placement;
getHeadTargetPos is only called with a target or the dev point (with neither it walks the
Xbox's object lists for look-at objects), and never for a bone-carrying or boxed target.

Found on the way: the heading helper 0x189f0 returns its x87 value unrounded and multiplies by a
2 pi written at start-up (0x108840; without it the Xbox's headings are all 0); the stick
magnitude is |x| + |y|; the Xbox's usedAbility tells the HUD itself and its callers again; the
debug camera's view step uses D3DXVec3Normalize.

### ClPlayer::update (oracle `player_update`)

update (0x9c380) whole, on the Xbox's real player camera (constructor 0x68700 and initialize
0x68750, the level's collision world, an empty stand-in CYoGameData, ClGameSound off, the camera's
start-up statics, the player's vtable with the real getBoundingInfo / IsAlive). The port's hooks
call the same Xbox code on the same memory: the camera (mode, module mode, heading, stick, flags,
points, update 0x68dc0, initialize), the pad layer and controller configuration (0xd3dd0),
rumble (0x1f6c0), unfreeze (0xc6c50), the footsteps (0xc3fa0 / 0xc3720) and CActor's attack start
(0x80410: the port's state copied over, the Xbox's code run, what it changes copied back). Each
round: the random state of `player` (the player by one of the level's triangles; the camera
lead, hero-camera values and last camera heading in the game's ranges; the controls on in most
rounds), a snapshot of the camera / sound / rumble / clock / pad memory, the Xbox's update, its
results kept, the snapshot back, the port's update; then that memory, every ClPlayer static, the
objects, brains and the heroes' stats compared.

| test | levels | updates | result |
|---|---|---|---|
| player_update | 14 / 14 | 20,000 each (on the last level: 18,761 with a handler taking the input, 12,767 camera mode changes, 7,774 footstep switches, 9,904 with an attack started) | 0 different |

A planted change (the footstep threshold 0.01 -> 0.02) was caught at once. Found: seven ClPlayer
timers are stored as floats and then compared unrounded (fst / fcomp); the first full run showed
it for the block hold (anim input 0x34, 1-4 rounds in 20,000), the port now does it for all
seven. The `player` test was run again after the change: 14 / 14, 0 different.
Not covered: the debug displays (they print floats; the C runtime is not set up in the test).
## The game camera (2026-11-26, src/game/camera, oracles `camera` and `used_ability`)

| test | original (Xbox) | port | result |
|---|---|---|---|
| camera | ClGameCameraObj 0x67c60-0x69c00 (construct, initialize, update, triggerShake, save / restore, finishTransition, activateCamera, the sector checks, the activation queue, activatePlayerDeathCamera 0x69130, activateFellowshipDeathCamera 0x695f0), ClCameraModule 0x60060-0x61460, ClCameraTransition 0x61a40-0x61f90, ClCameraShake 0x61750-0x61a30, ClCameraUtils 0x62be0-0x62d30, solvePlayerDeathCam 0x64d40, solveFellowshipDeath 0x654a0 | src/game/camera/*.c | 14 / 14 levels: the parameter table, all 22 module setups (with and without a brain target), 20,000 sets of the four blend helpers, then 20,000 random operations each (about 9,300 updates, 1,600 shakes, 2,000 script-camera activations with random blends, 800 player deaths, 800 fellowship deaths, 1,000 saves, 1,000 restores, 800 queued activations, 400 restarts; ~1,000 slow-clock frames, ~2,700 death views): 0 different |
| used_ability | ClPlayer::usedAbility 0x99ab0 (CActor::Cliffed's hook, ability 6) on the level's upgrade database | src/game/camera/player.c | 14 / 14 levels x 20,000 uses (random heroes, kill-meter values, abilities; ~1,100 with the meter's tables loaded first, ~500 at the 100 cap): every hero's ClPlayerStats and the rest of the progression state: 0 different |

`camera` compares after every operation: every field of the camera object, its transition,
the five modules (default, player death, fellowship death, three script cameras' - type,
flags, owner, all parameters, anchor, position, look-at point, timer, duration, sector, the
solver list), the shake statics and SfRandf's seed, the camera stack, the clock's slow flag and
multiplier, the death FMV's alpha, the game's update status (game over), the fader and
ClPlayer::cameraHasCut. The world is the level's collision tree; its sectors are given no
portals on the Xbox side (the port's isPortalCollision is a hook). The default and script
modules run no solvers on either side (theirs are not ported; the count is set to 0 on both
after each operation); the death modules run their real ones. activateCamera during a blend
sets the default module up again as type 1, and its seven (unported) solvers can then run on
the Xbox inside the same call: about 1,200 rounds a level do this, and 0-2 of them per level
changed the camera through those solvers - those rounds are counted apart and both sides start
again (not counted as different). A not-a-number matches any other (the x87's default one is
negative, ARM's positive; it appears when a script camera blends over 0 seconds).

Found on the way (fixed in the port): the shake's random number is not rounded to a float on
the x87; the vector blend keeps a not-a-number blend factor (only t > 1 is clamped); the
shake's cut-off test counts a not-a-number distance as too far; the player-camera module lists
of type 2 run StayClose before StayBack. Test artefact handled: the Xbox's ClClock::unslow
rewrites the physical frame time from its performance counter, so the port reads the value the
Xbox used.

### The player camera's solvers (2026-11-26, src/game/camera/follow.c, oracle `camera_follow`)

| test | original (Xbox) | port | result |
|---|---|---|---|
| camera_follow | solveViewTarget 0x63230, solveStayBack 0x661f0, solveStayClose 0x662b0, solveCamHeight 0x63770, solveGetBehind 0x660f0, solveUserCamera 0x635d0, solveWorldCollide 0x63360, solveUnobstructed 0x63860, solveFrameCombatants 0x66780, each called directly | src/game/camera/follow.c | 14 / 14 levels x 20,000 rounds (half run the first eight, half FrameCombatants): 0 different |

Each round: the player by a random world triangle, camera position / look-at point / last
frame's position round it (sometimes equal), random frame times, the module's parameters
(the type's defaults or random), the module flag +4, the debug hint (7 or not) and turn,
ClPlayer's extra lead. FrameCombatants rounds add four enemies (Xbox: a vtable with the real
BoundingInfo getter 0x61230 and alive test 0x61260; random boxes and health), random engagement
slots (count -1..4, some empty) and always-framed lists, the player brain's goto point, module
type 0 or 1 (the prison camera's back-out) with a random anchor. Compared: the return value,
both outputs and the module's field of view. Seven solvers match bit for bit. WorldCollide and
Unobstructed sweep a sphere through the world (ClCollision::isSphereCollisionAll, ported
earlier and matched to 1e-4 of the hit fraction by `worldsph`): their outputs are accepted
within 1e-4 of the sweep's length + 1e-6 of the coordinates (about 1 call in 25 is not
bit-identical; hit / no hit always matches). Left out: FrameCombatants with the camera nearer
than 16 to the player, where the Xbox's asin takes the C library's error path (the oracle has
no thread data for it; the port's not-a-number leaves the field of view as the Xbox does).

`camera` now runs the player camera's real solvers on both sides (all but the two world sweeps,
taken out of the module's list on both sides because that test compares exactly), with the
debug hint, turn and ClPlayer's lead changed now and then: 14 / 14 levels x 20,000, 0
different. Found while porting (fixed): D3DX's normalize rounds z differently from x and y;
the field-of-view limit is asin, not atan.

`camera_follow` gained a third kind of round (2026-11-26): solveAnchorPosition 0x63c30,
solveAnchorLookAt 0x63c90, solveTargetFrameHeight 0x64ef0, solveTargetFrameHeightNoFOV 0x65020,
solveCircleTarget 0x64c10, solveHeroCam 0x65270 and solveBattleCam 0x65170 (src/game/camera/
views.c), on random module positions, look-at points, anchors, circle centres, start headings,
timers / durations (also 0, also finished), the terminated flag, the frame-height flag and
height (also 0 / negative), the field of view, a hero (or none) with its heading, and ClPlayer's
hero-camera inputs; the camera at least 10 from the look-at point (asin's argument at most 0.8:
beyond 1 the Xbox takes the C library's error path). Compared besides the outputs: the timer,
the terminated flag, the field of view and the clock's slow multiplier. 14 / 14 levels x
20,000 rounds (about 6,700 of these rounds each): 0 different; `camera` re-run on 3 levels:
0 different.

`camera_follow`, fourth kind of round (2026-11-26): PreventGimbalLock 0x648b0, PrisonCamLimits
0x641a0, ViewDirectionHardLock 0x64610, FirstPersonEnemy 0x670e0 (src/game/camera/locks.c), on
random anchors and anchor angles, limits, pitch / yaw (also negative pitch), timers, the
"enemy's view" flag, rand seeds (also 0); a third of the rounds look nearly straight down (never
exactly: acos of more than 1 would take the C library's error path). For rand the test gives
the C library a thread block (_getptd 0x1031d7 reads the thread's TLS slot through the recomp's
g_fs_base, or 0x8dd990): the port's cam_rand_seed is compared with its +0x14. Compared besides
the outputs: FirstPersonEnemy's statics (0x4206f4 / 0x420708), the timer, the rand and SfRandf
seeds. Found on the way (fixed): x t z in the axis rotation uses the x87's unrounded t z.
`camera` now runs every module whose solvers are all ported (the prison camera's seven when the
default module is set up again as type 1 - about 13,300 rounds a level - and the script
cameras' anchors), and no longer sets any round aside.

### Camera paths (2026-11-26, src/game/camera/path.c, oracle `camera_path`)

| test | original (Xbox) | port | result |
|---|---|---|---|
| camera_path | addPathPoint 0x61360 (spline setup 0x5f4a0), the spline point 0x5f5a0, projectPointToBSpline 0x61320 (0x5fac0), ConstrainedToBSpline 0x63bc0, ClampedToBSpline 0x657e0 | src/game/camera/path.c | 3 runs x 20,000 random paths (0 - 33 points, rail-like or bunched, some repeated points): the path and its whole spline record after every point; 154,000 spline points over every segment case; 59,000 nearest points; 40,000 solver calls: 0 different |
| camera_path (plane) | constrainPointToQuad 0x62030, planeTraversalRatio 0x614d0, getPointAlongPath 0x61340 (0x5feb0), ConstrainedToQuad 0x63ae0, Tread 0x63cf0, DoubleTread 0x63db0, DoubleTreadTimed 0x63e90 | src/game/camera/path.c | the same rounds also build a random quad (flat or tilted, rotated, uneven corners) and two more paths: 14 levels x 3,000 rounds (252,000 quad constraints and plane ratios, 488,000 points at a parameter, 157,000 solver calls) plus one run of 20,000 rounds (120,000 / 232,000 / 75,000): 0 different. DoubleTreadTimed's ending (it sends a message) is run on the port only; the random rounds never reached it, so that branch is checked by reading, not by the oracle |
| camera_special | EnemyCam 0x66370, BossCam 0x66580, ArrowCam 0x655f0, BardCamera 0x640d0 (ClBard's slots 0x1d9984, the quaternion matrix 0xf8080), TrollCam 0x65920, SharkuCam 0x67340 (with the corner pull 0x62ec0) | src/game/camera/special.c | 14 levels x 5,000 rounds plus one run of 20,000: a random player, enemy (or none), module (height, follow distance, a quad round the player, timer), arrow, archer bone and cinematic camera (slot, quaternion - sometimes 0 0 0 w -, field of view); one solver a round, Xbox and port from the same start; the outputs, return, timer, field of view, terminated flag and slow multiplier compared: 0 different. In the 20,000 run the corner pull ran 1,513 times (1,373 clamps to the inset point, 328 eases toward the corner). The enemy is given already looked up (the lookup by script id needs the level's object table, so that path is checked by reading); TrollCam / SharkuCam without an enemy are not run (the Xbox reads through the null object; the port returns 0). The module's type is 0, so ArrowCam's end-of-duration call runs on both but does nothing |
| camera_obj | CYoGameData::CreateCamera 0xf1470 (ClCameraObj 0x611e0, setupCameraModule 0x60e90), triggerLevelStartCamera 0xf2670 (initializeFrom 0x69070), 35 camera bindings from m_aLibFunctions (CameraActivate, the 21 parameter setters, TriggerShake, Save / RestoreSavedCurrentCamera, the four flag setters, CameraWillActivate, AllowHero / Death / ArrowCam, ForceCameraShake, SetCameraShakeParamsReal) | src/game/camera/cameraobj.c | 14 levels x 3,000 calls: every camera record of the level created on both sides and compared (position, rotation, their previous copies, flags, types, look-at point, duration, the whole module, the level start camera); the level start camera triggered (inside or outside a mission file); then random binding calls (camera names, 1 in 8 not a camera; random numbers and transition names; one argument too many 1 in 20) on the `camera` test's game camera, one frame every few calls; results, the game camera, every level camera and the shake statics compared after each: 0 different. The enemy-based level cameras run no solvers here (the Xbox's enemy lookup reads through a missing object) |

The test needs no level (the bundle only seeds the random numbers). The Xbox's stack
left-overs are zeroed before the nearest-point search (the port takes the uninitialised
"best parameter" as 0, see path.c). `camera` and `camera_follow` re-run after the module
gained its plane and paths: 0 different.
## The front end's decisions (2026-11-26, src/game/frontend/)

Four oracles call the Xbox's own front-end functions on its memory next to the port, on the
same random states:

- `fe_menu`: ClTempMenu (0xd0450-0xd06e0) - random adds (some past the 48 that fit), choices,
  next / previous with the scrolled window, colours, the number shown, rows turned off; every
  field compared after every call, and the results.
- `fe_unlock`: isItemUnlocked (0x739a0) for every place of the map and some outside it, Orthanc
  done (0x73960), the highest open mission (0x73be0), the heroes on offer (0x74f20), on random
  progress (missions done 0 / 1 / 2 per hero from none to all, levels 0-9 with some negative
  pre-mission levels, moves, the Orthanc cheat); the whole game data compared too.
- `fe_levelnav`: handleNavigation (0x74f70: the four moves and A on every kind of place),
  the hero carousel (0x76740 / 0x76800), the mission file (0x73930), from random places,
  missions, hero slots and screen fields; compared: the screen's fields (next, place, mission,
  hero slot, fade, chosen, hero set) and the whole game data (hero, mission file, stills,
  Aragorn's saved moves).
- `fe_shop`: the port's table of moves against the .xbe's (0x19d6b0, every field of every row),
  affordable (0x6e2d0), requirements (0x6e350), owned (0x6e410) for random heroes, tabs, rows,
  moves, levels and points, a purchase as the tick makes it (0xd2570 + 0xd2680), and
  setStartingSkillSet (0x6f240) between levels and from a level; game data compared after each.

| test | operations | result |
|---|---|---|
| fe_menu | 200,000 (43,617 adds, 2,119 refused when full) | 0 different |
| fe_unlock | 20,000 states, 660,000 questions | 0 different |
| fe_levelnav | 100,000 (2,652 to a level, 10,088 to the character select, 3,002 galleries, 5,093 films) | 0 different |
| fe_shop | 100,000 questions, 14,586 purchases, 24,993 first tabs (4,230 with the level-up show) | 0 different |

Found on the way: the unlock rules compare the hero's pre-mission level unsigned (fixed in the
port after `fe_unlock` showed it). A planted change (a move needing one level more) was caught
by `fe_shop`. tests/frontend_check (PC, no Xbox) drives the screens with a pretend pad through
the whole flow - press start, the attract film after 30 s, a new game's difficulty, the map
(moving, the character select, Yes / No, starting a level), the shop (the level-up show, a
locked move, buying, Continue, the save question), saving to slot 2 (the file checked), loading
it back, the options: 50 checks, 0 failed.

Not compared with the Xbox (they draw, play sounds or wait on the pad every frame, so they can't
run in the oracle): the screens' ticks themselves (ported from the decompiled Xbox code and run
only by frontend_check), the main menu's moves (0x790f0 / 0x79180: particles), the map's
updateMissionMenu (0x76440: its texts) and the shop's list (0x6ef90: string look-ups). Left to
port (later done: Startup and EndMission, below): Credits, Stills, Play's pause menu and the
pulled-controller message; the texts, pictures, particles and animations the hooks name; the
port's own save folder replaces the Xbox's memory-unit choice and its per-game "RING.SAV".

## The start-up and results screens (2026-11-26, fe_startup.c / fe_results.c)

Oracle `fe_results` runs the results screen's count on the Xbox's own code next to the port:
random heroes after a level (the level's experience, sometimes with fractions; kills per grade,
some none; enemies killed, sometimes none; levels 0-9, banked experience, skill points); the
Xbox's 0x71970 and results_data read the numbers, then frame after frame (frame times from 1/60
to 0.2 s) the step clock 0x71430 and updateScreen 0x72320 (with the experience bar 0x71e70)
against results_step_timer / results_update, and now and then the hurry 0x71250. The Xbox's
string look-ups get a stand-in table (every id an empty text) and its sounds are off. Compared
every frame: the step, the step table (time left, started), the kills counted per grade, the
experience handed out, the bar (was / span / now), "done", and the whole game data (each hero's
experience, level, level-up flag, the points to spend); at the end the kill grade.

| test | operations | result |
|---|---|---|
| fe_results | 3,000 screens to the end, 2,268,544 frames, 5,034 level-ups, 7,579 hurries | 0 different |

Not covered there: heroes with a negative level (the Xbox then reads before its level table: a
state the game can't reach). The start-up screen and the results screen's choices run only in
tests/frontend_check, now 62 checks, 0 failed: the language question, a first start going
straight into the prologue (no films), a later start playing "logos" and going to the main menu,
a results screen giving back all of a level's experience grade by grade, Replay / Continue to the
shop, and after the prologue "save?" No going on to Weathertop with Aragorn.

Left then: Credits, Stills, Play's pause menu (done next, below).

## Credits, galleries, the pause and the level's end (2026-11-26, fe_extras.c / fe_pause.c)

Oracle `fe_pause_menus` builds ClGameModePlay's pause list (0x7b880) and death list (0x7b8f0)
on the Xbox and in the port for random mission files (0-15) and checkpoints (-2 to 2), through
the stand-in string table where every string id now has its own empty text, so the entries can
be compared as ids: entries, their number, the titles, the choice.

| test | rounds | result |
|---|---|---|
| fe_pause_menus | 2,000 (1,888 with Upgrades, 800 with the checkpoint restart) | 0 different |

The rest is run by tests/frontend_check, now 82 checks, 0 failed: the credits (speed, the end
back to the main menu), a gallery (its pictures' ends, B to the map), and in a level: no pause
during a cut scene, the pause list, "quit?" No / Yes (the fade, then the map), B resuming, a
pulled pad pausing and its return resuming, a win going to the results with the next mission
file, 12 going straight on to 13, death after a checkpoint offering the checkpoint restart, and
the skip-level cheat. Not compared with the Xbox: the ticks themselves (they draw every frame).

Left in the front end: nothing of the screens' own logic. Not ported: the Xbox's choice of
another pad as the first (0xe87d0) and the screens' pictures, texts and particles (the renderer's).

## The level screen's decisions (2026-11-27, fe_level.c)

Oracle `fe_levels`: for mission files 0-14 the Xbox's ClGameConfig builds the level's bundle
name (0xd1a70, with the mission file set in 0x1bb2a4) and gives the films before and after
(0xd1bd0 / 0xd1be0); compared as text with fe_level_bundle / fe_level_intro_film /
fe_level_outro_film: 15 mission files, 22 films, 0 different. tests/frontend_check (89 checks)
runs the rest: a fresh start's films, a checkpoint start (no film; health, arrows, experience and
kills given back), leaving for Options or after a restart keeping the checkpoint, and going on to
the results playing the ending film and clearing it. All seven front-end oracles re-run: 0
different.
## ClEncounter (2026-11-26, src/game/world/encounter.c, oracle `encounter`)

The Xbox's own ClEncounter::Update (0x5aac0: GatherActors, PickTargets on the real target
detector, PlayerEngage with buildCameraEngagerList) against the port on random groups of up to 24
objects in a stand-in CYoGameData's lists (the player first; followers, NPCs, many enemies, props,
siege ladders), 1-80 frames a group with the clocks running and the actors moving, hit away
(+0x49c bit 6), told to stop (bit 7), keeping or dropping their targets, changing distances; the
change condition, spread angles, mNumPlayerAttackers and the monster frame random per group. After
every frame: every brain field the detector writes (as `targeting`), the controller inputs,
+0x49c, and every ClEncounter list, count, frame counter, camera engager and time, the weights.

| test | levels | per level | result |
|---|---|---|---|
| encounter | 14 / 14 | 400 groups, about 16,000 frames (1.1-1.2 engagers, 0.4 attackers a frame, up to 5) | 0 different |

Found on the way: ClSiegeLadder::getStatus is 1 (raised) when rot.x < 0.3 (0x172328 is a double:
`FCOMP double`; until 2026-11-27 the port read it as the float 4.17e-8 - this test's ladders never
had rot.x between the two, the `spawner` test checks getStatus round 0.3 directly), so only
a raised ladder is a target; the engagers' heading round the player is the octant heading in
x87 precision (0x189f0, pi / 4 = 2 pi x 0.125); IsAlive (vtable +0xa0) is health > 0; the PS2's
PickTargets alternates the two weight pairs just like the Xbox (an older comment in target.h said
otherwise). The first run caught the ladder constant (guessed as pi / 2).

## Projectile flight (2026-11-26, src/game/world/projectile.c, oracle `proj_flight`)

ClProjectileObj::setup (0xd9460) and updateLaunchedPosition (0xd6530) on 8 projectiles built by
the Xbox constructor (0xd6380) and the port's, with the level's projectile database on both sides:
random launches (start; an aim point two times in three, else none; a velocity of speed 0.5-60 with
its own height one time in three; the level's projectile types and now and then a type without a
record; the player as the shooter one time in three, for the thrown-weapon aim), then 1-60 flight
steps each (dt 1/30 or 0.001-0.1) with Update's book-keeping (time, age, last position and tip).
Every field (type, state, times, start, aim, position, last position, tip, velocities, record
values, speed, vz, last height and distance, flight time, alpha, pitch, the model matrix, assets,
the still check, +0x140) compared bit for bit after setup and after every step.

| test | levels | per level | result |
|---|---|---|---|
| proj_flight | 14 / 14 | 3,000 launches (about 2,000 aimed, 1,000 with their own height, 1,000 by the player), about 91,000 flight steps | 0 different |

Found: the constants the first run caught - the default pitch and the turn added to the heading
are pi (0x17bc78), the thrown-weapon aim needs a flight longer than 1e-4 s (0x1743b0), the pitch
at setup is the heading of (vz x 0.02 - vz x 0.01, speed x 0.02 - speed x 0.01), the spinning
weapons' model is shifted by length x -0.5; 2 pi (0x4acf84) comes from the start-up function
0x112d00 (pi + pi), which the test now runs. Not checked yet: the manager functions in
projectile.c (request / remove / kill / update); Update and the collisions are checked by
`proj_update` below.

## Projectile Update and world hits (2026-11-27, src/game/world/projectile.c, oracle `proj_update`)

The Xbox's own ClProjectileObj::Update (0xdb150) against proj_update on the level's real
collision tree (coll_x87 = 1): 8 projectiles built by both constructors, the level's projectile
database on both sides with every record's impact explosion, particle and sound set to none (on
the Xbox these would run the real particle and sound managers), the explosive types 4, 7, 9,
0x18 and 0x1a left out (their impact 0xda110 is a hook), no shooter (a stand-in player actor so
setup's player check compares like the Xbox), no actors. 600 shots per level: from 0.5-6 above
a random triangle, at a point near another triangle three times in four (else no aim point),
speed 5-50, one in four with its own height; then Update every frame (dt 1/30, or 0.005-0.1 one
time in five) until the projectile is done or 400 frames. This runs the flight, the world part
of checkLaunchedCollision (0xdad20) and handleLaunchedCollision (0xda180) with the deflection
(0xd5a40), the end of the flight (0xd5820), falling (0xd50d0 with the axis-angle rotation
0x4e250) and checkDeflectedCollision (0xd6b40), coming to rest, the lying-still cut, the fade and
the end of life. Every field of the projectile (as in proj_flight, plus the hit normal, the
incoming and mirror directions +0x468-+0x497, the spin rate and the object position +0xf0)
compared after setup and after every frame.

| test | levels | per level | result |
|---|---|---|---|
| proj_update | 14 / 14 | 600 shots, 72,000-121,000 frames, 190-380 bounces off the world, 200-400 flights ended, 120-470 at rest (16rohan1 11 and 16rohan2 4 held by a surface) | 0 different |

Found: three constants (the rest speed 2.5 at 0x1743bc, the warning time 0.19 at 0x17bd80, the
trail twist 30 per second at 0x171080); the tip's floor hit leaves the rest flag as it was (only
a wall clears it); setup's thrown-weapon aim compares the shooter with the player pointer even
when both are none (the test now gives the Xbox a stand-in player). On the two Orthanc levels
the w components of projectiles that bounced far off become NaN, with the x87 and the port's SSE
giving NaNs of different sign; the test counts two NaNs as equal (pj_diff). Not checked: the
body-part test, the fire functions and
configureProjectile (glue around setup and checkLaunchedCollision; on the Xbox they need the
game's object lists and scene registration).

## Projectiles: the timed shot and the bombs (2026-11-27, src/game/world/projectile.c, oracles `proj_timed`, `proj_bombs`)

`proj_timed` is the `proj_flight` test with the second setup (0xd99b0, with the velocity helper
0xd6130) in place of the first: every launch aimed, a flight time of 0.2-4 s (one in eight
-0.5-0.2 s, so the negative and near-zero branch runs) and a gravity of -5-40; then the same flight
steps and the same field-by-field comparison.

`proj_bombs` is the `proj_update` test with only the explosive types (4, 7, 9, 0x18, 0x1a), the
level's blast database loaded on both sides, both blast managers set up and updated every frame,
the game sound off: the impact code (0xda110 -> 0xd7530 / 0xd9f10 / 0xd5780 / 0xd5750) runs on
the Xbox. Compared after every frame as well: the active blast lists (count, each blast's type,
position and whether it has an owner, in order) and BlastThrowParams.

| test | levels | per level | result |
|---|---|---|---|
| proj_timed | 14 / 14 | 3,000 timed launches, 90,000-92,500 flight steps | 0 different |
| proj_bombs | 14 / 14 | 600 shots of the bomb types, 56,000-112,000 frames, 72-174 blasts made | 0 different |

The near-zero time limit is 1e-5 (a double at 0x170788). Not checked: fireProjectileAtWithBlast
itself (the glue around the timed setup, like the other fire functions); the particles, sound,
pad shake and 0xd9dc0 of the bombs (hooks); type 9's carried actor (the test carries none).

## Projectiles hitting characters and props (2026-11-27, src/game/world/projectile.c, oracle `proj_hits`)

The Xbox's own handleLaunchedCollision (0xda180) called with a made-up object hit (start,
direction, normal, fraction, the object; the projectile set up and flown 0-7 steps by both sides
first) against proj_hit, 3,000 cases per level on 12 stand-in objects (0x600-byte copies of the
level's objects with their vtables): types 1, 2, 3, 7, 0x17, 0x0b; actors or props (+0x124 bit
9), props that deflect (bit 5) or not, the kill bit 4; blocking (+0x49c bit 5) or not; enemy kinds
0, 4, 0x47, 0x5e, 0xb, 0xc, 5, 0x65; the shooter none / the player / another stand-in of any side;
the victim the player one time in six; 0x1bb2a4 (the player can be hit) 0 one time in four;
charged and +0x53a now and then; every non-explosive projectile type. Compared after every hit:
the projectile (every field as in proj_update, plus +0x538), every message queued, in order (type,
target, sender; StruckByWeapon also attacker, damage, kind, bone, flag), every service request
(the glance's sparks: master, actor, position, particle, sounds) and the SfRandf seed.

| test | levels | per level | result |
|---|---|---|---|
| proj_hits | 14 / 14 | 1,700-1,930 hits compared (710-790 on props, 420-500 glanced off, 400-680 ended), 850-920 StruckByWeapon messages; 1,070-1,300 cases skipped | 0 different |

Found: the glance's sparks are pulled to within 5 of the actor (0x170448; first guessed 1).
Left out: cases that reach the body-part test (0xd9d80 -> 0xd7790 needs the real animation; the
port runs first and undoes the case when it gets there, so the stuck-in-the-body and
missed-the-body paths are not compared); the shield paths (the enemy database is not loaded, so
no stand-in is a shield bearer); the rearing warg (stand-ins have no brain); FIRE_CHANCE (set to
0 on both sides: the CRT rand() needs Xbox thread data the oracle lacks); the position and
direction in StruckByWeapon (the compared paths leave them as stack data on the Xbox; the port
sends zeros); the actors' hit reactions 0x82eb0 / 0x83000 (kept quiet on the Xbox by the
stand-in controller's +0x178 byte and +0x49c bit 6; hooks in the port).

## Bodies (2026-11-26, src/game/world/bodies.c, oracle `bodies`)

The Xbox's own ClBodyManager (initialize 0x88290, generateBody 0x88250, update 0x881c0 with
collide 0x87e80) and ClTetraBody (update 0xdd1c0, the edge springs 0xdc390, the ground collision
0xdc570 on the level's real collision tree, bounce 0xdcb90, centroid 0xdce40) against the port:
bodies generated 1-6 above random triangles of the level (one time in four a group of 2-6 close
together, so they push each other apart), made active with a lifetime of 0.2-6 s and a random kick,
then frames - the whole manager, or step by step (the manager's collide, then each body's update,
or its springs, centroid and ground collision, half of these with a forced ground hit). Every body
in the list (all 0x128 bytes), the list order, the element times, the counts and the clock compared
after every operation; the collision query itself is also run on both sides and compared.

| test | levels | per level | result |
|---|---|---|---|
| bodies | 14 / 14 | 3,000 operations: about 1,300 bodies, 2,250 frames, up to 128 at once, 1,250 ended by their lifetime | 0 different |

Found: the constants (size and spring length 2, gravity -32, 0.9 of the speed kept by a bounce, a
ground hit lifted 0.05 off the triangle, bodies closer than 2 push apart); the x87 rounding of
each step (which products the Xbox stores - e.g. z and w of velocity x dt, the bounce's y kept in
the x87); the triangle tests need the Xbox rounding (coll_x87) to agree bit for bit. Test setup
lesson: the Xbox pool must be allocated before the collision tree is copied after the arena, or
the bodies overwrite the tree. NaNs (bodies falling through the world for a long time) are compared
as equal whatever their sign (the x87's default NaN is negative, the Xbox's here positive). Not
covered: blasts (none on either side; the push comes from the oracle-checked blast_apply_to_pos),
the prop side (associateProp 0xdcf10 / updateProp 0xdc010: ported with ClProp and checked by the
`props` oracle, see "Props" below).

## Trigger volumes (2026-11-26, src/game/world/triggers.c, oracle `triggers`)

The Xbox's own ClTriggerManager (initialize 0x961d0, createTrigger 0x96100, checkTriggers 0x93b10
with 0x93bc6) and ClTriggerElement::setTriggerObject (0x94070) against the port, on 12 trigger
objects built by the Xbox ClTriggerObj constructor (0x934c0) next to port ones. Every 50 rounds
all get new random shapes - quads (flat or upright), boxes and wedges of random size, orientation
and winding - masks and on / active / sector flags, and are set up again on both sides (the
element's centre, radius, every triangle word and every plane compared bit for bit); every round a
random move near one of them (one in four a small step in its middle) is checked with a random
mask, by the player or someone else, with smPlayerCollides on or off, and the deferred messages
(type, trigger, sender) compared in order.

| test | levels | per level | result |
|---|---|---|---|
| triggers | 14 / 14 | 4,800 set-ups (1,600 of each shape), 20,000 checks, about 1,300 messages (560 front, 470 back, 290 inside) | 0 different |

Found: collision.c's colltri_init (ClCollisionTriangle::initialize, 0x410d0) is not bit for bit:
the Xbox works the normal out as 0x3fca0 does (b - a in the x87, c - a's x and y stored) and the
edge normals with unrounded products; triggers.c has the exact version (tri_init_x87). The
path-map doors (pathmap.c) still use the float one - worth switching after a check there. The
normal itself is not stored in the triangle, only its 1 / length (+0x3c). The bounding radius is an
SSE length. Not covered: the update (sector activity, the path-room tiles a trigger occupies) and
the scene registration of createTrigger / resetTrigger (hooks).

## Boulders (2026-11-27, src/game/world/boulders.c, oracle `boulders`)

The Xbox's own ClBoulderManager (registerBoulderProp 0x88c70, startBoulderProp 0x88c20, update
0x89220) and ClBoulder (activate 0x88710, update 0x88dd0, resolveCollisions 0x88870) against the
port on the level's real collision tree: up to 16 props (0x600-byte copies of the level's objects
with their vtables) placed 1-8 above random triangles with random headings, registered with a
random radius (0.5-3), set rolling at random speeds (0-20) and push times (0-3 s), run frame by
frame (a new set every 400 operations). Every boulder's 0xc0 bytes, its prop's position, rotation
and damage flags (+0x5ec) compared after every operation; each world query is also repeated by the
Xbox's own query on the same arguments.

| test | levels | per level | result |
|---|---|---|---|
| boulders | 14 / 14 | 160 boulders, about 650 starts, 3,300 frames, 40,000 boulder-frames rolling (21orth2: 10 props) | 0 different |

Found: the constants (inertia pi, gravity -100 / -32.174, the spin scale 2 pi from the start-up
functions 0x10e500 / 0x10e530, the array's constructor 0x10e5e0); the Xbox bug above - its result
depends on what an earlier call left on the stack, which update's own call path always gives as
"hit" (resolveCollisions called on its own from the test does not match, so the test checks it
only through update). Not covered: breaking props and crushing actors (no objects in the
collision scene), the "world collide" dev switch (0x447a0, not ported).

## Flocks (2026-11-27, src/game/world/flocks.c, oracle `flocks`)

The Xbox's own ClFlockManager (initialize 0x89bf0, requestFlock 0x89cb0, addFlockActor 0x89d50,
update 0x8c340 with the four ticks - fly 0x89e40 / alone 0x8a7f0, swim 0x8af30 / alone 0x8ba80 -
and the actor update 0x89b60) against the port: every 300 frames all flocks are made again - fly or
swim, in random boxes, of 1-8 stand-in actors (0x600-byte copies of the level's objects with their
vtables and an empty animation controller), up to 40 - with the player somewhere near; frames of
33 ms (one in four 10-60 ms); SfRandf's seed the same on both sides. After every frame: every
flocker's position, velocity (all four components), heading, timers and state, every actor's
position and rotation, and the seed.

| test | levels | per level | result |
|---|---|---|---|
| flocks | 14 / 14 | about 90 flocks, 390 flockers, 3,000 frames, 22,000 flocker-frames alone (21orth2: 10 actors) | 0 different |

Found: the constants (wall margin and steering cap 20, top speed and "too close" 10, swimmers'
walls 5 / 12, player distance 12, the random speed factor 0.8 + 0.4 r, animation timer (r + 1) x
1000 ms, 2 pi 0x439a28 from the start-up functions 0x10e8b0 / 0x10e8e0); SfRandf (0xf8980) is exact
in the x87 (an int x 2^-31), so the port keeps it as a double here; the lengths are SSE, the
neighbourhood sums stay in the x87 across the loop, the wall push multiplies its two constants one
at a time; swimmers alone are also kept inside the box's height; the position's w is a stack
leftover on the Xbox (the test copies it across; it only reaches w components). Not covered: the
animations themselves (SetNextAnim on an empty controller does nothing on the Xbox; the port's hook
is not set), CYoGameData::createFlockActor / createFlockerObj (the level side, not ported).

## The cinematics (2026-11-27, src/game/bard)

Oracle build recomp/build-oracle-bard. All 14 levels, default rounds:

| test | what | result |
|---|---|---|
| bard_interp | the level's camera tracks plus ~20,000 random 1D / 3D / rotation tracks (every kind, eased keys, Hermite, slerp, short B-splines) through set / tick / getKeyValue; ~1,050,000 steps a level | 0 different |
| bard_play | every cinematic of the level played three times (as made, camera-only, and to its own end: stopCinematic with nothing made) through ClBard::tick with random frame times; actors, props, voice, letterbox, rumble and switched-on lights blanked; compared every frame: flags, times, instruction, camera / fade / blur / slow-motion tracks, particles, lights, the clock's slow-motion multiplier | 0 different |
| bard_query | the queries, the dev slow-motion marks, ClData::initialize, ClBrxActorControl's turn (0x1c600 / 0x1c770) on 20,000 random states | 0 different |

2026-12-06: bard_interp stopped finishing on 00isul1: one of its random B-spline tracks asked for a
length the walk (0x1ce60, halving its step on each overshoot) can never get within 0.0001 of, so the
Xbox and the port both loop forever (the game has no B-spline tracks). The test now leaves out such a
tick before calling either side (`bd_bspline_tick_ends`, the same walk with a limit) and counts them:
1 on 00isul1, 0 elsewhere; 14 / 14 levels, 0 different.

Not compared with the Xbox (they need the rest of the game): creating actors, heroes, props and
held items, particles and lights switched on, the actors' own update (walk, heading), start()
and the parts of stopCinematic that hand back what a cinematic made, the films and the cinematic objects' commands.
## Level loop (2026-11-27, src/game/level.c, src/game/world/objects.c, actor_create.c, tests/level_run.c, oracle `level_actors`)

A level now loads and runs on the PC from start to end through the game's own order of work:
`level_start` = initAndLoad's resets, parseBFFEntries (`world_load_level`: every object record,
the characters made by CreateActor, InitMachines, each object's Init - CActor::Init with
CAnimObj::Init and the script part's handlers / OnInit - the first hero record's character
becoming the player through ClPlayer::initAfterLoad, EventActivate), the deferred messages,
finishParseBFFEntries (message 1 to the characters), triggerLevelStartCamera, fe_play_enter.
`level_frame` = ClClock, CYoGameData::Update (`world_update`, the whole Xbox frame 0xf2ff0 in
order: next frame's messages, ClBard (hook), ClPlayer::update with the player camera, the eight
managers and the unported ones as hooks, BrainsCommunicate, every object's Update, ClEncounter,
deferred messages, BrainsCommunicate, services, deferred messages, the characters' trigger checks
(CActor vtable +0x50, Xbox 0x801a0), the path rooms emptied), ClSound::tick, then the level screen
(fe_play_frame; the frame is skipped while paused or dead).

| check | what | result |
|---|---|---|
| level_actors (oracle) | CreateActor 0xf3430 with the CActor / CAnimObj / ClGameObj / CCollObj / CBrain constructors, SetPosition / SetRotation and CBrain::SetBody, on every character record of the level (a stand-in CYoGameData with one asset node per tag 100 / 150 / 300 asset): made or not, type, position, rotation, matrix, the flag words +0x110 / +0x124 / +0x49c, collision and ClGameObj defaults, the drop, MotionManager, the five assets, the brain (body, +0x118, goto point, the weighting set's sides) | 14/14 levels, 1,421 records (1,420 made, all with brains): 0 different. Matrix cells counted apart: 2,045 +0 / -0 and 152 one float step apart (transform.c builds SetRotation's matrix with sinf / cosf, "not bit-exact by design"; the Xbox's is identity x ClMatrix::rotate 0x25800 on the x87 x translate) |
| level_run (PC) | `level_run <data root> <bundle> [frames] [-walk F0 F1] [-turn F0 F1 X] [-press F BUTTON] [-start F] [-every N] [-objects]`: loads the level, feeds the pad, logs the hero (position, heading, health, animation state and animation, path room), the camera (position, look-at point, module), the encounter's counts, active objects, script errors, and the script commands called / not ported | 14/14 Xbox levels: load in 2-20 ms, 600 frames each (stick forward frames 30-300) without a crash, about 0.3 ms a frame. The hero stands (idle animation state machine running, health from the enemy database), runs while the stick is pushed (run state 10, animation 2) and stops; the camera follows behind him. |
| PC checks | frontend_check 89, save_check 19, services_check, pfx_level_check (14 levels), world_check | all pass (services_check / pfx_level_check now call world_update in milliseconds) |
| neighbouring oracles | actor_update (TT_NO_ANIMCARRY=1), anim_state, brain_ctrl, brain_update on 02gate2 / 20yard1 | 0 different (unchanged) |

Not compared with the Xbox: a whole frame of a whole level (the recomp would need its renderer,
loaders and sound up to run CYoGameData::Update itself). The frame's order was read off both
Update functions (Xbox 0xf2ff0 + 0xf30f8, PS2 0x11a0f0); each part is oracle-checked on its own.

### What blocks real play (from the runs above)

1. **Script commands not ported: 87 kinds are called by the 14 levels** (level_run lists them by
   number; the names are in the .xbe's command table). Stand-ins in level.c cover SetAnimMachine,
   SetBrainMachine, SetEnemyID (setEnemyDBID itself is ported in actor_create.c) and GetRespawnId;
   a real port in the same slot replaces them. The ones that matter most, by calls in 600 frames:
   BrainFaceTarget 26,795 (9 levels: the hero and the AI never turn - the heading stays as loaded),
   SetMotionState 13,825, ClearBrain 6,983, AttachToBone 3,921 (all 14: weapons in the hands),
   GetHealth 3,005, GetInvincible 2,995, PassBrain 1,498, ObjectCollisionOn 1,495 (all 14: nobody
   collides with the world - characters keep their height and walk through walls and off the path
   map), StandUp 1,414, ActorGetTarget 1,413, BrainWalkIn 1,331, Block 1,085, LockHeadingToTarget
   645, FollowLeader 310, BrainProbeAll 301, SetTargetMode 267, SetUseLOS 224, OnComboBreak 221,
   SetKBFlag 195, UntetherOnArrival 188, SetAllowTriggersWhileInactive 163, ObjectIgnoreEnemies 144,
   PlayerLargeMass 125, ObjectIgnore 122, OverrideCharStats 120; then 60 more with fewer calls
   (collision on / off of each kind, UseGravity, weapon collision, rain, HUD, letterbox ...).
   One script error appears (01weat1, frame 600: "attempt to compare values of different types",
   most likely a command that returns nothing).
2. **Object kinds still placeholders**: none of the record types the 14 levels use (since
   2026-11-28: look-at, light, particle, cinematic, patrol / sound path, music change, effect and
   collision plane objects - see "The level's smaller object kinds" below); pickups /
   projectiles / flockers come from their managers only when scripts ask.
3. **CActor parts**: the attack start 0x80410 (player_hooks.attack), setInitialModulationColor
   (drawing). (Since the merge of master: Init, SetActive, the warg's Update / SetActive and the
   Struck family are master's; gameobj_init now runs ClScriptObj::Init as ClGameObj::Init 0x8c470
   does; finishParseBFFEntries' vtable +0x70 is UpdateBoundingInfo, done in level_start.)
4. **ClPlayer / camera links**: the pad is fed as game buttons (ClGameConfig's button mapping and
   ClInput are not ported); the player camera's stick (+0x1c / +0x20), +0x2c and the debug
   camera's eye / look-at (+0x90) live in level.c (only the debug camera reads them); the HUD,
   rumble and weapon particle hooks are empty.
5. **Frame hooks with nothing behind them** (`world_hooks`): ClBard (cut scenes - the cut-scene
   session), gibs, subtitles, rain / snow, decals, instanced animation, wind, scene-registration
   pre-tick, floating text; ClClock is the port's own (no slow motion, no pause clock).
6. **Level start / end left out**: the films (intro / outro, mid-game FMV: no film player),
   preloadLevelStartCinematic and playLevelStartCinematic, fog / rain / wind set-up, the rest of
   ClGameModePlay::exit (HUD, sound, memory); the level's end status comes only from the death view
   (camera_hooks.game_over) - the scripts' own mission end is not ported. Done since: level_start
   calls fe_play_enter and fe_level_begin before loading and fe_level_restore after (a checkpoint
   start: level_run -respawn N HP picks that checkpoint's hero record and restores the health),
   level_end calls fe_level_end; Start pauses the level and its frames stop.
7. **Drawing and sound output**: none in the PC runner (the Vita branch has the renderer and the
   mixer; plat_pc's sound calls are stubs).

### CActor::Init on the level's characters (2026-11-27, oracle `actor_init`)

| check | what | result |
|---|---|---|
| actor_init (oracle) | the Xbox's CreateActor 0xf3430 + CActor::Init 0x82d70 against actor_create + actor_init (actor.c) on every character record, with the level's path map, collision world and scene registration on both sides and the character's animation set where the Xbox's figure reads it. The Xbox allocator is moved past the collision world (cs_load_world copies the world after the arena's current end, where the figure would otherwise be allocated) and reset there, with the scene registration and the world's object lists emptied, for each character. Compared: +0x2ac (radius; also the collision part's), +0x2ec path room, +0x110 flags, +0x118 scene word, +0x448, +0x464, +0x498, +0x4ac, +0x4b8 / +0x4bc / +0x4c0, +0x4ec / +0x4ed, +0x4fc, +0x500, +0x526, +0x528 / +0x52c, +0x534, +0x538, +0x490, +0x4e8, +0x53c, +0x49c, the bounds points +0x2cc / +0x2dc, the MotionManager's requests (+0x160 / +0x164), position and rotation, the controller's position and facing, the brain's alert time | 13/13 levels with a path map (21orth2 has none): 1,463 characters, 0 different. All have a controller, figure and radius; 1,427 a scene word, 1,172 a path room |

### Trigger objects (2026-11-27, src/game/world/triggerobj.c, oracle `trigger_obj`)

| check | what | result |
|---|---|---|
| trigger_obj (oracle) | every trigger record (type 5) of the level, the managers fresh for each: the Xbox's CreateTriggerObj 0xf1990 (the ClTriggerObj constructor of its shape, SetPosition, createTrigger with the scene registration and SetSectorActive) against trigger_object_create: corners, shape, mask, flag words +0x110 / +0x124, position, matrix (by value), the trigger manager's element (centre, radius, triangles, planes); then the manager's frame (0x93870) twice, the trigger's sector off and then on: the flag words and the messages; for boxes buildPlaneNormalsForBox 0x968e0 (all 48 words of the normals and points) and the inside test 0x970d0 on 40 points in and around the box (half of them for a character) | 14/14 levels: 489 triggers (381 quads, 105 boxes, 3 wedges), 978 manager frames, 4,200 inside tests (1,356 inside): 0 different. With triggers.c's old SetActive call put back, the "sector off" step differs at once. |
| level_run with the script-commands branch merged in a scratch copy (SetToTriggerOn* set the masks) | 900 frames, the stick forward | triggers fire once a crossing: the hero crossing trigger planes in 13amon1 and 18hole1 (OnObjectEnter, handled by their scripts), the hero inside a box in 20yard1 (0x0f), the fellowship and warriors leaving a box there (0x0e). |

Fixed on the way: `trigger_manager_update` and `trigger_create` (triggers.c) called the object's
SetActive; the Xbox calls vtable +0x38, SetSectorActive (0x93870 at 0x938a5, 0x96100 at 0x9616a).
For a real box trigger SetActive re-announces everything inside it every frame (0x0d from every
character standing in it, 600 times in 600 frames), so it showed only once trigger objects
existed. SetSectorActive (`obj_set_sector_active`, triggers.h): CEngineObj's 0x52550 sets +0x111
bit 5; ClTriggerObj's 0x971f0 also fires OnTrigger(0x41) and kills its service requests when its
sector goes off while it is on and +0x112 bit 4 is set (that branch is checked by reading: it
also needs the path map's occupancy, which the test leaves out).

## The HUD's game side (2026-11-27, src/game/hud, oracle `hud_tick`)

Oracle build recomp/build-oracle-hud (its recomp CMakeLists glob now takes src/game/hud/*.c too).
The Xbox's ClHud::initialize (0xCF4B0, after ClHudData::initialize 0xD2D60 and the static
constructor 0x112450 that sets 2 pi), with its textures loaded from a made-up mission loader that
holds the level's tag-350 names (CreateTexture is a bare `ret 0xc`, so every loaded name gets the
same handle), next to hud_initialize (its templates read from disc/xbox/default.xbe with hud_load_layout_xbe); then from the first frame distinct made-up texture handles
on both sides, and rounds of random calls on both: the hero's health, health upgrades, arrows,
experience and level, level-up flag, kill meter and "perfect" timer; usedAbility, the kill grade,
the element switches, the 17-top meter and ladder pieces, the orcs' count and kill clock, the
meter flash rates, the villagers, Orthanc's floor, the controller pictures (with the player's
target: none / not an actor / enemy type 2, 0x1a or other, animation 0x2d or other), the
letterbox, the aux slots (setAuxObj, setIsAuxOn on and off, resetAux) with 8 made-up actors and
13 names, the boss actors, the hero's death (through actor_hooks.player_death after
hud_connect_hooks; ability and kill grade through player_hooks), a second initialize now and
then; then ClHud::tick (0xCFC50) with a random frame time. UI/startup.BFF's string database is
the game's string list, so the texts compare by their strings. After every frame: all 160
records byte for byte (the texts by getString's pointer), every ClHud value (60 fields) and
ClHudData value, and the hero's saved stats.

| test | levels | per level | result |
|---|---|---|---|
| hud_tick | 14 / 14 (heroes 1-4, mission files 1-12) | 20,000 frames: ~19,600 with health upgrades, ~68,000 aux-bar frames, ~20,000 boss-bar frames, ~2,000 with the tutorial's target, ~46,000 texts | 0 different |

A deliberate mistake (the bars' 5-unit step as 4) shows within 15 frames. Found: see RECON.md.
Not compared: the sounds (hud_hooks.sfx), the fader (ClFader at 0x4a90d8: hud_hooks.fader_*),
the drawing, the scripts' bindings that call these functions (not ported).

## Props (2026-11-27, src/game/world/prop.c / prop_bindings.c, oracle `props`)

Oracle build recomp/build-oracle-bindings (points at this worktree; window=0), scripts
recomp/run-props.sh (one level) and recomp/run-props-all.sh (all 14). Every prop record of the
level (types 7 and 0x16) is made by the Xbox's own CYoGameData::CreateProp (0xf3ac0) on a
stand-in CYoGameData whose asset lists hold the level's static prop models (each as a
ClStaticPropData over a copy of the "prxb" data with its part offsets made pointers, as the loader
leaves it) and textures, and by prop_create, then Init on both; the props go into both object
registries. Then 3,000 random operations on random props (two in three on the breakable ones):
setEnemyDBID (half of the time a record with damage stages), the script flags (targetable,
devastating breaks, local damage, who can hit), applyDamage of every kind, weapon blows (message 3,
attackers of each type, now and then enemy record 0x65), SetDamageState, Die / Ressurect,
SetActive, messages 0x2d / 0x2e / 0x2f, the six script commands through the Xbox's own command
table (FallingTreeHit with a hitter carried by a stand-in, so both sides take the carrier test), and runs of 1-3 frames: every prop's Update (blasts going off near one prop now and then)
then the bodies manager carrying the broken pieces. Compared after every step: the whole prop -
the engine flags, position, rotation, matrix, parent, collision type / mask / mass / radius,
the room, health, the enemy record's 40 values, the scene word, the MotionManager, tint, strike
point, alpha, who can hit, every asset and model in use, the piece matrices, the fade, the flags
word, the stages, both bounding infos (all 0x12c bytes each, bit for bit) and their radii - the
bodies (all of them, with the prop and piece each carries), the messages and the SfRandf seed.

| test | levels | per level | result |
|---|---|---|---|
| props | 14 / 14 | 6-482 props; 3,000 operations: ~550 damage calls, ~380 blows, ~90 deaths, ~140 broken (up to 790 pieces flying), up to 78 faded out, ~1,500 prop frames, ~300 blasts, ~200 script commands (~40 FallingTreeHit, 10-20 trees felled, the rest shaken) | 0 different |
| bodies (rerun after the fix below) | 14 / 14 | as before | 0 different |

Found:
- The Xbox's CEngineObj::SetPosition / SetRotation rebuild the matrix from the identity through
  D3DXMatrixMultiply (rotation 0x25800: FSINCOS, the products in x87 registers; then the
  translation 0x1ff40); transform.c's obj_rebuild_matrix is a float step off now and then and
  keeps -0 where the Xbox has +0. ClProp uses an exact copy (prop_rebuild_matrix), since its
  bounding boxes are built from the matrix and must agree bit for bit.
- BoundingInfo::setObjectAligned (0x6b020): the centre is the corners' mean summed from
  (0, 0, 0, 1); each face's normal is an x87 cross product rounded once; the box's radii (0x6a9d0)
  are SSE sums of squares of the half sizes stored as floats. setAxisAligned(ClVector *)
  (0x6a3f0) keeps the half sizes across in x87 registers, like the 6-float form.
- The constructor leaves the bounding infos' planes, corners, centre and box at (0, 0, 0, 1).
- ClScriptObj::Init (called by ClGameObj::Init) starts with MotionManager::SetMaster (0xc2cd0):
  the MotionManager takes the prop's position, so its "last position" is set at Init.
- A blast's damage on a prop is made an integer by 0x1fd70, a fistp after setting the x87 to
  chop: truncation, not rounding.
- ClTetraBody::updateProp (0xdc010): the piece's turn is 2 pi (0x4acfe0, set by a start-up
  initializer, 0x112ec0) minus the C library's acos (atan2(sqrt((1 + x)(1 - x)), x) on the x87);
  the first edge's x stays unrounded in an x87 register; the axis rotation 0x88330 stores three
  products as floats on the way (as camera/locks.c's 0x4e250).
- BUG FIXED in bodies.c: a body's age is stored rounded but compared with its lifetime as the
  x87 has it (unrounded), so a piece whose age reaches 4 s exactly dies that frame; the port
  waited a frame. The bodies oracle never hit it (random lifetimes).
- FallingTreeHit (0xacdd0): the fall direction is the tree's local (-sin a, cos a, 0) through
  the identity turned by its x, y, z angles (0x24030 / 0x2b590 / 0x2b680) and transformCoord,
  against hitter - tree, both flattened and normalized; acos x 180 / pi (0x43b97c, 180 / pi in
  floats) <= tolerance x 0.5 breaks it (SetDamageState(1, 6)), otherwise EventShake (0.125, 0.25).
  Its pi / 180 (0x43b98c) is set by a start-up initializer (0x1104f0) the test must run. A held
  weapon or arrow with no carrier makes the Xbox read through NULL (the port uses the object).
- GetPropBrokenState returns ClProp +0x5f2, which nothing but the constructor, Ressurect and
  checkForBreakage sets (always 0). SetPropBreaksOnDevastating / SetWhoCanHitProp do not check
  what they get (the port changes props only, and logs the rest).

Not covered: props with moving parts (the weapons; asset lists 2 / 3 empty on both sides: their
ClNoamController is made from the oracle-checked anim pieces, but Init with one is not compared),
the player as the attacker (the rumble, the knock-down attack's front-and-close test, the damage
multiplier), the drawing and the modulation colour from the world's lights (prop_hooks.tint), the
particles riding on the pieces (prop_hooks.attach_particle), the Bard's control of props, death
explosions of blast types 1 / 2 (their sound is picked with the C library's rand, which needs the
Xbox's thread data: those enemy records are left out), SetDamageState's two-argument form on a
non-prop current object.
## The cheat codes (2026-11-27, src/game/frontend/cheats.c, oracle `cheat_codes`)

Oracle build recomp/build-oracle-hud (the recomp's CMakeLists already globs src/game/frontend).
The code list is read with cheats_load_xbe from disc/xbox/default.xbe and checked against the
Xbox's own memory at 0x1b13d0. Each round: a random hero (1-4), random moves, stats and the "game
finished" byte (getMissionComplete(12, 4): 1, 0 or 2), a fake player actor (HP - sometimes 0 or
below -, max HP, arrows, the invulnerable bit) with the real CActor HP functions in its vtable, the
infinite-missiles / always-devastating / mini-enemies flags and smDevSlow at random, up to six
fake objects (types mostly 3) in CYoGameData's lists 0, 3, 5, 12 and 31; then 40-200 frames of
buttons into the Xbox's pad 0: Left trigger + Black held (now and then one or both let go for 1-3
frames, Right trigger / White now and then), the four buttons of a code typed one by one (three
in four a real code, else four random keys), each held 1-3 frames and let go 1-2, and now and
then another button with it. Each frame ClCheatCodes::tick 0xc5b50 runs on the Xbox (the effects
through its own table), the memory is put back, and cheats_tick runs in the port: in half the
rounds asking the Xbox's ClPad get / getAndDebounce through cheat_hooks, in the other half on the
port's built-in pad (cheats_pad_frame). The port's ClClock hooks call devSlow / devUnslow 0xe3530
/ 0xe3610. Compared after every frame: the return value, the entry and its index, the four jump
flags, the pad's used mask (the built-in pad's mapped onto the Xbox's bits), the whole current
game data (0x4ab698, 0x1450 bytes), the actor's HP / arrows / invulnerable bit, the two ClPlayer
flags, the mini-enemies switch and each object's model flag (0x90b90 in the fake vtable +0x1c
sets +0x110 bit 22, the port's mini_enemy hook a flag), smDevSlow.

| test | rounds | frames | result |
|---|---|---|---|
| cheat_codes | 10,000 (5,000 on the built-in pad) | 1,193,679: 251,699 buttons taken into the entry, 8,023 codes matched (every one of the 13 codes 572-666 times; 6,821 ran their effect, the rest refused by their condition) | 0 different |

A deliberate mistake (the port not taking White after a match) shows in round 1. Not compared:
the sound 0xd9 (the port's calls are counted), ClBard's side of slow motion (no cinematic is
playing on either side), the pause screen around it (tests/frontend_check: the skip-level flag
without a code does nothing; Up Up Down Down on a made-up list in a made-up .xbe runs its effect
through fe_play_frame and the built-in pad without moving the menu; a second code needs the
triggers pressed again - 92 checks, 0 failed).
## Leaving a level frees it (2026-11-27, src/game/world/level_heap.c, world_unload_level, tests/level_cycle.c)

`build/pc/level_cycle.exe disc/xbox 4 60`: the 14 Xbox levels in a row, 4 rounds; each level
started with level_start, 60 frames with no input, then level_end. After every round the C
heap's bytes in use are counted by walking the heap (every allocation the program holds), and
the process's private memory is read. Before = the same program built from master 32247db
(no unload; the tests' level_free.h on the Vita branch is not in it).

| | after round 1 | round 2 | round 3 | round 4 | kept per round |
|---|---|---|---|---|---|
| before: C heap in use | 34.04 MB | 63.51 MB | 92.99 MB | 122.47 MB | 29.5 MB |
| before: process private | 42.4 MB | 77.1 MB | 111.1 MB | 144.9 MB | |
| after: C heap in use | 4.11 MB | 4.11 MB | 4.11 MB | 4.11 MB | 0 |
| after: process private | 8.3 MB | 8.6 MB | 9.2 MB | 8.6 MB | |

Each level's level heap at its end of play, then after leaving (the same in every round):
00isul1 2.05 MB / 8,204 blocks, 01weat1 0.50 / 5,456, 02gate2 2.34 / 19,168, 04balin1 1.55 /
18,297, 13amon1 2.55 / 22,115, 14fang2 2.13 / 9,412, 16rohan1 2.32 / 14,817, 16rohan2 2.20 /
11,384, 16rohan3 1.03 / 16,373, 17top1 2.73 / 22,805, 18hole1 3.42 / 19,599, 20yard1 2.61 /
26,135, 21orth1 3.90 / 16,846, 21orth2 0.15 / 4,964 -> 0 bytes in 0 blocks after each. (Their sum,
29.5 MB, is exactly what the old code kept per round.) The 4.11 MB left is the program's
permanent part (almost all of it the 4 MB script memory, vm_init). The program exits 1 if any level
leaves a block or the heap grows by more than 64 KB between round 1 and the last round.

Same results as before the change: `level_run disc/xbox Worlds/<lvl>.bfa 600` on all 14 levels
(output identical line for line apart from the timings, no crashes), `world_check disc/xbox
Worlds` and `pfx_level_check disc/xbox Worlds` (identical). The "service request pool full"
warnings some levels print (29,492 in the 4-round run) are the same count with the old code:
not from this change.
Oracle (build recomp/build-oracle-levelheap, 02gate2): `anim_init` 44 inits, 3,992 bone entries,
0 different (its controllers are now freed with anim_ctl_free); `actor_init` 109 characters,
0 different.
## Script commands, batches 7 and 8 (2026-11-27, hud_bindings.c, spawner_bindings.c, player_bindings.c, actor_bindings.c)

40 more level script commands against the Xbox's own script functions (its table 0x1755e0) on
the same Lua stack, in the three tests that already build the state they touch. Build dir
`recomp/build-oracle-cmds` (window=0).

- `actor_bindings` (now 122 entries): the hero's stats / checkpoint / mission end, the small
  actor switches, the heading and targeting commands. New in the set-up: the Xbox's per-type
  object lists (CYoGameData +4 t, linked through +0x10), the six characters' motion managers
  (Xbox +0x130) with real FaceZ heading requests on both sides (made again every 40 rounds),
  their brains' two weighting sets drawn every round, the player's lock targets (+0x4b8 / +0x4bc),
  brain (0x43b160), camera (0x43b164, +0x60 its heading), the stick angle, the remembered camera
  heading, the hero's stats and the rest of the game config (0x4ab698), the checkpoint
  (0x1bb354) and the mission status (CYoGameData +0x4808). Compared on top: the weighting sets,
  the heading requests' lock fields, BeginDamaging's +0x14 / +0x18 / +0x1c, the game config, the
  checkpoint and the status.
- `hud_tick`: 16 HUD commands go between the frames, 3 in 28 of the calls. The names are
  made-up Lua strings (a TString and its TObject in guest memory) so that any text can be
  passed; the 12 HUD objects are registered by name on both sides. Compared after each command:
  everything `hud_tick` compares (now with the in-game fader), the objects' +0x500 and every
  Helm's Deep wall-damage request (the real ServiceManager on both sides, reset every 60
  commands).
- `spawner`: half of the pool operations (AddToPool, SpawnObject, RemoveFromPool, the alive
  question) go through the four commands, on the spawner and its pool objects registered by
  name (the Xbox's CYoGameData pointer set only during the call); the answer (count and the top
  of the stack) and the whole spawner state are compared.

| test | levels | calls | result |
|---|---|---|---|
| actor_bindings | 14 / 14 | 5,000 each (all 122 entries drawn) | 0 different |
| hud_tick | 14 / 14 | 20,000 frames and about 3,200 commands each (all 16 drawn) | 0 different |
| spawner | 13 (21orth2 has no path map) | 60,000 steps, about 17,000 through the commands, each | 0 different |

Found on the way: the HUD's in-game fader (0x4a6ca8) is ticked by ClHud::tick and kept by
initialize - the port had neither (fixed in hud.c; `hud_tick` saw it as soon as SetInGameFader
was in the test); a first run without the static initializer 0x1104f0 left the Xbox's pi / 180
at 0, so its LockHeadingToTarget never turned (the test now runs it). Not compared: wrong
argument counts or types (as before), LetterBox with an unknown name (the Xbox jumps by a stale
register), SetAuxHUD's aux bar on an unknown object (the Xbox's HUD then calls through NULL each
frame), the spawner commands with the spawner itself as the pooled object (real scripts never
do; both sides loop), DirServiceOff without a DirService request (the Xbox writes to address 0).

`build/level_run.exe disc/xbox Worlds/<lvl>.bfa 600` on all 14 levels: 600 frames each, no
crash; script errors 0 except 16rohan3 (2,985, the same before these batches: ObjGetFacing 133
is not ported).

## Service request pool across levels (2026-11-28, service.c services_allocate, level.c)

`build/pc/level_cycle.exe disc/xbox 2 60` (14 Xbox levels, 2 rounds). Before: 14,108 "service
request pool full" warnings in total, growing by round (00isul1 0 in round 1, 669 in round 2; later
levels up to 1,387); after a level, 1,253-1,280 of the 1,280 pool slots were still taken (a count
made after services_reset, removed again). After: 107 in round 1 and 107 in round 2, all in 21orth1
and all while it loads; every other level 0 in both rounds. The 107 are the port's: script command
157 AddToSpawnPool is not on master. Trial merge of claude/vigorous-tu-b1c756 (which ports it) with
this fix, in a throwaway checkout: `level_run disc/xbox Worlds/21orth1.bfa 600` 0 warnings,
level_cycle 2 rounds 0 warnings; the same merge without the in_pool check in finish_one: 107.

`level_run disc/xbox Worlds/<lvl>.bfa 600` on all 14 levels: exit 0, no crash; 0 warnings except
21orth1 (107). Output differs from master's, as expected now that services run in the game:
e.g. 16rohan3's hero at frame 600 is at z 0.58 in room 0 (was 7.79, room -1) and its script errors
drop from 2,985 to 1,189. tests/services_check: 0 failed.

Oracle (build recomp/build-oracle-svcpool, this branch's code), default rounds, all 14 levels:
events, alpha_fade, brain_update, fx_services, obj2world (TT_NO_FALLFIX=1), los, b2w_room, b2w_ray,
pathfind_svc, ai_services, throw: 0 different (b2w_room / pathfind_svc have nothing to compare on
21orth2: no path map). facez: 11 levels (00isul1-18hole1), 0 different. svc_handlers ran on all 14
(a listing, nothing to compare). NOT FINISHED (stopped for the merge): facez on 20yard1 / 21orth1 /
21orth2, brain_follow, svc_bindings, obj2pathroom, spawner; dmg_services ran on all 14 but its
result line was not captured (the script kept an information line), so it counts as not checked.

## ObjGetFacing (2026-11-28, actor_bindings.c, oracle actor_bindings)

`actor_bindings` with ObjGetFacing 133 added to its command mix (headings random in -7..7, copied
to the Xbox +0xe8): 14 levels, 5,000 calls of 123 commands each, 0 different. level_run 16rohan3
600 frames: script errors 118 -> 20.

## Explosion launch, ShowSector, rain / wind at the level start (2026-11-28)

Oracle build `recomp/build-oracle-launch` (this branch), all 14 Xbox levels
(`recomp/run-launch-all.sh <test>`):

| test | what is compared | result |
|---|---|---|
| `actor_struck` (extended) | CActor::StruckByExplosion toward the camera (0x834b0): ~6,000 calls a level with random SetBlastThrowParams, camera positions and blast centres; ~3,400 throws compared (about 1,500 toward the camera): thrown flag +0x4ee, SfRandf seed, the throw request's velocity x / y / z, gravity, spin, spin acceleration, anim inputs, rule arguments, lock target, messages | 14/14, 0 different |
| `show_sector` | ShowSector (0xb4220 -> 0x43f70): 5,000 calls a level (sectors, on values incl. fractions / negatives, wrong argument counts and types): the whole sector table and the returns. 7 levels have portals: the Xbox has no table there, the test lends both sides one | 14/14, 0 different |
| `weather` | ClRain::initialize / ClWind::initialize (0x4c260 / 0x4d940): the level's own rain record, then 3,000 random ones (rain, snow, other kinds, none), each over random starting words: every word of ClRain::smData, sDeltaTime, the buffers allocated or not, the snow texture pointers, ClWind::smData; plus ClRain's three setters with values in and out of 0..1 | 14/14, 0 different |
| `actor_update` (re-run, TT_NO_ANIMCARRY=1) | the Update now calls the launch instead of an empty hook | 13/13, 0 different (21orth2 has no path map: skipped, as before) |

Rain records: 02gate2 snow; 17top1, 18hole1, 20yard1 rain; the others none.

`build/pc/level_run.exe disc/xbox Worlds/<lvl>.bfa 600`: all 14 levels run to the end (exit 0).

Not covered: the launch's velocity w (an unset stack word on the Xbox); the drawing of the
sector table, the rain and the wind (the platform's: not in this branch);
preloadLevelStartCinematic (ported since: next section).

## The level's smaller object kinds (2026-11-28, src/game/world/levelobjs.c, fx/pfx_manager.c)

Record types in the 14 Xbox levels (tag 500): particle 9: 442 records in 13 levels; music change
0x15: 150 in 13; cinematic 0x10: 149 in 14; patrol path 0x12: 19 in 3 (00isul1, 14fang2,
16rohan2); collision plane 0x1f: 15 in 6; look-at 4: 3 (14fang2); light 8: 2 (02gate2: kinds 2
and 1, which make nothing on the Xbox); sound path 0x14: 1 (00isul1); effect 0x1b: 1 (16rohan1).

Oracle build `recomp/build-oracle-levelobjs` (this branch), all 14 Xbox levels
(`recomp/build-oracle-levelobjs/run-one.sh <test> <level>`):

| test | what is compared | result |
|---|---|---|
| `level_objs` | every record of types 4, 8, 0x10, 0x12, 0x14, 0x15, 0x1b, 0x1f made by the Xbox's own create function (0xf1f40 / 0xf2810 / 0xf5810 / 0xf1ce0 / 0xf1d80 / 0xf1e90 / 0xf4dd0 / 0xf1ff0) on a stand-in CYoGameData with the bundle's asset lists 0 / 6 / 7 / 8 / 9 (tags 300 / 750 / 905-907), the level's collision world and scene registration, and by the port; then Init (vtable +0, scripts off). Made or not, hash, type, name, +0x110 / +0x124, position, rotation, matrix; the look-at's +0x170..+0x178; the cinematic's cinematic and subtitle assets, asset table and count, +0x188 / +0x18c; the paths' 32 points, count and the sound path's +0x374..+0x388; the effect's texture; the collision plane's corners, +0x2f0, CCollObj words, scene word, whole bounding info and +0x29c; spLevelStartCinematic (0x8d2488) and playLevelStartCinematic's ClBardParams (0x1d8000) for a random respawn id among the level's level-start records. Then 20 frames: look-ats with SetupLookAt's part (0x8e0a0 + radius / time) now and then and Update (0x8e0c0); collision planes' Update (0x89930) with their sector switched at random: flags, timer, scene word | 14/14, 0 different (340 records, 2 of them lights; 60 look-at and 300 collision plane updates) |
| `pfx_level` | every particle record made by createParticle (0xf1880) and pfx_level_create with the pfxmgr test's world, scene, sectors and effects; Init + SetActive(1) (the init walk); 40 frames of Update (0x8e9a0) for all of them with random dt, sector switches, the "seen" bit flipped, SetActive(0 / 1) at random: the whole object as `pfxmgr` compares it (flags, position, rotation, sector, effect, scene word, bounding info, system, patterns, particles), hash, type, name, +0x124 and the particle pool | 14/14, 0 different (442 objects; 270,556 particles compared) |
| `pfxmgr`, `actor_init`, `trigger_obj` (re-run) | the pfxmgr comparison's object part moved into pmg_cmp_obj; ClScriptObj::Init skips the script part when no script VM is loaded (only the tests) | 02gate2 / 16rohan2 pfxmgr, 02gate2 actor_init and trigger_obj: 0 different |

Found on the way: the cinematic record's respawn id is data word 1 (the decompiler put it at word
0xb, which is a subtitle name; the assembly and the records agree on word 1); the levels' two
light records are kinds 1 / 2, for which CreateLight does nothing; the sound path's constructor
leaves its points 0 (the patrol path's sets w = 1).

`build/pc/level_run.exe disc/xbox Worlds/<lvl>.bfa 600`: all 14 levels run to the end (exit 0)
with the same script errors as before the change; the hero's position, the camera and the counts
are the same frame by frame; the idle animation picked at frame 240 differs in 8 levels (the
particle systems now take random numbers, as on the Xbox); more OnInit handlers run (the new
objects' scripts). `build/pc/level_cycle.exe disc/xbox 4 60`: every level leaves 0 bytes in the
level heap, growth 0.00 MB over 4 rounds.

Later the same day, ClSoundPathObj's Update (0xc5570) and its path helper (0xc50f0 nearest
place, 0xc4aa0 per-segment projections, 0xc4990 point-to-line distance, 0xc44d0 the bend ratio
with acos): `level_objs` (extended) also calls 0xc50f0 on its {points, count} view against
sound_path_nearest - the level's own sound path (00isul1) with 3,000 player positions around it,
then 20,000 random paths of 2-20 points a level, a tenth of the positions exactly on a path
point: the nearest place (4 words) and the distance, bit for bit. 14/14, 0 different (283,000
calls; about a third NaN on both sides). Found: the projection's along-the-segment length is
sqrt(dist^2 - |P - A|^2) - the operands the wrong way round - so every place found inside a
segment is NaN on the Xbox (the port keeps it; the one sound path then plays at a NaN place
whenever the player is beside a segment); 0xc50f0 keeps its arrays on the stack with room for 20
points (a longer path would overrun its frame; the levels' one has 6); the bend ratio's acos
sets errno for arguments past +-1 (the test gives the C library its per-thread data, as
camera_obj). Not compared: the Update's start / stop (5 / 20 past +0x380) and the sound calls
(sound_play_3d = ClSound::playSfx 0xed2f0, sound_stop, sound_set_position: the sound session's).

Not covered / not ported: the level particles' message 0x2e
(nothing sends it in the port yet); lights of kinds 0 / 3 / 4 only give their data to
level_light_hook (no level has one; the Xbox also files them as type-8 objects); the effect's
MotionManager copy (+0x140 / +0x150: plain script objects have no MotionManager in the port);
preloadLevelStartCinematic is bard_preload (ported with ClBard) on the object found here and is
not run on the Xbox side; the drawing of particles, effects and lights.

Also since (the same branch, after merging master 19001df): ObjectGoto (18, 0xa5240) and
PatrolToNextPoint (186, 0xac150) in levelobjs.c, with EventManager::EventGoto 0xc61d0 -> CBrain
0x53c50 (BrainGotoService 0xb71b0, as master's Chase) and MotionManager 0xc2940 (a FollowService
request). Oracle `actor_bindings` (extended: a patrol path of 2-32 random points made on both sides
by CreatePatrolPath 0xf1ce0 / patrol_path_create, with a name of its own; ObjectGoto on known,
unknown and the path's names, PatrolToNextPoint with point indexes mostly inside the path, a
quarter anywhere in 0-31; after each call, besides the harness's own comparisons, the path's
position and the brain's goto request in full - target, point, destination, stop, flags, strafe,
snap, path finding): 14/14 x 5,000 calls and 00isul1 / 02gate2 / 14fang2 / 16rohan2 / 21orth2 x
30,000, 0 different. Found: PatrolToNextPoint's arguments are (path, object, index, walk, trigger)
- the trigger number goes with the goto. Not compared: the follow branch (a script object that is
not a character; the harness's objects are characters, props, a weapon, an arrow and triggers;
the port's plain script objects have no MotionManager). level_run: ObjectGoto is called in 00isul1
/ 13amon1 / 17top1, PatrolToNextPoint in 00isul1 (600 frames, all 14 run, no new script errors);
level_cycle 4 rounds growth 0.00 MB.

## Script commands batch 9: what real play calls most (2026-11-28, actor_bindings.c, oracle actor_bindings)

26 commands added to `actor_bindings` (SetTarget, ActorFaceObjPlusOffset, Attack x6 weight,
Probe, BrainProbe Forward / Back / Left / Right / All, Create / Pause / UnpauseTimerTrigger,
DefAttackOn, SetNumWargCylinders, SetTorsoTrackOn, DirServiceOn, Chase, Stalk, ChaseLeader,
ActorRunInHeading, BrainStrafeLeft / Right, GetDist, SetPlayerOnAttackTrigger, FlagAttacking,
LOS, OnComboBreak). New in the set-up: the level's enemy database on both sides (loaded before
the weapons: the Xbox's enemy loader clears them), the enemy ids drawn (the records', 4, 0x0b,
0x5e), four countdowns made each 40 rounds with CreateTimerTrigger and their pause flags drawn,
the run-time constants 0x4382ec (2 pi, 0x10e010) and 0x43c604 (pi / 180, 0x1114b0), half the
Attack calls on the player. New comparisons: the brain's final target, attacker, kind, fitness,
keep time, target changes, keep / force-new bytes, attack positions, delayed input, the
SwungAt weighting; the object's reach, react delay, hold distance, +0x4b8 / +0x4bc / +0x4c0,
the warg's cylinders (+0x550); BrainGoto (target, stop distance, walk, path finding),
Brain2World (step, flags bits 0-8, the left-out object), LOS (target) and Countdown (paused)
requests; the closest attacker (0x43b1cc / 0x1b0c4c / 0x1b0c50), gLastAttackType, the combo
statics (0x1b1078, 0x43b264, 0x43b198, 0x43b1e8), the attack trigger (0x43b1d4) and the
encounter's first attacker (0x4114c0). The PathFind requests' +0x18 is no longer read as a
brain.

Result: 14 levels, 5,000 calls of 162 commands each, 0 different. Not covered: Attack's linked
attack itself - the Xbox's 0x26d20 (given to the port as player_hooks.can_link) was asked 0-7
times per level and said no every time (the test's animation controllers are empty).

level_run, 600 frames, all 14 levels still run to the end. The unported command kinds (and
their calls) per level, before (master 1c142f0) and after; "after" counts include commands that
play now reaches and did not before (WeaponCollisionOn 49 went from 1-4 calls to up to 99):

| level | before: kinds (calls) | after: kinds (calls) | script errors before -> after |
|---|---|---|---|
| 00isul1 | 8 (622) | 6 (583) | 0 -> 0 |
| 01weat1 | 14 (186) | 6 (49) | 0 -> 0 |
| 02gate2 | 10 (299) | 8 (274) | 0 -> 0 |
| 04balin1 | 9 (189) | 5 (163) | 0 -> 0 |
| 13amon1 | 9 (311) | 6 (269) | 0 -> 0 |
| 14fang2 | 4 (292) | 3 (283) | 0 -> 0 |
| 16rohan1 | 6 (271) | 5 (270) | 0 -> 0 |
| 16rohan2 | 16 (3101) | 5 (186) | 0 -> 0 |
| 16rohan3 | 18 (1955) | 11 (86) | 20 -> 0 |
| 17top1 | 20 (1146) | 11 (558) | 3 -> 3 |
| 18hole1 | 8 (2055) | 6 (2043) | 0 -> 0 |
| 20yard1 | 18 (596) | 11 (557) | 7 -> 7 |
| 21orth1 | 4 (715) | 3 (706) | 0 -> 0 |
| 21orth2 | 2 (15) | 1 (4) | 0 -> 0 |

## Automatic play-through (2026-11-28, tests/playthrough.c)

`build/pc/playthrough.exe disc/xbox <empty save folder>` (usage and every option at the top of
the file). Headless: no window and no sound device are opened (the front end's hooks stay empty),
so `LOTR_HIDDEN_WINDOW` is not needed. The game's own warnings go to stderr; send them to a file
(`2> warnings.txt`) to keep the log short.

What it does: ClGame's screens from the start-up (fe_start(FE_STARTUP) / fe_tick), the main menu
(Start, New Game, Normal), every level through `level_start` / `level_frame` / `level_end`
(reached as ClGame's Play screen through `fe_other`), the results, the shop (Continue, "save?"
No), the map (the place it opens on), the character select (Aragorn), "start?" Yes - in the
game's own order, until mission file 13 (21ORTH2) is over. A scripted pad: one menu press every
6 frames; in levels the stick forward with a weave, a hard turn when the hero is stuck 3 s, a few
attacks every 2 s while there are enemies. One empty save is written first so the start-up goes
to the main menu (`-first-start`: none, the start-up goes straight into the prologue, as a first
start does).

Where the test steps in (each is logged):
- **Invulnerability**: cheats.c's effect CHEAT_FX_INVULNERABLE (the hero's +0x110 bit 0) after
  each level is loaded (`-no-cheat`: off - it made no difference in this run, see below).
- **SKIP**: a level still going after `-level-frames` (9000 = 5 min of game time) gets
  `world_status = 1`, which is exactly what the script command EndMission(1) does
  (player_bindings.c `b_end_mission`); from there the game's own end path runs
  (fe_play_frame -> play_level_over -> results). `-no-skip`: never.
- **The map's Orthanc cheat** (all four triggers + B on the map, fe_levelselect_tick): after
  20YARD1 the next place is Aragorn's Orthanc tower (map item 22, mission file 12), which opens
  only at hero level 9. Skipped levels give no experience (Aragorn stays at level 0), so without it
  the map keeps offering 20YARD1 for ever (the first run did exactly that: 53 replays).

Stops (exit code): CRASH 4 (exception or abort, the code offset for addr2line), HANG 3 (no frame
for `-hang` s of real time, a watcher thread), STUCK 5 (a menu screen 6000 frames without moving
on, a level restarted 3 times, or with `-no-skip` a level 4 x the limit), MEMORY 6 (level heap
not empty after leaving, the level heap grown more than `-heap-mb` MB in a level, the C heap
grown more than that across levels). `-self-test crash|hang|memory` makes each happen in level
2: all three stop with the right message and exit code (checked).

### Results (master 58a098d + this test)

| run | result |
|---|---|
| default (main menu, cheat, SKIP at 9000) | **the whole game flow runs: 14 levels in the game's order, 128,009 frames, 13 s; exit 0**. No crash, hang or memory growth: the level heap is 0 bytes after every level, the C heap 6.24 MB after every level |
| `-first-start` | start-up -> straight into the prologue -> results -> Weathertop, as the game does |
| `-no-cheat` | the same (the hero never loses any health) |
| `-no-skip` | STUCK in the prologue after 36,000 frames: no level ends by itself |

Levels (default run): mf 0 00ISUL1, 1 01WEAT1, 2 02GATE2, 3 04BALIN1, 4 13AMON1, 5 14FANG2,
6 16ROHAN2, 7 16ROHAN1, 8 16ROHAN3, 9 17TOP1, 10 18HOLE1, 11 20YARD1, 12 21ORTH1, 13 21ORTH2 -
all 14 ended by SKIP. Load times 4-60 ms, level heap 0.2-4.4 MB.

Problems it found (none of them stops the flow; none fixed here - not small):
(Since 2026-12-02: 1, 2, 4 and most of 6 and 7 are fixed - see "The levels end" at the end of this file.)
1. **No level can be finished**: in 5 minutes no level's scripts call EndMission.
2. **The hero does not move at all** in 00ISUL1 (Isildur stays in anim state 2 / anim 160, the
   start animation, whatever the pad does) and 16ROHAN1 (state 0 / anim 160). The level-start
   cinematic is not played (level.c: playLevelStartCinematic / preloadLevelStartCinematic not
   ported); that is the likely cause, not checked.
3. **The hero falls through the world for ever** in 14FANG2, 18HOLE1 and 02GATE2: he walks off
   the walkable area (path room -1) and z goes down to -17,000 with nothing stopping or killing
   him. 21ORTH2 keeps him at z 800 in room -1.
4. **The hero gets pinned** in 01WEAT1, 04BALIN1, 13AMON1, 17TOP1, 20YARD1: running (state 10,
   anim 2) but the position does not change, even after hard turns.
5. **Enemies never hurt the hero** (with `-no-cheat` every hero ends with full health, also in
   13AMON1 with 31 enemies): their attack commands are among the unported ones.
6. **Script errors** "attempt to compare values of different types": 8,904 in 16ROHAN3 (one a
   frame: GetDist, unported, returns nothing - 8,904 calls), 27 in 00ISUL1, 12 in 20YARD1, 8 in
   17TOP1.
7. **Unported script commands** called in these runs, 56 kinds; by calls (levels): Probe 23,174
   (3), ActorRunInHeading 21,694 (1), WaterDroplet 21,612 (1), SetTarget 17,989 (1), GetDist 8,904
   (1), Chase 4,635 (5), AttachToBone 3,919 (14), BrainProbeAll 3,781 (7), OnComboBreak 2,895 (14),
   WeaponCollisionOn 2,855 (10), GetNumSpawnedAlive 2,463 (3), FlagAttacking / FrcAttackOn /
   SetAnimTranslationMultiplier / OnExitFierceAttack ~2,400 (9), Attack 1,791 (4),
   FireProjectileFromObject 1,510 (3), BrainStrafeRight / Left, ActorFaceObjPlusOffset, LOS,
   OverrideCharStats, BrainProbeForward / Back / Left / Right, Alarm, DefAttackOn,
   PauseTimerTrigger, ChaseLeader, RandomPositionFromBox, PlayPFX, KillPFX, AddToGibsPool, SetDfx,
   AttachPFXToBone, PadVibrate, ObjectGoto, EnableGradualBurn, Stalk, SetInstancedCharactersEnabled,
   SetNumWargCylinders, KillAllEnemies, DirServiceOn, Start/StopPlayerWeaponPfx, SetTorsoTrackOn,
   SetReflectionParams, the four SetRain*Factor, GotoPoint2, GetWargRetreatPoint,
   DetachPFXFromBone, AreaActivate. (Each level's own list is in its LEVEL END line.)
8. Not exercised: the films (intro / outro / logos: no player), the save screen (the test answers
   No), the shop's buying, Legolas / Gimli / the fourth hero, the credits (Aragorn's game ends on
   the map after 21ORTH2's results).

### On the Vita (Vita3K)

The same code runs in the Vita test app: `tests/vita/vita_test.c` calls `playthrough_run`
(tests/playthrough.h; the file is built there with PLAYTHROUGH_NO_MAIN) when
ux0:data/lotr/autotest.txt starts with "play" - the rest of the line is the options. Data
ux0:data/lotr/xbox (the Xbox levels and default.xbe, already on Vita3K's card), saves
ux0:data/lotr/ptsaves, every line in the app's log as "PT: ...", then "ALL DONE (play-through,
exit N)". `tools/vita/run_vita3k.ps1 -Play "<options>"` writes that autotest.txt (it waits while
Vita3K is busy, as before). On the Vita there is no hang watcher and no crash handler (the
emulator's own log shows a crash), and the C heap is not measured (shown as 0.00).

`run_vita3k.ps1 -Play "-every 1800"`: the whole flow, 14 levels, exit 0, about 50 s in Vita3K
(level loads 11-130 ms). The per-level summary (frames, how each ended, script errors, unported
commands and their call counts) is **identical to the PC run line for line**; the level heap is
0 bytes after every level. (The script's builditaita3k_app_log.txt can be stale after this
run - the app's own ux0:data/lotr/log.txt is complete.)

The test itself had one problem on the way, fixed in the test: pressing A every other frame on the
results screen keeps restarting its 0.1 s hurry (results_skip), so the count never moves - the
menu pad presses once every 6 frames now (a person cannot press 15 times a second either).

## The last services: Weapon2World and ClContainer (2026-11-28, src/game/world/weapon_services.c, oracles `weapon2world`, `props_container`, `w2w_inverse`)

Build recomp/build-oracle-services (this worktree, window=0); each test on the 14 Xbox levels.

| test | per level | compared | result |
|---|---|---|---|
| weapon2world | 2,000 requests, 1-6 frames each (65,630 frames in all, 16,617 with the attacker off screen) | 42,875 StruckByWeapon (611 found by the OBB test), 85,750 messages, 9,062 Sparks requests, 475 splash particles | 0 different on 14 / 14 |
| props_container | 3,000 rounds of the props test with ClContainer steps | 10,841 requests carrying 21,749 props, 26,935 frames: every carried prop's whole state (pr_cmp), the relative matrix, the tint calls | 0 different on 14 / 14 |
| w2w_inverse | 20,000 random matrices (any numbers, rotations, scaled, singular) | the 16 words of the 4 x 4 inverse 0xb8370 | 0 different on 14 / 14 (100,000 more on 17top1: 0) |

weapon2world: the scene test's world with 24 objects filed into the collision tree on both
sides (characters, props, type-17 objects; 8 with OBB collision and a stand-in animation set of
1-3 boxes and world-to-box matrices), an attacker and weapon swinging near them. Each request:
random test kind (2 / 3 / 4), damage, kind, radius, trail words, attacker type / enemy record /
+0x124 bit 4, gAlliesHittable, the player or not (with the forced OBB list), the brain's target
and its damage proxy; each frame a new swing and the attacker on or off screen. After every
frame: the request (dead bit, hit count, the 8 hit slots), the deferred messages in order
(type, target, sender; StruckByWeapon's attacker, position, direction, damage, kind, box, box
flag), the Sparks requests (count, master, actor, particle, position), SfRandf's seed and the
particle requests. Not compared: CActor's struck sparks / blood (0x82eb0 / 0x83000, hooks in the
port; on the 4,172 frames where they ran the seed and particle counts are skipped), the weapon
trail and water droplets (switched off on the Xbox: 0x18d289, 0x18d740), the debug lines.
Left out on purpose: tests 2 / 4 without a weapon (the Xbox reads the record through address 0),
wargs as targets.

props_container: the props test (the level's real props, Init, blows, blasts, bodies) with a new step:
up to 3 whole props carried by another whole prop (ClContainer CreateRequest on both sides), then
1-4 frames in which the owner gets a new random matrix (SetMatrix 0x97980) and the service runs.
The tint (determineModulationColor 0x90f60, the renderer's) is a hook: its calls are counted
(one per carried prop per call) and their position checked, and the Xbox's tint is taken over.
The test sets Obj.dead from the owner's health before each frame, as the Xbox's RequestIsDead
asks (IsAlive = health > 0); the port's game code does not keep Obj.dead yet (RECON.md).
Not covered: broken props as owners or carried - with an arbitrary owner rotation a broken
prop's pieces become NaN in the port's piece update where the Xbox keeps numbers (found on
16rohan3; a props-code matter, not the container service).

Deliberate mistakes: the type mask 0x800086 -> 0x800087 shows in weapon2world round 15; the
inverse's pivot tie rule (later ties win) changed shows in w2w_inverse round 3.

Same results as before the change (all 14 levels, rc 0 and 0 different): props 3,000,
fx_services 3,000, actor_bindings 5,000, svc_bindings 5,000, dmg_services 3,000, ai_services
3,000. Vita: the changed game files compile with arm-vita-eabi-gcc (the Vita build's flags), no
warnings.

Not checked against the Xbox: siege_ladder_view (it only hands on fields the spawner test
compares already, with AddToDisplayList's three visibility tests).

### WeaponCollisionOn (2026-11-28, weapon_services.c, oracle `w2w_binding`)

The level's objects on both sides (svc_bindings' set-up) and the enemy and weapon databases;
each call through the Xbox's own command (the binding table 0x1755e0) and the port's, with
random attacker / weapon names, damage, kind, test kind, radius, the 5 colour numbers in a
third of the calls (a fifth of them outside [0, 1]), now and then a wrong argument type or too
few; the weapon's +0x374 / +0x378, the attacker's type and enemy record, gAlliesHittable, hero
1-3, gLastAttackType 0-5, the heroes' moves (a third of them owned), perfect or not, the
attacker the player or not. The attacker's Xbox vtable +0x20 is pointed at ClGameObj's 0x8cf50
for the call (the level objects used here are of other classes; the game's attackers are
characters). Compared: results and stack, the request made (header, master, weapon, damage,
kind, radius, test, type mask, trail colour and length), the attacker's +0x444.

`w2w_binding` 5,000 calls on each of the 14 levels: 0 different on 14 / 14 (64,627 requests compared, 33,322 made by the player, 33,072 with a trail colour, 5,990 knock-down scales). A deliberate mistake (x 254 for
one colour byte) shows in round 4 on 17top1.

Re-run after the change (gameobj_init_fields' new defaults, the create's new trail types), all
14 levels: weapon2world 2,000, props 3,000, actor_bindings 5,000, item_bindings 5,000, pickups 10,000, spawner 2,000, svc_bindings 5,000 - all rc 0, 0 different. After moving player_last_attack_type into player.c (to match the script-commands branch) w2w_binding was re-run on 17top1 and 02gate2: 0 different.

## The hero's previous position (2026-11-28, service.h motion_sync_*)

The object's prev_pos / prev_pos2 now follow its MotionManager's positions (the same words in the
original). `build/pc/playthrough.exe disc/xbox <empty folder>`: 14 of 14 levels; the hero ends on
the ground in a walkable room in every level except 16rohan2 (outside the path map from its
start, falls at 8 s) and 21orth2 (z 800, room -1) - before: 02gate2, 14fang2, 16rohan2 and
18hole1 fell to z -15,000..-17,800. Oracle tests on all 14 levels, 0 different: actor_update,
player_update, obj2world (TT_NO_FALLFIX=1), ai_services, spawner, actor_init, brain_update,
move_to; every other oracle test on 02gate2. level_run 600 frames on all 14 levels, the 8 PC
checks; level_cycle 13 runs of 2 rounds: 12 passed, 1 crashed once while loading or running
02gate2 in round 2 (not reproduced in 12 later runs - possibly the same rare stop seen in
Vita3K at the level change around 02gate2, so far put down to Vita3K).

## Pointers kept across a level change (2026-11-28, objects.c world_unload_level, player.c player_initialize, tests/guard_heap.c)

The level heap frees everything a level allocated (world_unload_level -> level_heap_reset). The
Xbox's ClMemory::reset only rewinds a bump heap, so a static still pointing into it reads the
next level's memory there and nothing goes wrong. In the port the same read is a read of freed
memory: usually harmless, now and then a crash. That was the one-off level_cycle segfault in
02gate2 (round 2, 1 run in 13).

Found with a guarded heap: `cmake -S . -B build/pc-guard -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
-DLOTR_GUARD_HEAP=ON` (PC, Windows; tests/guard_heap.c, linked with `--wrap=malloc,calloc,realloc,free`).
Every allocation of the port's code gets its own pages, ending against an inaccessible page, and a
free makes them inaccessible for good (never reused), so the first use after a free faults on the
spot. The fault handler prints the block's size, the code addresses that allocated / freed it and a
stack (`addr2line -e build/pc-guard/<exe>.exe -f -i -p <addresses>`).

What it found (level_cycle, 2 rounds of 60 frames, before the fix: a fault on the first change into
02gate2, every time):
- `actor_closest_attacker` (0x43b1cc, the enemy about to attack the hero): read by
  player_update_block (0x9a8e0) and clearAttackNotifyData (0x98710) in the next level's first frames,
  a 1,624-byte object of the last level freed by level_heap_reset. The Xbox never clears it at a
  level change (its only writers: Die 0x838e0, impendingEnemyAttackNotify 0x986b0, 0x98710; it is
  cleared there once its 1 s timer runs out). Port guard: world_unload_level clears it the way Die
  does (timer 0, distance 1e8, NULL). The Xbox reads garbage instead for up to 1 s; nothing in the
  port can match that.
- `player_attack_trigger` (0x43b1d4, SetPlayerOnAttackTrigger's object): the Xbox's
  ClPlayer::initialize (0x97b10) clears it at every level start (`mov [0x43b1d4], ebx` with ebx = 0, a
  dword). The port only cleared a 1-byte `player.f1d4` at that address. player_initialize now clears
  the pointer as well (found reading the statics, not by the heap: no level in the runs uses it).
- Also checked, fine: bard_mid_film_obj (its film name 0x435f90 is cleared at every level start),
  bard_view_hero (never set), player_force_obb (cleared by services), the sound mixer (voices stopped
  under its lock before the banks are freed), the renderer's level view (all reset in
  level_view_free).

After the fix, under the guarded heap: level_cycle 2 x 60, 3 x 1,200 and 4 x 600 frames, and the
PC game program (`lotr.exe disc -auto -novideo -mute -level-seconds 20`, all 14 levels, menus,
results, shop, map): no fault, "ALL DONE", exit 0.

Oracle (build recomp/build-oracle-lvchange, this branch, window=0), all 14 levels, default rounds:
`player` (20,000 calls each, initialize among them) 14 / 14 0 different, `player_update` 14 / 14 0
different, `actor_init` 13 / 13 0 different (21orth2 has no path map: the test does not run there).

The Vita3K stop at level changes was not this (the test app's tour stops too and runs no game
code): it was vitaGL's compressed mip uploads, docs/vita-testing.md "Compressed mip levels".
## Script commands batch 10 (2026-11-28, actor_bindings.c, oracle actor_bindings)

`actor_bindings` with 11 of the 13 new commands in its mix (WaterDroplet: drawing; GetNumSpawnedAlive:
needs a spawner; KnockBack: the Xbox side has no message manager here - left out), the fall timer
+0x528 compared too: 14 levels, 5,000 calls of 179 commands, 0 different. Test set-up made like the
game's: characters 0-5 have the port's actor_class (the Xbox side's vtable 0x1741c0), the
difficulty the same on both, the player's death wired to game over (level.c's game_over). The
damage floor fix: actor_dmg, props, bodies, hud_tick on all 14 levels, 0 different. level_run,
level_cycle and the play-through (14 of 14) pass.

## Script commands batch 11 (2026-11-28)

The five commands are wrappers of functions with their own oracle tests (ApplyDamage: actor_dmg;
the kill meter: player; CActor::Sparks: actor_sparks; generateParticle / destroyParticle: pfxmgr),
so they are not in actor_bindings' mix: on its Xbox side the player's stats are missing (CauseDamage's
kill meter) and the ClSparksService requests land on the test's weapon records (seen as
SetWeaponID's rumble word 0x3f800002 / 0x3f800000). actor_bindings without them: 14 levels, 0
different; actor_sparks, pfxmgr on 02gate2 / 20yard1: 0 different. level_run, level_cycle, the
play-through (14 of 14), the Vita build pass.

## AttachToBone (2026-12-01, actor_bindings.c, anim/controller.c, oracle actor_bindings)

Command 96 added to the `actor_bindings` test (pattern "BKA": a character, an attachment point
0-15 (now and then up to 23), a prop / weapon / arrow or an unknown name). For these calls the six
characters' controllers get a figure whose animation set is a made-up bone-list table (16 kinds,
a quarter empty, 0-3 bones each) at the same guest address on both sides, and every object gets a
random sector word (+0x118) and fixed-sector word (+0x128). Compared besides the usual fields
(parent, +0x112 flags, the attachment lists - now with their bard flags): the attached object's
sector words, its position and its matrix.

| levels | AttachToBone calls | put an object on a bone | different |
|---|---|---|---|
| 14 / 14 | 403 (in 5,000 rounds a level) | 205 | 0 |

The matrix is compared as numbers: the port's obj_rebuild_matrix gives -0 where the Xbox gives
+0 in [0][2] when the angles are 0 (same in every use). Not compared: a CActor as the attached
object (its scene removal and MotionManager stop are not set up in this test), a non-character
as the first argument (the test's ClGameObj vtable copy is too short for slot +0xc4).
Seen on the way: SetWeaponID's second rumble value differed in 4 rounds on 02gate2 / 14fang2 /
18hole1 (Xbox 0x3f800002, port 0x3f800000). The cause was the test, not the port: the Xbox's
enemy and weapon records were made before the test set up the Xbox allocator, so they went to
guest address 0, where commands that write through NULL on the Xbox side later changed them.
The test now gives the allocator an area of its own (0x03F80000) for the two databases and stops
if the weapon records were not made. Again 14 / 14 levels, 5,000 calls each: 0 different.

## FireProjectileFromObject (2026-12-01, actor_bindings.c, projectile.c, oracle actor_bindings)

Command 255 added to `actor_bindings`: the Xbox's own binding (0xab7c0) against the port's, 13
arguments drawn (one of the stand-in objects, +0x124 bit 1 on 3 times in 4; width / height 0-30;
an aim point; a flight time 0.2-4 s or -0.5-0.2; gravity -5-40; a type; across / up as 0-1, whole
0-5, fractions 0-5 or -1-1). Both projectile pools are full for these calls (the Xbox's request
0xd4330 gives 0 with 0x20 active and an empty list; the port's manager has no free projectile),
so no shot is made on either side - fireProjectileAtWithBlast itself and the timed setup are the
`proj_timed` test's. Compared: the SfRandf seed (one draw a shot), and for a volley the values
0xd4790 leaves in its stack frame against the port's (proj_volley_trace): both steps across, the
direction, aim - start, the row and shot corners after the loops, the last shot's start and aim.
A planted change (the spread 3.0 -> 3.1) was caught in the first rounds. Option AB_ONLY=<command
number>: only that command.

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=255, 2,000 rounds | 14 / 14 | 1,777-1,823 calls, 785-850 volleys, 1,926-2,307 shots | 0 |
| all commands, 5,000 rounds | 14 / 14 | 17-33 calls | 0 |

The mixed run also reached two AttachToBone rounds where the attached object's rotation rows
differed by 1 unit in the last place: those rows come from the general SetPosition's rebuild from
the object's angles (the port's sinf / cosf against the x87's sine, docs/port-architecture.md),
so the test now compares them within 2 units in the last place and the position row exactly.
Play-through (PC, 14 levels): FireProjectileFromObject no longer among the unported commands
(1,510 calls on 00ISUL1, 17TOP1, 20YARD1); every level runs to the end as before.

## FireProjectile, SetProjectileVelocity, PlayerBowCharged (2026-12-01, actor_bindings.c, actor.c, oracle actor_bindings)

Commands 168, 169 and 323 added to `actor_bindings`, and every object's launch velocity (+0x394)
and the bow's charge byte (0x43b1d0) drawn and compared each round. FireProjectile: a shooter
(one of the six characters 7 times in 8) with a real enemy record, a launch point (a prop's own
enemy record or -1 when it is a prop), the type -1 or 0-0x1b; the shooter's +0x355 now and then;
the objects' collision box heights (+0x170 bounding info, +0x268 / +0x278); now and then a warg
(enemy 0x5e) target. Both projectile pools full (as for FireProjectileFromObject), the stand-in
figures' animation set bone-less on the Xbox side (the port's bone hook is not set here either).
Compared besides the usual fields (the arrows +0x304, the messages: 0x1d to the target): the
velocity and the aim 0x83a10 leaves in its frame. Left out: a trigger as the shooter's target
(the port's triggers have no collision box; a brain never targets one in the game). A planted
change (1.5 below the box's top for 1) was caught.

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=168, 2,000 rounds | 14 / 14 | 440-511 calls compared (355-418 straight shots, 41-62 aimed) | 0 |
| all commands, 5,000 rounds | 14 / 14 | 2-9 calls | 0 |

Play-through (PC, 14 levels): FireProjectile no longer among the unported commands; every level
runs to the end.

## OverrideCharStats (2026-12-01, actor_bindings.c, oracle actor_bindings)

Command 234 added to `actor_bindings` (any of the stand-in objects, a real enemy record 7 times in 8,
each argument now and then below 0 or out of its range), and the six actor fields it writes are
now compared (and drawn) for every command: Xbox +0x318 / +0x31c / +0x348 / +0x34c / +0x368 /
+0x36c (range_far, dist_engage, lose_dist, follow_near, react_delay, engage_cost) - which also
confirms those offsets. A planted change (4.5 -> 4.0) was caught.

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=234, 2,000 rounds | 14 / 14 | 2,000 | 0 |
| all 185 commands, 5,000 rounds | 14 / 14 | 5,000 | 0 |

Found in the test on the way: the recompiled exe has its own wrapper of 0xa9e80 (its co-op
mode) that reads ECX + 0x300 when ECX looks like an address; a script command takes nothing in
ECX, so whatever an earlier call left there (a name hash) crashed the mixed runs. The test now
clears ECX before each Xbox command. New debugging option AB_SKIP=<command number>.

## Alarm (2026-12-01, actor_bindings.c, oracle actor_bindings)

Command 201 added to `actor_bindings` (a character with a brain, a radius 0-200, now and then
-5-5); the body's peripheral angle and cosine (+0x358 / +0x364) now compared and drawn for every
command, as the brain inputs, last seen positions, +0xa0 and the queued messages already were. A
planted change (input 9 for 8) was caught.

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=201, 2,000 rounds | 14 / 14 | 2,000 | 0 |
| all 186 commands, 5,000 rounds | 14 / 14 | 5,000 | 0 |

## ObjectDie, MakeReadyForRespawn (2026-12-01, actor_bindings.c, oracle actor_bindings)

Commands 60 and 158 added to `actor_bindings`; +0x500 and +0x3b8 now compared and drawn for every
command, and the Helm's Deep meter (0x4a79b8) drawn each round and compared (the port's through a
stand-in meter on damage_hooks). A planted change (the meter down by 2) was caught.

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=60, 1,500 rounds | 14 / 14 | 1,500 | 0 |
| AB_ONLY=158, 1,500 rounds | 14 / 14 | 1,500 | 0 |
| all 188 commands, 5,000 rounds | 14 / 14 | 5,000 | 0 |

## RandomPositionFromBox (2026-12-01, actor_bindings.c, oracle actor_bindings)

Command 248 added to `actor_bindings` (nine numbers); the test now allows nine arguments (it
stopped at eight), sets SfRandf's seed the same on both sides every round and compares it after
every command. The three answers are compared as all results are. The Xbox's answers showed that
the box's turn never moves the point (see RECON.md); the port follows.

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=248, 2,000 rounds | 14 / 14 | 2,000 calls, 6,000 numbers | 0 |
| all 189 commands, 5,000 rounds | 14 / 14 | 5,000 | 0 |

## AnimGetVelocity, FaceStep, SetInstancedCharactersEnabled (2026-12-02, actor_bindings.c, oracle actor_bindings)

Commands 134, 229, 441 added to `actor_bindings`; the last position (+0x140) and the three turn
angles (+0xe0) are now drawn and compared for every object but the triggers, and 0x43ab70 drawn and
compared each round. A planted change (FaceStep turning the other way) was caught.

The test needed three fixes on the way, none in the port: (1) the new fields are left out on the
triggers (a trigger keeps other data at +0x140 on the Xbox: drawing there crashed OnShieldBroken);
(2) the stand-in figure's animation set pointer is reset every round (AttachToBone / FireProjectile
leave it at their made-up sets); (3) the guest page at 0 is cleared before every Xbox command - the
projectile commands' full-pool calls write into it through their 0 request, and later commands
read through NULL (an object without a controller: CActor::endShieldFlame -> 0x86bc0). With the
turn angles now random, AttachToBone's matrix check compares the rotation rows within 1e-6 (the
general SetPosition's sinf / cosf against the x87's sine).

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=134 / 229 / 441, 1,500 rounds each | 14 / 14 | 1,500 | 0 |
| all 192 commands, 5,000 rounds | 14 / 14 | 5,000 | 0 |

## AvoidLeader (2026-12-02, actor_bindings.c, oracle actor_bindings)

Command 125 added to `actor_bindings` (a character with a brain, the direction 1 / 4 / 8 / 16). A
planted change (60 -> 61) was caught.

| run | levels | per level | different |
|---|---|---|---|
| AB_ONLY=125, 2,000 rounds | 14 / 14 | 2,000 | 0 |
| all 193 commands, 5,000 rounds | 14 / 14 | 5,000 | 0 |

## The levels end (2026-12-02, level.c, bard_game.c, boxes.c; tests/playthrough.c)

What was wrong and what it needed: RECON.md "The levels end by themselves".

### Play-through (PC, tests/playthrough.c)

New options: `-finish`, `-from M`, `-events`, `-blind`; a hang now prints where the program is. The hero
finds his way now (the level's path rooms and their cells), goes through the trigger lines from the side that
counts, fights what is close, breaks what is in the way. The test does the part of the drawing the game
needs: the characters on screen are posed, so weapons and hit boxes move (char_follow.c, the same code as the
game program). Three defeats in a level: the third start is skipped instead of stopping the run.

| run | result |
|---|---|
| `-finish -level-frames 9000` | **14 of 14 levels end by their scripts, 0 SKIP**. 40 s into a level (and once no cut scene plays) the test sends OnTrigger(1) to the object the win's last step sets off (the boss's death, the last line crossed: `finish_object`); from there the level ends itself: closing cinematic, end object, EndMission, results (21ORTH1: status 6, straight on to 21ORTH2). 00ISUL1 and 21ORTH2 need nothing |
| default hero, `-level-frames 54000` (30 min a level), hero and companions invulnerable | 6 of 14 end by their scripts with nothing set off: **won** 00ISUL1 (3.2 min), 17TOP1 (8.3 min), 21ORTH2 (0.6 min); **lost** 13AMON1 (8.5 min: the level's own time limit to reach Frodo), 18HOLE1 (about 20 min: the gate broken), 20YARD1 (about 20 min: the barricade broken). The other 8 are ended by the test. Weathertop needs the torch lit again at the fire after ten swings, which the scripted hero does not do. For the rest it is NOT known whether only the scripted hero fails or the port still lacks something: 02GATE2 stays by (-118, -129), 14FANG2 by (-4, -322), 16ROHAN1 by (128, -69), 16ROHAN2 at the door propObj_Gandalf_ (-156, -125) with Gandalf standing 7 away, 21ORTH1 waits for one last enemy he cannot reach |
| the game program (lotr.exe, window hidden, `auto levels 1 level 0`) | the prologue ends by itself after 189.6 s, status 1, on to the results |

Before: 14 of 14 SKIP, also with 10 minutes a level.

The last step of each win is the test's knowledge, not the game's: `-finish` proves what comes after it, not
that a player can get there. Not played through by a person; not run on a Vita or in Vita3K.

### Oracle (recomp/build-oracle-levelend, 14 Xbox levels)

| test | what is new | result |
|---|---|---|
| camera | activateBardCamera 0x69760 (about 600 a level) and deactivateBardCamera 0x68d90 (about 600) among the 20,000 random operations: the whole camera, its modules, transition, stack | 14 / 14, 0 different |
| actor_update (TT_NO_ANIMCARRY=1, 1,500 rounds) | CActor held by a cinematic 0x813f0 / let go 0x81440 between frames: brain flags, +0x464, attached objects, anim state and inputs, the random numbers drawn, the turn, the figure's facing, the heading request and its point | 13 / 13 (21orth2 has no path map), 30,000 frames each, about 65,000 held / let go in all: 0 different |
| anim_boxes (new) | the hit boxes' matrices 0x28c30 and their inverses 0x27a30 for every animation set with boxes, random skinning matrices and characters | 14 / 14, 165,000 boxes, every word equal: 0 different |
| actor_bindings | Normalize (439) | 14 / 14, 2,000 calls of 194 commands each: 0 different |
| bard_play, bard_query, hud_tick, weapon2world, camera_special, player_update, facez, triggers, trigger_obj | unchanged tests, run again | 14 / 14 each, 0 different |

Not compared with the Xbox: bard_game.c's small walks over the object lists (0xc6b90, 0xc6c50, the switching
off / on in 0x1b740 / 0x199c0), cinematicPlay's arguments, level_mark_on_screen (see RECON.md: the doorways),
the order of the calls in ClGameModePlay::enter (read off 0x7cad0). `anim_figure` hangs on 02gate2 - it did so
before this work too (build-oracle-lvchange).

## The levels can be won by playing (2026-12-02)

What was missing: RECON.md, the entry of the same name. What the section above says about real hits held for
enemies and props; the hero's own sword only hits what is in front of him since this work (anim_ctl_draw_matrix).

### Play-through (tests/playthrough.c, PC), `-from M -levels 1 -level-frames 90000 -strong 5`

`-strong 5`: what the hero's blow takes is taken 5 times (the scripted hero fights far slower than a person); the hero
and his companions cannot die. Nothing else is helped: the level has to be crossed, fought and ended by its own
scripts. The test player knows a few levels' rules, read from their scripts: the gate / barricade is guarded, ladders
are kicked down, and the Watcher's arms are blocked, hit while stunned, and he is shot when he comes up.

| level | ended by its scripts | after |
|---|---|---|
| 00ISUL1 | won | 3.2 min |
| 01WEAT1 | won | 1.6 min |
| 02GATE2 | won (the Watcher) | 10.4 min |
| 04BALIN1 | won (both trolls) | 3.2 min |
| 13AMON1 | won (Lurtz) | 14.3 min |
| 14FANG2 | won | 7.6 min |
| 16ROHAN1 | won (the last cart) | 14.4 min |
| 16ROHAN3 | won (Sharku) | 5.7 min |
| 21ORTH1 | won (all the floors, then 21ORTH2) | 9.9 min |
| 21ORTH2 | won | 0.6 min |
| 16ROHAN2 | lost: eight villagers dead before the hero got there | 12.1 min |
| 17TOP1 | lost: more than 11 orcs on the wall for 20 s (the meter equals the orcs counted up there at every sample) | 1.5 - 8 min |
| 18HOLE1 | lost: the gate broken (60,000 points, 100 a blow and the bombs) | 9 - 11 min |
| 20YARD1 | lost: the barricade broken (120,000 points) | 13 - 25 min |

The last four have not been won by the scripted player; their winning ends run (`-finish`: 14 of 14 levels end by
their scripts, 0 SKIP, the same build). Not played by a person, not run on a Vita or in Vita3K; the speed there with
the new work is not measured.

### Oracle (recomp/build-oracle-levelend, 14 Xbox levels, 0 different)

| test | what is new |
|---|---|
| anim_ctl (TT_NO_ANIMCARRY=1) | the draw matrix 0x25e10 + 0x26c20, also on a parent: about 14,000, largest relative difference 9.4e-6 |
| actor_bindings (12,000 calls) | 38 of the new commands; GetNextBossPosition within 1e-6 (the x87's sine and cosine). It found three mistakes: what GetNextBossPosition hands back, AddTargetWeightingSet's second argument, GetProjection's 6.0 |
| pathmap | the distance from any room to any other over the level's routes (0x81820) |
| anim_boxes, camera, actor_update, weapon2world, triggers, trigger_obj, hud_tick, targeting, encounter, player_update, facez, bard_play, crowds, proj_hits, proj_update, item_bindings, pickups | unchanged tests, run again |

Not compared with the Xbox: game_links.c (the connections; the hit sparks and blood, the shield set alight, particles
on bones are written from the decompiled code), AreaActivate, KillAllEnemies, DeactivateAllEnemies, PlayAnimation,
FallOffLadder, FireProjectileWithActor, Ressurect, the gibs pool, the mixer's headroom (MIX_HEADROOM 0.5: a judgement;
without it the sum of the voices clipped 1-2 % of the time). PC and Vita builds: no warnings.

## Linked attacks, and 12 levels won (2026-12-02)

Oracle `linked` (new; 20,000 rounds on each of 13 Xbox levels, 21orth2 has no path map; two actors placed, turned and put into animations
at random, some over a path room's grid): may the pair start (0x26d20) and playing it (0x27600): 0 different, 1,600 to
3,600 pairs a level started and played. Not compared: linked_start (0x81330) and PlayLinkedAnimation, read off the
code. In play (PC): Sharku's pounce takes the hero 58 times in one fight, and the level is still won; a warrior and an
orc in 20YARD1.
Run again on 14 levels, 0 different: actor_bindings (12,000 calls), anim_ctl, anim_state, player_update; on the 13
with a path map: actor_update.

Play-through, the same build (`-strong 5` unless said; invulnerable hero, as in the section above):

| level | ended by its scripts | after |
|---|---|---|
| 00ISUL1 / 01WEAT1 / 02GATE2 / 04BALIN1 | won | 3.2 / 1.6 / 10.4 / 3.2 min |
| 13AMON1 / 14FANG2 / 16ROHAN1 / 16ROHAN3 | won | 14.3 / 7.6 / 15.5 / 12.3 min |
| 21ORTH1 / 21ORTH2 | won | 9.9 / 0.6 min |
| 20YARD1 | won with `-way 1`; lost with `-way 0` (the barricade) and with `-strong 20` | 28.8 min |
| 18HOLE1 | won with `-strong 20` (the three catapults broken); lost with 1 - 10: the gate falls first | 10.5 min |
| 16ROHAN2 | not won: eight villagers dead, or the test player does not find its way on | 2.7 - 28 min |
| 17TOP1 | not won: the wall has to be held for about 7 min; lost after | 1.9 - 5.6 min |

`-finish`: 14 of 14 levels end by their scripts, 0 SKIP (after master 410925a was merged in; the table's runs are from
just before that merge, which touches drawing only). PC and Vita builds: no warnings. Not run on a Vita or in Vita3K.

## All 14 levels won (2026-12-02, tests/playthrough.c)

The last two losses were the test player's, not the game's: nothing in the game's code changed for them.

`build/pc/playthrough.exe disc/xbox <empty folder> -from M -levels 1 -level-frames 90000 -strong 5`, with
`-way 3` for 16ROHAN2 (M 6), `-way 1` for 20YARD1 (M 11), `-strong 20` for 18HOLE1 (M 10): 14 of 14 end by
their scripts (status 1; 21ORTH1 status 6, straight on to the last level).

- **17TOP1** (8.3 min). Lost when 11 orcs are on the wall for 20 s. The elves and companions do fight
  (`-fight` prints it); what decides is kicking the ladders down early. Of 70 ways of fighting tried one
  won; the test player now fights that way there. At normal strength the longest run was 7.6 min.
- **16ROHAN2** (5.9 min). Two things a player must do and the test player did not:
  - the burning house: 10 s after the beam falls three villagers catch fire (BurstIntoFlames; 20 points a
    second, they have 100). Breaking the fence and `bar_propObj19` in time puts the fire out: done in 4 s
    in all 10 runs tried. Not done, it costs three of the eight deaths that lose the level;
  - the old man in the last courtyard (`VM1`, a point lost every half second) is freed by breaking
    `cine_roof`, which lies *under* the hero: only the blows that go down reach it. Freeing him is also the
    tenth count `bard_trigCapacitorObj` needs beside the nine enemies.
  It is the one way of ten tried (`-strong` 5 / 20, `-way` 0-4) that wins; the others lose villagers on the
  way, or the test player does not find its way on.
- **How much of it is luck.** With `-seed N` (other random numbers from the level's start) the same settings
  win 13AMON1 9 times of 12, 18HOLE1 10 of 30, 16ROHAN2 5 of 30, 17TOP1 2 of 30, 20YARD1 1 of 30. So the 14 wins
  show that every level can be won to its end, not that the test player is good at them - and one changed
  random number turns a win into a loss: compare versions over many seeds, not by one run.
- `villagerObj10` (16ROHAN2) falls out of the world from its start: placed at street height (z 9) under the
  raised ground, and no script or trigger names it. Left as it is.
- **The three script errors** "illegal operands (addition)": `TrollYardAnimMachine.OnAnimStateEnter`,
  HITBYARROW, in 21ORTH1 (2) and 20YARD1 (1): `self.damage = self.damage + hit`, and nothing in the level
  ever sets `damage`. The original's own mistake, harmless, left. The message now names the object and the
  handler (scriptobj.c).

## Sound: recordings, echo, loudness (2026-12-02)

What was found: RECON.md, the entry of the same date.

Oracle (recomp/build-oracle-sound, 14 Xbox levels, 0 different):

| test | what is new |
|---|---|
| sound (60,000 rounds) | SetDfx [111] among the script commands (index, level, the level used at any master volume); the ten presets' 120 values as read from Default.xbe against the Xbox's memory; the five levels DirectSound was given last (mix bins 0, 1, 4, 5 and 10, the echo) after about 1,500 steps a level. A planted mistake (the louder instead of the quieter front level) is found |
| snd_objects (5,000) | unchanged, run again |

Self-checks: `music_check <Default.xbe>` (30 checks; new: plays asked for before the bank is there keep their handles, cross over, and
do not start when stopped meanwhile); `echo_check <Default.xbe>` (new): the echo against each preset's numbers - after a second of low noise it is within
1.6 dB of the preset's strength, dies away within 4 % of its time, starts at its delay, the same on both sides; the three padded rooms (-4000 at 5 kHz and less)
are 9 to 20 dB quieter than the plain numbers, because the one-step filter that takes the highs takes those lows too.

Play-through with the real sound: `playthrough ... -sound -` (or a WAV file) mixes 1600 samples a frame and prints per level how loud it was.

| run | before | after |
|---|---|---|
| 14 levels, `-level-frames 5400 -strong 5` (3 min each): ten-second stretches that reached the limit | 48 of 229 (the prologue 18 of 18, with its wrong recording) | 0 |
| the same: clipped samples, the worst levels | 00ISUL1 0.0069 %, 16ROHAN1 0.0075 %, 21ORTH1 0.0011 % | 0 in all 14 |
| `-from 6 -levels 6 -level-frames 9000 -strong 5` (the Rohan fights): stretches at the limit | 12 of 148 | 0 |
| the same: clipped samples, 16ROHAN1 | 0.0045 % | 0 (0.0031 % would have been; the limiter at 0.75 at the lowest, 2.5 dB) |
| streams that did not start | 44 names in 12 levels | 9 names, none of them on the disc (RECON.md) |
| script commands not ported | SetDfx in 13 levels | not listed any more |

Not compared with the Xbox: which recording a name gives (read from XACT's code and the files; every sound of the 15 banks points at a wave that
exists), the echo's sound itself, the limiter, sound_reset (0xc4010). Run on the real Vita: docs/vita-testing.md, "The sound".
Vita3K: the game program through three levels (muted), no warning about a stream, mixing 1.8 - 6.1 % of a core there.

## Looks: trails, arrows in bodies, gradual burning, marks, rain, floor (2026-12-02, tests/oracle/look_tests.h)

Oracle build recomp/build-oracle-looks (window=0), run with TT_NO_ANIMCARRY=1, each test on the 14 Xbox levels.

| test | per level | what is compared | result |
|---|---|---|---|
| trails | 50,000 calls: 31,000 swings (0x24500), 12,500 shots (0x247f0), 6,200 ticks (0x24120) of 20 weapons and 13 trails | after every call all 13 trails whole (colours, samples, clocks, flags, owner); 20,600 points of the curve (0x24200) to 1 / 100,000 | 0 different on 14 / 14 (the curve: worst 3e-7) |
| proj_stick | each animation set with hit boxes x 2,000 shots at random poses (141,000 that hit in all) | 0xd7790: the box, where, which way, the place on the bone (16 words), lifetime, parent, the controller's list, SfRandf's seed; modes body / shield / charged, every projectile type, full lists | 0 different on 14 / 14; 180 of 1.6 million matrix words differ, by at most 1.5e-5 (the sine / cosine's last bit), 727 hit points by one step of the last digit |
| gradual_burn | each animation set x 200 characters x 12 steps | 0x81e50 / 0x81eb0 / 0x82180: burning, how many burn and can, all alight, flames asked for, service requests | 0 different on 14 / 14 (only 01weat1 has a set with bones to burn: 473 begun, 637 flames) |
| look_cmds | 20,000 script calls (326-329, 379, 447, 476, wrong types and too few arguments now and then) and 5,000 ticks of the marks | results, the rain's five words, the trails' switch, the floor's two, every mark | 0 different on 14 / 14 |

Not compared: the strip of vertices (0x24e10 fills the vertex buffer inside a D3D call; its colours and curve are
ported from the disassembly), drawing.

Play-through (`playthrough disc/xbox <empty folder> -level-frames 3600 -strong 5`): 14 of 14 levels, no script errors;
gone from the "not ported" lists: the four SetRain*Factor, WeaponTrailEnable, EnableGradualBurn, EndGradualBurn,
SetReflectionParams, SetDecal. Left there: SetDfx, PadVibrate, PlayerStart / StopSpecialRumble.

Can the levels still be won? Arrows in bodies change the fights' course, so each level was played on its own with this
build and with master dbc1d5f (`-from M -levels 1 -strong 5 -level-frames 54000`): mission files 0, 1, 2, 3, 5, 7, 8 and 12
are won by both (16ROHAN3 in 9.5 instead of 12.3 min, 02GATE2 in 11.7 instead of 10.4). 13AMON1 is a matter of luck for
the scripted hero (its lose scene CinLose comes when he dawdles): with `-strong` 4 to 10 this build wins 5 of 7, master 5 of 7.

Older oracle tests re-run on 02gate2 and 20yard1, 0 different: weapon2world, w2w_binding, proj_flight, proj_update, proj_hits,
weather, actor_dmg, actor_die, actor_struck, pfx, pfxmgr, props, fx_services, anim_boxes, blast. dmg_services shows 590
different (HelmsDeepDamage's meter) - it did before this work too (the level-end build gives the same 590).

Pictures: `lotr disc -auto -novideo -mute -level-seconds 60 -shots <folder>` now also saves, once a level, a moment with
a trail (`_trail`, `_trail2`, `_trail3`), arrows in bodies (`_stuck`, `_stuck3`), marks (`_decal`, `_decal4`), a burning
character (`_burning`, `_burning2`) and the shiny floor (`_mirror`, `_mirror3`). The scripted hero hardly wounds a
Ringwraith in a minute, so the burning picture was checked with their health set to a third by hand.

After merging master cb68e1d (characters on other cores): trails, proj_stick, gradual_burn, look_cmds, weapon2world,
proj_update, proj_hits, pfxmgr and scene on 01weat1 and 18hole1, 0 different; the game on the PC 14 of 14 levels
(40 s each); in Vita3K `-Game "auto novideo level-seconds 20"` 14 of 14 levels, ALL DONE (haze off). Not on a real Vita.
LightGlowEffect's command itself is not compared with the Xbox (its request is: fx_services); in the pictures the haze
shows no faults, its wobble cannot be judged from a still.

Shimmer (the same day): look_cmds has ToggleShimmer [249] too, 0 different on 14 / 14. The PC 14 of 14 levels (20 s), Vita3K
14 of 14. The cut-scene itself is not reached by the automatic runs: the picture was checked with the switch set on Frodo by
hand. His shader is compiled when the level loads (only levels whose Frodo record names the picture: 01WEAT1, 02GATE2, 04BALIN1).

## The whole display, the tutorial and the menus' sound (2026-12-02)

The tester saw what no test had: no tutorial, silent menus. ClHud (src/game/hud) was compared with the Xbox and 0
different, but nothing drew it: only the health bar was drawn, from a copy of its own. Now connected:

- the level's display pictures by asset name (`hud_textures_from`, never called before), every element's records
  drawn (level_view.c `hud_records`, 0xCF450), the player's target for the tutorial (ClPlayer 0x98860 / 0x98890) and the
  string table. To be seen in pictures: the tutorial ("Defend" and its button), experience bar, level up, arrow count,
  Frodo's portrait and health. Not looked at yet: the boss bars, the 17TOP1 meter, the villagers, the orcs' count.
- on the Vita the tutorial's three button pictures come from the PS2's 00ISUL1.BFA (PC: LOTR_PS_BUTTONS=1).
- the menus' sound: the INTRFACE banks and INTBASE1 / INTSCORE / INTUPGRD / INTCRED by screen (0xc32f0 .. 0xc3460), the
  screens' effects, the two volume sliders. Checked in a recording of the mixer (SDL_AUDIODRIVER=disk): not silent.
- The experience bar is kept to its length: the prologue's hero has 100000 points at level 0 until his first kill.
- Seven levels of the play-through end at the same frame as before. Not run on a real Vita yet.

The looks branch on the real Vita before this (5ac9540, auto novideo level-seconds 90): 14 of 14 levels, ALL DONE, averages
47.6 (18HOLE1) to 58.4 frames a second, 17TOP1 52.7, 20YARD1 52.0.

`python tools/hook_list.py` lists what is still empty; still to be done of it: subtitles (bard, film), the help line
(fe_hooks.help), the fading of characters (tints are looks only).

## A normal start on the real Vita: films, the main menu on the whole screen (2026-12-03)

- **No film had ever played on the real Vita** (Vita3K played them): opened and closed in half a second. Two causes.
  play_film gave up after 30 frames without a picture; a real Vita needs longer (movie_vita.c now waits up to 8 s, and 0.3 s
  after the last picture). And the decoder needs physically contiguous memory of its own: vitaGL had taken all of it (26 MB,
  none used). In plain main memory the player starts and stops at 66 ms, in pieces of vitaGL's pools (CDRAM or contiguous)
  it stops before the first picture. vitaGL is now started without a contiguous pool (vglInitWithCustomThreshold). The
  player says what it does in the log ("movie: player event": 3 playing, 5 loading, 1 stopped).
- The story's films have their picture in lines 66 to 411 of 480: enlarged to the screen's width, the bars are gone. Logos,
  interviews and the other extras fill the 4:3 frame and stay as they are (measured over 40 pictures of each film).
- The main menu, 640 x 480 on the disc, evenly enlarged by 1.15 with its effects (fe_gl.c mm_begin): the strips at the sides
  are its own edges mirrored. The help button is left out (its page is not ported).
- Seen on the real Vita: legal page, logos, title, menu, difficulty, the opening film, the prologue with the tutorial.
- The other pages (results, shop, map, options, load, save) are 448 lines high on the disc: enlarged to the screen's height,
  the sides filled with the page's mirrored edge, getting darker (`view_begin`, `hud_gl_fill_sides`). The results and the
  shop, with a face at their left edge, stand at the left and go on at the right only. Seen with `fe_view --screen N`.
- SELECT in a level switches the frames-per-second number (FPS.CFG in the save folder).

## What the game had and nobody drew (2026-12-03)

Reported: "a lot of effects missing", no ladders at Helm's Deep, Aragorn's arm odd at the door. Found by going through what each
object's AddToDisplayList draws on the Xbox and what level_view.c draws:

- **The cinematics' own things** (bard_game.c h_create_actor / h_create_prop; Xbox 0x1a2a0, 0x1ae00, 0x1b2b0, 0x199c0): the
  hooks were empty. In the 14 Aragorn levels the cinematics make 528 characters, put 1,094 things into hands and place 120
  objects (the gate of 18HOLE1 among them). A level record is written with the cinematic's assets and given to CreateActor /
  CreateProp; types 0x19 and 0x1a, off and out of the lists when the cinematic ends (their memory stays until the level's
  end). Effects held in a hand go with it. While a cinematic holds someone only what it gave him shows (0x905d0's first test).
- Their lights, the motion blur (blur_gl.c, never called before) and the subtitles (option; also `subtitles` in game.txt).
- **Pickups** (createPickup 0xf4380, record type 0x0e, skipped before): the pool the dead drop from, what each type looks
  like, the four placed ones. Before, nothing was ever dropped: no health, no arrows. They now also time out (Update).
- **Props that are not whole** (0x905d0): the damaged stage's model and texture, the pieces flying, the animation.
- **Siege ladders** (0x925b0), pickups' models (0x8f750).
- Shadows no longer fall on the characters (hard facets: the arm "in shards"; a stencil bit for what is spared). Whether the
  Xbox spares them was not checked.

Checked: pictures of the openings of 01WEAT1, 04BALIN1, 13AMON1, 16ROHAN1, 2, 3, 17TOP1, 18HOLE1, 20YARD1 (LOTR_SHOT_EVERY=N:
a picture every N frames); the play-through through all 14 levels without a crash, the fights' course is another one (13AMON1,
02GATE2 and others won, 16ROHAN2, 17TOP1, 18HOLE1 and 20YARD1 lost with the settings that won before: see "How much of it is
luck"). No oracle test compares these parts with the Xbox yet. Not run on a real Vita.

The real Vita before this (films, menus, 2026-12-03): 14 levels with their films, 30 s each, ALL DONE.

## The missing things, and the original as the judge (2026-12-03)

- **Pictures of the original**: `tools/original/run.sh` runs the recompiled Xbox program without showing a window, drives its
  pad from a script, saves pictures, and can go straight to any level. Every fault in the next list was found with it in an
  hour, after weeks of comparing functions. Look there first when something is in doubt.
- **What was wrong against those pictures**:
  - Characters were always in full light. The original multiplies the sun, the ambient light and the shine by the colour of
    the ground under them (`src/platform/ground_light.c`: the collision triangles' corner colours or the level's light maps,
    0.2 to 1, followed a fifth a step). Compared in 00ISUL1 and 01WEAT1; 17TOP1 and 18HOLE1 only by the same rule.
  - **No fire, torch or explosion gave any light**: `pfxdraw_gl_hook_lights` was called by the test programs only.
  - Red and blue were swapped in every coloured text and bar (`shown_colour`, hud_gl.c): the health bar is yellow-green, the
    chosen line yellow, the ratings gold-green, silver, bronze and red, the power gauge blue. Rectangles are A, R, G, B.
  - DXT1 textures with holes were drawn solid (Fangorn's moss: black panels; `xbtex_has_holes`). The cut-outs' alpha test is
    "above 0", without blending (0x471F0), not "above a half".
  - The HUD's round pieces are 24 units right of and below their record (Frodo's ring in 13AMON1).
  - The shop's hero: across, the cast is x / aspect x 2 (`fe3d_screen_point`); he stays at his place during the moves.
- **New**:
  - the game's own pause, death and help dialogs; characters that fade (SetAlpha); the lines spoken in play
    (asset 0xF, `vo_*` in level_view.c) and in films (0xA before a level, 0xB after it, 0x14-0x1B of UI/mainmenu the extras)
  - slow motion (ClClock in level.c: the cameras go by real time), the shakes of animations and shots, boulders that hurt and
    break, flocks (14FANG2, 16ROHAN3), the warg that braces, triggers in the way
  - the port's own: B (circle) skips every film, also one not seen before, and every cinematic that has taken the hero and the
    screen. Those are run through without drawing and without their effects, so that everything they do is done.
- **Fixed on the way**: the pool of dropped items kept the objects of the level before (a crash some levels later; only since
  this day's work). `pickup_manager_init` is now called as a level starts and ends. The PC version writes a CRASH line.
- **Run**: all 14 levels on the PC with and without skipping, no crash, 88 frames a second. The play-through, six seeds a
  level, 72 runs, no bad exit: 0, 1, 2, 3, 5, 7 and 8 won 6 of 6; 4 three, 6, 9 and 10 two, 11 none. Twelve seeds of
  the version before against this one (won): level 4 9 / 7, 6 1 / 2, 9 0 / 3, 10 2 / 5, 11 0 / 0. These runs are from before
  the last drawing changes, which they do not use.
- **Not checked**: anything of this on the Vita (speed above all: blended cut-outs, the fires' lights on the scenery, fuller
  cut-scenes). Film subtitles were seen over an empty picture only: the PC plays no films. Not connected still: the water's
  ripples, the light of the ground on props, rumble (a Vita has none).

## The Ents, the lines in the sky, the explosions (2026-12-03)

Compared with pictures of the original (14FANG2's opening and first steps). PC only so far: the Vita was not reachable.

- **The cut-scenes' zoom** was never applied (`fov_want` -> `fov`, 0xe3060): every one was drawn at 45 degrees; 14FANG2's opening is at 25.
- **Arms and bows**: a rotation key's top bit turns the whole quaternion round, not only w (`rot_key`): 2,532 of 4,802 movements
  had joints in wrong places. The arrow on Aragorn's string was one of them.
- **Both sides of everything are drawn**: the batches' bit 2 ("two-sided") only matters with GRAPHICS/Backface cull (0x407DB8) on, and
  nothing turns it on. Half of Fangorn's hanging moss was missing.
- **Each level texture has its own filter** (header +0x10, +0x14; `gfx_gl_texture_filter`). Leaves mostly say "nearest, no mip levels":
  smoothed ones have half see-through edges, and with blending the white sky stood round every leaf.
- **Characters with holes in their texture** (Treebeard 7 %, the elves 9 %): alpha test above 0, as for the level.
- **Shadows in the fog** (0x30000): only what the fog leaves is darkened. What is drawn solid writes that share into the picture's
  alpha (`fv`, fog_gl.h). Before, Treebeard's shadow was black shards on the far rocks.
- **Lines in the sky**: the sky box's pictures were tiled, so each face's edge showed a line of its other edge's colour. Clamped now
  (`sky_texture`); seen before and after in 16ROHAN1 and 21ORTH2.
- **Not copied**: the in-game bushes of 14FANG2 are solid in our copy of the original. It makes mip levels of its own
  (nv2a_d3d11.inc) for a texture that has only one; the Xbox does not.
- **Big explosions**: their particles cover up to 84 times the screen's pixels (18HOLE1), 64 in 16ROHAN2, 45 in 04BALIN1. Tried and taken
  out again: (1) the big ones in a picture of a quarter of the width and height, laid over the screen with a look at the depth. On the
  PC 39 -> 90 frames a second, but on the Vita SLOWER (18HOLE1's opening 37 instead of 45: the screen's drawing has to be cut in two,
  its depth kept) and with little squares in it, and the tester liked the old blasts better; (2) half precision in the shader
  (44.3 instead of 44.1). Cutting off the pictures' empty corners would save 8 %. So: as they were, about 26 in the worst second.
- **Cut-scenes at 14 frames a second on the Vita**: the motion blur copied the screen with the processor (80 ms). The Vita now uses
  the picture shown last as it is (`blur_gl.c`). Measured on the Vita: 50 to 60 frames a second on average in all 14 levels.

Checked: all 14 levels on the PC, 20 s each, ALL DONE, no GL error.

### What the tester saw while playing (2026-12-03, later)

- **Arrows could not be picked up**: `actor_set_enemy_db_id` set the arrows (+0x304) but not their most (+0x306), so a refill cut them
  to 0 (and with 0 the bow is not raised: "Legolas's bow does not show"). Checked in the program: 5 -> 25 -> 60 of 60.
- **The hero jumped back by himself**: Black, on the Vita the rear touch pad's right half, is the jump back (tried button by button in
  02GATE2). Now d-pad down; the rear pad is off. The stick is full from 0.85 on: the game only runs from 0.9.
- **Xbox buttons** on the results, the options, load / save, the galleries and the help window: the PS2's now (`put_round_buttons`).
- **The choice of the hero**: Aragorn's white eyes (the shine's view direction was z, not y); the others faded (0.35); the map from nearby
  behind them (three pictures by place, 0x77DF4); the labels centred.
- **The lake before Moria**: drawn after the characters, so it hides what is in it (0x522E0); the original's ripple steps and drop size
  (2 units, not 30); who is in it mirrored, half as strong; no sky in it. Compared with the original at the same place
  (`tools/original/hold.py` holds its hero anywhere).

Checked: all 14 levels on the PC, 20 s each, ALL DONE. Not on the Vita yet. Not compared: Legolas's bow on his back.
- **The right stick is the camera** (asked for; the port's own: `look_round`, level.c). The game's camera goes on untouched, `level_shown`
  is it turned round the hero. Tried with LOTR_STICKS in 02GATE2, 04BALIN1, 14FANG2, 16ROHAN1, 17TOP1, 18HOLE1 on the PC.
- **The camera's walls** (the tester went through them): the game's collision has barriers only where one walks. `world_gl_reach` tests what
  is drawn (five lines from the hero to round the camera; cut-outs do not count), the old test stays for barriers without a picture, and
  the camera stays above the lake. Tried in 01WEAT1, 02GATE2, 04BALIN1, 13AMON1, 17TOP1, 18HOLE1, 20YARD1, 21ORTH1 on the PC; on
  the Vita in 04BALIN1 (58 to 60). One of these runs ended at once in the graphics driver, before any level; three more of the same did not.
- **The first page of the shop is owned from the start**: so it is on the Xbox (0x9cb90; cost 0 in its table). Not a fault.
- **The Vita, 2026-12-03 evening**: all 14 levels by itself, 28 s each, ALL DONE. Average / slowest second: 00ISUL1 59 / 57, 01WEAT1 60 / 59,
  02GATE2 60 / 59, 04BALIN1 54 / 39, 13AMON1 52 / 31, 14FANG2 60 / 58, 16ROHAN2 57 / 29, 16ROHAN1 57 / 38, 16ROHAN3 59 / 49, 17TOP1 57 / 44,
  18HOLE1 52 / 25, 20YARD1 52 / 38, 21ORTH1 59 / 51, 21ORTH2 59 / 50. The lake seen there: 60; its ripples were bowls until a drop no longer
  added up (`world_gl_water_ripple`).
- **Seen on the Vita after that**: the opening of 14FANG2, Aragorn's pose with the bow, a film's subtitles, the menus' Help with Square, the
  choice of the hero, the lake. Not seen there: Treebeard close up.
- **"Level / number" over "Help"** on the choice of the hero: the labels are 24 higher on a wide screen (`hero_labels`, fe_gl.c). Seen in a
  picture on the PC; that build is on the Vita, the page not looked at there.

## Missing looks: the levels' own effects, the shade, the light on props (2026-12-03, late)

Found by holding the original's hero where the port's stands (`tools/original/hold.py`) and comparing pictures.

- **The levels' own effects were never drawn**: the 442 particle objects (record type 9) the levels place - burning houses, torches, lava
  glow, falling leaves, Orthanc's fires. Two causes. level_view.c drew only the manager's list (what is made in play): now also every
  `pfx_level_of` object that is running, in a sector that is on and on the screen (`running_systems`, 0x8eb50). And `mark_one` (level.c)
  went by `Obj.coll`, which an effect does not have, so none was ever "seen": effects that run only while seen stood still, those made in
  play too. Compared in 04BALIN1, 16ROHAN2, 16ROHAN3, 17TOP1: the same fires in the same places.
- **The shade that sways over the ground** (00ISUL1, 13AMON1, 16ROHAN3; `XbBatch.shade`, `xbworld_shade_matrix`, 0x471F0, vertex shaders
  5 - 7, pixel shader 4): an alpha picture x 2, turned and moved by four sines (world header +0x64). Measured in 16ROHAN3 on open
  ground: original / port 1.03 before, 1.00 now. Not compared: where the picture is dark. Characters take its texel under them
  (the nearest; before: 0.5).
- **The ground's light on props** (determineModulationColor 0x90f60, 0x3DA80; `prop_hooks.tint`, `spawner_hooks.tint`): sun and ambient x the
  ground's colour; on a light map or in the shade all the light x its texel. Balin's pillar, Fangorn's bushes and the barrels of
  17TOP1 no longer shine in the dark; as in the original's pictures. Pickups and projectiles have none there either.
- **The shine of the heroes' weapons** (vertex shaders 58 - 60, pixel shaders 7 - 9; record +0x2c): `props_gl_gloss`, 1 to 4 weapons a level.
  Read from the code, not compared in a picture.
- **The pieces of bombers** (gibs) were there already (16ROHAN1, 18HOLE1; the note above is wrong): seen burning in pictures. They bounce
  once and sink, which is tetra_update's own doing (compared with the Xbox).
- **Heat haze on the Vita**: on now; the picture shown last wobbles (docs/renderer.md "Heat haze").

Checked: 14 levels on the PC, 25 s each, ALL DONE, no warning; no slower than before.

**The speed on the Vita** (real one, the same evening). The first try lost up to 9 frames a second (00ISUL1 59 -> 51). What each part
costs was measured with the wait for the screen off (`vglWaitVblankStart`): the ground's light from the fires, the shade and the
weapons' shine nothing; the smoke and fire nearly all, about half a millisecond for each time they cover the screen (up to 30 times
in 00ISUL1's first seconds, whose grey smoke is in the original's pictures too). Done, without a change to the picture:
- one sheet for all effect pictures (`sheet_make`): 16ROHAN2 606 draws -> 8; what is out of the picture or wholly see-through is left out;
  vertices 24 bytes and indexed; pfx_draw.c in single precision on the Vita. Particles 4.8 -> 2.5 ms there.
- the pictures cut to an eight-sided outline (`outline`): a fifth less to cover in 00ISUL1.
- the bus between the GPU and its memory was at 111 MHz all the time: 166 now (main.c). 10 to 15 % more frames where the GPU is
  the limit, in everything.
- tried and taken out: the ground's lights with a program for each number of lights and cut to their part of the screen (no gain, 2 s more
  loading).

With all that and the haze on, 14 levels by itself, 28 s each, ALL DONE. Average / slowest second (before the effects were drawn:
the list of 2026-12-03 evening above): 00ISUL1 53 / 36, 01WEAT1 60 / 59, 02GATE2 59 / 52, 04BALIN1 56 / 38, 13AMON1 53 / 38, 14FANG2 59 / 50,
16ROHAN2 53 / 39, 16ROHAN1 56 / 35, 16ROHAN3 59 / 50, 17TOP1 56 / 43, 18HOLE1 52 / 28, 20YARD1 54 / 39, 21ORTH1 60 / 58, 21ORTH2 60 / 58. Seen in
pictures there: 00ISUL1 and 16ROHAN2. Not seen there: the haze itself in a still picture (the tool reads the screen over several frames).
Those runs still had the ground's lights of the last point above in them; taken out right after (PC: 14 of 14 again, 10 s each; on the
Vita 00ISUL1, 20 s: the first picture after 8.7 s instead of 10.1).

## The cheats in the options, and the hang after them (2026-12-04)

- **The hang**: the tester opened Options from the pause (subtitles on), went back, and the Vita stood still. The options and the shop have effects of
  their own and start the one particle machine anew (`pfx_machine_init`); back in the level its asset was loaded again, but the level's systems
  still pointed into the old one and the old pool. Harmless while the levels' own effects stood still (until 83120f4); since then the next frame ran
  round a broken list for ever. Now the machine is set aside whole and taken back (`pfx_machine_put_by` / `_take_back`), and the level's
  HUD pictures are loaded again (the health bar was a piece of a menu frame). Shown on the PC with scripted buttons (`LOTR_PRESS`, main.c): the old way hung
  in 02GATE2 and 16ROHAN2, the new one goes through pause, options, back, play, upgrades, back, play in 00ISUL1, 02GATE2, 16ROHAN2, 16ROHAN3.
- **The cheats** (asked for; the port's own page): the options' "Vibration" row is "Cheats" and opens a list of the game's 13 (`cheats_row_*`,
  cheats.c; `cheats_draw`, fe_gl.c), all of them without finishing the game. The five switches stay on from level to level until the program ends; from
  the main menu or the map only they are there. Tried through the real menu in 16ROHAN2 (invulnerable, small enemies, experience), all 13 by
  LOTR_CHEATS in 16ROHAN1, the switches over a level change (04BALIN1 -> 13AMON1). frontend_check: 98, 0 failed.
- **Small enemies** was not connected: enemies, what they hold and who rides them are now drawn half as big about their feet (the figure's +0x53c: 0x2ed06,
  0x25fe0; `half_size`, level_view.c). Seen in 00ISUL1, 04BALIN1, 16ROHAN2; not compared with a picture of the original.
- player.c's `infinite_missiles` (0x43b214) is the "always devastating" switch and `always_devastating` (0x43b215) keeps the arrows: the names are the wrong way
  round, the code is the Xbox's.
- Typing the codes works as on the Xbox: L and R held in the pause, then four buttons (0x10 is the right trigger, not Black).

- **Options without its pictures the second time**: they went with the menus' when the level came back and were loaded once only (`opt_draw`, fe_gl.c).

Checked: 14 levels on the PC, 10 s each, ALL DONE. On the Vita in 16ROHAN2 with its buttons pressed over the network: pause, Options, Cheats
(invulnerable and small enemies on), back, play, Upgrades, back, play, Options again (subtitles), back, play; then Options three times over. Not run there
with this build: the other 13 levels.

## All levels beside the original (2026-12-04)

How: the hero is walked along the same way in the original (its recompilation, `tools/original`) and in the port; at each place the
original's camera (object at 0x43B164: view angle +0, looks at +0x40, stands at +0x50) is read and used in the port (`LOTR_AT`,
`LOTR_CAM`), so both pictures show the same. Every level has been compared now: 21ORTH1 only on its first floor, 21ORTH2 (one
cinematic) at eight moments. What differed and is done:
- **Health at a level's start**: the most he can have, bought upgrades counted (`gameobj_ressurect`).
- **Sky**: fogged with the rest unless the level says no (bit 17 of its fog word: 02GATE2, 17TOP1, 20YARD1; 0x3d28c).
- **Characters' light and shadows**: the sun, the fill light and the torches stay where they are in the world when he turns (`turn_uniform`,
  `shadow_gl_build`; 0x2def0). The shine is the exception: the game turns the viewing direction into his space though the normals are
  the world's (0x2d840, c19). Done as there; Aragorn's sheath in 01WEAT1 shines as in the original's picture only that way.
- **What is held gets no light from torches and fires** (0x503d0 leaves out every prop with a parent, +0x11c): `props_gl_attached`.
  Aragorn's sword in 01WEAT1 glowed yellow.
- **Torches and fires flicker** (0x22eb0, light kinds 3 and 6): every `value2` seconds a new colour (each part 0.9 to 1.1 of its own)
  and range (0.8 to 1.2), in between a straight line: `pfxdraw_gl_lights_step`. Ranges read in the running original: 4.7 to 6.3 for 5.6.
- **The shiny floor of 21ORTH1 writes depth** (0x47e10 leaves it on): without it the characters' shadows on it were mostly gone.
- **Cinematics, who holds what in which hand**: the number 0 is the left hand, 1 the right (jump tables 0x1b2a0, 0x19218); it was the other
  way round in all 1,040 orders. Saruman's staff in 21ORTH2 shows it.
- **Damaged things** (20YARD1's barricade): drawn with their whole model / texture while a stage has none of its own (`draw_prop_state`).

The original's PC version, not the port, is wrong in: the light of fires on the ground (it has no 3D textures; 21 lit nodes counted
in its memory beside the camp fire, none to be seen), snow (no point sprites), Fangorn's solid bushes. Rain is not to be seen in its
pictures; not decided.

Found besides:
- **The skill meter after loading a game** (`gcfg_construct`, 0xd29d0): how long "perfect" lasts was 0, so its chime started every
  frame on all 48 voices: the reported "metallic grinding". Found with `keep-sound` (game.txt) and the paused game's memory.
- **A lost level once more**: the symbols on the screen were the start-up menu's, every second time. The menu's pictures were loaded although
  no menu came (`level_begin_wait`: `fe_wait`). Checked: 17TOP1 lost and begun again twice, 32 pictures each time.
- Saved games carry date and time (`save_clock`).

Checked: 99 checks of the front end, 0 failed; all 14 levels on the PC, 45 s each, no script or GL error. On the Vita the same day (one run of all 14, 25 s each, ALL DONE): as
fast as before within 2 frames a second (00ISUL1 52.1 against 53.4, 18HOLE1 51.6 both, 21ORTH1 59.7 both).

## The character viewer (2026-12-04)

The PS2 disc's 98NLC, which no list of levels names, is a hall with a booth for each character, who goes through all his movements when one
comes near (script DemoAnims). The same as a page of the options ("Extras"): `fe_viewer.c`, `viewer_gl.c`, the cast `viewer_cast.inc`
(level, object's name, attachment points of what he holds). A character's model, set, textures and weapons are read by themselves from his
level's file (0.2 to 0.9 MB). His weapons: the first type 22 record that stands where he does and those after it (read off every
AttachToBone of the 14 levels); Sauron and Saruman from a cinematic's own orders.

Checked on the PC: all 49 read, a picture of each looked at (`fe_view --screen 17 --all <folder>`); in from the options and back; over a
level only the cheats are offered. On the Vita (real one): all 49, 0.2 s each (the first 0.9 s), back to the main menu, then a new game's first level.

Found with it: **the menus' heroes moved at 0.3 of their speed** (`fe3d_gl.c` went by the clips' 300 a second; the game gives milliseconds,
0xca2e0). Read from the code, not timed in the original.

The same day, the requests for the menus, on the Vita and looked at there: room between the title, the difficulties and the help
(`view_begin(440, 40)`, `MM_LOWER`); the help box's pictures beside their words (`help_draw`).

## Guests in the hero's place (2026-12-04)

After the Extra Heroes mod of The128ReBits (docs/third-party.md): 17 of the game's characters playable in Aragorn's and Isildur's place. The mod
puts the guest's model on Aragorn's skeleton inside the level's file; here only the drawing changes (`guest_gl.c`): each of his bones
turns as the hero's it follows (the mod's tables, `guest_maps.inc`) about where it hangs on his own skeleton, so he keeps his proportions;
the skirts of coats and robes go half with the hips and half with the legs; giants are drawn at most 9.6 high (Aragorn 7). What the hero
holds goes into the guest's hands; his sword is drawn as the guest's own weapon, a shield or staff on the left arm as long as the bow
is not there. Strength, moves, reach and hit boxes stay Aragorn's. Chosen on the character viewer's page, kept in `GUEST.SAV`.

Looked at on the PC: all 17 in 16ROHAN1, some in 00ISUL1, 02GATE2, 17TOP1, 21ORTH1, a cinematic (21ORTH2) and shooting (Boromir, Gandalf,
Lurtz); all 14 levels with the cave troll, ALL DONE. Not done: Legolas' and Gimli's places, voices, other strengths, the menus' figures;
the mod's Versus. On the Vita (real one): Sauron chosen in the menu and played in 00ISUL1;
all 14 levels by themselves with him, 25 s each: at most 2.4 frames a second fewer than without (13AMON1, 18HOLE1), mostly under 1.

**Their own moves** (the same day, `guest_moves.c`). The hero's animation goes on underneath and is what the game sees; drawn is, where the
guest has one, his own animation for it, from his level's animation set. Which is which: the hero's slots by his script's state names, the
guests' blows per guest in `guest_gl.c` (the mod's lists as the start). Standing and walking go by a clock of their own (walking: as far as
the ground goes by, his step's length to the hero's); a blow is laid over the hero's by the marked ticks of kind 4 in both animations
(start and end of the strike), at most 1.7 times as fast; falling, lying and getting up only where he has all of them and really lies. From
the hero's into his own the two poses are mixed bone by bone (`mix`). Still the hero's: bow, parry, kick, the stab at one who lies,
the devastating attack, what is done by two, cinematics; Saruman's and Treebeard's blows and their run (they have none that fits).
What the hero holds stays in the hero's hand for the game and is only drawn in the guest's, the streak too (`guest_held`,
`weapon_trail_drawn`), so a blow reaches as far as Aragorn's whoever is drawn. (Not measured as a number: the same presses with Aragorn
himself gave between 0 and 244 experience in five runs.)

On the PC: all 17 fighting with real presses in 16ROHAN1, looked at picture by picture; all 14 levels with Lurtz, Sauron, Gandalf and the
orc, ALL DONE. `LOTR_GUEST_AS_HERO=1`: without their own moves.

## Survival (2026-12-04)

The port's own (`src/game/survival.c`; the idea is the Definitive Mod's, nothing of it is used): 21ORTH1's enemies and spawners in waves on its
ground floor. Trigger does nothing for the floors' `_expander`, `_delayExpander` and `_trigDelay` objects (`trigger_stopped`), so the story
stands still; a spawner is taken to one of the floor's eleven places and spawns as ever. The dead come again when their own script has put
them back into the pool. Orc archers only those without a `firePoint` (theirs is on another floor).

Checked on the PC: 39 waves in a row, 1,050 felled (a test switch fells them after 7 s: `LOTR_SURVIVAL=<s>` with level 12), nobody stuck;
the hero's death with the result and the record. The automatic player only comes to wave 3 to 5 by himself: he does not go after archers.
On the Vita (real one): from the main menu into wave 1, 59.6 frames a second over 80 s, the death with its result, replay, quitting to the menu.
Not played beyond wave 1 there.

## The options' settings (2026-12-04)

The row for mono, stereo and surround is left out with `cheats_menu`: nothing reads it, the port plays stereo. The other rows, on
the PC, set with real presses from a level's pause (`LOTR_PRESS`; the sound written to a file with `SDL_AUDIODRIVER=disk`):
- **Music, game volume**: loudness (RMS) of the same stretch of 02GATE2, both full 1500-3200, music at 0 290-620, both at 0 0-2 (silent).
  The films have no row: they stay at full. (The spoken lines have one since the languages, below.)
- **Subtitles**: turned on in 13AMON1, "Boromir!" drawn.
- **Difficulty**: an orc's hit in 13AMON1 takes 70 health on easy, 100 on normal, 130 on expert.
- **Kept**: volumes and subtitles in `SETTINGS.CFG` in the save folder, written when the options are left (`settings_save`, main.c);
  the difficulty is in the saved game.

## Languages, the voices' volume, the films' list (2026-12-04)

- **On the discs**: the US discs' text is English in all three language slots (tags 900-902, 905-907). The US Xbox disc's stream banks have the
  spoken lines in German, French, Spanish and Italian as well ("DE_GIXVO4" ...: 3 to 32 a level, each line the levels play), never played
  there. The films have one sound track, English.
- **Texts** (`lang.c`): `hud_string` and `hud_subs_line` look the English text up by its FNV-1a hash. All 512 subtitles and the Xbox's 384 texts
  with words in them are covered; those of the PS2 that name buttons are made by `tools/lang_files.py`. The titles' font lacks some letters with
  marks (no advance in its table): `glyph_mark` puts them together.
- **Speech**: `plat_stream_play` takes the line with the language's prefix when the bank has it. With `LOTR_SOUND_LOG` on the PC: 13AMON1
  DE_AM_IGC1A, DE_GIXVO4; 16ROHAN1 FR_RO1IGC1A, FR_RO1_VO25; 01WEAT1 IT_WEA_IGC4, IT_WEA_VO15; 02GATE2 ES_GA_IGC1A.
- **Voices' volume** (the sound mode's row): the Xbox's level at 0.63 of the line, 0.8 to begin with. 13AMON1's opening scene, music at 0, loudest
  four seconds (RMS): 0 -> 367, 60 % -> 5911, 80 % -> 7848, 100 % -> 9811, peak 26141 (no clipping).
- **Looked at** (fe_view `--lang n`, `--title`): the title, the menu, the options, the films' list, the cheats, the map, the choice of heroes, the shop,
  the results, loading, the credits, the character viewer, not each in each language; subtitles in four levels. frontend_check: 107, 0 failed.

## What is on the discs and never used (2026-12-04)

- **A level**: the PS2's 98NLC, "New Line Zoo" in its texts (string 99): the hall with every character. No other level; inside the levels every
  model, set and picture is named by something.
- **Texts**: "Debug Mode" in the main menu's list, "Choose an FMV to play:", "Opening", "Ending", "Voice Volume:", "2-Player:" among the codes,
  "Mission 1" to "13" and "A" to "D", "Controller Configuration".
- **Films**: the Xbox program names ort1_1 and ort1_2 (Orthanc), which are not on the disc.
- **Sounds**: on the PS2's disc 323 of 669 recordings are named by no level, menu or program file (names the program might put together would be missed);
  308 of them share less than a third of 400 sampled ADPCM frames with any named one. E3Y1BASE / ALT1 / ALT2 (30 minutes, by their names
  the E3 show's courtyard), 03H1BASE (level 03, between Moria's gate and Balin's tomb, is not there), FA3... (a third Fangorn), spoken lines of everybody.
  On the Xbox's: the four languages above.
- **The debug menus** (PS2 program: 157 entries, camera, collision, weather ...) have their names still.

## Sharper textures (2026-12-04)

The way of an earlier port (Real-ESRGAN, colours held to the original, DXT1): `tools/hd_textures.py` makes
`hd/<level>.htp`, `hd_texture` (hd_textures.c) puts the larger sizes on top of the disc's own chain when a texture is uploaded; from the original's
size down the disc's data is used. Most of the levels' 1,526 different textures are 128 x 128 DXT1 (974), 203 are 16 long; nothing under 16 on a side,
over 128 (characters and props: 256) or in another format is touched. A key is the FNV-1a of the whole pixel data.

16ROHAN1 on the PC: 120 textures, 4.5 MB more; the same frames with and without (`no-hd` in game.txt or the command line): the shields' patterns
and the ground's straw and stones sharper near the camera, the distance unchanged, no seams or holes seen. Then all 14 levels, looked at
side by side; on the Vita no slower (ten levels).

**Plants, cut-outs and the screen's pictures** (A1R5G5B5; A8R8G8B8 and DXT5 of tag 350: 234 more), stored whole. The outline is enlarged by itself.
- Plants are drawn solid wherever the alpha is over 0.01, other cut-outs faded in by it, with the same pictures: a soft outline makes twigs thick, a hard
  one gives what is faded in a rim. `outline()` covers as much as the original close by and has its average. The colour goes on past the edge
  (16ROHAN2's grass is black there); the screen's pictures keep theirs (their shadows are in it) and are half as sharp as the enlarger makes them.
- Looked at: 02GATE2, 14FANG2, 16ROHAN1, 16ROHAN2 on the PC side by side, three of them on the Vita. 105 MB in all (56 before).
- On the Vita: the table in the next section ("now") is with them.

## The frames a second, and the walks over all objects (2026-12-04)

- **Frame Rate** in the options (Auto / 60 / 30; `pacer.c`, after an earlier port): Auto goes to an even 30 when five seconds together
  are under 55, and tries 60 again after 20 s (40, 80, at most 120 s when it is not held); a level's first 5 s do not count. The menus and the
  tests' own play (`auto`) stay at 60. Looked at on the PC (the page in four languages); on the Vita a level slowed down on purpose (`LOTR_BUSY=12` in game.txt: every
  frame 12 ms longer from the 40th to the 60th second): 30 from 44.7 s, 60 again from 64.8 s. The locked 30 is a steady 30.
- **The walks**: each frame goes over all the level's objects (about a thousand) several times along their links, and each lies somewhere else in
  the memory. `world_row` keeps each type's list as a row of addresses too, so that the next ones can be asked for ahead (`world_foreach`,
  `level_mark_on_screen`). On the PC (gprof, 20YARD1, 90 s): world_update itself 1.11 -> 0.39 s, the marking 1.4 -> 0.24 s. The play-through of all 14
  levels (5,400 frames each) prints the same positions, health and animations as 0743c81. On the Vita: no gain to be seen
  (all levels within 1 frame a second of before).

**What did help on the Vita** (real one, all 14 levels, `auto novideo level-seconds 25`, without the first 3 s; frames a second, in brackets the slowest
second). The log's "late frames" lines say for the frames over 20 ms whether the processor or the graphics chip was late.

| level | before | now | level | before | now |
|---|---|---|---|---|---|
| 00ISUL1 | 52.4 (36) | 57.1 (47) | 16ROHAN1 | 54.9 (36) | 59.0 (50) |
| 01WEAT1 | 59.6 (58) | 59.8 (59) | 16ROHAN3 | 58.8 (50) | 59.8 (58) |
| 02GATE2 | 58.6 (52) | 59.6 (57) | 17TOP1 | 54.3 (40) | 59.6 (57) |
| 04BALIN1 | 53.9 (39) | 58.4 (50) | 18HOLE1 | 51.4 (27) | 58.0 (42) |
| 13AMON1 | 50.7 (34) | 57.5 (48) | 20YARD1 | 52.1 (38) | 59.0 (55) |
| 14FANG2 | 59.1 (54) | 59.7 (57) | 21ORTH1 | 59.7 (58) | 59.7 (57) |
| 16ROHAN2 | 54.5 (35) | 57.4 (47) | 21ORTH2 | 59.8 (58) | 59.1 (45) |

- **The pixel programs in low precision** (`plat_vita_gl.c`, `--wrap=shark_compile_shader_extended`; `full-precision` in game.txt: as before): 13AMON1
  51.5 -> 56.8, 00ISUL1 51.7 -> 57.0, 04BALIN1 54.4 -> 58.5. Pictures of three levels with and without: no difference to be seen.
- **The drops on the lens**: in the levels with rain the whole picture was drawn aside and copied to the screen by the drops' program, nine reads a
  pixel. On the Vita they show the picture shown last now (`blur_gl_shown`), nothing is drawn aside: 20YARD1 52.1 -> 59.6.
- **The game tied to core 0** (`jobs.c`, `wander` in game.txt: as before): free to wander it was on a helper's core, and that helper never came to its
  piece: the particles' list was waited for as long as it took. The water (waves, ripples) is a helper's piece too (`world_gl_water_work`):
  late frames by the processor 02GATE2 47 -> 7, 18HOLE1 114 -> 38. The helpers work 1 to 9 ms a frame each.
- **The particles in single precision** on the Vita (`PFX_X87`, pfx.h; the game's own random numbers stay exact, the effects' are the same ones cut
  short), the next one's memory asked for ahead, turning squares by their middle and two sides: 16ROHAN2 (measured alone) game 5.6 -> 4.7 ms, the list
  2.5 -> 1.7 ms, late frames 10.7 -> 3.5 %; in the run of all levels 5.1 %.
- The sharper textures cost nothing (ten levels compared).

**The water was too bright on the Vita**: the vertex program had `a_pos - u_eye` (the fog) and `u_eye - a_pos` (the light); the Vita's compiler took one
for the other without the sign. Written with `a_pos - u_eye` twice.

## The menus' glows in their places, finished levels again (2026-12-04, evening)

- **The glows** (a reference picture of the map in the community's PC version): on the map they lay beside their signs, 1/8 too far out (since the
  shop's hero stands at 1.5 for 1.33, 0xCAEF0, which the effects went through too) and too high. Read from 0xCB4C0 / 0xCB590 / 0xCB720 and 0xCB2A0: the
  table's heights are x 480 / 448; then 0.82 across (x 1.125 = 0.92) and 0.925 up and down, as the Xbox's page is smaller than its screen; the port's
  is not. Looked at: the map (the places done, the towers), the options' ring, the shop's leaf and row, the main menu's and the difficulty's streak: all on
  their signs (before: the streak over the word above, the leaf's glow beside it).
- **The burning edges** (reported: "this is how it should look like"): five effects at the page's middle and corners, the map's 79 - 83 (0x76D66), Load's and Save's
  34 - 38 (0x786AE, 0x7D5FE); they had never been started. These pages (also the hero choice) are now as on the Xbox 0.925 of the screen's height with black around them,
  the effects go on past the page (before: the page cut above and below, its sides mirrored), and the 448 lines of their pictures fill it. Compared with
  a reference picture of the map and one of the original's Load page (tools/original).
- **Finished levels again** (`fe_settings.replay`, the last switch of the cheats' list, in SETTINGS.CFG): `ls_replay`. The prologue's Commit (0xD2B90) gives
  Aragorn what Isildur got as long as mission 2 is not done, for the first time; `gcfg_prologue_again` keeps what he has. frontend_check: 116, 0 failed
  (with the guard his experience and moves are kept, without it they are not).

## What is put away on a hero's back (2026-12-04, night)

Reported: with L Legolas "first does a fast attack and then draws the bow". The states are right (idle 1 -> bow 26, animation 147 at once; LOTR_LOG_EVERY=1
with log-hero), the bones' matrices too (read from the original's memory while it ran: bone 10 the same in three digits). But what SetRenderOffset gives an object (Xbox
+0x20, on top of its matrix at +0x60) was never drawn: the bow lay across his back, and with the bow up a knife stood out of it and swept round
as he changed. `drawn_matrix` (level_view.c): the weapons, the placed props, damaged ones, pick-ups. 02GATE2, Legolas: the same pictures as the
original's from standing to aiming. The services that shake, wobble and jostle use the same matrix: their props move now too (not looked at one by one).

## The water: who stands in it, its waves, what it mirrors (2026-12-04, night)

A reference picture of 02GATE2's lake ("is it the same?"). Its "42" is in a font that is on neither of the two discs (tag 800 of both STARTUP.BFF
looked at): another version, probably the GameCube's, so its light flecks and rings are no measure. Compared instead with the original's puddle in
18HOLE1 (hero held at 16, -66 by writing his place, the port with LOTR_AT on the same path).
- **Nobody ever stood in water**: the surface's height per character (+0x2c0) is set where the Xbox draws one (0x500f0 -> 0x494b0: the patch whose box his own
  meets, again after up to a second), and the port had only 0. Now `wade` / `world_gl_water_over`: ripples by whoever walks in it, and what
  actor_water_check makes of it - the feet's splashes and sounds on the surface, the wading movement where it is deeper than 2.
- **The waves in 8 bits** (as in the Xbox's maps, pixel shaders 10 and 11) were tried and taken out: from the original's camera its lake is smooth and its
  reflections bend softly; rounded, the port's went into zigzags, and the small waves never died down.
- **The pick-ups** are in the mirror image too (the potions in the original's puddle).
- **The lake itself, 02GATE2's swamp** (the original with every sector shown, the hero walked by hand, cameras -172, 267, 145 and -167, 332, 145; the port
  with the same ones): the same near-opaque dark blue-grey without flecks, dark green shore with a ragged leaf edge, rocks, grass, dead branches with
  hanging moss, misty rock wall. The reflections' strength: the hand's brightest point 116, in the water 72 over 21, so a half, as here.
- Open: the port's snow falls there; the original's pictures show no weather in any level, so they say nothing about it. The speed on the Vita.

## L and R on a Vita (2026-12-05)

Reported: L makes Aragorn and Legolas parry before the bow, and R gives the jump back instead of the killing move. The Vita's L / R came in twice:
as the triggers (sceCtrlPeekBufferPositive) and as L1 / R1 from sceCtrlPeekBufferPositiveExt2, which the port took for a PS TV pad's L1 / R1 =
White / Black. The game's table (configuration 0): the left trigger shoots, the right one is the killing move, Black the jump back
(radial, here also the d-pad's down). The second call is made on a PS TV only now (`sceKernelIsPSVitaTV`). On the Vita: Aragorn and Legolas right now.

## Sharper textures from the GameCube HD pack (2026-12-05)

A reference picture of 02GATE2's lake came from Xbox footage with the GameCube HD Texture Remaster (The128ReBits, ModDB, a Dolphin pack: folder
GLOS69, Lite 1.4 GB, downloaded by the user into disc/hd-pack; never in git). TooTawersRecomp ("Ultra textures") pairs it with the Xbox's
textures by look, since its names hash the GameCube's data: `tools/hd_pack.py` does the same (nv2a_ultra.inc's ultra_pick: a 16 x 16 average,
the same shape, near enough and clearly nearer than any other; its alpha check; the pairs checked by eye in its pairs.txt and recipe.txt, by
texc_hook's hash) and writes the pictures `tools/hd_textures.py pack` reads; Real-ESRGAN's stay where the pack has none. Of the levels' textures
1,040 have a pack picture (1,027 by look, 13 by eye), the rest keep Real-ESRGAN's. The colours are still held to the Xbox's at large scale.
- Looked at: 48 pairs of 02GATE2 by eye (all right); six levels on the PC, the same frames before and after: no wrong pictures, holes or seams;
  bark, rock and ground finer (Real-ESRGAN had made 02GATE2's bark into something like a row of trees). The files have the same sizes as before
  (105 MB), so no more memory. The old files: build/hd/esrgan_htp.
- On the Vita (ux0:data/lotr/hd, the old ones in build/hd/vita_backup): "sharper textures: 2126 in the data folder"; frames a second after the first 3 s
  (`auto novideo level 2 levels 4 level-seconds 25`, before as in vall_q1): 02GATE2 59.8 (59.6), 04BALIN1 57.8 (58.4), 13AMON1 56.8 (57.5),
  14FANG2 59.8 (59.7): no change beyond the usual spread.

## The map on the whole screen, its gold signs on the red ones (2026-12-05)

- Reported: the map full screen (their picture: the PS2's on a wide television). `view_page(1)`: the map's page (not the hero choice, Load, Save) is
  stretched across the screen, its effects with it (pfx_draw).
- "The gold and red have to be aligned": the chosen place's gold sign (records 30 - 63) lay 7 % of its height above the red one in the map's picture,
  Weathertop's most visibly. The records are placed for the picture's 448 lines, which fill the page's 480 here: their heights x 480 / 448 as the effects'.
  The texts keep their places (closer to a reference picture so). Looked at on the PC: Weathertop, the Gates, Balin's Tomb, Amon Hen.

## The prologue's camera against the original's (2026-12-05)

Reported: on the Xbox the camera keeps closer to Isildur. Read from the original's memory while it ran (the camera +0x40 / +0x50, its module +0x18 with its
parameters at +0xc) and from the port (`log-hero` now prints the camera; `LOTR_LOG_CAM=1` its module):
- the same place (-96, -212), the same camera (cameraObj, type 1: height 12.5, lead 3, follow 15 - 20, frame height 0.5): the Xbox 21.4 behind and 11.1
  above Isildur, the port 19.5 - 20 and 10.8. The camera is placed as on the Xbox.
- the port's screen is wider: the same 45 degrees up and down are 72 across on the Vita, 58 on a 4:3 television.
- after the opening the port's Isildur walks to the waypoint (WaypointObj112) and crosses camtrigPlaneObj, which hands over to cameraObj3 (frame height 0:
  25 - 33 behind, 13 - 14 above). The original's Start skip leaves him where he stood (-104, -211); whether its film ends with that walk too is not seen
  (without Start the original's film did not end in 130 s).

## The map's burning edge again (2026-12-05)

Reported: the map's burning edges were gone. Stretched over the whole screen (a5ff670), the page's edge was the screen's, so the five flames at its
middle and corners were mostly off it. `view_page(1)` now stretches it to 0.925 of the screen's width as well as its height (as the Xbox's page
in its screen), black round it: the flames at the same corners as in the picture approved before (build/shots/map-new.png), the map still wide.
Load and Save as they were. fe_view `--screen 1`; frontend_check 116, 0 failed. On the Vita, not seen there yet.
- "This is still not wide screen" (the hero choice): every step of the map's page is stretched now (the hero choice, the codes). The heroes are drawn in
  the 4:3 middle at their own shape; their labels (`figure_x`) are put back under them, as far to the right of the point as on the Xbox's page.

## The frame counter in the options (2026-12-05)

Reported: "an option to show the fps counter, after the Auto / 60 / 30 line". `OPT_FPS`, the eighth row (the options' rows spread over eight places): On / Off,
the same switch as Select in a level (`fe_settings.fps`, kept in FPS.CFG as before), in five languages. Looked at on the PC from the main menu: the row, its
ring and its glow; right turns it off.
- Load and Save wide too (on request), `view_page(1)`: looked at on the PC, the page, its words and the burning edge round it.

## What the lake mirrors: each character over water, only above it (2026-12-05)

A Vita picture of the Watcher's lake: a bright patch with a straight edge at the far shore; their picture of the Xbox: the tentacle mirrored under it,
nothing else. The Xbox (0x50b40, each character's render item): drawn again upside down about its own water height (+0x58) when its box meets a patch
(+0x5c, from 0x500f0 / 0x494b0), into the picture where 0x49640 has put the water's depth first: so only what is above the water is mirrored. The port
mirrored every character near the hero about the hero's lake, whole: the Watcher (at 53.9, 393.8, its feet at 137.6, the water at 141.4) is half in the
lake, and its part under the water came out above it. Now `char_in_water` / `weapon_in_water` (level_view.c) and `char_gl_clip_z` (chars_gl.c: what is
lower than the water is left out). The swamp's reflections from the original's camera as before. New test switches: `LOTR_TRIGGER=<frame>,<object>`
(its OnTrigger), `LOTR_FIND=<part of a name>` (where such objects are, every 300 frames). Not seen yet: the Watcher's lake from the reported angle.

## The HD pack at four times (a try, 2026-12-05)

`HD_BIG=1 tools/hd_textures.py pack`: the levels' 128-wide textures four times as large (512) instead of twice; the Lite pack's pictures are six
times, so the Native one would give the same files. 02GATE2, 13AMON1, 14FANG2: 31 -> 68 MB on the card. On the Vita (`auto novideo level 2 levels 4
level-seconds 25`, the same run with the twice-as-large files in brackets): frames a second 59.7 (59.8), 56.2 (56.8), 59.8 (59.8); graphics
memory free with the level loaded 42.5 (56.5), 43.2 (55.6), 51.1 (60.5) MB; loading 1.8 - 2.3 s longer. On the PC Fangorn's bark a little crisper
close by, the Gates hardly.
- Reported: four times for all levels. 207 MB on the card (105 before), on the Vita (ux0:data/lotr/hd; the twice-as-large ones in build/hd/pk_out).
  All 14 by themselves (`auto novideo level-seconds 25`; in brackets vall_q1, before the pack): frames a second 00ISUL1 55.6 (57.1), 01WEAT1 59.8
  (59.8), 02GATE2 59.8 (59.6), 04BALIN1 58.0 (58.4), 13AMON1 54.3 (57.5; the two runs before 56.8 and 56.2), 14FANG2 59.8 (59.7), 16ROHAN2 57.8 (57.4),
  16ROHAN1 58.4 (59.0), 16ROHAN3 59.8 (59.8), 17TOP1 59.7 (59.6), 18HOLE1 57.7 (58.0), 20YARD1 58.8 (59.0), 21ORTH1 59.7 (59.7), 21ORTH2 59.8 (59.1).
  Graphics memory free with the level loaded at least 42.5 MB (02GATE2), 43.2 (13AMON1), the others 49 - 70. No errors.

## The turned camera near walls (2026-12-05)

Reported: near an edge the camera "zooms on the hero" (Moria), and turned too far it goes behind the wall (Balin's Tomb). The port's own turned view
(`look_round`, level.c; the Xbox has none): with a wall between it now first goes higher over the hero (up to 1.2 more, in steps of 0.15, the first
with 80 % of the way clear; up quickly, down gently), only then nearer (`look_place`). `world_gl_reach` looks at all of the level, also the parts not drawn
now (a wall of such a part let the camera through). 04BALIN1, Gimli held at its start, the stick held round (the same frames before and after): before
the camera went into his helmet at the walls, now it looks down on him from above; a column can still stand in front of part of the view.

## Textures: Regular, 2x, 4x in the options; what loading takes on the Vita (2026-12-05)

- Reported: a row for the textures. `OPT_TEXTURES` (the options' rows spread over nine places): Regular / 2x / 4x, kept in SETTINGS.CFG ("textures"),
  from the next level on (`hd_textures_choose`): 4x hd/<level>.htp, 2x hd/2x/<level>.htp (the GameCube pack at twice, build/hd/pk_out; on the Vita too).
- `LOAD STEPS` (a line in the log at each level's start; a mark ends a step, level_view's marks name the step that begins there). On the Vita
  (`auto novideo level-seconds 6`, 4x, vload1): the level's file 0.6 - 1.3 s, the sounds 0.35 - 0.55, the game's own start (scripts, objects,
  machines) 0.1 - 0.4, the world's drawing data with its textures ("props": the step before it) 0.4 - 6.0 (02GATE2 6.0, 00ISUL1 5.5, 13AMON1 5.0),
  the characters' models 0.4 - 1.3, the rest about 0.5. 2.1 (21ORTH2) to 9.7 s (02GATE2) in all.
- **Faster loading, first steps** (vload2 -> vload4, 4x, the Vita): the level's sharper textures read whole on core 1 (`hd_textures_prefetch`) while the
  level's file, sounds and objects load: the texture step 6.0 -> 3.6 s in 02GATE2, but the card shares its speed between the two files (12 + 23 MB in
  2.8 s together, about 12 MB/s). Black while loading instead of the loading picture, 3 frames before instead of 1 s (game.txt `loading-screen` for
  both as before, Vita3K). Loaded in: 00ISUL1 9.6 -> 9.1, 01WEAT1 5.2 -> 4.8, 02GATE2 9.6 -> 8.2, 04BALIN1 4.8 -> 4.0 s, and 1 s less before each.
  What is left in 02GATE2: reading 2.8 s, the textures' upload 2.5 s on the main core (vitaGL), the world's other data 1.1, characters 0.7, sounds 0.5.
- While a level loads (reported: "a ring from the game ... and now loading"): on the black, the One Ring (the main menu bundle's picture 8, read by
  itself, `ring_load`) and "Now loading" in five languages at the bottom right, as on the PS2. Not turning (reported: 2D is enough).

## The controls' page (2026-12-05)

Reported: the button layout in the options, and if possible remapping. Extras' fifth (over a level its second): "Controls", each of the hero's moves with
its Vita button from the game's own table (configuration 0, named as they are played: speed attack Cross (game button 9, player.h's "fierce"), fierce attack Triangle (8), knockback
Circle, parry Square, ranged attack L (held) + Cross to shoot, killing move R, jump back the d-pad's down / Black). Cross on a move: the next button pressed is its (Cross, Circle, Square, Triangle, L, R,
Down); a move that had that button gets the old one; Start gives up; the last row gives back the game's own. Kept in SETTINGS.CFG ("buttons"), put into
main.c's map (`pad_config`, `pad_keep`). frontend_check: 121, 0 failed (the swap, the game's own again). On the PC a level with the speed attack on
Square: game button 8 -> 13, parry 7 -> 11. Not changed: the buttons the tutorial's and the help's pictures show.
- Then (on request): "Right stick: Camera / Attacks" (Attacks: the camera follows by itself and the stick attacks, as on the Xbox; the same as game.txt
  `stick-attack`; `fe_settings.stick_attacks`, "stick" in SETTINGS.CFG), and for completeness, shown only: Left stick Move, Start Pause, Select FPS counter.
  frontend_check: 125, 0 failed.

## The bubble, the LiveArea and the title (2026-12-05)

Reported: the bubble with the Ring, the LiveArea with the New Game picture (Aragorn, Gimli, Legolas), the start button with the Fellowship from the
character viewer, the title "The Towers Rebuilt". `tools/vita_livearea.py` makes build/vita/sce_sys from the discs (never in git): icon0.png from the
main menu bundle's picture 8 (128, with a dim gold glow), bg.png from its 0x16 (840 x 500), startup.png the start screen with its title (0x17) and, three on each side of the title, the viewer's figures (`LOTR_VIEWER_KEY`:
alone on magenta, cut out; Frodo, Gandalf the Grey, Aragorn, Legolas, Gimli, Boromir - Sam, Merry and Pippin are not among its figures), 256-colour
PNGs. CMakeLists puts them into LOTR.vpk when they are there; the HD pack has neither picture. LOTR.vpk: param.sfo "The Towers Rebuilt", title id
LOTR00002 as before.

Installed: the bubble showed, the LiveArea stayed empty. The files were in ux0:app/LOTR00002/sce_sys/livearea/contents and ux0:appmeta, but
ur0:appmeta/LOTR00002 held only icon0.png and app.db (ur0:shell/db, copied to the PC to read) had no tbl_livearea row for LOTR00002 - an earlier port's
(same style "a1", same 256-colour PNGs, same param.sfo but for the names) has both. The one difference left: bg.png 272 KB against the earlier port's
157 KB (VitaShell 53, PKGj 80). The tool kept each picture under 150 KB for a while (bg: 128 colours, softened 1.4 px, 145 KB; the 272 KB one is back now). (Style "psmobile" was tried in
between: no difference, back to "a1" like the earlier port.) Installed over the old app: still nothing in ur0:appmeta, no tbl_livearea row - so not the
size. LOTR00002 was first installed on 2026-12-01 without a LiveArea; the earlier ports had one from their first install. The
bubble was deleted and the bubble and installed LOTR.vpk fresh: the LiveArea shows. (Installing over an app that had none does not set one up; the saves
are in ux0:data/LOTR00002 and stay.)

## The dropped pick-ups were not drawn (2026-12-05)

Reported: the bow's and health's pick-ups show their glow on the ground but not the item (Amon Hen, Balin's Tomb). The pool's pick-ups (the level's
empty "dynamicPickupObj" records, which the dead drop) were made by `pickup_construct` with the offset matrix all 0 (+0x20, SetRenderOffset), and
`drawn_matrix` (5b96339, for the bow on the back) multiplied by it: the item shrank to a point. Now the pool's start with the identity, and an offset
whose last element is 0 (never set) is left out. Seen with a log (04BALIN1: the dynamic pick-up's offset 0 0 0 before); the drawn item not looked at
on the screen yet. Also asked: Fangorn's leaves close by are blocky - their textures' own filter is "nearest" (header +0x14 = 0, 14 of 24 cut-outs), as the
Xbox draws them (0x471F0); a tree "as if floating" not found yet.
- The oil bags of Amon Hen (reported: the fires never show; the PS2's video: fires burning by the terrace). The Uruk archers (UrukAmbusher01
  and its copies, UrukHaiArcherObj23 / 25 ...) throw their bag (propObj*) as projectile 10 (FireProjectile from OnFireProjectile); where it
  lands their script's OnLandProjectile -> PrepExplosion puts the burning damage box there (SetBlast 1, x, y, z, effect 39). The Xbox's
  ClProjectileManager::removeProjectile (0xd4260) tells the shooter through MessageManager::ProjectileLanded (0xc7160: message 0x13, deferred,
  the point at +0x14..+0x1c) when 0xd5050 says so - the projectile is of type 10. The port asked isPermanentObject (0xd5030, the opposite: not
  10 nor 8) and the hook was connected to nothing, so the script never heard of a landing. Fixed (projectile.c, game_links.c shot_landed).
  Checked: Legolas along route_4 (LOTR_AT walk4b_at), UrukHaiArcherObj23's bag lands at 88, -62 and SetBlast with effect 39 follows; the
  pictures show the fire burning under the bridge's arch. The script warnings "Expected a 2 for argument 2 but got 1" in the Vita log
  (six, about a minute after film amo1_2) now name the command and the object (machine.c); not reproduced on the PC yet.
  On the Vita (2026-12-05, the second pass): the fires show by the bridge and the terrace; the log has no script warnings
  since the level started, the six "Expected a 2" gone.

## A burning ring on the hero choice (2026-12-05)

Reported: after choosing a hero, a ring burns on the left of the map and stays. It sat on entry 39 (57, 186: the first place's marker). On
accepting a hero the Xbox calls 0xcb650(0x27) (0x77914), whose table is the main one from entry 39 on (handles at 0x1b1b64 against
0xcb4c0's 0x1b1684: 0x4e0 = 39 x 32): entry 78, the Continue glow from its start. The port started entry 0x27 itself, and nothing turns
the marker off on the hero choice. Now 0x27 + 39. The original's other 0xcb650 calls (0x76d66: 0x28 - 0x2c = 79 - 83, the burning edge)
were already right. Checked with fe_view (--screen 1 --press 30:a 80:a): the old build shows the ring, the new one only the glow.

## Trophies (2026-12-05)

Asked for: trophies like the achievements of Gumpolas' PC port (recomp/twotowers/src/achieve.c, MIT). Real Vita trophies for a
homebrew need Rinnegatamante's NoTrpDrm plugin and an unencrypted TROPHY.TRP. withLogic's Vita TRP Builder 0.1 (GameBrew; .NET 6, not
installed here) was taken apart instead of run: its single-file bundle's VitaTRPBuilder.dll read with a small metadata / IL reader
(scratchpad, not kept). What it writes, now tools/vita_trophies.py: a version-2 TRP (0x40 header: DC A2 4D 00, version, size, count,
0x40, 0 - big-endian - the SHA-1 of the file at 0x1c), 0x40 entries (name, offset, size, 1 for an .SFM), the files padded to 16;
TROPCONF.SFM / TROP.SFM (trophyconf 1.1, psp2, large; pid 000, the platinum -1); ICON0.PNG 320 x 176, TROPnnn.PNG 240 x 240 (the
galleries' film stills). Id NPWR97462 (made up). 22 trophies: the platinum, the prologue and the 11 story levels, the story, Orthanc,
the four heroes, the three hunters, levels 5 and 10.

src/app/trophies.c earns them; src/platform/vita/trophy_vita.c (a thread: SCE_SYSMODULE_NP_TROPHY, sceNpTrophyInit, CreateContext
with a zero signature, UnlockTrophy); the PC logs "TROPHY n earned". The save's mission byte is 1 both for a level won and for the
levels the game opens to the other heroes after Weathertop (0xd23c0 writes 1 as well), and the grade starts at 3: so mostly earned as
it happens (gcfg_mission_file - 1 at the level's end - it is the next one's by then - the hero, a level-up in the level), and from an
older save only a level with a grade below 3. Earned ones kept in TROPHIES.CFG and sent again at start. Off with game.txt's auto /
level (LOTR_TROPHIES=1: on). Checked on the PC: prologue -> 1, Weathertop -> 2 and Aragorn's 15, Moria -> 3; Legolas and Gimli
nothing. Not yet on the Vita (it needs the plugin).

## The oil fire did no damage (2026-12-05)

Reported: the Amon Hen fires show but hurt nobody. The fire is the thrower's damage box (dmgBoxObj4: dmgAmount 10, dmgType 7): SetBlast
moves it to the landing point, Trigger switches it on, and its OnObjectEnter / OnObjectRemained send BeginDamaging (193) to whoever
is inside. The box never heard anyone: a trigger's shape is its corners (+0x2c0), in the world, and the port's SetBlast only set the
position. The Xbox's (0xb1236) ClTriggerObj move 0x96530 shifts the corners with it (a quad's 4, a box's 8, a wedge's 6), then
0x96180 makes the element again: now trigger_move_to + trigger_reset. Checked: route_4 walk, the bag lands at 85, -66, the Uruks
walking in get OnObjectEnter (13) / OnObjectRemained (15), BeginDamaging, and the damage service deals 10 a second (kind 7).

## The bow's speed (2026-12-05)

Reported: in a YouTube play-through the bow looks much faster. Measured, Aragorn in 02GATE2 with L held and A tapped every 0.3 s: the original
(tools/original/run.sh, its projectile count 0x4ACE54 read from outside, scratchpad arrowwatch.py) shoots an arrow every 0.900 s; the
port every 27 frames of 33 ms (0.891 s; 27 x 33.3 = 0.900) - the same. Legolas in the port 0.891 s at 33 ms steps and 0.864 s at 16 ms.
Not a difference of the port's (a video may be another console's version, sped up, or with the bow's upgrades). New test switch: LOTR_TAP.

## Animations at 60 frames a second (2026-12-05)

Reported: running looks more fluid in videos. Poses are made every frame and blended between keys (no stepping), but each frame's time
goes to the animations in whole milliseconds, cut (animobj 0x857c0, the props', the crowds'): at 60 frames a second 16.7 ms counts as 16,
every animation 4 % slow (at 30, 33.3 as 33: 1 %). Now the part below a millisecond is carried on to the next frame (anim_ctl_whole_ms;
the crowds' in world_update) - a deviation from the Xbox's, for the 60. LOTR_FIXED_STEP takes fractions. Checked: Aragorn's arrows every
900 ms at steps of 33.333 and 16.667 ms, as the original's 0.900 s.

## Drawn through the portals; the barn door Gandalf blasts (2026-12-06)

Reported: in 16ROHAN2 Gandalf blasts a barn door and it still looks the same (a video: afterwards the doorway is open, the barn's
inside lit, jagged shards at the frame). The door is a breakable prop (propObj_Gandalf_: invincible at first, then Gandalf's target;
broken it triggers Gandalf_barExpanderObj2). Behind it stands a flat picture of the carved door (world texture 9, batch 2373) that
belongs to Sector_01 - an outdoor sector far to the south-east - although it lies in the barn's doorway. The Xbox draws a world with
portals (header +0x14: 02GATE2 3, 13AMON1 5, 14FANG2 10, 16ROHAN1 6, 16ROHAN2 19; the others none) through them (ClWorld's draw
0x45430 -> 0x44ac0) from the camera's sector (ClGameCameraObj +8, 0x43b164; from the floor under it at the start, 0x68410, then
across the portals its move crosses, isPortalCollision 0x43b00 from 0x684c0): Sector_01 is seen from the barn only through
portal 0, far behind - so never that picture. The port drew everything in view.
- sectors.c reads the portals (table at header +0x34, 0xf0 bytes each: +0x10 / +0x1c box, +0x28 / +0x2c the two sectors, +0x38 bit 0
  on, +0x3c name, triangles at +0x50 and +0xa0; a sector's +0x3c count and +0x44 list). world_portal_sector is camera_hooks.portal_sector
  (connected now: the camera's sector followed none before). world_portal_view walks them from the view's sector: a portal whose
  triangles, clipped to what is in front of the camera, are on screen within what was seen so far leads on with the view narrowed to
  their rectangle (16 deep, no sector twice on one path). world_gl draws a leaf of such a world only when its sector was reached and
  its box's rectangle meets the one it was seen through. The view's sector: the camera's; the port's look round crosses a portal
  between camera and view; a test view (LOTR_CAM) the floor under it. LOTR_NO_PORTALS: as before.
- Checked: 16ROHAN2 from outside the barn, LOTR_BREAK the door: before, the carved door; after, the doorway open onto the barn's
  fire and a villager running out.
- Placed props too: drawn only when the sector of the floor under them (camera_floor_sector_at, again when they move) was reached
  and their sphere lies within an opening it was seen through (the Xbox draws objects with the nodes they are registered in).
- The port's additions to the walk (the five levels compared with LOTR_NO_PORTALS, 50 s each): a sector no portal leads to (every
  level's last, "Default", and 13AMON1's Sector07) is drawn whole - 14FANG2's hollow log is in it, and without it the camera
  beside the log looked at black; the walk starts as well from every sector whose box holds the eye; a portal the eye is at
  (within its box + 3) shows the room beyond whole, not through edge planes from an eye in the opening's plane.
- Left: a slab of 16ROHAN2's distant peaks (sector 0) floats over the hill seen from the start: its leaf meets the opening of
  portal 7 and is drawn whole, where the Xbox shows only what lies within the opening. Not done yet.

## The carts the opening cinematic throws (2026-12-06)

The tester (a video at 48:23): by 16ROHAN2's gate lie a burning overturned cart, a wheel on the slope, another cart - not in the
port. They are the level's props CartPiece, CartPiece2, CartWheel01 / 02, which start behind the camera (-58..-89, -281..-288) and
which the opening cinematic (fdee8e0c) throws to the gate (propCreate, propTranslate, propRotate). propCreate (0x1b2b0) takes the
level's prop with that name through 0x1a1e0 (kinds 0x1000080: props, siege ladders); the port asked the actors' lists
(find_actor), never found it and moved copies, dropped at the end. Now bard_hooks.find_prop. And level_view only followed a placed
prop's object when it was still where the file puts it when the view was made - after the cinematic had thrown them: now every
prop follows its object (51 of 51 in 16ROHAN2). Checked from the original's camera (read from its memory: -99.61, -263.46, 8.09
looking at -106.65, -211.71, 10.19, sector 4): the wheel on the slope, the carts by the gate.

## Extra checkpoints (2026-12-06)

Two levels have a prepared start (a TrigMissionStart with respawnId 1, its hero placed for it) that no script ever
chose. The port now chooses it when the story passes there (src/game/level.c, own_checkpoints; told of each trigger
by message.c's msg_trigger_seen), with the hero's stats as SetRespawnId keeps them:

- 04BALIN1: delayExpander_2nd, sent on by the cave troll's film (playFMVObj -> expander8_1st7). Checked with
  LOTR_TRIGGER=300,playFMVObj: "checkpoint 1 (delayExpander_2nd)". The start: the troll fight (LOTR_RESPAWN=1).
- 16ROHAN2: delayExpander, sent on by bard_triggger, the quad from (-82.4, -40.3) to (-87, -75) at the village's
  edge. Walked across it (LOTR_AT=600,-92,-57.6,41 with LOTR_AT_ONCE and LOTR_STICKS=0,1,0,0,605,760):
  "checkpoint 1 (delayExpander)". The start: inside the village at -57, -62.6 (LOTR_RESPAWN=1), past the quad.

Death then shows "restart from checkpoint" (fe_pause.c, v[0] >= 1), as at the Gates of Moria's boss.

## How deep the portals are walked; the floating slab (2026-12-06)

- Each portal says how deep the walk may go through it (record +0x30 into +0x2c's sector, +0x34 into +0x28's; 0x44ac0: from
  the view's own sector the portal's number, then one less a step; a sector reached with 0 is not drawn, with 1 drawn and
  not walked on). Nearly all are 1: the next sector only. The port walked up to 16 deep. Checked on the original (16ROHAN2's
  start, camera -99.6 -263.5 8.1 -> -106.7 -211.7 10.2): its counters 0x408b40 (portals walked) = 2 and 0x408b44 (sector
  visits) = 3, the same as the port's walk now (before: 4 and 5).
- The slab over the hill at the start: walls of Sector_09, a sector the portals do not reach from there. world_gl draws a run
  of batches in view together with short stretches out of view between them (BRIDGE_INDICES, the port's, to save draws); it
  stopped at a sector switched off, not at one the portals hide - and Sector_09's walls lie in the same texture buffer between
  pieces of the hill in front (leaf 107). Now a leaf of a sector the walk did not reach is 3 in leaf_vis and never bridged
  (nor marked by decals). Found by halving the leaves hidden (only leaf 107 took the slab away, yet drawn alone it has none).
- Also learnt on the way (the original's memory): the Default sector is culled with the whole camera view (records at
  0x3a7bb0 + n x 0x414: per sector the frustum it was drawn with; Default's is the camera's), the portal views are the
  rectangles of the openings (0x4e8e0), near 2 and far 300.
- Checked: a camera tour of the five portal levels (four directions from each sector's middle) against LOTR_NO_PORTALS; the
  barn door before and after Gandalf's blast as before. Inside the barn (Sector_04) the shutters of its windows now are not
  drawn: they belong to Sector_01, outside, which the barn does not reach within the portals' depth - as the original's walk.

## Heat haze on the Vita: the last picture from where things were (2026-12-06)

A screenshot: a smeared rectangle over a burning roof and a rock's edge in steps. The Vita's haze takes the picture
shown last (no quick copy of the one being drawn): it was taken at today's screen place (a turning camera brought in what stood
there before) and with a solid edge (that picture holds the haze before, so it built up). Now each point is taken where it was
in that picture (the last frame's view, haze_gl_seen) and the grid fades to nothing at its edge. The PC (exact copy) unchanged.

## Amon Hen's oil fires: half to the heroes (2026-12-06, on request)

damage_hero_box_scale (level.c: 0.5 in 13AMON1): a damage box's damage (kind 7) to the hero and companions (types 1, 2)
piles up at half the rate; the Uruks (type 3) take it whole - checked on the PC with route_4 (walk4b_at): dmgBoxObj4 deals
1 a step to urukHaiScoutObj, UrukAttacker09 ... at scale 1.

## The barn door seen from outside after the blast (2026-12-06, seen on the Vita)

Reported: Gandalf blasted the door and it is still there. From in front of the barn (camera -148 -146 14 -> -156 -121 11:
its own sector 0) the flat picture of the carved door (Sector_01's) was drawn: the walk's addition "also from every sector
whose box holds the eye" took Sector_01, whose box reaches over the barn's front, and drew it whole. Now that addition is
made only when the view's own sector's box does not hold the eye. Checked: from two places in front of the barn, after
LOTR_BREAK the doorway is open onto the burning barn; 90 s of play by itself in 14FANG2, 16ROHAN1, 13AMON1, 02GATE2 with no
black pictures. The HERO log line now ends with the view's sector and the sector of the floor under it.

## Trophies on the Vita: the set-up dialog (2026-12-06)

Reported: trophies do not work. The Vita log: "trophies: ready" (the context made), then every unlock 0x80551612 =
SCE_NP_TROPHY_ERROR_SETUP_REQUIRED (Vita3K's SceNpTrophy.cpp names them). A Vita title shows the system's trophy set-up dialog
(SceCommonDialog sceNpTrophySetupDialogInit with the context) before it unlocks anything; the SDK has its stubs, not its header
(declared in trophy_vita.c: sdkVersion, SceCommonDialogParam, context, options, 128 reserved). The trophy thread runs it after
the context; the main loop's vglSwapBuffers(GL_TRUE) lets the system draw it meanwhile. Its result is logged
("trophies: set-up dialog 0x..."). To be checked on the Vita.

Also from the test log: at the death after the village checkpoint the menu's first line was "Try Again" - that is 0x9c,
the checkpoint's line (startup.BFF strings: 0x99 "You have failed the mission.", 0x9a "Replay mission", 0x9b "Exit to menu",
0x9c "Try Again"); "checkpoint 1 (delayExpander)" was logged 50 s before.

## The death menu after a checkpoint (2026-12-06, on request)

After a checkpoint the death list is now: "Restart from checkpoint" (the port's line, FE_LINE_CHECKPOINT, in lang.c's five
languages, each under 300 wide in the dialog's font: the longest German 287), the game's own "Replay mission" (0x9a: the
checkpoint forgotten, the level from its start) and "Exit to menu" (0x9b). Without a checkpoint it is as the game's: 0x9a, 0x9b.
Checked: 16ROHAN2 from checkpoint 1, the hero broken: the first line starts again at the checkpoint (legolasHero15874487), the
second at the level's start (legolasHero15851210).

## 16ROHAN3's checkpoint (2026-12-06)

The other later levels have no prepared start (16ROHAN1, 17TOP1, 18HOLE1, 20YARD1, 21ORTH1/2: every TrigMissionStart has
respawnId 0); 16ROHAN3 has trigMissionStartObj2 (id 1): the fight with Sharku on his warg (delayExpanderObj3_____3: his
boss bar, the warg fight camera). In play it begins when DrNick and Krusty, the warg riders, are dead (their notifyOnDeath ->
trigCapacitorObj6 -> delayExpanderObj3_____2): that one now chooses checkpoint 1. Checked: LOTR_TRIGGER=200,turn_on_post_cine
with LOTR_BREAK on both riders -> "checkpoint 1 (delayExpanderObj3_____2)"; LOTR_RESPAWN=1 for heroes 1 - 3: each placed,
Sharku and his bar there.

## The executioner in the barn stood frozen (2026-12-06, seen on the Vita)

16ROHAN2's barn loft: Raj (and Rerun) play the execution (exe_DelayExpander1: PlayAnimation 92 looping); 6 s later, if no one
hit them, exe_DelayExpander2 plays the blow (91, once) and turns them on the villagers. The blow's end (anim trigger, kind 1)
was not heard: CAnimObj::HandleMessage (0x86160) takes it only from the playing state's own animation (or 1001 / 1002 /
parry / waiting), and Raj's state by then was 7 (its 43) - so neither input 11 nor the brain's 0x2d came, and the brain waited
for it for ever: Raj held the blow's last frame. The port's addition: a script's PlayAnimation that does not loop counts as the
state's until it ends (AnimStateController.script_anim). Checked: LOTR_TRIGGER fall_expanderSomething, fall_expanderSomething4,
Legolas standing in the loft: before, Raj in 91 for good; now after the blow he goes for dwayne, then fights Legolas.

## The archers' oil bags left floating (2026-12-06, seen on the Vita)

An oil archer (UA3 and its kind: 13AMON1, 16ROHAN2) takes his bag in hand when he readies a shot (OnPrepProjectile:
AttachToBone(him, 1, bag)); the shot (OnFireProjectile) triggers the bag (Deactivate ...), DetachFromBone, Activate, SetAlpha 1
and FireProjectile 10 - the flying bag is the projectile's own; the bag object stays where the hand had it, its parent still
the archer (DetachFromBone 0x860c0 only takes it off the bone list, as the port). The port drew any prop with a parent: the bag
hung in the air above him (13AMON1 route_4: propObj4 9 above UrukHaiArcherObj23 for good). On the Xbox a prop put on a bone
leaves the scene and is drawn through the bone only; now one whose parent no longer has it on a bone is not drawn
(level_view.c prop_seen; cinematic props, PROPF_BARD, as before). Checked: propObj4 drawn in his hand, then hidden after the
throw; 16ROHAN2's start: no prop hidden by it.

## Playable with the Xbox disc alone (2026-12-06)

The PS2 disc's files were needed for the words (UI/STARTUP.BFF: they name the DualShock's buttons) and the loading screens
(SLUS_205.78's layout, UI/LOADL*.BFF's pictures); the menu buttons' and the tutorial's pictures already fell back to the
Xbox's. Now without them hud_string takes the Xbox's startup.BFF strings (the same numbers) and the loading screen the Xbox's
(xbox/UI/<its file>.BFF, logged "loading screen N: the Xbox's"). Checked on the PC with -ps2 pointing at an empty folder:
00ISUL1's tutorial line ("Defend") shows; 04BALIN1 with loading-screen opens the Xbox loading screen; with the PS2 files the
PS2's as before.
