#!/bin/bash
# va_lib_queue.sh: va_lib_test.sh for the stock build and the two library builds, then the stock game's program put back.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
for v in ${LIBS:-stock:build/vita msaa:build/vita-msaa dsh:build/vita-msaa-dsh}; do
    echo "== ${v%%:*}"
    bash $P/tools/vita/va_lib_test.sh ${v%%:*} ${v##*:} ${SECS:-200} || break
done
echo "== the stock game back"
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
$VA fs trash ux0:app/LOTR00002/eboot.bin --yes | tail -1 | cut -c1-60
bash $P/tools/vita/va_put.sh $P/build/vita/lotr.self ux0:app/LOTR00002/eboot.bin hash | tail -1 | cut -c1-120
