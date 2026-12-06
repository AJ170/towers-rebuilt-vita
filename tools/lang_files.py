"""The translated texts for the data folder: lang/index.txt and, for each language, lang/<code>.txt and lang/<code>.glyphs.

    python -I tools/lang_files.py <output folder> [recomp folder] [disc folder]

Out of the community's translations in Gumpolas' TooTawersRecomp (twotowers/lang/<code>/, MIT, docs/third-party.md): every pack
there (38 languages beside English). They carry no game text: each is found by the FNV-1a hash of the English text's UTF-16 bytes.

A pack's game.txt has each text in the game's own character codes: the letters the game's fonts have as they are (32 - 255), the
others as codes from 0xE000 on, whose pictures are in the pack's glyphs.bin for each of the game's four font sizes (the format:
src/platform/hud_gl.c). So a language needs no font of the port's own, and Arabic, Hindi and Thai come already joined up.

Added here, from the user's own discs: the PS2 texts that differ from the Xbox's only by the buttons' names (the Vita shows those):
the Xbox's translation with the Vita's buttons. German, French, Spanish and Italian have the words for it below; in the other
languages the letters "A" and "Y" are changed where they are plainly the button (as often in the translation as in the English).

Output, none of it in git:
  index.txt       a line a language, in the order they are offered: code, "rtl" or "-", the spoken lines' prefix on the Xbox disc
                  or "-", the name in English, the name in its own letters (the game's codes) - separated by tabs
  <code>.txt      "<hash, 8 hex digits><TAB><text>", sorted by the hash, UTF-8
  <code>.glyphs   the pack's glyphs.bin as it is
  names.glyphs    tools/lang/names.glyphs as it is: the title's pictures of the names not in Latin letters
"""
import json
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/formats")
import bfutil  # noqa: E402
import text  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TRIANGLE = {"de": "Dreieck", "fr": "Triangle", "es": "Triángulo", "it": "Triangolo"}
TRIGGER = {"de": "den linken Trigger", "fr": "la gâchette gauche", "es": "el gatillo izquierdo", "it": "il grilletto sinistro"}
VOICE = {"de": "DE_", "fr": "FR_", "es": "ES_", "es-419": "ES_", "it": "IT_"}

SHORT = {
    "de": {7: "Nochmal", 69: "Spiel speichern", 70: "Spiel laden"},
    "fr": {47: "Musique :", 50: "Jeu :", 46: "Voix :", 69: "Sauvegarder", 70: "Charger une partie", 401: "Expérience :"},
    "es": {47: "Música:", 50: "Juego:", 46: "Voces:", 69: "Guardar partida", 70: "Cargar partida", 53: "Elige la partida:", 401: "Experiencia:"},
    "it": {69: "Salva partita", 70: "Carica partita", 53: "Scegli la partita:", 401: "Esperienza:"},
}

# the names in English: what the title shows for a language whose own letters are not loaded
ENGLISH = {
    "fr": "French", "de": "German", "es": "Spanish (Spain)", "es-419": "Spanish (Latin America)", "it": "Italian",
    "pt-BR": "Portuguese (Brazil)", "pt-PT": "Portuguese (Portugal)", "nl": "Dutch", "sv": "Swedish", "da": "Danish",
    "nb": "Norwegian", "fi": "Finnish", "pl": "Polish", "cs": "Czech", "sk": "Slovak", "hu": "Hungarian", "ro": "Romanian",
    "hr": "Croatian", "tr": "Turkish", "el": "Greek", "bg": "Bulgarian", "ru": "Russian", "uk": "Ukrainian", "vi": "Vietnamese",
    "id": "Indonesian", "ja": "Japanese", "ko": "Korean", "zh-Hans": "Chinese (Simplified)", "zh-Hant": "Chinese (Traditional)",
    "th": "Thai", "hi": "Hindi", "he": "Hebrew", "ar": "Arabic", "cy": "Welsh", "ang": "Old English",
    "ang-Runr": "Old English (runes)", "non": "Old Norse", "la": "Latin",
}
# the order when the packs' own list (tools/lang/languages.json) is not there
ORDER = ["de", "fr", "es", "es-419", "it"]


def key(s):
    h = 0x811C9DC5
    for c in s.encode("utf-16-le"):
        h = ((h ^ c) * 0x01000193) & 0xFFFFFFFF
    return h


def strings(path):
    _, assets = bfutil.read_bundle(path)
    return [text.strings(bytes(a.data)) for a in assets if a.tag == 900][0]


def lone(t, letter):
    """the places where a capital stands alone: a button's name"""
    return [m.start() for m in re.finditer(r"(?<![A-Za-zÀ-ÿ])%s(?![A-Za-zÀ-ÿ])" % letter, t)]


