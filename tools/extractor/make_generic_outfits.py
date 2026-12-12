"""Generic (shared) outfits of one Uma: uniforms, tracksuits, racewear, ... (dress_data chara_id = 0, body_type < 100)
as assets\\chara_<id>_g<dress id 3 digits>, the same layout as her own outfits (make_outfit.ps1).

A generic body comes in variants by the Uma's shape (UmaViewer UmaViewerBuilder.cs, read 2026-11-10):
  3d/chara/body/bdy<type>_<sub>/pfb_bdy<type>_<sub>_<setting 2>_<height>_<shape>_<bust>   (chara_data height/shape/bust)
and its material has no textures: the game picks them by skin / bust, e.g. tex_bdy0002_00_00_<skin>_<bust>_diff and
tex_bdy0002_00_00_0_<bust>_base. Head = her default head (chr<id>_00), tail = hers.
Prints an ini line for [CarSlots] SlotNOutfits and the names for dbm.py make.
Race bibs (trackwear) get a race number baked in (bake_zekken.py), --number N (1..18, default 1).
Usage: python make_generic_outfits.py <chara id> [--number N] [dress id ...]"""
import json, os, sqlite3, subprocess, sys, time
from pathlib import Path
import uma_meta as U
import shared
import steps
from bake_zekken import bake

ROOT = Path(__file__).resolve().parents[2]
PY = Path(__file__).resolve().parent
import paths  # noqa: E402
CFG = paths.CONFIG_CS
MASTER = U.GAME / "master" / "master.mdb"
SUFFIXES = ("_diff", "_shad_c", "_base", "_ctrl")
OUT = Path(os.environ.get("UMA_OUT") or paths.ASSETS)  # where outfits are built (tests: another folder)


def run(script, *args):
    return steps.run(script, *args)  # in this process (session 36: ~18 Python starts per outfit before)


def tex_prefixes(cid, setting, skin, bust, socks):
    """Candidate texture name prefixes, best first (skin-dependent diff/shad first, then the skin-less ones)."""
    out = []
    for c in (cid, cid[:5] + "00"):
        for st in dict.fromkeys((f"{setting:02d}", "00")):
            out += [f"tex_bdy{c}_{st}_{skin}_{bust}_0{socks}", f"tex_bdy{c}_{st}_{skin}_{bust}",
                    f"tex_bdy{c}_{st}_0_{bust}"]
    return list(dict.fromkeys(out))


# Bodies with more than one material: material name suffix -> its own texture prefix (default: the body's).
# Trackwear (0001), checked in Blender by submesh: _0 bloomers + shoes (waku, colour 0-7: 0 taken), _1 body (skin,
# shirt), _2 race bib (zekken shader; number not drawn).
EXTRA_MATERIALS = {"0001": {"_0": "tex_bdy{cid}_00_waku0", "_2": "tex_bdy{cid}_zekken0_0"}}


def pick_textures(names, prefixes):
    """Texture bundle names used per slot (same rule as export_chara.generic_body_tex)."""
    found = {}
    for pre in prefixes:
        for n in sorted(names):
            short = n.rsplit("/", 1)[-1]
            for suf in SUFFIXES:
                if suf not in found and short.startswith(pre) and short.endswith(suf) and short[len(pre):-len(suf)] in ("", "_00"):
                    found[suf] = n
    return found


def plan(chara, m, meta, only=()):
    """The generic outfits she can have, from the meta's bundle list (downloaded or not, so the list is the same on
    every fully downloaded PC; session 38): [{dress, title, name, cid, body, tex, prefixes, extra, extra_tex,
    need}], need = the bundles that must be downloaded; and the skipped ones as lines. Used by main() and by the
    player's extractor (catalog: which outfits she must get; download check)."""
    height, shape, bust, skin, socks = m.execute(
        "select height, shape, bust, skin, socks from chara_data where id=?", (chara,)).fetchone()
    names = dict(m.execute("select `index`, text from text_data where category=14"))
    have = {n: (U.GAME / "dat" / h[:2] / h).exists() for n, h in meta.execute(
        "select n, h from a where n like '3d/chara/body/bdy00%'")}
    rows = m.execute("select id, body_type, body_type_sub, body_setting from dress_data "
                     "where chara_id = 0 and body_type < 100 order by id").fetchall()
    out, skipped = [], []
    for dress, btype, sub, setting in rows:
        if only and str(dress) not in only:
            continue
        cid, title = f"{btype:04d}_{sub:02d}", names.get(dress, f"Dress {dress}")
        name = f"chara_{chara}_g{dress:03d}"
        folder = f"3d/chara/body/bdy{cid}/"
        tail_v = f"_{height}_{shape}_{bust}"
        bodies = sorted(n for n in have if n.startswith(folder + f"pfb_bdy{cid}_") and n.endswith(tail_v))
        exact = folder + f"pfb_bdy{cid}_{setting:02d}{tail_v}"
        body = exact if exact in have else (bodies[0] if bodies else None)
        note = ""
        if not body:
            # No body in her build (Ikuno Dictus, height 2 / shape 1: types 0007 / 0008 have only shapes 0 and 2 at
            # height 2, session 19). Nearest: same height and bust, the closest shape (Vasya: use the nearest body).
            near = [n for n in have if n.startswith(folder + f"pfb_bdy{cid}_") and n.endswith(f"_{bust}")
                    and n.rsplit("_", 3)[-3] == str(height)]
            near.sort(key=lambda n: (abs(int(n.rsplit("_", 3)[-2]) - shape), n))
            if near:
                body = near[0]
                note = f"note {name} {title}: no body {exact.rsplit('/', 1)[-1]}, nearest {body.rsplit('/', 1)[-1]}"
        if not body:
            skipped.append(f"skip {name} {title}: no body {exact.rsplit('/', 1)[-1]}")
            continue
        setting = int(body.rsplit("/", 1)[-1].split("_")[3])
        prefixes = tex_prefixes(cid, setting, skin, bust, socks)
        tex_names = [n for n in have if n.startswith(folder + "textures/")]
        tex = pick_textures(tex_names, prefixes)
        extra = {k: v.format(cid=cid) for k, v in EXTRA_MATERIALS.get(cid[:4], {}).items()}
        extra_tex = [n for v in extra.values() for n in pick_textures(tex_names, [v]).values()]
        if "_diff" not in tex:
            skipped.append(f"skip {name} {title}: no texture for {prefixes[:2]}")
            continue
        out.append(dict(dress=dress, title=title, name=name, cid=cid, folder=folder, body=body, tex=tex,
                        prefixes=prefixes, extra=extra, extra_tex=extra_tex, note=note,
                        need=[n for n in [body, *tex.values(), *extra_tex] if not have[n]]))
    return out, skipped


