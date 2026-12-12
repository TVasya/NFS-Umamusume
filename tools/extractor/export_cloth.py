"""An outfit's spring-bone setup (Uma CySpring: hair, ears, tail, skirt, ribbons ...) as <pack>/<name>.umaspring for the
ASI's solver (UmaNFS/core/uma_spring.*, math in re/uma/CYSPRING.md section 8).

Sources: the CySpringDataContainer of the cloth prefabs (re/uma/CYSPRING.md 2): body  <body>/clothes/pfb_<body>_clothNN,
bust <body>/clothes/pfb_<body>_bust[N]_clothNN, head <head>/clothes/pfb_<head>_clothNN, tail <tail>/clothes/pfb_<tail>_clothNN.
NN: 01 (Race category) when present, else 00. Positions are in our model space (Unity X mirrored, as pack_uma).
Bones the model pack lacks (chain tips, collider targets) are folded into their nearest packed ancestor (rest pose).

Text file:  umaspring 2
            coll <i> <bone> <type 0 sphere|2 capsule|3 plane> <inner> <radius> <distance> a.xyz b.xyz normal.xyz
            wind <part 0 head|1 body|2 tail> <vertical on> <horizontal on> <center angle slow> <fast>
                 <v cycle slow> <h cycle slow> <v width slow> <h width slow> <v cycle fast> <h cycle fast> <v width fast> <h width fast>
            chain <nodes> <moveSpringApplyRate> <part>
            node <bone> tip.xyz <stiffness> <drag> <gravity> <radius> <limit> minx miny maxx maxy
                 <v wind slow> <v wind fast> <h wind slow> <h wind fast> <n colls> <coll idx...>
            skirt <center> <knee L> <knee R> <ankle L> <ankle R> <knee radius> <ankle radius> <influence> <max influence>
            panel <root bone> <child bone> <check right leg> <check left leg>      (bones: pack index, -1 none)
Skirt leg push data: <body>/clothes/ast_<body>_skirtNN (SkirtParamDataAsset, same NN rule).
Usage: python export_cloth.py <outfit dir (assets\\chara_*)> <body asset dir> <head asset dir> <tail asset dir> [bust N]
  e.g. 3d/chara/body/bdy1001_00  3d/chara/head/chr1001_00  3d/chara/tail/tail0001_00"""
import json
import os, sys
from pathlib import Path
import numpy as np
import UnityPy
import paths
import uma_meta as U

CFG = paths.CONFIG_CS  # the run's keys (UMA_KEYS); was a fixed extractor\keys path, broke the release (session 40)


def quat_mat(x, y, z, w):
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def mirror(v):
    return [-v[0], v[1], v[2]]


def pick(meta, names):
    """First existing, downloaded asset of the candidates."""
    for n in names:
        r = meta.execute("select h from a where n=?", (n,)).fetchone()
        if r and (U.GAME / "dat" / r[0][:2] / r[0]).exists():
            return n
    return None


def containers(paths):
    """[(source path, CySpringDataContainer or SkirtParamDataAsset typetree)]"""
    out = []
    db, ab = U.load_keys(CFG)
    meta = U.open_meta(db)
    for p in paths:
        h, e = meta.execute("select h, e from a where n=?", (p,)).fetchone()
        env = UnityPy.load(U.read_bundle(ab, h, e))
        for o in env.objects:
            if o.type.name == "MonoBehaviour":
                t = o.read_typetree()
                if "springParam" in t or "_skirtBone" in t:
                    out.append((p, t))
    return out


