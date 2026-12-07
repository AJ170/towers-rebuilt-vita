"""The Vita's software manual (the LiveArea's "Manual" button): sce_sys/manual/001.png ..., each a 960 x 544 page of 256 colours.

    python tools/vita_manual.py build/vita/sce_sys [--sheet contact.png]        then cmake --build build/vita

A manual of this port's own, written for the Vita's screen and buttons: what the game's printed manuals cover (their order of
subjects; none of their words or pages), then everything this port adds. The pictures beside the text are stills from the user's
own disc (disc/xbox/UI/stills*.BFF), so the pages are made at build time and are never in git; without a disc the pages are made
without pictures. The words are below: PAGES.

Marks in a text: {X} {O} {S} {T} the four buttons, {L} {R} the shoulders, any other {WORD} a key cap with that word.
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W, H = 960, 544
HEAD, FOOT, MARGIN = 62, 34, 44

# ---- colours: a section each (the band under the title, the headings) ----
INK = (240, 232, 210)
DIM = (176, 166, 140)
GOLD = (232, 190, 84)
SECTION = {
    "start": ((120, 84, 30), "GETTING STARTED"),
    "play": ((36, 92, 62), "PLAYING THE GAME"),
    "world": ((44, 70, 120), "MIDDLE-EARTH"),
    "new": ((130, 44, 40), "NEW IN THIS PORT"),
    "more": ((86, 60, 110), "MORE"),
}
BUTTON = {"X": (124, 160, 232), "O": (232, 100, 96), "S": (228, 140, 212), "T": (96, 212, 164)}


def font(size, bold=False, italic=False):
    names = (["palabi.ttf", "georgiaz.ttf"] if bold and italic else ["palab.ttf", "georgiab.ttf", "DejaVuSerif-Bold.ttf"] if bold else
             ["palai.ttf", "georgiai.ttf", "DejaVuSerif-Italic.ttf"] if italic else ["pala.ttf", "georgia.ttf", "DejaVuSerif.ttf"])
    for n in names:
        for d in ("C:/Windows/Fonts/", "/usr/share/fonts/truetype/dejavu/", "/mnt/c/Windows/Fonts/", ""):
            try:
                return ImageFont.truetype(d + n, size)
            except OSError:
                pass
    return ImageFont.load_default()


F_BODY, F_BOLD, F_ITAL = font(23), font(23, bold=True), font(23, italic=True)
F_HEAD, F_TITLE, F_SMALL, F_CAP = font(26, bold=True), font(34, bold=True), font(17), font(16, bold=True)
LINE = 30


def still(name):
    """a picture of the disc's (group.hash), or None"""
    try:
        import numpy as np
        sys.path.insert(0, ROOT + "/tools/formats")
        import textures
        g, h = name.split(".")
        path = ROOT + ("/disc/xbox/UI/mainmenu.BFF" if g == "m" else "/disc/xbox/UI/stills%s.BFF" % g)
        for lab, a, buf, t in textures.find_textures(path):
            if a.tag == 350 and a.hash == int(h, 0):
                return Image.fromarray(np.frombuffer(bytes(textures.decode(buf, t)), np.uint8).reshape(t["h"], t["w"], 4)).convert("RGB")
    except Exception as e:      # (no disc, no numpy: pages without pictures)
        print("  no picture %s: %s" % (name, e))
    return None


# ---- the buttons, drawn ----
def glyph_width(tok):
    if tok in BUTTON:
        return 28
    return int(F_CAP.getlength(tok)) + 16


def draw_glyph(d, x, y, tok):
    """at the text's line (x, y the line's top); returns its width"""
    if tok in BUTTON:
        c = BUTTON[tok]
        cx, cy, r = x + 14, y + 13, 12
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(24, 24, 28), outline=(150, 150, 150))
        if tok == "X":
            d.line((cx - 6, cy - 6, cx + 6, cy + 6), fill=c, width=3)
            d.line((cx - 6, cy + 6, cx + 6, cy - 6), fill=c, width=3)
        elif tok == "O":
            d.ellipse((cx - 7, cy - 7, cx + 7, cy + 7), outline=c, width=3)
        elif tok == "S":
            d.rectangle((cx - 6, cy - 6, cx + 6, cy + 6), outline=c, width=3)
        else:
            d.polygon(((cx, cy - 8), (cx + 8, cy + 6), (cx - 8, cy + 6)), outline=c, width=3)
        return 28
    w = glyph_width(tok)
    d.rounded_rectangle((x, y + 2, x + w - 2, y + 24), 6, fill=(46, 44, 40), outline=(170, 160, 130))
    d.text((x + 7, y + 4), tok, font=F_CAP, fill=(240, 236, 220))
    return w


