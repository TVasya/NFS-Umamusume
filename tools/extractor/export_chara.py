"""Export decrypted Uma character bundles (body, head, tail) to a neutral JSON + PNG set for Blender / our ASI.
python export_chara.py <bundles dir> <out dir>
Unity space is kept as-is (left-handed, Y up); the Blender importer converts."""
import json, math, sys
from pathlib import Path
import UnityPy
from UnityPy.helpers.MeshHelper import MeshHandler


def mat4(m):
    return [[m.e00, m.e01, m.e02, m.e03], [m.e10, m.e11, m.e12, m.e13],
            [m.e20, m.e21, m.e22, m.e23], [m.e30, m.e31, m.e32, m.e33]]


def maya_euler_quat(e):
    """Gallop.Math.FromMayaEuler: qZ * qY * qX, degrees, Unity quaternion (x, y, z, w)."""
    def axis(i, deg):
        h = math.radians(deg) / 2
        q = [0.0, 0.0, 0.0, math.cos(h)]
        q[i] = math.sin(h)
        return q

    def mul(a, b):
        ax, ay, az, aw = a; bx, by, bz, bw = b
        return [aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
                aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz]
    return mul(mul(axis(2, e["z"]), axis(1, e["y"])), axis(0, e["x"]))


def apply_base_face(env, transforms):
    """Uma's face mesh stacks every eye/eyelid/mouth variant; the facial targets move the unused ones away.
    Morph 0 of each group (eye, eyebrow, mouth from *_facial_target, ears from *_ear_target) is the base face and
    is written as the absolute local pose of those bones (UmaViewer FaceDrivenKeyTarget.FacialResetAll)."""
    targets = {}
    for o in env.objects:
        if o.type.name == "MonoBehaviour":
            try:
                t = o.read_typetree()
            except Exception:
                continue
            if t.get("m_Name", "").endswith(("_facial_target", "_ear_target")):
                targets[t["m_Name"]] = t
    groups = []
    for name, t in targets.items():
        for key in ("_eyeTarget", "_eyebrowTarget", "_mouthTarget", "_targetFaces"):
            if t.get(key):
                groups += t[key][0]["_faceGroupInfo"]  # morph 0, both sides
    n = 0
    for g in groups:
        for trs in g["_trsArray"]:
            tr = transforms.get(trs["_path"])
            if not tr:
                continue
            p, s = trs["_position"], trs["_scale"]
            tr["pos"] = [p["x"], p["y"], p["z"]]
            tr["scale"] = [s["x"], s["y"], s["z"]]
            tr["rot"] = maya_euler_quat(trs["_rotation"])
            n += 1
    print("base face:", len(targets), "targets,", n, "bones posed")


# Generic (shared) outfit bodies have no textures in their material: the game picks them by the Uma's skin / bust.
# body_tex = texture name prefixes (first match wins per slot), e.g. tex_bdy0002_00_00_1_2,tex_bdy0002_00_00_0_2;
# "<material name suffix>=<prefix>[+<prefix>]" items give one material (any, not only the body) its own: trackwear
# _0=..._waku0, _2=..._zekken0_0; the shared tail mtl_tail0001_00=tex_tail0001_00_<chara id>+tex_tail0001_00_0000.
TEX_SUFFIX = {"_diff": "_MainTex", "_shad_c": "_ToonMap", "_base": "_TripleMaskMap", "_ctrl": "_OptionMaskMap"}


def generic_body_tex(env, prefixes):
    found = {}
    texs = {o.peek_name(): o for o in env.objects if o.type.name == "Texture2D"}
    for pre in prefixes:
        for n, o in sorted(texs.items()):
            for suf, slot in TEX_SUFFIX.items():
                if slot not in found and n.startswith(pre) and n.endswith(suf) and n[len(pre):-len(suf)] in ("", "_00"):
                    found[slot] = o
    return found


