"""make_idles.py - an Uma's own standing idle and idle variants in every one of her outfit folders.

  python make_idles.py <chara id> [--max-travel 0.3]

Idle: her own anm_eve_chr<id>_00_idle01_loop (3d/motion/event/body/chara/chr<id>_00/). Variants: her standby
motions as the game lists them (master.mdb chara_category_motion -> chara_motion_set: body_motion of type 2 = her own
chr<id>_00_<name>_loop, type 3 = the shared type00_<name>_loop), each with its expression (face_type ->
face_type_data: eyebrow / eye / mouth morph tags, "Tag__50" = 50 %), written as part.id.side*weight for UmaNFS
(export_face.py TAGS), then her own motNN_loop the list leaves out, with no expression.
(export_face.py TAGS). Then her own anm_eve_chr<id>_00_motNN_loop the list leaves out (all of them if she has no
list), each with the face her voiced lines use most with it (character_system_text), else no expression.
A variant whose hip wanders more than --max-travel metres is dropped (she must stay on her car's spot).
Exported once to assets\\chara_<id>_idles\\anim\\ (export_anim.py, against her first outfit's skeleton), then packed
for each outfit's bones (pack_uma.py anim) into assets\\chara_<id>_*\\pack\\, with pack\\clips.txt naming them for
UmaNFS (idle=..., variants=...). Another Uma's chr*_00_* idle clips left in a pack by make_outfit.ps1 are removed.
Special Week (1001) keeps the ini's choice: run it for her only to replace that."""
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import sqlite3

import uma_meta as U
import steps
from export_face import TAGS

ROOT = Path(__file__).resolve().parents[2]
PY = Path(__file__).resolve().parent
import paths  # noqa: E402
CFG = paths.CONFIG_CS
MASTER = U.GAME / "master" / "master.mdb"
# face_type_data column -> (part, side): part 0 eye, 1 eyebrow, 2 mouth; side 0 R, 1 L (mouth: one group, 0)
FACE_COLUMNS = {"eyebrow_l": (1, 1), "eyebrow_r": (1, 0), "eye_l": (0, 1), "eye_r": (0, 0), "mouth": (2, 0)}
# Faces the data never pairs with a motion but the game shows with it (story scenes set the face per line, apart
# from the body motion). Hand-made: {chara: {motion: [(eyebrow, eye, mouth tag names)]}}.
# Gold Ship mot03 shrug: troubled brows, closed "_ _" eyes, open talking mouth (Vasya's screenshot 2026-11-12).
HAND_FACES = {1007: {"mot03": [("KomariA", "CloseA", "TalkA_A_S")]}}


def hand_face(brow, eye, mouth):
    return " ".join([f"1.{TAGS[1].index(brow)}.{s}*1" for s in (0, 1)] +
                    [f"0.{TAGS[0].index(eye)}.{s}*1" for s in (0, 1)] + [f"2.{TAGS[2].index(mouth)}.0*1"])


def face_spec(m, face_type):
    """face_type_data preset -> 'part.id.side*weight ...' (empty for Base / unknown)."""
    cols = list(FACE_COLUMNS)
    row = m.execute(f"select {', '.join(cols)} from face_type_data where label=?", (face_type,)).fetchone()
    if not row:
        return ""
    out = []
    for col, value in zip(cols, row):
        part, side = FACE_COLUMNS[col]
        for tag in (value or "").split("|"):
            name, _, pct = tag.partition("__")
            if not name or name == "Base" or name not in TAGS[part]:
                continue
            out.append(f"{part}.{TAGS[part].index(name)}.{side}*{(int(pct) if pct else 100) / 100:g}")
    return " ".join(out)


def voiced_faces(m, chara, motion):
    """Every face_type her voiced lines (home screen etc.) play with her own body motion, in line order: the game
    shows the motion with each of them (Gold Ship mot03: WaraiC, DoyaA, DereA), so each becomes a variant."""
    out = []
    for (ms,) in m.execute("select motion_set from character_system_text where character_id=? and motion_set > 0 "
                           "order by voice_id", (chara,)):
        r = m.execute("select body_motion, body_motion_type, face_type from chara_motion_set where id=?", (ms,)).fetchone()
        if r and r[0] == motion and r[1] == 2 and r[2] not in out:
            out.append(r[2])
    return out


def standby(m, chara):
    """[(meta name, face spec)] from the game's standby list, or None if she has none."""
    row = m.execute("select * from chara_category_motion where chara_id=?", (chara,)).fetchone()
    if not row:
        return None
    out = []
    for i in (x for x in row[1:] if x):
        name, kind, face = m.execute("select body_motion, body_motion_type, face_type from chara_motion_set "
                                     "where id=?", (i,)).fetchone()
        if kind == 2:
            n = f"3d/motion/event/body/chara/chr{chara}_00/anm_eve_chr{chara}_00_{name}_loop"
        elif kind == 3:
            n = f"3d/motion/event/body/type00/anm_eve_type00_{name}_loop"
        else:
            print(f"standby {name}: body_motion_type {kind} not known, skipped")
            continue
        out.append((n, face_spec(m, face)))
    return out


def run(script, *args):
    return steps.run(script, *args)  # in this process (session 36)


def hip_travel(clip_json):
    d = json.loads(Path(clip_json).read_text(encoding="utf-8"))
    pos = d["tracks"].get("Hip", {}).get("pos") or []
    if not pos:
        return 0.0
    xs, zs = [p[0] for p in pos], [p[2] for p in pos]
    return max(max(xs) - min(xs), max(zs) - min(zs))


