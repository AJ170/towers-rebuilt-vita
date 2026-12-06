"""The Vita's bubble and LiveArea, made from the user's discs (never in git):

    LOTR_VIEWER_KEY=1 build/pc/fe_view.exe disc/xbox --screen 17 --all <figures>     the character viewer's figures on magenta
    python tools/vita_livearea.py <figures> build/vita/sce_sys                        then cmake --build build/vita

  sce_sys/icon0.png                   128 x 128, the bubble: the One Ring (the main menu bundle's picture 8)
  sce_sys/livearea/contents/bg.png    840 x 500: the New Game picture, Legolas, Aragorn and Gimli (the main menu bundle's 0x16)
  sce_sys/livearea/contents/startup.png  280 x 158, the start button: the start screen with its title (0x17), the Fellowship from the
                                      character viewer on its two sides
  sce_sys/livearea/contents/template.xml

Both pictures from the GameCube HD pack (disc/hd-pack/GLOS69, tools/hd_pack.py) when it has them, else the disc's own. The Vita wants PNGs
of 256 colours.
"""
import os
import sys

import numpy as np
from PIL import Image, ImageFilter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT + "/tools/formats")
sys.path.insert(0, ROOT + "/tools")
import textures  # noqa: E402

FIGURES = sys.argv[1]
OUT = sys.argv[2]
# the viewer's list: Aragorn (Weathertop) 0, Legolas 4, Gimli 5, Gandalf the Grey 6, Boromir 8, Frodo 9 - in the Fellowship's order here
FELLOWSHIP = [9, 6, 0, 4, 5, 8]


def menu_picture(name):
    for lab, a, buf, t in textures.find_textures(ROOT + "/disc/xbox/UI/mainmenu.BFF"):
        if a.tag == 350 and a.hash == name:
            return np.frombuffer(bytes(textures.decode(buf, t)), np.uint8).reshape(t["h"], t["w"], 4).copy()
    raise SystemExit("main menu picture %d not found" % name)


def sharper(rgba):
    """the HD pack's picture of it, if the pack is there and has it"""
    pack = ROOT + "/disc/hd-pack/GLOS69"
    if not os.path.exists(os.path.join(os.path.dirname(pack), "index.npz")):
        return None
    import hd_pack
    P = hd_pack.Pack(pack)
    i, how = P.find(rgba)
    if i is None:
        return None
    print("  from the HD pack:", P.names[i], "(%s)" % how)
    return P.picture(i)


