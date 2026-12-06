#!/bin/bash
# va_shot_test.sh N LEVEL NAME: an extra hero's shots in a level on the Vita. A game.txt that goes straight into the level as
# extra hero N, skips its opening scene and has the game itself hold L and press CROSS every 45 frames (the PC's test switches);
# three pictures while he shoots, then the log: from-vita/extra/NAME-1.jpg .. NAME-3.jpg, NAME-log.txt.
# Inside WSL; one run at a time. Only when the Vita has no game.txt of its own.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
n="$1"; level="$2"; name="$3"
mkdir -p $P/from-vita/extra
echo "level $level extra $n auto log-hero LOTR_HOLD=40 LOTR_TAP=1000 LOTR_HOLD_EVERY=45 LOTR_SKIP_CINEMATICS=30 LOTR_LOG_EVERY=60" > /tmp/extra_game.txt
bash $P/tools/vita/va_put.sh /tmp/extra_game.txt ux0:data/lotr/game.txt hash
$VA app launch LOTR00002 | tail -1 | cut -c1-80
sleep 42
for k in 1 2 3; do
    $VA screen capture --output $P/from-vita/extra/$name-$k.jpg | tail -1 | cut -c1-100
done
sleep 10
$VA app close LOTR00002 | tail -1 | cut -c1-80
sleep 6
$VA fs download ux0:data/lotr/game-log.txt $P/from-vita/extra/$name-log.txt | tail -1 | cut -c1-80
$VA fs trash ux0:data/lotr/game.txt --yes | tail -1 | cut -c1-120
$VA fs stat ux0:data/lotr/game.txt | tail -1 | cut -c1-120