def main(chara, only, number=1):
    m = sqlite3.connect(MASTER)
    tail_id = m.execute("select tail_model_id from chara_data where id=?", (chara,)).fetchone()[0]
    bust = m.execute("select bust from chara_data where id=?", (chara,)).fetchone()[0]
    db, _ = U.load_keys(CFG)
    meta = U.open_meta(db)
    tail = f"tail{tail_id:04d}_00"
    outfits, skipped = plan(chara, m, meta, only)
    for line in skipped:
        print(line)
    made, failed = [], []
    for p in outfits:
        dress, title, name, cid, folder, body = p["dress"], p["title"], p["name"], p["cid"], p["folder"], p["body"]
        tex, prefixes, extra, extra_tex = p["tex"], p["prefixes"], p["extra"], p["extra_tex"]
        if p["note"]:
            print(p["note"])
        if p["need"]:
            print(f"skip {name} {title}: not downloaded {p['need'][0]}")
            continue
        o = OUT / name
        if (o / "pack" / f"{name}.umamdl").exists():
            print(f"have {name} {title}")
            made.append((title, name))
            continue
        t0 = time.time()
        try:
            run(PY / "dump_set.py", CFG, o / "bundles", body, f"3d/chara/head/chr{chara}_00/pfb_chr{chara}_00",
                f"3d/chara/tail/{tail}/pfb_{tail}", "3d/chara/common/textures/tex_chr_env000", *tex.values(), *extra_tex,
                *(f"3d/chara/tail/{tail}/textures/tex_{tail}_{t}" for t in (f"{chara}_diff", f"{chara}_shad_c", "0000_base", "0000_ctrl")))
            run(PY / "export_chara.py", o / "bundles", o / "export",
                ",".join(prefixes + [f"{k}={v}" for k, v in extra.items()] + [f"mtl_{tail}=tex_{tail}_{chara}+tex_{tail}_0000"]))
            bib = [p for p in (o / "export" / "tex").glob("tex_bdy*_zekken*_diff.png")]
            if bib:
                num = f"tex_bdy{cid}_num{number:02d}"
                run(PY / "dump_set.py", CFG, o / "num", f"{folder}textures/num/{num}")
                import UnityPy
                t = next(x.read() for x in UnityPy.load(str(o / "num")).objects if x.type.name == "Texture2D")
                t.image.save(o / "num" / f"{num}.png")
                for b in bib:
                    bake(b, o / "num" / f"{num}.png")
            (o / "pack").mkdir(parents=True, exist_ok=True)
            model = o / "pack" / f"{name}.umamdl"
            part = steps.pack_model(o / "export" / "chara.json", model)
            run(PY / "export_cloth.py", o, folder.rstrip("/"), f"3d/chara/head/chr{chara}_00", f"3d/chara/tail/{tail}", bust)
            clips = shared.pack_base(o / "pack" / f"{name}.umamdl.bones.json", o / "pack")  # base clips + tail
            (o / "generic.json").write_text(json.dumps({"dress": dress, "title": title, "body": body,
                                                         "textures": list(tex.values())}, indent=1))
            steps.finish_model(part, model)  # only now does the outfit count as built (steps.pack_model)
            print(f"ok   {name} {title} ({body.rsplit('/', 1)[-1]}, {clips} clips) {time.time() - t0:.0f} s")
            made.append((title, name))
        except (RuntimeError, MemoryError) as e:
            print(f"FAIL {name} {title}: {type(e).__name__}: {e}")
            failed.append(name)
    print("\nini:", "|".join(f"{t}:{n}" for t, n in made))
    print("names:", " ".join(f'"{t}"' for t, _ in made))
    if failed:  # the step must fail: it exited 0 before and was marked done with outfits missing (rc1, session 40)
        sys.exit(f"{len(failed)} generic outfits failed: {' '.join(failed)}")


if __name__ == "__main__":
    a = sys.argv[2:]
    n = 1
    if "--number" in a:
        i = a.index("--number"); n = int(a[i + 1]); del a[i:i + 2]
    main(int(sys.argv[1]), a, n)
