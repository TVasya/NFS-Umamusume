"""Native subtitles (session 13, Vasya: keep the current look): UMA_HUD.fng, our own in-game FEng package, built from
the stock Chyron_IG.fng (the EA TRAX song popup, GLOBAL/InGameCommon.lzc) for its font request (ConduitMdITC_TT21i)
and object records. The look is the self-drawn one (render/Subtitles.cpp): see-through black box with rounded corners
and a pale lime frame, speaker in lime, text white.

Objects (all top level, UmaNFS places and sizes them at runtime, so the numbers here are only first-frame defaults):
  UMA_SUB_BOX_0..8   the box as 9 slices of one texture UMA_SUBBOX (corners / edges / centre by UV)
  UMA_SUB_NAME       speaker (lime)
  UMA_SUB_LINE_0..3  text lines (white); UmaNFS wraps the text itself (FEngFont::GetLineWidth 0x50BCE0)
Texts are left-aligned (Formatting 0) at their position, Y = top.
All start invisible (alpha 0); UmaNFS sets colours with alpha each frame (fade).

usage:
  python <Ug2Online>/tools/fng_extract.py <game>/GLOBAL/InGameCommon.lzc <dir>
  <Ug2Online>/_build/fengcli/FEngCli.exe decompile -i <dir>/Chyron_IG.fng -o chyron.json
  python tools/hud/make_subtitle_fng.py chyron.json        (writes assets/hud/subtitles/UMA_SUBBOX.dds + UMA_HUD.json,
                                                             compiles package/Scripts/NFSUmaData/fng/UMA_HUD.fng)
  python tools/extractor/make_fe_textures.py <game> package/Scripts/NFSUmaData/UmaUG2_FE.BIN --base \
         package/Scripts/NFSUmaData/UmaUG2_FE.BIN assets/hud/subtitles"""
import copy, json, subprocess, sys
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
OUT_TEX = ROOT / "assets" / "hud" / "subtitles"
OUT_FNG = ROOT / "package" / "Scripts" / "NFSUmaData" / "fng" / "UMA_HUD.fng"
FENGCLI = r"L:\IDAAI\Ug2Online\_build\fengcli\FEngCli.exe"

TEX, R = 64, 24                           # texture size, corner slice size (px)
MARGIN, LINE_IN, SIGMA = 4, 2.0, 1.9      # box edge inset, frame line centre inside the edge, line softness (px)
BACK_A = 190                              # backing alpha (see-through)
FRAME_RGB = (197, 218, 165)               # as Subtitles.cpp kFrame
SPLIT = R / TEX                           # UV of the corner / edge split (the slices' UVs, mirrored by UmaNFS too)


def fe_hash(s):
    h = 0xFFFFFFFF
    for c in s.upper():
        h = (h * 33 + ord(c)) & 0xFFFFFFFF
    return h


def box_texture():
    ss = 4
    n = TEX * ss
    y, x = np.mgrid[0:n, 0:n] + 0.5
    r = R * ss
    # distance outside the rounded rectangle's inner rectangle (corners round, edges straight)
    cx = np.clip(x, r, n - r)
    cy = np.clip(y, r, n - r)
    d = np.hypot(x - cx, y - cy)          # 0 inside the inner rect, grows towards the corners
    # the frame as the EA TRAX popup draws its own (Vasya 2026-11-14, measured on his screenshot): one bright line
    # fading out over ~2 screen px each side, a little glow outside the box too. The box edge is inset by MARGIN so
    # the outer glow fits in the texture; 1 texture px is ~0.67 screen px at 1080p.
    sd = d - (r - MARGIN * ss)            # signed distance to the box edge (< 0 inside)
    line = np.exp(-0.5 * ((sd + LINE_IN * ss) / (SIGMA * ss)) ** 2)
    back = np.clip(0.5 - sd, 0, 1) * (BACK_A / 255.0)   # backing, antialiased edge
    a = line + back * (1 - line)
    rgba = np.zeros((n, n, 4), np.float32)
    rgba[..., :3] = np.array(FRAME_RGB, np.float32) * (line / np.maximum(a, 1e-6))[..., None]
    rgba[..., 3] = a * 255
    img = Image.fromarray(np.clip(rgba, 0, 255).astype(np.uint8), "RGBA").resize((TEX, TEX), Image.LANCZOS)
    return np.asarray(img).copy()


