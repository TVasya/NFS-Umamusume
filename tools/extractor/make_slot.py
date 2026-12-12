"""make_slot.py - everything an Uma car slot needs besides her outfits' models, from one command.

  python make_slot.py <chara id> <SLOT> [--game <UG2 dir>] [--donor COROLLA]

Reads the outfits already built in assets\\ (her own: make_outfit.ps1 / make_all_outfits.py -> chara_<id>_<sub>;
shared: make_generic_outfits.py -> chara_<id>_g<dress>), then writes
  package\\Scripts\\NFSUmaData\\<SLOT>\\UG2\\DBM.bin        one Outfit part per outfit (dbm.py make)
  package\\Scripts\\NFSUmaData\\<SLOT>\\UG2\\GEOMETRY.BIN   the donor's geometry: only <SLOT>_BASE_A (a box her size),
                                                     collision her size (make_slot_geometry.py, height =
                                                     chara_data.scale / 100)
  package\\Scripts\\NFSUmaData\\<SLOT>\\UG2\\TEXTURES.BIN   <SLOT>_MISC = her icon for the box (make_slot_textures.py;
                                                     Uma art: local only, gitignored)
  package\\Scripts\\UnlimiterData\\<SLOT>.ini              customization categories (same for every Uma slot)
and sets the slot in config/slots.json (an existing one is replaced, a new one goes last).
Outfit order: her own outfits by dress id, then the shared ones by dress id. Names from master.mdb text_data
category 14 (dress names), ASCII only (part DebugName and the ini), "<Uma>'s " dropped.
SLOT: at most 13 characters (CTI geometry path), e.g. UWEEK, UGOLDSHIP."""
import re
import shutil
import sqlite3
import subprocess
import sys
from pathlib import Path

import dbm

ROOT = Path(__file__).resolve().parents[2]
PY = Path(__file__).resolve().parent
import paths  # noqa: E402
MASTER = paths.MASTER
GAME = str(paths.UG2)
TEMPLATE_SLOT = "UWEEK"  # its UnlimiterData ini has nothing slot-specific
import slots_json  # noqa: E402  config/slots.json


from catalog import clean  # noqa: E402,F401  (kept importable from here)


def outfits(m, chara):
    """Her built outfits in assets\\ in catalog order (catalog.entry: own by dress id, then shared by dress id)."""
    import catalog
    names = catalog.Names(m)
    folders = [d.name for d in sorted((ROOT / "assets").glob(f"chara_{chara}_*"))
               if (d / "pack" / f"{d.name}.umamdl").exists()]
    e = catalog.entry(m, chara, "", folders, names)
    return names.uma(chara), [(o["name"], o["folder"]) for o in e["outfits"]]


def set_ini_slot(slot, display, donor, items):
    """Adds / replaces the slot in config/slots.json (was the [CarSlots] lines of NFSUma.ini before session 16)."""
    return slots_json.set_slot(slot, donor, display, items)


def main():
    args = sys.argv[1:]
    game, donor = GAME, "COROLLA"
    if "--game" in args:
        i = args.index("--game"); game = args[i + 1]; del args[i:i + 2]
    if "--donor" in args:
        i = args.index("--donor"); donor = args[i + 1].upper(); del args[i:i + 2]
    if len(args) != 2:
        raise SystemExit(__doc__)
    chara, slot = int(args[0]), args[1].upper()
    if len(slot) > 13:
        raise SystemExit("SLOT: at most 13 characters")
    m = sqlite3.connect(MASTER)
    uma, items = outfits(m, chara)
    if not items:
        raise SystemExit(f"no built outfits for chara {chara} in assets\\ (make_outfit / make_generic_outfits first)")
    scale = m.execute("select scale from chara_data where id=?", (chara,)).fetchone()[0]
    height = scale / 100

    out = ROOT / "package" / "Scripts" / "NFSUmaData" / slot / "UG2"
    out.mkdir(parents=True, exist_ok=True)
    dbm.write(str(out / "DBM.bin"), dbm.make(slot, [name for name, _ in items]))
    r = subprocess.run([sys.executable, str(PY / "make_slot_geometry.py"), game, donor, slot, str(out / "GEOMETRY.BIN"),
                        f"{height:.2f}"], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("make_slot_geometry failed:\n" + r.stdout + r.stderr)
    # her icon on the base box (<SLOT>_MISC): Uma art, so local only (gitignored, never shipped)
    r = subprocess.run([sys.executable, str(PY / "make_slot_textures.py"), str(chara), slot, str(out / "TEXTURES.BIN"),
                        "--game", game], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("make_slot_textures failed:\n" + r.stdout + r.stderr)
    unl = ROOT / "package" / "Scripts" / "UnlimiterData"
    if slot != TEMPLATE_SLOT:
        shutil.copyfile(unl / f"{TEMPLATE_SLOT}.ini", unl / f"{slot}.ini")
    n = set_ini_slot(slot, uma, donor, items)
    print(f"{uma}: slot {slot} = slot {n} in config/slots.json, {len(items)} outfits, height {height:.2f} m")
    for name, folder in items:
        print(f"  {folder:<20} {name}")


if __name__ == "__main__":
    main()
