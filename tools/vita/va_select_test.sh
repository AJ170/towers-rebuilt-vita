#!/bin/bash
# va_select_test.sh NAME: the character select with the extra heroes on the Vita. A game.txt with "select" (straight to the map,
# everything open), CROSS on the place, then RIGHT nine times round the ring, a picture after each:
# from-vita/select/NAME-map.jpg, NAME-0.jpg .. NAME-9.jpg, NAME-log.txt. Inside WSL; only when the Vita has no game.txt of its own.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
name="$1"
mkdir -p $P/from-vita/select
echo "select" > /tmp/select_game.txt
python3 - <<'PY'
import json
for b in ["CROSS", "RIGHT"]:
    json.dump({"duration_us": 1500000, "events": [{"at_us": 0, "buttons": [b]}, {"at_us": 150000, "buttons": []}]}, open("/tmp/select_%s.json" % b, "w"))
PY
$VA app running | tail -1 | grep -q '"entry_count":0' || { echo "something is running on the Vita: not started"; exit 1; }
bash $P/tools/vita/va_put.sh /tmp/select_game.txt ux0:data/lotr/game.txt hash
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep ${2:-30}
$VA app running | tail -1 | grep -q LOTR00002 || { echo "the game is not running: stopped, no presses sent"; exit 1; }
$VA screen capture --output $P/from-vita/select/$name-map.jpg | tail -1 | cut -c1-100
$VA input submit /tmp/select_CROSS.json | tail -1 | cut -c1-60
sleep 3
$VA screen capture --output $P/from-vita/select/$name-0.jpg | tail -1 | cut -c1-100
for k in 1 2 3 4 5 6 7 8 9; do
    $VA input submit /tmp/select_RIGHT.json | tail -1 | cut -c1-60
    sleep 2
    $VA screen capture --output $P/from-vita/select/$name-$k.jpg | tail -1 | cut -c1-100
done
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/select/$name-log.txt | tail -1 | cut -c1-80
$VA fs trash ux0:data/lotr/game.txt --yes | tail -1 | cut -c1-120
