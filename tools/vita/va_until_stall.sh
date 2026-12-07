#!/bin/bash
# va_until_stall.sh NAME RUNS WORDS...: va_game_test.sh again and again (NAME-1, NAME-2 ...) until a run's log has no frame of a
# level in it (the load stalled), or RUNS runs. Inside WSL.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
name="$1"; runs="$2"; shift 2
for r in $(seq 1 "$runs"); do
    bash $P/tools/vita/va_game_test.sh "$name-$r" ${SECS:-34} "$@" | grep -i 'running\|not touched' || exit 1
    if grep -q 'HERO frame' $P/from-vita/test/$name-$r-log.txt; then echo "run $r: played"; else echo "run $r: STALLED"; exit 0; fi
done
