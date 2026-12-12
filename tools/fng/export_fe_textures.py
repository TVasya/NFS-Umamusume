"""Front-end textures as PNG for FEngViewer previews (it loads <fng folder>/textures/<NAME>.png by resource name).
Sources: the stock front-end packs (FRONTEND/FrontB.lzc, GLOBAL/GLOBALB.LZC) and our UmaUG2_FE.BIN.
  python tools/fng/export_fe_textures.py <game dir> [out dir = assets/fng/textures]
Then open assets/fng/UI_QRCarSelect.fng in L:/IDAAI/Ug2Online/_build/fengviewer/FEngViewer.exe."""
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_tpkwrite as tw
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]


def main(game, out=None):
    out = Path(out or ROOT / "assets" / "fng" / "textures")
    out.mkdir(parents=True, exist_ok=True)
    srcs = [Path(game) / "FRONTEND" / "FrontB.lzc", Path(game) / "GLOBAL" / "GLOBALB.LZC",
            ROOT / "package" / "Scripts" / "NFSUmaData" / "UmaUG2_FE.BIN"]
    done = skipped = 0
    for src in srcs:
        for pack in tw.read_packs(src.read_bytes()):
            for t in pack.textures:
                try:
                    fmt = t.get("compression")  # codec ids (DXT1 34, DXT3 36, DXT5 38, ARGB32 32)
                    if fmt not in codec.D3DFMT:
                        skipped += 1
                        continue
                    w, h = t.get("width"), t.get("height")
                    px = codec.Pixels(fmt, w, h, 1, bytes(t.data)[:codec.level_size(fmt, w, h)])
                    Image.fromarray(codec.decode(px), "RGBA").save(out / f"{t.name.upper()}.png")
                    done += 1
                except Exception as e:  # odd / paletted texture: the viewer shows its default instead
                    skipped += 1
    print(f"{done} PNGs in {out}, {skipped} skipped")


if __name__ == "__main__":
    main(*sys.argv[1:3])
