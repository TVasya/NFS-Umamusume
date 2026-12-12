"""Our red arcs for the Uma tach: UMA_REDLINE_<nn> = arc from nn/10 strides/s to the end of the dial (DialMax).
Same look as the stock 3RDPERSON_REDLINE_<rpm> (DXT3, white: the HUD tints it; additive, set by make_fe_textures), so the game draws and tints
ours exactly like the stock one. The ASI picks the one nearest each Uma's cruise cadence (Underground2.cpp
Hook_ChooseHudTex).
Frame geometry, fitted on the 8 stock arcs (start = redline / lines max x 235 deg, all end at 235; rms 1 px):
texture point = (CX - R*SX*sin(t + DTH), CY + R*cos(t + DTH)), t from straight down, clockwise; band radius 47.5..53.3.
  python tools/hud/make_redlines.py [dial max 4.0] [--check]
  python tools/extractor/make_fe_textures.py <game> package/Scripts/NFSUmaData/UmaUG2_FE.BIN --base \
         package/Scripts/NFSUmaData/UmaUG2_FE.BIN assets/hud/redlines
--check draws the stock 6500/8500 arc with this model next to the real one (assets/hud/redline_check.png)."""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "assets" / "hud" / "redlines"
CX, CY, R, SX, DTH = 75.39, 54.17, 49.84, 1.099, 5.87
R_IN, R_OUT = 47.5, 53.3
# Vasya 2026-11-14 tuned the stock-fitted frame in game with a full reference circle (numpad hotkeys): scale 1.07 x 1.18
# about the top edge's centre made it a true circle on our dial. Baked here: a plain circle (no SX squash, no DTH twist)
# around the dial centre, band as thick as the stock arc (5.8), on its tuned centre line.
TX, TY = 1.07, 1.18
DCX, DCY = 64 + (CX - 64) * TX, CY * TY                                 # 76.19, 63.92
R_MID = (R_IN + R_OUT) / 2 * (R * SX * TX + R * TY) / 2 / R              # ~59.4
BAND = R_OUT - R_IN
W, H, SS = 128, 128, 8         # stock frame 128x32 = our top quarter: the ASI makes the image 4x taller
SWEEP = 235.0
FIRST, LAST = 10, 39            # 1.0 .. 3.9 (untrained cruise ~1.5, trained ~3); below ~1.95 needs the taller frame


def arc(start_deg, end_deg=SWEEP):
    im = Image.new("L", (W * SS, H * SS), 0)
    pts = []
    n = 64
    for i in range(n + 1):
        t = math.radians(start_deg + (end_deg - start_deg) * i / n)
        r = R_MID + BAND / 2
        pts.append(((DCX - r * math.sin(t)) * SS, (DCY + r * math.cos(t)) * SS))
    for i in range(n, -1, -1):
        t = math.radians(start_deg + (end_deg - start_deg) * i / n)
        r = R_MID - BAND / 2
        pts.append(((DCX - r * math.sin(t)) * SS, (DCY + r * math.cos(t)) * SS))
    ImageDraw.Draw(im).polygon(pts, fill=255)
    a = np.asarray(im.resize((W, H), Image.LANCZOS))
    rgba = np.zeros((H, W, 4), np.uint8)
    rgba[..., :3] = 255
    rgba[..., 3] = a
    return rgba


def main(dial_max=4.0, check=False):
    OUT.mkdir(parents=True, exist_ok=True)
    if check:
        stock = np.asarray(Image.open(ROOT / "assets/hud/stock/3RDPERSON_REDLINE_6500.png"))
        ours = arc(6500 / 8500 * SWEEP)[:32]
        view = np.zeros((32, W, 3), np.uint8)
        view[..., 0] = stock[..., 3]   # red = stock, green = ours, yellow = both
        view[..., 1] = ours[..., 3]
        Image.fromarray(view).resize((W * 4, 32 * 4), Image.NEAREST).save(ROOT / "assets/hud/redline_check.png")
        print("assets/hud/redline_check.png: red stock, green ours, yellow both")
    for nn in range(FIRST, LAST + 1):
        px = codec.encode(arc(nn / 10 / dial_max * SWEEP), codec.DXT3, mips=False)
        (OUT / f"UMA_REDLINE_{nn}.dds").write_bytes(codec.write_dds(px))
    # tuning reference (numpad 7 in game): the whole circle of the fitted frame, to line up with the dial's ticks
    px = codec.encode(arc(-180.0, 180.0), codec.DXT3, mips=False)
    (OUT / "UMA_REDLINE_REF.dds").write_bytes(codec.write_dds(px))
    print(f"UMA_REDLINE_{FIRST}..{LAST}: red from {FIRST / 10}..{LAST / 10} of a 0..{dial_max} dial")


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    main(*map(float, args[:1]), check="--check" in sys.argv)
