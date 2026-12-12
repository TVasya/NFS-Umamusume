"""Blender importer for tools/extractor/export_chara.py output (chara.json + tex/*.png).
In Blender: exec(open(r"...import_chara.py").read()); import_chara(r"...\\export")
Unity (left-handed, Y up, metres) -> Blender (right-handed, Z up): (x, y, z) -> (-x, -z, y)... done as
mirror X in Unity space, then the armature object is rotated +90 deg about X."""
import json, math
from pathlib import Path
import bpy
from mathutils import Matrix, Quaternion, Vector


def _u2b_vec(v):
    return Vector((-v[0], v[1], v[2]))


def _u2b_quat(q):
    return Quaternion((q[3], q[0], -q[1], -q[2]))


def _u2b_mat(m):
    # mirror X on both sides: S * M * S, S = diag(-1, 1, 1)
    M = Matrix(m)
    S = Matrix.Diagonal((-1, 1, 1, 1))
    return S @ M @ S


def _material(name, tex_dir, tex, st=None):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    fn = tex.get("_MainTex")
    if fn and (tex_dir / fn).exists():
        img = nt.nodes.new("ShaderNodeTexImage")
        img.image = bpy.data.images.load(str(tex_dir / fn), check_existing=True)
        nt.links.new(img.outputs["Color"], bsdf.inputs["Base Color"])
        sx, sy, ox, oy = (st or {}).get("_MainTex", (1, 1, 0, 0))
        if (sx, sy, ox, oy) != (1, 1, 0, 0):  # Unity _ST: uv * scale + offset (eye atlas = 4 variants, scale 0.25)
            uvn = nt.nodes.new("ShaderNodeUVMap"); uvn.uv_map = "UV0"
            mp = nt.nodes.new("ShaderNodeMapping"); mp.name = "MainTex_ST"
            mp.inputs["Scale"].default_value = (sx, sy, 1)
            mp.inputs["Location"].default_value = (ox, oy, 0)
            nt.links.new(uvn.outputs["UV"], mp.inputs["Vector"])
            nt.links.new(mp.outputs["Vector"], img.inputs["Vector"])
    return mat


def import_chara(folder, name="Uma"):
    folder = Path(folder)
    data = json.loads((folder / "chara.json").read_text())
    tr = data["transforms"]

    # world matrices of the prefab hierarchy (Unity space)
    world = {}

    def wm(n):
        if n in world:
            return world[n]
        t = tr[n]
        loc = Matrix.Translation(t["pos"]) @ Quaternion((t["rot"][3], *t["rot"][:3])).to_matrix().to_4x4() \
            @ Matrix.Diagonal((*t["scale"], 1))
        world[n] = (wm(t["parent"]) @ loc) if t["parent"] in tr else loc
        return world[n]

    # bind-pose world matrices (mesh space) win over the prefab pose where available
    # Head/tail meshes live in their own space; the game snaps them onto the body's bones. Per mesh,
    # T = bodyBoneWorld @ bindpose for a bone shared with what's already placed, applied to verts and new bones.
    bind, mesh_T = {}, []
    for m in sorted(data["meshes"], key=lambda m: m["name"] != "M_Body"):
        T = Matrix.Identity(4)
        for b, bp in zip(m["bones"], m["bindposes"]):
            if b in bind:
                T = bind[b] @ Matrix(bp)
                break
        m["_T"] = T
        for b, bp in zip(m["bones"], m["bindposes"]):
            bind.setdefault(b, T @ Matrix(bp).inverted())

    used = set(b for m in data["meshes"] for b in m["bones"])
    # keep every ancestor of a used bone so the hierarchy stays connected
    keep = set()
    for b in used:
        n = b
        while n in tr and n not in keep:
            keep.add(n); n = tr[n]["parent"]

    arm_data = bpy.data.armatures.new(name + "_ARM")
    arm = bpy.data.objects.new(name + "_ARM", arm_data)
    bpy.context.scene.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    eb = {}
    for n in keep:
        e = arm_data.edit_bones.new(n)
        M = _u2b_mat(bind.get(n, wm(n)))
        head = M.to_translation()
        e.head = head
        e.tail = head + M.to_3x3() @ Vector((0, 0.03, 0))
        e.matrix = M if M.to_3x3().determinant() > 0 else e.matrix
        e.length = 0.03
        eb[n] = e
    for n, e in eb.items():
        p = tr[n]["parent"]
        if p in eb:
            e.parent = eb[p]
    bpy.ops.object.mode_set(mode="OBJECT")

    tex_dir = folder / "tex"
    for m in data["meshes"]:
        me = bpy.data.meshes.new(m["name"])
        verts = [_u2b_vec(m["_T"] @ Vector(v[:3])) for v in m["verts"]]
        faces, mat_idx = [], []
        for si, sub in enumerate(m["subs"]):
            for t in sub:
                faces.append((t[0], t[2], t[1]))  # flip winding after mirroring
                mat_idx.append(si)
        me.from_pydata(verts, [], faces)
        for mi in m["materials"]:
            me.materials.append(_material(mi["name"], tex_dir, mi["tex"], mi.get("st")))
        me.polygons.foreach_set("material_index", mat_idx)
        if m["uv"]:
            uvl = me.uv_layers.new(name="UV0")
            for poly in me.polygons:
                for li in poly.loop_indices:
                    u, v = m["uv"][me.loops[li].vertex_index][:2]
                    uvl.data[li].uv = (u, v)
        me.update()
        if m["normals"]:
            R = m["_T"].to_3x3()
            nrm = [_u2b_vec((R @ Vector(n[:3])).normalized()) for n in m["normals"]]
            me.polygons.foreach_set("use_smooth", [True] * len(me.polygons))
            if hasattr(me, "use_auto_smooth"):  # Blender < 4.1 needs it for custom normals
                me.use_auto_smooth = True
            me.normals_split_custom_set_from_vertices(nrm)
        ob = bpy.data.objects.new(m["name"], me)
        bpy.context.scene.collection.objects.link(ob)
        ob.parent = arm
        groups = [ob.vertex_groups.new(name=b) for b in m["bones"]]
        if m["bone_idx"]:
            for vi, (bi, bw) in enumerate(zip(m["bone_idx"], m["bone_w"])):
                for i, w in zip(bi, bw):
                    if w > 0:
                        groups[i].add([vi], w, "ADD")
        mod = ob.modifiers.new("Armature", "ARMATURE")
        mod.object = arm

    arm.rotation_euler = (math.radians(90), 0, 0)
    return arm
