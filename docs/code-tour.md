# A tour of the code

A short map for someone opening the project for the first time. The other documents in
`docs/` go into detail; this one says where things are and how they fit together.

## The idea in one paragraph

The original game (2002, PS2 and Xbox) was written in C++. This project rewrites it, function
by function, as plain C. The rewrite does what the original does, including its quirks, and
names every original function it replaces by its address (`/* 0x4b890 */` is the Xbox
function at 0x4b890). The game's data (levels, models, sounds, scripts) is read unchanged
from the player's own discs. The Vita runs the rewritten game with its own drawing, sound and
input code. A PC build of the same code exists for development: viewers, tests and the
comparison with the original.

## The three layers

| Folder | What it is | Rule |
|---|---|---|
| `src/game/` | The game itself: objects, characters, AI, camera, scripts, menus, HUD logic | No operating-system calls; talks to the outside only through `src/platform/platform.h` |
| `src/platform/` | Drawing (OpenGL / vitaGL), sound mixing, files, the pad; `vita/` and `pc/` hold what differs | Knows nothing of the game's rules; draws what the game has |
| `src/app/` | The program: start-up, the main loop, options, the level's drawing order | Joins the two |

## Following one frame

1. `src/app/main.c` `main()` runs the loop. Outside a level it runs the front end's screens
   (`src/game/frontend/`, drawn by `src/platform/fe_gl.c`).
2. In a level it calls `level_frame()` (`src/game/level.c`), the original's
   `ClGameModePlay::tick`. That calls `world_update()` (`src/game/world/objects.c`), which
   follows the original's order step by step:
   - the player's hero and the camera (`src/game/player/`, `src/game/camera/`),
   - the managers: boulders, projectiles, pickups, particles, bodies, blasts, triggers,
     flocks, rain, decals, the background crowds,
   - every object's `update` (characters: `world/actor.c`, props: `world/prop.c`, ...),
   - the services (`world/service.c` and the `*_services.c` files: movement, collision, AI,
     damage - small jobs that objects file requests for), with the queued messages
     delivered before and after them (`world/message.c`).

   After it, `level_frame()` ticks the sound (`world/sound.c`, `world/music.c`).
3. `level_view_draw()` (`src/app/level_view.c`) draws the frame: the level
   (`platform/world_gl.c`), props, characters (`platform/chars_gl.c`), particles
   (`game/fx/` + `platform/pfx*_gl.c`), weather, the HUD (`game/hud/` + `platform/hud_gl.c`).

## Loading a level

`level_start()` (`src/game/level.c`) reads the level's bundle (`src/game/bundle.c`, a `.bfa`
file from the Xbox disc). `world_load_level()` (`world/objects.c`) creates one object per
record: its kind is the record's type (`OBJT_*` in `world/object.h`). Then each object's
`init` runs, and the level's Lua scripts start (`src/game/script/` is the game's own modified
Lua 4.0; `world/scriptobj.c` connects objects to their script tables).

## Objects, messages and inputs

- **`Obj`** (`world/object.h`) is every object in a level. Its comments give each field's
  offset in the original (`+0x304`). `flags114` says what an object is: test it with the
  `OBJ_IS_*` names (`o->flags114 & OBJ_IS_ACTOR` - a character).
- **Messages** (`MSG_*`, `world/object.h`) are how objects talk: `msg_defer_simple(MSG_DIE, o,
  ...)` queues one, each object's `handle_message` reacts. Numbers 0-0x18 are also the
  scripts' events (`OnTrigger`, `OnDie`, ...).
- **Inputs** (`INP_*`, `world/inputs.h`) drive the animation and brain state machines that the
  level's data defines: `anim_state_input(o->anim_state, INP_RECOIL)` asks a character to play
  its recoil. Both lists use the game's own names.
- **Hooks**: where the game needs something the platform does (a sound, a particle), it calls
  a function pointer in a `*_hooks` struct, which `src/app/` fills in. That keeps `src/game/`
  free of drawing code.

## Names that are still numbers

Some fields are still called by their offset (`f3b0`) or some numbers are still bare: their
meaning is not certain yet, and guessing would mislead. Each such field's comment says what is
known. [naming.md](naming.md) lists every field and function that was renamed, with the old
name, so older notes in `RECON.md` stay readable.

## How a change is checked

`tests/oracle/` runs single functions of the original game (the Xbox code, made runnable on
the PC by TooTawersRecomp) next to the port's, on the same memory and inputs, and compares
the results. [verification.md](verification.md) lists every such test and how to run it.
The rule: a ported function counts as done only when it matches on every level.

## Where to read next

- [port-architecture.md](port-architecture.md): memory, floating point, sound output.
- [actors.md](actors.md): characters, brains, services.
- [script-system.md](script-system.md) and [lua-vm.md](lua-vm.md): the scripts.
- [renderer.md](renderer.md): drawing.
- [formats.md](formats.md): the disc's file formats.
- `RECON.md`: the full log of how each part was worked out.