def main(src, out, body_tex=""):
    out = Path(out); (out / "tex").mkdir(parents=True, exist_ok=True)
    env = UnityPy.load(str(src))
    transforms, meshes, saved_tex = {}, [], {}
    items = [p for p in body_tex.split(",") if p]
    gen_tex = generic_body_tex(env, [p for p in items if "=" not in p]) if items else {}
    mat_tex = {k: generic_body_tex(env, v.split("+")) for k, v in (p.split("=", 1) for p in items if "=" in p)}

    for o in env.objects:
        if o.type.name != "Transform":
            continue
        t = o.read()
        name = t.m_GameObject.read().m_Name
        parent = t.m_Father.read().m_GameObject.read().m_Name if t.m_Father.path_id else None
        p, q, s = t.m_LocalPosition, t.m_LocalRotation, t.m_LocalScale
        transforms.setdefault(name, {"parent": parent, "pos": [p.x, p.y, p.z],
                                     "rot": [q.x, q.y, q.z, q.w], "scale": [s.x, s.y, s.z]})

    apply_base_face(env, transforms)

    for o in env.objects:
        if o.type.name != "SkinnedMeshRenderer":
            continue
        r = o.read()
        m = r.m_Mesh.read()
        h = MeshHandler(m); h.process()
        bones = [b.read().m_GameObject.read().m_Name for b in r.m_Bones]
        subs, start = [], 0
        tris = h.get_triangles()
        mats = []
        for mp in r.m_Materials:
            mt = mp.read()
            tex, st = {}, {}
            for k, v in mt.m_SavedProperties.m_TexEnvs:
                if v.m_Texture.path_id and k in ("_MainTex", "_ToonMap", "_TripleMaskMap", "_OptionMaskMap",
                                                       "_High0Tex", "_High1Tex"):
                    t = v.m_Texture.read()
                    fn = t.m_Name + ".png"
                    if fn not in saved_tex:
                        t.image.save(out / "tex" / fn); saved_tex[fn] = 1
                    tex[k] = fn
                    st[k] = [v.m_Scale.x, v.m_Scale.y, v.m_Offset.x, v.m_Offset.y]
            own = [v for k, v in mat_tex.items() if mt.m_Name.endswith(k)]
            if not tex and (own or (gen_tex and mt.m_Name.startswith("mtl_bdy"))):
                for k, o in (own[0] if own else gen_tex).items():
                    t = o.read(); fn = t.m_Name + ".png"
                    if fn not in saved_tex:
                        t.image.save(out / "tex" / fn); saved_tex[fn] = 1
                    tex[k] = fn; st[k] = [1, 1, 0, 0]
            mats.append({"name": mt.m_Name, "tex": tex, "st": st})
        meshes.append({
            "name": m.m_Name, "go": r.m_GameObject.read().m_Name,
            "verts": [list(v) for v in h.m_Vertices],
            "normals": [list(v) for v in h.m_Normals] if h.m_Normals else None,
            "uv": [list(v) for v in h.m_UV0] if h.m_UV0 else None,
            "colors": [list(v) for v in h.m_Colors] if h.m_Colors else None,  # r = outline width mask
            "subs": [[list(t) for t in sub] for sub in tris],
            "bone_idx": [list(v) for v in h.m_BoneIndices] if h.m_BoneIndices else None,
            "bone_w": [list(v) for v in h.m_BoneWeights] if h.m_BoneWeights else None,
            "bones": bones,
            "bindposes": [mat4(b) for b in m.m_BindPose],
            "materials": mats,
        })
        print(m.m_Name, len(h.m_Vertices), "verts", len(bones), "bones", [x["name"] for x in mats])

    (out / "chara.json").write_text(json.dumps({"transforms": transforms, "meshes": meshes}))
    print(len(transforms), "transforms,", len(saved_tex), "textures ->", out)


if __name__ == "__main__":
    main(*sys.argv[1:4])
