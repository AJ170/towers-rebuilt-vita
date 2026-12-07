"""The Vita's software manual (the LiveArea's "Manual" button): sce_sys/manual/001.png ..., each a 960 x 544 page of 256 colours.

    bash tools/vita_manual_shots.sh                  (optional: the game's own screens, into build/vita/manual_shots)
    python tools/vita_manual.py build/vita/sce_sys [--shots folder] [--sheet contact.png]        then cmake --build build/vita

Laid out after the game's printed PlayStation 2 manual: its chapters in its order under its headings, its parchment page with the
torn dark edges, its labelled pictures of the pad and of the screens, its tables of moves - in colour, for the Vita's screen and the
Vita's buttons, and then the chapters for what this port adds. The words are this port's own (below: PAGES); nothing of the printed
manual's text or pages is in here. The pictures are stills from the user's own disc (disc/xbox/UI/stills*.BFF) and pictures of the
game's screens taken with the PC build (tools/vita_manual_shots.sh), so the pages are made at build time and are never in git.
Without the disc or the screens the pages are made without those pictures.

Marks in a text: {X} {O} {S} {T} the four buttons, any other {WORD} a key cap with that word.
"""
import os
import random
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W, H = 960, 544
X0, X1 = 74, 886            # the text's column, between the torn edges
TOP, BOTTOM = 74, H - 16

# ---- colours: ink on parchment, a colour for each chapter's headings ----
INK = (44, 30, 18)
DIM = (112, 86, 52)
RULE = (164, 132, 84)
PAPER = (228, 208, 162)
EDGE = (40, 27, 17)
SECTION = {
    "start": (124, 38, 22),
    "play": (26, 86, 50),
    "world": (30, 58, 116),
    "new": (136, 34, 34),
    "more": (86, 48, 108),
}
BUTTON = {"X": (124, 160, 232), "O": (232, 100, 96), "S": (228, 140, 212), "T": (96, 212, 164)}
SHOTS = None                # the folder of the screens' pictures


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


F_BODY, F_BOLD, F_ITAL = font(22), font(22, bold=True), font(22, italic=True)
F_HEAD, F_TITLE, F_SMALL, F_CAP, F_LABEL = font(23, bold=True), font(36, bold=True), font(16), font(15, bold=True), font(16, bold=True)
LINE = 28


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


def shot(name):
    """a picture of one of the game's screens, or None"""
    for ext in (".png", ".bmp"):
        p = os.path.join(SHOTS or "", name + ext)
        if SHOTS and os.path.exists(p):
            return Image.open(p).convert("RGB")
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
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(26, 24, 28), outline=(90, 80, 70))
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
    d.rounded_rectangle((x, y + 3, x + w - 2, y + 24), 6, fill=(58, 44, 30), outline=(24, 16, 10))
    d.text((x + 7, y + 5), tok, font=F_CAP, fill=(244, 232, 200))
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


def flow(d, text, x, y, width, f=None, fill=INK):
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
                if k2 == "t":
                    d.text((px, y), s2, font=f, fill=fill)
                elif k2 == "g":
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


# ---- the page: parchment with a faint map, torn dark edges ----
_ground = None


