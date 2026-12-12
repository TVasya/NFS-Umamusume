"""Stamina bar for the Uma tach: the stock NOS gauge textures without the "N2O" logo (Vasya 2026-11-14).
UMA_NOS_ALPHA = TACH_NOS_ALPHA (white bar shape, tinted red by the ASI, additive) with the letter holes filled;
UMA_NOS_BACKING = TACH_NOS_BACKING (dark track) with the brighter letters evened out to the band.
Stock sources: FRONTEND/FrontB.lzc (exported to assets/hud/stock/). The ASI swaps them in on an Uma tach
(Underground2.cpp Hook_NosGaugeCtor).
  python tools/hud/make_stamina_bar.py
  python tools/extractor/make_fe_textures.py <game> package/Scripts/NFSUmaData/UmaUG2_FE.BIN --base \
         package/Scripts/NFSUmaData/UmaUG2_FE.BIN assets/hud/stamina"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
STOCK = ROOT / "assets" / "hud" / "stock"
OUT = ROOT / "assets" / "hud" / "stamina"
Y0, Y1, X0, X1 = 38, 72, 128, 166   # the N2O letters (both textures, 256x128)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    bar = np.asarray(Image.open(STOCK / "TACH_NOS_ALPHA.png").convert("RGBA")).copy()
    back = np.asarray(Image.open(STOCK / "TACH_NOS_BACKING.png").convert("RGBA")).copy()
    # bar: fill the letter holes (inside the white shape) in the logo box
    box = bar[Y0:Y1, X0:X1, 3]
    filled = ndimage.binary_fill_holes(box > 128)
    box[filled] = np.maximum(box[filled], 255)
    # soften the filled letters' antialiased rims too: any pixel enclosed by the shape takes full alpha
    shape = np.zeros(bar.shape[:2], bool)
    shape[Y0:Y1, X0:X1] = filled
    # backing: inside the bar shape the band's own alpha
    inner = shape  # letters touch the band edge: the outline lies just outside the bar shape
    band = back[..., 3][Y0:Y1, X0:X1][inner[Y0:Y1, X0:X1]]
    level = int(np.percentile(band, 25))
    back[..., 3][inner] = level
    print("backing band alpha", level)
    # "HP" (Vasya 2026-11-14) cut in like the stock N2O: holes in the bar, opaque in the backing. Stock letters:
    # centre (147.5, 56.0), running 40 deg down-right, ~10 px tall (measured on TACH_NOS_ALPHA).
    ss = 8
    txt = Image.new("L", (64 * ss, 32 * ss), 0)
    font = ImageFont.truetype("arialbi.ttf", 13 * ss)  # bold italic, bigger (Vasya 2026-11-14)
    dr = ImageDraw.Draw(txt)
    l, t, r, b = dr.textbbox((0, 0), "HP", font=font)
    dr.text((32 * ss - (l + r) / 2, 16 * ss - (t + b) / 2), "HP", font=font, fill=255)
    txt = txt.rotate(-40, resample=Image.BICUBIC).resize((64, 32), Image.LANCZOS)
    m = np.zeros(bar.shape[:2], np.float32)
    ox, oy = int(round(147.5 - 32)), int(round(56.0 - 16))
    m[oy:oy + 32, ox:ox + 64] = np.asarray(txt) / 255.0
    m *= shape  # only inside the bar
    bar[..., 3] = (bar[..., 3] * (1 - m)).astype(np.uint8)
    back[..., 3] = (back[..., 3] * (1 - m) + 255 * m).astype(np.uint8)
    # UMA_NOS = TACH_NOS (InGameRace.bun), the image the bar actually shows: the same shape as brightness, no alpha,
    # alpha_blend 6 = cut by the rotating NOS_MASK (a texture with other settings is not cut: the HP never drained)
    nos = np.asarray(Image.open(STOCK / "TACH_NOS.png").convert("RGBA")).copy()
    lum = nos[..., 0].astype(np.float32)
    lbox = lum[Y0:Y1, X0:X1]
    lfill = ndimage.binary_fill_holes(lbox > 128)
    lbox[lfill] = 255
    lshape = np.zeros(lum.shape, bool)
    lshape[Y0:Y1, X0:X1] = lfill
    lum = lum * (1 - m * lshape)
    nos[..., :3] = lum.astype(np.uint8)[..., None]
    nos[..., 3] = 255
    for name, rgba, fmt in (("UMA_NOS_ALPHA", bar, codec.DXT5), ("UMA_NOS_BACKING", back, codec.DXT5),
                            ("UMA_NOS", nos, codec.DXT1)):
        Image.fromarray(rgba).save(OUT / f"{name}.png")
        px = codec.encode(rgba, fmt, mips=False)
        (OUT / f"{name}.dds").write_bytes(codec.write_dds(px))
    print("written", OUT)


if __name__ == "__main__":
    main()
