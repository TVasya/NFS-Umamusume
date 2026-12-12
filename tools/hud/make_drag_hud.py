"""Uma drag HUD textures (session 16). The drag race builds a DragTachometer (its own package and textures), so her
stride gauge needs drag-shaped textures:
- UMA_DRAG_LINES (no red arc) and UMA_DRAG_LINES_<nn> (red arc from nn/10 strides/s to the dial end), 256x512 like
  the stock DRAG_RPM_<L>_LINES. Measured on all four stock lines textures (tools/hud/export_drag_stock.py): ticks on
  one circle, centre (358.9, 213.5), tick centres r ~258, numbers r ~244, 0 at +45.8 deg and the top value at -45.5
  deg (angle from the left, + = down), the same for L = 7000..10000. The ASI turns the needle so her dial top lands on
  the stock top value (Underground2.cpp Hook_DragNeedle) and hides the stock red arc image (its 128x128 box only
  covers the dial's top; her arc starts near 1.5 of 4).
- UMA_DRAG_NOS_FILL / UMA_DRAG_NOS_BACKING: the stock DRAG_NOS_* (HP gauge in drag) with "HP" instead of "N2O".
  python tools/hud/export_drag_stock.py <game>          (stock PNGs to assets/hud/stock/drag)
  python tools/hud/make_drag_hud.py [dial max 4.0]
  python tools/extractor/make_fe_textures.py <game> package/Scripts/NFSUmaData/UmaUG2_FE.BIN --base \
         package/Scripts/NFSUmaData/UmaUG2_FE.BIN assets/hud/drag
DialMax must equal [Hud] DialMax in NFSUma.ini."""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
STOCK = ROOT / "assets" / "hud" / "stock" / "drag"
OUT = ROOT / "assets" / "hud" / "drag"
W, H, SS = 256, 512, 4
CX, CY = 358.9, 213.5
A0, A1 = 45.8, -45.5            # dial start / end, degrees from the left, + = down
WHITE = (255, 255, 255, 255)
R_IN, R_OUT = 223.0, 231.0  # red arc band = the stock DRAG_RPM_REDLINES_* arc (circle fit, same pivot): the dial's line
FIRST, LAST = 10, 39            # red arcs 1.0 .. 3.9 strides/s


def pos(frac, r):
    a = math.radians(A0 + (A1 - A0) * frac)
    return (CX - r * math.cos(a)) * SS, (CY + r * math.sin(a)) * SS


