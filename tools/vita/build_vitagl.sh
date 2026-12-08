#!/bin/bash
# build_vitagl.sh SOURCE OUT [make words...]: a vitaGL library of your own for the Vita build, beside the SDK's (C:\vitasdk is not
# touched). SOURCE is a checkout of https://github.com/Rinnegatamante/vitaGL (it is copied, not built in place); OUT gets
# lib/libvitaGL.a and include/vitaGL.h. Git Bash. The default words are the per-target smoothed edges and depth without memory:
#   bash tools/vita/build_vitagl.sh /e/src/vitaGL build/vitagl
#   bash tools/vita/build_vitagl.sh /e/src/vitaGL build/vitagl-plain HAVE_ACCURATE_MSAA=1
# Then configure the Vita build with it:  cmake build/vita -DLOTR_VITAGL=E:/.../build/vitagl
SRC="$1"; OUT="$2"; shift 2
[ -f "$SRC/Makefile" ] && [ -n "$OUT" ] || { echo "usage: build_vitagl.sh SOURCE OUT [make words...]"; exit 1; }
[ $# -gt 0 ] || set -- HAVE_ACCURATE_MSAA=1 DEPTH_STENCIL_HACK=1
export PATH="${VITASDK:-/c/vitasdk}/bin:/c/msys64/ucrt64/bin:$PATH"
export VITASDK="${VITASDK:-C:/vitasdk}"
mkdir -p "$OUT/lib" "$OUT/include" || exit 1
OUT="$(cd "$OUT" && pwd)"
W="$OUT/src"
rm -rf "$W"; mkdir -p "$W"
cp -r "$SRC/source" "$SRC/Makefile" "$W/" || exit 1
[ -d "$SRC/shaders" ] && cp -r "$SRC/shaders" "$W/"
cd "$W" || exit 1
find . -name "*.o" -delete; rm -f libvitaGL.a
MAKE=make; command -v mingw32-make > /dev/null && MAKE=mingw32-make
$MAKE "$@" -j4 > "$OUT/build.log" 2>&1
if [ ! -f libvitaGL.a ]; then echo "VITAGL BUILD FAILED ($OUT/build.log)"; grep -m5 -B2 -A4 "error" "$OUT/build.log" | cut -c1-240; exit 1; fi
cp libvitaGL.a "$OUT/lib/" && cp source/vitaGL.h "$OUT/include/"
echo "$*" > "$OUT/words.txt"
ls -l "$OUT/lib/libvitaGL.a"; echo "built with: $*"
