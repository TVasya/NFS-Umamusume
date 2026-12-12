"""Training row icons (UG2 performance-shop style): UMA_TRAIN_<NAME>, 128x64, white RGB, shape in alpha only,
2-3 flat alpha tones in steps of 17 (DXT3 4-bit alpha), like the stock PERFORMANCE_* icons (body 153-221,
dark parts 51-102, highlights up to 238). SPEED is Vasya's hand-made DDS (src/), only re-levelled.
  python tools/fng/make_train_icons.py            -> assets/train_icons/UMA_TRAIN_<NAME>.png + .dds
  python tools/extractor/make_fe_textures.py <game> package/Scripts/NFSUmaData/UmaUG2_FE.BIN --base \
         package/Scripts/NFSUmaData/UmaUG2_FE.BIN assets/train_icons"""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_texcodec as codec

OUT = Path(__file__).resolve().parents[2] / "assets" / "train_icons"
K = 8                       # supersampling
W, H = 128, 64


# Stock PERFORMANCE_* icons keep their alpha inside about x 16..110, y 4..59 (most y 7..57), clear of the row's
# highlight frame. Every icon is drawn once, measured, then redrawn scaled and centred into BOX.
BOX = (18, 7, 110, 57)
XF = [1.0, 0.0, 0.0]        # scale, offset x, offset y (icon units -> texture pixels)


def WK(w):                  # line width in supersampled pixels, scaled with the icon
    return max(1, round(w * K * XF[0]))


def layer(fn):
    m = Image.new("L", (W * K, H * K), 0)
    s, ox, oy = XF
    fn(ImageDraw.Draw(m), lambda x, y: ((x * s + ox) * K, (y * s + oy) * K))
    return np.asarray(m.resize((W, H), Image.LANCZOS), dtype=np.float32) / 255


def finish(alpha):
    a = (np.round(np.clip(alpha, 0, 255) / 17) * 17).astype(np.uint8)
    rgba = np.full((H, W, 4), 255, np.uint8)
    rgba[..., 3] = a
    return Image.fromarray(rgba, "RGBA")


def heart_shape(d, P, cx, cy, r):
    x0, y0 = cx, cy
    d.ellipse([*P(x0 - 2 * r, y0 - 1.6 * r), *P(x0, y0 + 0.4 * r)], fill=255)
    d.ellipse([*P(x0, y0 - 1.6 * r), *P(x0 + 2 * r, y0 + 0.4 * r)], fill=255)
    d.rectangle([*P(x0 - r, y0 - 0.6 * r), *P(x0 + r, y0 - 0.1 * r)], fill=255)  # hole under the lobes' touch point
    d.polygon([P(x0 - 1.93 * r, y0 - 0.2 * r), P(x0 + 1.93 * r, y0 - 0.2 * r), P(x0, y0 + 2.0 * r)], fill=255)


def stamina():
    pts = [(26, 34), (49, 34), (54, 34), (59, 20), (66, 49), (73, 23), (78, 34), (106, 34)]
    h = layer(lambda d, P: heart_shape(d, P, 66, 32, 16))
    i = layer(lambda d, P: heart_shape(d, P, 66, 36, 16 * 0.62))
    ln = layer(lambda d, P: d.line([P(*p) for p in pts], fill=255, width=WK(3), joint="curve"))
    gap = layer(lambda d, P: d.line([P(*p) for p in pts], fill=255, width=WK(5), joint="curve"))
    a = h * (170 * (1 - i) + 102 * i) * (1 - gap * (1 - ln))
    return finish(np.maximum(a, 238 * ln))


def flame_pts(cx, base, w, hgt, n=60):
    """Teardrop flame: round bottom, pointed tip leaning right, two side licks."""
    pts = []
    for k in range(n + 1):
        t = k / n * 2 * math.pi
        x = math.sin(t) * w
        y = -math.cos(t)                      # -1 bottom .. 1 top
        up = (1 - y) / 2                      # 0 top .. 1 bottom
        x *= up ** 0.9 + 0.08 * math.sin(3 * t) * (1 - up)   # narrow to a tip, wavy licks
        yy = base - (y + 1) / 2 * hgt
        x += (1 - up) ** 2 * w * 0.35          # tip leans right
        pts.append((cx + x, yy))
    return pts


def guts():
    """Flame: big tongue with a smaller one leaning in at its left foot, dim mid layer, bright core."""
    outer = layer(lambda d, P: (d.polygon([P(*p) for p in flame_pts(68, 61, 24, 58)], fill=255),
                                d.polygon([P(*p) for p in flame_pts(48, 61, 14, 34)], fill=255)))
    mid = layer(lambda d, P: d.polygon([P(*p) for p in flame_pts(66, 61, 14, 36)], fill=255))
    core = layer(lambda d, P: d.polygon([P(*p) for p in flame_pts(65, 60, 7, 18)], fill=255))
    a = outer * 170
    a = a * (1 - mid) + mid * 85
    a = a * (1 - core) + core * 238
    return finish(a)


