"""make_logos.py - a secondary logo (SECONDARY_LOGO_<SLOT>, shown by Unlimiter under the car-select name) for every
Uma slot in config\\NFSUma.ini: her name in one line of Russo One drawn slanted, wide and bold (was Nissan Opti
Italic, not shareable; Vasya 2026-12-09), white on transparent, sized like the
stock logos (dump_secondary_logos.py, 46 stock logos: 256x64, DXT3, one level, ink centred at (128, 32), ink width
median 160, max 241, height median 46).

  python make_logos.py [--height 32 (capitals)] [--max-width 212] [--font <otf>] [SLOT ...]

Out: assets\\logos\\SECONDARY_LOGO_<SLOT>.dds (+ sheet.png: ours on grey next to a few stock ones). Packed into
NFSUmaData\\UmaUG2_FE.BIN by make_fe_textures.py together with the hand-made front-end textures."""
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

import paths  # noqa: E402
paths.use_codecs()
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
import slots_json  # noqa: E402  config/slots.json
FONT = paths.FONT
HEIGHT, MAX_WIDTH = 32, 212  # capital height, ink width (Vasya 2026-11-12: a bit under 36 / 236)
OUT = ROOT / "assets" / "logos"
STOCK = ROOT / "assets" / "logos_vanilla"
W, H, SS = 256, 64, 4  # texture size, supersampling
# Russo One's look made close to Nissan Opti Italic (Vasya 2026-12-09): 12 deg slant, 112 % wide, a bit bolder
# (outline of BOLD x the capital height around every letter)
SLANT, WIDE, BOLD = 0.2126, 1.12, 0.02  # tan(12 deg)


def slots():
    return [(s["name"].upper(), s["display"]) for s in slots_json.load()]


def render(name, font_path, height, max_width):
    """White text, capital letters `height` px tall (scaled down to `max_width`); RGBA uint8 W x H. Placed by the
    font's lines, not the ink: the band from the capitals' top to the baseline is centred, so descenders (j, y, p)
    hang below instead of lifting the word (Vasya 2026-11-12)."""
    # sizes grow linearly with the font size: measure once at a reference size. The width after the style =
    # text x WIDE + the slant's lean over the capital band.
    ref = 100 * SS
    f = ImageFont.truetype(str(font_path), ref)
    x0, _, x1, _ = f.getbbox(name)
    _, cap_top, _, baseline = f.getbbox("H")  # capital band at this size (from the text origin)
    band = baseline - cap_top
    scale = min(height * SS / band, max_width * SS / ((x1 - x0) * WIDE + band * SLANT))
    f = ImageFont.truetype(str(font_path), max(1, int(ref * scale)))
    x0, _, x1, _ = f.getbbox(name)
    _, cap_top, _, baseline = f.getbbox("H")
    band = baseline - cap_top
    stroke = max(0, round(BOLD * band))
    big = Image.new("L", (W * SS, H * SS), 0)
    ImageDraw.Draw(big).text(((W * SS - (x1 - x0)) / 2 - x0, (H * SS - band) / 2 - cap_top), name,
                             font=f, fill=255, stroke_width=stroke, stroke_fill=255)
    if SLANT or WIDE != 1:
        # about the centre: x' = cx + WIDE (x - cx) + SLANT (cy - y), so the top leans right; affine maps out -> in
        cx, cy = W * SS / 2, H * SS / 2
        big = big.transform(big.size, Image.AFFINE,
                            (1 / WIDE, SLANT / WIDE, cx - cx / WIDE - SLANT * cy / WIDE, 0, 1, 0),
                            resample=Image.BICUBIC, fillcolor=0)
    a = np.asarray(big.resize((W, H), Image.LANCZOS))
    rgba = np.zeros((H, W, 4), np.uint8)
    rgba[..., :3] = 255
    rgba[..., 3] = a
    return rgba


def logo_dds(name, font=None, height=HEIGHT, max_width=MAX_WIDTH):
    """-> (DDS bytes of SECONDARY_LOGO_<SLOT>, RGBA): her name, DXT3, one level (the player's extractor, session 38)."""
    rgba = render(name, font or FONT, height, max_width)
    return codec.write_dds(codec.encode(rgba, codec.DXT3, mips=False)), rgba


def main(args):
    height, max_width, font = HEIGHT, MAX_WIDTH, FONT
    for k in ("--height", "--max-width", "--font"):
        if k in args:
            i = args.index(k); v = args[i + 1]; del args[i:i + 2]
            if k == "--height": height = float(v)
            elif k == "--max-width": max_width = float(v)
            else: font = Path(v)
    only = {a.upper() for a in args}
    OUT.mkdir(parents=True, exist_ok=True)
    made = []
    for slot, name in slots():
        if only and slot not in only:
            continue
        dds, rgba = logo_dds(name, font, height, max_width)
        (OUT / f"SECONDARY_LOGO_{slot}.dds").write_bytes(dds)
        ys, xs = np.nonzero(rgba[..., 3] > 16)
        print(f"SECONDARY_LOGO_{slot:<14} {name:<22} ink {xs.max() - xs.min() + 1}x{ys.max() - ys.min() + 1}")
        made.append((slot, rgba))
    # sheet: a few stock logos first, then ours, each on grey with its texture frame
    stock = [np.asarray(Image.open(STOCK / f"SECONDARY_LOGO_{n}.png").convert("RGBA"))
             for n in ("COROLLA", "3000GT", "SKYLINE_", "LANCEREV") if (STOCK / f"SECONDARY_LOGO_{n}.png").exists()]
    tiles = [("stock", s) for s in stock] + made
    cols, cw, ch = 4, W + 16, H + 26
    sheet = Image.new("RGBA", (cols * cw, ch * ((len(tiles) + cols - 1) // cols)), (70, 70, 70, 255))
    d = ImageDraw.Draw(sheet)
    for i, (label, rgba) in enumerate(tiles):
        x, y = (i % cols) * cw + 8, (i // cols) * ch + 4
        sheet.alpha_composite(Image.fromarray(rgba, "RGBA"), (x, y))
        d.rectangle((x, y, x + W - 1, y + H - 1), outline=(40, 40, 40, 255))
        d.text((x, y + H + 2), label, fill=(255, 255, 255, 255))
    sheet.save(OUT / "sheet.png")
    print(f"{len(made)} logos -> {OUT}")


if __name__ == "__main__":
    main(sys.argv[1:])