def tokens(text):
    """words and {MARKS}, a space between them kept as a width"""
    out = []
    for word in text.split(" "):
        while word:
            a = word.find("{")
            b = word.find("}", a)
            if a < 0 or b < 0:
                out.append(("t", word))
                break
            if a:
                out.append(("t", word[:a]))
            out.append(("g", word[a + 1:b]))
            word = word[b + 1:]
        out.append(("s", " "))
    return out[:-1]


def flow(d, text, x, y, width, f=None, fill=INK, draw=True):
    """the text wrapped into `width`; returns the y under it"""
    f = f or F_BODY
    space = f.getlength(" ")
    cx = x
    line = []
    for kind, s in tokens(text) + [("end", "")]:
        w = space if kind == "s" else glyph_width(s) if kind == "g" else f.getlength(s) if kind == "t" else 0
        if kind == "end" or (kind != "s" and cx + w > x + width and line):
            px = x
            for k2, s2, w2 in line:
                if draw and k2 == "t":
                    d.text((px, y), s2, font=f, fill=fill)
                elif draw and k2 == "g":
                    draw_glyph(d, px, y, s2)
                px += w2
            y += LINE
            line, cx = [], x
            if kind == "end":
                break
        if kind == "s" and not line:
            continue
        line.append((kind, s, w))
        cx += w
    return y


# ---- a page ----
def paper(section):
    """the page's ground: dark, warm, lighter in the middle, the section's colour in its band"""
    c = SECTION[section][0]
    im = Image.new("RGB", (W, H))
    px = im.load()
    for y in range(H):
        for x in range(W):
            k = 1.0 - ((x - W / 2) / (W / 2)) ** 2 * 0.35 - ((y - H / 2) / (H / 2)) ** 2 * 0.3
            px[x, y] = (int(30 * k + c[0] * 0.07), int(25 * k + c[1] * 0.07), int(17 * k + c[2] * 0.07))
    d = ImageDraw.Draw(im)
    for y in range(HEAD):
        k = 0.55 + 0.45 * y / HEAD
        d.line((0, y, W, y), fill=tuple(int(v * k) for v in c))
    d.line((0, HEAD, W, HEAD), fill=GOLD, width=2)
    d.line((0, H - FOOT, W, H - FOOT), fill=tuple(int(v * 0.9) for v in c), width=1)
    return im, d


def beside(im, name, cx=0.5, width=300):
    """a still down the page's right side, its left edge faded into the page"""
    pic = still(name) if name else None
    if not pic:
        return 0
    top, bottom = HEAD + 2, H - FOOT
    h = bottom - top
    scale = h / pic.height
    pic = pic.resize((round(pic.width * scale), h), Image.LANCZOS)
    left = max(0, min(pic.width - width, round(cx * pic.width - width / 2)))
    pic = pic.crop((left, 0, left + width, h))
    mask = Image.new("L", (width, h), 255)
    md = ImageDraw.Draw(mask)
    for x in range(70):
        md.line((x, 0, x, h), fill=int(255 * (x / 70) ** 1.5))
    im.paste(pic, (W - width, top), mask)
    return width


