#!/usr/bin/env python3
"""vita_manual_device.py: a clean picture of the Vita for the manual's control pages (tools/vita_manual.py), cut from a labelled
controller guide picture of the user's own (front view on top, labels in orange on a clear ground). The orange labels and their
leader lines are taken out: clear where they lie on the ground, filled in from around them where they cross the console.
The result goes to build/vita/manual_shots/vita.png (never in git); without it the manual draws a plain Vita itself.

  python tools/vita_manual_device.py GUIDE.png [build/vita/manual_shots/vita.png]
"""
import os
import sys

import numpy as np
from PIL import Image


def grow(mask, n):
    for _ in range(n):
        p = np.pad(mask, 1)
        mask = (p[1:-1, 1:-1] | p[:-2, 1:-1] | p[2:, 1:-1] | p[1:-1, :-2] | p[1:-1, 2:] | p[:-2, :-2] | p[:-2, 2:] | p[2:, :-2]
                | p[2:, 2:])
    return mask


def main():
    src = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join("build", "vita", "manual_shots", "vita.png")
    im = Image.open(src).convert("RGBA")
    if im.width != 1800:
        im = im.resize((1800, round(im.height * 1800 / im.width)), Image.LANCZOS)
    a = np.asarray(im, dtype=np.float64)
    r, g, b, al = a[..., 0], a[..., 1], a[..., 2], a[..., 3]
    orange = grow((al > 40) & (r > 120) & (r - b > 60) & (g > b + 20) & (r > g + 10), 3)
    # premultiplied colour and alpha are filled in together: a label on the clear ground ends clear, a line on the console
    # takes the console's colour
    pm = np.dstack((r * al / 255.0, g * al / 255.0, b * al / 255.0, al))
    pm[orange] = 0
    known = ~orange
    for _ in range(600):
        p = np.pad(pm, ((1, 1), (1, 1), (0, 0)), mode="edge")
        avg = (p[:-2, 1:-1] + p[2:, 1:-1] + p[1:-1, :-2] + p[1:-1, 2:]) / 4.0
        pm[orange] = avg[orange]
    al2 = pm[..., 3]
    al2 = np.where(orange, np.where(al2 > 128, 255.0, 0.0), al2)
    rgb = pm[..., :3] * 255.0 / np.maximum(pm[..., 3:4], 1.0)
    res = np.dstack((rgb, al2))
    res = Image.fromarray(np.clip(res + 0.5, 0, 255).astype(np.uint8), "RGBA")
    # the front view is the top third: its box is the solid rows above the first clear band
    solid = (np.asarray(res)[..., 3] > 128)
    rows = solid.sum(axis=1) > 200
    y0 = int(np.argmax(rows))
    y1 = y0
    while y1 < len(rows) and rows[y1]:
        y1 += 1
    while y1 < len(rows) and solid[y1].sum() > 0 and y1 - y0 < 520:
        y1 += 1
    cols = np.where(solid[y0:y1].sum(axis=0) > 0)[0]
    res = res.crop((int(cols.min()), y0, int(cols.max()) + 1, y1))
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    res.save(out)
    print(out, res.size, "labels removed:", int(orange.sum()), "pixels")
    del known


if __name__ == "__main__":
    main()
