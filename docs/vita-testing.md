# Testing on the PS Vita

This test app ("LOTR Test") checks two things on your Vita:

1. that the ported game code loads the game's levels and starts their scripts exactly as on the
   PC (a table of numbers on screen), and
2. that the Vita's graphics work with our drawing code (a turning, coloured, chequered square).

It is not the game yet: there is nothing to play.

It already ran in the Vita3K emulator on the PC (2026-11-21): all 60 level files gave the same
results as the PC, and the square was drawn correctly. The real Vita can still behave differently,
which is what this test finds out.

## What you need

- Your Vita (firmware 3.60, hacked) with **VitaShell** (the file manager you used for the other
  ports).
- A USB cable, or Wi-Fi (VitaShell's FTP).
- About 1 GB free on the memory card.
- For the graphics part: the file `ur0:data/libshacccg.suprx` (other homebrew may have put it there
  already). If the graphics part shows nothing or the app closes when you press X, this file is
  missing (README: ShaRKF00D extracts it from your own Vita).

## Steps 1 and 2 - copy the app and the game data

Everything for the Vita is ready in one folder on the PC:
**`<project folder>\for-vita`**

```
for-vita\
  LOTRTest.vpk                 the app
  lotr\WORLDS\  (60 files)     the levels, from your own game disc (PS2)
  lotr\xbox\Worlds\01weat1.bfa  one Xbox level, for the texture test
  lotr\xbox\SOUND\             the courtyard's sounds (3 files)
  lotr\video\                  the cut-scenes (38 videos, 420 MB)
  READ ME - how to copy.txt    these steps in short
```

1. On the Vita start **VitaShell**.
2. Press **SELECT** to connect: choose USB (cable) or FTP (it shows an address to type into
   Windows Explorer's address bar, like `ftp://192.168.x.x:1337`).
3. Copy the file `LOTRTest.vpk` into `ux0:` (the top of the memory card).
4. Copy the folder `lotr` into `ux0:data`, so that you get `ux0:data/lotr/WORLDS/00ISUL1.BFA` and
   so on (about 1.3 GB, a few minutes over USB). If `ux0:data/lotr` already exists, let it be merged.
5. Disconnect (press O / close USB mode).

These are your own game files: they stay on your Vita and PC only. (The folder takes no extra
space on the PC: the level files are the disc's own files, linked, not copied.)

## Step 3 - install the app

1. In VitaShell go to `ux0:`, highlight `LOTRTest.vpk` and press **X** -> "Install".
2. Confirm. When it is done you may delete the `.vpk` (TRIANGLE -> Delete).
3. Leave VitaShell (PS button). A new bubble **LOTR Test** is on the home screen.

## Step 4 - run it

1. Tap the **LOTR Test** bubble, then "Start".
2. White text on black appears. After a few seconds (up to a minute with all 60 files) you see a
   table, one line per level:

   ```
   level      files  objects  machines  script errors  load s  start-up ms
   00ISUL1        4      847        14              0    0.02           20
   ...
   60 files checked in 2.2 s: all loaded and started
   ```

   (These numbers are from the emulator. The objects / machines / errors columns should be the
   same on the Vita; the two time columns will be larger.) On the last line you want
   **"all loaded and started"**.
3. Press **X** for the graphics test. **The screen stays black for up to a minute or two**: the app
   first prepares the game's 95 graphics programs (shaders). Then **a cut-scene** plays (the
   Weathertop one, with its sound; about 30 seconds): take a photo; X skips it. Then **the game's
   title screen** ("press start button", blinking): press **TRIANGLE** (Start) for the main menu
   (New Game, Load Game, Options, Credits); the **d-pad** moves the light, **X** chooses (New Game
   shows the difficulties; left / right). Take photos; **O** goes on to **the map** (d-pad: the
   places; X on the Gates of Moria: the hero choice; O: back / the save question), **O** again to
   **Aragorn's upgrade shop** (d-pad: the tabs and moves; X: the purchase question), **O** leaves.
   Then: a grey area
   with dark blue bars at the sides and a turning chequered square in rainbow colours in the middle.
4. Press **X** again: pages of the Weathertop textures as the game has them on the Xbox (stone
   walls, earth, a fire, tree cut-outs). **LEFT / RIGHT** turn the pages (6 pages).
5. Press **X** again: **Weathertop itself** (the ruins, steps, trees and plants under its stormy sky
   and moving clouds; no characters yet). **D-pad** up / down = forward / back, left / right = turn; **R / L** = up / down;
   hold **SQUARE** to go faster. Take a photo. Every 5 seconds the log notes how fast it draws.
6. Press **X** again: **Frodo, a Ringwraith and Aragorn**, moving, between two burning torches, casting shadows on the ground. **LEFT / RIGHT** switch to the
   previous / next animation. Take a photo.
7. Press **X** again: **the Gates of Moria** with falling snow and the rippling lake (needs
   `ux0:data/lotr/xbox/Worlds/02gate2.bfa`, which the for-vita folder has). The d-pad moves as in
   Weathertop. Take a photo; the log notes how fast it draws.
8. Press **X** again: **rain in the courtyard of Helm's Deep** (needs `20yard1.bfa`, also in the
   for-vita folder). The rain leans with the wind; after a few seconds a gust puts water drops
   on the lens. **Turn the sound up**: you should hear the courtyard's music and the rain
   ambience, and a different short sound (voices, clashes, steps) every second. Take a photo.
9. Press **X** again: **every level in turn** (the 14 Xbox levels in `ux0:data/lotr/xbox/Worlds/`,
   all in the for-vita folder), each starting where the player starts. **TRIANGLE** = next level
   (the screen is black for a moment while it loads); the d-pad, R / L and SQUARE walk as in
   Weathertop. Take a photo of anything that looks wrong; the log notes each level's speed.
10. Press **O** (or START) to quit.

## Step 5 - send back

1. Connect VitaShell to the PC again and copy these to the PC:
   - `ux0:data/lotr/log.txt` (the full results; the run before it is kept as `log-previous.txt`)
   - if the app crashed: any new files in `ux0:data/` whose names start with `psp2core` (crash
     reports).
2. A photo of the table (step 4.2), of the square (step 4.3), of a texture page (step 4.4) and
   of Weathertop (step 4.5), of the characters (step 4.6) of the Gates of Moria (step 4.7), of the rain (step 4.8) and of any level in step 4.9.
3. Put them in the project folder under `from-vita\<today's date>\` and tell me. I compare the
   log line by line with the PC.

## If something goes wrong

| What you see | What it means |
|---|---|
| "No folder ux0:data/lotr/WORLDS" | the data is not where the app looks: check step 2 (folder names) |
| a line "... FAILED to load" | that level file is damaged or incomplete: copy it again |
| the app closes when you press X | probably `ur0:data/libshacccg.suprx` is missing |
| the app closes during the table | a crash: send the `psp2core...` file and `log.txt` |
| the screen freezes | wait two minutes, then hold the PS button to close it, send `log.txt` |

## For developers

- Build: `export VITASDK=/c/vitasdk PATH=/c/msys64/ucrt64/bin:/c/vitasdk/bin:$PATH`, then
  `cmake -S . -B build/vita -G Ninja -DLOTR_PLATFORM=vita -DCMAKE_BUILD_TYPE=Release && cmake --build build/vita`
  -> `build/vita/LOTRTest.vpk` (title id LOTR00001; source `tests/vita/vita_test.c`, backend
  `src/platform/vita/`).
- Vita3K (`C:\vita3k`, from the PowerShell tool): `& tools\vita\run_vita3k.ps1 -Auto -ShotDir <folder>`
  installs the vpk, runs the level check and the graphics test without key presses
  (`ux0:data/lotr/autotest.txt`), saves a screenshot and the app's lines to
  `build/vita/vita3k_app_log.txt`. First time: add `-LinkData <disc>\ps2\files` (WORLDS becomes a
  junction to the disc folder, nothing copied). Posted key presses (`-Keys X`) reach Vita3K only
  while its window has the keyboard focus.
- The graphics part first compiles the 28 translated Xbox pixel shaders and the 67 vertex shaders
  (`app0:shaders/`); the log lines `PIXEL SHADERS: 28 of 28 ...` and `VERTEX SHADERS: 67 of 67 ...`
  are the result (docs/xbox-pixel-shaders.md, docs/xbox-vertex-shaders.md). In Vita3K this takes
  about 36 s; on the console it may take longer (the screen stays black meanwhile).
- Compare with the PC: the log's `<file>: ...` lines must equal `world_check <disc>/ps2/files WORLDS`
  (Vita3K 2026-11-21: 121 of 121 lines identical).
- vitaGL's `glReadPixels` reads GPU memory that Vita3K does not copy back: the graphics self-check
  says "unknown" there; on the real Vita it should say "passed".
- `& tools\vita\make_for_vita.ps1` refills `for-vita\` after a new build (the vpk, hard links to
  the disc's WORLDS files, the short read-me; its own `.gitignore` keeps it out of git).

Labels and screenshots on request (2026-11-25): parts 6 / 7 and every level of the level browser
show their name top-left ("LEVEL 7 OF 14: 16ROHAN1.BFA", `src/platform/label_gl.c`), so a
picture can be matched to its level. `tools/vita/vita3k_shot.ps1 -Out <file.png>` saves what the
running Vita3K window shows right now.

Save files (2026-11-26): the Vita backend of `plat_save_*` (the services session's
platform.h "save data" section, commit 2459114 on its branch; declarations and the PC version
taken over unchanged) writes to **ux0:data/LOTR00001/** (the app's title id): "<name>.tmp"
first, then the old file removed and the new one renamed into place (sceIoRename does not
replace); a power cut between the two leaves a complete .tmp, which plat_save_read picks up
and puts in place. Names with a folder, a drive (":") or ".." are refused. The test app checks
it at start-up: "SAVE: 12 checks, 0 failed" in Vita3K.

The full scene (2026-11-26): part 7 is Helm's Deep's courtyard (20YARD1) with everything the
renderer has together - the level, its props, rain, wind, splashes and lens drops, fog, and
(`tests/full_scene.c`, loaded when the part starts) four of the level's own characters standing
12 units ahead (Uruk-hai captain, Uruk-hai, Rohan archer, Aragorn - about 7 units tall: a level
unit is about 25 cm), animated, lit by the level and by a burning torch (the game's particle
effect 6 run by its own particle code, with a warm point light that also lights the props),
with stencil shadows on the flagstones (the lens drops' off-screen target has a stencil
buffer for them) and the level's fog. The test has no actor code yet, so each character gets
an idle-like animation: upright all through (the bones' average height never below 0.8 of the
bind pose's, the body's height never below 0.6 of it), moving under 1.5 units, the longest such
loop; the bind pose when none qualifies. `world_view <bundle> --full` shows the same on the PC
(`--cam 31.1 -96 20 1.5708 -0.3` for the test's view). Vita3K: 60 frames per second, 4
characters, about 3,300 shadow-volume triangles, about 160 particles, GL error 0x0.

The HUD (2026-11-26): part 7 also draws the player's HUD the way the game lays it out
(`src/platform/hud_gl.c`, docs/renderer.md "The HUD"): the sword with its health bar top left
(running down and back up), the emblem with its number bottom right (its glow pulsing), and a
line of text in the game's own font. The fonts come from the Xbox disc's `UI/startup.BFF`, which
`make_for_vita.ps1` now links to `ux0:data/lotr/xbox/UI/` (for Vita3K, the same folder under its
`ux0/data/lotr`). Vita3K: part 7 at 56 frames per second (the same as without the HUD), all 14
levels of part 8 at 60, GL error 0x0. The HUD stays loaded once part 7 has loaded it, as in the
game.

Subtitles (2026-11-26): part 7 also plays Gandalf's lines from the courtyard's cut-scene
subtitles (asset 0xB, from 48 seconds on its clock), laid out and drawn as the game does (font
4, centred, at the bottom, black shadow). Vita3K: part 7 at 55 frames per second, all 14 levels
pass.

Vita3K stops in the level tour (investigated 2026-11-26, not fully solved): the tour went down now
and then at a level change after a level with weather or procedural water (after 02GATE2 in about
1 run in 3, also after 17TOP1 and 20YARD1), and at the very end. What was changed:
- The things rewritten every frame are now made once and kept for the whole run instead of being
  made and deleted with each level: the water slope texture and vertex buffer (world_gl.c), the
  rain / snow and lens drop vertex buffers (weather_gl.c). Freed at the end by
  world_gl_free_shared / weather_gl_free_shared, 15 frames before vitaGL is shut down.
- The per-level shader programs (world, water, reflections, decals, weather, lens drops, props)
  are compiled once and kept (gl_api_program_shared); the earlier lesson "compile once per run"
  now holds for all of them.
- The automatic tour ends after its last level, without starting a level change after it: cut
  off half-way by the frame limit, that was followed by Vita3K going down at the end in 3 of 7
  runs (0 of 9 since).

Results: the stop after a weather level fell from about 1 run in 3 to about 1 in 7 (3 in 23 runs
since the first change), the end-of-run crash is gone.
- A trace caught one: right after 17TOP1 (rain) was freed, while the next loading screen was
  showing.
- glFinish before freeing a level made it worse (the runs stopped at once: vitaGL / Vita3K stall
  there) and was taken out.
- Tried on 2026-11-27, all worse, all taken out again:
  - The weather's 1 x 1 white texture kept for the whole run: every run went down after level 1
    or 2 (16 runs).
  - 5 black frames before freeing a level: drawn inside one pass of the test's loop, every run
    went down; one per pass, 2 of 3 passed.
  - With that, every texture under 16 pixels a side enlarged on the Vita (the renderer's 1 x 1
    white / grey ones): 3 of 8 passed.
  - The same day, the committed state passed 3 of 4.
- So Vita3K reacts badly to very small textures that live long (a 1 x 1 for the whole run breaks
  it) and is easily disturbed. The remaining stop (about 1 run in 4-7, after a weather or water
  level) is left as it is. The next real step is a run on a real Vita: if it does not happen
  there, it is Vita3K's.
- 2026-11-28 (HUD fader, game weather / ShowSector branch): 4 full runs, 3 passed; the fourth
  stopped the same way, Vita3K itself failing (read violation at 0xFFFFFFFFFFFFFFFF) at the level
  change after 02GATE2. The same build passed when run again.

## The game program (LOTR.vpk, title LOTR00002)

- Source `src/app/` (main.c, level_view.c, autoplay.c); PC `build/pc/lotr.exe`, Vita
  `build/vita/LOTR.vpk`. How to play: docs/how-to-play.md. Log: `ux0:data/lotr/game-log.txt`;
  saves `ux0:data/LOTR00002`; options in `ux0:data/lotr/game.txt` (list at the top of main.c).
- Vita3K: `& tools\vita\run_vita3k.ps1 -Game [-GameOpts "auto novideo mute level-seconds 20"]
  [-ShotDir <folder>]` (links every hero's level files and all menu bundles into Vita3K's
  ux0:data/lotr first; app lines in `build/vita/vita3k_game_log.txt`, one picture per level).
  `level N` in GameOpts starts straight in mission file N.
- Key presses in Vita3K: `-Focus -Keys "W*5000,D*1500" -KeysAfter "LEVEL 2:"` gives Vita3K's
  window the real focus for the presses (real key events, only while it is in front) and hands
  it back. Posted messages without focus never arrive. W A S D = left stick (Vita3K's keys).
- Vita3K findings: `sceCtrlPeekBufferPositiveExt2` returns no input there (the game reads the
  plain call and takes only L1 / R1 / L3 / R3 from Ext2). Shader programs compiled per level /
  per character model made Vita3K go down between levels: characters, shadows and game
  particles now use `gl_api_program_shared`. Remaining: Vita3K still goes down after many levels
  in one session (seen while freeing 20YARD1, loading 21ORTH1 after 20YARD1, loading
  16ROHAN3 after 8 levels) - the same kind of stop the test app's level tour has; needs a
  real-Vita try.

## The VitaSDK tool crash at the code / data boundary (2026-11-28)

`vita-elf-create` (VitaSDK 2026-08) corrupts its own memory and stops (exit 0xc0000374 or 127,
"Exit code ...", no message) when a program's code segment ends just before the 64 KB boundary
where the linker starts the data segment (0xe8 bytes before it in one build of lotr_game). The
program itself is fine. `tools/vita/text_gap.ld` (added to both Vita programs' links) pads the end
of the code segment by 8 KB only when less than 8 KB would be left, so the data starts one boundary
later. Check: `arm-vita-eabi-readelf -lW build/vita/lotr_game`: the first LOAD is R E, the second
starts at least 8 KB after it ends.

## Compressed mip levels: the stop at level changes (2026-11-28, gfx_gl.c)

The game program and the test app's tour stopped Vita3K now and then at a level change ("Read
violation at address 0xFFFFFFFFFFFFFFFF", or a silent exit), always while a level's or a menu's
textures were being uploaded just after the last ones were freed. Cause: how vitaGL uploads an Xbox
DXT texture's mip levels one call at a time (gpu_alloc_compressed_texture, vitaGL's
utils/gpu_utils.c, the same code in the SDK's libvitaGL.a):
- a level is copied into the texture by an asynchronous GPU transfer (sceGxmTransferCopy) when its
  sides are powers of two (all the Xbox mips are);
- each further level makes the texture's memory bigger with vgl_realloc, which copies the block on
  the CPU and frees the old one at once, while the transfer of the level before may still be
  writing into it (on a real Vita: a stale level and a write into freed graphics memory);
- the 2 x 2 and 1 x 1 levels are copied by a transfer w / 4 = 0 blocks wide.
Port side (gfx_gl.c, Vita only): `sceGxmTransferFinish()` before every level after the first, and a
DXT texture stops at its last level of at least 4 x 4 pixels. Load times unchanged (13AMON1's
upload 0.20 s, 0.18 before). This is also why the earlier small-texture changes helped.

Vita3K, game program `auto novideo level-seconds 20`, all 14 levels:
| build | runs | result |
|---|---|---|
| before (Vulkan, default settings) | 2 | stopped loading 13AMON1 (level 5), after 17TOP1 (level 10) |
| before, `memory-mapping: external-host` | 1 | stopped loading 18HOLE1 (level 11) |
| before, `texture-cache: false` | 1 | silent exit loading 20YARD1 (level 12) |
| before, OpenGL backend | 1 | Vita3K fails at once (its OpenGL backend does not run the app) |
| after (default settings) | 4 in a row | 14 / 14 levels, "ALL DONE", 60 fps everywhere (00ISUL1 59.5) |
| after, the test app (LOTRTest.vpk, -Auto) | 1 | level tour 14 / 14, "ALL DONE (levels ok)" |
| after, merged with master 9fd11cb (nothing under 16 pixels), `level-seconds 15` | 3 in a row | 14 / 14 levels, "ALL DONE"; 60 fps except 16ROHAN2 (48.4 / 29.0 / 50.5) and a few seconds of 14FANG2, 16ROHAN1, 16ROHAN3 (48-58) |

The lower 16ROHAN2 figures are the PC, not the code: 16ROHAN2 alone (`level 6 auto novideo
level-seconds 30 levels 1 log-hero`), the build before the merge (ddd3d0f) and after it (4e585f9)
run alternately: 51.4 / 54.8 before, 53.0 / 51.3 after, the same 3,395 draws and 23 characters
drawn; the same level loaded in 2 s in all four, against 0.4 s in the earlier runs that gave 60.
Vita3K's speed follows the PC's load (other sessions' builds and tests). The only difference
after the merge: the new script commands (PlayPFX, Sparks) now draw 9-37 particles there.

Other Vita3K settings for one run only, without touching the shared config.yml:
`& tools\vita\run_vita3k.ps1 -Game -EmuArgs '-c','<copy of config.yml>','-w'`.

Memory at level changes: the game program now logs a "memory ..." line when a level is loaded and
after it is freed. The C heap goes back to 13-14 MB after every level (peak 35 MB with 02GATE2, of
128 MB). vitaGL's free pool sizes read 2030.9 MB in Vita3K (not meaningful there); on a real Vita
they are the numbers to watch.

Also found on the PC with the guarded heap: two pointers kept from one level into the next
(docs/verification.md "Pointers kept across a level change"), fixed.

## First real-Vita results (2026-11-28, from-vita/logs)

- The game (LOTR.vpk, built from 2a2ab07) starts, skips the opening film ("movie: no picture
  memory (0x80024309, 1048576 bytes)": vitaGL started "with smaller memory pools" and the CDRAM is
  taken), loads 00ISUL1 in 3.6 s and runs it at about 41 fps.
- The picture: the world, sky, lava and HUD draw correctly; the characters are torn into long
  stretched spikes (photo WIN_20261128_23_23_57_Pro.jpg) - the skinning of the character vertex
  shaders goes wrong on the real GPU (fine in Vita3K). Suspects: the size of the uniform array
  (u_c[192]) or its dynamic indexing on the SGX shader compiler, or precision.
- Both apps crash when a level is left. The core dumps (psp2core-*.psp2dmp: gzip'd ELF; notes
  THREAD_INFO stop reason 0x30004 = data abort, THREAD_REG_INFO, MODULE_INFO with the text base:
  LOTR 0x81027000 = ELF 0x81000000 + 0x27000, LOTRTest 0x8105c000 = + 0x5c000) show the main thread
  faulting inside SceLibKernel, with this chain on its stack: main -> fe_tick -> play_screen ->
  level_view_free -> world_gl_free -> gfx_gl_texture_free -> glDeleteTextures. The audio thread was
  only parked in sceAudioOutOutput. render_cycle (the PC guarded-heap check) finds no overrun, so the
  suspect is vitaGL's own pool: a texture deleted twice, or deleted while the GPU still uses it
  (try vglWaitVblankStart / glFinish before freeing a level, check every texture id is freed once,
  and test a level change in Vita3K and on the Vita after the fix). The same chain is the likely
  cause of the "Vita3K stop at the level change" seen since 2026-11-26.
- Also noted: sound_mix.c plat_sound_level frees the old banks outside the lock while the audio
  thread runs (voices are switched off under the lock first, so it did not crash here; still a race).

## The characters' skinning on the CPU on the Vita (2026-12-01, chars_gl.c chars_gl_cpu_skin)

The real Vita drew the characters as stretched spikes (the world was fine): the vertex shader's
per-vertex pick from `u_bones[192]` (the bone columns by the vertex's register number) did not work
on the real GPU (it does in Vita3K and on the PC). On the Vita the characters are now skinned on the
CPU (two bones a vertex, the same sums as the shader) into a stream buffer per part every frame, and
the shader gets a 3-row identity table. PC check: `LOTR_CPU_SKIN=1 char_view ... --shot` and the GPU
path give the same picture to the byte (01weat1, Frodo / Ringwraith / Aragorn, animation 3 at
1.3 s). The cost on the real Vita's CPU is to be seen in game-log.txt's FPS lines.

## Real Vita with the fixes (2026-12-01 evening, master 643f271, installed over SSH + VitaShell)

The level-change crash is fixed: 00ISUL1, pause -> Exit to Menu -> the main menu -> New Game ->
00ISUL1 again, no crash; memory after the level was freed: C heap 25.6 MB -> 10.8 MB, the second
load the same 25.6 MB. The characters draw whole (screenshots taken on the Vita).
The cost of the CPU skinning: 00ISUL1 at 18.4 fps (31 characters), against 41.9 fps before with
the (broken) GPU skinning - too slow; the skinning needs a faster way. Still open: the opening film
("no picture memory": the game program branch has a fallback), several elves standing with their
arms straight out (no idle animation?).

## Character skinning on the real Vita: what works and how fast (2026-12-01 night, chars_gl.c)

Measured on a real Vita over a remote shell (the eboot swapped in, `ux0:data/lotr/skin.txt` picks the
mode; 00ISUL1, 31 characters, ~40 s; the FPS line's "skinning ... ms a frame"):

| mode | fps | skinning ms / frame | characters |
|---|---|---|---|
| gpu (u_bones[192], all on the GPU) | 41.8 | 0.2 | spikes |
| gpu168 / gpu129 (smaller tables) | 41.9 | 0.2 | spikes |
| cpu (all on the CPU, a buffer per part) | 17.7 | 32.4 | right |
| client (all on the CPU, vertices from memory) | 17.2 | 25.8 | right |
| **gpu96 (<= 32 palette entries on the GPU, bigger parts on the CPU) - the default** | **27.4** | 13.3 | right |
| split / split16 / split8 (big parts cut into pieces of <= 32 / 16 / 8 entries, all GPU) | 41-42 | 0.6-5 | spikes |

So the GPU skins a part correctly only while few draws in the frame use the bone table: with the big
parts on the CPU (gpu96) every GPU-skinned part is right, but Isildur's own 31-entry part (never
split) turns into spikes as soon as the other characters' pieces are skinned on the GPU too
(re-binding the program before each piece did not help). Not a table-size limit then; most likely
something in vitaGL's per-draw uniform data on the real hardware when many draws carry a large
uniform array (Vita3K and the PC draw all modes right). To look at next: vitaGL's uniform buffer
handling (its frame ring / "smaller memory pools" start), bone matrices in a texture, or the CPU
part spread over the other cores (a fourth core with a plugin, see the README) with NEON.

## The CPU skinning over four cores (2026-12-01 night, chars_gl.c skin_parallel)

The parts gpu96 leaves to the CPU (palettes over 32 entries) are skinned in slices by the main
thread and helper threads on cores 1, 2 and 3 (core 3 is available on the test Vita: "a skinning
helper on core 3" in game-log.txt; a core that refuses the thread is left out), and handed to
vitaGL from memory (no buffer a frame). Real Vita, 00ISUL1: 30.5 fps (was 27.4), skinning 6.4 ms a
frame (was 13.3); the characters right. -O3 on the loop: no change. Open: the slowest second fell
to about 9 fps (25 before the helpers) - to look at (thread priorities against the audio thread /
vitaGL's garbage collector).

## Chasing all-GPU skinning (42 fps) on the real Vita: what was ruled out (2026-12-01 late)

Every all-GPU variant runs at 40-44 fps in 00ISUL1 (against 30.5 for the default), but none drew
the characters right; the tests (code in `git stash` "skinning diagnostics 2026-12-01", not
merged) were:

- **Not vitaGL's 2 MB uniform ring.** It does wrap without waiting for the GPU (installed vitaGL
  r1488: `vglReserveUniformCircularPoolBuffer`, 0x200000), but the game uses only 109 KB of it a
  frame, and a 16 MB ring of our own (`-Wl,--wrap=`) changed nothing.
- **Not the table size or row number.** One table a character indexed by bone ("bone": the
  registers remapped at load; 31 uploads a frame instead of one a part), the table cut to 20,
  15, 10 bones, and two 96-row arrays: all wrong.
- **Not the vertex buffers, the second bone or the junk in it.** The single-bone vertices carry
  1.29e10 (0x50400000) in the unused second register (weight 0; the PC ignores it, the CPU path
  maps it to slot 0); cleaning it, dropping the second bone, and handing the vertices over from
  memory instead of a buffer: all still wrong.
- **Not the way the bones reach the shader.** Bones in a half-float texture read with
  `texture2DLod` (vitaGL takes `GL_RGBA16F`) instead of a uniform array: still wrong - and the
  texel's four values come back in another order than written (`F16F16F16F16_RGBA`; the plain,
  reversed and two rotated orders all tried).
- **The decisive one:** with every bone the identity and every weight 1 (the shader then only
  passes the position through), the Vita's GPU still draws the characters stretched or lying
  flat, while the PC draws them in their rest pose. So this vertex shader itself comes out
  different on the Vita's GPU; the next step is to draw a known test shape with it in isolation
  (or read what vitaGL's GLSL translator makes of it) rather than more whole-game runs.

The installed build stays gpu96 + four cores (30.5 fps, characters right).

### Found (2026-12-02): int() rounds on the Vita's GPU

A probe (512 one-pixel draws, each with its own known table, read back) showed the real cause:
`int(a_bw.x + 0.5)` comes out rounded to the nearest even number on the Vita's GPU (int(3.5) =
4) where GLSL truncates, so every odd register (3 x an odd palette slot) read the row after its
own - 128 of 256 probes wrong; `int(floor(a_bw.x + 0.5))` got all 256 right. (The tests above
missed it: the half-float texture test had its own problem, and the probe at first allowed a
difference of 1, which a one-row shift also is.) With the floor the characters are right with
everything on the GPU: 44.2 fps in 00ISUL1 (slowest second 28.2), against 30.5. SKIN_GPU is now
the Vita's default.

## Level drawing made cheaper (2026-12-02): all 14 levels on the real Vita

`game.txt` with `auto novideo level-seconds 25` plays every level by itself; the log's TIME lines
now split the level's milliseconds (sky, scenery, lights and marks, props, plants and water).
Average frames a second after the first 3 s, before -> after:

| level | before | after | level | before | after |
|---|---|---|---|---|---|
| 00ISUL1 | 49.3 | 57.4 | 16ROHAN1 | 51.4 | 59.9 |
| 01WEAT1 | 56.8 | 59.9 | 16ROHAN3 | 36.1 | 53.5 |
| 02GATE2 | 41.9 | 59.8 | 17TOP1 | 41.2 | 51.9 |
| 04BALIN1 | 59.9 | 59.9 | 18HOLE1 | 49.0 | 53.9 |
| 13AMON1 | 32.3 | 40.6 | 20YARD1 | 41.1 | 41.3 |
| 14FANG2 | 37.0 | 54.6 | 21ORTH1 | 58.8 | 59.9 |
| 16ROHAN2 | 30.1 | 59.8 | 21ORTH2 | 59.9 | 59.9 |

- **Scenery** (world_gl.c `build_states`, `world_gl_draw`): the index buffers are rebuilt at load in
  state order (texture, light map, render flags), the strips joined by degenerate triangles, so the
  batches of one state in view go out in a few draws (16ROHAN2: 3395 draws -> about 150, 19 ms ->
  1.6). The order between states is no longer the leaves': where surfaces lie exactly on each other
  the winner can change (seen once in 126 pictures: a burnt patch on a roof in 16ROHAN2, now whole).
- **Shaders without `discard`** for the solid batches (the alpha test is said to cost the SGX its
  early depth test; not measured on its own).
- **Water**: the ripple map with NEON (4.35 -> 1.66 ms a step, the heights within 0.0000014 of the
  plain C on the real Vita); the waves send only the positions, and nothing for water without waves.
- **Screenshots over a remote shell** can show horizontal slices of several frames: the tool reads the
  picture while the game goes on drawing; a paused game gives a clean one.

What is left in the slowest (13AMON1, 20YARD1): the characters, 11 to 15 ms, of which their shadow
volumes 5 to 6 (shadow_gl.c, all on the CPU), and in 13AMON1 about 7 ms waiting for the GPU.

## What the background crowds cost on the real Vita (2026-12-02, master 8c96c5d)

00ISUL1, hero standing still, 111 s, a throwaway build that switched the crowds' drawing off and on
every 2 s and added the frame times up apart (about 2,200 frames each): **20.7 ms a frame with them
(48 fps), 19.4 ms without (52 fps)**, so 1.3 ms for up to 24 figures. In another run of the same level
the biggest fights (25 to 28 characters in view) had 10-second averages of 38 to 42 fps, with the
crowds mostly on and mostly off alike; the characters (17 to 19 ms, half of it shadows) are what
costs there. Their poses and textures are right on the Vita (screenshot).

## Characters and shadows made cheaper (2026-12-02): all 14 levels on the real Vita

Measured with the crowds and the elves' fix in (master 8c96c5d), `auto novideo level-seconds 25`,
average frames a second after the first 3 s (slowest second), before -> after; the other levels
stayed within 1 fps:

| level | before | after |
|---|---|---|
| 00ISUL1 | 52.3 (46.8) | 59.7 (57.9) |
| 13AMON1 | 38.7 (26.5) | 39.6 (37.0) |
| 16ROHAN3 | 53.1 (48.0) | 55.2 (49.9) |
| 17TOP1 | 48.3 (25.3) | 53.5 (40.9) |
| 20YARD1 | 48.3 (32.8) | 49.0 (35.6) |

- **Posing** (xbox_chars.c): the animation keys found by binary search (they are in time order in
  every bundle), the matrices with NEON on the Vita. 9,048 poses on the PC: bit for bit the same.
- **Shadow volumes** (shadow_gl.c): indexed triangles, and all of a frame's volumes drawn together by
  `shadow_gl_darken`, after everything solid. So shadows now fall on characters drawn later too
  (before, one drawn after the volume missed it); with the old order the pictures are the same but
  for 20 to 100 pixels. Which order the Xbox uses is not checked.
- The TIME lines give the posing beside the shadows.

13AMON1 is held by the GPU now: about 9.6 ms a frame waiting at its end, against 16 ms of work on the
CPU (not looked into; its many see-through bushes and grass are the first suspect).

## The graphics chip's work (2026-12-02): 13AMON1 from 41 to 60 fps

13AMON1 waited for the GPU. A throwaway build (master af781ed) that switched a part of the picture off
for 1.5 s in turn, 7 rounds, gave these frame times (16.7 ms is the screen's limit):

| switched off | ms a frame |
|---|---|
| nothing | 22.6 |
| the alpha-tested scenery | 16.7 |
| the plants | 18.9 |
| the sky | 19.5 |
| solid scenery, props, shadows, characters | 20.7 - 23.6 |
| (all of it at a quarter of the size) | 16.7 |

So it was the pixels. The level's one shader did every case with per-pixel branches, read the light map
also where there was none, and held a `discard`, with which the sky was shaded in full under everything
in front of it. Now a shader a case (world_gl.c `FS_CASES`: the fog none / linear / exponential x alpha
test x light map or vertex colours; the same sums); the sky, the scenery and the plants use them, the
water, clouds and see-through batches still the general one. 126 PC pictures: the same but for the
moving clouds, water and snow.

Real Vita, all 14 levels, 25 s each, average after the first 3 s (slowest second), before -> after:

| level | before | after |
|---|---|---|
| 13AMON1 | 40.6 (39.0) | 59.7 (57.9) |
| 14FANG2 | 54.9 (39.0) | 59.9 (59.9) |
| 16ROHAN3 | 51.9 (45.0) | 59.9 (59.9) |
| 17TOP1 | 52.8 (41.0) | 55.3 (46.4) |
| 18HOLE1 | 53.9 (37.0) | 55.8 (41.0) |
| 20YARD1 | 52.2 (34.0) | 47.3 (37.7): other fights, 18 characters in view |

The other eight: 59.6 to 59.9. The shaders are made when a level first needs its fog's set: the first
three levels of a run load 1.1 to 1.6 s longer. What is left is the CPU: 20YARD1's characters.

## The other cores, and the weapons nobody holds yet (2026-12-02): all 14 levels on the real Vita

The levels open with their cut-scenes and are fought for real since dbc1d5f, so `auto novideo
level-seconds 90`; average frames a second after the first 3 s (slowest second), dbc1d5f -> this work:

| level | before | after | level | before | after |
|---|---|---|---|---|---|
| 00ISUL1 | 55.3 (43) | 58.9 (27) | 16ROHAN1 | 54.3 (33) | 59.5 (47) |
| 01WEAT1 | 59.9 (58) | 59.6 (51) | 16ROHAN3 | 58.5 (44) | 59.5 (42) |
| 02GATE2 | 59.4 (53) | 59.9 (60) | 17TOP1 | 44.3 (35) | 52.8 (33) |
| 04BALIN1 | 58.6 (42) | 59.2 (46) | 18HOLE1 | 46.7 (26) | 53.2 (30) |
| 13AMON1 | 58.0 (37) | 58.6 (37) | 20YARD1 | 42.9 (26) | 52.4 (31) |
| 14FANG2 | 57.9 (47) | 59.6 (53) | 21ORTH1 | 59.9 (59) | 59.9 (60) |
| 16ROHAN2 | 58.5 (47) | 59.8 (53) | 21ORTH2 | 57.6 (37) | 58.0 (38) |

(The slowest second is one sample; pictures were taken over the network during the second run, also in
00ISUL1, which had none in the first.)

- **Helper threads** (jobs.c: cores 1, 2 and 3, the last with the plugin). The frame's characters are
  gathered before the level is drawn (level_view.c `chars_start`); their bone matrices and shadow volumes
  and the rain are worked out while the main core draws, the particles' vertices after the characters
  (some hang on bones). A character on another's bones or on an object waits for its turn (late). Without
  helpers (the PC) each piece is done when it is needed, in the same order.
- **Weapons**: every active weaponObj of the level was looked up and drawn, wherever it was - also those
  in the hands of enemies still waiting in a spawner's pool (270 of the 304 drawn in 18HOLE1, floating where
  they wait). Now a weapon held by a character is drawn when that character is; the others, and the placed
  props, only in the view.
- **Point collision** (collision.c): triangles beside the segment's box are left out before the full
  test, except very thin ones. The first version without that exception was wrong once in 280,000 queries
  (oracle `worldcoll`, 17TOP1's sliver); now 1,400,000 queries over the 14 levels, 0 different. The
  play-through's progress lines (positions, health, animations) were the same as before in all 14 levels.
- **Sound**: the mixer holds its lock for 128 frames at a time and runs on core 2 (a thread without a
  core of its own before).

What is left in the three Helm's Deep levels: the game's own work, 6 to 12 ms a frame in a fight, spread
over many small things (objects 5 ms, services 2 to 4, sound 1 to 1.7, of it collision 1.4 to 3.4: measured
with timers around each stage before this work), and 3 ms of particles.

## The sound (2026-12-02): all 14 levels on the real Vita

`auto novideo level-seconds 90`, the sound branch with the speed work (cb68e1d) merged in. No crash, every level over;
107 stretches of ten seconds:

| | before (cb68e1d) | now |
|---|---|---|
| stretches whose loudest sample reached the limit | 16 of 107 | 0 of 107 (the limiter at work in 8, at most down to 0.74) |
| mixing, % of core 2 | not measured | 6.2 on average, 11.1 at the most (17TOP1) |
| the longest call for 21 ms of sound | not measured | 5.8 ms |
| a stream's file too late | not measured | 4 times: 3 at the start of 20YARD1, 1 in the middle of 18HOLE1 (a read of 113 ms; not looked into) |

Frames a second (slowest second): 00ISUL1 59.8 (57), 01WEAT1 59.6 (32), 02GATE2 59.8 (58), 04BALIN1 59.2 (42), 13AMON1 58.7 (39),
14FANG2 59.8 (58), 16ROHAN2 59.8 (54), 16ROHAN1 59.4 (45), 16ROHAN3 59.1 (43), 17TOP1 53.8 (43), 18HOLE1 53.1 (33), 20YARD1 51.6 (39),
21ORTH1 59.8 (57), 21ORTH2 57.8 (35): as before the sound work.

- **Reading from the card** takes about 6 ms for 0.1 s of a stream, often 10, now and then 30 to 40 (0.9 s while a level loads): 13 to 17 % of
  the time, at first with the mixer's lock held, so the game waited for it. Now in its own thread.
- **The game stood still** in 18HOLE1 in an earlier run, after ten levels: the picture frozen, the sound going on. Read from the
  process's memory (a remote memory dump, the symbols of build/vita/lotr_game): the first of ten pieces of jobs.c never done, its shadow half
  built, the main thread in jobs_wait. The log shows that thread bound to no core (0x70000) with the helpers' own priority (160): when it waits
  on the core of a helper that something else had pushed aside, and never sleeps, that helper never goes on. (Inferred: the
  threads' states themselves cannot be read.) jobs_wait now sleeps 50 us after 2000 looks. Since then 18HOLE1 4 min and 90 s,
  20YARD1 and 21ORTH1 4 min, 17TOP1 three times, and the 14 levels, without stopping.
- The PS button puts the game in the background and its log stops: not a freeze (`launch LOTR00002` brings it back).
