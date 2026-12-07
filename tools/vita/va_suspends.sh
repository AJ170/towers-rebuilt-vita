#!/bin/bash
# va_suspends.sh NAME RUNS WORDS...: va_game_test.sh RUNS times (NAME-1 ...) with LOTR_WATCH=1, and for each run whether the
# system suspended the game: its log has an "[event] ... 0x10000003" (resumed) line, and ends early. Inside WSL.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
name="$1"; runs="$2"; shift 2
n=0
for r in $(seq 1 "$runs"); do
    bash $P/tools/vita/va_game_test.sh "$name-$r" ${SECS:-45} "$@" LOTR_WATCH=1 | grep -i 'not touched' && exit 1
    log=$P/from-vita/test/$name-$r-log.txt
    last=$(tail -1 "$log" | sed -n 's/^\[\([0-9]*\)\..*/\1/p')
    if grep -q '\[event\].*0x10000003' "$log"; then n=$((n + 1)); echo "run $r: SUSPENDED (log to $last s)"; else echo "run $r: played (log to $last s)"; fi
done
echo "$n of $runs runs were suspended"
