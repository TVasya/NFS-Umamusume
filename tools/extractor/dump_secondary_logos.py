"""dump_secondary_logos.py - every stock secondary logo (SECONDARY_LOGO_*) of UG2 as PNG, with its size, format and
the bounds of its ink, to size generated Uma logos like the stock ones.

  python dump_secondary_logos.py [FrontB file] [out folder]

Source: FRONTEND\\FRONTB.LZC.bacc (the stock file, JDLZ) by default, else FrontB.lzc. Out: assets\\logos_vanilla\\
<name>.png, sheet.png (all of them on grey, with their ink box in red), logos.csv (name, w, h, format, ink x0 y0 x1
y1, ink w h, ink height / texture height)."""
import csv
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

import paths  # noqa: E402
paths.use_codecs()
import nfsu2_jdlz as jdlz
import nfsu2_texcodec as codec
import nfsu2_tpkwrite as tw

ROOT = Path(__file__).resolve().parents[2]
GAME = paths.UG2
FORMATS = {codec.DXT1: "DXT1", codec.DXT3: "DXT3", codec.DXT5: "DXT5", codec.ARGB32: "ARGB32"}


def main(src, out):
    buf = Path(src).read_bytes()
    if jdlz.is_jdlz(buf):
        buf = jdlz.decompress(buf)
    out.mkdir(parents=True, exist_ok=True)
    rows, images = [], []
    for pack in tw.read_packs(buf):
        for t in pack.textures:
            name = t.name
            if not name.upper().startswith("SECONDARY_LOGO"):
                continue
            w, h, fmt = t.get("width"), t.get("height"), t.get("compression")
            px = codec.Pixels(fmt, w, h, 1, bytes(t.data))
            rgba = codec.decode(px)
            Image.fromarray(rgba, "RGBA").save(out / f"{name}.png")
            ys, xs = np.nonzero(rgba[..., 3] > 16)
            box = (int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1) if len(xs) else (0, 0, 0, 0)
            rows.append([name, w, h, FORMATS.get(fmt, fmt), *box, box[2] - box[0], box[3] - box[1],
                         round((box[3] - box[1]) / h, 3)])
            images.append((name, rgba, box))
    rows.sort()
    with open(out / "logos.csv", "w", newline="") as f:
        csv.writer(f).writerows([["name", "w", "h", "format", "x0", "y0", "x1", "y1", "ink_w", "ink_h", "ink_h/h"]] + rows)
    # contact sheet: each logo on grey, its ink box in red, the name under it
    images.sort(key=lambda i: i[0])
    cw = max(r.shape[1] for _, r, _ in images) + 16
    ch = max(r.shape[0] for _, r, _ in images) + 28
    cols = 4
    sheet = Image.new("RGBA", (cw * cols, ch * ((len(images) + cols - 1) // cols)), (70, 70, 70, 255))
    d = ImageDraw.Draw(sheet)
    for i, (name, rgba, box) in enumerate(images):
        x, y = (i % cols) * cw + 8, (i // cols) * ch + 4
        sheet.alpha_composite(Image.fromarray(rgba, "RGBA"), (x, y))
        d.rectangle((x, y, x + rgba.shape[1] - 1, y + rgba.shape[0] - 1), outline=(40, 40, 40, 255))
        d.rectangle((x + box[0], y + box[1], x + box[2] - 1, y + box[3] - 1), outline=(255, 60, 60, 255))
        d.text((x, y + rgba.shape[0] + 2), name.replace("SECONDARY_LOGO_", ""), fill=(255, 255, 255, 255))
    sheet.save(out / "sheet.png")
    print(f"{len(rows)} logos -> {out}")
    for r in rows:
        print(f"  {r[0]:<34} {r[1]}x{r[2]} {r[3]:<5} ink {r[8]}x{r[9]} at ({r[4]},{r[5]}) h {r[10]}")


if __name__ == "__main__":
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else GAME / "FRONTEND" / "FRONTB.LZC.bacc"
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "assets" / "logos_vanilla"
    main(src, out)
