# The Towers Rebuilt

An unofficial, non-commercial port of *The Lord of the Rings: The Two Towers* (2002) to the
**PS Vita**. The game's code has been rewritten by hand as readable C, function by function,
using the PS2 and Xbox releases as references. The Vita runs the rewritten game natively, with
its own renderer, sound mixer and controls. It is not an emulator, and it is not a
recompilation.

> **No game data and no original code are in this repository.** You need your own, legally
> owned copy of the game (USA retail). The port reads all pictures, models, levels, sounds,
> videos and texts from files you extract from your own disc. Please don't ask for game files
> or open issues about where to get them.

There is also a PC build, but it exists only for development and testing (viewers and
comparison tests). It is not a release target.

## Download

A ready-made `LOTR.vpk` of this fork is on its [Releases page](https://github.com/AJ170/towers-rebuilt-vita/releases)
(the original port's is on [its own](https://github.com/maxxieheart/towers-rebuilt-vita/releases)).
It holds the port's own program, its own bubble and LiveArea pictures, a trophy pack with its own
icons, and the manual behind the LiveArea's Manual button, whose pages show pictures of the game.
None of the game's data is in it: you still need your own discs and the steps below, except building:

1. Read *What you need*: your discs, Python 3 and FFmpeg on the PC, and the Vita set-up.
2. Extract your discs and convert the videos (step 1 below).
3. Gather the game's data for the Vita: `& tools\vita\make_for_vita.ps1` in PowerShell, from the
   project folder. Without a build it fills only the data folder, `for-vita\lotr`: about
   3.3 GB with the films, 3.6 GB with the sharper textures too. (With the test app built, it
   also adds the PS2 levels that only the test app uses, 0.9 GB more.)
4. Install the downloaded `LOTR.vpk` and copy `for-vita\lotr` into `ux0:data` (step 3 below).

To use the game's own pictures for the bubble and trophies instead, build it yourself with
`tools/vita_livearea.py` and `tools/vita_trophies.py` (step 2).

## What you need

### Your discs

| Disc | What the port takes from it |
|---|---|
| **Xbox**, USA retail | almost everything: levels, menus, sounds, videos, game tables (`Default.xbe`) |
| **PS2**, USA retail (SLUS-20578) | the button names and pictures (so the screens show the DualShock's buttons, not the Xbox pad's), three short videos only the PS2 disc has, and the levels the Vita test app uses |

Both are needed with the current tools. The game itself runs with the Xbox disc alone (it
then shows the Xbox pad's buttons and loading screens), but the install script expects the
PS2 files.

Dump each disc to an image yourself. After extracting (next section), check the executables.
These checksums are what the port expects:

| File | SHA-256 |
|---|---|
| Xbox `Default.xbe` | `ae2d1b5304b3e9572339b693a6a45ad0869bdaeec89aae374b5c14feebbb8d30` |
| PS2 `SLUS_205.78` | `ab1577b4882e0dc11038a5aa6dd9757c8f7571acbd47305620967be217fb37af` |

Images of other regions or revisions will have different executables and will not work. The
port reads tables at fixed places in both files.

### Tools (tested on Windows 11 with MSYS2)

- [MSYS2](https://www.msys2.org/), UCRT64 environment, with CMake, Ninja and Python 3:
  `pacman -S mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-python-numpy mingw-w64-ucrt-x86_64-python-pillow`
- [VitaSDK](https://vitasdk.org/), installed to `C:\vitasdk`, with **vitaGL** (and the
  `vitashark` and `mathneon` libraries it uses). `vdpm vitaGL` installs it.
- `ffmpeg` with libx264, to convert the cut-scenes (`pacman -S mingw-w64-ucrt-x86_64-ffmpeg`).
- Only for the development build on the PC: SDL2 (`pacman -S mingw-w64-ucrt-x86_64-SDL2`).

### On the Vita

- A Vita or PS TV that runs homebrew (HENkaku / Ensō), with VitaShell.
- The shader compiler `ur0:data/libshacccg.suprx`, which vitaGL needs. Extract it from your
  own Vita's system files with [ShaRKF00D](https://github.com/Rinnegatamante/ShaRKF00D).
- About 4 GB free on the memory card for the game's data.
- **Strongly recommended: [CapUnlocker](https://gamebrew.org/wiki/CapUnlocker_Vita) by
  GrapheneCt, a plugin that unlocks the Vita's fourth CPU core for games.**
  Normally a game may use only three of the Vita's four cores. The port spreads its heavy work
  (animating the characters, the water and more) over helper threads, and when the
  fourth core is available it uses it too. Without it, the busiest scenes run slower.
  To install it, add `CapUnlocker.skprx` under `*KERNEL` in `ur0:tai/config.txt` and reboot.
- Optional: the [NoTrpDrm](https://github.com/Rinnegatamante/NoTrpDrm) plugin, for trophies.

## 1. Extract your discs

Run these from the project folder in an MSYS2 UCRT64 shell. Put the files in `disc/`, which
git ignores.

```bash
python -I tools/formats/xiso.py "<your Xbox image>.iso" disc/xbox           # Xbox file tree
python -I tools/formats/iso9660.py "<your PS2 image>.iso" disc/ps2/files    # PS2 file tree
sha256sum disc/xbox/Default.xbe disc/ps2/files/SLUS_205.78                  # compare with the table above
```

`xiso.py` reads both plain XISO images and full (Redump-style) Xbox images. Add `--list` to
either tool to see the files without extracting them.

Convert the cut-scenes to MP4 for the Vita's video decoder. This takes a while:

```bash
python -I tools/formats/video.py -o out/video
```

## 2. Build the Vita version

```bash
export PATH=/c/msys64/ucrt64/bin:$PATH VITASDK=/c/vitasdk
cmake -S . -B build/vita -G Ninja -DLOTR_PLATFORM=vita -DCMAKE_BUILD_TYPE=Release
cmake --build build/vita
```

This makes `build/vita/LOTR.vpk`, the game (title ID `LOTR00002`, bubble "The Towers Rebuilt").
It also makes `build/vita/LOTRTest.vpk`, a test app for checking the renderer on the hardware.
The test app's build reads `disc/xbox/Default.xbe` to translate the Xbox shaders. If your
disc files are somewhere else, give the place with `-DLOTR_XBE=<path to Default.xbe>`.

Optional extras are all made from your discs, never stored in git. If you add any of them,
run `cmake --build build/vita` again:

- **Bubble and LiveArea pictures**: `tools/vita_livearea.py` (the instructions are at the top
  of the file; it needs the PC build's `fe_view`).
- **Trophies**: `python tools/vita_trophies.py build/vita/sce_sys`. They need NoTrpDrm on the
  Vita.
- **The manual** (46 pages for the Vita's screen behind the LiveArea's Manual button, laid out
  after the game's printed manual; its pictures are stills from your disc and the game's own
  screens): `bash tools/vita_manual_shots.sh` (needs the PC build), then
  `python tools/vita_manual.py build/vita/sce_sys`. The control pages draw a plain Vita; with a
  picture of your own at `build/vita/manual_shots/vita.png` they show that instead
  (`python tools/vita_manual_device.py GUIDE.png` cuts one from a labelled controller guide picture).
- **A vitaGL of your own** (optional; the SDK's works): `bash tools/vita/build_vitagl.sh <vitaGL checkout> build/vitagl`
  builds one with `HAVE_ACCURATE_MSAA=1 DEPTH_STENCIL_HACK=1` beside the SDK's, and
  `cmake build/vita -DLOTR_VITAGL=<full path>/build/vitagl` links it. Measured on a Vita over all
  14 levels (vitaGL ee07531): the same frame rates and picture, 10 to 14 MB more graphics memory
  free in a level. The depth and stencil then have no memory of their own, which vitaGL warns can
  crash in some circumstances; none was met.
- **The build for a public download**: `-DLOTR_RELEASE=ON` at the configure step. It writes no log
  file and no console lines, and `game.txt` takes the players' words only (`novideo`, `mute`,
  `heroes`, `subtitles`, `back-touch`, `stick-attack`, `no-hd`, `p2pad=N`, `LOTR_MSAA=N`); the tests'
  words and switches are left out.
- **The port's own pictures instead** (as in the download, nothing from the game):
  `python tools/release_art.py build/release_art`, copy `build/release_art/sce_sys` into
  `build/vita/`, then `python tools/vita_trophies.py build/vita/sce_sys --plain build/release_art/trophy`.
- **The other languages' texts** (38 beside English): `python -I tools/lang_files.py out/lang <TooTawersRecomp>`,
  from a checkout of [TooTawersRecomp](https://github.com/Gumpolas/TooTawersRecomp). `make_for_vita.ps1`
  then puts them into the data folder (`ux0:data/lotr/lang/`, 18 MB).
- **Sharper textures**: `tools/hd_textures.py` (Real-ESRGAN). Copy the output to
  `ux0:data/lotr/hd/`.

## 3. Install on the Vita

1. In PowerShell, from the project folder, gather the game and its data into `for-vita\`:
   `& tools\vita\make_for_vita.ps1`. The folder uses hard links to your disc files, so it
   takes no extra space. It holds your game data: don't share it.
2. On the Vita, start VitaShell and press SELECT to connect (USB or FTP).
3. Copy `for-vita\LOTR.vpk` to `ux0:` and the folder `for-vita\lotr` into `ux0:data`.
   You should end up with `ux0:data/lotr/xbox/Worlds/01weat1.bfa` and so on.
4. In VitaShell, highlight `ux0:LOTR.vpk`, press CROSS and choose *Install*.
5. Start the bubble *The Towers Rebuilt*.

The buttons are in the same places as on the Xbox pad. [docs/how-to-play.md](docs/how-to-play.md)
has the full table and the game's options. Saves go to `ux0:data/LOTR00002`. Each run writes a
log to `ux0:data/lotr/game-log.txt`.

## What's new in this port

Everything the original game has is kept. On top of it, this port adds:

- **Extra checkpoints** in long levels that have none in the original: after the cave
  troll's film in Balin's Tomb, at the village's edge in the Rohan village, and at Sharku's
  fight on the road to Helm's Deep. They use start points the game's own data already had.
- **A death menu with the checkpoint**: after a checkpoint, dying offers *Restart from
  checkpoint* next to the game's own *Replay mission* and *Exit to menu*.
- **A character viewer** (Options → Extras → Characters): all 49 of the game's characters,
  turned and played through their movements.
- **Extra heroes**: Boromir, Gandalf, Frodo, Lurtz, Elrond, the Berserker and Sauron on the
  character select, after Isildur, once he is unlocked. Each is a hero of his own: he starts at
  level 1 and keeps his own experience, upgrades and finished levels. After the Extra Heroes
  mod as it is in TooTawersRecomp (see Credits).
- **Versus** (main menu; work in progress): player 1 against player 2 on any of twelve levels without
  their story, as any of the four heroes or seventeen more of the game's characters (Gandalf, Boromir,
  Saruman, Sauron, the cave troll ...). Rounds to three, five or seven wins, a countdown, the same health
  for both, a camera that keeps both in view, each player's health sword, and the match's results.
  *Mode: Troll Battle* is cave troll against cave troll in Balin's Tomb or on Amon Hen, two of them or
  four, each for himself. *Mode: Find the Shield*: a shield lies somewhere on the map and no blow counts
  until somebody takes it; its carrier deals a third more, felling him is a point (the shield then lies
  somewhere new), his felling the other is two. On Amon Hen, in Fangorn, on the Plains of Rohan, the
  Breached Wall and in the Hornburg's courtyard a few of the level's own orcs and Uruk-hai are spread
  over the arena and fight whoever is near (not in a Troll Battle). The shield orc's shield halves
  every blow on him until it breaks (six blows, a heavy one counts twice). Player 2 is a bot
  on the handheld, or a second controller when one is connected (*Player 2 is: Automatic / Bot /
  Controller*; untested with a real second controller). *Mode: Team Deathmatch* (players 1 and 3 against
  2 and 4) and *Free-for-all* (three or four, each for himself): players 3 and 4 have rows of their own
  for their figure and take the third and fourth controller when connected (untested with real ones),
  else the bot; a team-mate's blow does not land. Each round a health pickup lies in the middle and
  arrows to either side, for whoever reaches them first; everybody starts a round with ten arrows
  and can loose one a second at most. A bot takes to its bow now and then: it steps back, looses two
  and comes on again.
  A shot is aimed at the nearest opponent in front of the shooter and flies straight (a step aside
  dodges it); a team-mate's shot does not land. The set-up screens, the round's banners and the results are
  in the language chosen (the language packs' own words for them).
  The countdown ticks, and the round's start, a round won and the match won have a chime (the game's
  own sounds). The modes and their rules follow TooTawersRecomp's.
- **Co-op** (main menu; work in progress): the story's levels with a second hero beside the first: New
  Game or Load Game from the Co-op screen, with Difficulty, Player Icons (P1 / P2 over the heroes),
  Camera Zoom (the camera draws back as the two part) and who plays player 2 (a bot that keeps by player 1
  and fights, or a second controller). A fallen hero stands again after a few seconds. *Players* is
  2, 3 or 4: players 3 and 4 take the third and fourth controller when connected (untested with real
  ones), else the bot, and have a row each for their figure. All play the first player's hero (or a
  figure of the cast in his place).
- **Survival** (Options → Extras → Survival): endless waves of enemies on the ground floor
  of Orthanc, each wave bigger and tougher; the best result is kept.
- **A voices volume slider** in the options, next to music and effects. (The original's
  mono / stereo / surround row did nothing on the Vita.)
- **A Controls page** (Options → Extras → Controls): every move's button can be changed,
  including what the right stick does; *Default buttons* puts the game's own back.
- **Impossible**, a fourth difficulty right of Expert (the new game's row and the options): Expert, and any
  enemy's second blow fells the hero. The idea and the rule are TooTawersRecomp's.
- **39 languages** for the menus and subtitles: English and the 38 of the community's translations
  (see Credits), among them Russian, Japanese, Chinese, Korean, Arabic, Hebrew, Hindi and Thai, with
  their own letters. German, French, Spanish and Italian also have the disc's spoken lines; the port's
  own menu words (Extras, Controls, Survival) are translated in those four and English in the others.
  On the title's row every language has its name in its own script (Greek, Cyrillic, Hebrew, Arabic, Hindi, Thai,
  Japanese, Korean, Chinese: small pictures, `tools/lang_names.py`, held only while the row shows).
- **Sharper textures**: *Textures: Regular / 2x / 4x* in the options, from the community's
  GameCube HD pack and upscaled pictures (see Credits).
- **Frame rate and an FPS counter**: *Frame Rate: Auto / 60 / 30* and *FPS Counter* in the
  options (Select toggles the counter in a level).
- **The cheats in the options**: a Cheats page with all 13 of the game's codes as switches.
- **The films** and the trailer can be watched again from the extras.
- **Trophies**: 91 Vita trophies with the NoTrpDrm plugin, TooTawersRecomp's ninety achievements and a
  platinum: the levels, heroes and hero levels (the platinum's 21), Impossible, the extra heroes,
  co-op, Versus, Find the Shield, Troll Battle, Free-for-all and Team Deathmatch.
- **A Vita bubble and LiveArea** made from your own discs.
- **Wide-screen menus**: the map, hero choice, codes, load and save pages fill the Vita's
  screen.
- **Faster loading** and settings that are remembered when the game is closed.

## Status

The game runs on a real Vita at 57–60 frames per second in most places. Every level and
hero, the menus, shop and upgrades, cut-scenes, music, sound and voices, saving and loading,
checkpoints, the extras and trophies work on it.

Known problems and gaps:

- **Slowdowns** during large explosions in a few levels (the prologue, Balin's Tomb,
  Amon Hen and one Helm's Deep level). The Vita's graphics chip is the limit there.
- **Heat haze** is off by default on the Vita (`haze` in `game.txt` turns it on). It caused
  crashes in the Vita3K emulator.
- **Reverb** is an approximation. The Xbox's own audio DSP program is not ported; the port
  uses its own reverberator, set from the game's numbers.
- **Small drawing differences**: see-through characters are drawn solid, held items don't
  shimmer, and the background crowds' ground tint is not finished.
- A few voice lines are silent because they are missing from the original disc's sound
  banks too.
- Only the USA releases are supported.

The detailed log is in [RECON.md](RECON.md), and every comparison with the original is
described in [docs/verification.md](docs/verification.md).

## Troubleshooting

The game writes a log to `ux0:data/lotr/game-log.txt` each time it runs (the run before is kept
as `game-log-previous.txt`). Most problems are named there.

| What you see | Usually means |
|---|---|
| The game closes at once, or the screen stays black | The shader compiler `ur0:data/libshacccg.suprx` is missing. Extract it with ShaRKF00D (see *On the Vita*). |
| The game stops at the start; the log says `no xbox/default.xbe` | The game data is not where the game looks. Check that `ux0:data/lotr/xbox/default.xbe` and `ux0:data/lotr/xbox/Worlds/` exist (step 3), and that `Default.xbe` has the SHA-256 above. |
| The screens show the Xbox pad's buttons, or the Xbox's loading pictures | The PS2 disc's files are missing from `ux0:data/lotr/` (`SLUS_205.78` and `UI/`). The game works without them. |
| No cut-scenes | The videos were not converted (`out/video`, step 1) or not copied to `ux0:data/lotr/video/`. |
| No trophies; the log says `trophies: off` | The NoTrpDrm plugin is not installed (reboot after adding it), or the game was built without the trophy pack (`tools/vita_trophies.py`, then build again). |
| The bubble has no picture, or the LiveArea is empty | The game was built without `tools/vita_livearea.py`. If it was once installed without them, delete the bubble and install the new `LOTR.vpk` fresh: installing over it does not add them. |
| Slow in big fights | Install CapUnlocker for the fourth core (see *On the Vita*). Large explosions are slow in a few levels even then (see *Status*). |

## Reporting a problem

Please open an issue on GitHub with:

- what happened and where: the level, the hero, and what you were doing;
- `ux0:data/lotr/game-log.txt`, and `game-log-previous.txt` if the game crashed;
- a photo or screenshot if something looks wrong;
- your firmware version, and whether CapUnlocker and NoTrpDrm are installed;
- after a crash, the newest `ux0:data/psp2core-*.psp2dmp` file, if there is one.

Never attach game files (levels, videos, `Default.xbe`, disc images): they belong to the
game's rights holders.

## How the port is checked against the original

Every ported function is compared with the original before it counts as done:

- **Test oracle**: [TooTawersRecomp](https://github.com/Gumpolas/TooTawersRecomp) turns the
  Xbox game's code into native PC code. The comparison tests (`tests/oracle/oracle.c`) are
  built into your own local build of it. They run the original function and the port's
  rewrite on the same memory, with thousands of random and real inputs from every level,
  and compare the results byte by byte. The recompiled game is used only on your PC for
  testing. None of it is in this repository or in the Vita build.
- **Pictures of the original**: `tools/original/run.sh` takes screenshots of the recompiled
  original at any point of any level. The port's screens are compared with them.
- **Play-through tests**: `tests/playthrough.c` plays levels automatically on the PC and on
  the Vita.

Every change pushed to GitHub is also built automatically, for the Vita and the PC, without any
game files (`.github/workflows/build.yml`).

All test data comes from your own disc files at run time. [docs/verification.md](docs/verification.md)
explains how to run the oracle.

## Project layout

| Folder | What |
|---|---|
| `src/game/` | The rewritten game, with no platform code. Comments like `/* 0x4b890 */` give the original function's Xbox address. |
| `src/platform/` | Drawing (OpenGL / vitaGL), sound mixing, files and input. `vita/` and `pc/` hold the platform-specific parts. |
| `src/app/` | The game program: start-up, main loop, options |
| `tools/formats/` | Python tools for the disc image and file formats |
| `tools/ghidra/`, `tools/xbox/` | Analysis scripts and name or address lists used during the rewrite |
| `tests/` | Comparison tests, viewers and the Vita test app |
| `docs/` | Notes on formats, the renderer, the script system and testing |

## Credits

This port stands on the work of many people. Thank you all.

**Reference and test oracle**
- **[TooTawersRecomp](https://github.com/Gumpolas/TooTawersRecomp)** by Gumpolas and The Two
  Towers Recompiled contributors (LGPL-2.1): a recompilation of the Xbox game. Used as a
  reference and as the test oracle that every ported function is compared with. None of its
  code is part of this port. The trophies' names and descriptions follow its achievements
  (MIT).

**The community's mods and packs**
- **The Two Towers: Definitive Mod** by [The128ReBits](https://github.com/The128ReBits) (MIT):
  the idea of the guest heroes and survival mode, and the bone tables that let guests move
  like Aragorn (`src/platform/guest_maps.inc`).
- **HD Texture Remaster** (the GameCube high-resolution texture pack) by The128ReBits: the
  sharper textures. You need your own copy; `tools/hd_pack.py` matches its pictures to the
  game's textures.
- **The translations** (38 languages) and their letters' pictures from TooTawersRecomp's community,
  made with The128ReBits' language tools (MIT). `tools/lang_files.py` builds them from a copy
  of TooTawersRecomp. See [docs/third-party.md](docs/third-party.md).
- **[Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN)** by Xintao Wang et al.: upscales the
  textures the HD pack has no picture for (`tools/hd_textures.py`).

**Vita homebrew**
- **[VitaSDK](https://vitasdk.org/)** by the VitaSDK team: the compilers and libraries for the
  Vita.
- **[vitaGL](https://github.com/Rinnegatamante/vitaGL)** by Rinnegatamante: OpenGL on the Vita
  (with its vitaShaRK and math-neon parts).
- **[CapUnlocker](https://gamebrew.org/wiki/CapUnlocker_Vita)** by GrapheneCt (MIT): lets the
  game use the Vita's fourth CPU core.
- **[NoTrpDrm](https://github.com/Rinnegatamante/NoTrpDrm)** by Rinnegatamante: makes the
  trophies work for a homebrew game.
- **Vita TRP Builder** by withLogic: `tools/vita_trophies.py` writes the trophy pack in the
  same format.
- **[ShaRKF00D](https://github.com/Rinnegatamante/ShaRKF00D)** by Rinnegatamante: extracts the
  shader compiler vitaGL needs from your own Vita.
- **[VitaShell](https://github.com/TheOfficialFloW/VitaShell)** by TheFloW, and HENkaku /
  Ensō: installing and running homebrew.
- **[Vita3K](https://vita3k.org/)**: the Vita emulator used for testing on the PC.

**The game's own engine and tools used to study it**
- **[Lua 4.0](https://www.lua.org/)**, Copyright © 1994–2000 TeCGraf, PUC-Rio (MIT-style
  licence). The game's script interpreter is a modified Lua 4.0. The port's version in
  `src/game/script/` was rewritten from the game and follows Lua 4.0's structure.
- **[Ghidra](https://ghidra-sre.org/)** and
  **[ghidra-emotionengine-reloaded](https://github.com/chaoticgd/ghidra-emotionengine-reloaded)**:
  used to study the original executables.
- **[FFmpeg](https://ffmpeg.org/)**: converts the game's videos for the Vita
  (`tools/formats/video.py`).
- **[MSYS2](https://www.msys2.org/)**, **[CMake](https://cmake.org/)**, **Python** with
  **NumPy** and **Pillow**: the build and the tools.

## Licence

The project's own code is released under the **MIT licence** (see [LICENSE](LICENSE)).
Parts that come from others keep their own licences ([docs/third-party.md](docs/third-party.md)). The licence covers only the code in this repository. It gives no rights to the game,
its data or its trademarks.

## Disclaimer

This is a fan project made for preservation and study. It is not affiliated with, endorsed
by or sponsored by Electronic Arts, Stormfront Studios, Middle-earth Enterprises, New Line
Cinema, Warner Bros., Microsoft or Sony. All trademarks belong to their owners. No game
data, original code or copyrighted assets are distributed here; you must supply your own
legally owned copy of the game.
