"""Stat icons for the Uma stat bars (make_stat_fng.py): UMA_STAT_<NAME> textures, NAME = SPEED STAMINA POWER GUTS WIT.
Source: icons/stat/<NAME>.png (Vasya's, 32x32 RGBA); a missing one gets a placeholder (a coloured disc with the
stat's first letter) so the screens work before the art is done.
Out: assets/stat_icons/UMA_STAT_<NAME>.dds (DXT3, one level, like the stock UI logos), added to the front-end pack:
  python tools/fng/make_stat_icons.py
  python tools/extractor/make_fe_textures.py <game> package/Scripts/NFSUmaData/UmaUG2_FE.BIN --base \
         package/Scripts/NFSUmaData/UmaUG2_FE.BIN assets/stat_icons"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "icons" / "stat"
OUT = ROOT / "assets" / "stat_icons"
NAMES = ["SPEED", "STAMINA", "POWER", "GUTS", "WIT"]
COLOURS = [(64, 160, 255), (255, 96, 96), (255, 176, 48), (255, 112, 192), (96, 208, 112)]  # Uma's stat colours
SIZE = 32


def placeholder(name, colour):
    ss = 4
    im = Image.new("RGBA", (SIZE * ss, SIZE * ss), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((4, 4, SIZE * ss - 5, SIZE * ss - 5), fill=colour + (255,), outline=(255, 255, 255, 255), width=8)
    try:
        f = ImageFont.truetype("arialbd.ttf", 80)
    except OSError:
        f = ImageFont.load_default()
    d.text((SIZE * ss / 2, SIZE * ss / 2), name[0], font=f, fill=(255, 255, 255, 255), anchor="mm")
    return im.resize((SIZE, SIZE), Image.LANCZOS)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for name, colour in zip(NAMES, COLOURS):
        src = SRC / f"{name}.png"
        im = Image.open(src).convert("RGBA") if src.exists() else placeholder(name, colour)
        if im.size != (SIZE, SIZE):
            im = im.resize((SIZE, SIZE), Image.LANCZOS)
        px = codec.encode(np.asarray(im), codec.DXT3, mips=False)
        (OUT / f"UMA_STAT_{name}.dds").write_bytes(codec.write_dds(px))
        print(f"UMA_STAT_{name}: {'icons/stat/' + src.name if src.exists() else 'placeholder'}")


if __name__ == "__main__":
    main()
