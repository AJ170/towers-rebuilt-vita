#!/bin/bash
# va_putdir.sh SRCDIR DESTDIR: uploads every file of one folder (not its sub-folders) to the Vita, one at a time
# (tools/vita/va_put.sh: files already there with the right size are skipped). Stops at the first failure, or
# between files when ~/wbench/yield exists.
here=$(dirname "$0")
src="$1"; dst="$2"
bash /mnt/e/PSVita/LOTR/tools/va.sh fs mkdir "$dst" >/dev/null 2>&1
n=0
for f in "$src"/*; do
  [ -f "$f" ] || continue
  [ -e ~/wbench/yield ] && { echo "YIELD after $n files"; exit 2; }
  bash "$here/va_put.sh" "$f" "$dst/$(basename "$f")" || { echo "STOPPED after $n files"; exit 1; }
  n=$((n+1))
done
echo "DONE $dst: $n files"
