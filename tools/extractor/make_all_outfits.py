"""Every character's own outfits (dress_data: chara_id > 0, body_type >= 100) as assets\\chara_<id>_<body sub>
via make_outfit.py, in this process (steps.py; was make_outfit.ps1, one Python per step). Skips outfits already packed; one failure doesn't stop the rest. Progress + summary in
assets\\make_all_outfits.log. Long: run detached (Start-Process), ~half a minute per outfit.
Usage: python make_all_outfits.py [chara id ...]"""
import sqlite3, sys, time
from pathlib import Path
import steps

ROOT = Path(__file__).resolve().parents[2]
import paths  # noqa: E402
MASTER = paths.MASTER
LOG = steps.ASSETS / "make_all_outfits.log"


def log(s):
    line = time.strftime("%H:%M:%S ") + s
    print(line, flush=True)
    with open(LOG, "a", encoding="utf-8") as f:
        f.write(line + "\n")


def main(only):
    m = sqlite3.connect(MASTER)
    tails = dict(m.execute("select id, tail_model_id from chara_data"))
    rows = m.execute("select id, chara_id, body_type_sub, head_sub_id from dress_data "
                     "where chara_id > 0 and body_type >= 100 order by chara_id, id").fetchall()
    if only:
        rows = [r for r in rows if str(r[1]) in only]
    done = failed = skipped = 0
    log(f"start: {len(rows)} outfits")
    for dress, chara, sub, head in rows:
        name = f"chara_{chara}_{sub:02d}"
        if (steps.ASSETS / name / "pack" / f"{name}.umamdl").exists():
            skipped += 1
            continue
        tail = f"tail{tails.get(chara, 1):04d}_00"
        t0 = time.time()
        err = ""
        try:
            steps.run("make_outfit.py", chara, f"{sub:02d}", "--head", f"{head:02d}", "--tail", tail)
        except RuntimeError as e:
            err = str(e)
        ok = not err and (steps.ASSETS / name / "pack" / f"{name}.umamdl").exists()
        if ok:
            done += 1
            log(f"ok   {name} (dress {dress}, head {head:02d}, {tail}) {time.time() - t0:.0f} s")
        else:
            failed += 1
            log(f"FAIL {name} (dress {dress}): {err or 'no model pack'}")
    # make_idles / make_voice / shared.py need one skeleton (export\chara.json) of hers; extract.py's cleanup keeps one,
    # but Umas cleaned before that rule (session 37) have none: export it again from her first outfit (no repack)
    firsts = {}
    for dress, chara, sub, head in rows:
        firsts.setdefault(chara, (sub, head))
    for chara, (sub, head) in firsts.items():
        if any((d / "export" / "chara.json").exists() for d in steps.ASSETS.glob(f"chara_{chara}_*")):
            continue
        import make_outfit
        tail = f"tail{tails.get(chara, 1):04d}_00"
        make_outfit.skeleton(chara, f"{sub:02d}", f"{head:02d}", tail)
        log(f"skeleton chara_{chara}_{sub:02d}: exported again")
    log(f"end: {done} made, {skipped} already there, {failed} failed")


if __name__ == "__main__":
    main(sys.argv[1:])
