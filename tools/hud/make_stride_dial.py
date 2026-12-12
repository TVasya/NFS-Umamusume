"""Uma tach dial numbers: UMA_STRIDELINES (strides per second instead of rpm).
Geometry copied from the stock 3RDPERSON_<L>LINES_CUSTOM_xx (GLOBAL/HUD_CustomTextures_xx.bin, 128x128 DXT3):
centre of the texture, 0 straight down, clockwise, the whole lines texture = 235 deg (flt_798510). Ticks every 0.5,
numbers on whole strides, white. The red arc is the stock 3RDPERSON_REDLINE_6500 (set by the ASI), not drawn here.
Out: assets/hud/UMA_STRIDELINES.dds, (DXT3), then into the front-end pack:
  python tools/hud/make_stride_dial.py [dial max 4.0]
  python tools/extractor/make_fe_textures.py <game> package/Scripts/NFSUmaData/UmaUG2_FE.BIN --base \
         package/Scripts/NFSUmaData/UmaUG2_FE.BIN assets/hud/UMA_STRIDELINES.dds
DialMax must equal [Hud] DialMax in NFSUma.ini (the needle's scale)."""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "assets" / "hud"
SIZE, SS = 128, 4            # texture 128 like the stock (256 looked too sharp next to it, Vasya 2026-11-13)
SWEEP = 235.0
WHITE, ARC = (255, 255, 255, 255), (205, 75, 75, 215)


def pos(frac, r, c):
    a = math.radians(frac * SWEEP)  # from straight down, clockwise on screen (y down)
    return c - math.sin(a) * r, c + math.cos(a) * r


def main(dial_max=4.0):  # log 2026-11-13: run ~2.4, top sprint 3.89 at 42 m/s
    OUT.mkdir(parents=True, exist_ok=True)
    n = SIZE * SS
    c = n / 2
    k = n / 128.0                                   # stock texture units -> ours
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    try:
        font = ImageFont.truetype("arialbi.ttf", int(17 * k))
    except OSError:
        font = ImageFont.truetype("arialbd.ttf", int(17 * k))
    # No red arc here: the game draws its own REDLINE_6500 on the tach's redline object (Underground2.cpp
    # Hook_ChooseHudTex), tinted like on every stock dial; it starts at 6500/8500 of the sweep = 3.06 of our 4.
    steps = int(round(dial_max / 0.5))
    for i in range(steps + 1):
        s = i * 0.5
        frac = s / dial_max
        col = WHITE
        whole = i % 2 == 0
        r0, r1 = (54 if whole else 57) * k, 63 * k  # stock ticks: ~55..63 of 64
        d.line([pos(frac, r0, c), pos(frac, r1, c)], fill=col, width=int(2.4 * k))
        if whole:
            d.text(pos(frac, 44 * k, c), str(int(s)), font=font, fill=col, anchor="mm")
    # unit label in the empty space right of the hub, above the speed readout (Vasya 2026-11-13)
    small = ImageFont.truetype("arialbd.ttf", int(8 * k))
    d.text((c + 41 * k, c - 6 * k), "STRIDES/S", font=small, fill=WHITE, anchor="mm")
    im = im.resize((SIZE, SIZE), Image.LANCZOS)
    im.save(OUT / "UMA_STRIDELINES.png")
    (OUT / "UMA_STRIDELINES.dds").write_bytes(codec.write_dds(codec.encode(np.asarray(im), codec.DXT3, mips=False)))
    print(f"UMA_STRIDELINES: 0..{dial_max} strides/s")


if __name__ == "__main__":
    main(*map(float, sys.argv[1:2]))
