#!/bin/bash
# va_extra_test.sh N LEVEL NAME: an extra hero in a level on the Vita. Puts a game.txt with "level LEVEL extra N" (N: 0 Boromir,
# 1 Gandalf, 2 Frodo, 3 Lurtz, 4 Elrond, 5 the Berserker, 6 Sauron), starts the game, takes a picture after 45 s and another
# after some blows, closes it, fetches the log and takes the game.txt away again:
# from-vita/extra/NAME-1.jpg, NAME-2.jpg, NAME-log.txt. Inside WSL; one run at a time. Only when the Vita has no game.txt of its own.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
n="$1"; level="$2"; name="$3"
mkdir -p $P/from-vita/extra
echo "level $level extra $n" > /tmp/extra_game.txt
python3 - <<'EOF'
import json
ev, t = [], 0
for b in ["SQUARE", "SQUARE", "TRIANGLE", "SQUARE", "SQUARE", "TRIANGLE"]:
    ev.append({"at_us": t, "buttons": [b]})
    ev.append({"at_us": t + 120000, "buttons": []})
    t += 700000
json.dump({"duration_us": t, "events": ev}, open("/tmp/extra_blows.json", "w"))
EOF
bash $P/tools/vita/va_put.sh /tmp/extra_game.txt ux0:data/lotr/game.txt hash
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep 45
$VA screen capture --output $P/from-vita/extra/$name-1.jpg | tail -1 | cut -c1-100
$VA input submit /tmp/extra_blows.json | tail -1 | cut -c1-120
$VA screen capture --output $P/from-vita/extra/$name-2.jpg | tail -1 | cut -c1-100
sleep 15
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/extra/$name-log.txt | tail -1 | cut -c1-80
$VA fs trash ux0:data/lotr/game.txt --yes | tail -1 | cut -c1-120
$VA fs stat ux0:data/lotr/game.txt | tail -1 | cut -c1-120
