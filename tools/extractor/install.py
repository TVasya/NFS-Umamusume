"""install.py - put the built Umas into a UG2 install (session 37; deploy.ps1's outfit / voice / training logic in
Python, for the player's extractor). Never touches the player's NFSUma.ini, the ASI or anything outside the folders
below.

  python install.py <work folder> <UG2 folder>    (or install(...) from extract.py)

Built = an Uma whose every catalog outfit has a pack in the work folder. Installed into Scripts\\:
  NFSUmaData\\<SLOT>\\outfits\\<outfit>\\, <SLOT>\\shared\\, GENERIC\\   outfit files, each identical file once in the most
      shared place the ASI looks (outfit -> <SLOT>\\shared -> GENERIC, CharacterRenderer::Find): clips, textures
      (tex\\<name>), the face (face.umaface when shared). Per key the most common content is shared when 2+ outfits
      have it (ties: the smaller hash); content shared by 2+ slots goes to GENERIC. Model, springs, materials and
      clips.txt always stay in the outfit.
  NFSUmaData\\<SLOT>\\voice\\, training.ini                                    from the work folder
  NFSUmaData\\<SLOT>\\UG2\\TEXTURES.BIN, DBM.bin, GEOMETRY.BIN                  <work>\\slots\\<SLOT> (worker's slot step)
  UnlimiterData\\<SLOT>.ini                                                   data\\unlimiter_slot.ini (one for all)
  NFSUmaData\\UmaUG2_FE.BIN   the shipped pack (UMA_PACKAGE) without SECONDARY_LOGO_* + the built Umas' logos
  NFSUmaData\\sound\\ footsteps, fx\\ comic eyes, slots.json (the built slots in catalog.order, from their slot.json)
A slot that is not built (any name the game's slots.json, the shipped name table or the work folder knows) loses its
UnlimiterData ini and NFSUmaData\\<SLOT>\\ (a car without an Uma would be broken). Copies are incremental (size + write time, 2 s tolerance for FAT); files left in the managed folders that
were not planned are deleted.
"""
import hashlib
import json
import os
import re
import shutil
import sys
from collections import Counter, defaultdict
from pathlib import Path

import paths
from steps import write_safe

PACKAGE = paths.PACKAGE  # the shipped files (FE pack base)
TEMPLATE_INI = paths.PY / "data" / "unlimiter_slot.ini"  # every Uma slot's UnlimiterData ini (nothing slot-specific)
FX = ["tex_eff_chr_emo_eye_000", "tex_eff_chr_emo_eye_001", "mtl_eff_chr_emo_eye_002", "mtl_eff_chr_emo_eye_003"]


def catalog(work):
    """{"slots": [...]}: the entries the worker's slot step wrote (<work>\\slots\\<SLOT>\\slot.json), in slot order."""
    import catalog as C
    entries = [json.loads(p.read_text(encoding="utf-8")) for p in sorted((Path(work) / "slots").glob("*/slot.json"))]
    return {"slots": C.order(entries)}


def chara_of(slot):
    for o in slot["outfits"]:
        m = re.match(r"chara_(\d+)_", o.get("folder") or "")
        if m:
            return int(m.group(1))
    return None


def known_names(scripts):
    """Every slot name an earlier install may have left in the game: its slots.json, the shipped name table."""
    import catalog as C
    names = {n for _, n in C.table()}
    try:
        names |= {s["name"] for s in json.loads((scripts / "NFSUmaData" / "slots.json").read_text(encoding="utf-8"))
                  ["slots"]}
    except (OSError, ValueError, KeyError):
        pass
    return names


def fe_pack(work, ug2, logos, log):
    """UmaUG2_FE.BIN: the shipped pack's textures without any SECONDARY_LOGO_ (the 84 premade ones may still be in
    it) + the built Umas' logos. Written only when its bytes change (the copy into the game stays incremental)."""
    import contextlib
    import io
    import make_fe_textures
    out = Path(work) / "fe" / "UmaUG2_FE.BIN"
    tmp = out.with_name(out.name + ".new")
    tmp.parent.mkdir(parents=True, exist_ok=True)
    with contextlib.redirect_stdout(io.StringIO()):
        make_fe_textures.main(str(ug2), str(tmp), [str(p) for p in logos],
                              base=str(PACKAGE / "NFSUmaData" / "UmaUG2_FE.BIN"), drop=["SECONDARY_LOGO_"])
    if out.exists() and out.read_bytes() == tmp.read_bytes():
        tmp.unlink()
    else:
        os.replace(tmp, out)
    log(f"UmaUG2_FE.BIN: {len(logos)} secondary logos")
    return out


