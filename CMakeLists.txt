cmake_minimum_required(VERSION 3.16)

# LOTR_PLATFORM: pc (Windows/Linux, SDL2 + OpenGL) or vita (VitaSDK + vitaGL, docs/vita-testing.md)
set(LOTR_PLATFORM "pc" CACHE STRING "Target platform: pc or vita")
if(LOTR_PLATFORM STREQUAL "vita" AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(NOT DEFINED ENV{VITASDK})
    set(ENV{VITASDK} "C:/vitasdk")
  endif()
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "VitaSDK toolchain")
endif()
project(lotr_vita C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()
if(MINGW)
  add_compile_definitions(__USE_MINGW_ANSI_STDIO=1)
endif()

# ---- game core: platform independent, no OS calls --------------------------------------
add_library(lotr_core STATIC
  src/game/bundle.c
  src/game/vm.c
  src/game/level.c
  src/game/script/ltable.c
  src/game/script/lobject.c
  src/game/script/ldo.c
  src/game/script/lvm.c
  src/game/script/lapi.c
  src/game/world/objects.c
  src/game/world/sectors.c
  src/game/world/weather.c
  src/game/world/decals.c
  src/game/world/gradual_burn.c
  src/game/world/proj_stick.c
  src/game/world/look_bindings.c
  src/game/world/level_heap.c
  src/game/world/actor_create.c
  src/game/world/triggerobj.c
  src/game/world/levelobjs.c
  src/game/world/crowds.c
  src/game/world/message.c
  src/game/world/scriptobj.c
  src/game/world/machine.c
  src/game/world/events.c
  src/game/world/brain.c
  src/game/anim/keys.c
  src/game/anim/pose.c
  src/game/anim/figure.c
  src/game/anim/boxes.c
  src/game/anim/lip.c
  src/game/anim/head.c
  src/game/anim/bones.c
  src/game/anim/triggers.c
  src/game/anim/controller.c
  src/game/anim/animstate.c
  src/game/anim/animobj.c
  src/game/world/machine_eval.c
  src/game/world/controller.c
  src/game/world/service.c
  src/game/world/target.c
  src/game/world/ai_services.c
  src/game/world/coll_services.c
  src/game/world/damage_services.c
  src/game/world/fx_services.c
  src/game/world/game_links.c
  src/game/world/linked.c
  src/game/world/weapon_services.c
  src/game/world/blast.c
  src/game/world/pickup.c
  src/game/world/encounter.c
  src/game/world/projectile.c
  src/game/world/bodies.c
  src/game/world/prop.c
  src/game/world/prop_bindings.c
  src/game/world/triggers.c
  src/game/world/boulders.c
  src/game/world/flocks.c
  src/game/world/item_bindings.c
  src/game/world/svc_bindings.c
  src/game/world/actor_bindings.c
  src/game/world/actor_bindings_combat.c
  src/game/world/actor_bindings_brain.c
  src/game/world/actor_bindings_anim.c
  src/game/world/actor_bindings_bosses.c
  src/game/world/spawner_bindings.c
  src/game/world/gamedb.c
  src/game/world/gamedata.c
  src/game/world/heroes.c
  src/game/world/progression.c
  src/game/world/pathmap.c
  src/game/world/collision.c
  src/game/world/collobj.c
  src/game/world/scene.c
  src/game/world/gameobj.c
  src/game/world/actor.c
  src/game/world/spawner.c
  src/game/world/siege_ladder.c
  src/game/world/transform.c
  src/game/camera/shake.c
  src/game/camera/module.c
  src/game/camera/solvers.c
  src/game/camera/gamecamera.c
  src/game/camera/player.c
  src/game/camera/follow.c
  src/game/camera/views.c
  src/game/camera/locks.c
  src/game/camera/path.c
  src/game/camera/special.c
  src/game/camera/cameraobj.c
  src/game/world/collision.c
  src/game/world/collobj.c
  src/game/world/pathmap.c
  src/game/world/scene.c
  src/game/world/sound.c
  src/game/world/music.c
  src/game/world/sound_bindings.c
  src/game/fx/trails.c
  src/game/fx/pfx_machine.c
  src/game/fx/pfx_funcs.c
  src/game/fx/pfx_manager.c
  src/game/fx/pfx_level.c
  src/game/fx/pfx_draw.c
  src/game/player/player.c
  src/game/player/second.c
  src/game/player/coop.c
  src/game/player/versus.c
  src/game/player/input.c
  src/game/player/combat.c
  src/game/player/weapon.c
  src/game/player/player_bindings.c
  src/game/frontend/fe_common.c
  src/game/frontend/fe_mainmenu.c
  src/game/frontend/fe_levelselect.c
  src/game/frontend/fe_buy.c
  src/game/frontend/fe_options.c
  src/game/frontend/fe_saveload.c
  src/game/frontend/fe_startup.c
  src/game/frontend/fe_results.c
  src/game/frontend/fe_extras.c
  src/game/frontend/fe_viewer.c
  src/game/survival.c
  src/game/frontend/fe_pause.c
  src/game/frontend/fe_level.c
  src/game/frontend/cheats.c
  src/game/bard/interp.c
  src/game/bard/data.c
  src/game/bard/bard.c
  src/game/bard/film.c
  src/game/bard/bard_game.c
  src/game/hud/hud.c
  src/game/hud/hud_elements.c
  src/game/hud/hud_bindings.c
)
target_include_directories(lotr_core PUBLIC src/game src/platform)
if(NOT MSVC)
  # the originals are MIPS / x86 code: signed overflow wraps
  target_compile_options(lotr_core PRIVATE -fwrapv)
  # the particle code mirrors the Xbox's float rounding: no fused multiply-adds
  set_source_files_properties(src/game/fx/pfx_machine.c src/game/fx/pfx_funcs.c src/game/fx/pfx_manager.c src/game/fx/pfx_draw.c PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
  target_link_libraries(lotr_core PUBLIC m)
endif()

# ---- platform backend -------------------------------------------------------------------
# LOTR_GUARD_HEAP (PC, Windows, debugging only): every malloc / free of the port's code on its own
# pages, freed pages never reused, so a use after free or an overrun faults where it happens
# (tests/guard_heap.c). Slow and memory hungry; build it in its own folder (build/pc-guard).
option(LOTR_GUARD_HEAP "PC debug: guarded heap (tests/guard_heap.c)" OFF)
if(LOTR_PLATFORM STREQUAL "pc")
  add_library(lotr_platform STATIC src/platform/pc/plat_pc.c src/platform/pc/movie_pc.c src/platform/sound_mix.c)
  if(LOTR_GUARD_HEAP AND WIN32)
    target_sources(lotr_platform PRIVATE tests/guard_heap.c)
    target_link_options(lotr_platform INTERFACE -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free)
  endif()
  target_compile_definitions(lotr_platform PRIVATE LOTR_HAVE_SOUND_MIX)   # plat_pc.c's silent sound stand-ins off
  target_include_directories(lotr_platform PUBLIC src/platform)
  # SDL2 window + OpenGL 1.x context, and the shared GL drawing path (gfx_gl.c)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SDL2 REQUIRED sdl2)
  find_package(OpenGL REQUIRED)
  add_library(lotr_platform_gl STATIC src/platform/pc/plat_sdl.c src/platform/gfx_gl.c
    src/platform/xbox_texture.c src/platform/xbox_world.c src/platform/world_gl.c src/platform/gl_api.c
    src/platform/xbox_props.c src/platform/props_gl.c src/platform/xbox_chars.c src/platform/char_follow.c src/platform/chars_gl.c
    src/platform/weather.c src/platform/weather_gl.c src/platform/xbox_pfx.c src/platform/pfx.c
    src/platform/pfx_gl.c src/platform/jobs.c src/platform/shadow_gl.c src/platform/label_gl.c src/platform/pfxdraw_gl.c src/platform/pfxdraw_load.c src/platform/screen2d_gl.c src/platform/play2d_gl.c src/platform/level_state_gl.c src/platform/hud_gl.c src/platform/glow_gl.c src/platform/ground_light.c src/platform/haze_gl.c src/platform/trail_gl.c src/platform/ps2_texture.c src/platform/blur_gl.c src/platform/fe_gl.c src/platform/fe3d_gl.c src/platform/cast_gl.c src/platform/guest_gl.c src/platform/guest_shop.c src/platform/guest_moves.c src/platform/lang.c src/platform/hd_textures.c src/platform/viewer_gl.c src/platform/game_tables.c)
  target_include_directories(lotr_platform_gl PUBLIC src/platform PRIVATE ${SDL2_INCLUDE_DIRS})
  # pfxdraw_gl.c draws the game's particles (src/game/fx): the game code's headers and library
  set_source_files_properties(src/platform/pfxdraw_gl.c src/platform/fe_gl.c src/platform/play2d_gl.c src/platform/level_state_gl.c src/platform/trail_gl.c PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/src/game)
  target_link_libraries(lotr_platform_gl PUBLIC lotr_core)
  # SDL2 itself only: not pkg-config's -mwindows / SDL2main, so the programs keep their
  # console and their own main()
  target_link_directories(lotr_platform_gl PUBLIC ${SDL2_LIBRARY_DIRS})
  target_link_libraries(lotr_platform_gl PUBLIC lotr_platform SDL2 OpenGL::GL)
elseif(LOTR_PLATFORM STREQUAL "vita")
  include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
  add_compile_options(-mcpu=cortex-a9 -mfpu=neon)
  # a vitaGL of your own in place of the SDK's (tools/vita/build_vitagl.sh makes one: lib/libvitaGL.a + include/vitaGL.h)
  # the build for the public download: no log file or console lines, and game.txt takes the players' words only
  option(LOTR_RELEASE "Vita: no logging, no test words in game.txt" OFF)
  if(LOTR_RELEASE)
    add_compile_definitions(LOTR_RELEASE)
  endif()
  set(LOTR_VITAGL_LIB vitaGL)
  set(LOTR_VITAGL "" CACHE PATH "folder of a vitaGL library to use in place of the SDK's")
  if(LOTR_VITAGL)
    include_directories(BEFORE ${LOTR_VITAGL}/include)
    set(LOTR_VITAGL_LIB ${LOTR_VITAGL}/lib/libvitaGL.a)   # (the file itself: a -L of the linker flags cannot come before it)
    message(STATUS "vitaGL from ${LOTR_VITAGL}")
  endif()
  set_source_files_properties(src/game/fx/pfx_draw.c src/game/fx/pfx_funcs.c src/game/fx/pfx_machine.c PROPERTIES COMPILE_OPTIONS -fsingle-precision-constant)   # (see x87 in it)
  add_library(lotr_platform STATIC src/platform/vita/plat_vita.c src/platform/vita/trophy_vita.c src/platform/sound_mix.c)
  target_link_libraries(lotr_platform PUBLIC SceAudio_stub SceNpTrophy_stub_weak SceSysmodule_stub)   # (+ the trophies: weak, the module is loaded when asked)   # the sound output (sound_mix.c)
  target_include_directories(lotr_platform PUBLIC src/platform src/platform/vita)
  # vitaGL (+ what it needs) and the shared GL drawing path
  add_library(lotr_platform_gl STATIC src/platform/vita/plat_vita_gl.c src/platform/vita/movie_vita.c src/platform/gfx_gl.c
    src/platform/xbox_texture.c src/platform/xbox_world.c src/platform/world_gl.c src/platform/gl_api.c
    src/platform/xbox_props.c src/platform/props_gl.c src/platform/xbox_chars.c src/platform/char_follow.c src/platform/chars_gl.c
    src/platform/weather.c src/platform/weather_gl.c src/platform/xbox_pfx.c src/platform/pfx.c
    src/platform/pfx_gl.c src/platform/jobs.c src/platform/shadow_gl.c src/platform/label_gl.c src/platform/pfxdraw_gl.c src/platform/pfxdraw_load.c src/platform/screen2d_gl.c src/platform/play2d_gl.c src/platform/level_state_gl.c src/platform/hud_gl.c src/platform/glow_gl.c src/platform/ground_light.c src/platform/haze_gl.c src/platform/trail_gl.c src/platform/ps2_texture.c src/platform/blur_gl.c src/platform/fe_gl.c src/platform/fe3d_gl.c src/platform/cast_gl.c src/platform/guest_gl.c src/platform/guest_shop.c src/platform/guest_moves.c src/platform/lang.c src/platform/hd_textures.c src/platform/viewer_gl.c src/platform/game_tables.c)
  target_include_directories(lotr_platform_gl PUBLIC src/platform src/platform/vita)
  # pfxdraw_gl.c draws the game's particles (src/game/fx): the game code's headers and library
  set_source_files_properties(src/platform/pfxdraw_gl.c src/platform/fe_gl.c src/platform/play2d_gl.c src/platform/level_state_gl.c src/platform/trail_gl.c PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/src/game)
  target_link_libraries(lotr_platform_gl PUBLIC lotr_core)
  target_link_options(lotr_platform_gl PUBLIC "-Wl,--wrap=shark_compile_shader_extended")   # (plat_vita_gl.c)
  target_link_libraries(lotr_platform_gl PUBLIC lotr_platform
    ${LOTR_VITAGL_LIB} vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub SceKernelDmacMgr_stub
    SceGxm_stub SceDisplay_stub SceCtrl_stub ScePower_stub SceSysmem_stub SceIofilemgr_stub
    SceProcessmgr_stub SceLibKernel_stub SceAppMgr_stub SceAppUtil_stub SceCommonDialog_stub
    SceAvPlayer_stub SceSysmodule_stub SceTouch_stub SceHid_stub SceMotion_stub stdc++ pthread m)
else()
  message(FATAL_ERROR "Unknown LOTR_PLATFORM '${LOTR_PLATFORM}'")
endif()
target_link_libraries(lotr_core PUBLIC lotr_platform)

# ---- headless tests ---------------------------------------------------------------------
if(LOTR_PLATFORM STREQUAL "pc")
enable_testing()
add_executable(bundle_check tests/bundle_check.c)
target_link_libraries(bundle_check PRIVATE lotr_core)
add_executable(script_check tests/script_check.c)
target_link_libraries(script_check PRIVATE lotr_core)
add_executable(world_check tests/world_check.c)
target_link_libraries(world_check PRIVATE lotr_core)
# the platform sound output (sound_mix.c) mixed to a WAV file: no sound device, no noise
add_executable(sound_view tests/sound_view.c)
target_link_libraries(sound_view PRIVATE lotr_platform m)
add_executable(services_check tests/services_check.c)
target_link_libraries(services_check PRIVATE lotr_core)
add_executable(music_check tests/music_check.c)
target_link_libraries(music_check PRIVATE lotr_core)
# the mixer's echo against the numbers of the game's presets (a self-check: the Xbox's effect processor is not ported)
add_executable(echo_check tests/echo_check.c)
target_include_directories(echo_check PRIVATE src/platform)
target_link_libraries(echo_check PRIVATE lotr_core)
add_executable(save_check tests/save_check.c)
target_link_libraries(save_check PRIVATE lotr_core)
add_executable(heroes_check tests/heroes_check.c)
target_link_libraries(heroes_check PRIVATE lotr_core)
add_executable(pfx_level_check tests/pfx_level_check.c)
target_link_libraries(pfx_level_check PRIVATE lotr_core)
add_executable(frontend_check tests/frontend_check.c)
target_link_libraries(frontend_check PRIVATE lotr_core)
add_executable(level_cycle tests/level_cycle.c)
target_link_libraries(level_cycle PRIVATE lotr_core psapi)
add_executable(playthrough tests/playthrough.c src/platform/xbox_chars.c src/platform/char_follow.c)
target_include_directories(playthrough PRIVATE src/platform)
target_link_libraries(playthrough PRIVATE lotr_core)
add_executable(level_run tests/level_run.c)
target_link_libraries(level_run PRIVATE lotr_core)
# tex_check <xbox disc root>: the C Xbox texture decoder over every bundle (compare with
# the formats session's tools/formats/textures.py)
add_executable(tex_check tests/tex_check.c src/platform/xbox_texture.c)
target_include_directories(tex_check PRIVATE src/platform)
# world_geom_check <xbox disc root>: the C reader of the Xbox level geometry over every level
# (compare with the formats session's tools/formats/world.py)
add_executable(world_geom_check tests/world_geom_check.c src/platform/xbox_world.c src/platform/xbox_texture.c)
target_include_directories(world_geom_check PRIVATE src/platform)
# props_check <xbox disc root>: the C reader of the Xbox props / placed scenery (compare with
# the formats session's tools/formats/props.py)
add_executable(props_check tests/props_check.c src/platform/xbox_props.c src/platform/xbox_texture.c)
target_include_directories(props_check PRIVATE src/platform)
# chars_check <xbox disc root> [--poses]: the C reader of the Xbox characters / animations
# (compare with the formats session's tools/formats/chars.py, anims.py)
add_executable(chars_check tests/chars_check.c src/platform/xbox_chars.c)
target_include_directories(chars_check PRIVATE src/platform)
# pfx_check <xbox bundle> ...: the particle reader against tools/formats/pfx.py (compare with
# tools/xbox/pfx_lines.py on pfx.py's JSON)
add_executable(pfx_check tests/pfx_check.c src/platform/xbox_pfx.c src/platform/xbox_texture.c)
target_include_directories(pfx_check PRIVATE src/platform)
# weather_check <xbox bundle> <out dir> [--particles] [--seconds s]: the rain / snow simulation
# against tools/formats/rainfx.py (same printed lines and OBJ files)
add_executable(weather_check tests/weather_check.c src/platform/weather.c src/platform/xbox_world.c
    src/platform/xbox_texture.c)
target_include_directories(weather_check PRIVATE src/platform)
if(NOT MSVC)
  target_link_libraries(weather_check PRIVATE m)
endif()
# wind_lens_check > c.txt: the wind and the lens drops against cloth.py Wind / lensdrops.py Lens
# (docs/world-rendering.md has the Python side)
add_executable(wind_lens_check tests/wind_lens_check.c src/platform/weather.c)
target_include_directories(wind_lens_check PRIVATE src/platform)
if(NOT MSVC)
  target_link_libraries(wind_lens_check PRIVATE m)
endif()
if(NOT MSVC)
  target_link_libraries(chars_check PRIVATE m)
endif()
endif()

# ---- GL window tests --------------------------------------------------------------------
if(LOTR_PLATFORM STREQUAL "pc")
  # gl_demo [--selftest | --frames N]: the GL test picture in an SDL2 window
  add_executable(gl_demo tests/gl_demo.c tests/gl_scene.c)
  target_link_libraries(gl_demo PRIVATE lotr_platform_gl m)
  # the translated Xbox shaders, made from the user's Default.xbe into <build>/shaders/xbox
  include(tools/xbox/shaders.cmake)
  # ps_check <build>/shaders/xbox <build>/shaders/xbox/xbox_ps_expect.txt: the translated Xbox pixel
  # shaders compile and compute what tools/xbox/pixel_shaders.py's evaluator expects
  add_executable(ps_check tests/ps_check.c)
  add_dependencies(ps_check xbox_shaders)
  target_include_directories(ps_check PRIVATE ${SDL2_INCLUDE_DIRS})
  target_link_libraries(ps_check PRIVATE lotr_platform_gl m)
  # tex_view <bundle> [--check | --shot f.bmp]: Xbox textures on the GPU (gallery / read-back check)
  add_executable(tex_view tests/tex_view.c tests/tex_gallery.c)
  target_link_libraries(tex_view PRIVATE lotr_platform_gl m)
  # world_view <xbox bundle> [--cam x y z yaw pitch] [--shot f.bmp] [--frames n]: fly through a level
  add_executable(world_view tests/world_view.c tests/full_scene.c)
  target_include_directories(world_view PRIVATE src/game)
  target_link_libraries(world_view PRIVATE lotr_platform_gl lotr_core m)
  # fe_view <xbox disc> [--shot f.bmp] [--frames n] [--press f:btn ...]: the front end's screens drawn
  add_executable(fe_view tests/fe_view.c)
  target_include_directories(fe_view PRIVATE src/game)
  target_link_libraries(fe_view PRIVATE lotr_platform_gl m)
  # pfx_view <xbox bundle> [--effect id] [--time s] [--shot f.bmp] [--frames n] [--counts]: particle effects
  add_executable(pfx_view tests/pfx_view.c)
  target_link_libraries(pfx_view PRIVATE lotr_platform_gl m)
  # pfx_game_view <xbox bundle> [--effect id] [--time s] [--shot f.bmp] [--frames n]: the game's own
  # particle code (src/game/fx) drawn by pfxdraw_gl.c
  add_executable(pfx_game_view tests/pfx_game_view.c)
  target_link_libraries(pfx_game_view PRIVATE lotr_platform_gl m)
  # render_cycle <Worlds folder> [frames] [rounds]: part 8 of the Vita test on the PC with guard
  # bytes around every heap block (memory written past a block's end is reported)
  add_executable(render_cycle tests/render_cycle.c)
  target_link_libraries(render_cycle PRIVATE lotr_platform_gl m
    -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--wrap=calloc -Wl,--wrap=realloc)
  # char_view <xbox bundle> [--anim k] [--time s] [--shot f.bmp] [--frames n]: animated characters
  add_executable(char_view tests/char_view.c)
  target_link_libraries(char_view PRIVATE lotr_platform_gl m)
  # vs_check <build>/shaders/xbox <build>/shaders/xbox/xbox_vs_expect.txt: the same for the vertex shaders
  add_executable(vs_check tests/vs_check.c)
  add_dependencies(vs_check xbox_shaders)
  target_include_directories(vs_check PRIVATE ${SDL2_INCLUDE_DIRS})
  target_link_libraries(vs_check PRIVATE lotr_platform_gl m)
  if(MINGW)
    target_link_options(gl_demo PRIVATE -static-libgcc)
    find_file(SDL2_DLL SDL2.dll HINTS ${SDL2_PREFIX}/bin)
    if(SDL2_DLL)   # runnable without MSYS2 on PATH
      add_custom_command(TARGET gl_demo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL2_DLL} $<TARGET_FILE_DIR:gl_demo>)
    endif()
  endif()
endif()

# ---- the game program: PC build/pc/lotr.exe, Vita build/vita/LOTR.vpk (title id LOTR00002) ----
set(LOTR_GAME_SOURCES src/app/main.c src/app/level_view.c src/app/autoplay.c src/app/pacer.c src/app/trophies.c src/app/hero_voice.c)
if(LOTR_PLATFORM STREQUAL "pc")
  add_executable(lotr ${LOTR_GAME_SOURCES})
  target_include_directories(lotr PRIVATE src/app src/game)
  target_link_libraries(lotr PRIVATE lotr_platform_gl lotr_core m)
  if(MINGW)
    target_link_options(lotr PRIVATE -static-libgcc)
    find_file(SDL2_DLL SDL2.dll HINTS ${SDL2_PREFIX}/bin)
    if(SDL2_DLL)
      add_custom_command(TARGET lotr POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${SDL2_DLL} $<TARGET_FILE_DIR:lotr>)
    endif()
  endif()
elseif(LOTR_PLATFORM STREQUAL "vita")
  add_executable(lotr_game ${LOTR_GAME_SOURCES})
  target_include_directories(lotr_game PRIVATE src/app src/game)
  target_link_libraries(lotr_game PRIVATE lotr_core lotr_platform_gl)
  # at least 8 KB between code and data, or vita-elf-create can crash (tools/vita/text_gap.ld)
  target_link_options(lotr_game PRIVATE "-Wl,-T,${CMAKE_SOURCE_DIR}/tools/vita/text_gap.ld")
  vita_create_self(lotr.self lotr_game UNSAFE)   # UNSAFE: scePowerSetArmClockFrequency
  # the bubble and LiveArea: made from the user's discs by tools/vita_livearea.py into build/vita/sce_sys (never in git); without them the Vita's own
  set(LOTR_SCE ${CMAKE_BINARY_DIR}/sce_sys)
  set(LOTR_SCE_FILES)
  # (+ the trophy pack, tools/vita_trophies.py: taken with the NoTrpDrm plugin)
  foreach(f icon0.png livearea/contents/bg.png livearea/contents/startup.png livearea/contents/template.xml trophy/NPWR97462_00/TROPHY.TRP)
    if(EXISTS ${LOTR_SCE}/${f})
      list(APPEND LOTR_SCE_FILES FILE ${LOTR_SCE}/${f} sce_sys/${f})
    endif()
  endforeach()
  # (+ the manual's pages, tools/vita_manual.py: the LiveArea's Manual button)
  file(GLOB LOTR_MANUAL RELATIVE ${LOTR_SCE} CONFIGURE_DEPENDS ${LOTR_SCE}/manual/*.png)
  foreach(f ${LOTR_MANUAL})
    list(APPEND LOTR_SCE_FILES FILE ${LOTR_SCE}/${f} sce_sys/${f})
  endforeach()
  vita_create_vpk(LOTR.vpk LOTR00002 lotr.self VERSION 01.00 NAME "The Towers Rebuilt" ${LOTR_SCE_FILES})
endif()

# ---- Vita test app: build/vita/LOTRTest.vpk (title id LOTR00001) -------------------------
if(LOTR_PLATFORM STREQUAL "vita")
  set(DEBUGSCREEN_DIR $ENV{VITASDK}/share/gcc-arm-vita-eabi/samples/common)
  add_executable(lotr_test tests/vita/vita_test.c tests/gl_scene.c tests/tex_gallery.c tests/full_scene.c tests/playthrough.c ${DEBUGSCREEN_DIR}/debugScreen.c)
  set_source_files_properties(tests/playthrough.c PROPERTIES COMPILE_DEFINITIONS PLAYTHROUGH_NO_MAIN)
  target_include_directories(lotr_test PRIVATE tests ${DEBUGSCREEN_DIR})
  set_source_files_properties(${DEBUGSCREEN_DIR}/debugScreen.c PROPERTIES COMPILE_OPTIONS "-w")
  target_link_libraries(lotr_test PRIVATE lotr_core lotr_platform_gl)
  target_link_options(lotr_test PRIVATE "-Wl,-T,${CMAKE_SOURCE_DIR}/tools/vita/text_gap.ld")   # (tools/vita/text_gap.ld)
  vita_create_self(eboot.bin lotr_test UNSAFE)   # UNSAFE: scePowerSetArmClockFrequency
  # the translated Xbox pixel and vertex shaders, read by the test app from app0:shaders/: made at
  # build time from the user's Default.xbe (tools/xbox/shaders.cmake)
  include(tools/xbox/shaders.cmake)
  set(XBOX_PS_FILES)
  foreach(f ${XBOX_SHADER_FILES})
    get_filename_component(n ${f} NAME)
    list(APPEND XBOX_PS_FILES FILE ${f} shaders/${n})
  endforeach()
  vita_create_vpk(LOTRTest.vpk LOTR00001 eboot.bin VERSION 01.00 NAME "LOTR Test" ${XBOX_PS_FILES})
endif()
