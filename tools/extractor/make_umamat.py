"""Per-material specular of packed outfits: <pack>/<outfit>.umamat, one line per material of the model,
"name r g b power" = Uma's _SpecularColor and _SpecularPower (read from the outfit's material bundles; session 15:
UmaNFS used one fixed, far too strong highlight for every Uma). The ASI reads it next to the .umamdl (optional).

python make_umamat.py <assets dir> [outfit ...]   (no outfits: every assets\\<outfit>\\pack\\<outfit>.umamdl)
"""
import os, struct, sys
import UnityPy


def model_materials(path):
    """material names of a .umamdl (docs/FORMAT.md)"""
    with open(path, "rb") as f:
        d = f.read()
    assert d[:4] == b"UMDL", path
    ver, nb = struct.unpack_from("<II", d, 4)
    at = 12 + nb * (64 + 4 + 64 + 12 + 16 + 12)
    nm = struct.unpack_from("<I", d, at)[0]
    at += 4
    names = []
    for _ in range(nm):
        names.append(d[at:at + 64].split(b"\0")[0].decode("latin-1"))
        at += 64 + 64 + 16 + 4 + (3 * 64 if ver >= 2 else 0)
    return names


def unity_specs(bundles):
    """material name -> (r, g, b, power) from every material bundle of the outfit"""
    out = {}
    for f in os.listdir(bundles):
        if "materials" not in f:
            continue
        env = UnityPy.load(os.path.join(bundles, f))
        for o in env.objects:
            if o.type.name != "Material":
                continue
            t = o.read_typetree()
            p = t["m_SavedProperties"]
            cols = dict(p["m_Colors"]); flts = dict(p["m_Floats"])
            if "_SpecularColor" not in cols:
                continue
            c = cols["_SpecularColor"]
            out[t["m_Name"]] = (c["r"], c["g"], c["b"], flts.get("_SpecularPower", 0.15))
    return out


def make(assets, outfit):
    pack = os.path.join(assets, outfit, "pack")
    mdl = os.path.join(pack, outfit + ".umamdl")
    bundles = os.path.join(assets, outfit, "bundles")
    if not (os.path.isfile(mdl) and os.path.isdir(bundles)):
        return None
    names = model_materials(mdl)
    specs = unity_specs(bundles)
    lines = []
    for n in names:
        s = specs.get(n)
        if s is None:  # made-up material names (generic outfits): the Unity material it was cut from, if one prefixes it
            s = next((v for k, v in specs.items() if n.startswith(k)), None)
        if s is not None:
            lines.append("%s %.4f %.4f %.4f %.4f" % ((n,) + tuple(s)))
    with open(os.path.join(pack, outfit + ".umamat"), "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    return len(lines), len(names)


def main():
    assets = sys.argv[1]
    outfits = sys.argv[2:] or sorted(o for o in os.listdir(assets) if os.path.isdir(os.path.join(assets, o, "pack")))
    done = 0
    for o in outfits:
        r = make(assets, o)
        if r is None:
            continue
        done += 1
        if r[0] < r[1]:
            print("%s: %d of %d materials" % (o, r[0], r[1]))
    print(done, "outfits")


if __name__ == "__main__":
    main()