def main(src):
    OUT_TEX.mkdir(parents=True, exist_ok=True)
    rgba = box_texture()
    Image.fromarray(rgba).save(OUT_TEX / "UMA_SUBBOX.png")
    (OUT_TEX / "UMA_SUBBOX.dds").write_bytes(codec.write_dds(codec.encode(rgba, codec.DXT5, mips=False)))

    j = json.load(open(src, encoding="utf-8"))
    by = {o.get("Name"): o for o in j["Objects"]}
    text_t, img_t = by["TRACKTITLE"], by["UI_CHYRONSHORT_MID"]
    ids = iter(range(800000, 10**7))
    guid = [max(o.get("Guid", 0) for o in j["Objects"]) + 1]
    font = next(r for r in j["ResourceRequests"] if r["Type"] == "Font")
    tex = dict(j["ResourceRequests"][0], **{"$id": "900", "ID": fe_hash("UMA_SUBBOX"), "Type": "Image",
                                            "Name": "UMA_SUBBOX.tga"})
    j["ResourceRequests"] = [font, tex]

    def fresh(o, name):
        o = copy.deepcopy(o)
        for k in ("MessageResponses", "Parent"):
            o.pop(k, None)
        # every object needs its INIT script (id 0x1744B3): FEPackageReader::ReadObjectChunk 0x555671 takes it as the
        # current script without a null check. Only its colour track, transparent, no chain.
        init = next(x for x in o["Scripts"] if x["Name"] == "INIT")
        init["Tracks"] = {"Color": init["Tracks"]["Color"]}
        init["Tracks"]["Color"]["BaseKey"]["Alpha"] = 255  # 0 here: the engine re-applies it each frame, never drawn
        init["Tracks"]["Color"]["DeltaKeys"] = []
        init.pop("ChainedId", None)
        init["Events"] = []
        o["Scripts"] = [init]

        def walk(v):
            if isinstance(v, dict):
                if "$id" in v:
                    v["$id"] = str(next(ids))
                for x in v.values():
                    walk(x)
            elif isinstance(v, list):
                for x in v:
                    walk(x)
        walk(o)
        o["Name"] = name
        o["NameHash"] = fe_hash(name)
        o["Guid"] = guid[0]; guid[0] += 1
        o["Data"]["Color"]["Alpha"] = 0
        o["Data"]["Rotation"].update(X=0.0, Y=0.0, Z=0.0, W=1.0)
        return o

    objs = []
    uv = [0.0, SPLIT, 1 - SPLIT, 1.0]
    for k in range(9):
        o = fresh(img_t, f"UMA_SUB_BOX_{k}")
        o["ResourceRequest"] = {"$ref": "900"}
        cx, cy = k % 3, k // 3
        o["Data"]["UpperLeft"].update(X=uv[cx], Y=uv[cy])
        o["Data"]["LowerRight"].update(X=uv[cx + 1], Y=uv[cy + 1])
        o["Data"]["Position"].update(X=0.0, Y=170.0, Z=10.0)
        o["Data"]["Size"].update(X=16.0, Y=16.0, Z=0.0)
        objs.append(o)

    def text(name, rgb, scale):
        o = fresh(text_t, name)
        o["ResourceRequest"] = {"$ref": font["$id"]}
        o["Value"] = o["Label"] = ""
        o["Hash"] = 0
        o["BufferLength"] = 256          # stock 64; a subtitle line is longer
        o["Formatting"] = 0                # left (session 10 note: 0 = left)
        o["Data"]["Color"].update(Red=rgb[0], Green=rgb[1], Blue=rgb[2])
        o["Data"]["Position"].update(X=0.0, Y=170.0, Z=5.0)  # in front of the box (smaller Z)
        o["Data"]["Size"].update(X=scale, Y=scale, Z=1.0)
        return o

    objs.append(text("UMA_SUB_NAME", (202, 244, 138), 0.6))
    for i in range(4):
        objs.append(text(f"UMA_SUB_LINE_{i}", (255, 255, 255), 0.7))

    j["Objects"] = objs
    j["Name"] = "UMA_HUD.fng"
    j["Filename"] = "UMA_HUD.fng"
    for k in ("MessageTargetLists", "MessageDefinitions", "MessageResponses"):
        j[k] = []
    js = OUT_TEX / "UMA_HUD.json"
    json.dump(j, open(js, "w", encoding="utf-8"), indent=1)
    OUT_FNG.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([FENGCLI, "compile", "-i", str(js), "-o", str(OUT_FNG)], check=True)
    print(f"{len(objs)} objects -> {OUT_FNG} ({OUT_FNG.stat().st_size} bytes)")


if __name__ == "__main__":
    main(sys.argv[1])
