#!/bin/bash
# va_cmpdir.sh LOCALDIR VITADIR: compares the files of one folder (names without case, sizes) with the Vita's.
bash /mnt/e/PSVita/LOTR/tools/va.sh fs list "$2" 2>/dev/null | tail -1 > /tmp/va_cmp.json
python3 - "$1" "$2" <<'EOF'
import json, os, sys
loc, vita = sys.argv[1], sys.argv[2]
r = json.load(open("/tmp/va_cmp.json"))
have = {e["name"].lower(): int(e["bytes"]) for e in r["result"]["entries"] if e["kind"] == "file"}
want = {n.lower(): os.path.getsize(os.path.join(loc, n)) for n in os.listdir(loc) if os.path.isfile(os.path.join(loc, n))}
bad = [n for n in want if have.get(n) != want[n]]
extra = [n for n in have if n not in want]
print("%s: %d wanted, %d there, %d missing or wrong size %s, %d extra %s" % (vita, len(want), len(have), len(bad), bad[:8], len(extra), extra[:8]))
EOF
