# The Two Towers (PS2 / Xbox, 2002) - reverse-engineering log

## Phase 0, day 1 (2026-11-20)

### Discs and tools
- No 7-Zip on this PC: `tools/formats/un7z.py` (own minimal 7z reader, LZMA/LZMA2, encoded
  header, streaming) extracts the PS2 ISO (4,116,250,624 bytes, CRC32 428d7971, matches the
  archive's CRC).
- `tools/formats/iso9660.py` -> `disc/ps2/files` (853 files). `tools/formats/xiso.py`
  (XDVDFS) -> `disc/xbox` (189 files). Both executables match the expected SHA-256.
- PS2 disc: FMV/ (38 .FMV), IOP/ (IOPRP252.IMG + .IRX), SOUND/ (669 .MIB, 23 .MSB/.MSH),
  UI/ (23 .BFF), WORLDS/ (15 levels x 4 languages .BFA/.BFG/.BFI/.BFL), LANG.CFG.
- Xbox disc: FMV/ (35 .bik), SOUND/ (XACT .xwb/.xsb + .tbl), UI/ (23 .BFF), Worlds/ (same 15
  levels x 4 languages). PS2 has 3 extra FMVs (NEWLINE, SFSLOGO, TITLECRD) and extra sound
  banks (02GATE1, 03HALL1/2, 13AMON2, 14FANG1/3) that the Xbox has no counterpart for.

### File formats (first look; details in docs/formats.md)
- `.BF?` bundles (PS2 and Xbox, little-endian, same layout): `u32 version = 9`, `u32 image
  size`, then the memory image, then a trailing table of 12-byte entries `(type, offset,
  hash)`. Level bundles' images start with a count + list of pointer offsets to fix up
  (0x4115 = 16,661 in 01WEAT1). UI bundles have 0xAD fill (uninitialised memory) in that
  place. Per-language variants: A/G/I/L (probably English, German, Italian, ... - to check).
  Same structure on both platforms, sizes differ slightly (platform texture/mesh data).
- `.MIB` = PS2 SPU ADPCM audio streams (16 zero bytes, then flag 0x0C blocks) - music/voice.
- `.MSH` / `.MSB` = per-level sound-effect header/bank (PS2 ADPCM); Xbox uses XACT instead.
- `.FMV` = "FHDR" header + "MPCh" chunks with MPEG-2 video (PS2 IPU). Xbox `.bik` = Bink 640x480.
  For the Vita: convert the Xbox Bink videos to H.264 MP4 offline with ffmpeg.

### Lua scripts (the first question) - ANSWERED
- No `\x1bLua` signature and no Lua source text anywhere on either disc or in either exe.
- The PS2 exe links only a **trimmed Lua 4.0 VM**: lapi/ldo/ldebug/lfunc/lobject/lstring/
  ltable/lvm parts (65 functions, ~25 KB). **No lexer/parser (luaX/luaY/luaK code generator),
  no undump (luaU), no lua_dofile/dostring, no standard libraries.**
- It is **modified**: `sVarISizes` (0x33f430) gives each of **53 opcodes** an instruction size
  of 1, 2 or 4 bytes (stock Lua 4.0: 49 opcodes, all 32-bit) -> compact variable-length
  bytecode; `luaV_getInstructionSize`, `luaH_getstrfast(Hash*, uint)` / `lua_getglobalfast`
  look globals up by precomputed hash.
- Level bundles contain Lua 4.0 `TString` records (hash, len, nexthash = -1, marked, chars), e.g.
  "OnBrainStateExit", "FrodoBrainMachine". `ClScriptVM::SetScriptData(unsigned char*)` hands
  the VM a blob; `ClScriptVM::RegisterEventHandlers / CallEventHandler(ClScriptObj*, ushort,
  CMsg*)` call script functions per object event.
- => Scripts are **precompiled, Stormfront-modified Lua 4.0 bytecode stored as ready-made
  objects inside the .BF? bundles**. Stock Lua 4.0 cannot run them as-is.
- Consequence for the port: port the modified VM (~25 KB, with the stock Lua 4.0 source as
  the reference for everything unchanged) + the 482 `w*` bindings (~126 KB) + the loader.
  The game logic in scripts still runs as data. Worth writing a disassembler for the
  compact bytecode (tools/) to read the scripts.

### PS2 executable (SLUS_205.78)
- Sections: `main` (code+data, 0x100000, 0x281700), `heap`, `.relmain` (relocations),
  `.symtab`/`.strtab`, `.mwcats`, `.reginfo`. 10,909 symbols, 4,716 functions.
- `tools/formats/elfsyms.py` dumps symbols; `tools/formats/demangle.py` demangles the
  CodeWarrior/GCC-2 names (4,708/4,716; the 8 failures are names truncated in the exe:
  `Commit__14ClGfxDmaBufferFP1`...).
- `tools/formats/classify_funcs.py` (estimate, by name and address):

  | category | funcs | bytes | share | port? |
  |---|---:|---:|---:|---|
  | engine | 1554 | 704,528 | 37.8% | yes |
  | game | 1344 | 695,524 | 37.3% | yes |
  | lua_binding | 484 | 126,204 | 6.8% | yes |
  | ps2_render | 269 | 112,980 | 6.1% | no (D3D8 path from Xbox instead) |
  | lib_sony | 621 | 87,584 | 4.7% | no |
  | lib_c | 169 | 63,716 | 3.4% | no (newlib) |
  | debug | 121 | 35,372 | 1.9% | mostly no |
  | sinit | 75 | 12,404 | 0.7% | yes (as globals) |
  | lua_vm | 68 | 25,204 | 1.4% | yes (modified Lua 4.0) |
  | lib_mw | 11 | 772 | 0.0% | no |

  To port: ~1.56 MB of MIPS code (~3,500 functions), about 4x an earlier port (~400 KB). The
  engine/game split is a keyword heuristic; "engine" still contains renderer-side classes
  (ClWorldDrawData, ClNoamFigure...) whose Xbox D3D8 versions are what we port.
- Library block 0x2a2fd0-0x2c8750: CodeWarrior runtime, Sony libgraph/libdev/libmpeg/libipu,
  EE kernel syscalls, SIF/RPC/file I/O, IOP module loading, then newlib libm/libc.
- **EE-only instructions**: 2,211 of 4,716 functions contain 128-bit `lq`/`sq` (14,483 uses,
  mostly ClVector copies), VU0 macro (COP2, 1,005) or MMI (485). Stock Ghidra 11.4.2 has no
  R5900 language -> needs the ghidra-emotionengine-reloaded extension (v2.1.34 is the last
  build for Ghidra 11.4.2).

### Ghidra projects
- Ghidra add-on ghidra-emotionengine-reloaded v2.1.34 installed into
  `<tools folder>\ghidra_11.4.2_PUBLIC\Ghidra\Extensions` (approved 2026-11-20).
- `<tools folder>\ghproj\lotr_ps2` - SLUS_205.78, language `r5900:LE:32:default`, ELF
  loader (symbols + .relmain applied), full auto-analysis in 95 s. `tools/ghidra/LotrReport.java`:
  **4,718 functions, all 4,718 decompile, 0 undecodable bytes, 0 error bookmarks.**
- `<tools folder>\ghproj\lotr_xbox` - Default.xbe imported as raw x86 and laid out by
  `tools/ghidra/XbeLayout.java` (stock Ghidra has no XBE loader; 40 sections, entry 0xfb71d,
  game .text 0x12000-0x114ac0 = 1.06 MB; D3D/DSOUND/XACT/Bink/WMA library sections after it).

### Script blob = a serialized Lua heap (confirmed in the decompiler)
- `ClScriptVM::SetScriptData(uchar *p)` (0x1ce9a0): `p[0]` = count, then `count` offsets of
  pointer slots, then the image. Each slot holds an image offset (-1 = NULL) and is patched to
  an absolute pointer. **The image starts with a complete `lua_State`** (`mpState`), so the
  globals table, functions (Protos with compact bytecode), constants and strings are a
  snapshot made offline by Stormfront's tools. Then `stacksize = 500`, the C-function table
  `m_aLibFunctions` is plugged in, debug hooks optional.
- Port: same fix-up loop, a `lua_State` layout matching the 32-bit image (keep game structs
  at original layout, as in an earlier port's vmem), the modified VM on top. A Python dumper for
  the snapshot (Protos -> disassembly) is the next tool.
- Lua bindings are registered by name strings ("@GenerateGibs" on PS2; each name also
  appears once in the XBE) -> the ~480 bindings can be matched PS2 <-> Xbox by name.

### TooTawersRecomp built and running (test oracle)
- Cloned (depth 1, ~160 MB) into `recomp/` (git-ignored). Python deps (capstone 5.0.7, pefile)
  in a local venv `recomp/.venv` - nothing installed system-wide.
- `generate.py` on our Default.xbe: 38 generated C files, 8,721 ABI entries (670 thiscall).
- Builds with **MSYS2 UCRT64 GCC 16.2** (README asks for llvm-mingw clang; not needed) after a
  local patch: upstream v2.0.3 `twotowers_manual.c` lacks the `extern void sub_X_gen(void);`
  lines that tell the generator to keep the original bodies of 5 wrapped functions (the
  allocator 0x0E6B50, POOL_WRAP'ed 0x0E6BD0/0x0E6CE0/0x0E6D30, and 0x11AF30). Added them
  (marked "lotr-vita local patch"). Re-apply after any re-clone.
- `recomp/build/twotowers_recomp.exe` + `twotowers_recomp.ini` (`[Paths] game_dir` =
  `disc/xbox`, no copy needed). 40 s smoke run: loads `ui\startup.bff` via ClMissionLoader,
  60 fps with D3D11, video streaming and sound, no errors. `TT_GAMELOG=1` echoes the game's
  own debug printf lines - useful for naming Xbox functions.

### Phase 0 continued: function matching and the script dumper
- `tools/formats/match_bindings.py`: the Lua binding registration table (500 x
  `{char name[36], u32 fn}`) exists in both exes -> all 500 bindings paired PS2 <-> Xbox.
- Xbox Ghidra project repaired: `SeedFunctions.java` (TooTawersRecomp's 8,980 function
  starts; 4,589 -> ~8,500 functions) and `FixNoReturn.java` (21 functions wrongly marked
  non-returning, e.g. the arg-count check 0xb4520 and the allocator 0xe6b50, had truncated
  ~1,050 callers; 2,497 call sites repaired). Sanity yardstick after the fix: true binding
  pairs have x86/MIPS size ratio 0.47-0.80 (median 0.70).
- `tools/formats/match_funcs.py` (+ `ExportGraph.java`): bindings + unique strings +
  anchor-aligned call lists + vtables -> **731 of 3,648 portable PS2 functions paired**
  (`tools/ghidra/ps2_xbox_map.csv`). Remaining matching is done per class during porting
  (wrong pairs are caught by the oracle tests anyway).
- Scripts fully decoded (docs/lua-vm.md, `tools/formats/luadump.py`): asset tag 400 in every
  level bundle; serialized Lua 4.0 heap with stock structure layouts, float numbers and a
  53-opcode compact instruction set (3 stock opcodes removed, 6 disabled, 7 added incl.
  LIBCALL). All 15 levels (+ PS2-only 98NLC) decode on both discs; PS2 and Xbox snapshots
  have identical contents (counts), different layouts.
- **Oracle harness working** (docs/verification.md): `tests/oracle/oracle.c` runs inside the
  recomp build (local patches: `tools/recomp_patches.py`). First test `lua_table`: the
  script snapshot of each Xbox level is loaded into guest RAM, every global name + 2,000
  random hashes go through the original luaH_getstrfast/luaH_getstr and through
  `src/game/script/ltable.c` (first ported code, on `src/game/vm.h`): 14/14 levels, ~57,000
  cases, 0 different. It also exposed two wrong weak matches (fixed; verified pairs now in
  `tools/ghidra/verified_pairs.csv`; matcher now 708 pairs).

## Phase 1 (from 2026-11-20)
- CMake project + platform layer (from an earlier port). `src/game/bundle.c` (ClMissionLoader):
  agrees with `tools/formats/bff.py` on all 162 bundles. **Bundles are per hero**, not per
  language: format strings @946-@949 = `.bfa .bfl .bfg .bfi` for ClGameConfig::getHero()
  1-4 (presumably Aragorn, Legolas, Gimli, Isildur - confirm from the hero enum); `.bff` =
  front end. (The language note in Phase 0 above was wrong.)
- The 29 functions with disabled opcodes are all `create*` Lua constructors (brain
  machines, a shield) used by the offline level builder - never run by the game.
- LIBCALL n calls entry n of m_aLibFunctions = the 500-entry binding table (40-byte
  `{name[36], fn}`), so the bytecode names its bindings by index.
- **Script VM ported** (src/game/script: lvm.c interpreter, ldo.c calls/errors, ltable.c,
  lobject.c), from the PS2 decompile; the run-time VM never allocates. Oracle `lua_exec`:
  all 14 Xbox levels, ~119,000 calls, 0 different. Quirks found: "dirty nils" (PUSHNIL
  writes only the tag, old call-mark values leak into tables), NOT stores 1.0 always,
  GETGLOBAL by hash vs SETGLOBAL by identity, luaD_call on a non-function does nothing.
  The Xbox VM has a separate less-than helper (0xb52b0) where the PS2 one compares inline:
  same bytecode, slightly different VM source.
- `tests/script_check`: port-only run over all PS2 + Xbox level bundles (~520k calls, 8 s);
  scripts call 262 of the 500 bindings.
- **Lua C API ported** (lapi.c); Xbox pairs found by voting over the 462 binding call lists;
  oracle `lua_api`: 3.36 M random calls on 14 levels, 0 different. lua_call is the
  protected call (errors restore Cbase/top, shrink the stack back). Oracle limit: the
  original's sprintf needs the Xbox CRT start-up, so number->text is not compared yet.
- **Binding survey** (`tools/formats/bindings_survey.py`, docs/script-system.md): 383 of
  500 bindings used, 78,165 call sites, all with constant indices. Bindings are thin
  wrappers around CAnimMachine/CBrainMachine (state-machine construction: ~38,000 sites),
  EventManager, MessageManager and object queries.
- **ClScriptVM dispatch decoded**: 25 events (OnTrigger ... OnBreakShield), handler table =
  global named like the object (`obj+8`), protected lua_call; argument layouts per event in
  docs/script-system.md. Next: object model, dispatch, MessageManager, state machines.
- **Objects and level start-up ported** (src/game/world): object records = bundle tag 500
  (`{type, name length, name, data}`; Weathertop 336 objects); registry = per-type lists +
  2048-slot linear-probing hash table (CYoGameData +0x00/+0x80/+0x84); GetObj("playerObj")
  returns the player actor; init walk over all types but 12/13 in list order; MessageManager
  = 0x600-message pool, 66 per-type queues, pending list, up to 16 passes; ClScriptObj
  (0x170 bytes) Init = RegisterEventHandlers + OnInit (event 21). PS2 and Xbox object
  layouts differ (CodeWarrior vs MSVC), so engine objects are native structs in the port
  (docs/port-architecture.md). Oracle `script_dispatch`: 14 levels, 4,154 registrations +
  13,776 event calls, 0 different. `world_check`: all 60 PS2 level bundles start (objects,
  handlers, OnInit run) with 0 script errors.
- Next: ASManager / BSManager InitMachines (OnInitAnimMachine / OnInitBrainMachine, the
  CAnimMachine / CBrainMachine construction bindings - ~38,000 call sites).
- **State machines (construction) ported** (src/game/world/machine.c): ASManager/BSManager,
  CAnimMachine (64 states, 64 masks, conditional + general rules, 64x64 transitions),
  CBrainMachine, CStateRule bytecode parser, StateBranch, and the 13 construction bindings.
  OnInitAnim/BrainMachine run immediately from Init (MessageManager::HandleMessage).
  Oracle `machine_build` (the original builds the same machines with its real code):
  14 levels, ~9,400 states / ~22,000 rules / ~141,000 transitions, 0 different. Found on
  the way: (1) an original out-of-bounds index - AddTransition with a target id >= 64 writes
  into the next row of the 64x64 table, and the shipped scripts do it (port indexes the
  table flat like the original); (2) PS2 single vs Xbox x87 extended precision in branch
  normalisation (1 ulp, 31 cases). Binding numbers are identical on PS2 and Xbox (same
  500-entry table order).
- Next: machine evaluation per frame (CStateRule::EvaluateRuleFull/AND/OR/NOT, CAnimMachine
  EvaluateStateRules / ChangeStateCallbacks, CBrainMachine::Evaluate) - needs the actors'
  inputs; then EventManager / actors.
- **State-machine evaluation ported** (src/game/world/machine_eval.c): CStateRule bytecode
  interpreter (AND [ ], OR ( ), NOT < >, input bits of a 64-bit mask), SfRandf (fixed-seed
  LCG 0x58cd5d1b, x 0x19fb4787 + 0x37ed14ff), branch pick (prob 1.0 skips the RNG), special
  targets 0x65/0x66 next, 0x67 stay, 0x68 previous; anim state / general rules and brain
  evaluation; state-change messages (type 9 anim / 10 brain, kind 0 enter / 1 exit / 2
  update). Data checks over all 96,963 rules: max bytecode 24 bytes, no unknown input
  (PS2 and Xbox would differ on input 64), 32,229 rules end with the 0x21 byte = a test of
  input 33. Oracle `machine_eval`: 480,000 evaluations on 14 levels, 0 different.
- Next: the actors that feed the machines (CAnimObj / CActor inputs, EventManager) and the
  per-frame update of CYoGameData.
- **Brain state controller ported** (src/game/world/controller.c, docs/actors.md): the bridge
  from an actor's 64-bit inputs to its brain machine (state timers, random limits,
  persistent / per-frame / off-screen input masks from the exe). Oracle `brain_ctrl`: 14
  levels, ~436,000 frames, 0 different (x87 extended vs PS2 single precision in the random
  limit checked exactly, ~19,000 cases). Found: CActor +0x494 is a pointer to a status word
  (bit 15 = controllers paused), not a flag; the PS2/Xbox actor vtables differ in slot
  numbering (GetHealth +0x9c on PS2, +0x98 on Xbox).
- Frame order of CYoGameData::Update decoded (docs/actors.md); the actor block is ~200 KB.
- The oracle now has its own build folder (`recomp/build-oracle`): another session was
  running the game from `recomp/build`.
- **Service framework + timers/countdowns ported** (src/game/world/service.c) and the frame
  loop skeleton (`world_update`: object updates, deferred messages, services). MotionManager
  is only a front end that files service requests; 42 service classes (~87 KB) do the work.
  Headless scenarios pass (`tests/services_check`); oracle comparison comes with the motion
  services. Found: the Xbox build uses the x87 fsin/fcos where the PS2 build uses its own
  SfSinf/SfCosf polynomials - the port uses standard sinf/cosf; float policy written down in
  docs/port-architecture.md (exact for integers/state, checked or tolerance-bounded for floats).
- **MoveToInTimeService ported** (src/game/world/service.c) with the object transform
  (src/game/world/transform.c: SetPosition / SetRotation and the rotation-plus-position
  matrix). Oracle `move_to`: 13 levels, 3,000 requests and ~112,000 frames each, 0 different.
  Found: on the Xbox about 0.6% of moves end one frame earlier than on the PS2, because the
  "time is up" sum is done in extended precision there (checked exactly). The original adds
  each frame's step to the current position (not an interpolation) and counts the frame's
  time twice in the finish test; easing values other than 0 / 1 never move.
- **RotateToInTimeService and FollowService ported** (src/game/world/service.c). Oracle
  `rotate_to` and `follow` on every level (docs/verification.md). Found: the Xbox handlers
  for these services are only reachable through a table of handler pointers (0x17b058), so
  Ghidra had not marked them as functions; tools/ghidra/DumpFuncs.java now creates a function
  at a given address when none exists. An object's rotation carries a 4th value that is
  always 1 (it shows up in the turning "speed" when a turn wraps round through 180 degrees).
  FollowService::CreateRequest never sets its target-point pointer, so the original reads a
  leftover value when there is no target object; the port uses "no point" instead.
- **ComponentMotionService + MotionManager (Move, Bump, Stop, Update) ported.** Oracle
  `comp_motion` on every level (docs/verification.md). The full table of the 39 service
  slots is in docs/actors.md. Found: MoveForwardService and FaceService are never requested
  anywhere in the game (dead code, not ported). MotionManager::Move does not end the
  previous movement, Bump does; "stop" only zeroes the motion, the request lives on.
- **ComponentRotationService ported** (filed by the EventRotate binding). Oracle
  `comp_rotation` on every level, 0 different; it also confirmed Xbox 0xc0230 as its handler.
  Motion services ported so far: Timer, Countdown, MoveToInTime, RotateToInTime, Follow,
  ComponentMotion (+ MotionManager), ComponentRotation.
- **Shake, Wobble and Jostle services ported** (src/game/world/service.c), with MotionManager
  Shake / Wobble / Jostle. Oracles `shake`, `wobble`, `jostle` on every level, 0 different.
  Found: these three never move the object; they write an extra "offset" matrix that sits on
  top of it (CEngineObj PS2 +0x10 / Xbox +0x20, starts as the identity) and put the saved one
  back at the end - but "stop" ends them without restoring it. The Xbox computes 2 pi and
  pi/180 once at start-up into globals; the oracle has to run those initializers. Jostle's
  tilt peaks at 3 degrees divided by pi (the original divides once more by pi).
- The remaining motion services wait on other classes: ThrowMotionService uses CAnimObj's
  model orientation, FaceZService is the hero's facing / sword-stab logic (ClPlayer, CActor).
  Noted in docs/actors.md; next in the port order are the EventManager actions.
- **First EventManager bindings ported** (src/game/world/events.c): Trigger, ObjGetPosition,
  Activate, Deactivate, Wait, MissionTimeWait, GetGlobal, Bump, Lock/UnlockHeading,
  Enable/DisableZLockHeading. Oracle `events` calls the real Xbox binding functions on the
  same script state: 14 levels, 20,000 calls each, 0 different. Found: most "Event*"
  functions are one-liners onto the services / messages (Wait = a timer on the current
  script object; Bump = a deferred message 0x33 carrying a float); Enable/DisableZLockHeading
  do nothing in the shipped game; ObjGetPosition does not check for an unknown name.
- **Second batch of bindings** (events.c): GetRotation, GetHeadingObj2Obj, Random,
  SetRenderOffset, SetAlpha, SetRenderable, SetInvisible (+ CEngineObj SetRenderable /
  SetAlpha). Oracle `events` now covers 14 bindings: 14 levels, 20,000 calls each, 0
  different. Found: the heading between two objects is a cheap "which eighth of the circle"
  approximation on both PS2 and Xbox; SetAlpha does nothing on plain engine objects; many
  script objects have no name at all (found by hash only); more Xbox start-up constants
  (180/pi, pi/180, 2 pi) the oracle has to initialize first.
- **ClAlphaFadeService + the AlphaFade binding ported** (the 11th service). Oracle
  `alpha_fade` on every level, 0 different. Found: the fade's end triggers the object even
  with trigger number 0, and its final value is not clamped. The remaining frequent
  bindings of this kind (PauseEveryone / UnpauseEveryone, ObjectGoto, SetMotionState) work
  on brains / animation controllers and wait for the actor classes.
- **CBrain started** (src/game/world/brain.c/h): layout, constructor, Update, AddTarget, the
  target setters, Pause / Unpause / Stop, WantedTarget, MaxAttackers, ClSpecificTargetWeighting.
  Oracle `brain_update` against the Xbox CBrain::Update (0x54450): 14 levels, ~290,000 frames,
  0 different. The actor now points to its brain (+0x494) instead of a stand-in status word.
  Found: the player-distance limit (ClPlayer::acceptableDist2Player) is not in the exe data;
  it is set while the game runs. Actor dependency map: docs/actors.md.
- **CBrain::HandleMessage ported** (src/game/world/brain.c, with SwungAt and the follower
  count). Oracle: ~145,000 random brain messages inside `brain_update`, 14 levels, 0
  different (Xbox handler 0x552d0). Found: message 0x1d does not replace a pending "swung at"
  reaction; the follower count uses the body's type number as a mask of object lists; the
  "beside / behind the leader" test only fires within 15 degrees of the leader's heading.
  Not yet: the BrainFollowService request of message 0x25.
- **CBrain::BrainsCommunicate ported**: followers of the same leader share out its left /
  right side. Oracle `brains_comm` against the Xbox 0x54e70: 20,000 synthetic rounds, 0
  different. Found a bug in the original: its distance tables are written one slot off. With
  three or more followers of one leader the Xbox build overruns into its group count (crash
  in the oracle); the PS2 build overwrites its own right-hand distances instead (ported).
- **Service leftovers ported (services-rest)**: ThrowMotionService, FaceZService (the hero's
  facing, LockToTarget and the sword stab with GetStabPos / StruckByWeapon), BrainFollowService
  + CBrain message 0x25. The oracle now builds the game's real ServiceManager (global 0x46c870,
  allocateServices 0xc7b20), which also let the Wait / MissionTimeWait / AlphaFade / Lock /
  UnlockHeading bindings be compared. Oracles `throw`, `facez`, `brain_follow`, `svc_bindings`:
  14 levels each, 0 different (docs/verification.md). Found: the PS2 and Xbox sword stab differ
  (the Xbox only slides the hero to a downed target at the same height and stops on +0x49c bit
  13 - the port follows the Xbox); GetStabPos's sideways offset is multiplied by 0 in both
  builds (the sword point is the target's position); the throw path keeps the object 3 units
  off its path point, turned with the model; ClPlayer state the heading code reads waits in
  `player_state`, the animation controller's parts in `anim_hooks` (service.h). Not done:
  ClTargetDetector.
- **ClTargetDetector ported** (src/game/world/target.c, 22 functions + CBrainTargetingInfo /
  ClSpecificTargetWeighting helpers): the per-frame target choice for every attacker - fitness
  per target, shared attack slots, bumping, candidates, attack-position pushes. Oracle
  `targeting` on the game's own detector object (Xbox 0x411510): 14 levels x 2,000 random
  groups x 3 passes, 0 different; `negotiate` 100,000 cases, 0 different. Found: the Xbox
  detector is a reworked version of the PS2 one (tweakable globals, a new NegotiateAttackPos,
  different encounter weights) - the port follows the Xbox; an original quirk where a rejected
  target leaves its predecessor's distance for the closest-enemy test. ClEncounter itself,
  the enemy database lookup and path-room routes are reached through `encounter`,
  `enemy_record`, `nav_route` (target.h) until those are ported.
- **Brain services ported** (src/game/world/ai_services.c): Range, Dir, Death, DetectTarget,
  BrainAnim, BrainMaintainAnimState, FaceLastDetected (+ CBrain::Face) and BrainGoto with both
  CreateRequests (which also file the PathFind request). Oracle `ai_services` on the game's own
  ServiceManager: 14 levels x ~3,000 requests, 0 different. Both builds behave the same here.
  Added MessageManager's next-frame list (DeferFrameMessage / SortNextFrameList). Still open:
  PathFindService's handler - glue around the path rooms, to be done with the navigation code
  (branch claude/gracious-cerf-444a39 has PathMapManager / CPathRoom / PGPathFinding).
- **Formats branch merged** (2026-11-22, on request): `tools/formats/*` and
  docs/formats.md are on master; the formats session is archived.
- **Animation player started: key sampling** (src/game/anim/keys.c). The animation code is
  ~80 KB: ClNoamFigure (26 KB, timing / blending / bone poses), the per-bone sampling and
  pose templates (19 KB), ClNoamController (9 KB, the front end CAnimObj wraps),
  ClNoamFigurePs2 (13 KB, mostly PS2 drawing), CAnimStateController (2.7 KB). Xbox
  SampleQuaternionStream is 0x18270 and SampleTranslationStream 0x27b70 (found through the
  1/32768 and 1/128 constants at 0x170330 / 0x1707a0); both take the PS2 arguments. Oracle
  `anim_keys`: 4,000,000 random samples, cursors identical, values within the float policy,
  0 different. Found: the cursor check reads the key in front of the stream when the cursor
  is 0; rotation search is `time < key`, translation `time <= key` (equal ticks give 0/0);
  past the last key only the rotation blend is clamped.
- **Skeleton pose ported** (src/game/anim/pose.c): per-bone rotation (one animation, or two
  blended with ClQuaternion::fastSlerp) and translation (lerp), and the bone matrices down
  the hierarchy, `skin = InvBind * R(q) * T(t) * Bind * skin(parent)`. The Xbox is not
  templated like the PS2: one generic per-bone rotation 0x2bcd0 (15 arguments) and
  translation 0x2c640 (11), called by fixed-flag wrappers 0x2dff0-0x2e450 that a per-bone
  table at figure +0x5e4 points to; the hierarchy is 0x2ca60. Xbox figure fields: anim
  set +0x58, states +0x94 / +0xd8 (0x44 bytes each; PS2 0x50), blend counters +0x520 /
  +0x524, state count +0x528, speed +0x534, bone matrices +0x5e0. Its translation-matrix
  rows come from a start-up identity at 0x2011a0 (initializer 0x109a90). The Xbox builds
  the rotation with the approximate reciprocal `rcpps`; the recompiled reference (and the
  port) use an exact 1/x. Oracle `anim_pose`: real animation sets of all 14 levels, 0
  different. Lip lock, head tracking and the back-bone twist: see below.
- Animation playback (ClNoamFigure StartAnimation / BlendAnimation / UpdateTime /
  UpdateBlending; Xbox 0x29da0 / 0x2a200 / 0x28310 / 0x28600, PS2 0x19b420 / 0x19a270 /
  0x199d10 / 0x199ba0): src/game/anim/figure.c. Blend start time has four modes (given
  tick, same fraction, one minus the fraction, same tick). Frame ticks = elapsed x speed,
  worked out in x87 precision on the Xbox (20 x 1.3 gives 25; the PS2's single precision
  gives 26) and cut like MSVC __ftol (low 32 bits of a 64-bit cut, 0 out of range). The
  recomp overrides 0x28310 to carry tick fractions (a frame-rate fix), so the oracle calls
  the original sub_00028310_gen. Checked on 14 levels: 0 different.
- Lip lock (PS2 BlendLipAnimation 0x19b230, Compute{Quaternion,Translation}ForBoneLipLock
  0x1a1700 / 0x19fd20; Xbox start 0x2a0a0, jaw wrappers 0x2c4f0 / 0x2c9a0 = the generic
  0x2bcd0 / 0x2c640 with flag 11): src/game/anim/lip.c. What earlier notes called the
  figure's "overlay" (+0x04..+0x30, stream table +0x54) is this lip animation. It drives
  only the two jaw bones (bone-index lists of kind 4 and 5, Xbox 0x25450 =
  ClAnimBin::getBoneIndex); it fades in over `length` ticks as a real slerp from the body
  pose (Xbox 0xf8680, PS2 ClQuaternion::slerp; threshold 1 - cos <= 1e-6 gives a linear
  blend), replaces it, and fades back out once it reaches its end. The jaw lists always come
  from the first set, the keys from the set picked by bit 15. ConfigureBoneJumpTable
  (0x2e6d0) gives both jaw bones these functions when the lip animation is on, figure
  byte +0x5e8 is clear and at least one of the two jaw lists has exactly one bone (not
  ported yet; it comes with the per-bone function table). Oracle `anim_lip`, 14 levels: 0 different.
- Head tracking (PS2 ComputeQuaternionForBoneHeadTracking 0x1a1280, calculateHeadBoneQuat
  0x1966a0, calculateBoneLimit 0x196560, canDoHeadTracking 0x1955a0; Xbox 0x2bcd0 flag 13,
  0x28ff0, 0x29970, 0x29c40): src/game/anim/head.c. The head is the bone of kind 8; the
  skeleton's head block (ClAnimBin 0x25690: limits in degrees min x/y/z, max x/y/z, a
  maximum turn rate, forward and up axis codes 0-5 = +x/+y/+z/-x/-y/-z) says how it aims.
  The aim builds a look-at frame (the "up" helper is always world z), takes it into the
  head's space (rigid inverses of the world matrix and the parent's skin matrix, then the
  inverse bind), reads it as angle x axis and accepts it only inside the limits; the result
  is then clamped to +-90 degrees about x and +-60 about y / z and, oddly, used as the axis
  of a one-radian turn (both platforms). The head then turns from last frame's rotation
  (figure +0x74) no faster than the maximum rate per tick (a linear blend). Figure fields:
  +0x64 head position, +0x74 last rotation, +0x84 world matrix; the character
  (ClNoamController's client, figure +0x550) supplies flag bit 9 (+0x124), a "frozen" byte
  (+0x464) and the target (CActor::getHeadTargetPos 0x81cc0, ported with CActor). The
  Xbox's degree factor 0x201178 is set at start-up (0x109930) as float pi x float 1/180,
  one bit above the nearest float to pi/180. Oracle `anim_head`, 14 levels: 0 different.
- Back bones (kind 6, one or two bones): two effects in the per-bone rotation (Xbox
  0x2bcd0). The attack twist (flags 14 / 15, one per animation, the PS2's templated
  ComputeQuaternionForBone variants): the sampled rotation is made a matrix (0xf8080),
  turned about one axis (figure +0x88: 0 = +x, 1 = +y, 2 = -z, 3 = -x, 4 = -y, 5 = +z;
  0x24030 / 0x2b590 / 0x2b680) by the angle at +0x8c, and turned back into a rotation
  before the two animations are blended. The hit recoil (flag 12, PS2
  ComputeQuaternionForBackBone 0x1a0240): the first back bone's rotation times the
  character's CActor::StruckBackAngleCalc rotation (+0x514), after lip lock and before head
  tracking. src/game/anim/pose.c (twist), head.c (recoil). The axis and angle come from
  canDoAttackRotation (Xbox 0x2af70, PS2 0x195860), which aims the upper body at the attack
  target (melee: straight at it; ranged: a throwing arc) and needs the character; it is
  ported with CActor. Oracle `anim_twist`, 14 levels: 0 different.
- Per-bone setup (ConfigureBoneJumpTable; PS2 0x19e800, Xbox 0x2e6d0, rebuilt from the
  figure's "changed" callback): src/game/anim/bones.c. Each bone gets one of: the plain
  per-bone functions with the state count and loop flags fixed at that moment (Xbox
  wrappers 0x2dff0-0x2e3f0), the rest rotation / no translation when the playing animation
  has no keys for it (one animation only), lip lock on the jaw bones when the lip animation
  is on and a jaw list has one bone, the hit recoil on the back bones, the attack twist on
  the back bones (0x2e450-0x2e690; with two animations only when the second one twists),
  head tracking on the head bone (the character allows it, the debug switch 0x18d2d8 is on,
  an animation without bit 15 plays), and never a translation for bone 0 (the root moves
  through CalculateRootBoneTranslation). Figure byte +0x5e8 turns all the special bones
  off. Found: the Xbox's plain wrappers always pass "forward" to the samplers (only the lip,
  back and head ones pass the real direction); the PS2 passes it everywhere. It only
  steers the key search, so the port keeps the Xbox's choice. Oracle `anim_bones`: the two
  tables compared bone by bone during random playback, and every bone posed through both;
  14 levels, 0 different (the attack-twist branch needs the character and is not reached).
- Root-bone movement (CalculateRootBoneTranslation; PS2 0x197520 is 6 KB, the Xbox 0x286b0
  only 1.3 KB): src/game/anim/figure.c anim_figure_root_motion. Each frame the root bone's
  translation is sampled (Xbox 0x27f50, with the state's own bone-0 key cursor) and the change
  since last frame (the state's +0x20, overwritten every frame) is added, times +0x538, to
  +0x540; the character moves by that. A looping animation that wrapped round this frame
  (status 1) adds (end - last) + now - start, played backwards (end - now) + last - start
  (sic: the original's order, which gives the opposite sign), with start sampled at tick 0
  and end the +0x30 sampled when the animation started. With two animations the two
  movements are blended by blend time / blend length. ClNoamFigure::Update (Xbox 0x2b420)
  runs: clear both states' status, +0x52c and +0x90; UpdateTime; UpdateBlending;
  UpdateTriggers (0x2a610); the sound triggers of state 0 (one animation) or state 1
  (0x2ab50); this; then canDoAttackRotation for both animations when the set has back
  bones. Oracle `anim_root`: 14 levels, 0 different.
- Animation triggers and ClNoamFigure::Update (PS2 UpdateTriggers 0x1995e0,
  updateSoundTriggers 0x198e80, Update 0x19a130; Xbox 0x2a610, 0x2ab50, 0x2b420):
  src/game/anim/triggers.c. Per frame: "end reached" / "within 50 ticks of the end" for
  each state, "blend done" (anim -1), the animation's data triggers whose tick was passed
  (collected first into the figure's list at +0x11c, 16 bytes each, no bound check in the
  original: the port stops at 63), then for the newest animation its sound triggers (a
  random one of each entry's sounds, at a random volume between two limits, with SfRandf
  0xf8980 kept unrounded), its single marked tick (header +0x24, 0xbbbb = none) and its
  list of marked ticks (+0x26 / +0x28). The tick window is [last tick, this tick); after
  a wrap only the ticks below this tick count (sic), and the comparison is unsigned, so a
  blended-in animation whose time went negative counts as wrapped. The sound entries'
  offsets are from their table, not the animation header. Every trigger goes to
  ClNoamController::HandleAnimTrigger (Xbox 0x25e80), which turns it into a message of
  type 0x2d for the character (sub-type 2, 1, 10, 3, 4-9 for trigger types 0-9) through
  the MessageManager (0xc7690); that is the controller's part. An animation playing from
  an empty slot (blends allow it) makes the original read an animation header at address
  0, which the real Xbox does not map, so the game never does it; the port stops there.
  Oracle `anim_update` (the whole Update, triggers read back from the Xbox message pool):
  14 levels, 0 different.
- ClNoamController core (PS2 Update 0x1bf160, GetPosition 0x1bd850; Xbox constructor
  0x26a30, Update 0x26ae0, GetPosition 0x25a80, attach 0x26140, detach 0x261c0, clear bard
  attachments 0x26210): src/game/anim/controller.c. Controller fields (Xbox): +0 the
  character, +4 the figure, +0x10 draw matrix, +0x50 facing (about z), +0x54 Euler
  rotation, +0x64 position, +0x74 32 attachments {object, bone u16, bard u16}, +0x174 their
  count, +0x178 linked-animation flag with its start / end positions +0x17c / +0x18c and
  animation +0x1a0. GetPosition: during a linked animation the position is the blend of
  its two positions by the figure's blend time / length (clamped 0..1); then, if the
  figure gathered any root movement (+0x540), it is turned by R(rotation) R(facing about z)
  and added to the position, and the figure's total reset to (0, 0, 0, 1). Update: no
  character, or one with flag +0x110 bit 15 (PS2 byte +0x101 bit 7): just the figure's
  update; otherwise the position before and after it, and every attached object with flag
  bit 3 or 9 (+0x124 Xbox, PS2 +0x114) moved by the difference through SetPosition. The
  recomp's own 0x26ae0 only adds a timing log. Not yet (they need the character):
  HandleAnimTrigger 0x25e80, the linked / bard animation setters (0x27720 ends a linked
  animation with an "end" trigger), drawing. Oracle `anim_ctl`: 14 levels, 0 different.
- CAnimStateController (PS2 0x128e60-0x1298d0; Xbox Update 0x53170 + 0x53202,
  SetAnimMachine 0x53560, ForceState 0x53000, Input / testInput 0x53090 / 0x53130):
  src/game/anim/animstate.c. Xbox layout: +0 time limit, +8 inputs, +0x10 last evaluated,
  +0x18 / +0x1c rule-callback arguments, +0x20 machine, +0x28 parry animation, +0x2c wait for
  input 11, +0x30 previous state, +0x38 inputs at the change, +0x40 animation controller,
  +0x44 state, +0x48 time in the state, +0x4c / +0x50 lock-out time and inputs, +0x58
  remembered inputs, +0x60 the character. Per frame: input 33 past the transition time,
  input 30 past the state's own limit (CAnimState +0x10), evaluate the state rules (every
  frame on screen or for the player; off screen only for the inputs that matter there), then
  on a change start the new state's animation through CAnimObj::SetNextAnim (0x86580, only
  if the first animation set has it) with blend length = transition time / speed, start =
  transition start / speed and speed = state speed x (base + var x (2r - 1)) from the
  character's +0x30c / +0x310 (PS2 +0x310 / +0x314; three separate random numbers; a speed
  outside 0.1-10 becomes 1). Special animation ids: 1001 / 1002 linked animations (not
  ported: CActor), 1003 the next of five parries (152 153 154 196 197; index += 1 +
  (int)(3.99 r), global 0x410a08), 1004 the last parry again, 1005 no new animation. Fixed on
  the way: MessageManager::AnimStateCallBack (message.c) had target and sender swapped (the
  machine gets the message, from the animated object; both builds). Oracle `anim_state`
  (every anim machine of the level driving a controller and a real figure): 14 levels, 0
  different.
- ClNoamController::HandleAnimTrigger (Xbox 0x25e80) -> MessageManager 0xc7690: every
  figure trigger becomes message 0x2d for the character (kind at +0x30: trigger type 0 -> 2,
  1 -> 1, 2 -> 10, 3-9 unchanged; +0x34 the frame counter 0x4b8b94, +0x38 value, +0x3c anim,
  +0x40 data, +0x14 vector, +0x24 sound, +0x28 / +0x2c its word and volume). Nothing at all
  without a character (checked first); none for an animated object (+0x124 bit 8) under
  script control (+0x464) unless it is the player; an "end" ends the linked animation it
  belongs to and is dropped for any other while one runs; foot triggers (4 / 5) also set the
  character's foot height (0x81b60, with CActor). src/game/anim/controller.c; the Msg struct
  gained the `trig` fields. Oracle `anim_trigmsg`: 0 different.
- CAnimObj core (PS2 0x128130-0x128c20; Xbox Update 0x86680, HandleMessage 0x86160,
  SetPosition 0x865d0, SetNextAnim 0x86580, Set/GetModelOrientation 0x86610 / 0x86630,
  SetShadows 0x86660; the same offsets on both): src/game/anim/animobj.c. Update (active =
  +0x101 bits 4 and 6): the hit timer +0x448 += dt; the controller's update with the frame in
  whole ms; the position moves by the controller's change times +0x444 (only beyond 1e-4);
  the controller faces rot.z + pi unless +0x464; +0x100 bit 3 cleared. HandleMessage
  (nothing while +0x464 or +0x465): 0x2b -> +0x440; 0x2d "end" of the playing state's
  animation (or its linked / parry state, or while it waits) -> anim input 11 and, at most
  every 0.2 s (a double) and not for the player, the brain's message 0x2d (brain input 5);
  "near the end" the same without input 11 and not for wargs; a data trigger of kind 4 sets
  +0x466; 0x30 -> SetAnimMachine(sender, i0c); then ClGameObj::HandleMessage (0x8c4a0: damage
  messages 0x34-0x36, then ClScriptObj's), a hook until ClGameObj is ported. Not yet: Init
  (builds the figure from the character's assets), UpdateBoundingInfo, the matrix copy under
  script control, message 0x2e (SetMatrix), drawing (all but drawing since done: "CAnimObj
  finished" below). Oracle `anim_obj`: 14 levels, 0 different.
- ClGameObj (PS2 0x27fa60-0x2804c0; Xbox applyDamage 0x8c6b0, Die 0x8c5a0, Ressurect
  0x8c690, SetActive 0x8c550, HandleMessage 0x8c4a0, Init 0x8c470; vtable 0x172378 with
  GetMaxHealth 0x61270 / SetHealth 0x61250 / Die +0x90 / applyDamage +0xa8):
  src/game/world/gameobj.c. Xbox fields: health +0x2fc (PS2 +0x300), max +0x300, the
  ClDamage service while damaging +0x3b4, a last-stand partner +0x3c0 (damage then stops at
  1 health and the partner gets Trigger 1). applyDamage: nothing at 0 health; with flag
  +0x100 bit 2 never below (int)(max x 0.1); at 0 a prop Dies (virtual), a character gets
  anim and brain input 1 (its death states) and loses +0x100 bit 5; then message 0x16
  (killing blow) except for a type-3 character with +0x49c bit 13. Die (skipped for flag bit 0
  or 2): health 0, the enemy record's destroy particle / sound / explosion, message 2 (OnDie).
  HandleMessage: 0x34 BeginDamaging (one ClDamage request at a time, from the sender), 0x35
  EndDamaging (that service's requests of this object marked dead, except die condition 1),
  0x36 SingleDamage (applyDamage), then ClScriptObj's. PS2 / Xbox differences (port = Xbox):
  the floor spares kind 6 on the PS2 only; the Xbox Die checks the two flags; the PS2 always
  sends 0x16. ObjClass gained `die` / `apply_damage`; CAnimObj's messages now go on here.
  Not yet: the particle and sound of a death (hooks), dropPickup, bardCollisionUpdate,
  setEnemyStatsFromID. Oracle `gameobj`: 0 different.
- CActor started (src/game/world/actor.c). Xbox vtable 0x1741c0 (the warg's 0x1743c8 only
  replaces Update): Init 0x82d70, Update 0x843f0, HandleMessage 0x85340, Die 0x838e0,
  Ressurect 0x80e50, GetMaxHealth 0x82670, applyDamage 0x84220. (0x174980, which also
  overrides Die / applyDamage, is a ClGameObj with damage stages and dropped pickups - a
  breakable prop - not CActor.) applyDamage: 1000 for an object with flag bit 0 (unless kind
  6) or the player under the invulnerable cheat (0x43b1c0); the amount times the difficulty
  multiplier (bad guys = type 3: 1.3 / 1 / 0.7 for easy / normal / hard, others 0.7 / 1 /
  1.3), cut toward zero (the code sets the x87 to chop) but at least 1 for a real hit; the
  camera's hurt shake for the player; fire (kind 7) sets it alight (burstIntoFlames 0x840c0:
  not the player, wargs or enemies 0x21 / 0x0b; anim input 0x14; flame particle 3 on up to 8
  bones of kind 7; the timer message 0x37 after the enemy record's fire duration, 15 s
  without one) and anim input 5 (for the player every 10th fire hit, 0x438320); then
  ClGameObj's; a type-2 character's death opens the camera's death view, a type-3 one killed
  while locked to the player sets the kill-award flag +0x526. The recomp wraps 0x84220 for
  its co-op mode (the test calls the original). Oracle `actor_dmg`: 0 different.
- **CActor Ressurect ported** (src/game/world/actor.c, Xbox 0x80e50 / PS2 0x120640): a new
  size from the enemy record's variance (+0x144, through SfRandf), +0x4bc / +0x4c0 / +0x526 /
  +0x538 cleared, the brain paused (anim input 9) when flags +0x49c & 7, else unpaused, those
  flags & 0xfff8c31f | 0x8000, the brain's delay -1, the persistent anim / brain inputs dropped,
  anim input 0x1c and brain input 0xb, flags +0x101 bit 7 off, alpha 1, new Obj2Pathroom (kept
  at +0x4a0) and Obj2World requests (mask 0x8180008e / 0x81800086 for the player, else
  0x80008e / 0x80008c, by smPlayerTrueWorldCol 0x1b0c58), no target, FaceZ to the brain's
  goto point (Xbox +0x308 speed, twice that acceleration; its MotionManager at +0x130),
  DetectTarget and Range requests, ClGameObj's (full health), what hangs on the bones (hooks),
  +0x4ee / +0x3b0 cleared, a bad guy counts as spawned (stats +0x9c), the brain's alert time 0.
  The brain's anim_input now goes to the character's CAnimStateController when it has one.
  Oracle `actor_ress`: 0 different.
- **CActor Die ported** (Xbox 0x838e0 / PS2 0x120a80): the player's closest attacking enemy
  (0x43b1cc) forgotten (timer 0x1b0c50 = 0, distance 0x1b0c4c = 1e8), every request it and its
  attachments own killed (KillAllRequestsOwnedBy 0xc8060), no brain target, MotionManager
  StopAll, brain input 0x2e cleared, ClGameObj::Die, then a bad guy's pickup (hook) or the
  player's death view and HUD off (hook), the flames out, endShieldFlame(1) (0x816a0: the
  shield particle +0x4e4 / flag +0x4ed; objects with +0x114 bit 7 on the shield bone come off
  and get message 0), the particles at +0x4c4 counted by +0x4f8 when +0x4f0 (0x82180).
  Oracle `actor_die`: 0 different.
  After the services merge the pickup drop is ClGameObj::dropPickup (gameobj_drop_pickup).
- **CActor::StruckBackAngleCalc::Update ported** (Xbox 0x82790; the calc sits at CActor
  +0x504: time, tilt +0x508, twist +0x50c, the actor +0x510, the rotation +0x514 that the
  figure's back bone uses). Only while flags +0x111 bit 7: the strength k = (t / 0.15)^2 going
  up, ((0.55 - t) / 0.4)^2 coming back, then 0 (identity unless it has a parent +0x11c); the
  animation set's two recoil axes (set +8 -> +0x14 -> +0x3c: bytes 0-5 = +x +y +z -x -y -z)
  give rotation(k * tilt, axis 1) x rotation(k * twist, axis 1 x axis 2). With flags +0x49c
  bit 17 and a brain target, the original builds a lean toward the target (the 0x189f0 heading,
  kept out of 0.24-0.76 of 2 pi, 0x438300) but multiplies it into a scratch rotation, so only
  its speed limit applies: more than 10 a second (4-D distance from last frame / dt) slerps
  back to that. Oracle `actor_recoil`: 0 different on 5 levels.
- **CActor::Update ported** (Xbox 0x843f0 / PS2 0x1255e0). Flags in Xbox +0x110 terms: bit 13
  (+0x101 bit 5) = its sector is on (ClWorld::isSectorActive 0x434b0: the sector table at
  0x3c35c0, 8 bytes a sector, +4 = on; the port keeps world_sector_off[], all on; ShowSector
  is the script switch, not ported) or +0x464; +0x49c bit 8 = +0x101 bit 7; with bit 12 the
  scene tick (0x42f40, unless a parent with +0x124 bit 9) and vtable +0x34 (0x52520: bit 14 =
  the tick's flag); bits 12 and 14 needed for the rest: the age +0x534, StruckBackAngleCalc,
  the timers +0x528 (runs out: +0x49c bit 6 on) / +0x52c (off), breath (sbBreathing 0x4382e8,
  the enemy record's +0x148 / +0x14c, a head bone: hook), the actor tick count (0x410540),
  +0x110 bit 4 on, the path room (GetRoom; CollideWithDoors from the MotionManager's position -
  the manager sits in CActor at +0x130, so +0x140 is its position, not a separate field - then
  WhichRoomAmIIn when outside and +0x111 bits 3/4/6; OccupyTile; a change sets +0x120 bit 0),
  MotionManager::Update, anim inputs 0x25 (+0x304 > 0) / 0x3a (+0x49c bit 11), the state
  controller's update (0x868f0 = CAnimStateController::Update; not with +0x464 / +0x465 or
  brain flags bit 16), CBrain::Update, the bounding virtuals +0x6c (0x86900) / +0xb4
  (0x8d070) (hook), CAnimObj::Update, the blasts at the position + 3 up (types 9 / 10;
  StruckByExplosion 0x832f0 / 0x834b0: hook), vtable +0x58 (a getter), pickups (0x8f0a0:
  hook), the fire's damage every enemy-record +0x170 s (+0x16c, kind 0, by ClClock::smTimeSec
  0x4b8b9c), the dynamic light +0x4fc (hook), a parent's bounding info. Oracle `actor_update`:
  0 different on 5 levels.
- **Navigation ported** (src/game/world/pathmap.c, step 6 of docs/actors.md): PathMapManager
  (BuildPathRooms, rooms, occupants), CPathRoom (wall weights, tile lines, ClearPath, the
  line / circle wall collision, doors, the occupied-cells overlay) and the path finder
  (PGPathFinding / FindPath with its wall-following helpers and tile / branch pools). Xbox
  addresses: the path code sits at 0x5ad40-0x5f4a0 (no symbols; mapped by structure and the
  recomp's note on the manager at 0x41f428); CPathRoom is the PS2 layout 8 bytes lower from
  the box on. Oracles `pathmap`, `pathcoll`, `pathfind`: 13 levels with a path map, 0
  different (docs/verification.md).
- **World collision started** (src/game/world/collision.c): ClCollisionTriangle (initialize,
  isPointCollision, getInterpolationFactors, minimumPoint), the Xbox world asset's collision
  tree read in place (node 0x60 bytes: box, 8 children, parent, triangle lists by sector;
  3,622 triangles in Rohan 1 = the header count), ClCollision::isPointCollisionAll and
  isSpherePenetratingAll. The PS2 tests the world with VU0 microcode; the Xbox has the same
  logic in C (0x45c10-0x46d90, 0x699c0-0x69aa0), which is what the port follows. Oracles
  `colltri`, `worldcoll`, `worldpen`: 14 levels, 0 different.
- Found on the way: the Xbox truncates float -> int exactly like the PS2 (Ghidra shows ROUND,
  but the code sets the x87 to chop first); its dot products are single-precision SSE, the
  rest x87 - the oracle now models that ("x87 rounding" builds of the tile line and triangle
  test) to explain the few boundary cases instead of widening tolerances. The original
  writes outside its occupied-cells overlay (into the path finder's globals on the Xbox) and
  never checks its branch pool; both are guarded in the port.
- **Moving-sphere collision ported**: ClCollision::isSphereCollisionAll with the triangle
  test (Xbox 0x41450) and its edge test (0x40280: the sphere's path against the nearest point
  of an edge, a quadratic). Oracle `worldsph`: 14 levels x 20,000 spheres, 0 different; the
  edge part is rounding-sensitive (0.1-1.4 % of queries need the Xbox-rounding check).
- **Collision with objects and characters ported** (src/game/world/collobj.c): CCollObj's
  point / moving-sphere / penetration tests against spheres, cylinders and oriented boxes
  (SfIsSphere / Cylinder / OBBCollision), and the object part of the three world queries.
  Oracles `collobj` (1.5 million calls) and `worldcollobj` / `worldsphobj` / `worldpenobj`
  (14 levels), 0 different. Found: the cylinder test returns the normalised hit position as
  its normal; vertical movement makes it NaN, rejected only by the callers' !(t <= 1); the
  penetration walk tests one more object after a wall hit.
- Next for collision: ClSceneRegistration (filing objects into the tree's nodes),
  isSphereIntersection, the actor overrides, and the collision services.
- **PathFindService ported** (2026-11-23), after merging the collision / navigation branch
  (claude/gracious-cerf-444a39) into this one: the goal's room, the room-grid search in the
  master's room, the nearest route door otherwise (through it when the straight line crosses
  it and the way beyond is clear, else its middle), the follower fallback. Oracle
  `pathfind_svc` on the game's own path-map manager: 13 levels x 3,000 requests, 0 different.
  All 12 brain-side service slots (1-0xc) are now ported.
- **Collision services Obj2World, LOS, Camera2World ported** (2026-11-23):
  Obj2WorldCollisionService (0x18: the fall speed, the push-out of a sphere moving from the
  last position to the new one against walls and objects, the ground ray; Collided /
  CollidedPathroomOccupant messages - the object itself is moved only by its Collided handler
  or, falling freely, by SetPosition), LOSCollisionService (0x1b: two rays a unit either side
  of the actor's heading, brain input 0x1e when blocked) and Camera2WorldCollisionService (0x0d,
  empty on the Xbox). Oracles `obj2world` (14 levels x 12,000 frames) and `los` (14 x 5,000),
  0 different. Found: the recompiled game patches 0xb9530 for high frame rates (see
  docs/verification.md); Obj2World never moves an object that hits something.
- **Brain2WorldCollisionService ported** (2026-11-24, slot 0x1a): may the actor step
  forward / back / left / right (or round its target / leader)? Path-room tests (room, ClearPath
  with an occupied overlay, the leader's lose distance, the player's acceptable distance) in good
  rooms, rays outside. Oracles `b2w_room` (13 levels x 5,000) and `b2w_ray` (14 x 5,000),
  0 different.
- **Damage services ported** (2026-11-25, damage_services.c): ClDamage (0x1d, damage over
  time with a decaying rate), ClRadiusDamage (0x24, damage inside / outside a radius every
  second), ClHelmsDeepDamage (0x26, 17TOP1's wall meter -> triggers), ClGradualBurn (0x27, a
  hook into CActor). What they need from unported systems comes through `damage_hooks`
  (TakeDamage, updateGradualBurn, the HUD meter, ClBard, ClClock). Oracle `dmg_services`
  (14 levels, ~77,000 frames each), 0 different.
- Fix (2026-11-25): the sphere-penetration triangle test's normal now follows the Xbox's
  arithmetic exactly (x87 cross terms); a sliver triangle on 17TOP1 had left 3 obj2world
  differences in ~18,000 frames. obj2world and worldpen / worldpenobj: 14 levels, 0 different.
- **Gameplay databases ported** (2026-11-25, src/game/world/gamedb.c): the seven "DBDB"
  assets every level bundle carries - enemies (ClEnemyDB, 0x178-byte records), weapons
  (ClWeaponDB, 0xb0), linked animations (0x6c), blasts (0x4c), pickups, projectiles (0x40),
  upgrades (0x34) - with their defaults and field tables (names, offsets and kinds from the
  Xbox loaders, which spell the names out), getEnemyRecord / getWeaponRecord. world_load_level
  loads them; ClTargetDetector's enemy_record hook now reads them. Oracles `gamedb` (56 bundles,
  byte for byte) and `gamedb_fuzz` (14 x 2,000 altered databases), 0 different.
- Left among the services (at the time): Weapon2World
  (animation player), ClContainer (0x1e, props riding on an object: ClProp, its matrix inverse at
  CreateRequest) and the effect services ClHeatHaze / ClSparks / ClLightGlow (0x1f-0x21,
  rendering / particles). All ported since (the effect services 2026-11-26, Weapon2World and
  ClContainer 2026-11-28: see "The ServiceManager is complete").
- Next for collision: Weapon2World (0x19, 0xbe0d0 / 0x13c900 + HandleOBBCollision 0x13bd70) needs ClWeaponDB, the
  animation player's oriented boxes (ClNoamController / ClAnimBin), StruckByWeapon /
  YourWeaponCollided, blood / spark particles, weapon trails and ClWorldWater.
  ClSceneRegistration.
- **Objects filed into the world tree** (src/game/world/scene.c): ClSceneRegistration
  (register / unregister / tick, its 1000-entry table at Xbox 0x3b1b20), each object's sector
  (a ray down from 10 above, else the "Default" sector), the per-node object lists and
  counts, and the object queries isSpherePenetratingObject / isSphereIntersectionObject;
  also CCollObj::isSphereIntersection (which objects a moving sphere passes through). Oracle
  `scene`: 14 levels x 10,000 operations, whole state compared, 0 different. Found: the
  counts of objects below a node only go down on unregistering, so moving objects inflate
  them (harmless: the queries use them to skip empty branches).
- **The warg's own collision ported**: the only class on the Xbox that overrides the object
  tests (vtable 0x1743c8, character kinds 0x0b / 0x5e). It collides as a row of bodies along
  its length: three spheres for rays, three shifted copies for the penetration and
  pass-through tests (which also note the part hit). Oracle `wargobj`: 200,000 wargs, 0
  different. Game code marks a warg's CollObj with coll_class = COLL_CLASS_WARG, its kind and
  parts (3).
- Collision and navigation are now complete apart from the collision services, which are being
  done on branch claude/sweet-tesla-6a2365.
- **Obj2PathroomCollisionService ported** (2026-11-25, slot 0x17): keeps an actor in a path
  room out of the other objects (pushed apart by mass, or back along an oriented box; a warg
  also checks two spheres ahead along its body) and the room's walls (and those of the room
  behind a door it walked through); Cliffed for cliff enemies running at a cliff edge. The
  Xbox version does not use the animation player: the cliff check reads the actor's current
  motion (+0x160, hook `coll_hooks.current_motion`). Oracle `obj2pathroom`: 13 levels x
  5,000, 0 different. Found: the Xbox's D3DX normalize rounds z differently from x / y, the
  path rooms' Collide returns unrounded x87 values, and a move leaving a room through its
  left / right side is never cut at the edge (an infinite slope). Left: Weapon2World (0x19).
- **Level start loads the collision world, path map and databases** (2026-11-25):
  world_load_level now reads the world asset's collision tree (tag 0, Xbox "XBWB" worlds; the
  PS2's "PSWB" collision blocks are VU0 data, not ported, so PS2 levels get none), builds the path
  map (tag 950) and resets ClSceneRegistration, besides the gameplay databases - so the collision,
  path-finding and brain services now have their data in the game, not only in the oracle.
  world_check over all 56 Xbox level bundles: every collision world and path map read (e.g.
  16ROHAN1: 3,622 triangles, 16 rooms / 15 with a grid, 15 doors; 21ORTH2: 24 triangles, no path
  map), the seven databases in each.
- **The hero's progression ported** (2026-11-25, branch claude/epic-swartz-c8a8b4 from
  claude/sweet-tesla-6a2365): src/game/world/progression.c/h = ClPlayerStats (Xbox
  0x9d3d0-0x9e0a0), ClKillMeter (0x9d850-0x9df70), ClPlayerAbilities (0x9ca90-0x9d3c0) and the
  ClGameConfig hero accessors (0xd2270-0xd27f0); gamedb.c gained upgrade_db_record (0x6d910).
  Oracle `progression` on the Xbox's own game-config memory. Findings: the Xbox's
  ClPlayerStats is 0x348 bytes and its update only loads the tables and runs the kill meter
  (the PS2 also tallies time and health); the level table (0x1b10b0) and the 15 experience
  multipliers (0x1b1128) are in the .xbe and every level's upgrade database carries the same
  values; ClDevConfiguration is compiled out of the Xbox (its table count 0x4b91ec is only
  ever zeroed, so every "xp_xp%d" / "ABILITIES_*" / "DIFFICULTY" override is dead); Commit with
  hero 4 unlocks the item numbered by its own argument (a reused register). Hooks: the player
  actor's HP / arrows, ClPlayer::onLeveledUp, the developer configuration; the save game and the
  HUD use `game_config`.
- **Blasts ported** (2026-11-26, src/game/world/blast.c/h): ClBlast (initialize 0x877f0,
  update 0x87820, applyBlastToPos 0x87860) and ClBlastManager (initialize 0x87d80, createBlast
  0x87ca0, applyBlastToPos 0x87b80, update 0x87e00); PS2 0x24d4f0-0x24dd70. A pool of 32;
  the shock front and Friedlander wave as in docs/formats.md, read from the blast database
  (gamedb.c gained blast_db_record = Xbox 0x6c180). Arithmetic: the distance is the SSE length,
  the wave's e^x the x87's 2^(x log2 e) (frndint / f2xm1 / fscale), the direction D x (1 / d)
  per lane (0x1d7b0), the push s x dir (0x1cbd0); the Xbox also computes the push's length
  (0x1cc10) and throws it away. Found: an immune object (owner, or record types 1 / 2 / 23 / 3
  by IMMUNE bits 1-4) gets nothing written, so the manager adds the previous blast's pressure
  and push again (stack left-overs for the first); the push's w is summed (starts at 1); blast
  type 8 electrifies (+0x49c bit 16, CActor::electrify, sound 0x793) and clears the mark once
  the front has passed; types 1 / 2 pick sounds 0x9aa-0x9ac / 0x9ad-0x9af with rand, others
  0x9aa. Hooks (`blast_hooks`): electrify, play_sfx, rand. Oracle `blast`: 14 levels x 20,000,
  0 different.
- **The current game's data and the save slots ported** (2026-11-26, src/game/world/gamedata.c/h):
  ClGameConfig's initCurrGameData 0xd1c10, maxCurrGameData 0xd1f30, setCurrGameData (load a
  slot) 0xd2000, setSaveGameData 0xd2130, setSaveGameTime, controller config, difficulty and its
  multipliers (good guys 0.7 / 1 / 1.3, bad guys 1.3 / 1 / 0.7), setMaxUnlockedMission,
  get / setMissionComplete (the first-time unlocks), getMissionGrade, calculateGrade, Commit
  0xd2b90, respawn data, clip planes (2 / 300; 800 for mission file 0, 400 for 8), the 33 FMV
  played bits, the stills index; ClSaveGame's slot accessors 0xd0cd0-0xd1010. `game_config`'s
  first 0x1450 bytes are now the Xbox's sCurrentGameData byte for byte (controller config,
  difficulty, hero, mission complete [4][15], {grade, points} [4][15], projectiles [4],
  first-time unlocks, the 4 (+1 unused) ClPlayerStats, the ClPlayerAbilities, the saved
  Aragorn moves, FMV bits, stills index); a slot is the 0x328-byte image the Xbox writes to the
  memory unit (layout in gamedata.h). Findings: a slot stores the pre-mission level (+0x74) and
  the +0x70 experience, not the current level; loading a slot sets the hero to Aragorn and gives
  or takes each move with the "cheat" calls (owned and committed); Commit marks the mission for
  getHero() whatever hero it is given, and mission file 14 scores into mission 12's slot; FMV
  31 sets all the high word, FMV 32 shares bit 0; a new game gives hero 4 every move and level
  9, and hero 1 too while no mission file is set. Oracle `gamedata`: 14 levels x 20,000, 0
  different. Not done: the memory-unit file I/O and ClSaveGame's options header (0xd0c30).
- **Sound effects, the game side, ported** (2026-11-26, src/game/world/sound.c/h): what the
  ported code already called through hooks - ClGameObj::Die's destroy sound
  (`gameobj_hooks.sound`), the blasts' explosion sounds (`blast_hooks.play_sfx`), CActor's
  AnimTrigger kind 6 (`sound_anim_trigger`, for CActor::HandleMessage 0x2d) and ClBard::isPlaying
  (`damage_hooks.bard_playing`); `sound_connect_hooks()` fills the three hooks. Xbox:
  ClGameSound::playSfx 0xc3b90 (off while 0x43bd69, the death stream) -> ClSound::playSfx
  0xed2f0 (id 3000 = none; 0x6b2d30 = off; dropoff < 0 = the default 0x6b2d50);
  calc3dParams 0xe9660 (gain x 1 / 2^(d / dropoff - 1) past the dropoff, d = distance to the
  *player* 0x1d7ecc; pan from the *listener* 0x1d7eac / 0x1d7ebc in the ground plane, both
  pans shrunk by 1 - d / 50 within 50 units of it); the four speaker levels 0xe9870 / 0xe95c0
  (equal-power, 1/100 dB = log10(gain) x 2000 by fldlg2 / fyl2x, cut towards zero; stereo
  output = rear speakers -6400; surround: behind the listener all four x 0.65 unless the 6th
  argument is set); the voice pick 0xecae0; the handle 0xe9ae0 (counter << 12 | second channel
  0x3f << 6 | voice); the bank lookup 0xeaa30 (the index in SOUND/<level>.tbl, valid only
  below the loaded-wave count +0x34); isSfxPlaying 0xea390; setListener 0xea620; the voice part
  of ClSound::tick 0xeec60 with 0xed800 (3D gain and levels again each frame) and 0xec880.
  Layout: 48 voices of 0x4c at 0x6b3708 (list links, index, handle +0x10, gain, pans, volume,
  3D flag, position +0x30, dropoff, distance +0x44, in-view +0x48), the voice pool 0x6b70f4
  (pointers to 48 DirectSound wrappers {buffer, voice, wave, slot}; busy ones first, count
  0x6b71b4), the distance list 0x6b7a7c. Findings: the pool hands out its next entry per
  playSfx and only the tick returns finished voices, so a frame can run out (then the
  farthest 3D voice that is farther than the new sound is stolen); a sound missing from the
  bank still gets a handle (isSfxPlaying says yes until the next tick); a DirectSound status of
  2 counts as finished; the tick sorts the 3D voices far-first for stealing, and its in-view
  test (CYoGameData's view ClFrustum 0xf79c0) is stored but changes nothing here; the tick's 3D update
  uses the raw gain (playSfx clamps it to 0..1). The trigger message's "volume" field is the
  pitch: the Xbox passes the sound entry's second word as the volume. The PS2 does the same on
  SPU channels (playSfx 0x1f4000, calc3dParams 0x1f9990, 0x50-byte records at 0x473da0).
  Output: platform.h `plat_sfx_play / set_level / stop / status` (PC: silent stubs). Oracle
  `sound`: 14 levels, 0 different.
- **Sound effects: stopping and looping** (2026-11-26, sound.c): ClGameSound::stopSfx 0xc36e0 ->
  ClSound 0xed6a0 / 0xec590 (a valid handle: each channel's voice stops and goes back to the
  pool, handle 0); playSfxLoop 0xc3bf0 -> 0xed4e0 (playSfx's 3D path, looping, always the
  effects' volume, no voice-group flag); the 2D sounds: playSfx 0xc3640 -> 0xed0e0, forceSfx
  0xc3680 (plays while ClGameSound is off) and its looping form 0xc36b0 -> 0xeced0. Findings for
  the 2D ones: no voice is stolen (the pool's next entry or nothing, the entry used up either
  way); "off" (0x6b2d30) is not checked; the speaker levels come from the pans as passed, while
  the voice stores them clamped to -1..1; forceSfx's last flag means the master volume only
  (the looping form: full volume). The Xbox ClSound's 7th / 8th play flags: 3D, loop.
  plat_sfx_play gained `loop`. Oracle `sound` (now with these): 14 levels, 0 different.
  Sword-charge sound (Start/StopSwordPowerupSound 0xc3f20 / 0xc3700, sound 0x12a, a loop at a
  fixed place 0x1b139c) is ClGameSound's own state: not ported.
- **Footsteps, shuffles, body falls** (2026-11-26, sound.c): ClGameSound::playFootstep 0xc3c40,
  playShuffle 0xc3d80, playBodyfall 0xc3e50 (PS2 0x1f0e30 / 0x1f0af0 / 0x1f0810), and
  ClSound::setSfxVolume 0xea6a0 / setSfxPosition 0xea740. The sound = scSoundStartId (0x17b0c8:
  per kind of feet {footstep, shuffle, body fall} first id) + the ground's sound set
  (getMaterialId 0xc2fa0) x 10 (footsteps; x 2 shuffles; body falls only +3 on set 8) + the
  gait (2: +4, 3: +0) + a random 0 / 1 (SfRandf x 2, cut); the kind of feet from the ClEnemyDB
  id (0xc2ed0, -1 = none). Pitch random in -0.2..0.5 (set 5: x 0.15, set 3: -0.2), volume
  sFootstepMasterVolume 0x1b1300 (0.5; body falls 1). Each draws SfRandf twice (body falls throw
  the first away). Quirk: a footstep's gait other than 2 / 3 uses an unset stack slot on the
  Xbox (a stale register on the PS2); the port keeps the previous step's. The ClFSGait argument
  (CActor's 1 / 0) is not used. ClGameSound::tick: next entry.
- **ClGameSound's frame update** (2026-11-26, sound.c `sound_game_tick`): ClGameSound::tick
  0xc4090 - the master volume's fade (to 1b12fc at 100 / s, at 10 / s while fading to a pause
  0x43bd21, only for frames of 0.05 s or less; paused 0x43bd22 once it is 0.01 or less;
  setMasterVolume 0xedcd0 also sets XACT's and the streams' volumes, not ported), the sword
  charge (playSwordCharge 0xc3f20: sound 0x12a, a loop at the player, pitch 1, fading in at
  0.8 / s; stopSwordCharge 0xc3700 fades it out at 3 / s), wading (0xc3fa0 / 0xc3720: sound
  0x83, follows the player, in 2 / s, out 0.6 / s), the player's position (actor +0xf0), the
  listener (the camera's +0x50 position; facing = normalised (its +0x40 point - its previous
  position) in the ground plane; no camera: 0,0,0 facing -y), then ClSound::tick (0xef440 ->
  0xeec60; its in-game volume fade 0x1d7e5c -> 0x1d7e60 at dt x 0x1d7e64 is now in
  sound_tick; setIngameSfxVolume 0xea550, setSfxDropoff 0xea5c0) and the script emitters
  (0x43bd80, 50 x 0x28 bytes: registerEmitter 0xc3970, on / off / isOn 0xc34f0 / 0xc3500 /
  0xc3510, setEmitterPos 0xc39e0, releaseAll 0xc3a10; each frame 0xc37a0 plays its loop
  (playSfxLoop, mono-rear flag set) while it is on and the camera is closer than 7 x its
  dropoff, and stops it otherwise). Quirk: registering an emitter that is off keeps the slot's
  old on flag. Oracle `sound`: 14 levels, 0 different; the master-volume fade is not compared
  (its XACT call needs a real XACT engine).
- **The level music (NOT oracle-checked)** (2026-11-26, src/game/world/music.c/h): ClSoundXbox's
  music deck (multistream 0, ClGameSound 0x43bcf8 -> 0x6b2d60, 0x4d4 bytes), read from the Xbox
  code only (the Xbox side needs a real XACT engine; starting the Xbox's own ClSound::initialize
  0xeded0 in the oracle hangs in DirectSoundCreate / XACT). Layout: "cur" side +0x04 name,
  +0x48 type, +0x64 bank / +0x65 "_L" / +0x66 DirectSound flags, +0xfc / +0x100 XACT categories,
  +0x104 / +0x108 music / ambience cues, +0x10c / +0x10d stopped, +0x10e fading, +0x110 promote,
  +0x114 fade ms, +0x11c volume / +0x124 target / +0x12c rate, +0x194 position / +0x19c ms to
  the next cue / +0x1a4 length / +0x1ac cue / +0x1b4 timing, +0x1bc 0x110-byte queued request
  (+0x1c4 name, +0x2c8 "_L"), +0x3dc queued, +0x3e0 cue objects, +0x3f0 part, +0x3f8 base
  name; "next" side +0x120 / +0x128 / +0x130, +0x134..+0x145, +0x146 name, +0x186..+0x18c,
  +0x1a0..+0x1b8, +0x2cc block, +0x3dd, +0x3e8, +0x3f4, +0x438; +0x478..+0x484 the four levels;
  +0x488.. one waiting request. playStream 0xee310: nothing playing -> start at full volume;
  the next side free -> crossfade (old fades out over the asked ms, 1000 / ms per s; new fades in
  at 4 / s), and the same name again plays "<name>_<part+1>"; both busy -> one waiting request,
  both fades cut to 250 ms. 0xee8b0 (type 2) waits for the current stream's next cue point and
  then crossfades with that cue's time. The ambience is "<name>_AMBIENT", the looping forms
  "_L" / "_AMBIENT_L". Levels (XACT path): music = track 0x1d7e7c x deck volume x master x music
  volume, ambience = track 0x1d7e80 x deck volume x in-game x effects x master; to 1/100 dB
  (<= 0), + 140 - "SOUND/Stream mB Cut" (0x6b2d20 = 530), >= -10000. The stream timing table
  (0x1d7c80: 61 x {start, name, length, count, cue times, crossfade ms}; ClSound::initialize
  takes `start` off the length and the cues) is read from the user's Default.xbe at run time
  (music_load_timing_xbe). Track volumes set before the streaming bank is loaded wait in a queue
  (ClSound + 0x32ec, applied by 0xec940). playDeathStream 0xc38a0 plays "EYE" (looped) and sets
  ClGameSound's off flag 0x43bd69. Quirk kept: a type-2 request with no timing on the current
  stream crossfades at once with the waiting slot's "_L" flag, not its own. plat_stream_* in
  platform.h (PC: no streams). Self-check tests/music_check.c (19 cases on the real timing
  table: start, cue change at 70.724 s with a 4 s crossfade, next part, waiting request, missing
  stream, end, death). Not ported: the second deck (streaming one-shots, FMV / cinematic streams
  through DirectSound), XACT categories (each stream gets its own level), the voice-over
  bookkeeping, pausing streams on a fade to pause, the PS2's STRMHDRS.HDL timing.
- **Cinematic streams, streamed one-shots, pausing** (2026-11-26, music.c / sound.c): the second
  deck (ClGameSound 0x43bcfc, "spBardStream") uses the same deck code. playStreamingOneshot
  0xc3ac0 (not while ClSound is off 0x6b2d30, ClGameSound off 0x43bd69 or 0x43bd5c): flat ->
  0xebb30 (a streaming-bank stream: type 2 = speech gets no level from the deck, type 1 also
  tries "<name>_AMBIENT"), placed -> 0xebbb0 (position +0xac, dropoff +0xbc, its own sound
  source: level = the type's group volume through calc3dParams and the four speaker levels;
  speech 650 - 150 = 5 dB quieter, "SOUND/Voice Over mB Cut" 0x6b2d24); 0xedcb0 keeps a script
  object (+0xec / +0xf0) that gets a Trigger (0xc7100) when the stream ends or the deck is
  stopped. Speech (type 2) plays one at a time (ClSound + 0x2e98 / 0x2e9c / 0x2ea0;
  isStreamingOneshotPlaying 0xc3b50); when it ends, the deck's other streams stop. Plays asked
  for before the streaming bank is loaded wait in ClSound + 0x2ea4 (0x110 bytes each, count
  + 0x32e4) and 0xec940 starts them without keeping their handles (quirk kept). Cinematics:
  loadBardStream 0xc3b60 (type 4: no ambience, no level), playBardStream 0xc3560. Pausing:
  holdEmitters 0xc3520 (each emitter held, its loop stopped), ClGameSound::pause 0xc35b0 /
  resume 0xc35c0 (ClSound off / on, every voice paused / resumed: plat_sfx_pause; resume frees
  the emitters), fadeToPause 0xc35e0 (saves the master volume 0x1b12f8, target 0) /
  fadeToResume 0xc3610 (back at once), pauseSfx / resumeSfx 0xc3750 / 0xc3760 (one sound).
  plat_stream_set_level now takes the four speaker levels. holdEmitters and fadeToPause are in
  the `sound` oracle (14 levels, 0 different); the rest is checked only by tests/music_check.c
  (27 cases) or not at all (pause / resume / pauseSfx: their DirectSound calls cannot run on the
  oracle's fake voices). Not ported: XACT's pause of its streams (the echo, SetDfx, since 2026-12-02: the last entry),
  FMV sound.
- **The scripts' sound commands** (2026-11-26, src/game/world/sound_bindings.c,
  `sound_bindings_install`): Lua bindings 101 PlaySound (8 args: id, x, y, z, volume, dropoff,
  pitch lo / hi - SfRandf; 6 args; 3 args: object, id, volume at the object; sound 0x952 always
  through playSfxLoop), 102 StopSound, 103 IsSoundPlaying, 104 RegisterEmitter (id, x, y, z, on,
  volume, dropoff), 105-107 Start / Stop / IsEmitterPlaying, 112 ReleaseAllMusicSpawners, 113
  RegisterMusicSpawner (actors / spawners join ClGameSound's combat-music lists 0x43bc08 /
  0x43bc80, 30 each; a music-change object (+0x124 bit 19) gets Trigger(9)), 117
  PlayStreamingOneshot (name, x, y, z, dropoff, placed, voice, object, trigger), 118 SetSfxVolume,
  119 SetSfxDropoff, 120 PlayStream (name, at the cue, looped, fade ms [, object: Trigger(40)]),
  121 SetTrackVolume (index, track, volume, rate, flag), 228 SetEmitterPos, 315 / 316 Start /
  StopSwordPowerupSound (the player only), 425 PlayBodyfallSound (an actor gets AnimTrigger kind
  7 through 0xc7690: target, kind, value, vector, sound, word, volume, anim, data). 109 / 110 /
  114 / 115 (Set...MusicTrack) are the do-nothing 0xd3ba0 on the Xbox. Found: a sound or emitter
  handle reaches Lua as a number whose float BITS are the handle (pushed as the float argument);
  SetEmitterPos instead cuts the number to an integer, so it never finds the emitter. Not ported:
  108 ToggleSoundPath (ClSoundPath 0xc54a0), (111 SetDfx: ported 2026-12-02, the last entry), the subtitle of a
  streamed voice one-shot (0xdbb50). Oracle `sound` now also calls the object-free commands
  (101 both forms, 102-107, 118, 119, 121, 228; real and damaged sound handles, wrong argument
  counts) on one Lua state (the level's script snapshot) on both sides: 14 levels, 0 different. The object
  forms (PlaySound at an object, the sword charge, PlayBodyfallSound, the music spawners) are in
  oracle `snd_objects`: 14 levels, 0 different. Found: Xbox 0x8d2484 is the CYoGameData pointer;
  the voices' in-view test is its ClFrustum at +0x20a8.
- **CActor's sound triggers wired** (2026-11-27, sound.c `sound_connect_hooks`): master's
  actor_hooks.trigger_sound / footstep / shuffle / bodyfall now go to the sound code, with the
  arguments the Xbox's CActor::HandleMessage 0x85340 passes: kind 6 -> playSfx(+0x24 sound,
  +0x28 word as the volume, +0x2c as the pitch, the actor's position, -1, 0, 0); kinds 4 / 5 ->
  playFootstep(actor +0x2f0 = ClEnemyDB id, the ground triangle's 16-bit +0x4c >> 12 = its
  material, +0x38 = the gait, 0, position) - the Xbox passes 0 where the PS2 passed left / right;
  kind 7 -> 0xc3e50 and kind 8 -> 0xc3d80 (id, material, position). By the PS2's names
  (CActor::HandleMessage 0x11f350) kind 7 is playBodyfall and kind 8 playShuffle; actor.h's
  hook names are the other way round, so .shuffle gets the body fall and .bodyfall the shuffle.
  sound_actor_footstep() is the sound half for whoever ports the footstep particles 0x81120.
- **Save games on disk** (2026-11-26): platform.h gained plat_set_save_root / plat_save_write
  (to "<name>.tmp", then put in place, so a power cut never leaves half a file) /
  plat_save_read / plat_save_delete; the PC backend writes to "saves/" (or a folder given). The
  game writes each slot as SLOT<n>.SAV: "LTTSAVE\0", version 1, size 0x328, the Xbox's own
  0x328-byte slot image, an FNV-1a checksum; a damaged or wrong-version file is reported and
  its slot left empty (gamedata.c savegame_write / read / read_all / delete). tests/save_check:
  19 checks, 0 failed. Still to do: the Vita backend (ux0:data/<title id>/), and calling these
  from the front end's save / load menus once they are ported.
- **Pickups ported** (2026-11-26, src/game/world/pickup.c/h): ClPickupObj (constructor, setup,
  spawn / despawn, Update, isPickupUseful, handlePickup, checkPickup, HandleMessage) and
  ClPickupManager (reset, the asset tables, durations, the pool, requestPickup, generatePickup,
  checkPickups, update); Xbox 0x8edd0-0x8fd80, PS2 0x22f3e0-0x2400a0. objects.c gained
  world_unregister (CYoGameData's removal 0x198d0 + the table's 0x197b0); gamedb.c
  pickup_db_record (0x6d420). Findings: pickups of types 0-7 last 60 s (8 and the classes for
  ever); a pickup is taken within 4 units across (SSE x*x + y*y, x87 sqrt) and 12 up or down;
  type 0 heals a quarter of the most health, 1 and 5 all of it, 4 CAKE_HEAL, 6 / 7 give
  SMALL / LARGE_ARROWS, 8 ELF_STONE experience (all from pickup record 0); checkPickups asks the
  object list's pickups first (answers ignored) and then the manager's, so a pickup in reach
  gets two Pickup messages; with 6 of a type out the oldest goes first; at most 64 out; a
  pickup with no health left does nothing; leaving the active sectors despawns it unless flag
  bit 3. setup places a pickup at its second vector, generatePickup then moves it to the
  first. The CGameObj base's defaults (+0x110 = 0x27d60, +0x124 = 0x17) are set by the port's
  constructor. Hooks (`pickup_hooks`): scene registration, sector activity, particles, sound,
  the model, the bounding box. Oracle `pickups`: 14 levels x 10,000, 0 different.

- **Particle simulation, first slice** (2026-11-25, src/game/fx): ClPfxMachine (initialize:
  effect table and frame fix-ups, the 4096-particle pool, emitElement / killElement,
  initializeSystem), ClPfxSystem (start, move, turn, tick with the start / stop rules and the
  light fade, soft / hard kill, release) and ClPfxPattern (emission, per-particle ageing and
  killing, frame animation, fade-out on stop, bounds), plus the most used functions:
  emitFountain / NoPos / NoPosVel, tickGeneral, tickGeneralGravity / NoChange / ZGrav,
  tickScale, tickAlpha, killAge / Alpha / Scale. Lights, wind, textures and props are hooks;
  the renderer reads pfx_pool / each pattern's list. Xbox addresses: machine 0x36740-0x36d60,
  patterns 0x3aab0-0x3b440, systems 0x3b440-0x3c35b, functions 0x30670-0x35a00 (getFunction
  0x36130); the manager ClParticleManager is at 0x8e190-0x8e9a0 (not ported yet). Oracle
  `pfx`: 14 levels x 200 rounds of random effect scenarios, every live particle compared after
  every frame, 0 different. Found: a **recompiler bug** in the PC build - ClPfxSystem::tick
  tests a stale flag at three shared jump targets, so in the recompiled game patterns that
  should start after a delay (start rule 3, 206 emitters) and lights with timed rules start at
  once (`pfx_recomp_quirks` reproduces it for the oracle; the port follows the Xbox). Not
  ported yet: ClParticleManager / ClParticleObj (the game-object side), the quad / mesh /
  trail / lightning / ellipsoid / circle / line emitters and their ticks (these cover the
  other ~60 % of effects), tickGravity / NoChange / ZGrav (22 emitters).
- **Particle quads** (2026-11-25, src/game/fx/pfx_funcs.c): emitFountainQuad, emitCircleQuad
  and tickGravityQuad - the freely turning cards of 1,384 emitters (kill mode 4) -
  with the game's Euler-angle helpers. Oracle `pfx`, 14 levels x 200 rounds, 0 different;
  92-141 of 108-191 effects per level now run entirely on ported code. Left: meshes, trails,
  lightning, ellipsoid / circle / line emitters, tickGravity*, and ClParticleManager /
  ClParticleObj.
- **Particle manager** (2026-11-25, src/game/fx/pfx_manager.c): ClParticleManager (64 particle
  objects, ids, lifetimes, ending the oldest when all are busy) and ClParticleObj (a CCollObj
  carrying one effect: create / destroy / soft and hard kill, Update following the object,
  SetActive, SetSectorActive, bounding info from the effect's box); world_unregister added to
  the object registry. Oracle `pfxmgr`: 14 levels x 3,000 steps, 0 different. Found: the
  recompiled PC build lets up to 512 effects play at once (a wrapper in twotowers_manual.c);
  the particle objects' names are not hashed. Left: the other emitter types (meshes, trails,
  lightning, ellipsoid / circle / line, tickGravity*), the object's message 0x2e (following a
  parent), and wiring the hooks (world tree, sectors, wind, lights) into the game loop.
- **Particle meshes and trails** (2026-11-25): emitFountainGeometry / tickGravityGeometry (198
  emitters, props as particles) and emitFountainTrail / tickGravityTrail (170 emitters: a head
  dragging a chain of points). Oracles `pfx` and `pfxmgr`, 14 levels, 0 different; 103-167 of 108-191
  effects per level now run entirely on ported code. Left: lightning (88 emitters), ellipsoid
  (185), circle (8), line (11), tickGravity / NoChange / ZGrav (22).
- **Particle lightning and ellipsoid** (2026-11-25): emitLightning / tickLightning (88
  emitters: bolts re-struck every interval) and emitEllipsoid (185). Oracles `pfx` and
  `pfxmgr`, 14 levels, 0 different; 108-188 of 108-191 effects per level now run entirely on ported
  code. Left: emitCircle (8 emitters), emitLineSequence (11), tickGravity / NoChange / ZGrav
  (22), the particle object's message 0x2e, and wiring the hooks into the game loop.
- **Particle circle and line** (2026-11-25): emitCircle (57 started emitters) and emitLineSequence
  (6 started). Oracles `pfx` and `pfxmgr`, 14 levels, 0 different; 108-189 of 108-191 effects per level now run
  entirely on ported code (2 of 14 levels all of them). Left: tickGravity / NoChange / ZGrav,
  the particle object's message 0x2e, and wiring the hooks into the game loop.
- **Particle gravity ticks** (2026-11-25): tickGravity / NoChange / ZGrav. Oracles `pfx` and
  `pfxmgr`, 14 levels, 0 different; 2143 of 2143 effects over the 14 levels now run entirely on
  ported code (14 of 14 levels all of them). Left: the particle object's message 0x2e, and
  wiring the hooks (objects, scene, sectors, wind, lights, drawing) into the game loop.
- **Particle object message 0x2e** (2026-11-25): following the parent (pfx_obj_follow, with
  SetMatrix and SetSectorIndex). Oracle `pfxmgr`, 14 levels, 0 different. Left for particles:
  wiring the hooks into the game loop (the bone / prop code must call pfx_obj_follow where the
  original sends message 0x2e) and drawing.
- **Particles wired into the level** (2026-11-25): world_load_level sets the particle manager
  up, initializes the machine from the tag-700 asset and opens the tag-0 world for the scene
  registration; world_update runs the particle manager before the object walk
  (src/game/fx/pfx_level.c). tests/pfx_level_check: 14 Xbox levels, effects start, run and end
  cleanly. Still default: sector visibility (all active), wind, dynamic lights, bones / props
  (detach, following: pfx_obj_follow), drawing (the renderer reads pfx_objs / their patterns).
- **Particle drawing: trails and lightning** (2026-11-25): pfx_draw_trails (0x38590) and
  pfx_draw_lightning (0x38d00) into a platform-neutral PfxDrawSink; oracle `pfxdraw` (the Xbox
  code against a stand-in Direct3D pushbuffer), 14 levels, 0 different. Next: billboards (the
  0x3c-byte records, depth sort and batches 0x39dd0 / 0x37180, additive 0x37f10), quads
  0x37860, the offscreen pass 0x38400 / 0x365b0 / 0x362b0, meshes (props, 0x3d8a0), and the
  vertex shaders on the renderer side.
- **Particle drawing: billboards** (2026-11-25): records, depth sort, sorted draw and the
  additive / subtractive pass (pfx_draw.c), into PfxDrawSink.billboard (the vertex shader
  constants); oracle `pfxdraw`, 14 levels, 0 different. Next: the pass order and render states
  of endDrawing 0x3a170 (with the offscreen pass), quads 0x37860, meshes, and the renderer's
  vertex shader for the static quad.
- **Particle drawing: quads and the pass order** (2026-11-25): pfx_draw_quads (0x37860), the
  frame queue and pfx_draw_end (endDrawing 0x3a170) with pass markers for the renderer; oracle
  `pfxdraw` compares the Xbox's whole endDrawing with the port, 14 levels, 0 different. Left:
  meshes (props, 0x3d8a0), and the renderer side (the vertex shaders for the static quad, the
  256 x 256 pass and its composite).
- **Particle drawing: meshes** (2026-11-26): mesh particles' matrices and the hand-over to the
  prop drawing (sink->mesh); oracle `pfxdraw`, 14 levels, 0 different. The particle drawing's
  game side is now complete; left for the renderer: the vertex shaders (billboards, quads),
  the 256 x 256 pass and composite, drawing the PfxMesh props.
- **The effect services ported** (2026-11-26, src/game/world/fx_services.c): ClHeatHazeService
  (0x1f, 0xbf160 / create 0xbf000), ClSparksService (0x20, 0xbf260 / 0xbf1f0) and
  ClLightGlowService (0x21, 0xbf6a0 / 0xbf650). HeatHaze and LightGlow only pass their request
  data to the renderer each frame while the request lives (hooks; the Xbox's glow list holds 10
  a frame). Sparks fires once after 1e-4 s: on an actor's weapon (flags114 bit 4, weapon id
  Obj.weapon_id = CActor Xbox +0x2f4) the spark goes to the point of the blade (record MIN /
  MAX_EXTENTS along Y through the actor's matrix, D3DXVec3TransformCoord) nearest the request's
  point, clamped to the ends; particle = BLOCK_SPEED_PARTICLE, or BLOCK_DAMAGE / _PROJECTILE when
  the request's master locks on the player and the hero's damage kind is 1 / 2; sound =
  BLOCK_SOUND with its falloff, volume 0.75, pitch SfRandf x 0.1 - 0.05; the request's own
  particle / sounds win (two or three sounds: one picked by rand). Without an actor it needs
  both a particle and a sound. Oracle `fx_services`: 14 levels x 3,000, 0 different.
- **The pickup / blast script commands** (2026-11-26, src/game/world/item_bindings.c, installed
  with the event bindings): SpawnPickup 215, DropPickup 199, HandPlacedPickup 468,
  PlayerNeedsPickup 464, SetBlast 206, SetBlastThrowParams 293 (Xbox 0xac830 / 0xac2c0 /
  0xafd80 / 0xa8870 / 0xb10d0 / 0xad590), and ClGameObj::dropPickup (0x8cad0, gDropPickups
  0x1b0bfd) as gameobj_drop_pickup - for actor_hooks.drop_pickup. Obj gains drop_type (Xbox
  +0x2f8). SetBlast: (type, x, y, z, particle, blast[, name]): a blast when `blast` != 0 (owned by
  the named object) and the particle there for 3 s; with a trigger named, the trigger moves to
  the point (hook; CTrigger 0x96530 / 0x96180 not ported) and goes back to its list's head, and
  nothing else. SetBlastThrowParams keeps 5 values for CActor's blast reaction (0x834b0).
  ClGameObj's constructor defaults: weapon -1, drop type 9, position w 1. Oracle
  `item_bindings`: 14 levels x 5,000, 0 different.
- **Service-filing and experience script commands** (2026-11-26, src/game/world/svc_bindings.c,
  installed with the event bindings): Jostle 290 / Wobble 294 (MotionManager::Jostle / Wobble
  0xc2bb0 / 0xc2c10: the move request ends if the master's own, the new one has die condition
  4; direction (0, 1, 0) turned by the heading of the reference object's parent or of the
  reference itself - Wobble about the master with no parent: a random SfRandf x 2 pi), HeatHaze
  218, CreateTimerTrigger 356 (a paused countdown, CreateRequest 0xc68a0), RotTo 9 (degrees x the
  run-time pi / 180, MotionManager::RotateTo 0xc2b60 on the heading request), GiveExperience 465,
  AddToMaxExperience 466. Run-time constants: 2 pi 0x40c90fdb, pi / 180 0x3c8efa36. Oracles
  `svc_bindings` and `item_bindings`: 14 levels x 5,000, 0 different. Left in this family:
  LightGlowEffect (needs the object's light list +0x170), ObjectGoto (an animation-side
  goto, 0x53c50), EnableGradualBurn / DirServiceOff / CauseDamage (CActor).
- **The actor / object field script commands** (2026-11-27, src/game/world/actor_bindings.c,
  installed with the event bindings; batch 1 of the ~180 level commands still missing): 55
  bindings that read or set fields - IsPlayer 162, IsEnemy 163, IsEnemyWeapon 165 (type 0x16 /
  0x11 on a type-3 parent), GetPlayer 440, ActorGetTarget 131, ActorGetLeader 130, the trigger
  mask setters 224 / 226 / 286 / 227 / 287 / 359 (+0x324 |= 2 / 8 / 0x800000 / 0x400080 /
  0x400080 / 4: the two weapon ones are one Xbox function), SetAllowTriggersWhileInactive 418
  (+0x112 bit 3), SetPropIsTargettable 202 (+0x5ec bit 0, props only), SetTargetableMask 302
  (ClGameObj::setTargetableMask 0x8c7d0: +0x3a4 = player 0x800006, fellowship 8, enemies 4, NPCs
  2; argument 5 unused), SetTargetValue 303 (+0x3a8), the brain flags SetUseLOS 451 (bit 22 when
  0), UntetherOnArrival 407 (bit 21), ObjectIgnore 27 (bit 17), ObjectIgnoreEnemies 124 (bit
  18), NoDie 394 (+0x110 bit 2), UnFlagAttacking 196 (+0x49c bit 10 off), SetCloseToDeathTrigger
  415 (+0x3c0), SetDamageProxy 412 (+0x3bc), Recover 273 (+0x49c bit 7), SetJumpCliffFlag 434 /
  SetKBFlag 304 (+0x49c bit 12; KB also +0x444 = 0 / 1), SetTorsoTrackOff 489 (+0x49c bit 17
  off), SetInvincible / GetInvincible 265 / 406 (+0x110 bit 0), UseGravity 207 (+0x110 bit 9,
  0x7fa50), ImADamageBox 463 (the current object's +0x110 bit 20), SetObjectAlpha 452 (clamped
  to 0..1, virtual SetAlpha), GetHealth / GetMaxHealth / SetHealth 58 / 187 / 428, SetProjectiles
  429 (+0x304 capped by +0x306), GetTurnSpeed 480 (+0x308), GetWaterHeight 475 (+0x2c0, FLT_MAX
  for non-characters), DistanceBetween 490 (ClVector::length, single precision), GetDist2Target
  392 (brain +0xa4), SetNumPlayerEngagers 279 (the player's +0x370), PlayerLargeMass 340
  (0x43b1d1), SetPlayerControl 266 (mPausePlayer), SetEncounterEnforcePlayerBubble /
  SetEncounterAlwaysFindTarget 389 / 332 (0x411248 / 0x4114a0), Breath 296 (CActor::sbBreathing
  = argument == 1), SetTargetMode 289 (the current targeting set: +0x70 active for mode 2, the
  mask bits 0 / 4 / 5 / 0+6 / 8 / 0 / 9 / 10 / 11 / 12 / 13 for modes 0 - 10, bit 1 too for 0 -
  5, brain bit 20 for 1 and 5), Push / PopTargetInfo 331 / 330 (one function: the set index flips
  0 / 1), LurtzTargetsStatue 453 (brain input 0x2e and ClEncounter::smLurtzTargetStatue 0x4114b0
  when the set's mask has bit 13), SetWeaponID 171 (ClGameObj::setWeaponStatsFromID 0x8ca60: id
  +0x2f4; health and max = the record's hit points, +0x374 damage, +0x37c..+0x390 its six rumble
  values), Print 139 (logged), and the empty SetSpecialMoveCost / SetIsuldur / ClearIsuldur
  (0xd3ba0). CActor::GetMaxHealth 0x82670: the player gets 200 per health upgrade (abilities
  0x15..0x1a, the highest owned, 0xcca50). SetHealth / SetProjectiles: "Increase", "Absolute",
  "Percent" (of the maximum, an x87 product), compared without case; any mode - even an unknown
  one - then caps at the maximum (the Ghidra decompiles of both and of NoDie / UnFlagAttacking
  were wrong: read the assembly). Obj gains damage_proxy, water_height, weapon_damage,
  weapon_rumble[6] and max_arrows; triggers.c gains trigger_obj_class (the mask setters only
  write real TriggerObjs; nothing creates them from level records yet). Most commands do not
  check the name (the Xbox reads through NULL); the port logs it. Oracle `actor_bindings`: 14
  levels x 5,000, 0 different.
- **Collision switches and input commands** (2026-11-27, actor_bindings.c, batches 2 and 3):
  the object is its own CCollObj on the Xbox. ObjectWeaponCollisionOn / Off 220 / 222
  (SetWeaponCollidable 0xdd520: +0x110 bit 6, mask +0x2a4 bit 0), ObjectArrowCollisionOn / Off
  320 / 321 (0xdd570: bit 7, mask bit 2), ObjectMovementCollisionOn / Off 221 / 223 (0xdd5c0: bit
  8, mask bit 1), ObjectWorldCollisionOn / Off 244 / 245 (0xdd610: bit 10), ObjectPathroomCollision
  On / Off 473 / 474 (0xdd630: bit 11), ObjectCollisionOn / Off 51 / 52 (EventManager 0xc67a0 /
  0xc67b0: bit 5, unknown names skipped), PropOBBCollision 230 (setCollisionType 0xdd4f0: +0x2a0 =
  3), WeaponCollisionOff 50 (0xc6790: the object's Weapon2World requests, service 0x19, end -
  that service is not ported). SetMotionState / ClearAnim / RememberInput 38 / 39 / 408 (the
  CAnimStateController at +0x3d8), PassBrain / ClearBrain 40 / 41 (the brain's controller),
  SetRecoverTime 37 (brain +0xfc), StandUp 175 (CActor 0x80660: > 0 s -> +0x52c, else +0x49c bit
  6 off; the seconds are optional), Block / Unblock 31 / 32 (CActor 0x80610 / 0x80620: +0x49c bit
  5; for the player also ClPlayer::smbBlocking 0x43b1b4, and Unblock clears smBlockTimer
  0x43b1b0), Set(Brain|Anim)StateDisplayList 403 / 404 (a debug display: nothing), EndDamaging
  194 (message 0x35 deferred), OnShieldBroken 436 (CActor::endShieldFlame(1) for characters).
  Quirk kept: the Xbox makes an input's bit with _allshl, which looks only at the count's low byte
  and gives no bit at 64 or more - such inputs do nothing (the port's controllers would wrap them).
  Oracle `actor_bindings` (now 83 commands): 14 levels x 5,000, 0 different.
- **Machines, bones and odds and ends** (2026-11-27, actor_bindings.c, batches 4 and 5):
  SetAnimMachine / SetBrainMachine 152 / 155 (MessageManager 0xc71f0 / 0xc7220: message 0x30 /
  0x31 deferred to the character, the machine as sender, +0x0c the state - CAnimObj / CActor's
  HandleMessage take it), DetachFromBone 97 (CAnimObj::detachFromBone 0x860c0: off the
  attachment list, the last one fills the gap), SetCameraShakeParams 268
  (ClProjectileManager::setShakeParams 0xd3fa0: the next shot's four values, three bytes from
  arguments 5 - 7 and "on"), SetAragornArrow 160 (setAragornArrowName 0xe47d0 is empty),
  ToggleShadow 333 (CAnimObj::SetShadows when +0x124 bit 8), GetFacingVector 217 (cos / sin of
  the heading + pi / 2, 0; x87: the sine of the angle rounded to a float). Oracle
  `actor_bindings` (90 commands): 14 levels x 5,000, 0 different.
- **Brain request commands** (2026-11-27, actor_bindings.c, batch 6): StopActor 16 (EventActorStop
  0xc5ff0 -> CBrain::Stop 0x53bc0), FaceLastDetected 34 (EventFaceLastDetected 0xc6060 -> CBrain
  0x53e60: the goto request - and a BrainGoto's path-finding helper - ends, a FaceLastDetected
  request towards the brain's +0xb8 takes the goto slot), DetectTargetDeath 499 / TrackTargetDir
  462 (CActor 0x81100 / 0x810e0: a DeathService / DirService request for the brain, kept at
  +0x4a8 / +0x4a4; Obj gains death_req / dir_req). Two shared helpers made bit-exact on the way:
  octant_heading (0x189f0 keeps the ratio and the run-time 2 pi / 8 in x87 precision: one
  rounding at the end, 1 ulp off before) and CBrain::Face (0x53e00 -> 0xb6090: (0, 1, 0) by the
  rotation matrix 0x278f0, x 100 + the position in x87 precision). Oracles `octant`, `events`,
  `ai_services`, `brain_update`, `brain_follow`, `svc_bindings`, `targeting`, `obj2world` /
  `los` / `b2w_ray` and `actor_update` still 0 different; `actor_bindings` (95 commands): 14
  levels x 5,000, 0 different.
- **CAnimObj finished** (2026-11-26; src/game/anim/animobj.c, controller.c, figure.c,
  src/game/world/collobj.c, transform.c). Init (Xbox 0x863a0 / PS2 0x128630): ClGameObj::Init,
  +0x448 = 0, a new ClNoamController (constructor 0x26a30: identity matrix, position (0,0,0,1),
  no attachments) and its init 0x25980 with the character's five CAssets +0x44c..+0x45c
  (CreateActor finds them by the record's hashes at +0x1c..+0x2c; the PS2 passes the last
  three as they are, the Xbox +4 and the figure takes the 4 off again): a new figure
  (ClNoamFigureXbox 0x2b9a0 over the base 0x29ca0, PS2 ClNoamFigurePs2 0x1a3ae0): +0x58 = the
  first asset's data (CAsset +0xc, the animation set), +0x5ec the second's, +0x5f4..+0x5fc the
  other three, +0x550 the controller, speed and root scale 1, root movement (0,0,0,1), the box
  +0x5bc / +0x5cc FLT_MAX / -FLT_MAX ("never drawn"); then the set-up 0x28030: stream tables
  +0xd4 / +0x118, the per-bone table +0x5e4 (bone count x 8 each, zeroed), the lip streams
  +0x54, the head rotations, the bone count +0x5c, and the per-bone table built (vtable +0x28);
  no set, no tables. Then the client, the position, facing rot.z + pi, the state controller's
  +0x40, +0x464 = 0; the port also points the figure's recoil at +0x514 and copies the head
  switches. The Obj gained anim_set_data / anim_mesh_data / anim_asset[3] for the assets.
  UpdateBoundingInfo (0x86900, vtable +0x6c; CCollObj::SetPosition 0xde630 calls it before
  CAnimObj moves the controller, so it uses the controller's old position): getBBox 0x262b0
  (the figure's box, or -3..3 / -3..3 / 0..6 before it is drawn, moved to the object's position
  when it rides on something (+0x11c), else to the controller's) and BoundingInfo::
  setAxisAligned 0x6a1f0 (corners, centre, box, the radius +0x128 and the across-radius
  +0x12c = CCollObj +0x29c, worked out in x87 precision; the face planes stay). Message 0x2e:
  the matrix at +0x20 to CEngineObj::SetMatrix 0x97980 (the old one to +0xa0, the position its
  row 3, the angles by 0x34ce0: x and z the cheap heading 0x189f0 of (-m12, m22) / (-m01,
  m00) in x87 precision, y = asin(-m02) clamped). Under script control (+0x464, after the
  controller's step) CAnimObj::Update calls three virtuals; for CActor (and the warg) +0xc0 is
  0x821f0: a ray from 2 above the position 4 down (world and type-0 objects, itself left out,
  collision mask 2); on a hit the character stands there (SetPosition), its fall values become
  0 / -0.1, SetSectorIndex(sector, 0) (0x97920: +0x11a = the sector, +0x128 = 0) and a hit
  triangle goes to +0x53c; the rest of 0x821f0 (a second ray 250 down when nothing was hit,
  the light of the triangle) and +0x44 / +0x48 (0x86120 / 0x86140: that light to the figure
  +0x574..+0x590 and to the attached objects) are drawing and left out. The PS2 does the same
  through +0xc4 / +0x4c. Oracles `anim_init` (14 levels), `anim_bounds`, `anim_setmatrix`, and
  `actor_update` now with +0x464 on (13 levels): 0 different. Found: in single precision the
  ground ray's fraction differs from the Xbox's by an ulp in about a third of the landings
  (vertical ray, the start 2 above the floor); the port stays single-precision there.
- **CActor::HandleMessage ported** (2026-11-27; src/game/world/actor.c, Xbox 0x85340 / PS2
  0x11f350; actor_class = the port's CActor class). Nothing with +0x465. Under script control
  (+0x464): Ressurect (1), the player's end trigger (0x2d kind 1: anim input 0xb when the playing
  state's animation is the trigger's, 0x3e9 / 0x3ea, a parry state on the parry animation, or
  it waits), footsteps (kinds 4 / 5, with +0x49c bit 15 and a ground triangle), then the brain's
  below 0x27. Otherwise: 0 with +0x0c 0x37 ends the flames, 0x39 (shield flame on) sends 0x18 at
  once and endShieldFlame(1); 1 Ressurect; 3 Struck (hook); 4 anim input 10; 0x0b SetPosition at
  the hit; 0x16 the hero's kill (killedByPlayer 0x99d40, hook) when +0x526, +0x538 == 0 and the
  enemy record's +0x168 is clear, then +0x538 = 1.0; 0x2b SetPosition, and on a triangle
  +0x53c = it and the ground tint (hook); 0x2d: data triggers (0 message 0x11 at once - the
  player only with mRangedLock 0x43b158, 1 message 0x12 at once with the record's +4, 2 / 5 / 9
  particles, 3 ClCameraShake, 6 / 7 EventComboEndDamage at the player (7.5, 50; ported as
  actor_combo_end_damage), 8 the rumble), footsteps 4 / 5, sound 6, shuffle 7, bodyfall 8,
  bone particle 9 (hooks); 0x2f off its parent when +0x112 bit 0; 0x31 a new brain machine (the
  sender field carries it; brain inputs and evaluated cleared); 0x32 bump away from the sender
  (or the brain's goto point) at +0x314 for 1 s; 0x33 BumpBackByObj (0x80ce0: radius 15, 30 for
  a sender with +0x124 bit 9 and enemy id 4, 20 for ids 0x1d / 0x2b / 5; push (r - d) x 1.25
  for the seconds in +0x0c); 0x36 anim input 3. Then CAnimObj's and, below 0x27, the brain's.
  +0x538 is a float. Oracle `actor_msg`: 0 different on 5 levels.
- **ClPlayer, the hero the player controls** (2026-11-26, new folder src/game/player/: player.h,
  player.c, input.c, combat.c, weapon.c). Xbox ClPlayer.cpp is 0x97b10-0x9c380 (no names: each
  function was matched to its PS2 twin by the globals it touches and its shape; the map is in
  player.h). All of ClPlayer's members are statics: one struct `player` with each field's Xbox
  address; the ones the ported code already read stay where they were (player_state.*,
  player_perfect, actor_closest_attacker / _timer / _dist, player_acceptable_dist, world.player).
  mPausePlayer (0x43b1c0) is also actor.c's actor_player_invulnerable and FaceZ's
  player_state.paused: player_set_paused keeps them together. Ported: initialize, initAfterLoad,
  cameraHasCut, the attack notify (impendingEnemyAttackNotify / clearAttackNotifyData), the
  special rumble, the delayed effect, the target symbol, update (0x9c380: the timers, the stick
  read into heading and magnitude - |x| + |y| - the 19-entry button handler table 0x1b0f68,
  the stick timers, the camera, the stats / abilities updates, the footstep sound), the
  handlers (left stick with the run / walk / back-off camera modes and the camera lead, right
  stick, block with the closest attacker's facing check, radial lock, speed / knockback /
  fierce attacks, the killing move, the bow), the combo bookkeeping (8 combos, the hit list,
  the easy-combo queue, every onEnter / onExit callback, sendComboInputs, onLandedKillAttack),
  usedAbility (moved here from the camera branch's src/game/camera/player.c), EnemyHit,
  killedByPlayer with the experience for a kill (0x99ca0), IsInKDAttack, haveAbility, and the
  three heroes' weapon tables (damage multipliers, damage / particle / projectile types, trail
  colours, the weapon particles and the perfect glow), getHeadTargetPos (0x9b170: the dev
  point, the target's bone 0 / bounding box / position, else the nearest look-at object) and
  getCurrEnemyAnimID (0x98890). Xbox vs PS2: the handlers come from a
  table; usedAbility tells the HUD itself and its callers again; the experience for a kill is
  its own function; the knockback's Input 0x2a goes to the linked enemy. The game's heading
  helper 0x189f0 returns its x87 value unrounded and multiplies by a 2 pi that a start-up
  function (0x108840) writes. Oracle `player` (14 levels x 20,000 random calls of 68
  functions): 0 different. Object.h gained link_target (CActor Xbox +0x4b8).
- **ClPlayer::update checked whole** (2026-11-26): new oracle `player_update` runs update
  (0x9c380) on the Xbox's real player camera (its constructor and initialize, the level's
  collision world, a stand-in empty CYoGameData, sound off); the port's camera, pad, rumble,
  unfreeze, footstep and attack-start hooks call the same Xbox code on the same memory. 14 levels
  x 20,000 updates, 0 different. Found: seven ClPlayer timers (the block hold, the attack-notify
  and target-symbol timers, the delayed effect, the freeze, the camera lead's cap, the heading
  sum) are stored as floats but compared unrounded - the port now does the same. The debug
  display (0x43b220) must stay off in the test: it prints floats, which needs the C runtime's
  set-up.
- **The game camera started** (2026-11-26, src/game/camera/): ClGameCameraObj (the player
  camera: construct 0x68700, initialize 0x68750, update 0x68dc0, triggerShake 0x685e0,
  saveCurrentCamera 0x683a0, restoreSavedCamera 0x68d30, finishTransition 0x67e50,
  activateCamera 0x68a60 / 0x67d60, checkCameraSectorChange 0x684c0, the floor sector 0x68410,
  the shaken look-at point 0x68660, the activation queue 0x67d20 / 0x68cd0,
  activatePlayerDeathCamera 0x69130, activateFellowshipDeathCamera 0x695f0), ClCameraModule
  (initialize 0x60a00, setup 0x60e40, setupParams 0x600a0 with the parameter table 0x19ca48,
  setupConstraints 0x60ad0, solveConstraints 0x607c0, cutTo 0x60190, forceTerminateIfDynamic
  0x60710), ClCameraTransition (0x61a40-0x61f90: cut, cosine and linear blends), ClCameraShake
  (0x61750-0x61a30), ClCameraUtils (lerps 0x62be0-0x62cb0, isUnblockedBothWays 0x62d30) and
  the two death views' solvers (solvePlayerDeathCam 0x64d40, solveFellowshipDeath 0x654a0).
  PS2 names from SLUS (ClGameCameraObj 0x191af0-0x1942e0, ClCameraModule 0x185080-0x1870a0,
  ClCameraTransition 0x1b6b20-0x1b6fa0, ClCameraShake 0x28d610-0x28db50). The Xbox camera object
  is smaller than the PS2's (transition +0xb0 vs +0xc0, the special views' flag +0x18b vs +0x1c3,
  the module's current position +0xa00 vs +0xa30); the port follows the Xbox. Each module type
  runs a fixed list of solvers (types and lists in camera.h / module.c, Xbox function of each in
  solvers.c): 34 solvers in all, the player camera (type 0) alone 9 - only the two death views'
  are ported, the rest are NULL (a module using them stays where the earlier solvers left it).
  Found: the Xbox player death view works out the PS2's circling position and then returns the
  camera unchanged (it stays where the player died) while the death FMV fades in and the clock
  slows from 0.5 to 0; the fellowship view circles the dying member once (1 out, 15 up); both
  end in game over (CYoGameData::setUpdateStatus 5) and restore the saved camera through
  forceTerminateIfDynamic. activateCamera during a blend sets the default module up again as
  type 1 (the PS2 does the same). The shake's random numbers keep their 31 bits on the x87 (the
  port uses doubles); 0x420704 / 0x42499c are 2 pi statics set at start-up. Hooks
  (`camera_hooks`): the clock (slow flag / physical frame time, unslow), isPortalCollision,
  the cinematic camera's sector, the render camera's position, game over, the death FMV /
  sound / alpha, the slow-time multiplier, ClPlayer::cameraHasCut. Not ported yet: the other
  32 solvers, the camera paths and plane (and with them finishTransition's sector walk along a
  path), the hero / bard / circle-target / arrow views' activate functions, the debug drawing.
- **CActor's camera hooks connected** (src/game/camera/player.c, camera_connect_hooks):
  actor_hooks.player_hurt_shake = triggerShake; death_camera = activateFellowshipDeathCamera
  (a cut, 1.5 s; the Xbox passes the character's +0x480 too, which the view never reads);
  player_death = activatePlayerDeathCamera (a cut, no blend, at the player's position; the HUD
  part of that hook, ClHud::disableElement x 0x15, is still open); coll_hooks.cliff_camera is
  really ClPlayer::usedAbility(6, actor) (Xbox 0x99ab0, PS2 0x152a50 - no camera involved):
  the ability's kill-meter value goes into the meter grade band by grade (each band times its
  tax rate), the HUD is told, the hero's tally for the ability (+0xd8 + 2 x ability) goes up;
  ported on progression.c. StruckByExplosion's launch toward the camera (0x834b0) reads
  player_camera->pos (+0x50).
- **The player camera's nine solvers ported** (2026-11-26, src/game/camera/follow.c): the type-0
  module's chain - solveViewTarget 0x63230 (the look-at point eases toward a point 4 above the
  player, the target lead plus twice ClPlayer's extra lead 0x43b150 ahead), solveStayBack
  0x661f0 / solveStayClose 0x662b0 (the min / max follow distance along the line to the look-at
  point), solveCamHeight 0x63770 (player's z + height .. + tolerance: clamped above, raised at
  once below, else eased down), solveGetBehind 0x660f0 (swings round the player toward the
  player's back with the angle helper 0x63120: no turn while within dt / 4 of it), solveUserCamera
  0x635d0 (the debug camera, hint 7: turned round the look-at point by the camera's +0x88),
  solveWorldCollide 0x63360 (the camera's sphere swept from last frame's position stops at the
  world), solveUnobstructed 0x63860 (swept from the player's view point: the camera eases toward
  the first hit pushed on by its radius) and solveFrameCombatants 0x66780 (only with the module's
  flag +4, the reverse of ViewTarget: boxes the player, the always-framed objects (0x411394 /
  0x4110c0) and the first two engagement slots' living enemies (0x411504 / 0x410eb8); the look-at
  point eases to 3 parts view point : 1 part box centre (the brain's goto point with no slot), the
  field of view to 2 x the box's half-width angle, at most asin(16 / player distance), within
  10 - 30 degrees; the prison camera (type 1) also backs out along its anchor's line, at most
  90). Found: the vector normalize is D3DX's (3 components; z by the x87's reciprocal, x and y
  by the stored float); Unobstructed moves x, y and the fourth component on a hit and keeps the
  height (z) - the blend then sets w to 1; FrameCombatants' box depth is min.z - min.z (always
  0), its "atan" is the C library's asin (nearer than 16 it is not a number - the field of view
  stays - and the math error handler runs); 0x4206ec / 0x42071c are rad->deg / deg->rad statics
  set at start-up (the PS2 literals 57.295776 / 0.017453292). New port data / hooks:
  cam_view_offset (0x19d1f4), player_cam_lead (0x43b150), cam_combat (the combat lists, to be
  filled by the combat code), camera_hooks.bounds (an object's BoundingInfo box; NULL = its
  position), GameCamera.user_angle (+0x88).
- **Seven more camera solvers** (2026-11-26, src/game/camera/views.c): solveAnchorPosition
  0x63c30 / solveAnchorLookAt 0x63c90 (the module's own position / look-at point),
  solveTargetFrameHeight 0x64ef0 (with the "use the field of view" flag: fov = asin(8 / frame
  height / distance) in degrees, at most 25), solveTargetFrameHeightNoFOV 0x65020 (without it:
  the camera moves along the anchor -> look-at line to 8 / height / sin(fov) before the look-at
  point; x by the x87's product, y, z, w by the stored ones), solveBattleCam 0x65170 (the fov of
  TargetFrameHeight, no flag, no cap), solveCircleTarget 0x64c10 (half a turn round the module's
  +0xa30 at the minimum follow distance from +0xa48, bobbing 3 + sin; the clock slows 0.1 ->
  0.6) and solveHeroCam 0x65270 (round the player / hero midpoint, 6 -> 16 out, turned by
  ClPlayer's hero-camera inputs 0x43b228 x 2 pi and raised by 0x43b224 x 10 - 5; fov 60 -> 30,
  clock 0.8 -> 0.3). camera_hooks.death_fade is now clock_slow_multiplier (it is
  ClClock::setSlowTimeMultiplier 0xe3510, used by every timed view). Still open (18): the prison
  camera's PrisonCamLimits 0x641a0 and FirstPersonEnemy 0x670e0, PreventGimbalLock 0x648b0 and
  ViewDirectionHardLock 0x64610 (they need the matrix helpers 0x25800 / 0x4e250 / acos 0xff834
  ported exactly), EnemyCam 0x66370 (the enemy by script id, 0x609c0), the path / quad / tread
  solvers (ClCameraPath / ClCameraPlane), BossCam, TrollCam, SharkuCam, DoubleTreadTimed,
  BardCamera (ClBard) and ArrowCam (the arrow projectile). (The rotation, path, quad and tread
  solvers have since been ported; see below.)
- **The rotation-based camera solvers** (2026-11-26, src/game/camera/locks.c): PreventGimbalLock
  0x648b0 (the view kept at least 45 degrees from straight down), PrisonCamLimits 0x641a0 (the
  view kept within half the module's +0xa4c of the anchor's facing: its Euler angles +0x9f0
  applied to +y), ViewDirectionHardLock 0x64610 (camera and look-at point on the line through
  the player's view point along the module's pitch +0xa50 / yaw +0xa54, halfway there each call)
  and FirstPersonEnemy 0x670e0 (the prison camera's "enemy's view": swaying 0.7 sin(2t) round the
  anchor, bobbing 0.1 cos(t / 2); with rand % 100 < 2 the aim jumps up to 1 at random). With
  them the matrix helpers, bit for bit: ClMatrix::rotate (Euler, 0x25800: m = m R, R's entries on
  the x87), the axis-angle rotation 0x4e250 (m = R m; x t z from the x87's unrounded t z, the
  other z terms from the stored float), D3DX's matrix multiply 0xff246 and Vec4Transform 0xff200
  (SSE, lane order ((a0 b0 + a1 b1) + a2 b2) + a3 b3), acos as the C library's FPATAN form.
  Found: ViewDirectionHardLock's look-at point multiplies the lead by 0 for z (it stays at the
  view point's height); FirstPersonEnemy's "dead" cos is the anchor's height bob; its timer
  (+0xa40) runs even with the flag off. New port state: CamModule.anchor_rot / pitch / yaw (the
  old a50 / a54), cam_fpe_pos / cam_fpe_target (0x4206f4 / 0x420708), cam_rand_seed (the C
  library's per-thread rand; the port keeps one). With these the prison camera (type 1) and the
  anchored camera (type 4) are complete.
- **Camera paths: ClCameraPath and its B-spline** (2026-11-26, src/game/camera/path.c): the
  module's plane (+0x64, 4 corners) and three paths (+0xa4, +0x3b8, +0x6cc; 0x314 bytes: 32
  points, the count +0x200, a spline record +0x204 - points, pointer, 5 steps a segment, 32
  segment lengths, 32 segment starts as fractions, the total). initialize 0x61280,
  addPathPoint 0x61360 (rebuilds the spline: 0x5ffa0 clear + 0x5f4a0 setup), the spline point
  0x5f5a0 (a uniform cubic B-spline with clamped ends: own basis functions for the first two and
  the last two segments - five cases, transcribed x87 step by step), the nearest point 0x5fac0
  (projectPointToBSpline 0x61320: the nearest control point's neighbouring segments at 1/5
  steps, then 1/50 steps within half a segment either side). Solvers: ConstrainedToBSpline
  0x63bc0 (a fifth of the way to the first path's nearest point) and ClampedToBSpline 0x657e0
  (no path: 20 out from the look-at point, times 30, height 12). Quirks kept: with the nearest
  control point the first or second, the search window's start wraps (unsigned) to the last
  segment, the first pass does nothing and the second starts from a stack left-over (the port
  uses 0); the second pass can ask for segment -1, which reads the 16 bytes before the path
  (the plane's last corner) - the port's module has the same layout and reads the same.
- **The camera plane and the tread solvers** (2026-11-26, src/game/camera/path.c):
  constrainPointToQuad 0x62030 (the point of the quad a -> b -> c -> d nearest q: four side
  tests, each the edge direction . the direction to q from that edge's start; beside an edge,
  that edge's nearest point - or its far corner when the projection is longer than the edge -
  else q projected onto the plane along the normal (c - a) x (b - a)), planeTraversalRatio
  0x614d0 (q constrained to the plane, then how far along the edge corner 0 -> 1 it lies, over
  the edge's length), getPointAlongPath 0x61340 (0x5feb0: the spline point at a fraction of the
  path's length, by the segment starts; fewer than 6 points gives the first point).
  Solvers: ConstrainedToQuad 0x63ae0 (the camera kept on the module's plane), Tread 0x63cf0 (the
  camera at the second path's point as far along as the player is across the plane),
  DoubleTread 0x63db0 (the same for camera and look-at point: second and third path) and
  DoubleTreadTimed 0x63e90 (both paths run through by the module's timer over its duration,
  eased by dt; at the end - 99.99 % of the time gone and camera and look-at point within 0.01
  of the paths' last points together - duration 0, message 0xb to the module's camera object
  (camera_hooks.camera_message), terminated). Rounding found: the plane normal's x uses
  (c - a).z as the x87 holds it (unrounded) while y and z use the stored float; (c - a).x is
  kept by the x87 throughout. Still open: EnemyCam, BossCam, TrollCam, SharkuCam, BardCamera,
  ArrowCam (since ported, below).
- **The special cameras** (2026-11-26, src/game/camera/special.c; with them all 34 solvers are
  ported): the module's enemy 0x609c0 (CYoGameData::GetObj of the script id +0xa60, kept in
  +0xa68; a first lookup of an object without +0x124 bit 0 gives none, but the object stays
  kept and later calls return it). EnemyCam 0x66370 / BossCam 0x66580: with an enemy, the
  camera at the maximum follow distance round the enemy (Enemy) or the player (Boss), on the
  far side from the other, the camera height up and w + 1 (2); without, behind the player's
  view point by its heading; both look at the view point (player + 0 0 4 1). ArrowCam 0x655f0:
  the camera at the arrow's current point less its last step (projectile +0x428 - (+0x408 -
  +0x428), 1 higher; z on the x87), looking at the archer's bone 1 (actor +0x3d0 -> +4 ->
  matrices +0x5dc, 0x80 each, translation row); the clock's slow multiplier 0.2 f + 0.3 and
  the field of view 20 f + 45 (f = timer / duration); past the duration
  forceTerminateIfDynamic. BardCamera 0x640d0: while the game camera's +0x14 is set, the
  cinematic's camera (ClBard's first playing slot of four at 0x1d9984, 0x3100 apart: position
  +0xf0, quaternion +0x120, field of view +0x150; none: 0 0 0 1, 1 0 0 0, 45), looking 1 along
  the rotated y axis (ClMatrix from a quaternion 0xf8080: x = y = z = 0 gives the identity, else
  s = 2 / |q|^2 with some products kept on the x87, then transformCoord). TrollCam 0x65920 and
  SharkuCam 0x67340 (each listed twice in its module): 20 past the player's view point on the
  line from the enemy's (Troll: the enemy's 3 higher, w + 1), eased 5 dt (Sharku: only when its
  heading round the player is 20 degrees or more off that line, at (2 f + 1) 5 dt with f = (off
  - 25) / 90 in 0..1; its heading wrap uses the start-up 2 pi 0x4206e0); then 20 from the view
  point toward that, flattened, constrained to the module's quad, and off its corners by
  0x62ec0 (the first corner within 10: the point kept within 10 of the corner's inset point,
  10 in on x and y, and with the player within 10 of the corner pulled toward it by (1 - cos(pi
  f^2)) / 2 of |player - inset| / 10, times 8, z by half of that ease); the camera eased 5 dt
  there; Troll looks 1 above the view point, Sharku at it. Unported pieces are hooks:
  camera_hooks.arrow_points, bone_position, bard_view.
- **Script cameras: ClCameraObj and the camera bindings** (2026-11-26,
  src/game/camera/cameraobj.c): a level's camera objects (record type 6) are ClGameObjs
  (flag +0x124 bit 15 marks them; they override no virtual function) with a camera module at
  +0x3e0. CYoGameData::CreateCamera (Xbox 0xf1470, PS2 0x118540) reads the record after the
  name: a word, position, rotation, module type (setupCameraModule 0x60e90: the module set up,
  anchored at the object's position and rotation), transition type +0x3d4, transition
  duration +0xef8 (default 3), path type +0x3d8, the plane's four corners, the look-at point
  +0xee8, n points (the first path for the spline types 2 / 9 / 0xd, else the first tread
  path), m points (the second tread path), then three angles in degrees (module +0xa4c,
  pitch, yaw; times pi / 180 as the start-up code forms it, 0x8d2500), the enemy's script id
  +0xa60, the sector +0xa58, the duration +0xa44, a number truncated into +0xaf8, +0xa64,
  the "dynamic" word (+0x4, tested as a bit pattern), "level start camera" and the respawn
  point it is for (taken only when that equals ClGameConfig's respawn point), and +0xafc /
  +0xb00 / +0xb04. CCollObj's constructor (0xde660) adds flag bits +0x124 bit 2, +0x110 |=
  0x60, +0x111 |= 0x0d. triggerLevelStartCamera (0xf2670): outside a mission file the start
  camera gets frame height 0.5 and target lead 3, then ClGameCameraObj::initializeFrom
  (0x69070: activate, finish the transition, one update of no time, take the module's
  position and look-at point, empty the queue). 35 bindings ported: CameraActivate (71:
  transition "Lerp" 1, "Cut" 0, "Linear" 2, else 0; not when the camera is already in charge -
  0x67d00 - or a death view runs), the 21 module parameter setters (72-92, one each of
  CamParams' floats in order), TriggerShake (93), SaveCurrentCamera (231),
  RestoreSavedCurrentCamera (232: only "Lerp" / "Cut"), SetUseFOVForFrameHeight (278),
  CameraWillActivate (317), SetUseEnemyView (345), SetClampToPath (416), AllowHeroCam /
  AllowDeathCam / AllowArrowCam (422-424: game camera +0x18a / +0x18b / +0x18c),
  ForceCameraShake (448: checks four numbers if given, then ignores them),
  SetCameraShakeParamsReal (449: the next shake's master, amplitudes, frames, maximum frames,
  frequency, point and cut-off), SetIgnoreAllShakes (456). Not camera code, left for later:
  SetCameraShakeParams (268, a ClGameConfig call 0xd3fa0), Shake (14, the object shake
  service), SetupLookAt (276, a look-at object). The game does not install the bindings or
  call triggerLevelStartCamera yet (no game loop drives the camera).
- **The front end's decisions ported** (2026-11-26, src/game/frontend/): ClGame's screen switch,
  ClFader, ClTempMenu, ClDialog's Yes / No, the main menu, the map (level select), the upgrade
  shop, the options, the save and load screens - what each screen decides, following the Xbox
  (the PS2's symbols name the classes); nothing draws: each screen keeps a plain state struct and
  asks the platform through `fe_hooks` (sounds, particles, the heroes' animations, films, the hint
  line, leaving the front end, and `draw(screen, state)` for the Vita renderer). Screen numbers
  are the game's (1 map, 2 credits, 3 load, 4 main menu, 5 options, 6 a level, 7 save, 8 start-up,
  9 results, 10 shop, 11 galleries); screens not ported here go through `fe_other`. Xbox classes:
  vtables 0x173bcc Buy, 0x173c04 Credits, 0x173c40 EndMission, 0x173e40 LevelSelect, 0x173e94
  Load, 0x173ef0 MainMenu, 0x173f50 Options, 0x173f74 Play, 0x17402c Save, 0x174064 Startup,
  0x1740d0 Stills, 0x1740ec Test (dt, initialize, enter, exit, tick); ClGame at 0x4ad050. The
  big ticks are split up by Ghidra's analysis: tools/ghidra/DumpRange.java decompiles a given
  start:end as one function (in memory, -readOnly). Findings: the map's 28 places, their
  neighbours and the four hero slots are .xbe tables (0x1a4340 / 0x1a4110 / 0x1a40f4), as is the
  shop's list of moves (0x19d6b0: 4 heroes x 5 tabs x 10 rows of 0x34 bytes, in the order
  Aragorn, Gimli, Legolas, the fourth; its +0x24 is the cost as text, written at run time) - the
  shop does not use the level bundles' upgrade database; the map unlocks a mission when the one
  before it is done by any of the three heroes, the towers at the hero's level 9 after Orthanc
  (mission 11), the films at level 4 after their mission, the secret hero after Orthanc and
  mission 13, the codes after the secret hero's level; the levels are compared unsigned (a
  negative level counts as high); choosing mission 0 or 1 again needs Orthanc finished, and a
  mission all three heroes have done only once Orthanc is; the map's Back asks "save?" (0x125)
  and its No "quit to the main menu?" (0x41) in a ClDialog filled by 0xc9200 (Ghidra drops the
  `this` of such calls); the shop's first tab is the one the hero's level opens (1 / 3 / 5 / 7),
  shown opening (2 s, 0x173b64) if the level was reached this time; Continue commits the moves
  and asks to save, Replay forgets them and plays the level again (mission file - 1, 14 -> 12);
  a loaded or saved game goes to Weathertop if Aragorn has the prologue but not Weathertop.
  The save / load screens use the port's ten slot files (no memory-unit step). Oracles
  `fe_menu`, `fe_unlock`, `fe_levelnav`, `fe_shop`, 0 different; tests/frontend_check walks the
  flow (50 checks). Left: see docs/verification.md.
- **The start-up and results screens ported** (2026-11-26, src/game/frontend/fe_startup.c,
  fe_results.c). ClGameModeStartup (Xbox 0x7e530-0x7f37a): the language when the disc has more
  than one (the second or third language also turns subtitles on - the byte 0x4acf98 is
  "subtitles on", not "off" as first named in fe_options.c), the memory check (the Xbox's
  memory-unit questions; the port's save folder needs none), the legal page for 5 s, the
  publisher films ("logos") only when a saved game exists, then the main menu - or, on a first
  start with no saved game and a pad in, a new game's prologue at once. ClGameModeEndMission
  (0x71220-0x736d0): from a level it takes the level's numbers (0x71970: beginBuying, the kills
  per grade, the enemies killed, the level's experience) and sets every hero back to the level
  before (missionInitForEndMission); the count (0x72320) then gives the experience back while
  it counts the kills grade by grade, an eighth of a kill a frame and (experience / kills, whole
  numbers) / 8 experience with it, the rest at the end of grade A; fifteen steps from the .xbe's
  table 0x1a3f0c (-1 = a counting step); A before the end shortens the waits to 0.1 s; then the
  kill grade, and Continue (the shop; after the prologue the first time and after the fourth
  hero's level: Commit and "save?") or Replay ("replay?": Commit 0, the mission file back one,
  14 -> 12). Oracle `fe_results`: 3,000 screens, 2,268,544 frames, 0 different.
- **Credits, the galleries and the level's front-end part ported** (2026-11-26,
  src/game/frontend/fe_extras.c, fe_pause.c): ClGameModeCredits (0x70e50-0x71200: the scroll,
  Up held 1, Down held 8, else 2; B or the end leaves - to the main menu if it came from there,
  else the map) and ClGameModeStills (0x7f380-0x7f80a: ten pictures, B to the map). From
  ClGameModePlay (0x7b850-0x7cab6): the pause (Start, or a pulled pad - a pause the pad caused ends
  when it is back; not during a film / cut scene), its list Options / Quit / Upgrades (Upgrades not
  in the prologue) and "quit?" (to the map, or the main menu before Weathertop), the death list
  (restart - "from the checkpoint" once one was reached - or quit), and where a finished level goes
  (0xf2ff0: won -> the next mission file and the results, from 12 straight on to 13; failed -> the
  same level). The flags handlePauseInput reads first (0x43c5c4-0x43c5c7) are ClCheatCodes'
  (msGotoLevelSelect, msGotoLevelEnd, msGotoMainMenu, msPauseCheatOn), named by the PS2. These go
  in fe_play_frame, for whoever ports ClGameModePlay::tick. Oracle `fe_pause_menus` 0 different;
  the rest in tests/frontend_check (82 checks).
- **The level screen's own decisions** (2026-11-27, src/game/frontend/fe_level.c): each mission
  file's level (0xd1a70: "worlds\" + 00ISUL1, 01WEAT1, 02GATE2, 04BALIN1, 13AMON1, 14FANG2,
  16ROHAN2, 16ROHAN1, 16ROHAN3, 17TOP1, 18HOLE1, 20YARD1, 21ORTH1, 21ORTH2, 20YARD1 - table
  0x17b7a4) and its films before / after (0x17b8d8: e.g. 0 "mont" / "isi0_1"; 12-14 none); from
  ClGameModePlay's enter (0x7cad0): the hero's kill meter and perfect timer cleared, the respawn
  data cleared unless a checkpoint was reached - then no film first, and once loaded the hero
  gets the checkpoint's HP, arrows (hook), experience (incrementExperience) and kill counts back;
  from its exit (0x7b6b0): quitting to the map is Commit 0 (and the prologue gives Aragorn his
  own moves back, 0xd22c0), going on to the results plays the ending film (and marks it seen),
  and a level really left clears the respawn data unless it was a restart after dying. Loading
  the mission and starting the world, camera, sound and HUD are the owning parts' (not ported
  here). Oracle `fe_levels` 0 different; tests/frontend_check 89 checks.
- **ClEncounter** (2026-11-26, src/game/world/encounter.c; Xbox Update 0x5aac0, GatherActors
  0x5a450, PickTargets 0x5a920, PlayerEngage 0x59140, buildCameraEngagerList 0x576d0): once a frame
  after the object walk (world_update step 7). The live actors are sorted into the player's
  followers, enemies and NPCs (the rest lose their targets), upright siege ladders and targetable
  props near the player join the targets; the target detector runs for one side a frame, turn
  about (weights 1.15 / 1.15, then 1.35 / 1.05); the enemies after the player, nearest first and
  up to the player's max_attackers, are its engagers, a group of them whose engage costs fit
  mNumPlayerAttackers attack (brain inputs 0x32 / 0x33 back the others off, 0x34 / 0x35 spread
  them round the player), the camera keeps the engagers for 10 s. New Obj fields engage_cost
  (Xbox +0x36c), targetable (ClProp +0x5ec). Oracle `encounter`: 14 levels x 400 groups, 0
  different.
- **Projectiles, flight** (2026-11-26, src/game/world/projectile.c): ClProjectileObj's
  constructor (0xd6380), setup (0xd9460: speed, flight time, the upward speed that lands it on the
  aim point, the start pitch) and updateLaunchedPosition (0xd6530: the flat move, the height
  under gravity, the model matrix pitched and turned along the path, the tip LENGTH ahead, the
  velocity), with ClProjectileDB::getRecordFromType (projectile_db_record). Oracle `proj_flight`:
  14 levels x 3,000 launches, 0 different. The manager (pool, request with the oldest one taken
  back past 32, remove, kill all, update) is written from the Xbox (0xd4100-0xd43e0) but not yet
  checked.
- **Projectiles, Update and the world hits** (2026-11-27, src/game/world/projectile.c): Update
  (0xdb150: time and age, the lying-still check that cuts the life to its last second, the fade
  over the last second, then per state: launched = flight step + checkLaunchedCollision, and at
  the end of the flight 0xd5820 the switch to falling; stopped = waits out its life; deflected =
  updateDeflectedPosition 0xd50d0 + checkDeflectedCollision 0xd6b40; stuck = follows its
  parent), the world part of handleLaunchedCollision (0xda180: a surface whose triangle has the
  +0x4d bit holds it at the hit point, anything else deflects it, 0xd5a40), the deflected
  physics (tail and tip move on their own velocities under gravity, a rigid stick LENGTH long
  between them, the model matrix turned onto the stick with the axis-angle rotation 0x4e250;
  each end against the world, bouncing off along the mirror direction at its speed / the end's
  DAMPEN off floors, at rest below speed 2.5 with one more second to live), release 0xd5960,
  unstick 0xd59e0, configureProjectile 0xd4180 and the fire functions fireProjectile 0xd4460,
  fireProjectileAtFromActor 0xd4500, fireProjectileAtWithActor 0xd46a0 (with the vtable class
  so the object walk updates it). Oracle `proj_update`: 14 levels x 600 shots on the real
  collision tree, 0 different. Hooks, not ported: the player weapon's bone test in
  checkLaunchedCollision (0xd7790; bone_hits), the trail, the particles, sounds and camera
  shakes. Quirk kept: fireProjectile sets the shooter after setup, so setup sees the last
  shot's shooter.
- **Projectiles: the timed shot and the bombs** (2026-11-27, src/game/world/projectile.c): the
  second setup (0xd99b0: a flight time and a gravity instead of a velocity; the velocity that
  carries start to aim in that time, 0xd6130, none for times under 1e-5) with
  fireProjectileAtWithBlast (0xd45d0: smShakeParams, whose "on" byte it clears, and the current
  BlastThrowParams copied into the shot); the explosive types' impact (0xda110): the lava bomb
  4 (0xd7530) and type 0x1a (0xd9f10) burst at the hit point with blast 9 / 10 and their
  BlastThrowParams, type 7 (0xd5780) and type 9 (0xd5750, its carried actor let go). Hooks: the
  particles, the sound, the pad shake near the player, 0xd9dc0. Oracles `proj_timed` (the
  flight test with the timed setup) and `proj_bombs` (the update test with only the explosive
  types, the blast lists compared): 0 different on all 14 levels.
- **Projectiles hitting characters and props** (2026-11-27, src/game/world/projectile.c,
  proj_hit_object): the object part of handleLaunchedCollision (0xda180). The shooter (an
  actor) is told what it hit (message 0x28); a prop with the +0x124 bit 5 deflects the shot
  (type 0x18 ends); shots between two of the same side (types 1, 2, 0x17) end; the player is
  passed by while 0x1bb2a4 is 0; type 0x18 ends with anim input 0x13; a blocking actor
  (+0x49c bit 5, or a rearing warg) facing the shooter within 90 degrees (the player always)
  makes it glance off (0xd5d90: turned at random, moved up to 2, spinning, sparks through
  ClSparksService within 5 of the actor, anim input 0x31, its brain targets the shooter with
  brain input 0x3a); a shield (enemy records 2 and 0x1e) can hold it (state stuck, knockback,
  the shield sound) or, charged, gets message 0x18; type 0x17 skips the body test; otherwise
  the body-part test (0xd9d80 -> 0xd7790, a hook: bone_hit) sticks it in the body (charged: the
  actor pinned) or it deflects off. Then, unless it glanced off, StruckByWeapon (message 3)
  with RECORD DAMAGE x the player's PERFECT_MULT for thrown weapons, x 4 charged, +1/4 with
  ability 0x27 as hero 2, kind 5 / the player's (0x9bad0) / 7 by FIRE_CHANCE (the CRT rand) /
  0xb for type 0x18, and the record's impact explosion, particle and sound. Hooks for CActor
  internals: the hit reactions 0x82eb0 / 0x83000, knockback 0x809f0, stun 0x83ff0, rumble,
  pinning (+0x470 / +0x480 / +0x4ac), kill (vtable +0x90), the player's hit kind. Oracle
  `proj_hits`: the Xbox's own 0xda180 on stand-in objects, 0 different on all 14 levels (see
  docs/verification.md for what it leaves out).
- **Bodies** (2026-11-26, src/game/world/bodies.c): the debris of destroyed static props
  (ClBodyManager + ClTetraBody, Xbox 0x87e80-0x88320 / 0xdbc80-0xdd4e0): a pool of 128
  tetrahedra of four points on springs; each frame the blasts push the points, they move, the
  lowest point bounces off the ground (0.9 of the speed kept), the edges are pulled back to length
  2 twice, gravity -32; bodies closer than 2 push each other apart; the oldest is reused when the
  pool is full, a body ends after its prop's lifetime. world_update runs it in step 4. The prop's
  piece that follows the body (associateProp / updateProp) came with ClProp (below). Oracle
  `bodies`: 14 levels x 3,000 operations, 0 different.
- **Trigger volumes** (2026-11-26, src/game/world/triggers.c): ClTriggerManager + ClTriggerElement
  (Xbox 0x93870-0x96260): a pool of 128 elements; a trigger object's eight corners (+0x2c0) give a
  quad (2 triangles), a box (6 faces of 2 triangles and their planes) or a wedge (4 triangles) and a
  bounding sphere. checkTriggers(who, position, last position, mask) - called by the movers'
  EndMovementChecks - sends the trigger 0x0d when the move crosses a triangle from the front, 0x0e
  from behind, 0x0f when it stays inside a box. world_update runs the update in step 4. The trigger
  objects themselves (CreateTriggerObj: corners from the record) are not ported yet: TriggerObj in
  triggers.h has the fields the manager reads. Oracle `triggers`: 14 levels x 20,000 checks, 0
  different.
- **Boulders** (2026-11-26, src/game/world/boulders.c): ClBoulder + ClBoulderManager (Xbox
  0x88480-0x89250): up to 16 props a script registers (RegisterBoulderProp) and sets rolling
  (StartBoulderRoll / BoulderHit: a push along the prop's heading for a while); each frame gravity
  and the push move it, a sphere of its radius is tested against the world, a breaking prop it
  hits breaks it, an actor within radius + 0.5 is crushed (message 0x32, hook) and breaks it too;
  the prop follows the position and the spin. Xbox bug kept: resolveCollisions reads the hit flag
  of arguments it never filled, so a boulder that hits the world goes back to the frame's start
  with no velocity (the PS2 resolves it: BOULDER_XBOX_RESOLVE 0). world_update runs it in step 4.
  Oracle `boulders`: 14 levels x 4,000 operations, 0 different.
- **Flocks** (2026-11-27, src/game/world/flocks.c): ClFlockManager + ClFlockerObj (Xbox
  0x899b0-0x8c470): up to 10 flocks of 40 flockers in all, flying (birds) or swimming, each in a
  box. Every frame each flocker steers like a boid - away from the walls and from neighbours that
  are too close (swimmers also from the player), to the neighbours' centre, along their velocity,
  plus a random wander - or now and then for 1-3 s (swimmers 2-6 s) alone (walls, crowding and
  centre only); the steering x a random 0.8-1.2 x dt changes the velocity (top speed 10), the
  velocity the position (swimmers kept between the box's floor and top); the actor gets the
  position, a pitch from the climb, a heading, and a new animation when it starts climbing or
  diving or every 1-2 s (anims 0x21 / 0 / 2 at a random speed: hook). world_update runs it in
  step 4 with the frame in ms. Quirk: the position's w is a stack leftover on the Xbox (it only
  reaches w components). Oracle `flocks`: 14 levels x 3,000 frames, 0 different.
- **Level loop** (2026-11-27, src/game/level.c, src/game/world/objects.c, actor_create.c,
  tests/level_run.c): a level loads and runs end to end on the PC. world_update is now the whole
  CYoGameData::Update (Xbox 0xf2ff0 + 0xf30f8, PS2 0x11a0f0), taking ClClock's milliseconds
  (capped at 100; the flocks and gibs get the whole ms, the rest ms x 0.001): next-frame messages,
  ClBard (hook), ClPlayer::update (it updates the camera) and sPlayerPosition - or in a Bard level
  the camera alone, given the ms - the managers in the Xbox order, BrainsCommunicate, the object
  walk, ClEncounter / deferred / BrainsCommunicate / services / deferred (not in Bard mode), then
  CActor vtable +0x50 (Xbox 0x801a0: an active character not under script control that moved since
  its MotionManager last looked calls checkTriggers(who, pos + 3 up, MotionManager pos + 3 up,
  mask: hero 2, fellowship 4, others 1 << type)), PathMapManager::ClearAllPathRoomOccupants; it
  returns CYoGameData +0x4808. The Xbox has no debug keys; its ClScriptVM::tick only keeps
  statistics. Characters: CreateActor (Xbox 0xf3430, PS2 0x118810): record after the name +0x04
  position, +0x10 rotation, +0x1c mesh (asset list 2 = tag 100), +0x20 animation set (list 3 = tag
  150), +0x24 / +0x28 / +0x2c textures (list 0 = tag 300; stored -4 on the Xbox), +0x30 enemy kind
  (0xb / 0x5e = ClActorWarg, 0x560 bytes), +0x34 drop (types 3 / 0x17), +0x38 respawn point (a hero
  record is only made for the checkpoint being started from); a CBrain for each, the current
  weighting set's sides (+0x150 + set x 0x78: hero 4, fellowship 1 | 2, enemies 2 | 1), +0x49c
  low bits (hero 1, others 0), the hero's brain +0x118 = 1, +0x110 bit 2 off for heroes and
  fellowship. CActor::Init (0x82d70): CAnimObj::Init, +0x110 bit 9, setInitialModulationColor
  (drawing), +0x2ac = ClNoamController::GetBoundingSphereRadius (0x263f0: half the figure box's
  diagonal, 3 before it is drawn), MotionManager StopAll / Update, the scene registration +0x118,
  timers -1, +0x49c bits 16-18 off and 15 on, the brain's alert time 0. ClGameObj::Init (0x8c470)
  calls ClScriptObj::Init (0x92250: handlers, OnInit) - the port's gameobj_init leaves that out, so
  actor_init does it. The init walk (end of parseBFFEntries): the first type-1 object gets +0x49c
  low bits 1, Init, ClPlayer::initAfterLoad; every object EventActivate (SetActive(1)).
  finishParseBFFEntries (PS2 0x10e9e0): message 1 to every character whose +0x3c4 is clear, then
  heroes' and enemies' vtable +0x70 (not ported). setEnemyDBID (ClGameObj 0x8c850 + CActor 0x86b30):
  the enemy record's values into the object (actor_set_enemy_db_id) and a random size (the
  figure's root scale 1 + (SfRandf - 0.5) x SIZE_VARIANCE, the collision radius scaled with it).
  Script commands SetAnimMachine / SetBrainMachine are MessageManager messages 0x30 / 0x31
  (deferred, the machine as sender, the state at +0x0c). The .xbe's command table m_aLibFunctions
  holds 40-byte entries (entry 150 AddAnimRule's name at file offset 0x172db1); its function words
  are not plain addresses (use the PS2 names). Oracle `level_actors`: 14 levels, 1,421 records, 0
  different. The PC runner level_run plays 600 frames of each of the 14 levels without a crash;
  the blockers for real play are listed in docs/verification.md "Level loop".
- **CActor::Struck ported** (2026-11-27; src/game/world/actor.c, Xbox 0x849f0 / PS2 0x120e60;
  HandleMessage's message 3 now calls it). The blow's direction (+0x470) / point (+0x480) /
  +0x4ac stored; ignored within 0.1 s of a blow from the same hero, outside the hero's knock-down
  attack arc (90 degrees, 6 units), or while either side plays a linked animation (controller
  +0x178). Then kind +0x4b0, +0x4ef, the lock target +0x4bc = the attacker, +0x4c0 = what it came
  with (a projectile when its +0x124 bit 7: its charged flag +0x539 and type +0x3d0 are read), the
  age +0x534 = 0; SetStruckBackBoneRot (0x809f0: only when the playing animations allow it - the
  animation header's +0x3e byte via 0x29b80 / 0x29be0; tilt +0x508 / twist +0x50c toward the
  attacker, pi / 4 and 0.15 pi); kinds 7 / 0x0c burst into flames (enemy record +0x174, default
  20 s; particle 3 / 0x145) with anim input 2; the state controller's rule arguments (+0x18 the
  damage, +0x1c the attacker). A light blow (not flags +0x49c bit 5 and not a stunned warg, or
  kinds 4 / 3 / 0x0d / 10, or enemy 4 with 8 / 9): the hero's EnemyHit with its ability and the
  rumble when the hero struck, input 0x38 to an attacker whose brain targets it; a heavy one:
  anim input 0x12 (but not for enemy 0x25 hit by the hero mid-animation 0x2b), the hero's sparks
  / rumble / usedAbility(5) when the hero is hit. Input 0x13 when the attacker is in front; then
  per kind (2: 2; 0x0d: 3, 4; 1: 3; 4: 4, 2; 6 the killing blow: +1000 damage, onLandedKillAttack,
  sound 2999; 0x0b: fire particles 0x12a on the bones of kind 7, sound 0x792; 5: 0x31, 5; 3: 4, 5;
  8: 2; 9: 0x39, 2; 10 knocked back by the enemy record's +0x164: Throw (struck direction x 15 up
  5, gravity -2) for 0 / 1, else 3 + 4 or 5; 0x0f: 3; others 5), a zero-time state-controller
  and CAnimObj update, and the hero's hit tallies (stats +0x204 by enemy, +0x2e0 by projectile).
  Oracle `actor_struck`: 0 different on 5 levels (kinds 6 / 0x0b and the hero's own hits not
  compared; they reach the Xbox's sound / camera / HUD).
- **CActor::StruckByExplosion, the plain one** (Xbox 0x832f0; actor_struck_by_explosion, called
  from actor_update for every blast that is not the launch toward the camera): nothing with
  flags +0x110 bit 0; the push flattened and normalised, times the pressure up to 6 (the result
  is never used); anim input 5 (the hero: 4 and 5, only when ClPlayer::timeSinceLastBlast
  0x1b0c40 > 1, which it then zeroes); input 0x13 when the point the push leads to is not within
  90 degrees of its facing; the rule arguments +0x3f0 = the damage, +0x3f4 = none; lock target
  and +0x4c0 cleared. Oracle `actor_struck` (mixed in): 0 different on 5 levels. The launch
  toward the camera (0x834b0) is ported since (below).
- **CActor::Init ported, NOT yet oracle-checked** (2026-11-27; actor_init, Xbox 0x82d70 / PS2
  0x126370; now actor_class's init): CAnimObj::Init, flags +0x111 bit 1, the starting ground
  tint (setInitialModulationColor 0x819d0: hook), the collision radius +0x2ac = half the posed
  figure box's diagonal (ClNoamController 0x263f0; 3 before the figure is drawn), MotionManager
  StopAll / its two requests cleared / Update, then the starting values (+0x498 0, +0x53c none,
  +0x4ac -1, lock target / +0x4c0 none, +0x526 0, +0x538 0, the scene registration +0x118, timers
  +0x528 / +0x52c -1, +0x4b8 none, flames / shield off, +0x490 / +0x4e8 0, light +0x4fc -1, +0x500
  0, age 0, +0x49c & 0xfff8ffff | 0x8000, +0x2cc / +0x2dc = (0,0,0,1), the brain's alert time 0).
  Not compared with the Xbox yet: its test needs the collision world, the path map and the
  figure's assets on the game's allocator at once, and the existing test set-ups share that
  memory; the level-loop work runs Init on real levels and is the place to check it.
- **SetActive chain and the warg's Update ported** (2026-11-27). ObjClass gained set_active
  (obj_set_active dispatches to it). ClGameObj::SetActive (0x8c550) switched on copies the
  position and rotation into its MotionManager's record through vtable +0x64 / +0x68 (0x92330 /
  0x92360: +0x140 / +0x150) and moves nothing - the port used to call SetPosition there, which
  for a character also moved its animation controller (fixed). CAnimObj::SetActive (0x869e0) then
  switches everything attached; CActor's (0x815f0) files it into / out of the collision scene on a
  change and, switched off, drops +0x49c bit 14 and goes back to the MotionManager's position and
  rotation (vtable +0x58 / +0x60 -> +0x28 / +0x2c). The warg (ClActorWarg, vtable 0x1743c8;
  warg_class) sets what it carries active only while it is active (+0x111 bits 4 and 6), after its
  SetActive (0x87700) and before CActor's Update (0x87760). Test note: the recomp's own guard on
  0x815f0 skips objects the game does not list, so actor_update sets TT_ATTACHNOCHECK=1. Oracle
  `actor_update`: 0 different on 5 levels.
- **The water under a character and CActor::Sparks ported** (2026-11-27). The water check (Xbox
  0x81b60) runs from ClNoamController::HandleAnimTrigger's foot triggers 4 / 5 for a character
  (+0x124 bit 9), with the trigger's vector: on a water triangle (+0x53c, its +0x4c word's top
  nibble 6) +0x530 = the water level +0x2c0 (the foot's own height when that is >= FLT_MAX),
  +0x49c bit 11 when more than 2 below it (anim input 0x3a in Update); otherwise +0x530 = FLT_MAX
  and the bit cleared. CActor's constructor (PS2 0x1264d0): +0x530 = FLT_MAX, the level 0.
  Sparks (0x80690): a point toward the last blow (+0x480) at most 5 away, at the blow's height,
  a ClSparksService request (0xbf1f0) with the particle and three sounds; for the hero the third
  object instead of the second when the second lies nearer the blow. Struck's hero sparks now
  call it. Oracles `actor_water`, `actor_sparks`: 0 different.
- **The footstep's dust / splash ported** (Xbox 0x81120; actor_footstep_particles, called with
  every footstep from HandleMessage's kinds 4 / 5 after the sound): the effect by the ground
  triangle's material (+0x4c word >> 12) and the foot - 1: 0xab, 2: 0x75, 8: 0xaa, 10 / 11: 0xa9
  for one foot and none for the other; 3: 0xac / 0xad; 6 water: 0xae / 0xaf on the water's
  surface (+0x530); 13: 0x16b / 0x16c - started only within 50 of the player camera
  (smpPlayerCamera 0x43b164 +0x50) through the trigger_particle hook. Oracle `actor_footpfx`:
  0 different on 3 levels.
- **ClBard, the in-engine cinematics, ported** (2026-11-27, src/game/bard/): the four slots
  (Xbox 0x1d9970, 0x3100 apart; layout in bard.h: +0x10 flags, +0x14 brx, +0x20 state, +0x28
  time, +0x2c wait, +0x30 next instruction, +0x40 / +0x70 / +0xa0 fade, blur, slow-motion tracks,
  +0xe4 / +0x114 / +0x144 camera position, rotation, fov (+0x164), +0x174 sector, +0x178 counts,
  then 30 actors (0xe4), 15 particles (0x6c), 20 props (0x6c), 10 lights (0x98)). interp.c:
  ClBrxInterpolator (0x1ca50-0x1d700) and ClBardSpline (0x1bcd0-0x1c330); data.c: the
  instruction loop 0x1b580, the 41-entry opcode table 0x1701a8, tickObjects 0x19ff0,
  ClActorData::tick 0x18d80, ClScreenData::tick 0x17830, stopCinematic 0x199c0,
  ClBrxActorControl 0x1c490-0x1c840; bard.c: start 0x1b740, tick 0x1bbd0, the queries
  0x17580-0x17680 / 0x188f0 / 0x18970, drawUI 0x18b70. Xbox findings: ClBrx::verify and
  isBardStreamLoaded are the same "return 1" (0xe9100), so the voice never waits;
  preloadCinematic (0x176d0) finds the voice stream and does nothing with it; a wait ending
  exactly on the frame does not move the objects to its end (they get the whole frame after);
  start() returns before the first step for a cinematic that is not "full" (camera and player)
  unless asked to keep the others running; the B-spline walk can never reach its goal on long
  paths (the game has no B-spline camera tracks: 381 linear, 16 Hermite, 4 slerp). Actors,
  props, held items, particles, lights, the camera blends and the player reach the rest of the
  game through bard_hooks. 0x18080 / 0x180f0 are recomp fragments (no dispatch entry: call
  sub_00018080 directly).
- **Films and ClCinematicObj** (2026-11-27, src/game/bard/film.c): playModal 0xe8b70 as a
  per-frame step over plat_movie_* (the Vita branch's interface; PC stubs movie_pc.c): the
  films' sound cues (table 0x17c730, 14 films), skip by any press unless the film was never seen
  (ClGameModePlay 0x7c9f5 / 0x7cad0 / 0x7b6b0 pass gcfg_fmv_played as the skip mode), the game's
  sound held. Mid-game films: PlayFMV (binding 216, 0xac900) -> playMidGameFmv 0x7c1a0 (name at
  0x435f90, object 0x435fb4), played between frames, then 0xc7100(object, 1). ClCinematicObj
  (PS2 0x241eb0-0x242430): CinematicPlay (173, 9 arguments; blends "Cut" 0 / "Lerp" 1), Stop
  (300), Preload (301), cinematicEnded = message 0x10 to itself. Checked by reading only.
- **CActor::Init checked** (2026-11-27): oracle `actor_init` runs the Xbox's CreateActor + Init
  (0xf3430, 0x82d70) and the port's actor_create + actor_init on every character of 13 levels with
  the path map, collision world and scene registration loaded on both sides: 1,463 characters, 0
  different. Set-up note for other tests: cs_load_world puts the world after the Xbox allocator's
  current end, so anything allocated afterwards lands in it - move X_ALLOC_PTR past the world
  (cs_base + world size) first. ClGameObj::Init (0x8c470) calls ClScriptObj::Init (0x92250);
  gameobj_init now does too (when a script VM is loaded), so every ClGameObj's script starts.
- **Trigger objects** (2026-11-27, src/game/world/triggerobj.c): CreateTriggerObj (Xbox 0xf1990,
  PS2 0x115010): after the name the position, the shape (0 quad, 1 box, 2 wedge) and 4 / 8 / 6
  corners; the ClTriggerObj constructor of the shape (0x96260 / 0x96310 / 0x96440: CCollObj's,
  +0x124 bit 6, shape +0x320, mask +0x324 = 0, the corners +0x2c0), SetPosition, createTrigger.
  The class (vtable 0x174c58) is CCollObj's but for SetActive (0x975e0: +0x111 bit 4, then for a
  box activatedCheck / deactivatedCheck 0x97380 / 0x974b0 - every active object of types 0-4 and
  0x17 whose type bit is in the mask and that the box holds gets 0x0d / 0x0e from the trigger,
  the player only while smPlayerCollides, when ClBard::playerCanTrigger) and SetSectorActive
  (+0x38, 0x971f0). buildPlaneNormalsForBox (0x968e0) loads its edges as 16-byte vectors over the
  12-byte corners (the w words are the next corner's x, and for the third face's point the
  shape word); five faces from normalised edge pairs, the sixth from two raw ones, x87 products.
  The inside test (0x970d0): from each face point to the object (3 higher for a character), the
  direction normalised, dotted with the normal in SSE single; outside below 0. The mask is set by
  the scripts (SetToTriggerOn*: on the script-commands branch). Fix in triggers.c: the manager's
  frame and createTrigger call SetSectorActive (+0x38), not SetActive. Oracle `trigger_obj`: 14
  levels, 489 triggers, 0 different.
- **No other character classes; ClSpawner and ClSiegeLadder ported** (2026-11-27,
  src/game/world/spawner.c, siege_ladder.c). The only CActor-derived classes are CActor and
  ClActorWarg: on the PS2 `__ct__6CActorFv` is called only by CreateActor, createFlockActor, the
  Bard's actorCreate / actorHeroCreate and the warg's constructor; on the Xbox only the vtables
  0x1741c0 and 0x1743c8 point into CActor's functions. Archers, catapult crews and bosses are
  plain CActors (their enemy record, brain and animation machines differ). The siege ladders
  (record type 0x18, 17top1 x 8, 18hole1 x 3) are ClSiegeLadder (vtable 0x174a90, 0x4e0 bytes),
  built on ClSpawner (type 0x0f, vtable 0x174b60, 0x480 bytes; in 11 of the 14 Xbox levels,
  21orth1 has 138) - ClGameObj-derived, not characters. ClSpawner: a pool of up to 9 objects
  (nodes at +0x3ec, 0x10 each: linked, next, prev, object), a waiting list (+0x3d0: count, head,
  tail) and a spawned list (+0x3dc), the pool count +0x3e8; a pooled object has +0x3b8 set (PS2
  +0x3c4) and +0x110 bit 21. SpawnObject (vtable +0xc4) takes the first waiting object: deferred
  Ressurect (message 1), position / MotionManager record at the spawner, a character (+0x124 bit
  9) turned the spawner's way through its brain (CBrain::SetHeading 0x53e00: the heading request
  unlocked, the goto point 100 ahead) and for kinds 1 / 2 given motion state 6, its rotation's z
  the spawner's, SetActive(1), Update(0), its path room where it appears (a ladder's top). Update
  switches off pooled objects still active and moves a spawned object that went back into the
  pool to the waiting list - only the first: the move clears the node's link, which ends the walk
  (as on the Xbox). RemoveFromPool lowers the pool count, so the next AddToPool reuses a node by
  that count - one still in a list if an earlier one was removed (the original then links it
  twice; scripts never do it). ClSiegeLadder: +0x4b0 height, +0x4b4 top = matrix x (0, 0, h),
  +0x4c4 targeting point = matrix x (0, 2, h + 1.1) (both in Update; Init only the top), +0x4ac
  the prop's ClStaticPropData (its +0 = the "prxb" data, box corners at +0x90), its collision an
  oriented box (type 3, movement-collidable) from the prop's box (getBBox 0x3da30 order 5 4 0 1 7 6
  2 3) scaled 1.5 across and 0.5 deep, then BoundingInfo::setObjectAligned 0x6b020 (mean corner
  from (0, 0, 0, 1): w = 1.125; six faces from corner triples, a face of three equal corners keeps
  (1, 1, 1, 1); then the box and radii 0x6a9d0), radius = the box's half diagonal across; Update
  occupies its path tiles, SetActive files it in / out of the scene. getStatus (raised) is rot.x <
  0.3 with 0.3 a double (FCOMP double [0x172328]) - encounter.c had read it as the float 4.17e-8
  (fixed). IsAlive (vtable +0xa0, 0x61260) is health > 0. Found on the way: ClScriptObj::Init
  (0x92250) calls MotionManager::SetMaster (0xc2cd0) before the scripts; BoundingInfo's
  constructor gives every vector w = 1. Oracle `spawner`: 13 levels x 2,000 rounds, 0 different.
  Not ported: AddToDisplayList 0x925b0 and determineModulationColor 0x92b00 (drawing; the
  `spawner_hooks.tint` hook), the Lua commands (156 SpawnAnObject 0xab520, 157 AddToSpawnPool
  0xa6480, 299 RemoveFromSpawnPool 0xa6520, 246 IsSpawnedGuyAlive 0xa6690 - left to the
  script-commands work).
- **ClHud / ClHudData, the HUD's game side, ported** (2026-11-27, src/game/hud/): the Xbox HUD
  (its own layout, not the PS2's): 21 elements (table 0x1baae4 {records, count, id}; templates
  0x1b2110.. copied by initialize 0xCF4B0 - the port reads them from the user's own Default.xbe at
  start-up, hud_load_layout; 160 records of 0xDC bytes: +0x34 a string pointer,
  +0x38 the record's own UTF-16 text (64), +0xB8 texture, +0xD4 / +0xD8 arc sweep / start).
  Elements: 0 health sword + arrows, 1 experience / kill meter / level up / pop-ups, 2-9 the aux
  health bars, 10 the 17-top meter, 11 villagers, 12 the tutorial's controller pictures, 13 the
  orcs' count, 14-20 Sharku, Troll, Saruman, Lurtz, Orthanc, Watcher, Catapult. All ClHud state
  is static data at 0x4a0390-0x4a90d8 (map in hud.h), ClHudData at 0x4acaf0-0x4acbb8. tick
  0xCFC50 and every function it calls ported (addresses in hud.h). Findings: the aux elements'
  enable flags ARE elements 2-9's switches, rewritten from ClHudData every tick; the aux bar's
  portrait for a name not in its list of 11 uses the slot number as the texture index; the
  health bars step at most 5 units a frame from the width the last value gave (not from the bar);
  the arrow count and the orcs' count are sprintf("%ld") into the record's own text; Orthanc's
  text is getString(0x78) + " floor " + getString(0x1c) + " 20" and keeps the old text when the
  string is missing (then grows); the controller pictures follow the player's brain target
  (ClPlayer 0x98860 enemy type +0x2f0 if +0x124 bit 9, 0x98890 its animation state id): type 2
  shows picture 0 (strings 0x1d0 / 0x1d1), type 0x1a picture 1 (0x1ce) while the target's
  animation is 0x2d, else picture 2 (0x1cc / 0x1cf); initialize leaves 0x4a5594, 0x4a1ad4,
  0x4a1acc, 0x4a84b0 as they were. The recomp's own patches of these functions (twotowers_manual.c:
  E3 HUD, co-op, villager log) are pass-through with e3_hud=0 and co-op off. Hooks connected by
  hud_connect_hooks: player_hooks.hud_used_ability / hud_kill, damage_hooks.meter_now / meter_max,
  actor_hooks.player_death (camera first, then disableElement 0..0x14 and resetAux, as Die
  0x838e0). Left as hooks: sounds, the HUD's ClFader, the strings (Orthanc), the player's target
  (target_kind / target_anim: ClPlayer's owner), GetMaxHealth. Oracle `hud_tick`: 0 different on
  14 levels (docs/verification.md). Not ported: the scripts' HUD bindings (SetAuxHUD 0xad0a0,
  InitHelmsDeepHUDs 0xa7950, Inc / DecHelmsDeepHUD, ToggleHudElement 0xa7e30, SetHudMeterFlashRate
  0xa7ea0, HUDToggle 0xad540 ...) - they call the functions here.
- **ClProp, the level's props** (2026-11-27, src/game/world/prop.c, prop_bindings.c; Xbox vtable
  0x174980): record types 7 "propObj" (scenery: crates, carts, barrels, gates, bomb stacks -
  343 in the 14 Xbox levels) and 0x16 "weaponObj" (the weapons lying in the level and carried by
  characters - 2,521) now load as ClProps instead of placeholders. CreateProp 0xf3ac0 (the record:
  +0x00 position, +0x0c rotation, +0x18 model, +0x1c destroyed model, +0x20 / +0x24 mesh and
  animation set of moving parts, +0x28-0x30 textures, +0x34-0x3c three damaged models,
  +0x40-0x5c four damaged diffuse / gloss textures, +0x60 a flag, +0x64 the pickup it drops,
  +0x68 a particle on each piece; the assets found in the level bundle newest first), the
  constructor 0x8fd80, Init 0x8ffe0, Update 0x90240 (scene tick, a scenery prop's path room and
  doors, the MotionManager, a blast's damage as kind 0x10, a destroyed prop's moving parts and its
  pieces fading over 4 s, the bounding info and the triggers), HandleMessage 0x91ac0 (a weapon's
  blow 3, an animation's end 0x2d triggers 5, SetMatrix 0x2e, detach 0x2f), Struck 0x91920 (who
  may hit it by attacker type, the enemy record 0x65's third, a devastating blow taking all its
  health when it breaks on devastating, the player's damage multiplier), applyDamage 0x92000 (the
  record's damage particle, a random damage sound by chance with a random pitch, then ClGameObj's
  and checkForBreakage 0x91dc0: models 0-2 / textures 0-3 by the record's DAMAGED*_HP), Die
  (+ its pickup), Ressurect, SetActive (scene registration), SetPosition / SetRotation (the
  matrix as the Xbox builds it), SetDamageState 0x91d40, setupDestroyedStaticProp 0x91bf0 (each
  part of the destroyed model a piece riding a ClTetraBody: associateProp 0xdcf10, updateProp
  0xdc010), UpdateBoundingInfo 0x91200 (the model's box through the matrix, scaled for the
  collision box; setObjectAligned 0x6b020 / setAxisAligned 0x6a3f0), EndMovementChecks 0x90eb0,
  setEnemyDBID 0x8c850 (ClGameObj's), and the commands SetDamageState [62], SetPropUsesLocalDamage
  [450], GetPropBrokenState [444], SetPropBreaksOnDevastating [383], SetWhoCanHitProp [382],
  FallingTreeHit [242] (breaks the tree when it is hit within the given angle of the side it
  falls away from; shakes it otherwise).
  ObjClass: "ClProp", prop_init, prop_update, prop_handle_message, prop_set_position, prop_die,
  prop_apply_damage, prop_set_active (obj_set_rotation / obj_set_alpha dispatch to it too). There
  are no separate door / gate / lever / switch classes in the game: they are props (or script
  objects) driven by their scripts with SetDamageState, MoveTo / RotateTo and triggers. Oracle
  `props`: 14 levels x 3,000 operations, 0 different (docs/verification.md "Props"); it found a
  bodies.c bug (a piece's age compared after rounding) and fixed it. Hooks / not ported: drawing,
  the modulation colour (prop_hooks.tint), the rumble, the pieces' particles, the Bard's control,
  the oriented box of an animated prop with OBB collision.
- **ClCheatCodes ported** (2026-11-27, src/game/frontend/cheats.c / cheats.h): initialize 0xc5b30
  (called when the pause opens, 0x7c5fd), tick 0xc5b50 (the first thing handlePauseInput 0x7b950
  does) and the 13 effects. The Xbox tick needs only Left trigger (6) and Black (0x10) held (the
  PS2's 0x296910 wants all four shoulder buttons); the first of Up/Down/Left/Right/X/A/D/B (2-5,
  0xb-0xe) taken by getAndDebounce goes into the entry (sCurSequence 0x43c5b0, sEntryIndex
  0x43c5c0); after four it is matched against scCodes (0x1b13d0: 13 x {4 buttons, function,
  condition}, static data in the .xbe, read by cheats_load from the user's Default.xbe - the PS2
  builds the same table in __sinit 0x37f040). On a match the triggers and White / Black are taken
  with getAndDebounce (so they count as used until let go: a second code needs them pressed again)
  and tick returns 1; condition 1 = never, 2 = only with getMissionComplete(12, hero 4) == 1 (the
  game finished), else forceSfx 0xd9 and the effect. Codes (buttons in ClPad numbers; the
  condition): invulnerable 11 13 12 14 (2), all skills 11 14 11 14 (2), mini enemies 11 11 12 12
  (2), always devastating 13 13 14 14 (2), infinite missiles 13 14 12 11 (2), restore health 11 3
  12 2, restore missiles 12 3 11 2, +1000 experience 12 3 3 3, slow motion 11 14 12 13 (2), level
  2 / 3 / 4 / 5 skills 14 5 14 5, 11 2 11 2, 13 4 13 4, 12 12 3 3. Effects: the skills give the
  hero's own list (heroes 1 and 4 the same, 2 and 3 their own; all skills = 0,1,4,2,3,5,10,0x10,
  then levels 2-5, then restore health); invulnerable toggles the player actor's +0x110 bit 0 (the
  bit applyDamage answers 1000 for - not 0x43b1c0); mini enemies flips 0x8d24dc and calls vtable
  +0x1c (CActor 0x869a0: the model's flag) on every type-3 object in CYoGameData's lists (mask
  0xffffcfff: not the anim / brain machine lists); restore health only heals when HP > 0; slow
  motion asks ClBard first (pending / playing) and else ClClock devSlow 0xe3530 / devUnslow 0xe3610.
  Nothing in the retail Xbox game sets the four jump flags 0x43c5c4-7 (msGotoLevelSelect,
  msGotoLevelEnd, msGotoMainMenu, msPauseCheatOn): tick clears the first two each frame,
  initialize all four; handlePauseInput only looks at them in a frame tick returned 1. The pad:
  ClPad::get 0xe88b0 / getAndDebounce 0xe8960 work on the active pad (0x1cb8b4; the pad argument
  is ignored): used mask +0x44 (0x6b2784), held word +0x4c for the d-pad, one analog byte at
  +0x1a + n for the others (the triggers, X, A, D, B, White, Black: n from the word table
  0x1cb8b8, which also names their used bits); the pad update 0xe7db0 clears the used bits of the
  let-go buttons. Oracle `cheat_codes`: 0 different (docs/verification.md).
- **Leaving a level: the level heap** (2026-11-27, src/game/world/level_heap.c, objects.c
  world_unload_level, level.c level_end). The original has no destructors for level things:
  operator delete (PS2 `__dl__FPv` 0x1703a0) is an empty function, and only 35 `__dt__` exist in
  the PS2 symbols (game modes, tests, CYoGameData, ClFlockerObj, ClSpawnElement - none for
  objects, machines, figures). Every `new` takes from ClMemory's bump heap (allocate 0x1705a0 /
  0x170710; permanentAllocate 0x1703c0 takes from the top for start-up data). Leaving a level is
  ClGameModePlay::exit (PS2 0x165c40, Xbox 0x7b6b0): unless the next mode is 10 (shop) or 5
  (options), which keep the level, it clears the respawn data (when asked), closes the death
  film, then CYoGameData::ResetAll (0x1104b0 / Xbox 0xf2a60: zeroes the 32 type lists, the 0x800
  hash table and the second set at +0x27b4; ClRumbleManager::reset, ClScriptVM::Reset,
  ServiceManager::Reset 0x15af00 / 0xc80d0 - each service's requests' first 0x14 bytes cleared,
  MessageManager::Reset, ASManager / BSManager::Reset (just their 256 pointers and count),
  PathMapManager::Reset (its pointers and the tile / branch pool indexes), ClFlockManager::reset,
  setWeaponTrailEnable(1)), ClGameSound::reset (0xc4010: emitters cleared 0xc3a10, voices
  stopped), ClDisplay::flush and ClMemory::reset (0x170890 / Xbox 0xe6ae0, prints "INFO: {vHeap
  reset}"): the heap pointer goes back to its start, so everything the level allocated is gone
  at once. The port keeps a list instead of one block (no need to reserve the largest level up
  front on the Vita): level_alloc records the objects (placeholders, script / camera / trigger
  objects), the machines and their states, rules, branches and transitions, the characters'
  blocks and brains, the spawner blocks, the controllers, figures and their stream / bone
  tables; world_unload_level does ResetAll's steps, the sound emitters, frees the port's own
  path map, gameplay databases and particle-asset copy, then level_heap_reset. level_end calls
  it (not for the shop / options); world_load_level calls it first too (a guard for code that
  loads level after level). Measured (tests/level_cycle.c, 14 Xbox levels, 60 frames each): a
  level allocates 0.15 MB (21orth2) to 3.90 MB (21orth1); before, all of it stayed, 29.5 MB
  for every round of 14 levels; now 0 bytes remain after each level.
- **Script commands, batches 7 and 8** (2026-11-27; the Xbox's script functions from its table
  0x1755e0, entry k's function at +36 of 40 bytes, cross-checked with the PS2 w* names): 40 more
  commands. src/game/hud/hud_bindings.c: SetAuxHUD 262, InitHelmsDeepHUDs 361, Show / Hide /
  Inc / DecHelmsDeepHUD(s) 362-365, ShowVillagerRescue 366, IncVillagerRescue 367, DecOrcHealth
  368, InitOrcHealth 370, ToggleLadderIndicator 381, SetHudMeterFlashRate 395, SetOrthancFloor
  443, ToggleControllerButtonFlash 487, LetterBox 297, SetInGameFader 284.
  src/game/world/spawner_bindings.c: SpawnAnObject 156, AddToSpawnPool 157, IsSpawnedGuyAlive
  246, RemoveFromSpawnPool 299. src/game/player/player_bindings.c: ReportCurrentStance 181,
  SetStanceDamageMultipliers 182, GetCurStanceDamageMultiplier 183, SetRespawnId 472,
  HeroSpecificTrigger 285, EndMission 140. actor_bindings.c: ToggleShimmer 249, DirServiceOff
  492, Bleed 203, FollowLeader 122, StopAllDamageBoxes 498, LockHeadingToTarget 44,
  MakeActorFaceSomething 385, BrainFaceTarget 314, BrainWalkIn 310, BrainWalkOut 311,
  AddTargetWeightingActor 256, ClearTargetWeightingActor 259, ResetArbitTargetList 288,
  BeginDamaging 193. Installed from events.c.
  Findings: the HUD's "in-game fader" is the ClFader at 0x4a6ca8 that ClHud::tick ticks at its
  end (0x3ec40, ECX = 0x4a6ca8 - not 0x4a90d8 as hud.h said; initialize only sets its colour,
  0x3ebe0); now ported in hud.c (hud_fader_tick, x87: the sum is compared before rounding), the
  two HUD fader hooks are gone. setInGameFader 0xcf3b0: "all black" 0 (alpha 0), "fade in" 1
  (alpha 0, rate 1 / t), "no black" 2 (alpha 1), "fade out" 3 (alpha 1, rate 1 / t); an unknown
  name passes the time's float bits as the mode. LetterBox: "slide on / off" 1 s, "pop on / off"
  -1 (at once). CActor::Bleed 0xe47d0 is empty on the Xbox. CBrainTargetingInfo::
  ResetArbitraryWeighting 0x54290 shifts its list from the top down, so every entry after the
  removed one becomes a copy of the old last (kept). EventLockHeadingToTarget 0xc6990 turns only
  when the target is already within the angle of the actor's facing (0xc6900, headings folded
  once by 2 pi); without a target the player takes the camera's heading (or the remembered one)
  plus the stick's. CBrain::FaceObjPlusOffset 0x548d0: unlock, goto = the target, or with an
  offset the point 120 round the body. MessageManager::BeginDamaging 0xc7250 = message 0x34
  (+0x14, +0x18, +0x1c the three numbers, the last rounded down). The run-time pi / 180 is
  0x43b98c (static initializer 0x1104f0).
  Deviations (the original reads / writes through NULL or out of range, or uses a stale
  register): unknown names, objects without a brain or a DirService request, an aux bar for
  an unknown object, ladder indicators outside 0-7, an unknown LetterBox name, spawner commands
  on an object that is not a spawner - all do nothing and log (details in each file's header).
  Oracle: `actor_bindings` (122 entries), `hud_tick` (now also 16 HUD commands through the
  Lua stack with made-up Lua strings in guest memory, the Helm's Deep wall-damage requests
  compared), `spawner` (half of its pool operations through the 4 commands): 0 different on
  14 / 14 / 13 levels (21orth2 has no path map for the spawner test). docs/verification.md.
- **Script commands still not ported** (as of 2026-11-27, most are there since - see "The levels can be won by playing"; the scripts call 47 more kinds, by
  script_check's count). Left to the props session: SetDamageState 62, SetPropUsesLocalDamage
  450, SetWhoCanHitProp 382, SetPropBreaksOnDevastating 383, FallingTreeHit 242 (prop_bindings.c).
  Need a system or piece not ported: (AttachToBone 96: ported 2026-12-01, see below); particles: PlayPFX 191, KillPFX 192,
  AttachPFXToBone 410, DetachPFXFromBone 411, Start / StopPlayerWeaponPfx 291 / 292 (the
  manager is ported - the oracle needs its set-up); projectiles: FireProjectile 168
  (ported 2026-12-01, see below), (FireProjectileFromObject 255: ported 2026-12-01, see below),
  KillProjectiles 414; CActor damage and death: CauseDamage 177 and KillAllEnemies 483
  (applyDamage's side effects), DeactivateAllEnemies 497 and AreaActivate 484 (CActor::SetActive
  0x815f0 on the Xbox side), BurstIntoFlames 281, EnableGradualBurn 380 (0x81e50 + 0x86bc0),
  (OverrideCharStats 234: ported 2026-12-01, see below); brain / EventManager: (Alarm 201: ported 2026-12-01, see below), ObjectGoto 18 / PatrolToNextPoint 186 (EventGoto 0xc61d0 -> CBrain
  0x53c50, ClPatrolPath objects not made),
  PlayAnimation 20 (CAnimObj 0x86580), PlayLinkedAnimation 280 (ClLinkedAnimDB); the player:
  TeleportPlayerTo 446 (CActor SetPosition /
  +0x64 / SetFacing), ForcePlayerWeaponObbTestOn / Off 469 / 470 (a 5-slot list at 0x43b0e8 -
  player.h names those words f0e8..f0f8 - and its reader in the combat code); rendering / world:
  SetDecal 476, ShowSector 250, SetReflectionParams 447 (world +0x4810 / +0x480d),
  SetRain*Factor 326-329 (ClRain), SetInstancedCharactersEnabled 441, AddToGibsPool 458,
  WeaponTrailEnable 379, LightGlowEffect 251 (light_glow_create is ported; the texture comes
  from the object's +0x170 list), SetupLookAt 276 (ClLookAtObj, record type 4, not made);
  sound / rumble: (SetDfx 111 ported 2026-12-02), ToggleSoundPath 108 (ClSoundPathObj, type 0x14, not made),
  PadVibrate 200 (ClRumbleManager). In real play (level_run, 600 frames) these are also called
  and not in script_check's count: WeaponCollisionOn 49 (only files a Weapon2World request,
  0xc6750 -> 0xba020: left to the services session, which ports that service), WaterDroplet
  319 (1,420 calls in 18hole1; particles, 0x4a470), GotoPoint2 401, GetWargRetreatPoint 445,
  346, 373, 236 (a few calls each). Ported 2026-11-28 (see below): ObjGetFacing 133 and batch 9
  (SetTarget 28, ActorFaceObjPlusOffset 127, Attack 30, Probe 135, BrainProbe* 305-309,
  Pause / UnpauseTimerTrigger 357 / 358, DefAttackOn 375, SetNumWargCylinders 477,
  SetTorsoTrackOn 488, DirServiceOn 491, Chase 29, Stalk 387, ChaseLeader 126,
  ActorRunInHeading 137, BrainStrafeLeft / Right 312 / 313, GetDist 478, FlagAttacking 195,
  SetPlayerOnAttackTrigger 386, LOS 402, OnComboBreak 348).
- **The service request pool filling up from level to level** (2026-11-27, service.c
  services_allocate, level.c level_start / finish_one). Cause: the game never called
  services_init (only tests/services_check did), so services.services[] stayed empty in the real
  game: every request was taken from the pool and linked into a service no one ever ran, and
  ServiceManager::Reset walked no lists, so nothing was ever freed (the warnings showed
  "(null)": the services had no name). The Xbox: allocateServices (0xc7b20) is called by
  initAndLoad (0xf2c50, call at 0xf2eb3) at every level start, before 0xc6eb0 / 0xf20a0 and
  ResetAll (0xf2a60). It `new`s every service (operator new 0xe6b50, the level heap) with an
  empty list; it does not touch the pool or its cursor (+0x32000) - only the global's
  constructor 0xc7ae0 (each request's first 0x14 bytes, the cursor, the 0x28 slots) clears them,
  once. The previous level's requests are freed by ClGameModePlay::exit's ResetAll, which walks
  the old services' lists. The port: services_allocate = allocateServices (the slots only),
  services_init = constructor + services_allocate (tests); level_start calls services_allocate
  then services_reset. Second piece: finishParseBFFEntries (Xbox 0xf55e0) reads +0x3b8 (Obj.in_pool)
  and sends Ressurect (message 1) only to characters NOT waiting in a spawner's pool. Writers of
  +0x3b8: ClSpawner::AddToPool 0x93250 (1), SpawnObject 0x930f0 (0), wMakeReadyForRespawn 0xab5b0
  (1 / 0 by a float compare), wResurrect 0xafd20 (0), and ClGameObj's constructor (0x8cf70,
  0). The port sent it to every character. Each Ressurect takes 5 requests that live as long as
  the character (Obj2Pathroom, Obj2World, DetectTarget, Range, FaceZ): 21orth1's 276 pooled
  characters (AddToSpawnPool, script command 157) need 1,380 on top of the rest; the pool has
  0x500 = 1,280. So the 107 warnings of a single 21orth1 run are a port bug, not the original's:
  they need command 157 too (ported on branch claude/vigorous-tu-b1c756, not merged yet). A trial
  merge of that branch with this fix: 21orth1 0 warnings, level_cycle 2 rounds 0 warnings.
  Effect of services now running in the game: 16rohan3's hero stands on the ground at frame 600
  (z 0.58, room 0; before z 7.79, room -1: no world collision) and that level's script errors drop
  from 2,985 to 1,189 in 600 frames.
- **ObjGetFacing 133** (2026-11-28, actor_bindings.c b_obj_get_facing; Xbox 0xab010, PS2
  wGetFacing 0x1e5730): one name; returns the heading +0xe8 times 180 / pi (the float at
  0x43b97c). The Xbox reads through NULL for an unknown name; the port returns 0. 16rohan3's
  script errors in 600 frames of level_run: 118 -> 20. Next by calls there: SetTarget 28 (1,189
  calls: EventManager 0xc6010) and ActorFaceObjPlusOffset 127 (0xa55b0: looks up the first name
  but uses only the second, CBrain 0x548d0 with the offset x pi / 180).
- **CActor::StruckByExplosion toward the camera** (2026-11-28, Xbox 0x834b0;
  actor_struck_by_explosion_launch in actor.c, replacing actor_hooks.struck_by_explosion). The
  Update passes damage, pressure, push, the hurting blast's centre and 0; only push and the
  centre are read. Nothing with flags +0x110 bit 0, +0x4ee set (already thrown) or +0x49c bit 6,
  or while SetBlastThrowParams' second value (0x438398, the time x 4) is below 0. Distances are
  0x7f9e0 (b - a on the x87, then x^2 + y^2 in SSE, no root). Thrown toward the camera when the
  blast is within 15 (x, y) of the character, the speed above 0, the character nearer the player
  camera (ClGameCameraObj +0x50) than the blast is, and acos(dot_xy(norm(cam - blast),
  norm(pos - blast))) < pi/4 (0x1c550 = the x, y dot in SSE; acos 0xff834). Then: an offset by the
  camera from SfRandf (< 0.3: x + 6, < 0.6: y + 6, else z + 3), gravity z = 2 x SfRandf, the spin =
  the params' vector with x = SfRandf x 8 + x - 4, and the starting velocity from 0x808d0
  (registers: ecx out, edx gravity, esi target, edi from, the time on the stack: (target - from)
  / t - gravity x t / 2, x87 roundings; below 1e-5 s x, y, z are 0), normalised (D3DX), times the
  params' first value (0x438394) and (1 - SfRandf x 0.1); anim input 0x2b. Otherwise the push x
  1.5 with gravity -2, input 0x2f. Both: MotionManager StopAll (0xc2700) and Throw (0xc29e0,
  for the time = the second value), input 0x13 if the push comes from behind (0x82700), lock
  target / +0x4c0 cleared, +0x4ee = 1, the input, DeferMessage(0x16, itself), rule arguments
  2000 / none. The target's w (and so the velocity's w) is an unset stack word on the Xbox; the
  port uses 0. Oracle `actor_struck` (extended): 14/14 levels, 0 different.
- **ShowSector** (2026-11-28, wSetSectorVisible Xbox 0xb4220 / PS2 0x2883f0, lua_lib[250];
  src/game/world/sectors.c). ClWorld::loadFromMemory 0x447e0 makes a byte table of 1s (0x3c35cc,
  flag 0x3c35c8) only for a world with no portals (header +0x14 = 0); setSectorVisible 0x43f70
  sets one byte; ClWorld's draw 0x45430 draws, for such a world, only the sectors whose byte is
  set. It does not touch ClWorld::isSectorActive (0x434b0, the sector table 0x3c35c0 +4; the
  port's world_sector_off). On the Xbox a world with portals has no table (a ShowSector there
  would write through 0); the port ignores it. 7 of the 14 Xbox levels have no portals. For the
  renderer: world_sector_visibility(). Oracle `show_sector`: 14/14, 0 different.
- **Camera solvers**: all 34 entries of cam_solvers[] are set (special.c landed the last six);
  nothing is NULL any more.
- **ClRain::initialize / ClWind::initialize at the level start** (2026-11-28, Xbox 0x4c260 /
  0x4d940, PS2 0x283620 / 0x28a590; src/game/world/weather.c, level.c). ClGameModePlay::enter
  (Xbox 0x7cad0) after finishParseBFFEntries: preloadLevelStartCinematic (0xf2630), ClRain,
  ClWind, the mid-game film name cleared (0x435f90). (The PS2's ClFog::setState there has no Xbox
  counterpart.) The rain record is ClWorld +0x54 (in the file too: an offset, 0 none), +0x20 the
  kind (getRainEffectType 0x43c40; hasRain 0x43c00 = 0, hasSnow 0x43c20 = 1), +0x24 / +0x28 the
  snow textures (0x44180 / 0x441b0: index x 0x80 into the world's texture list +0x40 -> +0x10).
  Without a rain / snow record nothing is set. Rain: 0x600 drops (0x30 bytes each) and 0x80
  others (0x1600 bytes), 0xc000 / 0x5000 byte buffers, values 0.0006 / 30, 0.05 / 0.1 (0x4b890),
  0.0005, 0.125 / 0 (0x4b910, + its slope / 0.5), 60, the delta (0, 0, -1, 1: getRainDelta
  0x43f40) and the offset direction (0.1, 0.1, -0.9899). Snow: 0x80 + 0x80 (0x1800 bytes each),
  0xa00 bytes, 0.0006 / 20, 0.05 / 0.1, 0.01 / 10, 45. Both: colour 0.8 x 3 (0x4b9b0, clamped),
  3, on = 1, sDeltaTime 0x40f818 = 0. ClWind: 16 words at 0x40f9a8 (unit w's, 1 at +0x30, 0.6).
  Levels with a record: 02gate2 snow; 17top1, 18hole1, 20yard1 rain. The port gives the platform
  level_weather (weather.h) with the buffer sizes. Oracle `weather`: 14/14, 0 different.
  preloadLevelStartCinematic: ported since (the next entry).
- **The level's smaller object kinds** (2026-11-28, src/game/world/levelobjs.c, fx/pfx_manager.c
  pfx_level_create). loadObjectInstance (Xbox 0xf5bc0) cases 4 CreateLookAtObj 0xf1f40, 8
  CreateLight 0xf2810, 9 createParticle 0xf1880, 0x10 CreateCinematic 0xf5810, 0x12
  CreatePatrolPath 0xf1ce0, 0x14 CreateSoundPath 0xf1d80, 0x15 CreateMusicChangeObj 0xf1e90,
  0x1b CreateEffectObj 0xf4dd0, 0x1f CreateCollisionPlane 0xf1ff0. Cinematic, patrol path, music
  change and effect keep ClScriptObj's vtable (0x174830: Init 0x92250, no Update); look-at
  0x1746d0 (Update 0x8e0c0), sound path 0x17b3f0 (Update 0xc5570), particle 0x174798 (the
  manager's ClParticleObj), collision plane 0x1745e8 (Init 0x895e0, Update 0x89930; a CCollObj).
  Each constructor sets its kind's +0x124 bit: 0x1000 cinematic, 0x2000 patrol path, 0x10000
  sound path, 0x40000 effect (with +0x110 bit 0x1000: on from the start), 0x80000 music change,
  0x200000 look-at, 0x400000 collision plane. CYoGameData's asset lists (+0x2784): 0 tag 300
  (the node is the CAsset + 4), 1 tag 200, 2 tag 100, 3 tag 150, 6 tag 750, 7 / 8 / 9 tags
  905 / 906 / 907 (parseBFFEntries 0xf5e50 leaves out subtitles named 0xf). Cinematic record:
  word 0 level-start, 1 its respawn id (not word 0xb as the decompiler has it), 2-3 / 5-6 the
  blend in / out names, 4 / 7 their times, 8 bit 0 hide (a float 1.0 there: never hidden), 10
  the BRX, 11-13 the subtitles, 14 asset count, 15.. {index, name}. Every level-start record
  fills playLevelStartCinematic's ClBardParams at 0x1d8000 (+0 bit 2, +8 / +0xc the names in the
  record, +0x10 / +0x14 the times); the one whose word 1 = sRespawnData becomes
  spLevelStartCinematic 0x8d2488 (cleared by initAndLoad 0xf2c50). preloadLevelStartCinematic
  0xf2630 = preloadCinematicAndWait 0x17730 (bard_preload) on its BRX; playLevelStartCinematic
  0xf2640 = cinematicPlay 0x89330 with 0x1d8000 (not called by the port yet). Patrol path: word 1
  count, x y z each (32 kept, w 1). Sound path: pos words 1-3, rot 4-6, count 7, the points, then
  the sound id (+0x374) and its range (+0x378, _ftol); +0x380 = 200, +0x384 = 20, +0x388 = 1;
  toggle 0xc54a0 flips +0x388 and stops the sound (ToggleSoundPath 108 = 0xb3d30, only for
  +0x124 bit 16). Effect: pos, rot, word 9 count, 10.. texture names (list 0; the object keeps
  the CAsset), then vtable +0x64 / +0x68 (the MotionManager copies). Collision plane: pos, four
  corners (+0x2c0), word 15 -> +0x2f0; Init = CCollObj::Init, setCollisionType 3, an oriented box
  (0x6b020) from corners 1, 0, 3, 2 and the same four minus the unit normal of (c0 - c1) x
  (c0 - c3), the scene registration; Update: bit 3 off, bit 0x2000 = its sector active (before
  the tick), the scene tick, bit 0x4000 (0x52520) = the tick's "seen". Look-at: SetupLookAt 276
  (0xad450) = SetActive(1), timer 0, radius +0x170, time +0x174 (written whatever the object is,
  no null check); Update counts +0x178 up while +0x110 bits 0x1000 / 0x4000 are on and switches
  the object off past the time (the unrounded x87 sum) - on its first frame unless set up. The
  player's look-at search reads +0x170 (player_hooks.lookat_radius). Particle record: word 0
  set = no object (the Xbox makes and drops it), pos 2-4, rot 5-7, effect 8, sector 9, fixed
  sector 10 (SetSectorIndex 0x97920); Init = CCollObj::Init. Light record: kinds 0 / 3 / 4 go to
  ClWorld's light list (0x23410, a type-8 object filed in the lists too; the port: data to
  level_light_hook), kinds 1 / 2 - the only ones in the levels - make nothing. Oracles
  `level_objs`, `pfx_level`: 14/14, 0 different. ClSoundPathObj's Update (0xc5570): with a
  player (0x43b15c) and +0x388 on, the path's nearest place to the player's (x, y, z, w)
  (0xc50f0 on the view 0xc44c0 {+0x170, +0x370}): 0xc4aa0 gives each segment's projection,
  distance (0xc4990, point to line, x87), fraction and an inside flag (both end dots >= 0; else
  the nearer end, fraction 0 / 1; the last point: itself) - the inside projection uses
  sqrt(dist^2 - |P - A|^2) / |S|, NaN unless P is on the line; the smallest distance among points
  1..count-2 (point 0 otherwise) and, when the segment before (else after) it is inside, a place
  between those two projections by 0xc44d0's ratio acos(n2 . p) / acos(n2 . n1) (normals of the
  bend's two arms in (x, y), each flipped toward the other arm; the player's direction with its
  raw z); else that point's projection. No sound playing: start one (ClSound::playSfx 0xed2f0:
  +0x374, volume 1, pitch 0, the place, dropoff = +0x378, rear mono, group 0) when the distance
  is within +0x380 + 5; playing: stop it past +0x380 + 20, else move it to the place
  (0xea740). 0xc50f0's arrays hold 20 points. Oracle `level_objs` (extended): 14/14, 0
  different.
- **Script commands batch 9: what real play calls most** (2026-11-28, actor_bindings.c, the
  "batch 9" block; player.c/h: `player_last_attack_type` = gLastAttackType 0x1b11f0 (start 3)
  and `player_attack_trigger` = 0x43b1d4 (player.h's byte `f1d4` is really this pointer's low
  byte; left as it is)). 26 commands, each with its Xbox address in the block's header:
  SetTarget 28 (CBrain::SetTarget 0x54410 = brain_set_target(t, 100, 3, 10)),
  ActorFaceObjPlusOffset 127, Attack 30 (CActor::Attack 0x80410), Probe 135 and BrainProbe
  Forward / Back / Left / Right / All 305-309 (Brain2World requests through CBrain 0x54110 ->
  0xbacc0), Pause / UnpauseTimerTrigger 357 / 358, DefAttackOn 375, SetNumWargCylinders 477
  (the CollObj's `parts`, +0x550), SetTorsoTrackOn 488, DirServiceOn 491, Chase 29 / Stalk 387
  / ChaseLeader 126 (CBrain::Chase 0x53d50 -> BrainGoto with path finding), ActorRunInHeading
  137 (CActor::RunInHeading 0x802c0, the quarter snap 0x7fa90), BrainStrafeLeft / Right
  312 / 313, GetDist 478, FlagAttacking 195, SetPlayerOnAttackTrigger 386, LOS 402,
  OnComboBreak 348. Findings:
  - ActorFaceObjPlusOffset: Ghidra's C says it uses only the second name; the machine code
    reads the brain of the FIRST object (ECX = first->+0x494) and faces the SECOND. The offset
    is degrees x pi / 180 (0x43b98c); BrainStrafeLeft / Right pass theirs unconverted.
  - BrainProbe*'s request flags are the scale argument's float bits & 0xfffffe00 | the
    direction bits (the compiler reused the register); Probe's bits 9-31 are left-over stack.
  - Attack's linked attack (an enemy, type 3, whose brain targets the player; enemy record id 4
    when the player is alive and the hero's stats +0x80 is 0, id 0x5e always, others when the
    record's block time +0x138 <= the player's blocking time 0x43b1b0) needs CAnimObj 0x26d20:
    still the hook player_hooks.can_link (NULL in the game: no linked attacks yet).
  - Two run-time constants: 0x4382ec = 2 pi (0x10e010) and 0x43c604 = pi x (1 / 180) in floats
    (0x1114b0; the same value as 0x43b98c).
  - Chase's default stop distance is the body's Xbox +0x344 = PS2 +0x348 (`dist_hold`).
  Effect in level_run (600 frames): unported command kinds per level 2-20 -> 1-11; script
  errors 16rohan3 20 -> 0 (17top1 3 and 20yard1 7 unchanged). Oracle `actor_bindings`: 14
  levels, 0 different. Not ported here: WeaponCollisionOn 49 (services session), OverrideCharStats
  234 (vtable +0x98 / +0xa4 health calls, the enemy record), Alarm 201 (CBrain::Alert 0x54c50:
  a walk over the type's object list, message 5).
- **The ServiceManager is complete: Weapon2World and ClContainer ported** (2026-11-28,
  src/game/world/weapon_services.c). The Xbox's allocateServices (0xc7b20, oracle mode
  `svc_handlers`) builds 39 services in slots 1-0x27. Against the port's services_init the gaps
  were: 0x14 FaceService (handler 0xc1070, PS2 0x143550), 0x15 MoveForwardService (0xc1fd0, PS2
  0x145a20), 0x19 Weapon2WorldCollisionService and 0x1e ClContainerService. 0x14 / 0x15 are built
  but never get requests: neither executable has a CreateRequest for them (no PS2 symbol; on the
  Xbox every request maker - the 36 callers of GetNewRequest 0xc7950 plus the inlined ones - sets
  another type; MotionManager::Move / Bump are ComponentMotion's), so they are left out. The
  other two are ported, with checks against the Xbox (docs/verification.md). Neither gets
  requests from the shipped levels: the only maker of Weapon2World requests is
  EventManager::EventWeaponCollisionOn 0xc6750, called only by the script command
  WeaponCollisionOn (49), and ClContainer's only maker is RegisterContainerService (210).
  script_check finds no call of either in the levels' scripts, but the script-commands session
  saw WeaponCollisionOn run in play (level_run, 600 frames: 1-4 calls in 9 of 14 levels), so
  Weapon2World is used (the command is bound now, see below); 210 stays unused.
  - Weapon2World (CreateRequest 0xba020: attacker, weapon, damage, kind, radius, test kind,
    two trail words, die condition; the object-type mask from the attacker's type and its
    enemy record's ENEMY_DAMAGE_ALLIES (vtable +0x20 = 0x8cf50) or gAlliesHittable 0x43bac0:
    0x1000088 / 0x800086 / 0x80008e). HandleRequest 0xbe0d0 never asks RequestIsDead: an
    attacker off screen (+0x49c bit 8 clear) strikes its brain's target (or that target's damage
    proxy) with a 40% SfRandf chance and the request ends; on screen the weapon trail is fed
    (0x24500, hook) and, while +0x466 is set, the swing from the weapon's last matrix (+0xa0) to
    its matrix is tested (blade middle for tests 2 / 4, origin for 3) with
    isSphereIntersectionObject, plus ClPlayer's forced OBB list (0x43b0e8, 5) for the player's
    test-2 swings; a weapon lying in the level splashes at its owner's water surface (droplet
    0x4a470 + particle 200). Each new object hit: YourWeaponCollided, StruckByWeapon (where = the
    swing's start, direction = the swing; enemy 0x61 attacking: the target + (0, 0, 3)); a
    character also gets EventSparks 0x5a / 0xab-0xad (enemy 0x26; the player's anim input 10) or,
    unless blocking within 90 degrees of the attacker (0xbe040) / a blocking unstunned warg,
    CActor's struck sparks 0x82eb0 and blood 0x83000 (hooks). HandleOBBCollision 0xba110 (objects
    with +0x124 bit 8 in test-2 swings): NUM_SAMPLES blade points, each swing segment against the
    animation set's oriented boxes (ClAnimBin 0x25540: 0xac bytes, ClVector3d corners +4 and
    face normals +0x64, BoundingInfo::setObjectAligned 0x6ba00 with the face corners 0, 4, 1, 5, 5,
    3 at 0x172568) in the figure's world-to-box matrices (figure +0x5dc + box x 0x80 + 0x40, filled
    by 0x28c30 when the figure poses: hook w2w_hooks.obb_matrix), the middle hitting sample wins.
    Xbox quirks kept: a null weapon in tests 2 / 4 reads its record through address 0 (the port
    does nothing); an attacker whose test kind is not 2 / 3 / 4 reads an unset stack word (the
    port: no hit); a missed OBB test clears the object's slot in the hit list but not the count.
  - ClContainer (CreateRequest 0xb8670, HandleRequest 0xb87a0): CreateRequest inverts the
    owner's matrix (0xb8370: Numerical Recipes' gaussj, full pivoting, later ties win, the
    reciprocal unrounded), re-sets each prop's position (vtable +0x28), keeps prop matrix x
    inverse at ClProp +0x3d0 (Prop.container_local), makes it active and tints it from the
    owner's position (setModulation 0x91d30 = a jump to determineModulationColor 0x90f60:
    prop_hooks.tint); each frame (when RequestIsDead says no): prop matrix = relative x owner
    matrix (SetMatrix 0x97980), UpdateBoundingInfo (+0x6c), the tint again.
    RegisterContainerService (0xac5b0): (owner, up to 8 props) - an owner with +0x124 bit 1, the
    named objects with bit 5.
  - WeaponCollisionOn (0xaa540, command 49; PS2 0x1e6df0), ported 2026-11-28:
    (attacker, weapon, damage, kind, test, radius [, r, g, b, a, length]), at least 6 arguments
    (strings 1-2, numbers 3-6). While the weapon's +0x378 is set (ClGameObj ctor 0x8cf70: 1;
    IsDamageOn 253) its +0x374 (SetWeaponID's damage, ctor 1) is added - or the damage is 0 for
    the player's kind-1 blows. The player takes its trail colour from gLastAttackType (0x1b11f0,
    start 3; written by LockOutAttack 48, Dev- / Spd- / Frc- / Def- / KDAttackOn 372-377): types
    0 / 1 / 2 -> 0x9b4d0 / 0x9b6a0 / 0x9b720, length 0.5; otherwise the 5 extra numbers, each
    clamped to [0, 1] (NaN kept), give colour and length. The colour packs each x 255 (0x170458;
    the PS2 has x 128) cut toward zero as r | g << 8 | b << 16 | a << 24. The player's damage is
    then x the attack type's multiplier (0x9b790 / 0x9b830 / 0x9b8c0, the first one's x87 value
    unrounded), the kind through GetDevDamageType 0x9ba50 for type 0 (0x987e0 = the kind itself
    for 1 / 2), and type 4 sets the player's +0x444 to GetKDTranslationMultiplier 0x9ba80. Then
    EventWeaponCollisionOn 0xc6750 = CreateRequest(attacker, weapon, damage, kind, radius, test,
    colour, length, die 0) - the event swaps test and radius. New port fields:
    player_last_attack_type (player.c / player.h, as on the script-commands branch),
    Obj.damage_on, and gameobj_init_fields now sets
    weapon_damage / damage_on to 1 as the Xbox constructor does.
  - Found on the way (not changed): RequestIsDead 0xc78b0 asks the master's IsAlive (vtable
    +0xa0 = 0x61260: health +0x2fc > 0); the port's request_is_dead reads Obj.dead, which no game
    code sets yet, so a dead master's requests keep running in the port.