def buttons(t, code, english):
    if code in TRIGGER:
        t = t.replace(TRIGGER[code], "L")
        t = re.sub(r"(?<=[ ])A(?=[ ,.\-]|$)", "X", t)
        return re.sub(r"(?<=[ ])Y(?=[ ,.\-]|$)", TRIANGLE[code], t)
    for letter, new in (("A", "X"), ("Y", "Triangle")):
        at = lone(t, letter)
        if at and len(at) == len(lone(english, letter)):
            for i in reversed(at):
                t = t[:i] + new + t[i + 1:]
    return t


def pack(folder):
    t = {}
    name = ""
    for line in open(folder + "/game.txt", encoding="utf-8").read().splitlines():
        m = re.match(r"G([0-9A-F]{8})\t(.*)$", line)
        if m:
            t[int(m[1], 16)] = m[2]
        elif line.startswith("# ") and not name:
            name = line[2:].split(", in the game's characters")[0]
    for line in open(folder + "/game.txt", encoding="utf-8").read().splitlines():
        m = re.match(r"P:([^\t]+)\t(.+)$", line)   # (the recompilation's own menu words, by their English: the port asks for some)
        if m:
            t.setdefault(key(m[1]), m[2])
    return t, own_letters(folder, t, name)


def own_letters(folder, t, name):
    """the language's name in the game's codes, or "" when a letter of it is not known: which code a letter has is seen where a
    text of text.txt (plain letters) and of game.txt are equally long"""
    code = {}
    for line in open(folder + "/text.txt", encoding="utf-8").read().splitlines():
        m = re.match(r"G([0-9A-F]{8})	(.*)$", line)
        g = t.get(int(m[1], 16)) if m else None
        if g and len(g) == len(m[2]):
            for a, b in zip(m[2], g):
                if ord(a) > 0xFF and 0xE000 <= ord(b) < 0xF900:
                    code.setdefault(a, b)
    out = "".join(c if ord(c) <= 0xFF else code.get(c, "?") for c in name)
    joined = any(0x600 <= ord(c) < 0x700 or 0x900 <= ord(c) < 0x980 for c in name)   # (Arabic, Hindi: a letter's form depends on its neighbours)
    return "" if "?" in out or joined else out


def main():
    out = sys.argv[1]
    recomp = sys.argv[2] if len(sys.argv) > 2 else ROOT + "/recomp"
    disc = sys.argv[3] if len(sys.argv) > 3 else ROOT + "/disc"
    packs = recomp + "/twotowers/lang"
    xb, ps = strings(disc + "/xbox/UI/startup.BFF"), strings(disc + "/ps2/files/UI/STARTUP.BFF")
    os.makedirs(out, exist_ok=True)
    order = list(ORDER)
    try:
        order = [c for c in json.load(open(recomp + "/twotowers/tools/lang/languages.json", encoding="utf-8")) if c != "en"]
    except OSError:
        pass
    have = sorted(d for d in os.listdir(packs) if os.path.isfile("%s/%s/game.txt" % (packs, d)))
    codes = [c for c in order if c in have] + [c for c in have if c not in order]
    index = []
    for code in codes:
        t, name = pack("%s/%s" % (packs, code))
        info = open("%s/%s/info.txt" % (packs, code), encoding="utf-8").read()
        for i, s in ps.items():
            x = xb.get(i)
            if key(s) in t or not x or key(x) not in t or "MEMORY CARD" in s or "Memory Card" in s:
                continue
            if i == 802:        # (the PS2 has its three sentences in two)
                parts = re.split(r"(?<=[.。]) *", t[key(x)], maxsplit=1)
                a, b = parts if len(parts) == 2 and parts[1] else (t[key(x)], "")
                t[key(s)], t[key(ps[803])] = buttons(a, code, x), buttons(b, code, x)
            elif i != 230:
                t[key(s)] = buttons(t[key(x)], code, x)
        # (the options' rows have less room for their names)
        for i, s in SHORT.get(code, {}).items():
            t[key(xb[i])] = s
        with open("%s/%s.txt" % (out, code), "w", encoding="utf-8", newline="\n") as f:
            for k in sorted(t):
                f.write("%08x\t%s\n" % (k, t[k]))
        glyphs = "%s/%s/glyphs.bin" % (packs, code)
        if os.path.isfile(glyphs):
            shutil.copyfile(glyphs, "%s/%s.glyphs" % (out, code))
        index.append("%s\t%s\t%s\t%s\t%s" % (code, "rtl" if "rtl=1" in info else "-", VOICE.get(code, "-"),
                                             ENGLISH.get(code, code), name or ENGLISH.get(code, code)))
        print(code, len(t), "texts")
    names = ROOT + "/tools/lang/names.glyphs"      # (the names not in Latin letters as pictures: tools/lang_names.py)
    if os.path.isfile(names):
        shutil.copyfile(names, out + "/names.glyphs")
    with open(out + "/index.txt", "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(index) + "\n")
    print(len(index), "languages")


main()
