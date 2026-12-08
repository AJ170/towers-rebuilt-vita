#!/bin/bash
# va_lib_test.sh NAME BUILDDIR [SECONDS] [WORDS...]: one build's game program on the Vita (its lotr.self put over the installed one),
# four levels played by the game itself with a picture every 600 frames, then the log and the pictures:
# from-vita/lib/NAME-log.txt, from-vita/lib/NAME/*.bmp. For comparing vitaGL libraries (tools/vita/build_vitagl.sh).
# Inside WSL; one run at a time. Does nothing when anything runs on the Vita. Put the play build back afterwards.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
name="$1"; dir="$2"; secs="${3:-190}"; shift 2; [ $# -gt 0 ] && shift
$VA app running | tail -1 | grep -q '"entry_count":0' || { echo "something runs on the Vita: not touched"; exit 1; }
mkdir -p $P/from-vita/lib/$name
# (the builds' programs can have one size: the old one goes first so the put is never skipped)
$VA fs mkdir ux0:data/lotr/shots-lib > /dev/null 2>&1
$VA fs trash ux0:app/LOTR00002/eboot.bin --yes | tail -1 | cut -c1-80
bash $P/tools/vita/va_put.sh $P/$dir/lotr.self ux0:app/LOTR00002/eboot.bin hash | tail -1 | cut -c1-120
want=$(stat -c %s $P/$dir/lotr.self)
$VA fs stat ux0:app/LOTR00002/eboot.bin | tail -1 | grep -q "\"bytes\":\"$want\"" || { echo "the program on the Vita is not $dir's: stopped"; exit 1; }
echo "${LIBWORDS:-auto novideo mute level-seconds 25 levels 4 shots ux0:data/lotr/shots-lib LOTR_SHOT_EVERY=600} $*" > /tmp/lib_game.txt
bash $P/tools/vita/va_put.sh /tmp/lib_game.txt ux0:data/lotr/game.txt hash | tail -1 | cut -c1-100
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep "$secs"
if $VA app running | tail -1 | grep -q LOTR00002; then echo "still running after $secs s"; else echo "NOT RUNNING after $secs s"; fi
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/lib/$name-log.txt | tail -1 | cut -c1-80
$VA fs trash ux0:data/lotr/game.txt --yes | tail -1 | cut -c1-100
$VA fs list ux0:data/lotr/shots-lib 2>/dev/null | tail -1 | python3 -c 'import sys,json
try:
    for e in json.loads(sys.stdin.read())["result"]["entries"]: print(e["name"])
except Exception: pass' > /tmp/lib_shots.txt
for f in $(cat /tmp/lib_shots.txt); do
    $VA fs download ux0:data/lotr/shots-lib/$f $P/from-vita/lib/$name/$f > /dev/null 2>&1
    $VA fs trash ux0:data/lotr/shots-lib/$f --yes > /dev/null 2>&1
done
echo "$(ls $P/from-vita/lib/$name | wc -l) pictures"
grep -a "samples a pixel|TIME |memory with|ALL DONE" $P/from-vita/lib/$name-log.txt | cut -c1-120 | head -80
