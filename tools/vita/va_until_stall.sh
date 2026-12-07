#!/bin/bash
# va_until_stall.sh NAME RUNS WORDS...: va_game_test.sh again and again (NAME-1, NAME-2 ...) until a run froze, or RUNS runs.
# Frozen = its two pictures (2 s apart) are the same file, or its log ends more than 12 s before the last run's that played
# (the first run: more than 32 s before SECS). Give LOTR_WATCH=1 among the words: the log then has a [beat] every 2 s that
# says where the main thread was, and the console (vita-agent's journal) has each line before the card does. Inside WSL.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
name="$1"; runs="$2"; shift 2
secs=${SECS:-40}
good=$((secs - 20))
for r in $(seq 1 "$runs"); do
    bash $P/tools/vita/va_game_test.sh "$name-$r" $secs "$@" | grep -i 'running\|not touched' || exit 1
    log=$P/from-vita/test/$name-$r-log.txt
    last=$(tail -1 "$log" | sed -n 's/^\[\([0-9]*\)\..*/\1/p'); last=${last:-0}
    same=0; cmp -s $P/from-vita/test/$name-$r-1.jpg $P/from-vita/test/$name-$r-2.jpg && same=1
    if [ "$same" = 1 ] || [ "$last" -lt $((good - 12)) ]; then
        echo "run $r: FROZEN (log ends at $last s, pictures the same: $same)"
        grep '\[beat\]\|\[watch\]\|\[event\]' "$log" | tail -8
        exit 0
    fi
    echo "run $r: played (log to $last s)"
    good=$last
done
