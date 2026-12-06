# Plan

Same method as an earlier port: readable rewrite, every ported function verified against the
original (emulated or recompiled) before moving on. Names and structure from the PS2 symbols;
behaviour from whichever of PS2 (MIPS, named) / Xbox (x86, unnamed, D3D8) is clearer.

## Sources of truth
- **PS2 `SLUS_205.78`**: full symbol table (4,716 named functions, C++ signatures) - names,
  classes, parameter types. EE-specific instructions in ~half the functions.
- **Xbox `Default.xbe`**: same codebase, x86, Direct3D 8 - renderer reference, easier
  decompilation, test oracle through TooTawersRecomp.
- **Lua 4.0 source** (PUC-Rio, MIT-style licence): reference for the unchanged parts of the
  game's modified VM.

## Phases
| Phase | What |
|---|---|
| 0 | Repo + tooling; discs extracted; Lua question; symbol/class survey; Ghidra projects (PS2 with EE extension + Xbox); TooTawersRecomp built as test oracle; PS2<->Xbox function matching; verification harness |
| 1 | Engine core: memory, files, bundle loader (+ pointer fix-ups), objects/actors, events, collision, **modified Lua 4.0 VM** + bytecode disassembler + bindings |
| 2 | Combat, AI (brains, state rules), heroes, upgrades, game modes |
| 3 | Renderer (Xbox D3D8 -> OpenGL / vitaGL), audio (XACT or PS2 ADPCM -> SDL2), video (Bink -> H.264 offline), input |
| 4 | Vita backend, performance, full playthrough |

## Open decisions
- Which data set the port reads: PS2 bundles (match the named exe) or Xbox bundles (match
  the D3D8 renderer and recomp oracle). Both bundle formats look identical in structure;
  decided after the bundle loader is understood (Phase 1).
