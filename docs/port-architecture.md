# Port architecture

```
src/game/          game core, portable C11, no OS calls (only src/platform/platform.h)
  bundle.c         .BF? bundles (ClMissionLoader)
  vm.c / vm.h      "game memory": a byte array addressed with 32-bit game addresses
  script/          Stormfront's Lua 4.0 VM (lvm, ldo, ltable, lobject, lapi)
  world/           objects, registry, message queue, script objects + ClScriptVM
src/platform/      platform.h + pc/ (plat_pc.c, plat_sdl.c) + vita/ (plat_vita.c, plat_vita_gl.c)
                   + gfx_gl.c: the one GL drawing path for both (docs/renderer.md)
tests/             headless checks (bundle_check, script_check, world_check), gl_demo (PC window),
                   vita/vita_test.c (LOTRTest.vpk, docs/vita-testing.md)
tests/oracle/      oracle tests, compiled into the user's TooTawersRecomp build
```

## Memory model

- **Game memory** (`vm.h`, 32-bit addresses, original byte layouts) holds what the game uses
  *in place* from the disc: the Lua heap snapshot of a level (lua_State, tables, strings,
  Protos) and the VM's nil object. The VM ports operate on it directly, so the oracle can
  compare raw bytes with the original. Size: 4 MB is enough (largest snapshot ~1.1 MB).
- **Engine objects are native C structs** (`world/object.h`): the PS2 (CodeWarrior) and Xbox
  (MSVC) builds lay C++ objects out differently (vtable at +0x0c vs +0x00, CObj base at +0
  vs +0x10), so no single "original layout" exists. Fields are named and each comments
  its PS2 / Xbox offset. Scripts never hold object pointers (they use names), so the two
  worlds only meet through names and messages.
- Oracle tests on objects build Xbox-layout copies of the fields a function reads in guest
  memory (e.g. the name pointer at +0x18, CMsg fields) and compare results field by field.

## Rules (as in an earlier port)

- Behaviour follows the original; code is rewritten for readability. Each module names the
  original functions it replaces (PS2 / Xbox addresses).
- Quirks are kept and documented, never fixed silently (docs/lua-vm.md, docs/script-system.md).
- Every ported function is verified against the original (docs/verification.md) or, where no
  byte twin exists, by headless checks over all game data.

## Floating point

The three machines round differently: the PS2's FPU and VU0 round toward zero and have no
denormals / infinities; the Xbox's x87 computes in extended precision; the PC and the Vita
use IEEE single precision with round-to-nearest. The port computes in IEEE single
precision (what the Vita does). Verification rule:

- integers, flags, states, counters and control flow must match the original exactly;
- where a float result can differ only by the machines' rounding, the oracle checks the
  difference precisely (e.g. recomputes the x87 extended-precision result and requires the
  original to equal it), or - for float-heavy code (matrices, motion, physics) - compares
  within a stated tolerance of a few ulps relative to the magnitude.

Trigonometry: the PS2 build uses its own polynomial approximations `SfSinf` / `SfCosf`
(0x1077c0 / 0x107660: range reduction by 2*pi, odd polynomial with coefficients at
0x3664f4-0x3664fc); the Xbox build uses the x87 `fsin` / `fcos` / `fsincos` instructions
(116 sites in 58 functions). The port uses the standard `sinf` / `cosf` (accurate, like the
Xbox): the difference to the PS2's approximation is far below anything visible, and it keeps
the oracle comparisons tight.

## Sound output (`src/platform/sound_mix.c`, 2026-11-27)

The platform side of the game's sound calls (`platform.h`: `plat_sfx_*` for the 48 effect
voices, `plat_stream_*` for music and ambience, as the sound session's game code calls them).
The same code on the PC and the Vita; everything is mixed into 48 kHz stereo 16-bit.

- `plat_sound_level("<level>")` stops all sound and loads the level's Xbox banks from
  `xbox/SOUND/` under the data root: `WB_<level>.xwb` (effects, decoded whole to PCM at load),
  `S_WB_<level>.xwb` (streams, read from the file in 64-block pieces while they play) and
  `S_SB_<level>.xsb` (the streams' names, upper case without spaces, e.g. `20Y1ALT1_AMBIENT_L`,
  which recording each is and whether it starts again at its end). 12 streams can play at once.
  A name the bank does not have plays nothing and says nothing, as on the Xbox. Formats: `docs/formats.md` section 4. **The game code has to call
  it when a level loads**, before any `plat_sfx_play` / `plat_stream_play`.
- Levels are 1/100 dB per speaker (front-left, front-right, rear-left, rear-right) and the echo's share; stereo uses
  the first two and the echo's (-10000 or less = silent). Pitch is in octaves (linear-interpolated
  resampling from the wave's own rate).