def page(number, total, section, title, blocks, picture=None, cx=0.5, pic_width=300, custom=None):
    im, d = paper(section)
    d.text((MARGIN + 1, 13), title, font=F_TITLE, fill=(20, 16, 10))
    d.text((MARGIN, 12), title, font=F_TITLE, fill=(250, 240, 214))
    took = beside(im, picture, cx, pic_width)
    d = ImageDraw.Draw(im)
    d.text((MARGIN, H - FOOT + 7), SECTION[section][1], font=F_SMALL, fill=DIM)
    label = "%d / %d" % (number, total)
    d.text((W - MARGIN - F_SMALL.getlength(label) if not took else W - took - 20 - F_SMALL.getlength(label), H - FOOT + 7), label, font=F_SMALL, fill=DIM)
    x, y = MARGIN, HEAD + 18
    width = W - 2 * MARGIN - (took - 10 if took else 0)
    accent = tuple(min(255, int(v * 1.5 + 70)) for v in SECTION[section][0])
    for b in blocks:
        kind = b[0]
        if kind == "p":
            y = flow(d, b[1], x, y, width) + 8
        elif kind == "i":
            y = flow(d, b[1], x, y, width, F_ITAL, DIM) + 8
        elif kind == "h":
            y += 4
            d.text((x, y), b[1], font=F_HEAD, fill=GOLD)
            y += 36
        elif kind == "b":
            d.ellipse((x + 6, y + 11, x + 14, y + 19), fill=accent)
            y = flow(d, b[1], x + 28, y, width - 28) + 4
        elif kind == "row":         # a name and what it is
            left = b[3] if len(b) > 3 else 250
            y1 = flow(d, b[1], x, y, left - 12, F_BOLD, accent)
            y2 = flow(d, b[2], x + left, y, width - left)
            y = max(y1, y2) + 4
        elif kind == "gap":
            y += b[1]
    if custom:
        custom(im, d)
    if y > H - FOOT - 2:
        print("  PAGE %d (%s) runs %d over" % (number, title, y - (H - FOOT - 2)))
    return im


# ---- the Vita, drawn: what every button does in a level ----
def vita_picture(im, d):
    bx0, by0, bx1, by1 = 250, 176, 710, 396
    d.rounded_rectangle((bx0, by0, bx1, by1), 100, fill=(26, 26, 30), outline=(120, 120, 126), width=3)
    d.rounded_rectangle((bx0 + 108, by0 + 26, bx1 - 108, by1 - 26), 6, fill=(12, 30, 26), outline=(70, 70, 76), width=2)
    d.text((bx0 + 168, by0 + 92), "THE TWO", font=F_HEAD, fill=(60, 110, 90))
    d.text((bx0 + 160, by0 + 122), "TOWERS", font=F_HEAD, fill=(60, 110, 90))
    # shoulders
    d.rounded_rectangle((bx0 + 20, by0 - 12, bx0 + 110, by0 + 4), 6, fill=(60, 60, 66))
    d.rounded_rectangle((bx1 - 110, by0 - 12, bx1 - 20, by0 + 4), 6, fill=(60, 60, 66))
    # d-pad
    px, py = bx0 + 56, by0 + 78
    d.rectangle((px - 9, py - 26, px + 9, py + 26), fill=(70, 70, 76))
    d.rectangle((px - 26, py - 9, px + 26, py + 9), fill=(70, 70, 76))
    # sticks
    lsx, lsy, rsx, rsy = bx0 + 70, by0 + 156, bx1 - 70, by0 + 156
    for sx, sy in ((lsx, lsy), (rsx, rsy)):
        d.ellipse((sx - 20, sy - 20, sx + 20, sy + 20), fill=(50, 50, 56), outline=(110, 110, 116), width=2)
    # the four
    fx, fy = bx1 - 56, by0 + 78
    spots = {"T": (fx, fy - 24), "O": (fx + 24, fy), "X": (fx, fy + 24), "S": (fx - 24, fy)}
    for k, (sx, sy) in spots.items():
        draw_glyph(d, sx - 14, sy - 15, k)
    # start, select
    d.ellipse((bx1 - 50, by1 - 46, bx1 - 38, by1 - 34), fill=(90, 90, 96))
    d.ellipse((bx1 - 74, by1 - 46, bx1 - 62, by1 - 34), fill=(90, 90, 96))

    def call(text, sub, tx, ty, ax, ay, right=False):
        w = max(F_BOLD.getlength(text), F_SMALL.getlength(sub))
        x0 = tx - w if right else tx
        d.text((x0, ty), text, font=F_BOLD, fill=GOLD)
        d.text((x0, ty + 26), sub, font=F_SMALL, fill=INK)
        ex = tx + 6 if right else tx - 6
        d.line((ex, ty + 16, ax, ay), fill=(200, 170, 90), width=2)
        d.ellipse((ax - 3, ay - 3, ax + 3, ay + 3), fill=GOLD)

    call("L", "bow / throwing axes (hold)", 236, 86, bx0 + 60, by0 - 6, right=True)
    call("D-pad down", "jump back", 236, 196, px, py + 20, right=True)
    call("Left stick", "walk and run", 236, 316, lsx - 16, lsy, right=True)
    call("SELECT", "frame counter", 236, 404, bx1 - 68, by1 - 36, right=True)
    call("R", "killing move", 724, 86, bx1 - 60, by0 - 6)
    call("Triangle", "fierce attack", 724, 150, fx + 6, fy - 30)
    call("Circle", "knock back", 724, 214, fx + 34, fy)
    call("Cross", "speed attack", 724, 278, fx + 8, fy + 30)
    call("Right stick", "look around", 724, 342, rsx + 16, rsy)
    call("START", "pause", 724, 404, bx1 - 44, by1 - 36)
    d.text((bx0 + 116, by0 - 46), "Square: parry (block)", font=F_BOLD, fill=GOLD)
    note = "In a level. Every button is where the Xbox pad had it."
    d.text(((W - F_ITAL.getlength(note)) / 2, 476), note, font=F_ITAL, fill=DIM)
    d.line((bx0 + 340, by0 - 20, fx - 24, fy - 8), fill=(200, 170, 90), width=2)