def bezier(p0, p1, p2, p3, n=40):
    out = []
    for k in range(n + 1):
        t = k / n; u = 1 - t
        out.append(tuple(u**3 * a + 3 * u * u * t * b + 3 * u * t * t * c + t**3 * e
                         for a, b, c, e in zip(p0, p1, p2, p3)))
    return out


def wit():
    """Racing line through a corner (bright, arrowhead) + a small tachometer in the bottom-right corner (dim dial,
    ticks, bright needle near the top of the scale): cornering at speed."""
    pts = bezier((14, 16), (40, 18), (48, 42), (62, 42)) + bezier((62, 42), (74, 42), (82, 26), (94, 18))[1:]
    line = lambda d, P: d.line([P(*p) for p in pts], fill=255, width=WK(6), joint="curve")
    head = lambda d, P: d.polygon([P(90, 9), P(110, 11), P(97, 28)], fill=255)
    cx, cy, r = 100, 50, 14
    def dial(d, P):
        d.arc([*P(cx - r, cy - r), *P(cx + r, cy + r)], 150, 390, fill=255, width=WK(3))
    def ticks(d, P):
        for k in range(7):
            t = math.radians(150 + k * 40)
            d.line([P(cx + math.cos(t) * r * 0.55, cy + math.sin(t) * r * 0.55),
                    P(cx + math.cos(t) * r * 0.8, cy + math.sin(t) * r * 0.8)], fill=255, width=WK(2))
    def needle(d, P):
        t = math.radians(330)
        d.line([P(cx, cy), P(cx + math.cos(t) * r * 0.9, cy + math.sin(t) * r * 0.9)], fill=255, width=WK(2.5))
        d.ellipse([*P(cx - 2.5, cy - 2.5), *P(cx + 2.5, cy + 2.5)], fill=255)
    ln, hd, dl, tk, nd = (layer(f) for f in (line, head, dial, ticks, needle))
    a = np.maximum.reduce([ln * 187, hd * 187, dl * 136, tk * 85, nd * 238])
    return finish(a)


def speed():
    """Vasya's hand-made icon (assets/train_icons/src), alpha brightened to the set's levels: dark 85 -> 102,
    body 153 -> 187, edges in between scaled with them."""
    im = Image.open(OUT / "src" / "UMA_TRAIN_SPEED.dds").convert("RGBA")
    a = np.asarray(im.getchannel("A"), dtype=np.float32)
    return finish(np.interp(a, [0, 85, 153, 255], [0, 102, 187, 255]))


def power():
    """Special Week flexing (Blender render, src/power_silhouette.png: Summer Tracksuit g003, double biceps, tail hidden) in front of a dim
    impact burst, thin dark gap around her so she reads over it."""
    from PIL import ImageFilter
    sil = Image.open(OUT / "src" / "power_silhouette.png").convert("RGBA").getchannel("A")
    sil = sil.crop(sil.getbbox())
    s, ox, oy = XF
    h = 58 * s * K                                   # figure height in supersampled px
    w = sil.width * h / sil.height
    fig = Image.new("L", (W * K, H * K), 0)
    fig.paste(sil.resize((round(w), round(h)), Image.LANCZOS), (round((64 * s + ox) * K - w / 2), round((1 * s + oy) * K)))
    gap = fig.filter(ImageFilter.MaxFilter(2 * K + 1))
    def burst(d, P):
        cx, cy, n = 64, 30, 14
        pts = []
        for k in range(2 * n):
            t = math.pi * k / n
            rr = (44 if k % 2 == 0 else 22) if k % 4 == 0 else (34 if k % 2 == 0 else 22)
            pts.append(P(cx + math.cos(t) * rr * 0.85, cy + math.sin(t) * rr * 0.55))
        d.polygon(pts, fill=255)
    small = lambda im: np.asarray(im.resize((W, H), Image.LANCZOS), dtype=np.float32) / 255
    f, g, b = small(fig), small(gap), layer(burst)
    a = b * 102 * (1 - g)
    return finish(np.maximum(a, f * 187))


SOURCE_IMAGES = {"SPEED"}   # not redrawn or refitted, only re-levelled
ICONS = {"SPEED": speed, "POWER": power, "STAMINA": stamina, "GUTS": guts, "WIT": wit}

def fitted(fn):
    XF[:] = [1.0, 0.0, 0.0]
    bx = fn().getchannel("A").point(lambda a: 255 if a > 16 else 0).getbbox()
    s = min((BOX[2] - BOX[0]) / (bx[2] - bx[0]), (BOX[3] - BOX[1]) / (bx[3] - bx[1]))
    XF[:] = [s, (BOX[0] + BOX[2]) / 2 - s * (bx[0] + bx[2]) / 2, (BOX[1] + BOX[3]) / 2 - s * (bx[1] + bx[3]) / 2]
    return fn()


if __name__ == "__main__":
    for name, fn in ICONS.items():
        im = fn() if name in SOURCE_IMAGES else fitted(fn)
        im.save(OUT / f"UMA_TRAIN_{name}.png")
        (OUT / f"UMA_TRAIN_{name}.dds").write_bytes(codec.write_dds(codec.encode(np.asarray(im), codec.DXT3, mips=False)))
        print("UMA_TRAIN_" + name)