def png8(im, path, most=400 * 1024):
    """256 colours, at most `most` bytes (softened a little, then fewer colours, only if it is larger). The size is not what kept the
    LiveArea away: an app first installed without one gets none from a later VPK over it - delete the bubble, install fresh"""
    import io
    os.makedirs(os.path.dirname(path), exist_ok=True)
    rgb = im.convert("RGB")
    for colours, blur in ((256, 0), (256, 0.8), (256, 1.2), (192, 1.2), (160, 1.4), (128, 1.4), (128, 1.8), (96, 1.8), (64, 2.0)):
        b = io.BytesIO()
        (rgb.filter(ImageFilter.GaussianBlur(blur)) if blur else rgb).quantize(colours, method=Image.Quantize.MEDIANCUT,
                                                                               dither=Image.Dither.FLOYDSTEINBERG).save(b, "PNG", optimize=True)
        if len(b.getvalue()) <= most:
            break
    open(path, "wb").write(b.getvalue())
    print(path, im.size, colours, "colours, softened", blur, len(b.getvalue()) // 1024, "KB")


def icon():
    ring = menu_picture(8)
    big = sharper(ring) or Image.fromarray(ring).resize((256, 256), Image.LANCZOS)
    a = np.asarray(big.convert("RGBA"))
    ys, xs = np.nonzero(a[..., 3] > 16)
    big = big.crop((xs.min(), ys.min(), xs.max() + 1, ys.max() + 1))
    h = 104
    big = big.resize((max(1, round(big.width * h / big.height)), h), Image.LANCZOS)
    # on black with a dim gold glow round it
    bg = Image.new("RGBA", (128, 128), (0, 0, 0, 255))
    glow = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    glow.paste(Image.new("RGBA", big.size, (200, 140, 40, 255)), ((128 - big.width) // 2, (128 - h) // 2), big)
    glow = glow.filter(ImageFilter.GaussianBlur(9))
    glow.putalpha(glow.getchannel("A").point(lambda v: v * 0.55))
    bg.alpha_composite(glow)
    bg.alpha_composite(big, ((128 - big.width) // 2, (128 - h) // 2))
    png8(bg, OUT + "/icon0.png")


def background():
    pic = menu_picture(0x16)
    big = sharper(pic) or Image.fromarray(pic)
    big = big.convert("RGB")
    k = max(840 / big.width, 500 / big.height)
    big = big.resize((round(big.width * k), round(big.height * k)), Image.LANCZOS)
    top = min(big.height - 500, round(20 * k))          # (their heads near the top: a little off the top, the rest off the bottom)
    left = (big.width - 840) // 2
    png8(big.crop((left, top, left + 840, top + 500)), OUT + "/livearea/contents/bg.png")
    return big


def cut(path):
    """a figure from the viewer's picture on magenta: its own pixels, the edge softened"""
    a = np.asarray(Image.open(path).convert("RGB")).astype(np.int32)
    d = np.abs(a[..., 0] - 255) + a[..., 1] + np.abs(a[..., 2] - 255)          # (how far from magenta)
    alpha = np.clip((d - 40) * 255 // 120, 0, 255).astype(np.uint8)
    rgb = a.astype(np.uint8).copy()
    m = (alpha < 255) & (alpha > 0)                                           # (the rim: magenta taken out of it)
    rgb[m, 0] = np.minimum(rgb[m, 0], rgb[m, 1] + 40)
    rgb[m, 2] = np.minimum(rgb[m, 2], rgb[m, 1] + 40)
    im = Image.fromarray(np.dstack([rgb, alpha]), "RGBA")
    ys, xs = np.nonzero(alpha > 40)
    return im.crop((xs.min(), ys.min(), xs.max() + 1, ys.max() + 1))


def startup():
    """the start screen's picture with its title (the main menu bundle's 0x17), the Fellowship three on each side of the title"""
    W, H = 280, 158
    title = Image.fromarray(menu_picture(0x17)).convert("RGBA")
    title = title.resize((W, round(title.height * W / title.width)), Image.LANCZOS)
    top = (title.height - H) // 2
    base = title.crop((0, top, W, top + H))
    figs = [cut("%s/%03d.bmp" % (FIGURES, n)) for n in FELLOWSHIP]
    side = 68                                                                   # (the title's letters begin 70 in from each side; they stand over each other)
    tallest = max(f.height for f in figs)
    k = min((H - 40) / tallest, (side + 26) / max(sum(f.width for f in figs[:3]), sum(f.width for f in figs[3:])))
    figs = [f.resize((max(1, round(f.width * k)), max(1, round(f.height * k))), Image.LANCZOS) for f in figs]
    for half, x0 in ((figs[:3], 2), (figs[3:], W - side + 2)):
        gap = (side - 4 - sum(f.width for f in half)) / 2
        x = float(x0)
        for f in half:
            base.alpha_composite(f, (round(x), H - 4 - f.height))
            x += f.width + gap
    png8(base, OUT + "/livearea/contents/startup.png")


def template():
    path = OUT + "/livearea/contents/template.xml"
    with open(path, "w", newline="\n") as f:
        f.write('<?xml version="1.0" encoding="utf-8"?>\n'
                '<livearea style="a1" format-ver="01.00" content-rev="1">\n'
                '  <livearea-background>\n    <image>bg.png</image>\n  </livearea-background>\n'
                '  <gate>\n    <startup-image>startup.png</startup-image>\n  </gate>\n'
                '</livearea>\n')
    print(path)


icon()
background()
startup()
template()
