"""make_tail.py - the game's idle tail swish, layered under every clip by UmaNFS (CharacterRenderer tail layer).

  python make_tail.py

Uma plays a separate tail motion on top of the body motion (3d/motion/event/body/type00/tail/anm_eve_type00_*_tail,
keys Sp_Hi_Tail0_B_00..04 only); without one her tail is only springs on the bind pose and hangs straight down
(Vasya 2026-11-21). anm_eve_type00_loopL01_tail (152 frames @ 30 fps, a slow sway) is exported once against Gold
Ship's skeleton (export_anim.py), packed (pack_uma.py anim; v2 clips bind by bone name, so one file fits every
outfit) and copied into every outfit pack as tail.umaanim; deploy.ps1 then shares it through GENERIC.
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import paths
import uma_meta as U

ROOT = Path(__file__).resolve().parents[2]
PY = Path(__file__).resolve().parent
CLIP = "3d/motion/event/body/type00/tail/anm_eve_type00_loopl01_tail"
SKELETON_OUTFIT = ROOT / "assets" / "chara_1007_00"


def run(*args):
    r = subprocess.run([sys.executable, *map(str, args)], capture_output=True, text=True, encoding="utf-8",
                       errors="replace")
    if r.returncode:
        raise RuntimeError(" | ".join((r.stdout + r.stderr).strip().splitlines()[-4:]))
    return r.stdout.strip()


def main():
    db, ab = U.load_keys(str(paths.CONFIG_CS))
    c = U.open_meta(db)
    h, e = c.execute("select h, e from a where n=?", (CLIP,)).fetchone()
    out_dir = ROOT / "assets" / "tail_anim"
    out_dir.mkdir(parents=True, exist_ok=True)
    packed = out_dir / "tail.umaanim"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:  # UnityPy may keep the last bundle open
        bundle = Path(tmp) / "tail.unity3d"
        bundle.write_bytes(U.read_bundle(ab, h, e))
        js = out_dir / "tail.json"
        print(run(PY / "export_anim.py", bundle, SKELETON_OUTFIT / "export" / "chara.json", js))
        print(run(PY / "pack_uma.py", "anim", SKELETON_OUTFIT / "pack" / "chara_1007_00.umamdl.bones.json", js, packed))
    n = 0
    for pack in (ROOT / "assets").glob("chara_*/pack"):
        if any(pack.glob("*.umamdl")):
            shutil.copyfile(packed, pack / "tail.umaanim")
            n += 1
    print(f"tail.umaanim copied into {n} outfit packs")


if __name__ == "__main__":
    main()
