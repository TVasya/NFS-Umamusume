"""export_face.py - an outfit's face morphs (eyes, eyebrows, mouth: blink, gaze, expressions) as pack\\<outfit>.umaface, for every built outfit of an Uma.

  python export_face.py <chara id>

Source: the head prefab's Gallop.FaceDrivenKeyTarget (facial_target, typetree in the bundle): _eyeTarget[id]
._faceGroupInfo[side]._trsArray[] = {_path (bone name), _position, _rotation (Maya euler, degrees), _scale}.
id 0 = Base (absolute local pose of the bones), 2 = CloseA (blink), 20 = XRange, 21 = YRange (gaze); side 0 = R,
1 = L (UmaViewer FaceDrivenKeyTarget.cs, re/uma/FACE.md). Values stay in Unity space; UmaNFS core mirrors them.
Also head_center_offset_y (eye height over the head bone, gaze origin) from the head's AssetHolder.

.umaface v2 (little endian): "UFC2", float eyeHeight, uint32 groups; per group: uint8 part (0 eye, 1 eyebrow,
2 mouth), uint8 id, uint8 side, uint32 n, n x (uint8 name length, name, float pos[3], float rot[3], float scale[3]).
Every id of _eyeTarget / _eyebrowTarget / _mouthTarget (ids = Gallop FacialEyeId / FacialEyebrowId / FacialMouthId,
names in TAGS below, used by make_idles.py for face_type_data presets)."""
import struct
import sys
from pathlib import Path

import UnityPy

import paths

ROOT = Path(__file__).resolve().parents[2]
PARTS = ("_eyeTarget", "_eyebrowTarget", "_mouthTarget")
TAGS = {  # Gallop.LiveTimelineDefine Facial*Id (UmaViewer LiveTimelineDefine.cs), index = id
    0: "Base HalfA CloseA HalfB HalfC WaraiA WaraiB WaraiC WaraiD IkariA KanasiA DereA OdorokiA OdorokiB OdorokiC JitoA "
       "KusyoA UreiA RunA DrivenA XRange YRange EyeHideA SeriousA PupilA PupilB PupilC EyelidHideA EyelidHideB".split(),
    1: "Base WaraiA WaraiB WaraiC WaraiD IkariA KanasiA DoyaA DereA OdorokiA OdorokiB JitoA KomariA KusyoA UreiA RunA "
       "RunB SeriousA SeriousB ShiwaA ShiwaB Offset_U Offset_D Offset_L Offset_R".split(),
    2: "Base Normal CheekA_L CheekA_R WaraiA WaraiB WaraiC WaraiD WaraiE IkariA IkariB KanasiA DoyaA DereA OdorokiA "
       "OdorokiB JitoA KomariA KusyoA_L KusyoA_R KusyoB_L KusyoB_R UreiA TalkA_A_S TalkA_A_L TalkA_I_S TalkA_I_L "
       "TalkA_U_S TalkA_U_L TalkA_E_S TalkA_E_L TalkA_O_S TalkA_O_L TalkB_A_S TalkB_A_L TalkB_I_S TalkB_I_L TalkB_E_S "
       "TalkB_E_L RunA RunB DrivenA ToothHide TalkC_I TanA TanB TanC_L TanD_L TanC_R TanD_R Offset_U Offset_D Offset_L "
       "Offset_R Scale_U Scale_D LowAngle".split(),
}


def head_bundle(outfit):
    found = sorted(outfit.glob("bundles/3d__chara__head__chr*__pfb_chr*.unity3d"))
    return found[0] if found else None


def read_face(bundle):
    env = UnityPy.load(str(bundle))
    target, eye_height = None, 0.0  # target = [eye, eyebrow, mouth] morph lists
    for o in env.objects:
        if o.type.name != "MonoBehaviour":
            continue
        t = o.read_typetree()
        if "_eyeTarget" in t:
            target = [t.get(k) or [] for k in PARTS]
        elif "_assetTableValue" in t:
            for kv in t["_assetTableValue"].get("list", []):
                if kv["Key"] == "head_center_offset_y":
                    eye_height = float(kv["Value"])
    return target, eye_height


def write(path, target, eye_height):
    out = bytearray(b"UFC2") + struct.pack("<f", eye_height)
    groups = []
    for part, morphs in enumerate(target):
        for i, m in enumerate(morphs):
            for side, info in enumerate(m["_faceGroupInfo"][:2]):
                groups.append((part, i, side, info["_trsArray"]))
    out += struct.pack("<I", len(groups))
    v = lambda d: (d["x"], d["y"], d["z"])
    for part, i, side, trs in groups:
        out += struct.pack("<BBBI", part, i, side, len(trs))
        for e in trs:
            name = e["_path"].split("/")[-1].encode()
            out += struct.pack("<B", len(name)) + name
            out += struct.pack("<9f", *v(e["_position"]), *v(e["_rotation"]), *v(e["_scale"]))
    Path(path).write_bytes(bytes(out))
    return len(groups)


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    chara = int(sys.argv[1])
    for d in sorted(paths.ASSETS.glob(f"chara_{chara}_*")):
        pack = d / "pack" / f"{d.name}.umamdl"
        if not pack.exists():
            continue
        b = head_bundle(d)
        if not b:
            print(f"{d.name}: no head bundle")
            continue
        target, h = read_face(b)
        if not target:
            print(f"{d.name}: no facial_target in {b.name}")
            continue
        n = write(d / "pack" / f"{d.name}.umaface", target, h)
        print(f"{d.name}: {n} morph groups, eye height {h:.3f} ({b.name})")


if __name__ == "__main__":
    main()