def dial(dial_max):
    im = Image.new("RGBA", (W * SS, H * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    try:
        font = ImageFont.truetype("arialbi.ttf", 13 * SS)
    except OSError:
        font = ImageFont.truetype("arialbd.ttf", 13 * SS)
    steps = int(round(dial_max / 0.5))
    for i in range(steps + 1):
        frac = i * 0.5 / dial_max
        whole = i % 2 == 0
        r0, r1 = (253, 263) if whole else (256, 262)
        d.line([pos(frac, r0), pos(frac, r1)], fill=WHITE, width=int((2.6 if whole else 2.0) * SS))
        if whole:
            d.text(pos(frac, 243), str(i // 2), font=font, fill=WHITE, anchor="mm")
    small = ImageFont.truetype("arialbd.ttf", 9 * SS)
    x, y = pos(0.12, 222)  # low on the dial, right of the "0".."1" stretch: clear of the numbers
    d.text((x + 22 * SS, y), "STRIDES/S", font=small, fill=WHITE, anchor="mm")
    return flat_white(im)


def flat_white(im):
    """Colour = white everywhere, only the alpha carries the shapes (Vasya s16: the arc's edges looked torn: black
    around the shapes got mixed into the edges by block compression)."""
    a = np.asarray(im.resize((W, H), Image.LANCZOS)).copy()
    a[..., :3] = 255
    return Image.fromarray(a)


def redline(f0, f1=1.0):
    """Her red arc alone, in the dial's 256x512 frame (the ASI puts it on the tach's RPM_REDLINE image over the dial,
    tinted red by the game like the stock arc, sized and moved live with [Hud] DragRedArc*). Band r R_IN..R_OUT."""
    im = Image.new("RGBA", (W * SS, H * SS), (0, 0, 0, 0))
    n = 96
    outer = [pos(f0 + (f1 - f0) * i / n, R_OUT) for i in range(n + 1)]
    inner = [pos(f0 + (f1 - f0) * i / n, R_IN) for i in range(n, -1, -1)]
    ImageDraw.Draw(im).polygon(outer + inner, fill=WHITE)
    return flat_white(im)


def save(name, im, fmt=codec.DXT5):  # DXT5: smooth alpha (DXT3's 16 steps showed on the arc's edges)
    im.save(OUT / f"{name}.png")
    (OUT / f"{name}.dds").write_bytes(codec.write_dds(codec.encode(np.asarray(im), fmt, mips=False)))


def hp_gauge():
    """The stock drag NOS gauge with "HP" for "N2O": letters are holes in the fill's white box (x 65..94, y 10..17)
    and slightly more opaque in the backing's dark box."""
    fill = np.asarray(Image.open(STOCK / "DRAG_NOS_FILL.png").convert("RGBA")).copy()
    back = np.asarray(Image.open(STOCK / "DRAG_NOS_BACKING.png").convert("RGBA")).copy()
    y0, y1, x0, x1 = 0, 30, 55, 110
    reg = fill[y0:y1, x0:x1, 3] > 128
    box = ndimage.binary_fill_holes(reg)
    holes = box & ~reg
    letters_alpha = int(back[y0:y1, x0:x1, 3][holes].mean())
    box_alpha = int(np.median(back[y0:y1, x0:x1, 3][box & reg]))
    # the whole letter strip evened out (the letters' soft rims and the backing's bolder letters reach past the holes)
    strip = np.zeros_like(box)
    strip[10 - 3 - y0:17 + 4 - y0, 65 - 4 - x0:94 + 8 - x0] = True
    strip &= ndimage.binary_erosion(box, iterations=2)
    f = fill[y0:y1, x0:x1]
    f[strip | holes] = (255, 255, 255, 255)
    b = back[y0:y1, x0:x1]
    b[..., 3][strip] = box_alpha
    # "HP" in the same place and size as the N2O (bold italic, ~8 px tall, centred on the old letters)
    ss = 8
    txt = Image.new("L", ((x1 - x0) * ss, (y1 - y0) * ss), 0)
    font = ImageFont.truetype("arialbi.ttf", 11 * ss)
    dr = ImageDraw.Draw(txt)
    cx, cy = (65 + 94) / 2 - x0, (10 + 17) / 2 - y0
    dr.text((cx * ss, cy * ss), "HP", font=font, fill=255, anchor="mm")
    m = np.asarray(txt.resize((x1 - x0, y1 - y0), Image.LANCZOS)) / 255.0
    m *= box
    f[..., 3] = (f[..., 3] * (1 - m)).astype(np.uint8)
    b[..., 3] = (b[..., 3] * (1 - m) + letters_alpha * m).astype(np.uint8)
    save("UMA_DRAG_NOS_FILL", Image.fromarray(fill))
    save("UMA_DRAG_NOS_BACKING", Image.fromarray(back))
    print(f"HP gauge: backing letters alpha {letters_alpha}, box {box_alpha}")


def main(dial_max=4.0):
    OUT.mkdir(parents=True, exist_ok=True)
    for old in OUT.glob("UMA_DRAG_LINES_*"):  # the arc used to be baked into the dial (first try, s16)
        old.unlink()
    save("UMA_DRAG_LINES", dial(dial_max))
    for nn in range(FIRST, LAST + 1):
        save(f"UMA_DRAG_REDLINE_{nn}", redline(min(1.0, nn / 10 / dial_max)))
    save("UMA_DRAG_REDLINE_REF", redline(0.0, 1.0))  # the full dial, shown while fitting (any tuning key, numpad 7)
    hp_gauge()
    print(f"written {OUT}: dial 0..{dial_max}, red arcs {FIRST / 10}..{LAST / 10} + REF")


if __name__ == "__main__":
    main(*map(float, sys.argv[1:2]))