def main(outfit, body, head, tail, bust=None):
    outfit = Path(outfit)
    name = outfit.name
    tr = json.loads((outfit / "export" / "chara.json").read_text())["transforms"]
    bones = json.loads((outfit / "pack" / f"{name}.umamdl.bones.json").read_text())

    db, _ = U.load_keys(CFG)
    meta = U.open_meta(db)

    def variant(stem):
        # UMA_CLOTH=00: the standing set first (offline comparison)
        order = ["cloth00", "cloth01"] if os.environ.get("UMA_CLOTH") == "00" else ["cloth01", "cloth00"]
        return pick(meta, [f"{stem}_{k}" for k in order])
    b = body.rstrip("/").rsplit("/", 1)[1]
    # part of each source: CySpring Head 0 (bust is extra Head data), Body 1, Tail 2
    srcs = [(variant(f"{body}/clothes/pfb_{b}"), 1),
            (variant(f"{body}/clothes/pfb_{b}_bust{bust}") if bust is not None else None, 0),
            (variant(f"{body}/clothes/pfb_{b}_bust"), 0),
            (variant(f"{head}/clothes/pfb_{head.rstrip('/').rsplit('/', 1)[1]}"), 0),
            (variant(f"{tail}/clothes/pfb_{tail.rstrip('/').rsplit('/', 1)[1]}"), 2)]
    part_of = {}
    for s, prt in srcs:
        if s: part_of.setdefault(s, prt)
    srcs = list(part_of)
    skirt_src = pick(meta, [f"{body}/clothes/ast_{b}_skirt01", f"{body}/clothes/ast_{b}_skirt00"])
    found = containers(srcs + ([skirt_src] if skirt_src else []))
    data = [(part_of[p], t) for p, t in found if "springParam" in t]
    # colliders per part, as the game / UmaViewer (CySpringController.LoadSpringParam): each part's chains see only
    # that part's colliders; Head uses the head container's first and the bust's only for names the head lacks.
    # (First version: one table by name, first wins: body came first, so hair got the body's same-named colliders.)
    head_first = sorted(((part_of[p], p, t) for p, t in found if "springParam" in t),
                        key=lambda x: (x[0], 0 if "/head/" in x[1] else 1))
    skirt = next((t for p, t in found if "_skirtBone" in t), None)

    # rest-pose local matrices, world, and the packed ancestor of any transform
    def local(n):
        t = tr[n]
        m = np.eye(4); m[:3, :3] = quat_mat(*t["rot"]) * np.array(t["scale"]); m[:3, 3] = t["pos"]
        return m
    world = {}

    def wm(n):
        if n not in world:
            p = tr[n]["parent"]
            world[n] = (wm(p) if p in tr else np.eye(4)) @ local(n)
        return world[n]

    def packed(n):
        """(packed bone, matrix from n's space into that bone's space) or (None, None)."""
        m = np.eye(4)
        while n in tr and n not in bones:
            m = local(n) @ m; n = tr[n]["parent"]
        return (n, m) if n in bones else (None, None)

    lines = ["umaspring 2"]
    colls = {}  # (part, name) -> index
    for prt, _, d in head_first:
        for c in d["collisionParam"]:
            if (prt, c["_collisionName"]) in colls:
                continue
            bone, m = packed(c["_targetObjectName"])
            if bone is None:
                continue
            a = m @ np.array([*map(c["_offset"].get, "xyz"), 1.0])
            b2 = m @ np.array([*map(c["_offset2"].get, "xyz"), 1.0])
            nrm = m[:3, :3] @ np.array([*map(c["_normal"].get, "xyz")])
            i = len(colls)
            colls[(prt, c["_collisionName"])] = i
            lines.append("coll %d %d %d %d %g %g %s %s %s" % (
                i, bones[bone], c["_type"], c["_isInner"], c["_radius"], c["_distance"],
                " ".join("%g" % v for v in mirror(a[:3])), " ".join("%g" % v for v in mirror(b2[:3])),
                " ".join("%g" % v for v in mirror(nrm))))

    winds = {}
    for prt, d in data:  # per part, the container that has wind on (bust containers have it off)
        if prt not in winds or (not winds[prt]["enableVerticalWind"] and not winds[prt]["enableHorizontalWind"]):
            winds[prt] = d
    for prt, d in sorted(winds.items()):
        lines.append("wind %d %d %d %g %g %g %g %g %g %g %g %g %g" % (
            prt, d["enableVerticalWind"], d["enableHorizontalWind"], d["centerWindAngleSlow"], d["centerWindAngleFast"],
            d["verticalCycleSlow"], d["horizontalCycleSlow"], d["verticalAngleWidthSlow"], d["horizontalAngleWidthSlow"],
            d["verticalCycleFast"], d["horizontalCycleFast"], d["verticalAngleWidthFast"], d["horizontalAngleWidthFast"]))

    seen = set()
    for prt, d in data:
        for root in d["springParam"]:
            if root["_boneName"] in seen or root["_boneName"] not in tr:
                continue
            seen.add(root["_boneName"])
            elems = {e["_boneName"]: e for e in root["_childElements"]}
            # walk the transform tree from the root keeping listed children (linear chain)
            chain, n = [root], root["_boneName"]
            while True:
                kids = [k for k, t in tr.items() if t["parent"] == n and k in elems]
                if not kids:
                    break
                n = kids[0]; chain.append(elems[n])
            nodes = []
            for i, e in enumerate(chain):
                bn = e["_boneName"]
                if i + 1 < len(chain):
                    tip = chain[i + 1]["_boneName"]
                elif root.get("_needSimulateEndBone", 1):
                    kids = [k for k, t in tr.items() if t["parent"] == bn]
                    if not kids:
                        break
                    tip = kids[0]
                else:
                    break
                if bn not in bones:
                    break
                tip_local = np.linalg.inv(wm(bn)) @ wm(tip)[:, 3]
                lim = e.get("_isLimit", 0)
                mn, mx = e["_limitAngleMin"], e["_limitAngleMax"]
                cl = [colls[(prt, c)] for c in e["_collisionNameList"] if (prt, c) in colls]
                # mirroring X: rotations about Y (and Z) change sign, so Y's min / max swap
                nodes.append("node %d %s %g %g %g %g %d %g %g %g %g %g %g %g %g %d%s" % (
                    bones[bn], " ".join("%g" % v for v in mirror(tip_local[:3])), e["_stiffnessForce"],
                    e["_dragForce"], e["_gravity"], e["_collisionRadius"], lim, mn["x"], mx["y"], mx["x"], mn["y"],
                    e["_verticalWindRateSlow"], e["_verticalWindRateFast"], e["_horizontalWindRateSlow"],
                    e["_horizontalWindRateFast"], len(cl), "".join(" %d" % c for c in cl)))
            if nodes:
                lines.append("chain %d %g %d" % (len(nodes), root.get("MoveSpringApplyRate", 1.0), prt))
                lines += nodes
    if skirt:
        def bi(n):
            return bones.get(n, -1) if n else -1
        lines.append("skirt %d %d %d %d %d %g %g %g %g" % (
            bi(skirt["_centerBoneName"]), bi(skirt["_kneeLBoneName"]), bi(skirt["_kneeRBoneName"]),
            bi(skirt["_ankleLBoneName"]), bi(skirt["_ankleRBoneName"]), skirt["_kneeColliderRadius"],
            skirt["_ankleColliderRadius"], skirt["_influenceAngle"], skirt["_influenceMaxAngle"]))
        for sb in skirt["_skirtBone"]:
            if bi(sb["_rootBoneName"]) >= 0 and bi(sb["_childBoneName"]) >= 0:
                lines.append("panel %d %d %d %d" % (bi(sb["_rootBoneName"]), bi(sb["_childBoneName"]),
                                                    sb["_isCheckRightLeg"], sb["_isCheckLeftLeg"]))
    out = outfit / "pack" / f"{name}.umaspring"
    out.write_text("\n".join(lines) + "\n")
    print(out, len(colls), "colliders,", sum(l.startswith("chain") for l in lines), "chains,", sum(l.startswith("panel") for l in lines), "skirt panels from",
          [s.rsplit("/", 1)[1] for s in srcs + ([skirt_src] if skirt_src else [])])


if __name__ == "__main__":
    main(*sys.argv[1:5], *(sys.argv[5:6] or [None]))
