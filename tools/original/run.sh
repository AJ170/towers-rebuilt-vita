#!/bin/bash
# Pictures of the ORIGINAL game (the recompiled Xbox program in recomp/build), without a window, to compare the port with.
#   run.sh <work dir> <pad script> <seconds> [mission file 0-11]
# The pad script: lines "<from ms> <to ms> <button>" from the start; buttons A B X Y START BACK UP DOWN LEFT RIGHT LUP LDOWN
# LLEFT LRIGHT LT RT WHITE BLACK, or SHOT (a picture, <work dir>/shots/p1s_<from>.bmp); "A@4": only on screen 4 (4 main menu,
# 6 play, 9 results, 10 shop, 1 map, 5 options). At most 64 lines. start.txt gets into play: START at the title, A through New
# Game, START over the film; play begins about 35 s in. A START too many pauses the game.
# With a mission file New Game goes straight to that level (held in 0x1BB2A4), every level open.
# TT_ENDMISSION_AT=150,1 ends the level after 150 frames (then the results, the shop). Nothing here touches recomp/build.
set -e
R="$(cd "$(dirname "$0")/../.." && pwd)"; mkdir -p "$1/shots"; O="$(cd "$1" && pwd)"; S="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
[ -f "$O/original.exe" ] || python - "$(cygpath -m "$R/recomp/build/twotowers_recomp.exe")" "$(cygpath -m "$O/original.exe")" <<'P'
import sys
a, b = bytes.fromhex('41b90000cf10'), bytes.fromhex('41b90000cf00')      # the window made without WS_VISIBLE
d = open(sys.argv[1], 'rb').read()
assert d.count(a) == 2
open(sys.argv[2], 'wb').write(d.replace(a, b))
P
sed 's/^window=.*/window=1/; s/^output=1/output=0/; s/^background_input=0/background_input=1/; s/^menu_mouse=1/menu_mouse=0/; s/^menu_fill=1/menu_fill=0/; s/^fullscreen=.*/fullscreen=0/' "$R/recomp/build/twotowers_recomp.ini" > "$O/twotowers_recomp.ini"
: > "$O/none.txt"; rm -f "$O"/shots/p1s_*.bmp
W=$(cygpath -m "$O")
[ -n "$4" ] && export TT_SKIPPROLOGUE=1 TT_LVL_DONE=12 TT_POKE8=1BB2A4:$4
cd "$O"
RECOMP_PAD_SCRIPT="$W/none.txt" RECOMP_BACKGROUND_INPUT=1 TT_P1SCRIPT_INPLAY=1 TT_P1SCRIPT="$(cygpath -m "$S")" TT_P1SCRIPT_SHOTDIR="$W/shots" \
    timeout "$3" ./original.exe </dev/null >out.txt 2>&1 || true
ls shots | wc -l
