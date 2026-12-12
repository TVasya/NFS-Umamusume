"""One own outfit of a character as its own NFSUmaData folder: dump -> export -> model pack -> cloth -> clips packed
for its bones. The Python twin of make_outfit.ps1 (session 36), run in one process with the other steps (steps.py).
The clips are the base clip JSONs (shared.py, <assets>\\chara_1001\\anim) packed again, because bone order differs
per outfit (they are matched to bones by name), plus the shared tail swish (tail.umaanim).
Usage: python make_outfit.py <chara> <outfit> [--head NN] [--tail tail0001_00]
Head = the head variant (dress_data.head_sub_id; differs from the body's for some dresses)."""
import sys

import paths
import shared
import steps


def skeleton(chara, outfit, head="", tail="tail0001_00"):
    """dump + export only: the outfit's export folder (chara.json = the skeleton other steps read, textures)."""
    head = head or outfit
    o = steps.ASSETS / f"chara_{chara}_{outfit}"
    # the shared tail's material has no textures: per Uma tex_<tail>_<chara>_diff/shad_c + shared tex_<tail>_0000_base/ctrl
    tt = f"3d/chara/tail/{tail}/textures/tex_{tail}"
    steps.run("dump_set.py", paths.CONFIG_CS, o / "bundles", f"3d/chara/body/bdy{chara}_{outfit}/pfb_bdy{chara}_{outfit}",
              f"3d/chara/head/chr{chara}_{head}/pfb_chr{chara}_{head}", f"3d/chara/tail/{tail}/pfb_{tail}",
              "3d/chara/common/textures/tex_chr_env000",
              f"{tt}_{chara}_diff", f"{tt}_{chara}_shad_c", f"{tt}_0000_base", f"{tt}_0000_ctrl")
    steps.run("export_chara.py", o / "bundles", o / "export", f"mtl_{tail}=tex_{tail}_{chara}+tex_{tail}_0000")


def main(chara, outfit, head="", tail="tail0001_00"):
    head = head or outfit
    name = f"chara_{chara}_{outfit}"
    o = steps.ASSETS / name
    skeleton(chara, outfit, head, tail)
    (o / "pack").mkdir(parents=True, exist_ok=True)
    model = o / "pack" / f"{name}.umamdl"
    part = steps.pack_model(o / "export" / "chara.json", model)
    # spring bones (hair, ears, tail, skirt) from the cloth prefabs
    steps.run("export_cloth.py", o, f"3d/chara/body/bdy{chara}_{outfit}", f"3d/chara/head/chr{chara}_{head}",
              f"3d/chara/tail/{tail}")
    # the base clips + tail every outfit carries (shared.py; was the glob of assets\chara_1001\pack)
    clips = shared.pack_base(o / "pack" / f"{name}.umamdl.bones.json", o / "pack")
    steps.finish_model(part, model)  # only now does the outfit count as built
    print(f"{name} ready: {clips} clips")


if __name__ == "__main__":
    a = sys.argv[1:]
    kw = {}
    for k in ("head", "tail"):
        if f"--{k}" in a:
            i = a.index(f"--{k}"); kw[k] = a[i + 1]; del a[i:i + 2]
    if len(a) != 2:
        raise SystemExit(__doc__)
    main(a[0], a[1], **kw)
