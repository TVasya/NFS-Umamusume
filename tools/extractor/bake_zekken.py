"""Bakes a race number into a race bib (zekken) texture, as Uma's ToonColor shader draws it (disassembled 2026-11-10,
tools/extractor/dump_shader.py, Gallop/3D/Chara/ToonColor/TSER ps program 8): the number texture (white, glyph in
alpha) is sampled twice from the bib's own UV, once per panel, and blended by alpha^3 in the font colour:
  front uv' = uv * (3.381806, 4.168404) - (1.739770, 2.772197)
  back  uv' = uv * (3.707824, 4.149378) - (1.948276, 0.792946)
  out = main * (1 - min(aF^4 + aB^4, 1)) + font * (aF^3 + aB^3)       (a = number alpha, clamped outside 0..1)
python bake_zekken.py <bib diff png> <number png> [font r,g,b 0..1]"""
import sys
import numpy as np
from PIL import Image

PANELS = ((3.381806, 4.168404, -1.739770, -2.772197), (3.707824, 4.149378, -1.948276, -0.792946))


def sample_alpha(num, u, v):
    """Bilinear alpha of the number texture at Unity UVs (v up), 0 outside (clamped border)."""
    h, w = num.shape
    x = u * w - 0.5
    y = (1 - v) * h - 0.5  # PIL rows run top-down, Unity v bottom-up
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = x - x0, y - y0
    pad = np.pad(num, 1)
    def at(yy, xx):
        return pad[np.clip(yy + 1, 0, h + 1), np.clip(xx + 1, 0, w + 1)]
    a = (at(y0, x0) * (1 - fx) * (1 - fy) + at(y0, x0 + 1) * fx * (1 - fy) +
         at(y0 + 1, x0) * (1 - fx) * fy + at(y0 + 1, x0 + 1) * fx * fy)
    inside = (u >= 0) & (u <= 1) & (v >= 0) & (v <= 1)
    return np.where(inside, a, 0.0)


def bake(diff_path, num_path, font=(1.0, 1.0, 1.0)):
    im = Image.open(diff_path).convert("RGBA")
    main = np.asarray(im, dtype=np.float32) / 255
    num = np.asarray(Image.open(num_path).convert("RGBA"), dtype=np.float32)[..., 3] / 255
    H, W = main.shape[:2]
    u = (np.arange(W) + 0.5) / W
    v = 1 - (np.arange(H) + 0.5) / H
    u, v = np.meshgrid(u, v)
    a = [sample_alpha(num, u * sx + ox, v * sy + oy) for sx, sy, ox, oy in PANELS]
    keep = 1 - np.minimum(a[0] ** 4 + a[1] ** 4, 1)
    add = a[0] ** 3 + a[1] ** 3
    rgb = main[..., :3] * keep[..., None] + np.array(font, np.float32) * add[..., None]
    out = np.concatenate([np.clip(rgb, 0, 1), main[..., 3:]], axis=-1)
    Image.fromarray((out * 255 + 0.5).astype(np.uint8), "RGBA").save(diff_path)


if __name__ == "__main__":
    bake(sys.argv[1], sys.argv[2], tuple(map(float, sys.argv[3].split(","))) if len(sys.argv) > 3 else (1, 1, 1))
