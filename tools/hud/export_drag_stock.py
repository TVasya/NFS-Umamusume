"""Exports the stock drag tachometer textures (GLOBAL/InGameDrag.bun) to assets/hud/stock/drag/ as PNG, to fit our
drag stride dial and red arcs on their geometry. The drag tach (DragTachometer) asks ChooseLoadableTextures for
DRAG_RPM_<L>_LINES (dial numbers) and DRAG_RPM_REDLINES_<r> (red arc), not the 3RDPERSON_ ones of the race tach.
  python tools/hud/export_drag_stock.py <game folder>"""
import io
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_tpk as tpk

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "assets" / "hud" / "stock" / "drag"


def main(game):
    OUT.mkdir(parents=True, exist_ok=True)
    pack = tpk.load(str(Path(game) / "GLOBAL" / "InGameDrag.bun"))
    for key in pack.keys():
        t = pack.get(key)
        if not t or not t.name.startswith("DRAG_"):
            continue
        dds = tpk.to_dds(t)
        if not dds:
            print(f"skip {t}")
            continue
        Image.open(io.BytesIO(dds)).save(OUT / f"{t.name}.png")
        print(t)


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else r"K:\Need for Speed Underground 2 Online")
