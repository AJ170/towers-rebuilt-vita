#!/bin/bash
# va_game_test.sh NAME SECONDS WORDS...: the game on the Vita with a game.txt of the given words, for SECONDS; then whether it still
# runs, two pictures, and its log: from-vita/test/NAME-1.jpg, NAME-2.jpg, NAME-log.txt. The game.txt is taken away afterwards.
# Inside WSL; one run at a time. Does nothing when anything runs on the Vita (it is in use then).
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
name="$1"; secs="$2"; shift 2
$VA app running | tail -1 | grep -q '"entry_count":0' || { echo "something runs on the Vita: not touched"; exit 1; }
mkdir -p $P/from-vita/test
echo "$*" > /tmp/test_game.txt
bash $P/tools/vita/va_put.sh /tmp/test_game.txt ux0:data/lotr/game.txt hash | tail -1 | cut -c1-100
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep "$secs"
if $VA app running | tail -1 | grep -q LOTR00002; then echo "still running after $secs s"; else echo "NOT RUNNING after $secs s"; fi
for k in 1 2; do
    $VA screen capture --output $P/from-vita/test/$name-$k.jpg | tail -1 | cut -c1-100
    sleep 2
done
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/test/$name-log.txt | tail -1 | cut -c1-80
$VA fs trash ux0:data/lotr/game.txt --yes | tail -1 | cut -c1-100
