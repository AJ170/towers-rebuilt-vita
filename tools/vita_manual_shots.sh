#!/bin/bash
# vita_manual_shots.sh: pictures of the game's own screens for the Vita's manual (tools/vita_manual.py), taken with the PC build
# from the user's disc into build/vita/manual_shots (never in git). Git Bash, from the project's folder, after cmake --build build/pc.
#   bash tools/vita_manual_shots.sh [folder]
OUT=${1:-build/vita/manual_shots}
mkdir -p "$OUT/play" "$OUT/saves"
export LOTR_HIDDEN_WINDOW=1
V=./build/pc/fe_view.exe
$V disc/xbox --ps --screen 1 --frames 240 --shot "$OUT/map.bmp" > /dev/null 2>&1
$V disc/xbox --ps --screen 1 --frames 500 --press 200:a --shot "$OUT/select.bmp" > /dev/null 2>&1
$V disc/xbox --ps --screen 9 --results-demo --frames 240 --shot "$OUT/results.bmp" > /dev/null 2>&1
$V disc/xbox --ps --screen 10 --frames 240 --shot "$OUT/upgrades.bmp" > /dev/null 2>&1
# a moment of Amon Hen, without the frame counter
printf 0 > "$OUT/saves/FPS.CFG"
LOTR_NO_SOUND=1 LOTR_SKIP_CINEMATICS=30 LOTR_FIXED_STEP=16.667 LOTR_SHOT_EVERY=300 ./build/pc/lotr.exe disc -novideo -mute -level 4 \
    -frames 700 -saves "$OUT/saves" -shots "$OUT/play" > /dev/null 2>&1
cp "$OUT/play/"*_t00600.bmp "$OUT/play.bmp"
rm -rf "$OUT/play" "$OUT/saves"
ls -l "$OUT"