- **Siege ladders: what drawing needs** (2026-11-28, siege_ladder.c). ClSiegeLadder::
  AddToDisplayList 0x925b0: when +0x110 bits 12 and 15 are set and its sector is active, each
  part of its static prop model is drawn (ClStaticPropData 0x3d8a0) with its world matrix,
  alpha (+0x480) and modulation colour (+0x484), textured (+0x4a8); then a debug line to its top
  and, with names on (0x43afd4), its name and its last spawned object's flags. The ladders move
  (they are raised by script), so the Vita props code's fixed placements do not cover them:
  siege_ladder_view / siege_ladder_views (spawner.h) hand the platform layer each drawn ladder's
  model / texture names and data, matrix, alpha, tint and top. No drawing code on the game side.
- **The hero falling through the world** (2026-11-28, service.h motion_sync_to_obj /
  motion_sync_from_obj; service.c motion_update and MoveToInTime; gameobj.c; spawner.c). Found
  by the play-through (tests/playthrough.c): in 02gate2, 14fang2, 16rohan2 and 18hole1 the hero
  ended thousands of units below the world. In 14fang2 it fell through solid ground 3 s into the
  level, in the middle of a walkable room. Cause: the original keeps a character's MotionManager
  inside the object (CActor +0x130, script objects PS2 +0x120), so the object's "previous
  position" words are the manager's: Obj.prev_pos (PS2 +0x130 / Xbox +0x140) IS mm->pos and
  Obj.prev_pos2 (+0x120 / +0x130) IS mm->prev_pos. The port keeps them as separate fields and
  only the manager's were written each frame (MotionManager::Update), so the hero's prev_pos
  stayed at the level-start point for the whole level. Obj2World sweeps from prev_pos to pos:
  the sweep grew with every step away from the start, became one sphere as wide as the whole
  move (the true-world-collision branch), and missed the ground. Every reader of prev_pos (the
  collision services, AI lead / path-finding, the brain, MoveToInTime) saw the same stale value.
  The fix keeps the two copies equal: every write to the manager's positions copies to the
  object, and MoveToInTime's direct write to the object copies back. The oracles had not seen it
  because their masters are stand-ins with no MotionManager (prev_pos written directly).
  Play-through after the fix: 02gate2, 14fang2, 18hole1 and 16rohan3 stay on the ground in
  walkable rooms over 5 minutes. Still open: 16rohan2 (the hero's respawn-0 record starts it at
  (-92, -300, -2), outside every path room, and it walks off the geometry's edge 8 s in) and
  21orth2 (the hero stands at z 800, room -1): both may be what the original does with blind
  stick input; a lockstep play test against the Xbox would settle it.
- **ObjectGoto / PatrolToNextPoint** (2026-11-28, src/game/world/levelobjs.c). ObjectGoto 18
  (0xa5240): (object, target, walk, trigger, stop distance, strafe, snap: != 0, NaN counts as set)
  -> EventManager::EventGoto 0xc61d0 (object +0x494) -> CBrain::Goto 0x53c50: the goto request and
  its path finding ended if they are the brain's own (as Chase 0x53d50), then BrainGotoService
  0xb71b0 (brain, target, walk, stop, path finding 1, die condition 4, trigger, strafe, snap). The
  Xbox reads through a missing object or brain (the port skips). PatrolToNextPoint 186 (0xac150):
  (path, object, index, walk, trigger; argument 4 not type-checked): getPoint 0x8ecd0 (+0x170 +
  16 x index, unchecked) and the path object's own SetPosition there (0x181c0); then +0x124 bit 9
  (a character): EventGoto(object, path, walk, trigger, stop 4, strafe 0, snap 1); else bit 1:
  MotionManager 0xc2940 (+0x130) - its movement request kept if still its master's and a
  FollowService one (target, accel 3, speed 20, range 1, trigger replaced), else ended and a new
  one (0xbf760: FollowService, lifetime 0, die condition 4). Oracle `actor_bindings` (extended):
  14/14, 0 different.
- **Script commands batch 10** (2026-11-28, actor_bindings.c; the commands the play-through saw
  called most): WaterDroplet 319 (0xb1cd0 -> ClWorldWater::addDroplet 0x4a470 through
  w2w_hooks.droplet: drawing), FaceSameAsLeader 129 (0xaa150: CBrain::SetHeading 0x53e00 on the
  brain, to its leader's heading; brain_set_heading from spawner.c now shared), KillProjectiles 414
  (0xa8470 -> killAllProjectiles 0xd43b0), FrcAttackOn 374 / SpdAttackOn 373 (gLastAttackType 2 / 1
  and ClPlayer 0x989c0 / 0x9a140), OnExitFierceAttack 349 / OnExitSpeedAttack 346 (0x99fe0 /
  0x99ef0), OnExitBlock 354 (0xe47d0, an empty function), SetAnimTranslationMultiplier 190 (+0x444),
  KillThisObj 419 (0xaed80: a character - +0x124 bit 4 - gets anim input 1 when bit 9, then
  ApplyDamage 10000 of kind 6), Fall 174 (CActor::Fall 0x80630: a time <= 0 sets +0x49c bit 6,
  else the timer +0x528), GetNumSpawnedAlive 214 (ClSpawner 0x93420), KnockBack 178 (message 0x32,
  deferred). The play-through's unported calls: about 66,000 -> 8,200 over the 14 levels.
  Found on the way (a port bug): ClGameObj::ApplyDamage's "never below 10 %" floor (flags100 bit 2)
  takes the virtual GetMaxHealth (vtable +0xa4 = CActor::GetMaxHealth 0x82670: the player gets 200
  more per health upgrade); the port used +0x300 - gameobj.c now uses actor_get_max_health.
- **Script commands batch 11** (2026-11-28, actor_bindings.c): CauseDamage 177 (0xa9c70:
  ApplyDamage of the amount cut to an int, kind 0; the player, when animated, also drains the kill
  meter 0x98ef0), Sparks 236 (0xac410: CActor::Sparks 0x80690 on the first, an animated object,
  with the second; numbers default -1; the seventh argument the third object), GetNumSpawnedDead
  427 (0xa6620: the spawner's waiting pool +0x3d0's count), PlayPFX 191 (0xb2be0:
  generateParticle 0x8e470 at a point, the rotation in degrees x 0x43b9e8 = pi x 1/180 as floats,
  time -1; returns the element id unsigned), KillPFX 192 (0xb28b0: destroyParticle 0x8e1b0, a
  second argument of 1 ends it softly). Alarm 201 waits for CBrain::Alert 0x54c50.
  With CauseDamage real, Weathertop's companions can be killed by the level's attackers (Frodo:
  125 of kind 0), which ends the mission as in the game: the play-through's test-only
  invulnerability now covers the companions (type 2) too. Play-through: 14 of 14; unported calls
  left about 6,400 (AttachToBone ~3,900, FireProjectileFromObject ~1,500, OverrideCharStats ~260,
  FireProjectile ~230, Alarm ~190, then ObjectDie, MakeReadyForRespawn, RandomPositionFromBox,
  AttachPFXToBone, PadVibrate).

- **AttachToBone, script command 96** (2026-12-01, actor_bindings.c, anim/controller.c,
  message.c; the drawing's part in src/app/level_view.c). The binding 0xa0db0: (character,
  attachment point, object), 3 arguments string / number / string; nothing when the object is
  unknown; then the character's vtable +0xc4. CActor and the warg 0x826a0: an object that is a
  CActor (+0x124 bit 9) leaves the scene (0x430a0 -> 0x42dd0), then CAnimObj::attachToBone
  0x85fb0: SetSectorIndex 0x97920 (the character's +0x11a low byte, fixed 0), the object's vtable
  +0x40 (CEngineObj::AttachToEngineObj 0x97a10: +0x110 bit 16 = the port's flags102 bit 0, parent
  +0x11c; CActor's 0x81c60 also stops the MotionManager, 0xc2700), ClNoamController 0x277a0 (the
  bone: ClAnimBin 0x282e0 -> 0x25450 on the figure's set +0x58, the first bone of the list of
  that kind, -1 = none; then attach 0x26140, bard 0) and SetPosition (vtable +0x28) 3 above the
  character (0x18ac50). ClProp's slot 0x8ffa0 is setBardGravity with the low byte of the object
  pointer (bit 0 of an aligned address: the flag goes off). Other classes' slots (the spawner
  0x930f0, the siege ladder 0x92a40, ClScriptObj 0x9d3b0, ...) not ported, logged.
  Each frame the figure's drawing (Xbox 0x2d373) runs handleAttachment 0x25fe0 for every
  attachment on a bone of the skeleton with the bone's world matrix: a bard attachment takes it
  (SetMatrix 0x97980), the others through MessageManager::AttachmentUpdate 0xc7730 (message 0x2e
  delivered at once; ClProp: SetMatrix + UpdateBoundingInfo). The part with the figure's +0x53c
  (the object's speed into its +0x100..+0x10c, +0x110 bit 22) is not ported. In the port the
  game program's drawing calls anim_ctl_handle_attachment after posing a character (the bone's
  matrix: inverse(inverse bind) x skinning matrix x the character's matrix). Oracle:
  actor_bindings (docs/verification.md).

- **FireProjectileFromObject, script command 255** (2026-12-01, actor_bindings.c, projectile.c).
  The binding 0xab7c0: 13 arguments (object; width, height; aim x, y, z; flight time; gravity;
  type; a name read and not used; across, up; a name looked up and not used). Only an object with
  +0x124 bit 1 fires, from +0xf0 (w 1) at (x, y, z, 1). Across and up both not above 1 (FCOMP: a
  NaN is not above): one fireProjectileAtWithBlast 0xd45d0 (its 7th argument across != 0 is not
  used; the +0x5b0 flag up == 0). Otherwise the volley 0xd4790: the timed velocity v (0xd6130),
  a = v x (0, 0, 1), b = a x v, scaled to width / (|a| across) and height / (|b| up); the first
  corner start - b up / 2 - a across / 2 (x and w partly at x87 precision); for up rows, across
  shots: each start moved along v (normalized, D3DXVec3Normalize) by (SfRandf - 0.5) x 3, its aim
  the start + (aim - start), fireProjectileAtWithBlast with flag 0; the corner steps by a, the row
  by b. (Ghidra's listing of 0xd47fe-0xd4808 is garbled: ADD ESP,8 / MOV [ESP+2C],0 / FSUB
  ST0,ST1 / MOV [ESP+50],0.) Oracle: actor_bindings (docs/verification.md).

- **CreateProjectile 0xf4800** (2026-12-01, projectile.c; objects.c's type 0x11): the port's
  loader made nothing for the levels' projectile records (32 in each level), so the projectile
  manager's free pool was empty in the game and every arrow / axe / spear / rock request gave
  NULL (fire functions did nothing). Now each record makes a ClProjectileObj (the constructor
  0xd6380 over ClGameObj's 0x8cf70; +0x14 the record's hash, +0x18 its name) given to the free
  pool when the record's first word is set, and that record's table {type, kind-2 model (tag
  200), kind-4, kind-8, kind-1 texture (tag 300)} fills the four asset tables (setters
  0xd4000-0xd4060). The Xbox stores the CAsset found by kind and hash; the port stores the hash
  (only the drawing reads it). Every level's table is the same: the arrows (types 0-3, 5-7,
  13-15) model 77760cf4 / texture 3b6eeb8e, types 4 and 9 none. Not compared with the Xbox (the
  constructor is `proj_flight`'s; the rest is a table copy); the play-through runs all 14 levels.
  The game program draws the active projectiles (level_view.c: the flight's +0x4e0 matrix at the
  position; once down, along tail -> tip).

- **FireProjectile 168, SetProjectileVelocity 169, PlayerBowCharged 323** (2026-12-01,
  actor_bindings.c; CActor::fireProjectile 0x83a10 in actor.c). FireProjectile (0xab6b0): (character,
  launch point, type); the type from the character's ENEMY_ARROW_TYPE (-1: 0), the third argument
  unless -1, a prop launch point's own record's; a CActor fires from a launch point with +0x124 bit
  5. This is the only caller of 0x83a10, so every archer's shot and the hero's bow go through it.
  0x83a10: the player's own type (0x9bd60); none without arrows (+0x304); the launch velocity
  (ClGameObj +0x394, constructor (0, 1, 0, 1); SetProjectileVelocity 0x813c0 sets x, y, z, 1)
  turned by the facing (0x278f0: +pi when the body's +0x355 is set) and times the speed (75; heroes
  and enemies of types 1 / 2 125, Gimli 90, the player's charged shot x 1.5 (0x43b1d0,
  PlayerBowCharged); types 8 / 10 / 0x18: 65 / 50 / 88). No brain: nothing. No target, a target
  closer than 3, or one outside 60 degrees of the facing seen from the launch point (0x82700;
  unless +0x355): the straight shot 0xd4460. Else an aimed shot 0xd4500 at the target + (0, 0,
  3) - type 10 (a throw) along the line 12 short of it (at least 15); a character: its bone 0
  (0x26640 / 0x26650; the port's bone hook, over its position + 3 when more than sqrt 10 off) or
  1 below the top of its collision box (vtable +0x84 = +0x170: +0x108); a prop (+0x124 bit 5): half
  way up its box; a blocking or stunned warg (0x86c10 / 0x86ca0): its position + (0, 2.5, 8)
  turned to its heading (D3DXVec3TransformNormal 0xff1bb) - then message 0x1d to the target. A
  shot that left uses an arrow (not for the player with 0x43b215). Oracle: actor_bindings.

- **OverrideCharStats, script command 234** (2026-12-01, actor_bindings.c; binding 0xa9e80):
  (character, far, engage, health factor, engage cost, lose distance, react delay, flag). Only a
  living object (vtable +0xa0 = health > 0). Xbox +0x318 (port range_far), +0x31c (dist_engage),
  +0x368 (react_delay): the argument, or the enemy record's ENEMY_VISION_RANGE / HEARING_RANGE /
  REACTION_SPEED when it is below 0. The health (vtable +0x98) times the factor, chopped: above
  GetMaxHealth (vtable +0xa4: 0x82670 for a CActor) it is the maximum (+0x300) and the health,
  else the health, at least 1. +0x36c (engage_cost) the cost within 0 .. 1 (a NaN stays); the
  lose distance +0x348 only above 5, and +0x34c (follow_near) 4.5 less when it is at most 15;
  +0x49c bit 9 = flag != 0. Oracle: actor_bindings.

- **Alarm, script command 201** (2026-12-01, actor_bindings.c): the binding 0xa18e0 (character,
  radius) calls CBrain::Alert 0x54c50 on the character's brain (+0x494): when the body is alive
  (vtable +0x98 > 0), message 5 to the body from itself (deferred); with a target, the body sees
  all round (+0x358 the peripheral angle = 3.1415, +0x364 its x87 cosine; the port now also keeps
  the angle, ENEMY_PERIPH_RANGE at creation) and every object of the body's type (its CYoGameData
  list, itself included) within the radius (SSE length of the 4-vector difference) whose brain
  does not ignore (bits 17, 18), alive and active (+0x110 bits 12, 14) gets brain input 8
  (CBrainStateController::Input 0x55c70) and the target as its last seen position (+0xb8) and
  +0xa0. Oracle: actor_bindings.

- **ObjectDie 60, MakeReadyForRespawn 158** (2026-12-01, actor_bindings.c). ObjectDie (0xab200):
  a CActor counted on the Helm's Deep meter (+0x500, IncHelmsDeepHUD) comes off it (ClHud
  0xcc910 / 0xcc890; the new damage_hooks.meter_set) and dies (vtable +0x90); another object dies
  when its +0x124 bit 4 is set. MakeReadyForRespawn (0xab5b0): +0x3b8 = the number != 0 (nothing
  for an unknown name). Oracle: actor_bindings.

- **RandomPositionFromBox, script command 248** (2026-12-01, actor_bindings.c; 0xaa8f0): (centre,
  turn in degrees, size) -> three numbers. A local point (SfRandf three times: z = r x size z from
  0 up, then y, then x across the size, centred: (s x 0.5 - s x -0.5) x r + s x -0.5 on the
  x87), added to the centre. The original also builds identity x R(turn) (0x25800) and then
  multiplies the two translations after it (0xa8b70, 0x2b840); with row vectors the translation
  row it answers never passes through the rotation, so the turn changes nothing - the oracle's
  answers say so (a first port that turned the point differed in every call). Oracle:
  actor_bindings.

- **AnimGetVelocity 134, FaceStep 229, SetInstancedCharactersEnabled 441** (2026-12-02,
  actor_bindings.c). AnimGetVelocity (0xab070): position (+0xf0) minus last position (+0x140), three
  numbers. FaceStep (0xa94d0): heading = turn z + degrees x the run-time pi / 180 (a float sum) to a
  CActor's brain (CBrain::SetHeading 0x53e00, brain_set_heading), else SetRotation (vtable +0x2c)
  with turn x, turn y and it. SetInstancedCharactersEnabled (0xa8650): 0x43ab70 = the number != 0
  (only the count checked; 0x8db70; the crowds themselves: the next entry but one). Not ported
  (they need systems the port lacks): PadVibrate 0xb2650 (pad rumble), AddToGibsPool 0xa8820 (the
  gibs pool 0x8d670), SetDfx 0xb33d0 (the reverb preset; ported 2026-12-02). Oracle: actor_bindings.

- **AvoidLeader, script command 125** (2026-12-02, actor_bindings.c): 0xa5540 -> EventManager::
  EventAvoidLeader 0xc64b0: CBrain::Stop (0x53bc0); with a leader (brain +0xb4) the go-to point
  (+0x10) = position + 60 x v, v from d = position - the leader's: 1 / 0x10 (d.x, d.y, d.z, d.w)
  away, 4 (-d.y, d.x, 0, 1) and 8 (d.y, -d.x, 0, 1) to the sides (x, y, z: (float)(v x 60) +
  position; w: v.w x 60 unrounded + the position's w, so 61 to the sides); then anim input 0x1f
  (0x53090). Other directions read uninitialised stack words on the Xbox; the port logs and leaves
  the go-to point and the input. Oracle: actor_bindings.

- **The instanced background crowds, ClInstancedAnimationManager** (2026-12-02, src/game/world/
  crowds.c, crowds.h; drawn by level_view.c draw_crowds / chars_gl.c char_gl_draw_many). Object
  records of type 0x1e (72 bytes after the name and a 0 word): +4 group id, +8 n, +0xc animation, +0x10
  distance, +0x14 position, +0x20 turn, +0x38 / +0x3c / +0x40 mesh (tag 100), animation set (150),
  texture (300) by name. createInstancedAnimation 0xf4fa0: T(0, distance, 0) R(0, 0, (n + 1) pi)
  R(turn) T(position) - the two fighters of a pair stand on either side of one point. addAnimatedObject
  0x8df90: a group (8 at 0x439d70, 0x1c0 each, count 0x439d40) = one ClNoamController with one looping
  animation and a list of instances (0x1a0: matrix, box +-3 x 6 high, ground colour). tick 0x8d860:
  the figure's root movement moves every instance; render 0x8dac0 tests each box against the view and
  0x50fc0 draws the group's one pose per instance; both do nothing while 0x43ab70 is 0. Only 00isul1
  (24 in 5 groups), 18hole1 (8 in 6) and 20yard1 (10 in 2; its script starts them switched off) have
  any. Their models appear in no character record, so the colour texture comes from the crowd's.
  Posing leaves out the root bone's translation (bones.c: bone 0 is always ANIM_TRANS_REST; it is the
  root movement) - char_gl_draw_many does, for the crowds and (2026-12-02) every character of a level:
  before, their steps were drawn twice (14 levels x 14 s: 1,666 jumps of 1 to 28 units while the object
  stood still in 120,000 drawn steps; now 0). The menus' heroes keep the root's translation in the pose
  (char_gl_draw): the port draws them at a fixed place, the Xbox adds the movement when it draws them
  (0x26c20 -> GetPosition 0x25a80).
  Not ported: ClCollisionTriangle::modulationColor 0x41dc0 (hook crowd_hooks.ground_color): the Xbox
  dims each copy by the ground's light (0.2 - 1; 0x28e20 blends 0.8 old + 0.2 new into the figure's
  tint), the port draws tint 1 as for all characters, so crowds in dark levels are too bright.
  Oracle: crowds (TT_NO_ANIMCARRY=1): the records exactly, then 3,000 ticks with the matrices within
  1e-6 (the port's root movement is float steps off; put back on the Xbox's after each frame).

- **The levels end by themselves** (2026-12-02; level.c, src/game/bard/bard_game.c, camera/gamecamera.c,
  anim/boxes.c, src/platform/char_follow.c). How a level ends on the Xbox: a script object
  (endLevelObj..., class EndLevel, OnTrigger -> EndMission 140 with its `result`: 1 won, 5 lost, 6 on to
  mission file 13) is set off at the end of a chain of script objects; in most levels the last link is a
  cinematic object (OnTrigger 1 -> CinematicPlay 173; ClBard's end -> cinematicEnded 0x89510: message 0x10 to
  the object itself -> OnCinematicEnd -> its `trig`). There is no other "mission won / failed" code: winning
  is status 1 -> the results screen, losing is 5 -> the death menu. What was missing:
  - ClBard was ported but not connected. level.c now installs its four commands (173, 300, 301, 216), calls
    bard_initialize (0x186b0, from initAndLoad), playLevelStartCinematic (0xf2640, right after
    triggerLevelStartCamera in ClGameModePlay::enter) and ClBard::tick, and bard_game.c fills bard_hooks: the
    hero held (mPausePlayer 0x43b1c0, everyone's brain paused 0xc6b90, CActor 0x813f0) and let go (0x81440;
    0x43b194 = 0.25 s later 0xc6c50 wakes everyone), the other characters switched off during a full
    cinematic (+0x49c bit 14), the pickups hidden, the level's characters taken over (end of 0x1a2a0 /
    0x1a7b0), their animations (0x27720), the voice stream, sounds and particles, the letterbox; the camera:
    activateBardCamera 0x69760 / deactivateBardCamera 0x68d90 (the player module set up as type 0x10).
    Fixed on the way: CinematicPlay's 9th and PlayFMV's 2nd argument may be nil (tag 1), the port let a
    number pass instead. The mid-level films' step (0x7c9f5) is in level_frame (level_film_hook).
    Not ported (pictures only): actors and props a cinematic makes itself, things put in their hands,
    weapon trails, fire / shimmer on actors, its lights, rumble, slow motion, blur, subtitles.
  - ClHud::initialize (0xcf4b0) runs BEFORE parseBFFEntries (0xf5e50) in ClGameModePlay::enter; the port ran it
    after the level's first triggers and wiped what they set up: in 17TOP1 the meter's maximum went from 11
    to 0, "full" for 20 s = lost after 38 s.
  - player_reset_statics (ClPlayer's start values: 2 pi, the rumble, ...) was only called by the oracle.
  - player_state.camera_heading, bard_blocks and hero were never filled in the game (only in the oracle): the
    stick steered by the compass, not by the view. level.c state_sync. This was the "pinned" hero.
  - +0x110 bit 15 ("on screen"): set by the drawing (ClSceneRegistration 0x42af0 -> 0x42c76, every filed object
    whose box the camera sees), read by the next Update (+0x49c bit 8), cleared after it (0xf32be). The port
    only cleared it, so every blow in the game was Weapon2World's off-screen rule (40 % on the brain's
    target) and no gate, cart or barricade could be hit. level_mark_on_screen (level.c) sets it; the whole
    view counts (the Xbox narrows it through the doorways: 0x425f0's clipped views).
  - the hit boxes' matrices (figure +0x5dc, 0x28c30: bone bind x skinning x character, and the rigid inverse
    0x27a30) are filled when a character is drawn (char_follow.c -> anim/boxes.c) and connected
    (w2w_hooks.obb_matrix, player_hooks.bone_point, camera_hooks.bone_position).
  - a cinematic's own animations (slots with bit 15, the figure's second set +0x55c) are drawn from the
    cinematic's set (animations only, no skeleton of its own).
  - Normalize (439, 0xaf500) ported (Weathertop's FleeManager).
  - the HUD's Orthanc floor text grew without end when no text table is connected (port only).

- **The levels can be won by playing** (2026-12-02; game_links.c, actor_bindings.c batches 12 / 13, level.c,
  anim/controller.c, pathmap.c). After the ends worked, a scripted player still could not finish 8 levels. What was
  missing in the game program (each part was ported, its connections were not; `tools/hook_list.py` lists every
  hook something calls and nothing fills):
  - player_hooks.attack: CActor's attack start (0x80410) was only used by the script command. The quick blow, the
    kick and the killing blow did NOTHING; only PBTN_SPEED's anim input 0x30 worked. (The button names are the
    other way round from what they do: PBTN_SPEED is the heavy blow, which breaks a shield (40 points) in 2-3,
    PBTN_FIERCE the quick one, 10 % on shields.)
  - anim_ctl_draw_matrix: a figure is drawn with its controller's own matrix (Euler angles, then facing = the
    object's turn + pi, at GetPosition: 0x864b0 -> 0x25e10 + 0x26c20), not the object's. The hero's blade swept
    behind him. Drawing, shadows, hit boxes and what hangs on bones use it now; the root bone's movement is left
    out of the pose (xbanim_root_moves).
  - nav_route: the path map's room-to-room routes (0x81820) were never read: no enemy noticed anyone in another
    room (Sharku never jumped off his ledge).
  - prog_hooks: health and arrow pick-ups, upgrades and level-ups read a hero with 0 of 0 health and no arrows.
  - damage_hooks.take_damage (damage boxes, fire, radius damage hurt nobody), actor_hooks.killed_by_player (no
    experience, no kill counts), attachment_ressurect (a broken shield stayed broken after a respawn), every
    proj_hooks entry, the hit sparks and blood, particles on bones (AttachPFXToBone), flames, anim_hooks.
  - the effects' sound table, the streaming bank, the listener and the time: the game was silent, and 16ROHAN2's
    door waits for the end of a spoken line.
  - some 65 script commands, found by a pass over the dumped scripts (LIBCALL's stack slot gives the command; the
    run-time count only shows what was reached): TeleportPlayerTo (Orthanc's floors), ClimbLadder / DismountLadder /
    FallOffLadder (nobody ever climbed at Helm's Deep), GotoPoint2, KillAllEnemies, the hero's attack states
    (DevAttackOn, KDAttackOn, OnExit...), the bosses: Lurtz (IsStatueGoingToBeHit, GetNextBossPosition,
    InitBossFightArena ...), the chain troll (SetTrollChainTargetsColumns), FireProjectileWithActor, the gibs pool ...
  Constants that are doubles: 0x17aac0 is 6.0 (GetProjection: the third point within 6 = 1), 0x18ac48 is 1.0.
  Still not there (the linked attacks are: next entry; arrows in bodies, the rain factors, decals, the burn, the
  trails, the glow / haze / reflection commands and SetDfx: the entries "Sound" and "Looks" after it): rumble.
  The scripts themselves ask for things that are not there now and then (21orth1's troll
  adds to a `damage` it never set, 13amon1 clears a brain input with a global that does not exist).

- **Linked attacks: two characters in one pair of animations** (2026-12-02; world/linked.c). A warg's pounce, a
  troll's grab, the hero's late killing moves. A pair is two records of the linked-animation database (tag 930),
  looked up by (own enemy number, the attacker's, the victim's). 0x26d20 says whether it may start: both figures in
  one of the animations their record names and inside its window, the distance, both facings, ground of about the
  same height under both end positions, a free way to them. Then both controllers keep their end position and
  animation, the anim machines get the inputs 0x29 / 0x2a and their states 1001 / 1002 play it (0x27600). Connected:
  player_hooks.can_link, anim_ctl_play_linked, PlayLinkedAnimation [280] (0xa1290 -> 0x81330). Kept as it is: the
  facing at +0x19c is written and never read.
  Test player: who comes first decides a level. "Enemies after a type 1 object first" also meant those after the
  hero's companions and lost Sharku's fight and the Watcher's; it is for 16rohan2 only, the preference for unseen
  rooms only with -way. (Told apart by building the old test player with the new game and the other way round.)

- **Sound: the right recordings, the echo, the levels** (2026-12-02; platform/sound_mix.c, sound_echo.h, world/sound.c, music.c).
  - The stream bank's cue table does not name waves. `S_SB_<level>.xsb`: cue -> SOUND (u16 at cue + 2) -> wave. Read from
    XACT in the Xbox program: Play 0x136540 (the sounds start after the cues, 20 bytes each), 0x139864 (a wave event), 0x13879d
    (the event made up for a simple sound), 0x1360e5. A sound's flags are at +0xb: with 8 its first word is the wave, played
    once; without, the offset of a track whose event holds the wave and how often it starts again (u16 at event + 6, 0xffff
    for ever). So looping is the sound's, not the "_L" in the name: `18H1ALT1` loops too. Cues are counted at +0x1c, sounds at
    +0x1a; +0x14 is the size of the name hash (16 for 12 cues in INTRFACE). Most sounds have their wave's number, which hid this: of
    714 English names 176 played a wrong recording (the prologue one line of speech over and over for its music and a German one for its ambience, each of
    its spoken lines the one before it; music and ambience changed places in 02GATE2, 16ROHAN1 and 16ROHAN3) and 148 had none (most "_1" parts and others).
  - Streams that did not start: 4 could play at once, and the first music of a level was started without a handle, so it never
    stopped and kept its place. The Xbox's handle is the cue's number and is known before the bank is loaded (0xebf10 asks 0xea990
    for it also when the play only waits). XACT has room for 16 streams (0xeded0's engine settings), the port now for 12.
  - Six names are not looked up: 0xea990 has a table (0x1d7d78) of name -> place in the bank, whatever the level (17T1BASE 0,
    17T1BASE_AMBIENT 1, 14F2_SFX 90, 14F2_SFX_AMBIENT 41, 13AMALT6 9, 13AMALT6_AMBIENT 10).
  - Not on the Xbox disc's bank of their level (English), so silent there too, and here without a warning: SILENCE (16ROHAN1; a name
    for no music), ELF_FIRE (17TOP1), HOLXVO8 (16ROHAN1: the bank has HOL_VO8), RO2VO18, RO2VO27Y, RO2VO24M (16ROHAN2: the other four
    languages have them), ROVO24O (16ROHAN2), GIXVO25, FRXVO37A (04BALIN1), and the "_AMBIENT" of effects.
    The Xbox compares names letter by letter (0x136440) after making the asked one upper case, so it cannot find names written
    with small letters or spaces: `TOPxVO11`, `01WEALT2 _AMBIENT`, `16R3ALT1 _AMBIENT`. The port does find them (a difference on purpose:
    the recordings were meant to be heard).
  - Levels: DirectSound plays every 2D buffer and stream 600 (6 dB) under its level (its set-up 0x12b1cd; nothing in the
    game or XACT changes it), and every mix bin has one more bit, 6 dB, of room (0x12af75: headroom 1 for bins 0-30). So the port's
    0.5 was right for the voices; what it lacked was the room above. What the DSP program does with that room before the output is not
    known (DSPImage, a DSP56300 program, not read). The port keeps the 6 dB (10^(-600/2000) = 0.5012) and turns sums that would go
    over down for a moment (a limiter that looks 2.7 ms ahead).
  - SetDfx [111] 0xb33d0 -> 0xc3580 -> 0xebed0 -> ClSound 0xeafe0 (index, level): index into ten (0x1d7da8) of DirectSound's 26
    I3DL2 presets (0x1d7dd0 -> 12 values each), level kept in 0x6b2d34, 0 if the master volume is not above 0.12. Every voice and every
    one-shot stream sends to the effect (mix bin 10) at min(front left, front right) + the level of master x that (0xec620,
    0xec3c0, 0xea250). Music and ambience send nothing. The scripts use two presets: 4 (DirectSound's arena: 7.2 s) at 0.01
    to 0.3 nearly everywhere - loudest in Moria, in 17TOP1 and in Orthanc - and 1 (padded, 0.3 s) at 0.35 to 0.75 in small rooms
    (02GATE2, 16ROHAN1, 16ROHAN2). The presets are read from the user's Default.xbe. The effect itself is the Xbox's DSP
    program: not ported; sound_echo.h is a reverberator set from the same numbers.
  - The hero's death: playDeathStream 0xc38a0 (all other sound off, the "EYE") and SetDfx(4, 0.1), from 0x7c340; connected, and
    ClGameSound::reset 0xc4010 at a level's end clears it (sound_reset).

- **Looks: weapon trails, arrows in bodies, gradual burning, marks, rain factors, the shiny floor** (2026-12-02;
  fx/trails.c, world/proj_stick.c, gradual_burn.c, decals.c, look_bindings.c; checks in docs/verification.md, the
  section "Looks"). What was learnt:
  - ClWeaponTrail: Weapon2World calls update (0x24500) every frame of a swing with the request's colour and -1 as the
    length, so time and blade always come from the weapon's record and only the colour from the command or the hero's
    attack type. With a colour given both tips have it and the base a tenth of its alpha. The hero's shots call
    0x247f0: a line 0.2 wide, 3 ahead, turning about its axis. The unknown 0x201118 is 1/300 s (set at start-up), added
    to a sample's age when its alpha is worked out. The Bard's colours are 0..1 and x 255 (bard/data.c did not).
  - 0xd7790 works from the animation boxes as last drawn, not from the bones: the point lies in the box, the place is
    kept relative to the box's bone at +0x570 and message 0x2e (0xd4f50) multiplies it with the bone's matrix. The
    projectile models' x axis points backwards, in flight too. Bone list 1 = the shield, 8 = the chest, 7 = what burns
    or is electrified at once, 11 = gradual burning. Heroes and companions are hit but keep no arrows.
  - "Gradual burn" is flames (particle 0x106) on up to 8 bones, (1.2 - health share) x half of them, all of them and a
    big one (0x15a) at the last-stand's last health. Only Weathertop's Ringwraiths have the bone list.
  - SetReflectionParams(height, on) is "GRAPHICS/Floor reflections" (21ORTH1 only): the frame (0x7c340) draws the
    characters mirrored about the height (0xf12e0 -> 0x52370, half as bright), then the level, whose floor there is
    the see-through batches of 0x47E10, then the mirrored trails and particles (0x252b0, 0x3a940).
  - The rain factors multiply the rain's start values 60, 0.0006 (a rate), 30 and 0.05 / 0.1 even when the level has
    snow; 02GATE2, the snow level, is the only one that uses them.
  - A bug that was there before: particles on bones never followed them (ClParticleObj's message 0x2e had no handler
    although pfx_obj_follow was ported and compared): torches, fire arrows and flames stood still where they were lit.
  - Later the same day: the particles' reflections (0x3a940: the camera mirrored with the world), LightGlowEffect [251]
    and the two services' drawing (look_haze / look_glow, emptied when the services run; before, 16ROHAN1's sun glowed
    without being asked). The heat haze is on on the PC and off on the Vita (game.txt "haze" turns it on), because
    Vita3K went down with it earlier (docs/renderer.md).
  - The shimmer (Frodo with the Ring on, Weathertop's cut-scenes): actorShimmer 0x192b0 and ToggleShimmer 0xb2090 [249]
    set +0x110 bit 18. The figure (0x2bca0) then goes into no list but the shine's (0x52230), and only when its actor
    record has a third texture (+0x2c, the figure's +0x5fc): 0x51340 -> 0x2eff0 draws its depth, then shine x min(2 a, 1)
    x min(4 a, 1) (pixel shader 24, a = that texture's alpha), added. No shadow, no reflection.
  Not done: held things' own shimmer pictures (props' +0x5a0: they are simply not seen), SetSnowSpawnCenter (no level
  calls it). Found on the way, not ported: a character with alpha below 1 (+0x570, SetAlpha) is drawn by 0x2f2c0, depth
  first, then blended by that constant; here such a character is drawn solid.
