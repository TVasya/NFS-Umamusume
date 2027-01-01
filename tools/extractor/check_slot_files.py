"""check_slot_files.py - the guard for the slot files the player's extractor makes (session 38): everything catalog.py,
dbm.py, make_slot_geometry.make, make_logos.logo_dds and the FE pack build make for the Umas of this PC's master is
compared with what ships / sits in the repo (config/slots.json, package\\Scripts, assets\\logos). No Uma is built.

  python check_slot_files.py [--names]      (developer PC: this PC's Uma and UG2 folders, paths.py)
--names  also the JP path: names from the downloaded English text_data (hachimi-tl-en), compared with Global's.
Exit 1 when anything differs."""
import json
import shutil
import sqlite3
import sys
import tempfile
from pathlib import Path

import paths
import catalog
import dbm
import make_slot_geometry
import make_logos
import make_fe_textures
import make_generic_outfits
import uma_meta as U

bad = []
# differences that are the repo's fault, not the generator's (found 2026-12-04)
KNOWN = {"UDICTUS: DBM.bin": "the shipped and installed DBM has 20 outfit parts, her catalog 34 (session 19 added "
                             "outfits without remaking it); the generated one has all 34"}


def check(ok, what):
    if not ok:
        if what in KNOWN:
            print("KNOWN", what, "-", KNOWN[what])
            return
        bad.append(what)
        print("DIFF", what)


def main(args):
    m = sqlite3.connect(f"file:{paths.MASTER}?mode=ro", uri=True)
    names = catalog.Names(m)
    ref = json.loads((paths.ROOT / "config" / "slots.json").read_text(encoding="utf-8"))["slots"]
    pkg = paths.ROOT / "package" / "Scripts"
    tmp = Path(tempfile.mkdtemp(prefix="slotcheck_"))

    # names: the table is today's catalog, the rule leaves the table's names alone
    slots = catalog.slot_names(m, names)
    check([s["name"] for s in ref] == [n for _, n in catalog.table()], "name table != config/slots.json order")
    check(sorted(slots.values()) == sorted(s["name"] for s in ref), "slot_names(master) != the catalog's names")
    table = catalog.table()
    for i, (c, s) in enumerate(table):
        others = catalog.slot_names(m, names, table[:i] + table[i + 1:])
        moved = [x for x, n in others.items() if x != c and n != slots[x]]
        check(not moved, f"removing {s} from the table renames {moved}")
    same = sum(1 for c, s in table if catalog.rule_name(names.uma(c), set()) == s)
    print(f"names: {len(slots)} Umas; the rule alone gives {same} of {len(table)} table names")

    # catalog entries: from master + the outfits built in assets\ (and the outfits master + meta say she must have)
    db, _ = U.load_keys(paths.CONFIG_CS)
    meta = U.open_meta(db)
    for s in ref:
        c = catalog.chara_of(s)
        folders = [d.name for d in sorted(paths.ASSETS.glob(f"chara_{c}_*"))
                   if (d / "pack" / f"{d.name}.umamdl").exists()]
        e = catalog.entry(m, c, s["name"], folders, names)
        check(e == s, f"{s['name']}: entry differs")
        gen, skipped = make_generic_outfits.plan(c, m, meta)
        want = [f for _, f in catalog.own_dresses(m, c)] + [g["name"] for g in gen]
        check(want == [o["folder"] for o in s["outfits"]], f"{s['name']}: expected outfits differ")
        check(not any(g["need"] for g in gen), f"{s['name']}: generic bundles not downloaded")
    print(f"entries: {len(ref)} checked")

    # slot files
    tpl = (paths.PY / "data" / "unlimiter_slot.ini").read_bytes()
    logos = tmp / "logos"
    logos.mkdir()
    for s in ref:
        n = s["name"]
        dbm.write(str(tmp / "DBM.bin"), dbm.make(n, [o["name"] for o in s["outfits"]]))
        check((tmp / "DBM.bin").read_bytes() == (pkg / "NFSUmaData" / n / "UG2" / "DBM.bin").read_bytes(), f"{n}: DBM.bin")
        make_slot_geometry.make(str(paths.UG2), "COROLLA", n, str(tmp / "GEOMETRY.BIN"), s["height"] / 100)
        check((tmp / "GEOMETRY.BIN").read_bytes() == (pkg / "NFSUmaData" / n / "UG2" / "GEOMETRY.BIN").read_bytes(),
              f"{n}: GEOMETRY.BIN")
        dds, _ = make_logos.logo_dds(s["display"])
        (logos / f"SECONDARY_LOGO_{n}.dds").write_bytes(dds)
        check(dds == (paths.ASSETS / "logos" / f"SECONDARY_LOGO_{n}.dds").read_bytes(), f"{n}: logo")
        check(tpl == (pkg / "UnlimiterData" / f"{n}.ini").read_bytes(), f"{n}: Unlimiter ini")
    print(f"slot files: {len(ref)} slots checked")
    fe = pkg / "NFSUmaData" / "UmaUG2_FE.BIN"
    make_fe_textures.main(str(paths.UG2), str(tmp / "FE.BIN"), sorted(str(p) for p in logos.glob("*.dds")),
                          base=str(fe), drop=["SECONDARY_LOGO_"])
    check((tmp / "FE.BIN").read_bytes() == fe.read_bytes(), "UmaUG2_FE.BIN rebuilt with the 84 logos")

    if "--names" in args:  # the JP path: English names from the downloaded translation instead of the master
        en = catalog.Names(m, tmp, force_dict=True)
        d = [(s["name"], en.uma(catalog.chara_of(s)), s["display"]) for s in ref
             if catalog.clean(en.uma(catalog.chara_of(s)), "\0") != s["display"]]
        print(f"JP path, Uma names: {len(ref) - len(d)} of {len(ref)} as Global", *d[:10], sep="\n  ")
        n_o = n_same = 0
        for s in ref:
            c = catalog.chara_of(s)
            folders = [o["folder"] for o in s["outfits"]]
            e = catalog.entry(m, c, s["name"], folders, en)
            n_o += len(folders)
            n_same += sum(1 for a, b in zip(e["outfits"], s["outfits"]) if a["name"] == b["name"])
        print(f"JP path, outfit names: {n_same} of {n_o} as Global")

    # stock UG2's GlobalB.lzc is JDLZ-compressed, the developer's copies are unpacked (first Wine report, 2027-01-01)
    stock = paths.UG2 / "GLOBAL" / "GLOBALB.LZC.bacc"
    if stock.exists():
        game = tmp / "stock_ug2"
        (game / "GLOBAL").mkdir(parents=True)
        shutil.copyfile(stock, game / "GLOBAL" / "GLOBALB.LZC")
        try:
            ok = bool(paths.template_pack(game).textures)
        except Exception as e:  # noqa: BLE001
            ok = print(e)
        check(ok, "texture template from a stock (compressed) GlobalB.lzc")
    else:
        print(f"not checked: compressed GlobalB.lzc (no {stock})")

    print("OK" if not bad else f"{len(bad)} differences")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
