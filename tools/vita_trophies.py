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
    # The rest of TooTawersRecomp's ninety (co-op, Versus, Troll Battle, Free-for-all, Team Deathmatch, the extra heroes), in its
    # order, after the ones this port had first (their ids stay); none is needed for the platinum
    ("B", 0, "An Unexpected Ally", "Win a level as one of the extra heroes.", "3.0", 0.35),      # extra_hero
    ("S", 0, "A Fellowship Remade", "Unlock every extra hero.", "2.3", 0.5),      # extra_all
    ("B", 0, "Side by Side", "Win a level in co-op.", "1.6", 0.65),      # coop_level
    ("B", 0, "Shoulder to Shoulder", "Hold the Deeping Wall in co-op.", "4.9", 0.35),      # coop_wall
    ("B", 0, "First Blood", "Win a round of Versus.", "3.3", 0.5),      # vs_round
    ("B", 0, "Champion of the Arena", "Win a Deathmatch.", "2.6", 0.65),      # vs_match
    ("S", 0, "Untouched", "Win a round of Versus without taking a blow.", "1.9", 0.35),      # vs_flawless
    ("B", 0, "Last Breath", "Win a round of Versus with less than a tenth of your health left.", "4.2", 0.5),      # vs_close
    ("B", 0, "Bearer of the Shield", "Win a match of Find the Shield.", "3.6", 0.65),      # vs_shield
    ("B", 0, "The Black Breath", "Win a Versus match as the Nazgul.", "2.9", 0.35),      # vs_nazgul
    ("B", 0, "Iron and Leather", "Win a Versus match as the Shield Orc.", "1.2", 0.5),      # vs_orc
    ("B", 0, "Third Marshal of the Riddermark", "Win a Versus match as Eomer.", "4.5", 0.65),      # vs_eomer
    ("B", 0, "Shield-breaker", "Break the Shield Orc's shield.", "3.9", 0.35),      # vs_shieldbreak
    ("S", 0, "Unbroken Line", "As player 1, win 5 Versus rounds in a row.", "2.2", 0.5),      # vs_streak_p1
    ("S", 0, "The Challenger Rises", "As player 2, win 5 Versus rounds in a row.", "1.5", 0.65),      # vs_streak_p2
    ("B", 0, "Get Back!", "Knock your opponent back 50 times in Versus.", "4.8", 0.35),      # vs_kicks
    ("B", 0, "Eagle Eye", "Land 40 locked-on arrows on your opponent in Versus.", "3.2", 0.5),      # vs_arrows
    ("B", 0, "Scavenger", "Take 30 pickups in Versus.", "2.5", 0.65),      # vs_pickups
    ("S", 0, "None Shall Pass", "Win a Versus match without losing a round.", "1.8", 0.35),      # vs_perfect
    ("S", 0, "Against All Hope", "Win a Versus match after trailing by 3 rounds.", "4.1", 0.5),      # vs_comeback
    ("G", 0, "Veteran of the Arena", "Win 100 Versus rounds in all.", "3.5", 0.65),      # vs_rounds100
    ("S", 0, "Wanderer", "Win a Versus match on 8 different arenas.", "2.8", 0.35),      # vs_arenas
    ("S", 0, "Many Faces", "Win a Versus match as 10 different heroes.", "1.1", 0.5),      # vs_heroes
    ("B", 0, "Troll Brawler", "Win a Troll Battle match.", "4.4", 0.65),      # troll_win1
    ("S", 0, "Terror of Moria", "Win 3 Troll Battle matches.", "3.8", 0.35),      # troll_win3
    ("G", 0, "Lord of the Deep", "Win 10 Troll Battle matches.", "2.1", 0.5),      # troll_win10
    ("S", 0, "Thick Hide", "Win a Troll Battle match without losing a round.", "1.4", 0.65),      # troll_flawless
    ("B", 0, "Bone Crusher", "Land a single smash of 400 damage or more in Troll Battle.", "4.7", 0.35),      # troll_smash
    ("S", 0, "Troll Rampage", "Deal 25,000 damage in Troll Battle, across all your matches.", "3.1", 0.5),      # troll_damage
    ("B", 0, "Swift Bludgeon", "Win a Troll Battle round in under 20 seconds.", "2.4", 0.65),      # troll_fast
    ("B", 0, "Rock and Log", "Land 25 thrown rocks or logs on the other troll in Troll Battle.", "1.7", 0.35),      # troll_logs
    ("B", 0, "Orc-Slayer", "Slay 25 orcs and Uruk-hai during Versus matches.", "4.0", 0.5),      # vs_foes25
    ("S", 0, "Scourge of Isengard", "Slay 150 orcs and Uruk-hai during Versus matches.", "3.4", 0.65),      # vs_foes150
    ("S", 0, "War on Two Fronts", "Win a Deathmatch on all five arenas with enemies (Amon Hen, Fangorn, Plains of Rohan, Breached Wall, Hornburg).", "2.7", 0.35),      # vs_foe_arenas
    ("B", 0, "The White Hand", "Win 3 Versus matches as Saruman.", "1.0", 0.5),      # vs3_saruman
    ("B", 0, "Shepherd of the Trees", "Win 3 Versus matches as the Ent.", "4.3", 0.65),      # vs3_ent
    ("B", 0, "Captain of Isengard", "Win 3 Versus matches as the Uruk Captain.", "3.7", 0.35),      # vs3_urukcap
    ("B", 0, "The Last Alliance Returns", "Win 3 Versus matches as the Elven Warrior.", "2.0", 0.5),      # vs3_elvenwarrior
    ("B", 0, "Hunt Them Down", "Win 3 Versus matches as Lurtz.", "1.3", 0.65),      # vs3_lurtz
    ("B", 0, "The Dark Lord", "Win 3 Versus matches as Sauron.", "4.6", 0.35),      # vs3_sauron
    ("B", 0, "Servant of the Secret Fire", "Win 3 Versus matches as Gandalf.", "3.0", 0.5),      # vs3_gandalf
    ("B", 0, "Lord of Rivendell", "Win 3 Versus matches as Elrond.", "2.3", 0.65),      # vs3_elrond
    ("B", 0, "Captain of Gondor", "Win 3 Versus matches as Boromir.", "1.6", 0.35),      # vs3_boromir
    ("B", 0, "Ring-bearer", "Win 3 Versus matches as Frodo.", "4.9", 0.5),      # vs3_frodo
    ("B", 0, "Blood Frenzy", "Win 3 Versus matches as the Berserker.", "3.3", 0.65),      # vs3_uruk
    ("B", 0, "Hurl the Stones", "As the Ent, land 20 thrown rocks on your opponent in Versus.", "2.6", 0.35),      # vs_ent_rocks
    ("B", 0, "Mirror Image", "Win a match of first to 5 or more where both players are the same hero.", "1.9", 0.5),      # vs_mirror
    ("B", 0, "Last One Standing", "Win a Free-for-all match.", "4.2", 0.65),      # ffa_win
    ("S", 0, "King of the Arena", "Win 5 Free-for-all matches.", "3.6", 0.35),      # ffa_win5
    ("B", 0, "Brothers in Arms", "Win a Team Deathmatch match.", "2.9", 0.5),      # tdm_win
    ("S", 0, "Shield Brothers", "Win 5 Team Deathmatch matches.", "1.2", 0.65),      # tdm_win5
    ("B", 0, "Last One Standing - Player 1", "Win a Free-for-all match as player 1.", "4.5", 0.35),      # ffa_p1
    ("B", 0, "Last One Standing - Player 2", "Win a Free-for-all match as player 2.", "3.9", 0.5),      # ffa_p2
    ("B", 0, "Last One Standing - Player 3", "Win a Free-for-all match as player 3.", "2.2", 0.65),      # ffa_p3
    ("B", 0, "Last One Standing - Player 4", "Win a Free-for-all match as player 4.", "1.5", 0.35),      # ffa_p4
    ("B", 0, "The Orange Banner", "Win a Team Deathmatch match as the orange team.", "4.8", 0.5),      # tdm_orange
    ("B", 0, "The Red Banner", "Win a Team Deathmatch match as the red team.", "3.2", 0.65),      # tdm_red
    ("B", 0, "Brothers in Arms - Player 1", "Win a Team Deathmatch match as player 1.", "2.5", 0.35),      # tdm_p1
    ("B", 0, "Brothers in Arms - Player 2", "Win a Team Deathmatch match as player 2.", "1.8", 0.5),      # tdm_p2
    ("B", 0, "Brothers in Arms - Player 3", "Win a Team Deathmatch match as player 3.", "4.1", 0.65),      # tdm_p3
    ("B", 0, "Brothers in Arms - Player 4", "Win a Team Deathmatch match as player 4.", "3.5", 0.35),      # tdm_p4
    ("B", 0, "Four Trolls Enter", "Win a Troll Battle with four trolls.", "2.8", 0.5),      # troll_four
    ("S", 0, "A Company of Three", "Win a level in co-op with three players.", "1.1", 0.65),      # coop3_level
    ("S", 0, "The Fellowship of Four", "Win a level in co-op with four players.", "4.4", 0.35),      # coop4_level
    ("G", 0, "Many Hands", "Win 5 different levels in co-op with three or four players.", "3.8", 0.5),      # coop4_five
    ("G", 0, "Storming Orthanc", "Win the secret mission at Orthanc in co-op with four players.", "2.1", 0.65),      # coop4_secret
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
         "  <npcommid>%s_00</npcommid>\n" % COMM_ID, "  <trophyset-version>01.10</trophyset-version>\n",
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
