"""clips_v2.py - rewrites packed clips (assets\\*\\pack\\*.umaanim) from UANM v1 (bone indices) to v2 (bone names,
docs/FORMAT.md), using each outfit's <outfit>.umamdl.bones.json. Same samples, so no re-export is needed.

  python clips_v2.py [chara id ...]      (default: every outfit in assets)"""
import json
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def convert(path, names):
    raw = path.read_bytes()
    if raw[:4] != b"UANM" or struct.unpack_from("<I", raw, 4)[0] != 1:
        return False
    rate, nf, nt = struct.unpack_from("<fII", raw, 72)
    out = bytearray(b"UANM" + struct.pack("<I", 2)) + raw[8:72] + raw[72:84]
    at = 84
    for _ in range(nt):
        bone, mask = struct.unpack_from("<HH", raw, at)
        at += 4
        size = nf * 4 * ((3 if mask & 1 else 0) + (4 if mask & 2 else 0) + (3 if mask & 4 else 0))
        out += names[bone].encode()[:63].ljust(64, b"\0") + struct.pack("<HH", mask, 0) + raw[at:at + size]
        at += size
    path.write_bytes(out)
    return True


def main():
    ids = sys.argv[1:]
    dirs = [d for d in sorted((ROOT / "assets").glob("chara_*")) if (d / "pack").is_dir()
            and (not ids or any(d.name.startswith(f"chara_{i}_") for i in ids))]
    done = 0
    for d in dirs:
        bones = d / "pack" / f"{d.name}.umamdl.bones.json"
        if not bones.exists():
            continue
        names = {i: b for b, i in json.loads(bones.read_text()).items()}
        done += sum(convert(p, names) for p in (d / "pack").glob("*.umaanim"))
    print(f"{done} clips converted in {len(dirs)} folders")


if __name__ == "__main__":
    main()
