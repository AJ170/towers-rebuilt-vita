#!/bin/bash
# va_title_test.sh NAME [RIGHTS]: the title's row of languages on the Vita: a picture, then RIGHT pressed RIGHTS times (34) with a
# picture every third press; the game closed without START, so no language is chosen: from-vita/title/NAME-<presses>.jpg.
# Inside WSL; starts only when nothing runs on the Vita and presses only while the game runs.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
name="$1"; rights="${2:-34}"
mkdir -p $P/from-vita/title
$VA app running | tail -1 | grep -q '"entry_count":0' || { echo "something is running on the Vita: not started"; exit 1; }
python3 - <<'PY'
import json
json.dump({"duration_us": 500000, "events": [{"at_us": 0, "buttons": ["RIGHT"]}, {"at_us": 120000, "buttons": []}]}, open("/tmp/title_RIGHT.json", "w"))
PY
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep 32
$VA app running | tail -1 | grep -q LOTR00002 || { echo "the game is not running: stopped, no presses sent"; exit 1; }
$VA screen capture --output $P/from-vita/title/$name-0.jpg | tail -1 | cut -c1-100
for k in $(seq 1 $rights); do
    $VA input submit /tmp/title_RIGHT.json | tail -1 | cut -c1-40
    [ $((k % 3)) = 0 ] && $VA screen capture --output $P/from-vita/title/$name-$k.jpg | tail -1 | cut -c1-100
done
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/title/$name-log.txt | tail -1 | cut -c1-80
