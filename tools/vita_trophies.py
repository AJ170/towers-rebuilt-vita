"""The Vita trophy pack: TROPHY.TRP for the NoTrpDrm plugin (Rinnegatamante), made from the user's discs (never in git):

    python tools/vita_trophies.py build/vita/sce_sys        -> sce_sys/trophy/NPWR97462_00/TROPHY.TRP (then cmake --build build/vita)
    python tools/vita_trophies.py <sce_sys> --plain <folder> the same with the port's own pictures (tools/release_art.py <out>: <out>/trophy)
    python tools/vita_trophies.py --check <TROPHY.TRP>       -> lists what a pack holds and checks its SHA-1

The file is laid out as withLogic's Vita TRP Builder 0.1 writes it (read from its .NET code): an unencrypted version-2 TRP.
  header (0x40): magic DC A2 4D 00, version, file size (u64), file count, entry size 0x40, dev flag 0 - all big-endian - then
                 the SHA-1 of the whole file (written with these 20 bytes zero) at 0x1c, zeros to 0x40
  entries (0x40 each): the name (32 bytes, ASCII, zero-filled), offset (u64), size (u64), then 16 bytes: 00 00 00 01 and zeros
                 for an .SFM, 00 00 00 03 for an .ESFM, all zero for a picture
  the files, in the order TROPCONF.SFM, TROP.SFM, TROP_xx.SFM, ICON0.PNG, GR*.PNG, TROP*.PNG; each padded to 16 bytes
  TROPCONF.SFM / TROP.SFM: XML after a "Sce-Np-Trophy-Signature" comment; <trophyconf version="1.1" platform="psp2"
                 policy="large">, npcommid, trophyset-version, parental-level, (TROP.SFM: title-name, title-detail, each
                 trophy's name and detail); a trophy: id "000".., hidden yes/no, ttype B/S/G/P, pid "000" (the platinum's id)
                 or "-1" for the platinum itself
  pictures: ICON0.PNG 320 x 176, TROPnnn.PNG 240 x 240

The names and descriptions follow the achievements of Gumpolas' The Two Towers Recompiled (recomp/twotowers/src/achieve.c,
MIT licence, Copyright (c) 2026 The Two Towers Recompiled contributors); the ids and the game's checks are in
src/app/trophies.c and must stay in this order. The pictures: the film stills of the game's galleries (UI/stills*.BFF).
"""
import hashlib
import io
import os
import struct
import sys
from xml.sax.saxutils import escape

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COMM_ID = "NPWR97462"           # (made up; not a PSN title's - src/platform/vita/trophy_vita.c uses the same)
TITLE = "The Towers Rebuilt"
DETAIL = "The Lord of the Rings: The Two Towers, ported to the PS Vita."