def ground():
    global _ground
    if _ground:
        return _ground.copy()
    rnd = random.Random(7)
    low = Image.new("L", (32, 18))
    low.putdata([rnd.randrange(256) for _ in range(32 * 18)])
    blot = low.resize((W, H), Image.BICUBIC).filter(ImageFilter.GaussianBlur(6))
    light = blot
    m = shot("map")             # (the game's own map of Middle-earth, faint under the text)
    if m:
        m = m.crop((260, 95, 700, 344)).resize((W, H), Image.LANCZOS).convert("L").filter(ImageFilter.GaussianBlur(1.5))
        light = Image.blend(light, m, 0.4)
    dark = Image.new("RGB", (W, H), tuple(int(v * 0.90) for v in PAPER))
    bright = Image.new("RGB", (W, H), tuple(min(255, int(v * 1.03)) for v in PAPER))
    im = Image.composite(bright, dark, light)
    # the edges: darker towards them, then the torn strips
    shade = Image.new("L", (W, H), 0)
    sd = ImageDraw.Draw(shade)
    for i in range(60):
        sd.rectangle((i, i // 3, W - 1 - i, H - 1 - i // 3), outline=int(110 * (1 - i / 60) ** 2))
    im = Image.composite(Image.new("RGB", (W, H), (70, 48, 26)), im, shade)
    d = ImageDraw.Draw(im)
    for side in (0, 1):
        pts, x = [], 44.0
        for y in range(-4, H + 8, 6):
            x = max(34, min(54, x + rnd.uniform(-5, 5)))
            pts.append((x if side == 0 else W - x, y))
        far = 0 if side == 0 else W
        d.polygon([(far, -4)] + pts + [(far, H + 8)], fill=EDGE)
        d.line(pts, fill=(96, 66, 36), width=2)
    _ground = im
    return im.copy()


def beside(im, name, cx=0.5, width=270):
    """a still down the page's right side, its edges faded into the parchment"""
    pic = still(name) if name else None
    if not pic:
        return 0
    top, bottom = TOP + 4, H - 26
    h = bottom - top
    scale = h / pic.height
    pic = pic.resize((round(pic.width * scale), h), Image.LANCZOS)
    left = max(0, min(pic.width - width, round(cx * pic.width - width / 2)))
    pic = pic.crop((left, 0, left + width, h))
    mask = Image.new("L", (width, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((14, 10, width - 10, h - 10), 18, fill=255)
    mask = mask.filter(ImageFilter.GaussianBlur(8))
    im.paste(pic, (X1 + 14 - width, top), mask)
    return width


def labelled(im, d, name, y, width, labels, colour):
    """one of the game's screens with its parts named, as the printed manual shows them; returns the y under it (y: no picture)"""
    pic = shot(name)
    if not pic:
        return y
    h = round(width * pic.height / pic.width)
    x = (W - width) // 2
    im.paste(pic.resize((width, h), Image.LANCZOS), (x, y))
    d.rectangle((x - 2, y - 2, x + width + 1, y + h + 1), outline=EDGE, width=2)
    sides = {"L": [l for l in labels if l[1] == "L"], "R": [l for l in labels if l[1] == "R"]}
    for side, ls in sides.items():
        step = h / max(1, len(ls))
        for i, (text, _, fx, fy) in enumerate(ls):
            lines = text.split("\n")
            ty = y + step * (i + 0.5) - 10 * len(lines)
            for k, s in enumerate(lines):
                d.text((x - 18 - F_LABEL.getlength(s) if side == "L" else x + width + 18, ty + 20 * k), s, font=F_LABEL, fill=colour)
            ax, ay = x + fx * width, y + fy * h
            ex = x - 12 if side == "L" else x + width + 12
            ey = ty + 10 * len(lines)
            d.line((ex, ey, ax, ay), fill=EDGE, width=4)
            d.line((ex, ey, ax, ay), fill=(250, 236, 190), width=2)
            d.ellipse((ax - 4, ay - 4, ax + 4, ay + 4), fill=(250, 236, 190), outline=EDGE)
    return y + h + 14


def page(number, p):
    section = p["sec"]
    colour = SECTION[section]
    im = ground()
    d = ImageDraw.Draw(im)
    title = p["title"].upper()
    d.text((X0, 16), title, font=F_TITLE, fill=colour)
    if p.get("chapter"):
        c = p["chapter"].upper()
        if X1 - F_SMALL.getlength(c) > X0 + F_TITLE.getlength(title) + 20:
            d.text((X1 - F_SMALL.getlength(c), 36), c, font=F_SMALL, fill=DIM)
    d.line((X0, 62, X1, 62), fill=RULE, width=2)
    d.line((X0, 66, X1, 66), fill=RULE, width=1)
    pic = p.get("pic")
    took = beside(im, pic[0], pic[1], pic[2] if len(pic) > 2 else 270) if pic else 0
    d = ImageDraw.Draw(im)
    label = str(number)
    d.text((22 - F_LABEL.getlength(label) / 2 if number % 2 == 0 else W - 22 - F_LABEL.getlength(label) / 2, H - 34), label, font=F_LABEL, fill=PAPER)
    x, y = X0, TOP + 6
    width = X1 - X0 - (took - 4 if took else 0)
    if p.get("shot"):
        y = labelled(im, d, p["shot"][0], y + 4, p["shot"][1], p["shot"][2], colour)
    for b in p["blocks"]:
        kind = b[0]
        if kind == "p":
            y = flow(d, b[1], x, y, width) + 8
        elif kind == "i":
            y = flow(d, b[1], x, y, width, F_ITAL, DIM) + 8
        elif kind == "note":
            y = flow(d, b[1], x, y, width, F_BOLD) + 8
        elif kind == "h":
            y += 4
            d.text((x, y), b[1].upper(), font=F_HEAD, fill=colour)
            y += 34
        elif kind == "b":           # (the printed manual's star)
            d.text((x + 4, y + 2), "\u2731" if F_BODY.getmask("\u2731").getbbox() else "*", font=F_BODY, fill=colour)
            y = flow(d, b[1], x + 30, y, width - 30) + 4
        elif kind == "n":           # a numbered step
            d.text((x + 4, y), b[1] + ".", font=F_BOLD, fill=colour)
            y = flow(d, b[2], x + 34, y, width - 34) + 4
        elif kind == "row":         # a name and what it is
            left = b[3] if len(b) > 3 else 250
            y1 = flow(d, b[1].upper() if b[1].find("{") < 0 else b[1], x, y, left - 12, F_BOLD, colour if b[1].find("{") < 0 else INK)
            y2 = flow(d, b[2], x + left, y, width - left)
            y = max(y1, y2) + 4
        elif kind == "t":           # a line of a table, ruled
            left = b[3] if len(b) > 3 else 320
            y1 = flow(d, b[1], x + 6, y, left - 18)
            y2 = flow(d, b[2], x + left, y, width - left)
            y = max(y1, y2) + 3
            d.line((x, y, x + width, y), fill=RULE, width=1)
            y += 6
        elif kind == "gap":
            y += b[1]
    if p.get("custom"):
        p["custom"](im, d)
    if y > BOTTOM:
        print("  PAGE %d (%s) runs %d over" % (number, title, y - BOTTOM))
    return im


# ---- the Vita, drawn, with its parts named ----
def device_photo(im, d, at):
    """the user's own picture of the Vita (tools/vita_manual_device.py), with the game on its screen; fills at with the places the
    labels point to and returns True, or returns False when there is no such picture"""
    p = os.path.join(SHOTS or "", "vita.png")
    if not (SHOTS and os.path.exists(p)):
        return False
    pic = Image.open(p).convert("RGBA")
    w = 452
    k = w / pic.width
    pic = pic.resize((w, round(pic.height * k)), Image.LANCZOS)
    x0, y0 = (W - w) // 2, 170
    shade = Image.new("RGBA", pic.size, (120, 96, 60, 0))
    shade.putalpha(pic.getchannel("A").point(lambda v: v * 0.55))
    im.paste(shade, (x0 + 5, y0 + 7), shade.filter(ImageFilter.GaussianBlur(4)))
    im.paste(pic, (x0, y0), pic)

    def at_(x, y):
        return (x0 + x * k, y0 + y * k)

    s = shot("play")
    if s:
        (sx0, sy0), (sx1, sy1) = at_(148, 31), at_(587, 281)
        im.paste(s.resize((round(sx1 - sx0), round(sy1 - sy0)), Image.LANCZOS), (round(sx0), round(sy0)))
    spots = {"T": at_(661, 86), "O": at_(693, 117), "X": at_(661, 148), "S": at_(629, 117)}
    for key, (cx, cy) in spots.items():
        c = BUTTON[key]
        d.ellipse((cx - 9, cy - 9, cx + 9, cy + 9), fill=(22, 22, 26))
        if key == "X":
            d.line((cx - 4, cy - 4, cx + 4, cy + 4), fill=c, width=2)
            d.line((cx - 4, cy + 4, cx + 4, cy - 4), fill=c, width=2)
        elif key == "O":
            d.ellipse((cx - 5, cy - 5, cx + 5, cy + 5), outline=c, width=2)
        elif key == "S":
            d.rectangle((cx - 4, cy - 4, cx + 4, cy + 4), outline=c, width=2)
        else:
            d.polygon(((cx, cy - 6), (cx + 6, cy + 4), (cx - 6, cy + 4)), outline=c, width=2)
    pad = at_(62, 112)
    at.update({"L": at_(70, 12), "R": at_(663, 12), "DPAD": pad, "DOWN": (pad[0], pad[1] + 14), "LS": at_(84, 197), "RS": at_(645, 197),
               "T": (spots["T"][0] + 7, spots["T"][1] - 8), "O": (spots["O"][0] + 11, spots["O"][1]),
               "X": (spots["X"][0] + 8, spots["X"][1] + 8), "S": (spots["S"][0] - 2, spots["S"][1] + 11), "PS": at_(77, 268), "SELECT": at_(628, 270),
               "START": at_(668, 270), "SCREEN": at_(366, 60), "BACK": at_(440, 325)})
    return True


def vita(labels_left, labels_right, note):
    def draw(im, d):
        if device_photo(im, d, at := {}):
            pass
        else:
            bx0, by0, bx1, by1 = 262, 170, 698, 384
            d.rounded_rectangle((bx0 + 4, by0 + 6, bx1 + 4, by1 + 6), 100, fill=(150, 124, 84))
            d.rounded_rectangle((bx0, by0, bx1, by1), 100, fill=(28, 28, 34), outline=(90, 90, 98), width=3)
            d.rounded_rectangle((bx0 + 104, by0 + 24, bx1 - 104, by1 - 24), 6, fill=(14, 34, 30), outline=(70, 70, 76), width=2)
            s = shot("play")
            if s:
                im.paste(s.resize((bx1 - bx0 - 212, by1 - by0 - 52), Image.LANCZOS), (bx0 + 106, by0 + 26))
            d.rounded_rectangle((bx0 + 20, by0 - 12, bx0 + 108, by0 + 4), 6, fill=(62, 62, 70))
            d.rounded_rectangle((bx1 - 108, by0 - 12, bx1 - 20, by0 + 4), 6, fill=(62, 62, 70))
            px, py = bx0 + 54, by0 + 76
            d.rectangle((px - 9, py - 26, px + 9, py + 26), fill=(78, 78, 86))
            d.rectangle((px - 26, py - 9, px + 26, py + 9), fill=(78, 78, 86))
            lsx, lsy, rsx, rsy = bx0 + 66, by0 + 150, bx1 - 66, by0 + 150
            for sx, sy in ((lsx, lsy), (rsx, rsy)):
                d.ellipse((sx - 19, sy - 19, sx + 19, sy + 19), fill=(54, 54, 60), outline=(120, 120, 128), width=2)
            fx, fy = bx1 - 54, by0 + 76
            spots = {"T": (fx, fy - 24), "O": (fx + 24, fy), "X": (fx, fy + 24), "S": (fx - 24, fy)}
            for k, (sx, sy) in spots.items():
                draw_glyph(d, sx - 14, sy - 13, k)
            psx, psy = bx0 + 44, by1 - 36
            d.ellipse((psx - 7, psy - 7, psx + 7, psy + 7), fill=(60, 80, 130))
            selx, stx, sy2 = bx1 - 62, bx1 - 40, by1 - 36
            d.ellipse((selx - 6, sy2 - 6, selx + 6, sy2 + 6), fill=(110, 110, 118))
            d.ellipse((stx - 6, sy2 - 6, stx + 6, sy2 + 6), fill=(110, 110, 118))
            at.update({"L": (bx0 + 60, by0 - 5), "R": (bx1 - 60, by0 - 5), "DPAD": (px, py), "DOWN": (px, py + 20), "LS": (lsx - 12, lsy), "RS": (rsx + 12, rsy),
                  "T": (fx + 6, fy - 28), "O": (fx + 32, fy), "X": (fx + 8, fy + 30), "S": (fx - 24, fy + 10), "PS": (psx, psy), "SELECT": (selx, sy2),
                  "START": (stx, sy2), "SCREEN": ((bx0 + bx1) / 2, by0 + 40), "BACK": ((bx0 + bx1) / 2 + 60, by1 - 8)})
        colour = SECTION["start"]
        for right, ls in ((False, labels_left), (True, labels_right)):
            step = min(62, 400 / max(1, len(ls)))
            y = 86 if len(ls) > 5 else 100
            for name, sub, key in ls:
                tx = 716 if right else 244
                w = max(F_BOLD.getlength(name), F_SMALL.getlength(sub))
                x0 = tx if right else tx - w
                d.text((x0, y), name, font=F_BOLD, fill=colour)
                d.text((x0, y + 25), sub, font=F_SMALL, fill=INK)
                ax, ay = at[key]
                ex = tx - 6 if right else tx + 6
                d.line((ex, y + 14, ax, ay), fill=EDGE, width=4)
                d.line((ex, y + 14, ax, ay), fill=(250, 236, 190), width=2)
                d.ellipse((ax - 4, ay - 4, ax + 4, ay + 4), fill=(250, 236, 190), outline=EDGE)
                y += step
        d.text(((W - F_ITAL.getlength(note)) / 2, 492), note, font=F_ITAL, fill=DIM)
    return draw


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
    gold, pale = (232, 190, 84), (240, 232, 210)

    def centred(text, y, f, fill):
        w = f.getlength(text)
        d.text(((W - w) / 2 + 2, y + 2), text, font=f, fill=(0, 0, 0))
        d.text(((W - w) / 2, y), text, font=f, fill=fill)

    centred("THE TWO TOWERS", H - 176, big, gold)
    centred("The Towers Rebuilt for PlayStation Vita", H - 106, mid, pale)
    centred("Instruction manual", H - 64, F_BODY, (176, 166, 140))
    d.line((W / 2 - 220, H - 112, W / 2 + 220, H - 112), fill=gold, width=2)
    return im


# ---- the contents: the printed manual's list, then this port's ----
CONTENTS = [
    (0, "Starting the game"), (0, "Command reference"), (0, "Complete game controls"), (0, "The legend of the Ring"),
    (0, "Getting started"), (1, "Main menu"), (1, "Options menu"), (1, "Pause menu"),
    (0, "Playing the game"), (1, "Gameplay screen"), (1, "Mission results screen"), (1, "Skill upgrades"), (1, "Mission selection"),
    (1, "Character selection"), (0, "Saving and loading"), (0, "Characters"), (0, "Forces of evil"),
    (0, "New in this port"), (1, "Impossible"), (1, "Extra heroes"), (1, "Co-op"), (1, "Versus"), (1, "Find the Shield"),
    (1, "Survival and extras"), (1, "Cheats and languages"), (1, "Trophies"), (0, "Settings and trouble"), (0, "Credits"),
]


def contents(im, d):
    where = {}
    for i, p in enumerate(PAGES):
        for name in [p["title"]] + [b[1] for b in p["blocks"] if b[0] == "h"] + ([p["chapter"]] if p.get("chapter") else []):
            where.setdefault(name.lower(), i + 2)
    half = (len(CONTENTS) + 1) // 2
    for i, (level, name) in enumerate(CONTENTS):
        col, row = i // half, i % half
        x = X0 + col * 418 + (26 if level else 0)
        y = TOP + 8 + row * 31
        f = F_SMALL if level else F_BOLD
        fill = INK if level else SECTION["start"]
        text = name.upper()
        d.text((x, y + (5 if level else 0)), text, font=f, fill=fill)
        n = str(where.get(name.lower(), "?"))
        end = X0 + col * 418 + 380
        d.text((end - F_BOLD.getlength(n), y), n, font=F_BOLD, fill=INK)
        dx = x + f.getlength(text) + 10
        while dx < end - F_BOLD.getlength(n) - 10:
            d.ellipse((dx, y + 19, dx + 2, y + 21), fill=DIM)
            dx += 9


def P(sec, title, blocks, pic=None, **more):
    p = {"sec": sec, "title": title, "blocks": blocks, "pic": pic}
    p.update(more)
    return p


# ---- the words ----
PAGES = [
    P("start", "Contents", [], custom=contents),

    # -- the printed manual's chapters --
    P("start", "Starting the game", [
        ("h", "PlayStation Vita system"),
        ("n", "1", "Install the bubble \"The Two Towers\" from LOTR.vpk with VitaShell."),
        ("n", "2", "Copy your own disc's files to ux0:data/lotr on the memory card, the films into its video folder. The port holds none of the game's files."),
        ("n", "3", "Make sure the shader compiler is at ur0:data/libshacccg.suprx."),
        ("n", "4", "Start the bubble. Choose a language on the title screen."),
        ("n", "5", "With no saved game the prologue begins at once: Isildur before Mount Doom."),
        ("n", "6", "Follow the screen, and this manual for the rest."),
    ], ("2.9", 0.5)),
    P("start", "Command reference", [], custom=vita(
        [("L button", "", "L"), ("directional buttons", "(D-pad)", "DPAD"), ("left stick", "", "LS"), ("PS button", "", "PS")],
        [("R button", "", "R"), ("Triangle button", "", "T"), ("Circle button", "", "O"), ("Cross button", "", "X"), ("Square button", "", "S"),
         ("right stick", "", "RS"), ("SELECT / START", "", "START")],
        "PlayStation Vita system configuration")),
    P("start", "Complete game controls", [], custom=vita(
        [("Ranged weapon", "L (hold), Cross fires", "L"), ("Jump back", "D-pad down", "DOWN"), ("Move", "left stick", "LS")],
        [("Killing move", "R", "R"), ("Fierce attack", "Triangle", "T"), ("Knock back", "Circle", "O"), ("Speed attack", "Cross", "X"),
         ("Parry", "Square", "S"), ("Turn the view", "right stick", "RS"), ("Pause / resume", "START", "START")],
        "Game controls")),
    P("start", "Game controls", [
        ("t", "Speed Attack", "{X} button"),
        ("t", "Fierce Attack", "{T} button"),
        ("t", "Knock Back", "{O} button"),
        ("t", "Parry", "{S} button"),
        ("t", "Killing Move", "{R} button"),
        ("t", "Jump Back", "{D-PAD} down"),
        ("t", "Equip Ranged Weapon", "{L} button (hold)"),
        ("t", "Fire Ranged Weapon (while equipped)", "{X} button (release to fire)"),
        ("t", "Turn the view", "right stick"),
    ], chapter="Complete game controls"),
    P("start", "The moves", [
        ("row", "Speed attack", "A very fast cut at your enemy.", 240),
        ("row", "Fierce attack", "A heavy blow, the one that breaks even a strong shield.", 240),
        ("row", "Ranged weapons", "Hold {L} to ready the bow (Gimli: throwing axes) and aim with the left stick. A small light shows over the enemy you are aiming at. Hold {X} longer for a stronger shot.", 240),
        ("row", "Killing move", "Ends an enemy who lies on the ground.", 240),
        ("row", "Parry", "Turns aside blows and arrows when timed well.", 240),
        ("row", "Knock back", "Shoves enemies away to spoil their attacks.", 240),
        ("row", "Jump back", "A leap backwards out of harm's way.", 240),
    ], chapter="Complete game controls"),
    P("start", "Basic combination moves", [
        ("p", "Your character begins the game with two simple combinations."),
        ("t", "Three hit Speed Combo", "{X} button, {X} button, then {X} button"),
        ("t", "Double hit Fierce Combo", "{T} button, then {T} button"),
        ("p", "Many advanced moves can be bought as skill upgrades. Some, done well, hurt every enemy close by and often throw them down."),
        ("t", "Linked Attack", "a successful Parry, then {X} button, then {R} button"),
        ("t", "Shoulder Rush", "{X} button, then {O} button"),
        ("t", "Devastating Attack", "{T} button (hold and release)"),
        ("note", "NOTE: These attacks must be bought before they can be used."),
    ], chapter="Complete game controls"),
    P("start", "Advanced moves", [
        ("row", "Linked attack", "Kills an enemy at once, but has to begin with a parry that lands.", 270),
        ("row", "Shoulder rush", "A charge that drives enemies to the ground.", 270),
        ("row", "Devastating attack", "Hold {T}. It takes time, and your character stands in place while the power builds. When it is full, let go.", 270),
        ("gap", 6),
        ("p", "Upgrading your skills makes you better in battle and earns more experience too. Each character learns his own combinations (see Skill upgrades)."),
    ], ("3.8", 0.52), chapter="Complete game controls"),
    P("start", "Menu/navigation controls", [
        ("t", "Highlight menu items", "{D-PAD} up and down, or the left stick"),
        ("t", "Cycle choices / Move sliders", "{D-PAD} left and right"),
        ("t", "Select / Go to next screen", "{X} button"),
        ("t", "Return to previous screen", "{O} button"),
        ("t", "Help", "{S} button"),
        ("t", "Skip a film or a scene", "{X}, {O} or {START}"),
        ("gap", 4),
        ("i", "On the Vita Circle goes back, where the PlayStation 2 pad had Triangle."),
    ], chapter="Complete game controls"),

    P("world", "The legend of the Ring", [
        ("p", "It began when the great rings were made."),
        ("p", "Three went to the Elves, the wisest and fairest of all. Seven went to the Dwarf lords in their mountain halls. Nine went to Men, who want power above everything."),
        ("p", "Each ring carried the strength to rule its people. But all of them were deceived, for one more ring was made."),
        ("p", "In Mordor, in the fires of Mount Doom, the Dark Lord Sauron secretly forged a master ring to command the rest, and put into it his cruelty, his malice and his will to rule all life."),
    ], ("1.0", 0.4)),
    P("world", "The One Ring", [
        ("p", "A plain gold band, and the most powerful thing in Middle-earth. Whoever puts it on cannot be seen, but using it draws the eye of Sauron, who sends his creatures to take it back."),
        ("p", "It corrupts. It breeds greed and a hunger for power, and though it lengthens its keeper's life, in the end it can turn a hobbit into a wretched monster."),
        ("p", "Sauron forged it thousands of years ago and had nearly mastered Middle-earth when it was cut from his hand in battle. He has hunted it ever since."),
        ("p", "It can only be destroyed where it was made, in the chasm of Mount Doom. Frodo, who resists it better than most, offers to carry it there."),
    ], ("1.2", 0.42), chapter="The legend of the Ring"),
    P("world", "Middle-earth", [
        ("p", "For the most part a pleasant land, where Hobbits, Men, Elves and Dwarves live at peace for all their differences. Lately a darkness is rising."),
        ("row", "Hobbits", "Small folk with big hairy feet, at home in the farmland of the Shire, in houses under the ground. Never known for courage, until Frodo's journey.", 150),
        ("row", "Men", "Brave but not wholly to be trusted, and easily led by what they want. Aragorn shows the best of them.", 150),
        ("row", "Elves", "Graceful and undying unless they fall in battle, with the calm of long ages. Legolas is a prince among them, keen-eyed and deadly with a bow.", 150),
        ("row", "Dwarves", "Short, strong and gruff, masters of tunnel and mine, and fast friends once won. Gimli's axe frightens far bigger enemies.", 150),
    ], chapter="The legend of the Ring"),
    P("world", "The Fellowship", [
        ("p", "Gandalf learns what the ring in Frodo's keeping really is and urges him to leave the Shire. With Sauron's hunters behind him Frodo slips past the Ringwraiths and reaches Rivendell, the stronghold of the Elves."),
        ("p", "There the leaders of Middle-earth hold council. The Ring must go to Mount Doom and be unmade. After some argument, and a stout but useless blow of Gimli's axe, Frodo takes the burden."),
        ("p", "Gandalf, Aragorn, Legolas, Gimli, Boromir, Sam, Merry and Pippin go with him to guard him: the Fellowship of the Ring."),
    ], ("3.2", 0.62, 300), chapter="The legend of the Ring"),

    P("play", "Getting started", [
        ("p", "The game follows the first two films closely. The Ring is in your friend's hands now, and the choices are yours: which character, which tactics against the armies of Sauron and Saruman. Choose with care, and never drop your guard."),
        ("b", "To start a new game, select NEW GAME from the Main menu."),
        ("h", "Main menu"),
        ("row", "New game", "a new journey with fresh characters", 200),
        ("row", "Load game", "go on with a saved adventure", 200),
        ("row", "Options", "change the game's settings", 200),
        ("row", "Credits", "the game's makers", 200),
        ("row", "Versus, Co-op", "new in this port: see their pages", 200),
    ], ("m.0x16", 0.45, 250)),
    P("play", "Options menu", [
        ("p", "Sound levels, subtitles and difficulty for the whole game."),
        ("row", "Music volume", "a slider for the music", 220),
        ("row", "Game volume", "a slider for everything else", 220),
        ("row", "Subtitles", "ON or OFF", 220),
        ("row", "Extras", "where the consoles had vibration: Characters, Films, Survival and Cheats", 220),
        ("row", "Difficulty", "EASY, NORMAL, EXPERT or IMPOSSIBLE", 220),
        ("b", "{D-PAD} up and down highlights an option, left and right changes it."),
        ("b", "{O} accepts the settings and leaves the menu."),
    ], chapter="Getting started"),
    P("play", "Pause menu", [
        ("b", "To pause the game in mid-battle, press {START}."),
        ("b", "To resume, press {START} again."),
        ("gap", 6),
        ("row", "Options", "Straight to the Options menu without leaving the battle.", 240),
        ("row", "Exit to menu", "Quit the battle and go to the Mission Selection screen.", 240),
        ("row", "Show upgrades", "Your bought skills and the buttons for each.", 240),
    ], ("3.3", 0.5), chapter="Getting started"),

    P("play", "Playing the game", [
        ("p", "Middle-earth is safe for no man, elf, dwarf or hobbit any more. Sauron's armies threaten to roll over everything, and it falls to you to stop them."),
    ], shot=("play", 430, [("HEALTH", "L", 0.10, 0.065), ("EXPERIENCE\nMETER", "L", 0.073, 0.72), ("SKILL METER", "L", 0.073, 0.86),
                           ("CRUCIAL BATTLE\nINFORMATION", "R", 0.76, 0.07), ("RANGED\nWEAPON", "R", 0.92, 0.86)])),
    P("play", "Gameplay screen", [
        ("row", "Health gauge", "Let it run dry and you are dead. Parrying and jumping back keep what you have; walking over potions brings some back.", 250),
        ("row", "Experience meter", "Fill it to the top to gain a level.", 250),
        ("row", "Skill meter", "Every kill earns experience and upgrade points, and is rated Fair, Good, Excellent or Perfect. The higher the meter, the better the rating and the more points. Advanced combinations and not being hit fill it.", 250),
        ("gap", 2),
        ("p", "At Perfect, for a short time, all your attacks do more harm and each kill is worth twice the experience."),
    ], chapter="Playing the game"),
    P("play", "Gameplay screen", [
        ("row", "Missile weapon", "How many arrows are left in your quiver (throwing axes, if you play Gimli).", 280),
        ("row", "Crucial information", "One or more gauges can appear at the top right. Often they are the health of friends or of something you defend: do not let your friends die, or all is lost. Sometimes they count the enemies left or show an enemy's health.", 280),
    ], ("3.9", 0.4), chapter="Playing the game"),
    P("play", "Mission results screen", [
        ("p", "Shown at the end of each mission: your kills by rating and the experience they earned."),
        ("b", "REPLAY ({D-PAD} left, {X}) plays the mission again."),
        ("b", "CONTINUE takes the experience and goes on to the Skill Upgrades. Any mission can be replayed later from the Mission Selection."),
    ], shot=("results", 400, [("CHARACTER", "L", 0.14, 0.45), ("EXPERIENCE POINTS\nGAINED THIS MISSION", "L", 0.36, 0.73),
                              ("KILL RATINGS", "R", 0.56, 0.52), ("UPGRADE POINTS\nAVAILABLE", "R", 0.76, 0.13), ("SKILL METER", "R", 0.71, 0.42)]),
      chapter="Playing the game"),
    P("play", "Skill upgrades", [
        ("p", "Spend upgrade points on new skills. {D-PAD} up and down highlights one, your character performs it, and its price stands beside it."),
        ("p", "To buy: highlight the skill, check you have the points, press {X} and confirm with YES."),
    ], shot=("upgrades", 400, [("CHARACTER", "L", 0.13, 0.45), ("SKILL UPGRADES", "L", 0.24, 0.60), ("HIGHLIGHTED SKILL\nDESCRIPTION", "L", 0.30, 0.83),
                               ("CURRENT LEVEL", "R", 0.42, 0.13), ("CURRENT UPGRADE\nPOINTS", "R", 0.78, 0.13), ("DEMONSTRATION", "R", 0.63, 0.48),
                               ("BUTTON\nCOMBINATION", "R", 0.68, 0.81)]),
      chapter="Playing the game"),
    P("play", "Mission selection", [
        ("p", "Choose any unlocked battle on your way toward Mordor. Winning a battle, or raising a character's level, unlocks more: interviews, secret missions, even a secret character."),
        ("b", "{D-PAD} highlights a mission or an extra, {X} selects it."),
    ], shot=("map", 400, []), chapter="Playing the game"),
    P("play", "Character selection", [
        ("p", "Choose a worthy character for the next mission."),
        ("n", "1", "{D-PAD} left and right highlights a character."),
        ("n", "2", "{X} selects him. {X} again begins the battle."),
    ], shot=("select", 400, []), chapter="Playing the game"),
    P("play", "Saving and loading", [
        ("p", "A game can be saved at the end of any mission and loaded from the Main menu. One saved game holds the adventures of every character played in it. It is kept on the memory card in ux0:data/lotr."),
        ("h", "To save a game"),
        ("n", "1", "Select CONTINUE on the Skill Upgrades screen."),
        ("n", "2", "Asked whether to save, select YES, choose a place and confirm."),
        ("h", "To load a game"),
        ("n", "1", "Select LOAD GAME from the Main menu."),
        ("n", "2", "Highlight the game and press {X}. It opens at the Mission Selection."),
    ]),

    P("world", "Characters", [
        ("p", "The fate of Middle-earth rests with a few who chose to help Frodo. Four can be played: Aragorn, Legolas, Gimli, and a secret character to unlock."),
        ("h", "Aragorn"),
        ("p", "Men are held to be weak, since Isildur cut the Ring from Sauron's hand and then would not destroy it. Aragorn can mend that name. A ranger, skilled with sword and many weapons, known as Strider; few know him as Arathorn's son and the rightful king of Gondor."),
    ], ("3.8", 0.52)),
    P("world", "Legolas and Gimli", [
        ("h", "Legolas"),
        ("p", "A prince of the Elves, deadly with his bow and wise in the ways of the wild. Sharp of eye and ear, ageless, but not safe from a blade."),
        ("h", "Gimli"),
        ("p", "A stubborn dwarf who makes up in strength and courage what he lacks in height. Fearless with his axe in hand, slow to befriend, and in the end the unlikely friend of an elf."),
    ], ("3.2", 0.62, 300), chapter="Characters"),
    P("world", "Frodo and Gandalf", [
        ("h", "Frodo"),
        ("p", "The Ringbearer: a brave hobbit whose wits keep him alive. His uncle Bilbo left him the Ring and its troubles, and he has offered to carry it to Mount Doom."),
        ("h", "Gandalf"),
        ("p", "Gandalf the Grey, known and honoured everywhere as a wizard and a wise man. Able with staff and sword, stronger still in his spells, and a guide to Frodo. He will not carry the Ring himself."),
    ], ("2.1", 0.5), chapter="Characters"),

    P("world", "Forces of evil", [
        ("p", "No warrior takes these creatures lightly. Learn their ways: their weaknesses are your only hope."),
        ("h", "Cave troll"),
        ("p", "Big, slow-witted and dangerous. Its strength is a legend, it is quicker than it looks, and its hide is thick. It thinks badly and hates the sun."),
        ("h", "Orcs"),
        ("p", "Sauron's foot soldiers, found all over Middle-earth. A little over five feet tall and deadly in numbers, with blades and with bows."),
    ], ("1.6", 0.55)),
    P("world", "Lurtz and the Ringwraiths", [
        ("h", "Lurtz"),
        ("p", "At Amon Hen the Fellowship fights the Uruk-hai for Frodo. Lurtz, their leader, is bigger and fiercer than the rest."),
        ("h", "Ringwraiths (Nazgul)"),
        ("p", "Nine riders in black, once great kings, turned to wraiths by the rings Sauron gave them. They are wholly his, and he sends them wherever the Ring may be."),
    ], ("2.5", 0.5), chapter="Forces of evil"),
    P("world", "Saruman and Sauron", [
        ("h", "Saruman the White"),
        ("p", "Once Gandalf's friend and counsellor, now Sauron's ally. His fortress at Isengard breeds his own army, the Uruk-hai. To come away alive from meeting him is a victory."),
        ("h", "Sauron"),
        ("p", "The Dark Lord has had no body since Isildur cut the Ring from his hand three thousand years ago. He grows stronger by the hour, and with the Ring he would take shape again."),
    ], ("2.6", 0.45), chapter="Forces of evil"),
    P("world", "Uruk-hai, Wargs, the Watcher", [
        ("h", "Uruk-hai"),
        ("p", "Saruman's cross of Men and Orcs: bigger, stronger, faster, and untroubled by sunlight. They fight with blades, bows and pikes."),
        ("h", "Wargs"),
        ("p", "Huge wolf-like hunters, ridden by Orcs in Saruman's war on Rohan."),
        ("h", "The Watcher"),
        ("p", "The many-armed thing that waits in the water before the gate of Moria."),
    ], ("3.7", 0.5), chapter="Forces of evil"),

    # -- what this port adds --
    P("new", "New in this port", [
        ("b", "Wide screen at the Vita's own resolution, with smoothed edges."),
        ("b", "Impossible: a fourth difficulty."),
        ("b", "Seven extra heroes after Isildur."),
        ("b", "Co-op for two to four heroes."),
        ("b", "Versus: Deathmatch, Find the Shield, Troll Battle, Team Deathmatch and Free-for-all."),
        ("b", "Survival, a character viewer, all the films, and the cheats as switches."),
        ("b", "38 languages beside English, and 91 trophies with a platinum."),
        ("i", "Co-op and Versus are still being worked on."),
    ], ("3.6", 0.3)),
    P("new", "Impossible", [
        ("p", "Right of Expert when you start a new game, and in the options. It is Expert with one more rule:"),
        ("b", "A blow on a hero with more than half his health leaves him with half at most. It never fells him."),
        ("b", "A blow on a hero with half or less fells him."),
        ("p", "So any enemy's second blow is the end, until a potion lifts you over half again."),
        ("p", "It is kept with the options, not in the saved game: while it is on, every saved game of Expert plays on Impossible."),
    ], ("3.5", 0.45), chapter="New in this port"),
    P("new", "Extra heroes", [
        ("p", "Once Isildur is unlocked, go {RIGHT} from him on the Character Selection: Boromir, Gandalf, Frodo, Lurtz, Elrond, the Berserker and Sauron."),
        ("b", "Each plays with Isildur's levels and moves, drawn as himself with his own weapons, stance and blows."),
        ("b", "Each starts at level 1 and keeps his own experience and upgrades."),
        ("b", "Gandalf and Sauron loose a bolt of light for an arrow, Frodo and the Berserker throw stones, Lurtz has his own bow."),
        ("i", "After the Extra Heroes mod by The128ReBits."),
    ], ("3.0", 0.5), chapter="New in this port"),
    P("new", "Co-op", [
        ("p", "Main menu, Co-op, then New Game or Load Game. Other heroes play the story's missions beside you."),
        ("row", "Players", "2, 3 or 4", 230),
        ("row", "Player 2, 3, 4", "who each is drawn as: \"As player 1\", another hero, or one of the cast", 230),
        ("row", "Player icons", "P1, P2 ... over the heroes", 230),
        ("row", "Camera zoom", "how far the view draws back as you part", 230),
        ("row", "Player 2, 3, 4 is", "Automatic, Bot or Controller", 230),
        ("p", "A fallen friend stands again beside player 1 after eight seconds with half his health. The mission is lost only when player 1 falls."),
    ], chapter="New in this port"),
    P("new", "Who plays the others", [
        ("p", "The Vita has one set of buttons, so on the handheld the other heroes are bots. On a PS TV, extra controllers can take them."),
        ("row", "Automatic", "that player's controller when one is connected, else the bot", 180),
        ("row", "Bot", "always the bot", 180),
        ("row", "Controller", "a controller only", 180),
        ("gap", 4),
        ("p", "In co-op a bot keeps near player 1 and fights whatever comes close. In Versus it comes for you, guards, and takes to its bow now and then."),
        ("i", "Extra controllers have not been tested on real hardware yet."),
    ], ("3.4", 0.5), chapter="New in this port"),
    P("new", "Versus", [
        ("p", "Main menu, Versus. Set the rows with {D-PAD} left and right, then Start Match."),
        ("row", "Mode", "the kind of match: see the next pages", 220),
        ("row", "Player 1 to 4", "the four heroes or seventeen of the game's other characters: Gandalf, Saruman, a Ringwraith, the cave troll ...", 220),
        ("row", "Arena", "twelve of the missions' places, without their story", 220),
        ("row", "Rounds to win", "first to 3, 5 or 7", 220),
        ("p", "A round starts with a countdown, everyone on the same health, and ends when one side is left standing. Nothing of a match is saved."),
    ], chapter="New in this port"),
    P("new", "Versus: the modes", [
        ("row", "Deathmatch", "One against one.", 260),
        ("row", "Team Deathmatch", "Players 1 and 3, orange, against 2 and 4, red. A team-mate's blow does not land.", 260),
        ("row", "Free-for-all", "Three or four, each for himself.", 260),
        ("row", "Troll Battle", "Cave trolls with far more health, two or four of them, in Balin's Tomb or on Amon Hen.", 260),
        ("row", "Find the Shield", "Two players and one shield: see the next page.", 260),
        ("gap", 4),
        ("p", "With more than two players each hero's health is shown under his mark, and players 3 and 4 have small swords under the first two."),
    ], chapter="Versus"),
    P("new", "Find the Shield", [
        ("p", "A shield lies somewhere in the arena. The line at the top says how far it is and which way; the word SHIELD stands over it."),
        ("b", "Until somebody walks onto it, no blow counts."),
        ("b", "Its carrier strikes a third harder. SHIELD shows over his mark."),
        ("b", "Fell the carrier: one point, and the shield lies somewhere new."),
        ("b", "The carrier fells you: two points, and he keeps it."),
        ("b", "A shield nobody reaches for a while moves."),
        ("p", "The first to the \"Rounds to win\" number takes the match."),
    ], ("3.1", 0.5), chapter="Versus"),
    P("new", "In the arena", [
        ("row", "Pickups", "Each round health lies in the middle and arrows to either side, for whoever gets there first.", 170),
        ("row", "Bows", "Ten arrows a round, one shot a second at most. A shot flies straight: step aside.", 170),
        ("row", "Enemies", "Amon Hen, Fangorn, the Plains of Rohan, the Breached Wall and the Hornburg Courtyard hold up to eight orcs and Uruk-hai who fight whoever is near. The slain stay down for the match.", 170),
        ("row", "Shield orc", "Play as the \"Orc with shield\" and every blow on you is halved until the shield breaks: six blows, a heavy one counts twice.", 170),
    ], chapter="Versus"),
    P("new", "Survival and extras", [
        ("p", "All under Options, Extras."),
        ("row", "Survival", "Endless waves on the floor of Orthanc, each bigger and tougher, a troll every fifth. Some health and arrows return after each. Your best is kept.", 190),
        ("row", "Characters", "All 49 of the game's figures with their weapons and movements. {D-PAD} left and right who, up and down which movement, sticks to turn and zoom.", 190),
        ("row", "Films", "Every film in the story's order, then the disc's extras.", 190),
    ], ("1.8", 0.45), chapter="New in this port"),
    P("new", "Cheats and languages", [
        ("h", "Cheats"),
        ("p", "Options, Extras, Cheats: the game's thirteen codes as switches. Five stay on until switched off. The rest (health, arrows, experience, skills) are used from the pause menu inside a mission. \"Replay finished levels\" lets you choose a finished mission again at once."),
        ("h", "Languages"),
        ("p", "The title screen asks for one of 38 languages beside English: {D-PAD} left and right, then {X}. {O} on the main menu comes back to it. Texts, subtitles and spoken lines change; the films speak English with subtitles."),
    ], chapter="New in this port"),
    P("new", "Trophies", [
        ("p", "91 trophies, with the NoTrpDrm plugin installed."),
        ("b", "The platinum needs 21: the story's missions, the heroes and their levels."),
        ("b", "Impossible has three of its own."),
        ("b", "The rest are for the extra heroes, co-op, Versus, Find the Shield, Troll Battle, Team Deathmatch and Free-for-all."),
        ("p", "A Versus match gives no story trophies and a story mission gives no match trophies."),
        ("i", "The names and tasks follow the achievements of TooTawersRecomp."),
    ], ("2.5", 0.2), chapter="New in this port"),

    P("more", "Settings and trouble", [
        ("p", "{SELECT} shows or hides the frames-per-second number."),
        ("p", "A text file ux0:data/lotr/game.txt can hold words that change how the program runs. Normally there is none. Two that are useful:"),
        ("row", "LOTR_MSAA=0", "plain edges, a little faster (2: lighter smoothing)", 220),
        ("row", "back-touch", "the back panel's right half jumps back", 220),
        ("h", "When something goes wrong"),
        ("p", "The program writes ux0:data/lotr/game-log.txt, and keeps the one before. Send it with a photo of what looked wrong."),
        ("i", "The Vita has no motors, so there is no vibration."),
    ]),
    P("more", "Credits", [
        ("p", "The Towers Rebuilt is a port written in C by maxxieheart, with this fork's additions. It is not made or endorsed by the game's publisher, and this manual is the port's own."),
        ("b", "TooTawersRecomp by Gumpolas and contributors: the reference, and the model for co-op, Versus and the achievements."),
        ("b", "The128ReBits: the Extra Heroes idea and bone tables, the HD texture pack, the language tools."),
        ("b", "VitaSDK, vitaGL and NoTrpDrm by Rinnegatamante, CapUnlocker by GrapheneCt, VitaShell by TheFloW."),
        ("i", "The Lord of the Rings: The Two Towers is the property of its owners. You need your own copy of the game. The full credits are in the project's README."),
    ]),
]


def png8(im, path):
    im.convert("RGB").quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).save(path, "PNG", optimize=True)


def main():
    global SHOTS
    out = os.path.join(sys.argv[1], "manual")
    SHOTS = sys.argv[sys.argv.index("--shots") + 1] if "--shots" in sys.argv else os.path.join(sys.argv[1], "..", "manual_shots")
    if not os.path.isdir(SHOTS):
        print("  no pictures of the game's screens (tools/vita_manual_shots.sh makes them): %s" % SHOTS)
        SHOTS = None
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        if f.endswith(".png"):
            os.remove(os.path.join(out, f))
    made = [cover()] + [page(i + 2, p) for i, p in enumerate(PAGES)]
    size = 0
    for i, im in enumerate(made):
        path = os.path.join(out, "%03d.png" % (i + 1))
        png8(im, path)
        size += os.path.getsize(path)
    print("%d pages in %s, %.1f MB" % (len(made), out, size / 1e6))
    if "--sheet" in sys.argv:       # (for looking at them all at once)
        cols = 5
        rows = (len(made) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * 480, rows * 272))
        for i, im in enumerate(made):
            sheet.paste(im.resize((480, 272), Image.LANCZOS), ((i % cols) * 480, (i // cols) * 272))
        sheet.save(sys.argv[sys.argv.index("--sheet") + 1])


if __name__ == "__main__":
    main()