def main():
    args = sys.argv[1:]
    max_travel = 0.3
    if "--max-travel" in args:
        i = args.index("--max-travel"); max_travel = float(args[i + 1]); del args[i:i + 2]
    if len(args) != 1:
        raise SystemExit(__doc__)
    chara = int(args[0])
    outfits = sorted(d for d in (steps.ASSETS).glob(f"chara_{chara}_*")
                     if (d / "pack" / f"{d.name}.umamdl").exists())
    if not outfits:
        raise SystemExit(f"no built outfits for chara {chara} in assets\\")
    skeleton = next((d / "export" / "chara.json" for d in outfits if (d / "export" / "chara.json").exists()), None)
    if not skeleton:
        raise SystemExit("no export\\chara.json in her outfit folders")

    db, ab = U.load_keys(CFG)
    c = U.open_meta(db)
    prefix = f"3d/motion/event/body/chara/chr{chara}_00/anm_eve_chr{chara}_00_"
    names = [n for (n,) in c.execute("select n from a where n like ?", (prefix + "%",))]
    idle = prefix + "idle01_loop"
    if idle not in names:
        raise SystemExit(f"{idle} not in meta")
    m = sqlite3.connect(MASTER)
    listed = standby(m, chara)
    # her own motNN the standby list leaves out (Vasya 2026-11-11: e.g. Gold Ship's mot03 shrug): one variant per
    # expression her voiced lines play it with (character_system_text.motion_set), or one without any
    listed_names = {n for n, _ in listed or []}
    own = [n for n in sorted(names) if re.fullmatch(r"mot\d\d_loop", n[len(prefix):]) and n not in listed_names]
    extra = []
    for n in own:
        found = voiced_faces(m, chara, n[len(prefix):-len("_loop")])
        extra += [(n, face_spec(m, f)) for f in found] or [(n, "")]
        print(f"{n.split('/')[-1]}: not in the standby list, expressions {', '.join(found) or 'none'} (voiced lines)")
    for motion, faces in HAND_FACES.get(chara, {}).items():
        n = prefix + motion + "_loop"
        if n in names:
            extra += [(n, hand_face(*f)) for f in faces]
            print(f"{motion}: + hand-made faces {faces}")
    variants = (listed or []) + extra
    # the motion's own start (_s) and end (_e) clips, when the game has both: played start > loop > end
    # (Gold Ship's mot03 spins in its start; we played the loop alone before)
    ends = {}
    for n, _ in variants:
        base = n[:-len("_loop")]
        if all(c.execute("select 1 from a where n=?", (base + x,)).fetchone() for x in ("_s", "_e")):
            ends[n] = (base + "_s", base + "_e")

    anim = steps.ASSETS / f"chara_{chara}_idles" / "anim"
    anim.mkdir(parents=True, exist_ok=True)
    clips = []  # (file stem, is idle)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:  # UnityPy may keep the last bundle open
        wanted = [idle] + [v for v, _ in variants] + [x for se in ends.values() for x in se]
        for n in dict.fromkeys(wanted):  # each clip once (a motion may have several faces)
            row = c.execute("select h, e from a where n=?", (n,)).fetchone()
            h, e = row or (None, None)
            if not row:
                print(f"not in meta: {n}")
                continue
            if not (U.GAME / "dat" / h[:2] / h).exists():
                print(f"not downloaded: {n}")
                continue
            bundle = Path(tmp) / (n.split("/")[-1] + ".unity3d")
            bundle.write_bytes(U.read_bundle(ab, h, e))
            stem = n.split("/")[-1].replace("anm_eve_", "")  # chr1007_00_mot01_loop, type00_gatts02_loop
            out = anim / f"{stem}.json"
            run(PY / "export_anim.py", bundle, skeleton, out)
            travel = hip_travel(out)
            if n != idle and n.endswith("_loop") and travel > max_travel:  # start / end may turn her (spin)
                print(f"drop {stem}: hip moves {travel:.2f} m")
                continue
            clips.append((stem, n == idle, n))
            print(f"clip {stem}: hip moves {travel:.2f} m")

    idle_file = next(f"{s}.umaanim" for s, i, _ in clips if i)
    stems = {n: s for s, _, n in clips}  # exported clips (dropped / missing ones left out)

    def clip_field(n):  # start>loop>end when both ends exported, else the loop alone
        s, e = ends.get(n, (None, None))
        if s in stems and e in stems:
            return f"{stems[s]}.umaanim>{stems[n]}.umaanim>{stems[e]}.umaanim"
        return f"{stems[n]}.umaanim"
    variant_lines = [f"variant={clip_field(n)}" + (f";{f}" if f else "") for n, f in variants if n in stems]
    for d in outfits:
        pack = d / "pack"
        keep = {f"{s}.umaanim" for s, _, _ in clips}
        for old in list(pack.glob("chr*_00_*.umaanim")) + list(pack.glob("type00_*.umaanim")):
            if old.name not in keep:
                old.unlink()
        for s, _, _ in clips:
            run(PY / "pack_uma.py", "anim", pack / f"{d.name}.umamdl.bones.json", anim / f"{s}.json",
                pack / f"{s}.umaanim")
        (pack / "clips.txt").write_text("\n".join([f"idle={idle_file}"] + variant_lines) + "\n", encoding="utf-8")
        print(f"{d.name}: idle + {len(variant_lines)} variants")


if __name__ == "__main__":
    main()
