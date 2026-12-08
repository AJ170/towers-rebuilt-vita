#!/bin/bash
# va_release_test.sh BUILDDIR: the release build's program (CMake LOTR_RELEASE) on the Vita with a game.txt of test words. It must
# run on (the words are not taken: it does not play by itself and end) and leave the log file as it was. Then the play build's
# program (build/vita) is put back. Inside WSL; does nothing when anything runs on the Vita.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
dir="${1:-build/vita-release}"
$VA app running | tail -1 | grep -q '"entry_count":0' || { echo "something runs on the Vita: not touched"; exit 1; }
before=$($VA fs stat ux0:data/lotr/game-log.txt | tail -1 | grep -o '"bytes":"[0-9]*".*"modified":{[^}]*}')
$VA fs trash ux0:app/LOTR00002/eboot.bin --yes | tail -1 | cut -c1-60
bash $P/tools/vita/va_put.sh $P/$dir/lotr.self ux0:app/LOTR00002/eboot.bin hash | tail -1 | cut -c1-120
echo "auto novideo mute level-seconds 5 levels 1" > /tmp/rel_game.txt
bash $P/tools/vita/va_put.sh /tmp/rel_game.txt ux0:data/lotr/game.txt hash | tail -1 | cut -c1-100
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep 75
if $VA app running | tail -1 | grep -q LOTR00002; then echo "still running after 75 s (the test words were not taken)"; else echo "NOT RUNNING after 75 s"; fi
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
after=$($VA fs stat ux0:data/lotr/game-log.txt | tail -1 | grep -o '"bytes":"[0-9]*".*"modified":{[^}]*}')
[ "$before" = "$after" ] && echo "log file untouched: $after" || { echo "LOG FILE CHANGED"; echo " before $before"; echo " after  $after"; }
$VA fs trash ux0:data/lotr/game.txt --yes | tail -1 | cut -c1-60
$VA fs trash ux0:app/LOTR00002/eboot.bin --yes | tail -1 | cut -c1-60
bash $P/tools/vita/va_put.sh $P/build/vita/lotr.self ux0:app/LOTR00002/eboot.bin hash | tail -1 | cut -c1-120
$VA fs list ux0:data | tail -1 | grep -o 'psp2core[^,"]*' | tail -2