- The Vita opens one `sceAudioOut` port (BGM, 1024 frames, 48 kHz stereo) and mixes in its own
  thread `lotr_audio`, started by the first `plat_sound_level`; a light-weight mutex guards
  the voices. On the PC the window programs (`plat_sdl.c`) open an SDL audio device that pulls
  from `snd_mix()` - not with `LOTR_HIDDEN_WINDOW=1` or `LOTR_NO_SOUND=1`, so automated runs
  stay silent (`SDL_AUDIODRIVER=disk` + `SDL_DISKAUDIOFILE` writes the output to a file
  instead, also hidden: how it was checked). `world_view <level.bfa> --sound <disc> 20YARD1
  --stream 20Y1ALT1_L` plays a level's music while it draws.
- The output, per block of 128 frames (2.7 ms): voices, streams and a video's sound are added up under the lock; then,
  without it, the echo (`sound_echo.h`, set by `plat_sound_echo` from the game's SetDfx) and the limiter. Every voice is
  6 dB down as on the Xbox; a sum that still would not fit in 16 bits is turned down smoothly, starting 2.7 ms before
  (the output is that much later). `snd_stats()`: samples over the limit before, clipped after (none), the limiter's
  lowest gain, the time mixing took; the game program logs the last two every 10 s.
- Cost, mixing one second of sound on the PC (% of one core; 16ROHAN1's effects, 4 streams, the echo on): new 0.65 / 1.15 / 1.6 /
  2.0 with 0 / 12 / 24 / 48 voices; a voice about 0.03 (was 0.04), the echo 0.05, a stream 0.15 (reading and decoding). In
  play 0.2 - 0.8, as before. On the real Vita 2.5 to 11 % of core 2 (docs/vita-testing.md).
- The streams' files: on the Vita a thread of its own (`lotr_sound_files`, core 2) reads and decodes them, without the
  mixer's lock; the PC does it before each block. `files_lock` keeps a stream's file open meanwhile.
- `plat_sound_mute(1)` writes silence but still measures the loudest sample (`snd_peak()`):
  automatic runs (Vita3K, tests) make no noise.
- Check on the PC without a sound device: `sound_view <disc> <level> out.wav [--sfx w t]
  [--stream name t] [--dump w out.wav]` mixes to a WAV file. Decoded effect waves are the same
  as `tools/formats/sound.py` (01WEAT1 waves 33 and 66: no sample different); a resampled
  stream is within 1 step of it.
- The Vita test plays the courtyard's music and ambience (`20Y1ALT1_L`,
  `20Y1ALT1_AMBIENT_L`, at -6 dB) and an effect every second during part 7 (the rain); the
  log's `SOUND:` and `sound:` lines say what was loaded and whether it played.

## Videos (`src/platform/vita/movie_vita.c`, 2026-11-27)

The cut-scenes play from the MP4s that `tools/formats/video.py` made of the Xbox Bink files
(`video/<name>.mp4` under the data root, e.g. `video/wea1_2.mp4`); `platform.h`
`plat_movie_open / _update / _texture / _time_ms / _close`, one video at a time.

- Vita: the system's player `sceAvPlayer` (module `SCE_SYSMODULE_AVPLAYER`, hardware H.264 and
  AAC). Each picture stays in the decoder's GPU-mapped memory; one of 4 GL textures (made once,
  kept for the run) is pointed at it with `sceGxmTextureInitLinear` in the GPU's two-plane YUV
  4:2:0 format, which converts to RGB itself: nothing is copied. On close the textures get
  their own memory back; the decoder's picture memory is freed at the next open (no
  `glFinish`). The sound (48 kHz stereo) goes into the mixer's feed (`snd_feed_push`,
  `sound_mix.c`), so it plays through the same output as the game's sounds.
- The player's own allocations come from one 16 MB piece of the heap taken at open and given
  back at close (first-fit, under a mutex: its threads call in). Handing each of them to
  `memalign` / `free` made Vita3K go down at the next level load, every time; the module alone
  did not. The Weathertop clip took 3.9 MB at most.
- PC: no decoder in the build yet (`pc/movie_pc.c`: open returns -1).
- The Vita test plays `video/wea1_2.mp4` (to its end or X): first when run by hand, last (after
  the level tour, 300 frames, muted) in automatic runs. Vita3K shows 30 pictures a second of
  640 x 480 with the right colours and the sound reaches the mixer. **Vita3K only:** with the
  video first, the level tour after it went down in every run (5 runs, at levels 2-12). Vita3K
  gives the decoder's working memory a made-up address
  (`sceCodecEngineAllocMemoryFromUnmapMemBlock`: "fake vaddr" in its log), which a real Vita
  does not; hence the video last in automatic runs. To be checked on a real Vita.
