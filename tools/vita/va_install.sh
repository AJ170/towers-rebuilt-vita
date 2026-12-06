#!/bin/bash
# va_install.sh: the built package (build/vita/LOTR.vpk) onto the Vita and installed, over vita-agent. Inside WSL; nothing else
# running on the Vita. Prints the install's last state.
P=/mnt/e/PSVita/LOTR/towers-rebuilt-vita
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
bash $P/tools/vita/va_put.sh $P/build/vita/LOTR.vpk ux0:data/lotr-install/LOTR.vpk hash | tail -1 | cut -c1-160
out=$($VA app install ux0:data/lotr-install/LOTR.vpk --yes --no-wait | tail -1)
echo "$out" | cut -c1-300
op=$(echo "$out" | python3 -c 'import json,sys; r=json.loads(sys.stdin.read()).get("result",{}); print(r.get("operation_id") or r.get("op_id") or r.get("id") or "")')
[ -z "$op" ] && exit 1
for i in $(seq 1 40); do
    sleep 5
    st=$($VA app install-status "$op" | tail -1)
    echo "$st" | grep -q '"state":"\(running\|pending\|queued\)"' || break
done
echo "$st" | cut -c1-300
