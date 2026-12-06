"""Export the game's text: string databases (tags 900-902, "OBSS"), subtitles (905-907,
"OBST") and fonts (800, "PF" PS2 / "XF" Xbox).

    python -I tools/formats/text.py [-o DIR] <bundle | folder | ps2 | xbox | all> ...

Formats (docs/formats.md, "Text"):
  OBSS (ClStrDbase::loadDatabaseFileFromMemory 0x1b5570): 'OBSS', u32 1, u32 1, u32 count,
    then count x {u32 string id, u32 offset}; strings UTF-16LE, 0-terminated. The asset
    name is the database (0 = game / menu text, 1 = credits); tags 900 / 901 / 902 are the
    three language slots (ClStrDbase::ClStrList::getStringByLevel, ClConfiguration language
    level) - identical in the USA release.
  OBST (subtitles; ClSubtitleAsset, loadObjectSubtitle 0x106990): 'OBST', u32 1, u32 line
    count, u32 0, then count x 16-byte lines {u32 hash (key of the line - not the text),
    u32 text offset, float start s, float end s}; line 0 is empty; text UTF-16LE.
  PF / XF (ClFontType::initialize 0x1b5a20): u16 magic, u16 1, u32 size, u16 range count,
    u16 line height, u32 range table offset, u32 texture offset (a PS2 "pb" / Xbox "xb"
    texture inside the asset); ranges {u32 count, u32 first character, u32 glyph offset};
    glyph 0x14 bytes {u32 u0, v0, u1, v1 (pixels in the texture), u16 advance width, ...}.

Output: DIR/<platform>/strings_<db>_<slot>.json and .txt, subtitles/<bundle>_<name>.json and
.srt, fonts/<bundle>_font<n>.png + .json (glyph boxes and widths).
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import textures  # noqa: E402


def utf16(b, off):
    end = off
    while end + 1 < len(b) and b[end:end + 2] != b"\0\0":
        end += 2
    return b[off:end].decode("utf-16-le", "replace")


def strings(b):
    if b[:4] != b"OBSS":
        raise ValueError("not a string database")
    n = struct.unpack_from("<I", b, 12)[0]
    return {sid: utf16(b, off) for sid, off in (struct.unpack_from("<II", b, 16 + 8 * i) for i in range(n))}


def subtitles(b):
    if b[:4] != b"OBST":
        raise ValueError("not a subtitle asset")
    n = struct.unpack_from("<I", b, 8)[0]
    out = []
    for i in range(n):
        h, off, t0, t1 = struct.unpack_from("<IIff", b, 0x10 + 16 * i)
        txt = utf16(b, off)
        if txt or t1:
            out.append({"key": "%08x" % h, "start": round(t0, 3), "end": round(t1, 3), "text": txt})
    return out


def font(b):
    if b[:2] not in (b"PF", b"XF"):
        raise ValueError("not a font")
    nr, height, rt, to = struct.unpack_from("<HHII", b, 8)
    glyphs = {}
    for r in range(nr):
        cnt, first, go = struct.unpack_from("<III", b, rt + 12 * r)
        for k in range(cnt):
            u0, v0, u1, v1, w = struct.unpack_from("<IIIIH", b, go + 0x14 * k)
            glyphs[first + k] = {"box": [u0, v0, u1, v1], "advance": w}
    return height, to, glyphs


def srt_time(t):
    ms = int(round(t * 1000))
    return "%02d:%02d:%02d,%03d" % (ms // 3600000, ms // 60000 % 60, ms // 1000 % 60, ms % 1000)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("inputs", nargs="+")
    ap.add_argument("-o", default="out/text")
    a = ap.parse_args()
    n_str = n_sub = n_font = 0
    done = set()
    for f in bfutil.list_bundles(a.inputs):
        plat = bfutil.platform_of(f)
        bname = os.path.basename(f).replace(".", "_")
        _, assets = bfutil.read_bundle(f)
        for x in assets:
            b = bytes(x.data)
            if x.tag in (900, 901, 902):
                key = (plat, "s", x.hash, x.tag)
                if key in done:
                    continue
                done.add(key)
                s = strings(b)
                d = os.path.join(a.o, plat)
                os.makedirs(d, exist_ok=True)
                stem = os.path.join(d, "strings_%d_%d" % (x.hash, x.tag - 900))
                with open(stem + ".json", "w", encoding="utf-8") as fo:
                    json.dump({str(k): v for k, v in sorted(s.items())}, fo, ensure_ascii=False, indent=1)
                with open(stem + ".txt", "w", encoding="utf-8") as fo:
                    fo.write("".join("%d\t%s\n" % (k, v.replace("\n", "\\n")) for k, v in sorted(s.items())))
                n_str += len(s)
            elif x.tag == 905:
                lines = subtitles(b)
                d = os.path.join(a.o, plat, "subtitles")
                os.makedirs(d, exist_ok=True)
                stem = os.path.join(d, "%s_%08x" % (bname, x.hash))
                with open(stem + ".json", "w", encoding="utf-8") as fo:
                    json.dump(lines, fo, ensure_ascii=False, indent=1)
                with open(stem + ".srt", "w", encoding="utf-8") as fo:
                    for i, ln in enumerate(lines, 1):
                        fo.write("%d\n%s --> %s\n%s\n\n" % (i, srt_time(ln["start"]), srt_time(ln["end"]), ln["text"]))
                n_sub += 1
            elif x.tag == 800:
                key = (plat, "f", x.hash, len(b))
                if key in done:
                    continue
                done.add(key)
                height, to, glyphs = font(b)
                d = os.path.join(a.o, plat, "fonts")
                os.makedirs(d, exist_ok=True)
                stem = os.path.join(d, "%s_font%d" % (bname, x.hash))
                t = textures.info_at(b, to)
                if t:
                    bfutil.write_png(stem + ".png", t["w"], t["h"], textures.decode(b, t))
                with open(stem + ".json", "w", encoding="utf-8") as fo:
                    json.dump({"height": height, "texture": [t["w"], t["h"]] if t else None,
                               "glyphs": {str(k): v for k, v in sorted(glyphs.items())}}, fo, indent=1)
                n_font += 1
    print("== %d strings, %d subtitle assets, %d fonts" % (n_str, n_sub, n_font))


if __name__ == "__main__":
    main()
