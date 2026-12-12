"""port_all.py - every Uma as a UG2 car slot, one Uma after another (the mass port, session 8).

  python port_all.py [chara id ...] [--jobs 6] [--list]

Per Uma (dress_data: has own outfits; chara id < 9000, staff are left out):
  repack   own outfits whose pack predates the tail / extra-submesh fixes (pack -> pack.stale, make_all_outfits.py)
  generic  make_generic_outfits.py     shared outfits
  idles    make_idles.py
  face     export_face.py
  voice    make_voice.py
  umamat   make_umamat.py              per-material specular (_SpecularColor / _SpecularPower) of her outfits
  slot     make_slot.py <chara> <SLOT>  DBM, geometry, Unlimiter ini, config\\NFSUma.ini SlotN lines
A step that worked is recorded in assets\\port\\<chara>.json and skipped next time; a failed step is logged and the
next one still runs (slot only needs built outfits). --jobs Umas are worked on at once (every step but slot: their
files are per Uma); then the slot steps run one by one in chara id order, so SlotN numbers follow the ids. Long
(hours): run detached (Start-Process), progress and summary in assets\\port_all.log.

Slot names: an existing slot in config\\NFSUma.ini keeps its name (UWEEK, UGOLDSHIP); otherwise U + her last name
word (letters only, Special Week -> UWEEK) when it has 3+ letters, else U + all her name's letters; cut to 13
characters, a digit added when taken. --list prints the names and does nothing else."""
import json
import re
import shutil
import sqlite3
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PY = Path(__file__).resolve().parent
import paths  # noqa: E402
MASTER = paths.MASTER
import slots_json  # noqa: E402  config/slots.json
LOG = ROOT / "assets" / "port_all.log"
STATE = ROOT / "assets" / "port"
# packs written before this lack the tail-texture / extra-submesh fixes (Gold Ship repacked 2026-11-11 09:26)
STALE_BEFORE = time.mktime((2026, 11, 11, 9, 0, 0, 0, 0, -1))
STEPS = ("repack", "generic", "idles", "face", "voice", "umamat", "slot")


LOCK = threading.Lock()


def log(s):
    line = time.strftime("%H:%M:%S ") + s
    with LOCK:
        print(line, flush=True)
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(line + "\n")


def umas(m):
    rows = m.execute("select distinct chara_id from dress_data where chara_id > 0 and chara_id < 9000 "
                     "and body_type >= 100 order by chara_id").fetchall()
    return [(c, m.execute("select text from text_data where category=6 and `index`=?", (c,)).fetchone()[0])
            for (c,) in rows]


def ini_slots():
    """chara id -> slot name, from the outfit folders already in config/slots.json."""
    out = {}
    for s in slots_json.load():
        ids = [re.match(r"chara_(\d+)_", o["folder"]) for o in s["outfits"]]
        ids = [m.group(1) for m in ids if m]
        if ids:
            out[int(ids[0])] = s["name"].upper()
    return out


def slot_names(list_):
    """The rule lives in catalog.py (session 38); existing slots keep their names."""
    import catalog
    have = ini_slots()
    taken = set(have.values())
    names = {}
    for chara, uma in list_:
        if chara not in have:
            have[chara] = catalog.rule_name(uma, taken)
            taken.add(have[chara])
        names[chara] = have[chara]
    return names


def run(*args):
    t0 = time.time()
    r = subprocess.run([str(a) for a in args], capture_output=True, text=True, encoding="utf-8", errors="replace",
                       cwd=PY)
    out = (r.stdout + r.stderr).strip().splitlines()
    return r.returncode == 0, time.time() - t0, out


def stale_outfits(m, chara):
    stale = []
    for (sub,) in m.execute("select body_type_sub from dress_data where chara_id=? and body_type >= 100", (chara,)):
        d = ROOT / "assets" / f"chara_{chara}_{sub:02d}"
        mdl = d / "pack" / f"{d.name}.umamdl"
        if mdl.exists() and mdl.stat().st_mtime < STALE_BEFORE:
            stale.append(d)
    return stale


def step(chara, slot, name, m):
    py = sys.executable
    if name == "repack":
        for d in stale_outfits(m, chara):
            old = d / "pack.stale"
            if old.exists():
                shutil.rmtree(old)
            (d / "pack").rename(old)
        return run(py, PY / "make_all_outfits.py", chara)
    if name == "generic":
        return run(py, PY / "make_generic_outfits.py", chara)
    if name == "idles":
        return run(py, PY / "make_idles.py", chara)  # Special Week too (her packs have had its variants since 2026-11-14)
    if name == "face":
        return run(py, PY / "export_face.py", chara)
    if name == "voice":
        return run(py, PY / "make_voice.py", chara)
    if name == "umamat":
        outfits = sorted(d.name for d in (ROOT / "assets").glob(f"chara_{chara}_*") if (d / "pack").is_dir())
        return run(py, PY / "make_umamat.py", ROOT / "assets", *outfits)
    return run(py, PY / "make_slot.py", chara, slot)


def state_of(chara):
    f = STATE / f"{chara}.json"
    return json.loads(f.read_text()) if f.exists() else {}


def work(chara, uma, slot, steps):
    """The given steps of one Uma; those recorded as ok are skipped, a failed one is logged and the next still runs."""
    state = state_of(chara)
    todo = [s for s in steps if state.get(s) != "ok"]
    if not todo:
        return
    log(f"== {chara} {uma} -> {slot}: {' '.join(todo)}")
    m = sqlite3.connect(MASTER)
    for s in todo:
        ok, secs, out = step(chara, slot, s, m)
        fails = [l for l in out if l.startswith("FAIL")]
        state[s] = "ok" if ok else "fail"
        (STATE / f"{chara}.json").write_text(json.dumps(state, indent=1))
        tail = " | ".join(out[-3:]) if not ok else (f"{len(fails)} FAIL lines" if fails else "")
        log(f"   {chara} {'ok  ' if ok else 'FAIL'} {s} {secs:.0f} s {tail}")
        for l in fails[:5]:
            log(f"        {chara} {l[:200]}")


def main(args):
    m = sqlite3.connect(MASTER)
    all_ = umas(m)
    names = slot_names(all_)
    if "--list" in args:
        for chara, uma in all_:
            print(chara, names[chara], uma)
        return
    jobs = 6
    if "--jobs" in args:
        i = args.index("--jobs"); jobs = int(args[i + 1]); del args[i:i + 2]
    only = {int(a) for a in args}
    todo = [(c, u) for c, u in all_ if not only or c in only]
    STATE.mkdir(parents=True, exist_ok=True)
    log(f"start: {len(todo)} Umas, {jobs} at once")

    def one(cu):
        try:
            work(*cu, names[cu[0]], STEPS[:-1])
        except Exception as e:  # one Uma's crash must not stop the others
            log(f"   {cu[0]} FAIL crashed: {e!r}")

    with ThreadPoolExecutor(jobs) as pool:
        list(pool.map(one, todo))
    for chara, uma in todo:  # slots one by one in id order: SlotN numbers follow the ids
        work(chara, uma, names[chara], STEPS[-1:])
    done = sum(1 for c, _ in todo if all(state_of(c).get(s) == "ok" for s in STEPS))
    log(f"end: {done} of {len(todo)} Umas with every step ok")


if __name__ == "__main__":
    main(sys.argv[1:])
