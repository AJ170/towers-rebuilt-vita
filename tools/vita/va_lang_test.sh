#!/bin/bash
# va_lang_test.sh N NAME: starts the game on the Vita, chooses the N-th language at the title (tools/vita/va_lang_route.py),
# takes a picture of the main menu, starts a new game and takes one in the first level, closes the game and fetches its log:
# from-vita/lang/NAME-menu.jpg, NAME-level.jpg, NAME-log.txt. Inside WSL; one run at a time.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
n="$1"; name="$2"
mkdir -p $P/from-vita/lang
python3 $P/tools/vita/va_lang_route.py "$n" /tmp/lang_route.json /tmp/lang_route2.json
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep 20
$VA input submit /tmp/lang_route.json | tail -1 | cut -c1-120
$VA screen capture --output $P/from-vita/lang/$name-menu.jpg | tail -1 | cut -c1-100
$VA input submit /tmp/lang_route2.json | tail -1 | cut -c1-120
sleep 45
$VA screen capture --output $P/from-vita/lang/$name-level.jpg | tail -1 | cut -c1-100
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/lang/$name-log.txt | tail -1 | cut -c1-80
