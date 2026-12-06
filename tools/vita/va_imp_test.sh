#!/bin/bash
# va_imp_test.sh NAME: the Impossible difficulty on the Vita. Starts the game, takes the title's language as it is, opens the new
# game's difficulty row, goes right three times (Normal -> Expert -> Impossible) and takes a picture; starts the game and takes
# one in the first level; closes it and fetches the log: from-vita/imp/NAME-row.jpg, NAME-level.jpg, NAME-log.txt.
# The options' file (SETTINGS.CFG) is fetched first and put back at the end, so Impossible does not stay on. Inside WSL.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
name="$1"
mkdir -p $P/from-vita/imp
python3 - <<'EOF'
import json
def route(steps):
    ev, t = [], 0
    for button, after in steps:
        ev.append({"at_us": t, "buttons": [button]})
        ev.append({"at_us": t + 120000, "buttons": []})
        t += after
    return {"duration_us": t, "events": ev}
json.dump(route([("CROSS", 5000000), ("CROSS", 4000000), ("RIGHT", 600000), ("RIGHT", 600000), ("RIGHT", 2000000)]), open("/tmp/imp_route.json", "w"))
json.dump(route([("CROSS", 6000000), ("START", 1000000)]), open("/tmp/imp_route2.json", "w"))
EOF
$VA fs download ux0:data/LOTR00002/SETTINGS.CFG /tmp/imp_settings.cfg | tail -1 | cut -c1-80
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep 20
$VA input submit /tmp/imp_route.json | tail -1 | cut -c1-120
$VA screen capture --output $P/from-vita/imp/$name-row.jpg | tail -1 | cut -c1-100
$VA input submit /tmp/imp_route2.json | tail -1 | cut -c1-120
sleep 45
$VA screen capture --output $P/from-vita/imp/$name-level.jpg | tail -1 | cut -c1-100
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/imp/$name-log.txt | tail -1 | cut -c1-80
[ -s /tmp/imp_settings.cfg ] && bash $P/tools/vita/va_put.sh /tmp/imp_settings.cfg ux0:data/LOTR00002/SETTINGS.CFG hash