def cover():
    im = Image.new("RGB", (W, H), (10, 9, 7))
    pic = still("3.2")
    if pic:
        scale = max(W / pic.width, H / pic.height)
        pic = pic.resize((round(pic.width * scale), round(pic.height * scale)), Image.LANCZOS)
        pic = pic.crop(((pic.width - W) // 2, (pic.height - H) // 2, (pic.width - W) // 2 + W, (pic.height - H) // 2 + H))
        im = Image.blend(pic.filter(ImageFilter.GaussianBlur(1.2)), im, 0.45)
    d = ImageDraw.Draw(im)
    for y in range(190):
        d.line((0, H - 190 + y, W, H - 190 + y), fill=(int(10 + 20 * y / 190), int(8 + 12 * y / 190), 6))
    big, mid = font(58, bold=True), font(28, italic=True)

    def centred(text, y, f, fill):
        w = f.getlength(text)
        d.text(((W - w) / 2 + 2, y + 2), text, font=f, fill=(0, 0, 0))
        d.text(((W - w) / 2, y), text, font=f, fill=fill)

    centred("THE TWO TOWERS", H - 176, big, GOLD)
    centred("The Towers Rebuilt for PlayStation Vita", H - 106, mid, INK)
    centred("Player's manual", H - 64, F_BODY, DIM)
    d.line((W / 2 - 220, H - 112, W / 2 + 220, H - 112), fill=GOLD, width=2)
    return im


# ---- the words ----
PAGES = [
    ("start", "Contents", [
        ("row", "Getting started", "what you need, the first start, the Vita's buttons", 290),
        ("row", "Playing the game", "fighting, combos, the screen, results, upgrades, the map, saving", 290),
        ("row", "Middle-earth", "the story so far, the heroes, the enemy", 290),
        ("row", "New in this port", "Impossible, extra heroes, co-op, Versus and its modes, Survival, the character viewer, films, cheats, 38 languages, trophies", 290),
        ("row", "More", "settings, when something goes wrong, credits", 290),
        ("gap", 10),
        ("i", "Swipe to turn the page. This manual is the port's own and is not from the game's publisher."),
    ], None),
    ("start", "Before you play", [
        ("p", "A fan-made port of the 2002 game. It holds none of the game's files: it plays from a copy of your own disc."),
        ("h", "What must be on the memory card"),
        ("b", "The bubble \"The Two Towers\", installed from LOTR.vpk."),
        ("b", "Your disc's files in ux0:data/lotr (the films in its video folder)."),
        ("b", "The shader compiler, ur0:data/libshacccg.suprx."),
        ("h", "The first start"),
        ("p", "With no saved game the prologue begins at once, as on the consoles: Isildur before Mount Doom. After that the main menu opens on every start."),
    ], ("2.9", 0.5)),
    ("start", "The Vita's buttons", [], None, vita_picture),
    ("start", "In the menus", [
        ("row", "{D-PAD} or left stick", "move through a menu"),
        ("row", "{X}", "choose, go on"),
        ("row", "{O}", "go back"),
        ("row", "{START}", "chooses too; in a level it pauses"),
        ("row", "{LEFT} {RIGHT}", "change a setting"),
        ("h", "Films and scenes"),
        ("p", "{X}, {O} or {START} skips the film before a level. {O} skips a scene inside a level."),
        ("h", "The view"),
        ("p", "The right stick turns the view round your hero. It glides back as he runs on."),
    ], ("3.3", 0.5)),
    ("play", "Fighting", [
        ("row", "Speed attack {X}", "A quick cut. Fast, light, good against unarmoured foes.", 280),
        ("row", "Fierce attack {T}", "A heavy blow. Slower, and the one that breaks a shield.", 280),
        ("row", "Parry {S}", "Turns aside blows and arrows. Time it to the enemy's swing.", 280),
        ("row", "Knock back {O}", "A shove that makes room when you are crowded.", 280),
        ("row", "Jump back {DOWN}", "A leap out of reach.", 280),
        ("row", "Killing move {R}", "Finishes an enemy who lies on the ground.", 280),
        ("row", "Ranged {L} + {X}", "Hold {L} to draw, aim with the left stick, {X} looses. Hold {X} longer for a harder shot. A light marks your target.", 280),
    ], None),
    ("play", "Combos", [
        ("p", "Every hero starts with two:"),
        ("row", "{X} {X} {X}", "three quick cuts in a row", 200),
        ("row", "{T} {T}", "two heavy blows", 200),
        ("h", "Moves you buy"),
        ("p", "More are bought with upgrade points between levels. The shop shows each one's buttons and your hero performs it. Three to look for:"),
        ("row", "Linked attack", "after a parry that lands: {X}, then {R}. It kills outright.", 200),
        ("row", "Devastating", "hold {T}, let go when charged. You stand still while it builds.", 200),
        ("row", "Shoulder rush", "a charge that throws enemies down.", 200),
    ], ("3.8", 0.52)),
    ("play", "The play screen", [
        ("row", "Health", "The sword at the top left. Empty, and the level is lost. Potions on the ground fill it.", 190),
        ("row", "Experience", "The tall gauge at the bottom left. Full means a new level for your hero.", 190),
        ("row", "Skill meter", "Part of the same gauge. It climbs as you vary your attacks and avoid being hit, and decides how each kill is rated.", 190),
        ("row", "Arrows", "Bottom right: what is left in the quiver (Gimli: throwing axes).", 190),
        ("row", "Other gauges", "Top right, when a level needs them: a friend's health, a gate, a boss, enemies left.", 190),
    ], ("3.9", 0.4)),
    ("play", "Kill ratings", [
        ("p", "Each kill is rated by where the skill meter stands:"),
        ("row", "Fair", "the plainest kill, the fewest points", 170),
        ("row", "Good", "", 170),
        ("row", "Excellent", "", 170),
        ("row", "Perfect", "the meter is full", 170),
        ("gap", 6),
        ("p", "Reach Perfect and for a short while every blow of yours does more harm and every kill gives twice the experience. Being hit drops the meter, so parry and keep moving."),
        ("p", "Experience raises your hero's level. Upgrade points buy moves."),
    ], ("1.6", 0.55)),
    ("play", "After a level", [
        ("h", "Results"),
        ("p", "Your kills by rating, the experience won and the level's overall rating. Replay it for a better score, or go on."),
        ("h", "The shop"),
        ("p", "{UP} {DOWN} moves through the upgrades; your hero shows each. Its price is beside it. {X} buys, then confirm."),
        ("h", "Saving"),
        ("p", "The results and the shop ask whether to save. One saved game holds every hero you have played. Load Game on the main menu brings it back."),
    ], ("3.5", 0.45)),
    ("play", "The map", [
        ("p", "Every place you have opened. Winning a level opens the next."),
        ("b", "Move with the {D-PAD}, choose with {X}."),
        ("b", "From the Gates of Moria on you choose who goes: Aragorn, Legolas or Gimli. {LEFT} {RIGHT}, then {X} twice."),
        ("b", "Finish the story for a secret level, and finish that for a secret hero."),
        ("h", "The pause menu"),
        ("p", "{START} in a level: Options, your bought moves with their buttons, or leave to the map."),
    ], ("3.0", 0.5)),
    ("play", "Main menu and options", [
        ("row", "New Game", "then Easy, Normal, Expert or Impossible", 200),
        ("row", "Load Game", "a saved game, back at the map", 200),
        ("row", "Options", "see below", 200),
        ("row", "Credits", "the game's makers", 200),
        ("row", "Versus, Co-op", "new in this port: see their pages", 200),
        ("h", "Options"),
        ("p", "Music and game volume, subtitles and difficulty. Where the consoles had vibration there is Extras: Characters, Films, Survival and Cheats. Volumes, subtitles and language are remembered."),
    ], None),
    ("world", "The story so far", [
        ("p", "Long ago the Dark Lord Sauron made a ring to rule all the others. It was cut from his hand in battle and lost, and his power faded."),
        ("p", "Now it has been found, in the keeping of a hobbit of the Shire, Frodo Baggins. Sauron is searching for it. If he takes it back, Middle-earth falls."),
        ("p", "The Ring can only be unmade where it was forged, in Mount Doom. Nine set out from Rivendell to see Frodo there: the Fellowship of the Ring."),
        ("p", "You fight as three of them, from Weathertop through Moria and Rohan to the walls of Helm's Deep."),
    ], ("1.2", 0.42)),
    ("world", "The heroes", [
        ("row", "Aragorn", "A ranger of the North and heir to the throne of Gondor. The all-rounder: strong with the sword, sound with the bow.", 150),
        ("row", "Legolas", "An elf prince of Mirkwood. Lighter in close combat, deadly at range, with the most arrows.", 150),
        ("row", "Gimli", "A dwarf of Erebor. The hardest hitter and the toughest, short of reach, with throwing axes for a bow.", 150),
        ("row", "Isildur", "The secret hero: the king who cut the Ring from Sauron's hand. Play him in the prologue, then earn him.", 150),
    ], ("3.2", 0.62, 330)),
    ("world", "The enemy", [
        ("row", "Orcs", "Sauron's foot soldiers, with blades and bows. Weak alone, dangerous in numbers. Shield-bearers need a fierce attack first.", 150),
        ("row", "Uruk-hai", "Saruman's breed: bigger, stronger, and untroubled by daylight. Swordsmen, archers, pikemen and berserkers.", 150),
        ("row", "Wargs", "Great wolves with orc riders, loosed on the plains of Rohan.", 150),
        ("row", "Cave troll", "Huge, slow-witted and very strong. Stay out of its swing and strike when it tires.", 150),
    ], ("3.7", 0.5)),
    ("world", "Their captains", [
        ("row", "The Watcher", "The many-armed thing in the water before Moria's gate.", 170),
        ("row", "Ringwraiths", "The Nine, once kings of men, now Sauron's hunters. Fire drives them back.", 170),
        ("row", "Lurtz", "The first and fiercest of the Uruk-hai, who leads the hunt at Amon Hen.", 170),
        ("row", "Saruman", "The wizard of Isengard, once the head of his order, now Sauron's ally.", 170),
        ("row", "Sauron", "The Dark Lord. Without the Ring he has no body, and his armies do his work.", 170),
    ], ("2.5", 0.5)),
    ("new", "New in this port", [
        ("b", "Wide screen at the Vita's own resolution, with smoothed edges."),
        ("b", "Impossible: a fourth difficulty."),
        ("b", "Seven extra heroes after Isildur."),
        ("b", "Co-op for two to four heroes."),
        ("b", "Versus: Deathmatch, Find the Shield, Troll Battle, Team Deathmatch and Free-for-all."),
        ("b", "Survival, a character viewer, all the films, and the cheats as switches."),
        ("b", "38 languages beside English."),
        ("b", "91 trophies with a platinum."),
        ("i", "Co-op and Versus are still being worked on."),
    ], ("3.6", 0.3)),
    ("new", "Impossible", [
        ("p", "Right of Expert when you start a new game, and in the options. It is Expert with one more rule:"),
        ("b", "A blow on a hero with more than half his health leaves him with half at most. It never fells him."),
        ("b", "A blow on a hero with half or less fells him."),
        ("p", "So any enemy's second blow is the end, until a potion lifts you over half again."),
        ("p", "It is kept with the options, not in the saved game: while it is on, every saved game of Expert plays on Impossible. Three trophies are for it."),
    ], ("1.0", 0.4)),
    ("new", "Extra heroes", [
        ("p", "Once Isildur is unlocked, go {RIGHT} from him on the hero select:"),
        ("p", "Boromir, Gandalf, Frodo, Lurtz, Elrond, the Berserker and Sauron."),
        ("b", "Each plays with Isildur's levels and moves, drawn as himself with his own weapons, stance and blows."),
        ("b", "Each starts at level 1 and keeps his own experience and upgrades."),
        ("b", "Gandalf and Sauron loose a bolt of light for an arrow, Frodo and the Berserker throw stones, Lurtz has his own bow."),
        ("i", "After the Extra Heroes mod by The128ReBits."),
    ], ("2.1", 0.5)),
    ("new", "Co-op", [
        ("p", "Main menu, Co-op, then New Game or Load Game. Other heroes play the story's levels beside you."),
        ("row", "Players", "2, 3 or 4", 220),
        ("row", "Player 2, 3, 4", "who each is drawn as: \"As player 1\", another hero, or one of the cast", 220),
        ("row", "Player Icons", "P1, P2 ... over the heroes", 220),
        ("row", "Camera Zoom", "how far the view draws back as you part", 220),
        ("row", "Player 2, 3, 4 is", "Automatic, Bot or Controller", 220),
        ("p", "A fallen friend stands again beside player 1 after eight seconds with half his health. The level is lost only when player 1 falls."),
    ], None),
    ("new", "Who plays the others", [
        ("p", "The Vita has one set of buttons, so on the handheld the other heroes are bots. On a PS TV, extra controllers can take them."),
        ("row", "Automatic", "that player's controller when one is connected, else the bot", 180),
        ("row", "Bot", "always the bot", 180),
        ("row", "Controller", "a controller only", 180),
        ("gap", 6),
        ("p", "In co-op a bot keeps near player 1 and fights whatever comes close. In Versus it comes for you, guards, and takes to its bow now and then."),
        ("i", "Extra controllers have not been tested on real hardware yet."),
    ], ("3.4", 0.5)),
    ("new", "Versus", [
        ("p", "Main menu, Versus. Set the rows with {LEFT} {RIGHT}, then Start Match."),
        ("row", "Mode", "the kind of match: see the next pages", 200),
        ("row", "Player 1 to 4", "the four heroes or seventeen of the game's other characters: Gandalf, Saruman, a Ringwraith, the cave troll ...", 200),
        ("row", "Arena", "twelve of the levels, without their story", 200),
        ("row", "Rounds to win", "first to 3, 5 or 7", 200),
        ("p", "A round starts with a countdown, everyone on the same health, and ends when one side is left standing. Nothing of a match is saved."),
    ], None),
    ("new", "Versus: the modes", [
        ("row", "Deathmatch", "One against one.", 240),
        ("row", "Team Deathmatch", "Players 1 and 3, orange, against 2 and 4, red. A team-mate's blow does not land.", 240),
        ("row", "Free-for-all", "Three or four, each for himself.", 240),
        ("row", "Troll Battle", "Cave trolls with far more health, two or four of them, in Balin's Tomb or on Amon Hen.", 240),
        ("row", "Find the Shield", "Two players and one shield: see the next page.", 240),
        ("gap", 4),
        ("p", "With more than two players each hero's health is shown under his mark, and players 3 and 4 have small swords under the first two."),
    ], None),
    ("new", "Find the Shield", [
        ("p", "A shield lies somewhere in the arena. The line at the top says how far it is and which way; the word SHIELD stands over it."),
        ("b", "Until somebody walks onto it, no blow counts."),
        ("b", "Its carrier strikes a third harder. SHIELD shows over his mark."),
        ("b", "Fell the carrier: one point, and the shield lies somewhere new."),
        ("b", "The carrier fells you: two points, and he keeps it."),
        ("b", "A shield nobody reaches for a while moves."),
        ("p", "The first to the \"Rounds to win\" number takes the match."),
    ], ("3.1", 0.5)),
    ("new", "In the arena", [
        ("row", "Pickups", "Each round health lies in the middle and arrows to either side, for whoever gets there first.", 150),
        ("row", "Bows", "Ten arrows a round, one shot a second at most. A shot flies straight: step aside.", 150),
        ("row", "Enemies", "Amon Hen, Fangorn, the Plains of Rohan, the Breached Wall and the Hornburg Courtyard hold up to eight orcs and Uruk-hai who fight whoever is near. The slain stay down for the match.", 150),
        ("row", "Shield orc", "Play as the \"Orc with shield\" and every blow on you is halved until the shield breaks: six blows, a heavy one counts twice.", 150),
    ], None),
    ("new", "Survival and extras", [
        ("p", "All under Options, Extras."),
        ("row", "Survival", "Endless waves on the floor of Orthanc, each bigger and tougher, a troll every fifth. Some health and arrows return after each. Your best is kept.", 170),
        ("row", "Characters", "All 49 of the game's figures with their weapons and movements. {LEFT} {RIGHT} who, {UP} {DOWN} which movement, sticks to turn and zoom.", 170),
        ("row", "Films", "Every film in the story's order, then the disc's extras.", 170),
    ], ("2.6", 0.45)),
    ("new", "Cheats and languages", [
        ("h", "Cheats"),
        ("p", "Options, Extras, Cheats: the game's thirteen codes as switches. Five stay on until switched off. The rest (health, arrows, experience, skills) are used from the pause menu inside a level."),
        ("p", "\"Replay finished levels\" lets you choose a finished level again at once, without first finishing the story."),
        ("h", "Languages"),
        ("p", "The title screen asks for one of 38 languages beside English: {LEFT} {RIGHT}, then {X}. {O} on the main menu comes back to it. Texts, subtitles and spoken lines change; the films speak English with subtitles."),
    ], None),
    ("new", "Trophies", [
        ("p", "91 trophies, with the NoTrpDrm plugin installed."),
        ("b", "The platinum needs 21: the story's levels, the heroes and their levels."),
        ("b", "Impossible has three of its own."),
        ("b", "The rest are for the extra heroes, co-op, Versus, Find the Shield, Troll Battle, Team Deathmatch and Free-for-all."),
        ("p", "A Versus match gives no story trophies and a story level gives no match trophies."),
        ("i", "The names and tasks follow the achievements of TooTawersRecomp."),
    ], ("1.8", 0.45)),
    ("more", "Settings and trouble", [
        ("p", "{SELECT} shows or hides the frames-per-second number."),
        ("p", "A text file ux0:data/lotr/game.txt can hold words that change how the program runs. Normally there is none. Two that are useful:"),
        ("row", "LOTR_MSAA=0", "plain edges, a little faster (2: lighter smoothing)", 200),
        ("row", "back-touch", "the back panel's right half jumps back", 200),
        ("h", "When something goes wrong"),
        ("p", "The program writes ux0:data/lotr/game-log.txt, and keeps the one before. Send it with a photo of what looked wrong."),
        ("i", "The Vita has no motors, so there is no rumble."),
    ], None),
    ("more", "Credits", [
        ("p", "The Towers Rebuilt is a port written in C by maxxieheart, with this fork's additions. It is not made or endorsed by the game's publisher."),
        ("b", "TooTawersRecomp by Gumpolas and contributors: the reference, and the model for co-op, Versus and the achievements."),
        ("b", "The128ReBits: the Extra Heroes idea and bone tables, the HD texture pack, the language tools."),
        ("b", "VitaSDK, vitaGL and NoTrpDrm by Rinnegatamante, CapUnlocker by GrapheneCt, VitaShell by TheFloW."),
        ("i", "The Lord of the Rings: The Two Towers is the property of its owners. You need your own copy of the game. The full credits are in the project's README."),
    ], None),
]


def png8(im, path):
    im.convert("RGB").quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG).save(path, "PNG", optimize=True)


def main():
    out = os.path.join(sys.argv[1], "manual")
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        if f.endswith(".png"):
            os.remove(os.path.join(out, f))
    total = len(PAGES) + 1
    made = [cover()]
    for i, p in enumerate(PAGES):
        section, title, blocks, pic = p[0], p[1], p[2], p[3]
        custom = p[4] if len(p) > 4 else None
        name, cx, pw = (pic + (300,))[:3] if pic else (None, 0.5, 300)
        made.append(page(i + 2, total, section, title, blocks, name, cx, pw, custom))
    size = 0
    for i, im in enumerate(made):
        path = os.path.join(out, "%03d.png" % (i + 1))
        png8(im, path)
        size += os.path.getsize(path)
    print("%d pages in %s, %.1f MB" % (len(made), out, size / 1e6))
    if "--sheet" in sys.argv:       # (for looking at them all at once)
        cols = 4
        rows = (len(made) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * 480, rows * 272))
        for i, im in enumerate(made):
            sheet.paste(im.resize((480, 272), Image.LANCZOS), ((i % cols) * 480, (i // cols) * 272))
        sheet.save(sys.argv[sys.argv.index("--sheet") + 1])


if __name__ == "__main__":
    main()
