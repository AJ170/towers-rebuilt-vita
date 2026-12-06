"""The languages' own names as pictures, for the title's row of languages: tools/lang/names.glyphs.

    python -I tools/lang_names.py

A language whose name is not in Latin letters (Greek, Cyrillic, Hebrew, Arabic, Hindi, Thai, Japanese, Korean, Chinese) cannot be
written with the game's fonts, and its pack's letters are loaded only while it is the language chosen. So the row had its English
name. Here each such name is drawn once, whole, as one picture for each of the game's four font sizes, in the packs' own format
(src/platform/hud_gl.c: "TTG1", kind 0), as the "letter" NAME_CODE + the language's place in NAMES below (fe_gl.c has the
same order); lang_files.py copies the
file to lang/names.glyphs and the title loads it while the row shows (src/platform/fe_gl.c).

The result is kept in git, so this is run only when a name or a font changes. It needs Windows: the names are drawn by GDI+
(System.Drawing, through PowerShell), which joins Arabic's and Hindi's letters, with fonts Windows brings.
"""
import os
import struct
import subprocess
import sys
import tempfile

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME_CODE = 0xF700
# line height, baseline, capitals' top, descenders' bottom (rows from the cell's top; the game's four fonts)
SIZES = [(22, 17, 5, 20), (26, 20, 6, 23), (40, 31, 9, 38), (30, 23, 7, 28)]
SERIF, GOTHIC = "Times New Roman", "Segoe UI"
# code: (its place among the names, the name, the font)
NAMES = {
    "el": (0, "Ελληνικά", SERIF),
    "bg": (1, "Български", SERIF),
    "ru": (2, "Русский", SERIF),
    "uk": (3, "Українська", SERIF),
    "ja": (4, "日本語", "Yu Gothic"),
    "ko": (5, "한국어", "Malgun Gothic"),
    "zh-Hans": (6, "简体中文", "Microsoft YaHei"),
    "zh-Hant": (7, "繁體中文", "Microsoft JhengHei"),
    "th": (8, "ไทย", "Leelawadee UI"),
    "hi": (9, "हिन्दी", "Nirmala UI"),
    "he": (10, "עברית", SERIF),
    "ar": (11, "العربية", SERIF),
    # (Latin letters, but with marks the packs have no letter for: these had their English names too)
    "vi": (12, "Tiếng Việt", SERIF),
    "cs": (13, "Čeština", SERIF),
    "sk": (14, "Slovenčina", SERIF),
}

PS = r"""
Add-Type -AssemblyName System.Drawing
$jobs = Get-Content -Raw -Encoding UTF8 $args[0] | ConvertFrom-Json
foreach ($j in $jobs) {
    $bmp = New-Object System.Drawing.Bitmap 1024, $j.lh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.Clear([System.Drawing.Color]::Black)
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAlias
    $font = New-Object System.Drawing.Font($j.font, [single]$j.em, [System.Drawing.FontStyle]::Bold, [System.Drawing.GraphicsUnit]::Pixel)
    $fam = $font.FontFamily
    $ascent = $j.em * $fam.GetCellAscent([System.Drawing.FontStyle]::Bold) / $fam.GetEmHeight([System.Drawing.FontStyle]::Bold)
    $fmt = [System.Drawing.StringFormat]::GenericTypographic
    $g.DrawString($j.text, $font, [System.Drawing.Brushes]::White, [single]8, [single]($j.bl - $ascent), $fmt)
    $g.Dispose()
    $bmp.Save($j.out, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
}
"""


def main():
    import json
    tmp = tempfile.mkdtemp()
    jobs = []
    for code, (k, name, font) in NAMES.items():
        for lh, bl, cap, desc in SIZES:
            jobs.append({"text": name, "font": font, "lh": lh, "bl": bl, "em": round((desc - cap) * 1.2),
                         "out": "%s\\%d_%d.png" % (tmp, k, lh)})
    with open(tmp + "/jobs.json", "w", encoding="utf-8") as f:
        json.dump(jobs, f, ensure_ascii=False)
    with open(tmp + "/draw.ps1", "w", encoding="utf-8") as f:
        f.write(PS)
    subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", tmp + "\\draw.ps1", tmp + "\\jobs.json"], check=True)
    out = struct.pack("<4sI", b"TTG1", len(SIZES))
    for lh, bl, cap, desc in SIZES:
        out += struct.pack("<II", lh, len(NAMES))
        for code, (k, name, font) in sorted(NAMES.items(), key=lambda e: e[1][0]):
            im = Image.open("%s/%d_%d.png" % (tmp, k, lh)).convert("L")
            box = im.getbbox()
            if not box:
                sys.exit("nothing drawn for %s: is the font %s there?" % (code, font))
            x0, x1 = max(box[0] - 1, 0), min(box[2] + 1, im.width)
            w = x1 - x0
            if w > 255:
                sys.exit("%s is %d wide at %d" % (code, w, lh))
            pix = im.crop((x0, 0, x1, lh)).tobytes()
            out += struct.pack("<HBBHH", NAME_CODE + k, 0, 0, w, w) + pix
    path = ROOT + "/tools/lang/names.glyphs"
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(out)
    print(len(out), "bytes,", len(NAMES), "names")


if __name__ == "__main__":
    main()
