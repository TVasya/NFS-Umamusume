"""Pack export_chara.py / export_anim.py JSON into our binary formats (docs/FORMAT.md).
python pack_uma.py model <chara.json> <out.umamdl>
python pack_uma.py anim  <chara.umamdl.bones.json> <clip.json> <out.umaanim>
The model step also writes <out>.bones.json (bone name -> index) for the anim step."""
import json, struct, sys
from pathlib import Path
import numpy as np
from steps import write_safe  # temp file + rename: a power cut never leaves a half-written pack (session 40)

S = np.diag([-1.0, 1, 1, 1])


def name64(s):
    b = s.encode("utf-8")[:63]
    return b + b"\0" * (64 - len(b))


def quat_mat(x, y, z, w):
    n = (x * x + y * y + z * z + w * w) ** 0.5 or 1
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def trs(p, q, s):
    m = np.eye(4)
    m[:3, :3] = quat_mat(*q) @ np.diag(s)
    m[:3, 3] = p
    return m


def mirror_pos(p): return [-p[0], p[1], p[2]]
def mirror_rot(q): return [q[0], -q[1], -q[2], q[3]]


def pack_model(chara, out):
    data = json.loads(Path(chara).read_text())
    tr, meshes = data["transforms"], data["meshes"]
    world = {}

    def wm(n):
        if n not in world:
            t = tr[n]
            loc = trs(t["pos"], t["rot"], t["scale"])
            world[n] = wm(t["parent"]) @ loc if t["parent"] in tr else loc
        return world[n]

    # bind worlds in body space (head/tail snapped via a shared bone, as tools/blender/import_chara.py)
    bind = {}
    meshes = sorted(meshes, key=lambda m: m["name"] != "M_Body")
    for m in meshes:
        T = np.eye(4)
        for b, bp in zip(m["bones"], m["bindposes"]):
            if b in bind:
                T = bind[b] @ np.array(bp); break
        m["_T"] = T
        for b, bp in zip(m["bones"], m["bindposes"]):
            bind.setdefault(b, T @ np.linalg.inv(np.array(bp)))

    keep = []
    for b in [b for m in meshes for b in m["bones"]]:
        chain, n = [], b
        while n in tr and n not in keep and n not in chain:
            chain.append(n); n = tr[n]["parent"]
        keep += chain[::-1]
    # parents before children
    order, placed = [], set()
    while len(order) < len(keep):
        for n in keep:
            if n not in placed and (tr[n]["parent"] not in keep or tr[n]["parent"] in placed):
                order.append(n); placed.add(n)
    index = {n: i for i, n in enumerate(order)}

    mats, mat_index = [], {}
    for m in meshes:
        for mi in m["materials"]:
            if mi["name"] not in mat_index:
                n = mi["name"]
                flags = 2 if "cheek" in n else 4 if n.endswith("_eye") else 8 if n.endswith("_face") else 0
                mat_index[mi["name"]] = len(mats)
                t = mi["tex"]
                if flags & 4:  # eye: the toon slots carry the two highlight textures (docs/FORMAT.md)
                    shad, base, ctrl = t.get("_High0Tex", ""), "", t.get("_High1Tex", "")
                else:
                    shad, base, ctrl = t.get("_ToonMap", ""), t.get("_TripleMaskMap", ""), t.get("_OptionMaskMap", "")
                mats.append((mi["name"], t.get("_MainTex", ""), mi.get("st", {}).get("_MainTex", [1, 1, 0, 0]), flags,
                             shad, base, ctrl))

    f = bytearray(b"UMDL" + struct.pack("<I", 3))
    f += struct.pack("<I", len(order))
    for n in order:
        t = tr[n]
        bw = S @ bind.get(n, wm(n)) @ S
        f += name64(n) + struct.pack("<i", index.get(t["parent"], -1))
        f += struct.pack("<16f", *bw.flatten())
        f += struct.pack("<3f4f3f", *mirror_pos(t["pos"]), *mirror_rot(t["rot"]), *t["scale"])
    f += struct.pack("<I", len(mats))
    for name, tex, st, flags, shad, base, ctrl in mats:
        f += name64(name) + name64(tex) + struct.pack("<4fI", *st, flags) + name64(shad) + name64(base) + name64(ctrl)
    f += struct.pack("<I", len(meshes))
    for m in meshes:
        T, R = m["_T"], m["_T"][:3, :3]
        nv = len(m["verts"])
        # Unity draws submesh i with material i and skips submeshes without one (trackwear: 4 submeshes, 3
        # materials; the 4th is a hidden full-body layer)
        subs = m["subs"][:len(m["materials"])] if m["materials"] else m["subs"]
        f += name64(m["name"]) + struct.pack("<II", nv, len(subs))
        for i in range(nv):
            p = T @ np.array([*m["verts"][i][:3], 1.0])
            nrm = R @ np.array(m["normals"][i][:3]) if m["normals"] else np.array([0, 1.0, 0])
            nrm /= (np.linalg.norm(nrm) or 1)
            uv = m["uv"][i][:2] if m["uv"] else [0, 0]
            bi = [index[m["bones"][j]] for j in m["bone_idx"][i]] if m["bone_idx"] else [0, 0, 0, 0]
            bwt = m["bone_w"][i] if m["bone_w"] else [1, 0, 0, 0]
            col = m["colors"][i] if m.get("colors") else [255, 255, 255, 255]
            col = [int(round(c * 255)) if isinstance(c, float) and c <= 1.0 else int(c) for c in col]
            # some meshes store fewer than 4 influences / colour channels (chara 1025): pad to 4
            bi = (list(bi) + [0, 0, 0, 0])[:4]
            bwt = (list(bwt) + [0.0, 0.0, 0.0, 0.0])[:4]
            col = (list(col) + [255, 255, 255, 255])[:4]
            f += struct.pack("<3f3f2f4H4f4B", -p[0], p[1], p[2], -nrm[0], nrm[1], nrm[2], uv[0], uv[1], *bi, *bwt,
                             *[max(0, min(255, c)) for c in col])
        big = nv > 65535
        for si, sub in enumerate(subs):
            idx = [i for t in sub for i in (t[0], t[2], t[1])]
            f += struct.pack("<II", mat_index[m["materials"][min(si, len(m["materials"]) - 1)]["name"]], len(idx))
            f += struct.pack(("<%dI" if big else "<%dH") % len(idx), *idx)
    write_safe(out, f)
    write_safe(str(out) + ".bones.json", json.dumps(index))
    print(out, len(order), "bones,", len(mats), "materials,", len(meshes), "meshes,", len(f), "bytes")


