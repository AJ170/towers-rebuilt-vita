"""The translated texts for the data folder: lang/de.txt, fr.txt, es.txt, it.txt.

    python -I tools/lang_files.py <output folder> [recomp folder] [disc folder]

Out of the community's translations in Gumpolas' TooTawersRecomp (twotowers/lang/<code>/text.txt, MIT, docs/third-party.md). They carry
no game text: each is found by the FNV-1a hash of the English text's UTF-16 bytes. Added here, from the user's own discs: the PS2
texts that differ from the Xbox's only by the buttons' names (the Vita shows those): the Xbox's translation with the Vita's buttons.
Output: "<hash, 8 hex digits><TAB><text>", sorted by the hash, UTF-8, only letters the game's own fonts have. Not in git.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)) + "/formats")
import bfutil  # noqa: E402
import text  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TRIANGLE = {"de": "Dreieck", "fr": "Triangle", "es": "Triángulo", "it": "Triangolo"}
TRIGGER = {"de": "den linken Trigger", "fr": "la gâchette gauche", "es": "el gatillo izquierdo", "it": "il grilletto sinistro"}

SHORT = {
    "de": {7: "Nochmal", 69: "Spiel speichern", 70: "Spiel laden"},
    "fr": {47: "Musique :", 50: "Jeu :", 46: "Voix :", 69: "Sauvegarder", 70: "Charger une partie", 401: "Expérience :"},
    "es": {47: "Música:", 50: "Juego:", 46: "Voces:", 69: "Guardar partida", 70: "Cargar partida", 53: "Elige la partida:", 401: "Experiencia:"},
    "it": {69: "Salva partita", 70: "Carica partita", 53: "Scegli la partita:", 401: "Esperienza:"},
}


def key(s):
    h = 0x811C9DC5
    for c in s.encode("utf-16-le"):
        h = ((h ^ c) * 0x01000193) & 0xFFFFFFFF
    return h


def strings(path):
    _, assets = bfutil.read_bundle(path)
    return [text.strings(bytes(a.data)) for a in assets if a.tag == 900][0]


def buttons(t, code):
    t = t.replace(TRIGGER[code], "L")
    t = re.sub(r"(?<=[ ])A(?=[ ,.\-]|$)", "X", t)
    return re.sub(r"(?<=[ ])Y(?=[ ,.\-]|$)", TRIANGLE[code], t)


def main():
    out = sys.argv[1]
    recomp = sys.argv[2] if len(sys.argv) > 2 else ROOT + "/recomp"
    disc = sys.argv[3] if len(sys.argv) > 3 else ROOT + "/disc"
    xb, ps = strings(disc + "/xbox/UI/startup.BFF"), strings(disc + "/ps2/files/UI/STARTUP.BFF")
    os.makedirs(out, exist_ok=True)
    for code in ("de", "fr", "es", "it"):
        t = {}
        for line in open("%s/twotowers/lang/%s/text.txt" % (recomp, code), encoding="utf-8").read().splitlines():
            m = re.match(r"G([0-9A-F]{8})\t(.*)$", line)
            if m:
                t[int(m[1], 16)] = m[2]
        for i, s in ps.items():
            x = xb.get(i)
            if key(s) in t or not x or key(x) not in t or "MEMORY CARD" in s or "Memory Card" in s:
                continue
            if i == 802:        # (the PS2 has its three sentences in two)
                a, b = re.split(r"(?<=[.]) +", t[key(x)], maxsplit=1)
                t[key(s)], t[key(ps[803])] = buttons(a, code), buttons(b, code)
            elif i != 230:
                t[key(s)] = buttons(t[key(x)], code)
        # (the options' rows have less room for their names)
        for i, s in SHORT.get(code, {}).items():
            t[key(xb[i])] = s
        with open("%s/%s.txt" % (out, code), "w", encoding="utf-8", newline="\n") as f:
            for k in sorted(t):
                f.write("%08x\t%s\n" % (k, t[k].replace("œ", "oe").replace("Œ", "Oe")))
        print(code, len(t), "texts")


main()
