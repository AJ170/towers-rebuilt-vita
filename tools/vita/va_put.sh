#!/bin/bash
# va_put.sh SRC DEST [hash]: uploads one file to the Vita through vita-agent (inside WSL) and compares the size there.
# Size-only check by default (fast); a third argument "hash" has both ends hash the content. Skips a file whose size
# on the Vita already matches. Prints one line: OK / SKIP / FAIL, the bytes and the seconds.
VA="bash /mnt/e/PSVita/LOTR/tools/va.sh"
src="$1"; dst="$2"; mode="$3"
want=$(stat -c %s "$src") || { echo "FAIL no source $src"; exit 1; }
have=$($VA fs stat "$dst" 2>/dev/null | tail -1 | python3 -c 'import sys,json
try: print(json.loads(sys.stdin.read())["result"]["bytes"])
except Exception: print(-1)')
if [ "$have" = "$want" ]; then echo "SKIP $dst $want"; exit 0; fi
mkdir -p ~/wbench
st=~/wbench/trv-$(date +%s%N).state
t0=$(date +%s)
if [ "$mode" = hash ]; then
  out=$($VA fs upload "$src" "$dst" --transfer-state "$st" --overwrite --yes 2>&1 | tail -1)
else
  out=$($VA fs upload "$src" "$dst" --transfer-state "$st" --overwrite --yes --skip-hash 2>&1 | tail -1)
fi
t1=$(date +%s)
have=$($VA fs stat "$dst" 2>/dev/null | tail -1 | python3 -c 'import sys,json
try: print(json.loads(sys.stdin.read())["result"]["bytes"])
except Exception: print(-1)')
if [ "$have" = "$want" ]; then echo "OK $dst $want bytes $((t1-t0)) s"; else echo "FAIL $dst want $want have $have: ${out:0:400}"; exit 1; fi