# (grade, hidden, name, detail, still "<gallery>.<picture>", crop centre across 0..1) - the order is the trophy ids
TROPHIES = [
    ("P", 0, "The Towers Rebuilt", "Earn every other trophy.", "2.9", 0.5),
    ("B", 0, "The Last Alliance", "Win the prologue on the slopes of Mount Doom.", "3.7", 0.5),
    ("B", 0, "Fire on Weathertop", "Drive the Ringwraiths from Weathertop.", "1.0", 0.4),
    ("B", 0, "Speak Friend", "Escape the Watcher at the Gates of Moria.", "1.3", 0.5),
    ("B", 0, "Drums in the Deep", "Fight your way out of Balin's Tomb.", "1.8", 0.4),
    ("B", 0, "Breaking of the Fellowship", "Stand against the Uruk-hai at Amon Hen.", "1.6", 0.6),
    ("B", 0, "Into the Forest", "Get through Fangorn Forest.", "2.0", 0.5),
    ("B", 0, "Riders of Rohan", "Win the battle on the Plains of Rohan.", "3.9", 0.5),
    ("B", 0, "The Burning of the Westfold", "Save the villages of the Westfold.", "3.1", 0.5),
    ("B", 0, "Wolves on the Road", "Reach Helm's Deep along the road.", "3.3", 0.6),
    ("S", 0, "The Deeping Wall", "Hold the Deeping Wall.", "3.6", 0.5),
    ("S", 0, "The Wall Is Breached", "Fight on when the wall is breached.", "2.5", 0.5),
    ("S", 0, "The Hornburg Holds", "Defend the Hornburg's courtyard to the dawn.", "3.0", 0.5),
    ("G", 0, "The Two Towers", "Win every level of the story.", "2.7", 0.5),
    ("G", 1, "The Tower of Orthanc", "Win the secret mission at Orthanc.", "2.8", 0.5),
    ("B", 0, "Ranger of the North", "Win a level as Aragorn.", "3.8", 0.55),
    ("B", 0, "Prince of Mirkwood", "Win a level as Legolas.", "1.9", 0.45),
    ("B", 0, "Son of Gloin", "Win a level as Gimli.", "3.5", 0.4),
    ("B", 1, "Heir of Elendil", "Win a level after the prologue as Isildur.", "2.6", 0.3),
    ("S", 0, "The Three Hunters", "Win levels as Aragorn, Legolas and Gimli.", "3.2", 0.5),
    ("B", 0, "Seasoned Warrior", "Bring a hero to level 5.", "2.4", 0.5),
    ("S", 0, "Legend of the Third Age", "Bring a hero to level 10.", "2.1", 0.5),
    # Impossible (the names as TooTawersRecomp's achievements); not needed for the platinum
    ("B", 0, "Defiance", "Win a level on Impossible.", "1.6", 0.6),
    ("S", 0, "Hardened", "Win 5 different levels of the story on Impossible.", "3.6", 0.5),
    ("G", 0, "The Unbreakable", "Win every level of the story on Impossible. Very few ever will.", "3.0", 0.5),
]
NO_PLATINUM = 22        # from this one on


# ---- the TRP container

def pad16(n):
    return (16 - n % 16) % 16


def build_trp(files):
    """files: [(name, bytes)] in the pack's order -> the TRP's bytes (version 2, unencrypted)"""
    count = len(files)
    off = 0x40 + 0x40 * count
    entries, data = [], []
    for name, b in files:
        kind = 1 if name.upper().endswith(".SFM") else 3 if name.upper().endswith(".ESFM") else 0
        entries.append(name.encode("ascii").ljust(32, b"\0") + struct.pack(">QQI12x", off, len(b), kind))
        data.append(b + b"\0" * pad16(len(b)))
        off += len(b) + pad16(len(b))
    head = struct.pack(">4sIQIII", bytes.fromhex("dca24d00"), 2, off, count, 0x40, 0) + b"\0" * 36
    out = bytearray(head + b"".join(entries) + b"".join(data))
    out[0x1c:0x30] = hashlib.sha1(bytes(out)).digest()
    return bytes(out)


def read_trp(b):
    magic, ver, size, count, esize, dev = struct.unpack_from(">4sIQIII", b, 0)
    assert magic == bytes.fromhex("dca24d00"), "not a TRP"
    files = []
    for i in range(count):
        e = b[0x40 + i * esize:0x40 + (i + 1) * esize]
        name = e[:32].rstrip(b"\0").decode()
        off, n, kind = struct.unpack_from(">QQI", e, 32)
        files.append((name, off, n, kind))
    z = bytearray(b)
    z[0x1c:0x30] = bytes(20)
    sha_ok = ver < 2 or hashlib.sha1(bytes(z)).digest() == b[0x1c:0x30]
    return ver, size, files, sha_ok


# ---- the lists

SIGNATURE = "<!--Sce-Np-Trophy-Signature: " + "x" * 320 + "-->\n"


