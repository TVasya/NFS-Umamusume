"""Apply an export_anim.py clip to an armature built by import_chara.py.
In Blender: exec(open(r"...import_anim.py").read()); import_anim(arm, r"...chara.json", r"...clip.json")
Works in Unity space (world matrices from the prefab hierarchy + clip tracks), converts with the same X mirror
as import_chara, and keys pose basis = restLocal^-1 @ animLocal per bone."""
import json
from pathlib import Path
import bpy
from mathutils import Matrix, Quaternion, Vector

_S = Matrix.Diagonal((-1, 1, 1, 1))


def _trs(p, q, s):
    return Matrix.Translation(p) @ Quaternion((q[3], q[0], q[1], q[2])).normalized().to_matrix().to_4x4() \
        @ Matrix.Diagonal((*s, 1))


def import_anim(arm, chara_json, clip_json, frame_start=1):
    tr = json.loads(Path(chara_json).read_text())["transforms"]
    clip = json.loads(Path(clip_json).read_text())
    tracks, nf = clip["tracks"], clip["frames"]
    bones = arm.data.bones
    act = bpy.data.actions.new(clip["name"])
    arm.animation_data_create(); arm.animation_data.action = act
    for pb in arm.pose.bones:
        pb.rotation_mode = "QUATERNION"

    for f in range(nf):
        world = {}

        def wm(n):
            if n in world:
                return world[n]
            t, k = tr[n], tracks.get(n, {})
            loc = _trs(k["pos"][f] if "pos" in k else t["pos"],
                       k["rot"][f] if "rot" in k else t["rot"],
                       k["scale"][f] if "scale" in k else t["scale"])
            world[n] = (wm(t["parent"]) @ loc) if t["parent"] in tr else loc
            return world[n]

        for pb in arm.pose.bones:
            n = pb.name
            if n not in tr:
                continue
            anim_w = _S @ wm(n) @ _S
            if pb.parent:
                anim_local = (_S @ wm(pb.parent.name) @ _S).inverted() @ anim_w
                rest_local = pb.parent.bone.matrix_local.inverted() @ pb.bone.matrix_local
            else:
                anim_local, rest_local = anim_w, pb.bone.matrix_local
            basis = rest_local.inverted() @ anim_local
            loc, rot, sca = basis.decompose()
            pb.location, pb.rotation_quaternion, pb.scale = loc, rot, sca
            for path in ("location", "rotation_quaternion", "scale"):
                pb.keyframe_insert(path, frame=frame_start + f)

    sc = bpy.context.scene
    sc.render.fps = int(clip["rate"]); sc.frame_start = frame_start; sc.frame_end = frame_start + nf - 1
    return act
