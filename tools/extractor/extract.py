"""extract.py - the player's extractor: builds the Umas from the player's own Uma install and puts them into UG2
(session 37; design docs/EXTRACTOR.md). Uma assets never ship: this run makes them on the player's PC.

  python extract.py --uma <Uma folder> --ug2 <UG2 folder> [--umas 1001,1007|all] [--jobs N] [--work <folder>]
                    [--keep-work] [--no-install] [--json] [--keys <Config.cs>]
  python extract.py --list [--json] --uma <Uma folder> [--work <folder>]     (the window: the Umas and which are built)

--uma   the player's Uma install: the game folder, its UmamusumePrettyDerby_Data or its Persistent folder (given by the
        player, never searched for: Vasya 2026-12-04). Must hold meta, dat\\ and master\\master.mdb.
--ug2   the UG2 folder (SPEED2.EXE) with the mod installed (Scripts\\NFSUma.asi).
--umas  chara ids (default: every Uma of the player's master.mdb with outfits of her own). Umas already finished in the work folder are skipped.
--work  where everything is built (default: work\\ next to this file). Kept between runs: a rebuilt Uma only redoes
        what is missing. Bundles and exports of a finished Uma are deleted unless --keep-work (only packs, textures,
        voice and clip JSONs stay).
--json  one JSON line per event on stdout for the window: {"event": "step", "uma": 1007, "step": "voice",
        "state": "done", "s": 4.4}; events: start, shared, step, uma, install, error, end.
--keys  a local Config.cs instead of downloading UmaViewer's (offline runs).

Order: paths checked -> keys (UmaViewer's public Config.cs, downloaded each run; the last one is reused when offline)
-> meta opened and master.mdb read (fail early) -> shared pieces once (base clips, footsteps, comic eyes; shared.py)
-> per Uma, --jobs at once, each in its own process running all its steps in that process (steps.py): own outfits,
shared outfits, idles, face, voice, materials, training, car icon, slot files (catalog.py: catalog entry, DBM,
GEOMETRY, logo; session 38) -> install (install.py: slots.json, Unlimiter inis, UmaUG2_FE.BIN with the built logos).
Inside: extract.py --worker <chara> <SLOT> runs one Uma (the parent sets UMA_* in the environment).
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import threading
import time
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import wine_fix  # noqa: F401  before anything that imports numpy

PY = Path(__file__).resolve().parent
CONFIG_URL = "https://raw.githubusercontent.com/katboi01/UmaViewer/master/Assets/Scripts/Config.cs"
STEPS = ("outfits", "generic", "idles", "face", "voice", "umamat", "training", "icon", "slot")
_lock = threading.Lock()
JSON = False


def emit(event, text="", **kw):
    with _lock:
        if JSON:
            print(json.dumps({"event": event, **kw, **({"text": text} if text else {})}, ensure_ascii=False), flush=True)
        elif text:
            print(time.strftime("%H:%M:%S ") + text, flush=True)


# ---------------------------------------------------------------- paths and keys

def find_persistent(p):
    """The Persistent folder from what the player gave (game root, _Data or Persistent itself), else None."""
    p = Path(p)
    for c in (p, p / "Persistent", p / "UmamusumePrettyDerby_Data" / "Persistent"):
        if (c / "meta").is_file() and (c / "master" / "master.mdb").is_file() and (c / "dat").is_dir():
            return c
    return None


def check_paths(uma, ug2):
    errors = []
    persistent = find_persistent(uma) if uma else None
    if not persistent:
        errors.append(f"Uma folder: no meta, dat\\ and master\\master.mdb in {uma} (give the Uma game folder, e.g. "
                      "...\\steamapps\\common\\UmamusumePrettyDerby; start the game once so it downloads its data)")
    ug2 = Path(ug2) if ug2 else None
    if not ug2 or not (ug2 / "SPEED2.EXE").is_file():
        errors.append(f"UG2 folder: no SPEED2.EXE in {ug2}")
    elif not (ug2 / "Scripts" / "NFSUma.asi").is_file():
        errors.append(f"UG2 folder: the mod is not installed (no Scripts\\NFSUma.asi in {ug2})")
    return persistent, ug2, errors


def large_address_aware(exe):
    """SPEED2.EXE's 4GB patch (IMAGE_FILE_LARGE_ADDRESS_AWARE in the PE header): True / False, None if unreadable.
    The game needs it with the Umas loaded; extracting does not, so a run only warns (Vasya, session 39)."""
    try:
        h = Path(exe).read_bytes()[:4096]
        pe = int.from_bytes(h[0x3C:0x40], "little")
        if h[:2] != b"MZ" or h[pe:pe + 4] != b"PE\0\0":
            return None
        return bool(int.from_bytes(h[pe + 22:pe + 24], "little") & 0x20)
    except (OSError, ValueError):
        return None


def get_keys(work, given):
    """Path of a Config.cs with the keys: given, else downloaded (saved in the work folder), else the last download."""
    if given:
        return Path(given)
    dst = work / "keys" / "Config.cs"
    try:
        with urllib.request.urlopen(urllib.request.Request(CONFIG_URL, headers={"User-Agent": "NFSUma-extractor"}),
                                    timeout=30) as r:
            src = r.read()
        if b"GlobalDBKey" not in src or b"ABKey" not in src:
            raise ValueError("no keys in the downloaded file")
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(src)
        emit("keys", "keys: downloaded UmaViewer's Config.cs", state="downloaded")
    except Exception as e:  # noqa: BLE001 - offline: the last download still works if the game has not changed keys
        if not dst.exists():
            raise RuntimeError(f"keys: could not download {CONFIG_URL} ({e}) and no earlier copy") from e
        emit("keys", f"keys: download failed ({e}), using the last one", state="cached")
    return dst


GB_PER_JOB = 1.5  # one Uma's worker + its step process peak ~1.3 GB private (measured 2026-12-10, Silence Suzuka)


def free_memory_gb():
    """Memory a new process can still commit (RAM + page file left), GB; None if unknown. A build that runs out of it
    dies with MemoryError: rc2 test, 8 at once with ~5.5 GB free -> 81 of 84 failed (session 40)."""
    try:
        import ctypes

        class MS(ctypes.Structure):
            _fields_ = [("len", ctypes.c_ulong), ("load", ctypes.c_ulong)] + \
                       [(n, ctypes.c_ulonglong) for n in ("tp", "ap", "tpf", "apf", "tv", "av", "aev")]
        m = MS()
        m.len = ctypes.sizeof(MS)
        return m.apf / 2 ** 30 if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)) else None
    except Exception:  # noqa: BLE001
        return None


def set_env(persistent, ug2, work, keys):
    os.environ.update(UMA_PERSISTENT=str(persistent), UMA_UG2=str(ug2), UMA_ASSETS=str(work), UMA_KEYS=str(keys))


DOWNLOAD_HINT = ("start the Uma game and download all its data (title screen menu > Download all data), then "
                 "run the extractor again")


def missing_downloads(c, m, dat, chara):
    """Bundles her build reads that the Uma game lists (meta) but has not downloaded (no file in dat\\).
    Checked 2026-12-04 on a fully downloaded Global install: nothing missing for any of the 84 Umas. The generic
    outfits' bodies and textures too (session 38): one missing would drop an outfit and shift the DBM outfit numbers
    saves keep."""
    import catalog
    generic_need = catalog.expected(m, c, chara)[2]
    pats = [f"3d/chara/body/bdy{chara}_%", f"3d/chara/head/chr{chara}_%", f"chara/chr{chara}/%",
            f"3d/motion/event/body/chara/chr{chara}_00/%", f"lipsync/system/{chara}/%"]
    # voice: only the banks of lines make_voice.py uses (its categories); old event banks (snd_voi_event_09xxxx)
    # stay undownloaded even after "download all" (38 of 84 Umas list one, 2026-12-04) and are never read
    from make_voice import category
    sheets = {s for v, s in m.execute("select voice_id, cue_sheet from character_system_text where character_id=? "
                                      "and cue_sheet != ''", (chara,)) if category(v)}
    pats += [f"sound/v/{s}.%" for s in sorted(sheets)]
    out = list(generic_need)
    for p in pats:
        out += [n for n, h in c.execute("select n, h from a where n like ?", (p,)) if not (dat / h[:2] / h).exists()]
    return out


# ---------------------------------------------------------------- one Uma (worker process)

def worker(chara, slot):
    """All steps of one Uma in this process; state in <work>\\state\\<chara>.json (a step that worked is skipped)."""
    import sqlite3
    import paths
    import steps
    import catalog
    import uma_meta as U
    work = paths.ASSETS
    state_file = work / "state" / f"{chara}.json"
    state_file.parent.mkdir(parents=True, exist_ok=True)
    state = steps.read_json(state_file, {})  # unreadable (power cut while saving): her steps run again
    if not isinstance(state, dict):
        state = {}
    m = sqlite3.connect(f"file:{paths.MASTER}?mode=ro", uri=True)
    # her outfits from master + meta (session 38; was config/slots.json): all her own, the generic ones her shape has
    folders, generic, _ = catalog.expected(m, U.open_meta(U.load_keys(paths.CONFIG_CS)[0]), chara)

    def run(name):
        if name == "outfits":
            steps.run("make_all_outfits.py", chara)
        elif name == "generic":
            if generic:
                steps.run("make_generic_outfits.py", chara, *generic)
        elif name == "idles":
            # every Uma, Special Week too (her clips.txt has had make_idles' variants since 2026-11-14)
            steps.run("make_idles.py", chara)
        elif name == "face":
            steps.run("export_face.py", chara)
        elif name == "voice":
            steps.run("make_voice.py", chara)
        elif name == "umamat":
            steps.run("make_umamat.py", work, *[f for f in folders if (work / f / "pack").is_dir()])
        elif name == "training":
            steps.run("make_training.py", chara)
        elif name == "icon":
            steps.run("make_slot_textures.py", chara, slot, work / "slots" / slot / "TEXTURES.BIN", "--game", paths.UG2)
        elif name == "slot":
            # catalog entry, DBM, GEOMETRY, logo (session 38); only once every outfit is built: the entry lists them
            miss = [f for f in folders if not (work / f / "pack" / f"{f}.umamdl").exists()]
            if miss:
                raise RuntimeError(f"outfits not built: {' '.join(miss)}")
            catalog.write_slot(m, chara, slot, folders, catalog.Names(m, work), work / "slots" / slot, paths.UG2)

    # idles / voice read a skeleton of hers; with none left (cleaned before session 38's rule) the outfits step
    # exports it again (make_all_outfits.py), so it runs even if marked done (session 39)
    if (any(state.get(s) != "ok" for s in ("idles", "voice"))
            and not any((d / "export" / "chara.json").exists() for d in work.glob(f"chara_{chara}_*"))):
        state.pop("outfits", None)
    # an outfit step marked done must have left every pack: rc1 marked generic done with outfits missing (it exited 0
    # after a MemoryError), and every later run then failed at "slot" (session 40)
    for f in folders:
        if not (work / f / "pack" / f"{f}.umamdl").exists():
            state.pop("generic" if f.rsplit("_", 1)[-1].startswith("g") else "outfits", None)
    failed = []
    for name in STEPS:
        if state.get(name) == "ok" and (name != "slot" or (work / "slots" / slot / "slot.json").exists()):
            continue
        emit("step", f"{chara} {slot}: {name}", uma=chara, step=name, state="start")
        t0 = time.time()
        try:
            run(name)
            state[name] = "ok"
            emit("step", f"{chara} {slot}: {name} done {time.time() - t0:.1f} s", uma=chara, step=name, state="done",
                 s=round(time.time() - t0, 1))
        except RuntimeError as e:
            state[name] = "fail"
            failed.append(name)
            emit("step", f"{chara} {slot}: {name} FAILED: {e}", uma=chara, step=name, state="fail", error=str(e))
        steps.write_safe(state_file, json.dumps(state, indent=1))
    missing = [f for f in folders if not (work / f / "pack" / f"{f}.umamdl").exists()]
    if missing:
        failed.append("outfits " + " ".join(missing))
    return failed


def clean(work, chara):
    """A finished Uma keeps packs, textures (export\\tex), voice and clip JSONs; bundles and exports go, except the
    skeleton (export\\chara.json) of her first outfit: make_idles / make_voice / shared.py take the first one there
    is, so a later redo of those steps gives the same result."""
    first = True
    for d in sorted(work.glob(f"chara_{chara}_*")):
        for sub in ("bundles", "num", "pack.stale"):
            shutil.rmtree(d / sub, ignore_errors=True)
        skel = d / "export" / "chara.json"
        if skel.exists() and (d / "pack" / f"{d.name}.umamdl").exists() and first:
            first = False
            continue
        skel.unlink(missing_ok=True)


# ---------------------------------------------------------------- the run

def list_umas(uma, work):
    """--list (the window, session 39): one "list" event with every Uma of the player's master.mdb (plain SQLite, no
    keys needed): chara id, slot name, English name, built in the work folder (install.built). --ug2 is not checked."""
    try:
        persistent = find_persistent(uma)
        if not persistent:
            raise RuntimeError(check_paths(uma, None)[2][0])
        os.environ.update(UMA_PERSISTENT=str(persistent), UMA_ASSETS=str(work))
        import sqlite3
        import catalog
        import install
        master = sqlite3.connect(f"file:{persistent / 'master' / 'master.mdb'}?mode=ro", uri=True)
        names = catalog.Names(master, work)
        slots = catalog.slot_names(master, names)
        out = []
        for c in catalog.umas(master):
            sj = work / "slots" / slots[c] / "slot.json"
            try:
                done = sj.exists() and install.built(work, json.loads(sj.read_text(encoding="utf-8")))
            except (OSError, ValueError):
                done = False
            out.append({"uma": c, "slot": slots[c], "name": names.uma(c), "built": bool(done)})
        emit("list", f"{len(out)} Umas, {sum(u['built'] for u in out)} built", umas=out, work=str(work))
        return 0
    except Exception as e:  # noqa: BLE001
        emit("error", f"ERROR: {e}", error=str(e))
        return 2


def main(argv):
    global JSON
    if argv[:1] == ["--worker"]:
        JSON = os.environ.get("UMA_JSON") == "1"
        chara, slot = int(argv[1]), argv[2]
        failed = worker(chara, slot)
        if failed:
            emit("uma", f"{chara} {slot}: failed: {', '.join(failed)}", uma=chara, state="fail", failed=failed)
            return 1
        return 0

    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--uma", required=True)
    ap.add_argument("--ug2")  # not needed with --list
    ap.add_argument("--umas", default="all")
    ap.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 2) // 2)))
    ap.add_argument("--work", default=str(PY / "work"))
    ap.add_argument("--keep-work", action="store_true")
    ap.add_argument("--no-install", action="store_true")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--keys")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args(argv)
    JSON = a.json
    os.environ["UMA_JSON"] = "1" if a.json else "0"
    t_start = time.time()
    if a.list:
        return list_umas(a.uma, Path(a.work).resolve())
    try:
        persistent, ug2, errors = check_paths(a.uma, a.ug2)
        if errors:
            raise RuntimeError("\n".join(errors))
        if large_address_aware(ug2 / "SPEED2.EXE") is False:
            emit("warn", "SPEED2.EXE has no 4GB patch: the game may run out of memory with the Umas. Apply a 4GB "
                 "patch to it (e.g. NTCore's 4GB Patch) before playing.", large_address_aware=False)
        work = Path(a.work).resolve()
        if work == (PY.parents[1] / "assets").resolve() and not a.keep_work:
            raise RuntimeError("the repo's assets folder as --work needs --keep-work (its bundles are the developer's)")
        work.mkdir(parents=True, exist_ok=True)
        emit("status", "downloading the keys from UmaViewer")
        keys = get_keys(work, a.keys)
        emit("status", "opening the Uma game's file list")
        set_env(persistent, ug2, work, keys)
        import install
        import shared
        import uma_meta as U
        import paths
        db, _ = U.load_keys(paths.CONFIG_CS)
        try:
            U.open_meta(db)
        except Exception as e:  # noqa: BLE001
            raise RuntimeError(f"keys: meta does not open with UmaViewer's keys ({e}); the Uma game may have changed "
                               "them - wait for UmaViewer's update") from e
        import sqlite3
        master = sqlite3.connect(f"file:{paths.MASTER}?mode=ro", uri=True)
        master.execute("select count(*) from dress_data").fetchone()
        meta = U.open_meta(db)

        # every Uma of the player's master (Global 84, JP ~130), slot names from the shipped table, else the rule
        import catalog
        names = catalog.slot_names(master, catalog.Names(master, work))
        todo = [(c, names[c]) for c in catalog.umas(master)]
        if a.umas != "all":
            want = {int(x) for x in a.umas.replace(" ", "").split(",") if x}
            unknown = want - {c for c, _ in todo}
            if unknown:
                raise RuntimeError(f"no Uma with outfits of her own in the master: "
                                   f"{', '.join(map(str, sorted(unknown)))}")
            todo = [(c, s) for c, s in todo if c in want]
        skipped = []
        n_check = len(todo)
        for i, (chara, slot) in enumerate(list(todo)):
            emit("status", f"checking that the Uma game's files are downloaded: {i + 1} / {n_check}")
            miss =missing_downloads(meta, master, paths.PERSISTENT / "dat", chara)
            if miss:
                todo.remove((chara, slot))
                skipped.append(chara)
                emit("warn", f"{chara} {slot}: skipped, {len(miss)} of her files are not downloaded "
                     f"(e.g. {miss[0]}): {DOWNLOAD_HINT}", uma=chara, slot=slot, missing=len(miss))
        free = free_memory_gb()
        if free is not None and a.jobs > 1 and a.jobs * GB_PER_JOB > free:
            fit = max(1, int(free / GB_PER_JOB))
            emit("warn", f"only {fit} at once instead of {a.jobs}: {free:.1f} GB of memory free, each Uma needs about "
                 f"{GB_PER_JOB} GB (close other programs to build more at once)", jobs=fit, free_gb=round(free, 1))
            a.jobs = fit
        emit("status", "")
        emit("start", f"{len(todo)} Umas, {a.jobs} at once, work folder {work}", umas=[c for c, _ in todo],
             jobs=a.jobs, work=str(work))

        for name, fn in shared.PIECES.items():
            t0 = time.time()
            emit("shared", f"shared: {name}", piece=name, state="start")
            msg = fn()
            emit("shared", f"{msg} ({time.time() - t0:.1f} s)", piece=name, state="done", s=round(time.time() - t0, 1))

        results = {}

        def one(cs):
            chara, slot = cs
            t0 = time.time()
            emit("uma", f"{chara} {slot}: start", uma=chara, slot=slot, state="start")
            p = subprocess.Popen([sys.executable, str(Path(__file__).resolve()), "--worker", str(chara), slot],
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                 errors="replace", env=os.environ.copy())
            for line in p.stdout:  # the worker's events, passed on as they come
                with _lock:
                    print(line, end="", flush=True)
            ok = p.wait() == 0
            if ok and not a.keep_work:
                clean(work, chara)
            results[chara] = ok
            emit("uma", f"{chara} {slot}: {'built' if ok else 'NOT built'} ({time.time() - t0:.0f} s)", uma=chara,
                 slot=slot, state="done" if ok else "fail", s=round(time.time() - t0))

        with ThreadPoolExecutor(a.jobs) as pool:
            list(pool.map(one, todo))
        bad = [c for c, ok in results.items() if not ok]
        if bad and a.jobs > 1:
            # once more one at a time: most failures side by side are memory; steps that worked are not redone
            emit("warn", f"{len(bad)} Umas failed: trying them again one at a time", retry=bad)
            for cs in [cs for cs in todo if cs[0] in bad]:
                one(cs)
            bad = [c for c, ok in results.items() if not ok]

        if not a.no_install:
            emit("install", f"install into {ug2}", state="start")
            slots = install.install(work, ug2, log=lambda s: emit("install", s, state="log"))
            emit("install", f"installed: {len(slots)} Umas", state="done", slots=slots)
        emit("end", f"done in {time.time() - t_start:.0f} s: {len(todo) - len(bad)} of {len(todo)} built"
             + (f"; not built: {', '.join(map(str, bad))}" if bad else "")
             + (f"; skipped (not downloaded): {', '.join(map(str, skipped))} - {DOWNLOAD_HINT}" if skipped else ""),
             ok=not bad, failed=bad, skipped=skipped, s=round(time.time() - t_start))
        return 1 if bad else 0
    except Exception as e:  # noqa: BLE001 - every failure reaches the window as one clear message
        emit("error", f"ERROR: {e}", error=str(e))
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