import step_cache  # noqa: E402  clip JSONs read once per process (each outfit packs the same clips; steps.py)
_clips = step_cache.clips


def _clip(path):
    p = Path(path).resolve()
    key = (str(p), p.stat().st_mtime_ns)
    if key not in _clips:
        _clips[key] = json.loads(p.read_text())
    return _clips[key]


def pack_anim(bones_json, clip_json, out):
    index = json.loads(Path(bones_json).read_text())
    clip = _clip(clip_json)
    nf = clip["frames"]
    tracks = [(index[b], k) for b, k in clip["tracks"].items() if b in index]
    # v2: tracks name their bones, so one file fits every outfit of an Uma (the runtime binds by name); still only
    # the bones this outfit has, so outfits with the same skeleton give the same bytes (deploy.ps1 shares those)
    names = {i: b for b, i in index.items()}
    f = bytearray(b"UANM" + struct.pack("<I", 2)) + name64(clip["name"])
    f += struct.pack("<fII", clip["rate"], nf, len(tracks))
    for bi, k in tracks:
        mask = (1 if "pos" in k else 0) | (2 if "rot" in k else 0) | (4 if "scale" in k else 0)
        f += name64(names[bi]) + struct.pack("<HH", mask, 0)
        for fr in range(nf):
            if mask & 1: f += struct.pack("<3f", *mirror_pos(k["pos"][fr]))
            if mask & 2: f += struct.pack("<4f", *mirror_rot(k["rot"][fr]))
            if mask & 4: f += struct.pack("<3f", *k["scale"][fr])
    write_safe(out, f)
    print(out, len(tracks), "tracks,", nf, "frames,", len(f), "bytes")


if __name__ == "__main__":
    if sys.argv[1] == "model":
        pack_model(sys.argv[2], sys.argv[3])
    else:
        pack_anim(sys.argv[2], sys.argv[3], sys.argv[4])