def sfm(with_text):
    L = [SIGNATURE, '<trophyconf version="1.1" platform="psp2" policy="large">\n',
         "  <npcommid>%s_00</npcommid>\n" % COMM_ID, "  <trophyset-version>01.00</trophyset-version>\n",
         '  <parental-level license-area="default">0</parental-level>\n']
    if with_text:
        L += ["  <title-name>%s</title-name>\n" % escape(TITLE), "  <title-detail>%s</title-detail>\n" % escape(DETAIL)]
    for i, (g, hidden, name, detail, _s, _x) in enumerate(TROPHIES):
        a = '  <trophy id="%03d" hidden="%s" ttype="%s" pid="%s"' % (i, "yes" if hidden else "no", g, "-1" if g == "P" or i >= NO_PLATINUM else "000")
        if with_text:
            L.append(a + ">\n    <name>%s</name>\n    <detail>%s</detail>\n  </trophy>\n" % (escape(name), escape(detail)))
        else:
            L.append(a + " />\n")
    L.append("</trophyconf>\n")
    return "".join(L).encode("utf-8")


# ---- the pictures (from the discs)

def pictures():
    sys.path.insert(0, ROOT + "/tools/formats")
    import numpy as np
    from PIL import Image
    import textures

    def still(name):
        g, h = name.split(".")
        for lab, a, buf, t in textures.find_textures(ROOT + "/disc/xbox/UI/stills%s.BFF" % g):
            if a.tag == 350 and a.hash == int(h):
                return Image.fromarray(np.frombuffer(bytes(textures.decode(buf, t)), np.uint8).reshape(t["h"], t["w"], 4)).convert("RGB")
        raise SystemExit("still %s not found" % name)

    def png(im):
        b = io.BytesIO()
        im.save(b, "PNG", optimize=True)
        return b.getvalue()

    out = []
    for i, (_g, _h, _n, _d, s, cx) in enumerate(TROPHIES):
        im = still(s)
        side = im.height
        left = max(0, min(im.width - side, round(cx * im.width - side / 2)))
        out.append(("TROP%03d.PNG" % i, png(im.crop((left, 0, left + side, side)).resize((240, 240), Image.LANCZOS))))
    for lab, a, buf, t in textures.find_textures(ROOT + "/disc/xbox/UI/mainmenu.BFF"):   # the set: the start screen with its title
        if a.tag == 350 and a.hash == 0x17:
            im = Image.fromarray(np.frombuffer(bytes(textures.decode(buf, t)), np.uint8).reshape(t["h"], t["w"], 4)).convert("RGB")
            h = round(im.width * 176 / 320)
            top = (im.height - h) // 2
            icon0 = png(im.crop((0, top, im.width, top + h)).resize((320, 176), Image.LANCZOS))
    return [("ICON0.PNG", icon0)] + out


def main():
    if sys.argv[1] == "--check":
        b = open(sys.argv[2], "rb").read()
        ver, size, files, ok = read_trp(b)
        print("version %d, %d bytes (header says %d), SHA-1 %s" % (ver, len(b), size, "right" if ok else "WRONG"))
        for name, off, n, kind in files:
            print("  %-14s at %7d, %7d bytes, kind %d" % (name, off, n, kind))
        return
    if "--plain" in sys.argv:   # the port's own pictures (tools/release_art.py), for the public download
        d = sys.argv[sys.argv.index("--plain") + 1]
        names = ["ICON0.PNG"] + ["TROP%03d.PNG" % i for i in range(len(TROPHIES))]
        pics = [(n, open(os.path.join(d, n), "rb").read()) for n in names]
    else:
        pics = pictures()
    files = [("TROPCONF.SFM", sfm(False)), ("TROP.SFM", sfm(True))] + pics
    path = os.path.join(sys.argv[1], "trophy", COMM_ID + "_00", "TROPHY.TRP")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    b = build_trp(files)
    open(path, "wb").write(b)
    assert read_trp(b)[3]
    print(path, len(b), "bytes,", len(TROPHIES), "trophies")


if __name__ == "__main__":
    main()