def built(work, slot):
    """True when every outfit of the slot has its model pack in the work folder and, when the extractor's worker built
    her, every one of its steps worked (a failed voice step once left an Uma installed without voice, 2026-12-04)."""
    folders = [o["folder"] for o in slot["outfits"] if o.get("folder")]
    if not folders or not all((Path(work) / f / "pack" / f"{f}.umamdl").exists() for f in folders):
        return False
    state = Path(work) / "state" / f"{chara_of(slot)}.json"
    try:
        return all(v == "ok" for v in json.loads(state.read_text()).values()) if state.exists() else True
    except (OSError, ValueError):
        return False


def game_running(ug2):
    exe = Path(ug2) / "SPEED2.EXE"
    if not exe.exists():
        return False
    try:
        with open(exe, "r+b"):
            return False
    except PermissionError:  # a running exe cannot be opened for writing
        return True


class Hashes:
    """MD5 by path, cached by size + write time (only changed files are read again)."""
    def __init__(self, file):
        self.file = Path(file)
        try:
            self.c = json.loads(self.file.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            self.c = {}

    def __call__(self, p):
        st = os.stat(p)
        stamp = f"{st.st_size}|{st.st_mtime_ns}"
        e = self.c.get(str(p))
        if e and e[0] == stamp:
            return e[1]
        h = hashlib.md5(Path(p).read_bytes()).hexdigest()
        self.c[str(p)] = [stamp, h]
        return h

    def save(self):
        self.file.parent.mkdir(parents=True, exist_ok=True)
        write_safe(self.file, json.dumps(self.c))


class Copier:
    """Puts a built file into the game: a hard link when the build and the game share an NTFS drive (one copy on
    disk, Vasya 2026-12-04), else a copy. A link already pointing at the build file is left alone; an older copy or
    a link to a replaced build file is swapped for a new link. The first failed link (another drive, FAT / exFAT)
    turns linking off for the rest of the install."""
    def __init__(self, link=True):
        self.keep, self.copied, self.linked, self.skipped = set(), 0, 0, 0
        self.link = link

    def __call__(self, src, dst, link=True):
        """link=False: always a copy (shipped files: a link would tie the repo's own files to the game's)."""
        dst = Path(dst)
        self.keep.add(os.path.normcase(str(dst)))
        s = os.stat(src)
        if dst.exists():
            if os.path.samefile(src, dst):
                self.skipped += 1
                return
            d = os.stat(dst)
            if not (self.link and link) and d.st_size == s.st_size and abs(d.st_mtime - s.st_mtime) <= 2:
                self.skipped += 1  # 2 s: FAT / exFAT keep write times in 2 s steps
                return
        dst.parent.mkdir(parents=True, exist_ok=True)
        if self.link and link:
            tmp = dst.with_name(dst.name + ".lnk_tmp")
            try:
                tmp.unlink(missing_ok=True)
                os.link(src, tmp)
                os.replace(tmp, dst)  # never writes into the old file: other links to it stay as they were
                self.linked += 1
                return
            except OSError:
                tmp.unlink(missing_ok=True)
                self.link = False
                if dst.exists() and os.stat(dst).st_size == s.st_size and abs(os.stat(dst).st_mtime - s.st_mtime) <= 2:
                    self.skipped += 1
                    return
        tmp = dst.with_name(dst.name + ".copy_tmp")
        shutil.copy2(src, tmp)  # keeps the write time: the next run sees it unchanged
        os.replace(tmp, dst)  # a replaced file, not one written into: a hard-linked old file keeps its content
        self.copied += 1

    def prune(self, folder):
        """Delete files under folder that were not planned, then empty folders."""
        n = 0
        folder = Path(folder)
        if not folder.is_dir():
            return 0
        for root, dirs, files in os.walk(folder):
            for f in files:
                p = os.path.join(root, f)
                if os.path.normcase(p) not in self.keep:
                    os.remove(p)
                    n += 1
        for root, dirs, files in sorted(os.walk(folder), key=lambda x: -len(x[0])):
            if root != str(folder) and not os.listdir(root):
                os.rmdir(root)
        return n


def outfit_plan(work, folders, hashes):
    """-> (own: {outfit: [(name, src)]}, shared: {key: (src, hash)}) for one slot's outfits."""
    files = defaultdict(list)  # key -> [(outfit, src, hash)]
    own = {}
    for f in folders:
        d = Path(work) / f
        pack = d / "pack"
        own[f] = [(p.name, p) for ext in ("*.umamdl", "*.umaspring", "*.umamat") for p in sorted(pack.glob(ext))]
        if (pack / "clips.txt").exists():
            own[f].append(("clips.txt", pack / "clips.txt"))
        cands = [(p.name, p) for p in sorted(pack.glob("*.umaanim"))]
        cands += [("face.umaface", p) for p in sorted(pack.glob("*.umaface"))]
        cands += [(f"tex/{p.name}", p) for p in sorted((d / "export" / "tex").glob("*.png"))]
        for k, p in cands:
            files[k].append((f, p, hashes(p)))
    shared = {}
    for k, entries in files.items():
        counts = Counter(h for _, _, h in entries)
        best, n = min(counts.items(), key=lambda x: (-x[1], x[0]))
        for f, p, h in entries:
            if n >= 2 and h == best:
                shared[k] = (p, h)
                continue
            own[f].append((p.name if k == "face.umaface" else k, p))  # an own face keeps <outfit>.umaface
    return own, shared


def install(work, ug2, log=print):
    work, ug2 = Path(work), Path(ug2)
    if game_running(ug2):
        raise RuntimeError(f"UG2 is running from {ug2} - close it first")
    scripts = ug2 / "Scripts"
    data = scripts / "NFSUmaData"
    cat = catalog(work)
    slots = [s for s in cat["slots"] if built(work, s)]
    if not slots:
        raise RuntimeError("no Uma is built yet")
    hashes = Hashes(work / "install_hashes.json")
    copy = Copier(link=os.environ.get("UMA_INSTALL_COPY") != "1")
    plans = {}
    for s in slots:
        folders = [o["folder"] for o in s["outfits"] if o.get("folder")]
        plans[s["name"]] = outfit_plan(work, folders, hashes)
    # content shared by 2+ slots -> GENERIC (the same source every run, else it would be copied again)
    by = defaultdict(list)
    for slot, (_, shared) in plans.items():
        for k, (p, h) in shared.items():
            by[(k, h)].append(p)
    generic = {k: min(ps, key=str) for (k, h), ps in by.items() if len(ps) >= 2}
    generic_hash = {k: h for (k, h), ps in by.items() if len(ps) >= 2}
    for slot, (_, shared) in plans.items():
        for k in [k for k, (p, h) in shared.items() if generic_hash.get(k) == h]:
            del shared[k]
    for k, p in generic.items():
        copy(p, data / "GENERIC" / k)
    for s in slots:
        slot, chara = s["name"], chara_of(s)
        own, shared = plans[slot]
        for k, (p, _) in shared.items():
            copy(p, data / slot / "shared" / k)
        for o, files in own.items():
            for name, p in files:
                copy(p, data / slot / "outfits" / o / name)
        voice = work / f"chara_{chara}_voice"
        if (voice / "voice.txt").exists():
            for p in sorted(voice.iterdir()):
                if p.is_file():
                    copy(p, data / slot / "voice" / p.name)
        if (work / "training" / f"{chara}.ini").exists():
            copy(work / "training" / f"{chara}.ini", data / slot / "training.ini")
        # her slot files, made by the worker's slot step (session 38; were shipped premade)
        for name in ("TEXTURES.BIN", "DBM.bin", "GEOMETRY.BIN"):
            src = work / "slots" / slot / name
            if not src.exists():
                raise RuntimeError(f"{slot}: no {name} in {src.parent} (run the extractor for her again)")
            copy(src, data / slot / "UG2" / name)
        copy(TEMPLATE_INI, scripts / "UnlimiterData" / f"{slot}.ini", link=False)
        log(f"{slot}: {len(own)} outfits, {len(shared)} shared files")
    log(f"GENERIC: {len(generic)} files")
    copy(fe_pack(work, ug2, [work / "slots" / s["name"] / f"SECONDARY_LOGO_{s['name']}.dds" for s in slots], log),
         data / "UmaUG2_FE.BIN")
    for p in sorted((work / "sound" / "foot").glob("*.wav")):
        copy(p, data / "sound" / p.name)
    for n in FX:
        if (work / "fx_emo" / f"{n}.png").exists():
            copy(work / "fx_emo" / f"{n}.png", data / "fx" / f"{n}.png")
    removed = copy.prune(data / "GENERIC")
    for s in slots:
        for sub in ("outfits", "shared", "voice"):
            removed += copy.prune(data / s["name"] / sub)
    # slots not built: no car without her (Unlimiter would still add one). Every name an earlier install or the
    # premade package may have left: the game's slots.json, the shipped name table, this work folder's slots.
    names = {s["name"] for s in slots}
    gone = []
    for n in sorted((known_names(scripts) | {s["name"] for s in cat["slots"]}) - names):
        ini = scripts / "UnlimiterData" / f"{n}.ini"
        if ini.exists() or (data / n).exists():
            ini.unlink(missing_ok=True)
            shutil.rmtree(data / n, ignore_errors=True)
            gone.append(n)
    if gone:
        log(f"not built, removed: {' '.join(gone)}")
    out = dict(cat)
    out["slots"] = slots
    data.mkdir(parents=True, exist_ok=True)
    write_safe(data / "slots.json", json.dumps(out, indent=1, ensure_ascii=False) + "\n")  # never half-written
    hashes.save()
    log(f"files: {copy.linked} linked, {copy.copied} copied, {copy.skipped} unchanged, {removed} stale removed; "
        f"slots.json: {len(slots)} slots")
    return [s["name"] for s in slots]


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    install(sys.argv[1], sys.argv[2])
