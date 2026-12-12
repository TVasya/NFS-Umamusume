"""shared.py - what every Uma's outfits share, built once per run before the Umas (session 37, the player's extractor).

  python shared.py [clips] [sounds] [fx]     (no names: all three)

clips   the base clips every outfit carries (run cycles, walk, stands, Special Week's idles the data ini names):
        BASE_CLIPS exported once (export_anim.py) to <assets>\\chara_1001\\anim\\<stem>.json against Special Week's
        first outfit's skeleton (built here first when missing: chara_1001_00); then the tail swish (make_tail.py's
        clip) as <assets>\\chara_1001\\anim\\tail.json + tail.umaanim. Clips bind by bone name, so pack_base() packs
        them for any outfit. Verified 2026-12-04: all 13 JSONs byte-identical to the hand-made ones of sessions 1-4,
        against chara_1001 and chara_1001_00 alike.
sounds  footsteps: sound/s/snd_sfx_race_000 (not encrypted, vgmstream) -> <assets>\\sound\\foot\\<name>.wav
        (re/uma/SOUND.md; vgmstream names a wave after all its cues, FOOTSTEPS picks by the first one).
fx      studio comic eyes: the four 3d/effect/charaemotion eye prefabs' textures -> <assets>\\fx_emo\\<texture>.png.
A piece whose outputs are all there is skipped.
"""
import shutil
import sqlite3
import subprocess
import sys
import tempfile
from pathlib import Path

import paths
import steps
import uma_meta as U

EVE, RAC = "3d/motion/event/body", "3d/motion/racemain/body/type01"
# packed name stem -> meta name. The set packed into every outfit (was the glob of assets\chara_1001\pack\*.umaanim);
# NFSUma.data.ini names them (Clip, IdleClip, IdleVariants, Gaits).
BASE_CLIPS = {
    "chr1001_00_idle01_loop": f"{EVE}/chara/chr1001_00/anm_eve_chr1001_00_idle01_loop",
    "chr1001_00_mot01_loop": f"{EVE}/chara/chr1001_00/anm_eve_chr1001_00_mot01_loop",
    "chr1001_00_mot03_loop": f"{EVE}/chara/chr1001_00/anm_eve_chr1001_00_mot03_loop",
    "chr1001_00_mot04_loop": f"{EVE}/chara/chr1001_00/anm_eve_chr1001_00_mot04_loop",
    "eve_type00_run05_loop": f"{EVE}/type00/anm_eve_type00_run05_loop",
    "eve_type00_run06_loop": f"{EVE}/type00/anm_eve_type00_run06_loop",
    "eve_type00_run10_loop": f"{EVE}/type00/anm_eve_type00_run10_loop",
    "homestand01_loop": f"{EVE}/type00/anm_eve_type00_homestand01_loop",
    "homewalk01_loop": f"{EVE}/type00/anm_eve_type00_homewalk01_loop",
    "rac_type01_overrun01_loop_l": f"{RAC}/anm_rac_type01_overrun01_loop_l",
    "run02_base": f"{RAC}/anm_rac_type01_run02_base",
    "run03_base": f"{RAC}/anm_rac_type01_run03_base",
    "run05_base": f"{RAC}/anm_rac_type01_run05_base",
}
TAIL_CLIP = f"{EVE}/type00/tail/anm_eve_type00_loopl01_tail"
SKELETON = "chara_1001_00"
# our file -> the first cue of the wave vgmstream writes for it ("cue; cue; ....wav")
FOOTSTEPS = {
    "cloth_x2": "snd_sfx_race_cloth; snd_sfx_race_cloth_overrun",
    "dirt_L_x2": "snd_sfx_race_foot_dirt_L; snd_sfx_race_foot_gaze_dirt_L",
    "dirt_L_x4": "snd_sfx_race_foot_dirt_L; snd_sfx_race_foot_gaze_dirt_L; snd_sfx_race_foot_gaze_turf_L; snd_sfx_race_foot_turf_L",
    "dirt_R_x2": "snd_sfx_race_foot_dirt_R; snd_sfx_race_foot_gaze_dirt_R",
    "dirt_snow_L_x4": "snd_sfx_race_foot_dirt_snow_L; snd_sfx_race_foot_dirt_w_L; snd_sfx_race_foot_gaze_dirt_snow_L; snd_sfx_race_foot_gaze_dirt_w_L",
    "dirt_snow_R_x4": "snd_sfx_race_foot_dirt_snow_R; snd_sfx_race_foot_dirt_w_R; snd_sfx_race_foot_gaze_dirt_snow_R; snd_sfx_race_foot_gaze_dirt_w_R",
    "gaze_turf_L_x2": "snd_sfx_race_foot_gaze_turf_L; snd_sfx_race_foot_turf_L",
    "gaze_turf_R_x2": "snd_sfx_race_foot_gaze_turf_R; snd_sfx_race_foot_turf_R",
    "gaze_turf_snow_L_x4": "snd_sfx_race_foot_gaze_turf_snow_L; snd_sfx_race_foot_gaze_turf_w_L; snd_sfx_race_foot_turf_snow_L; snd_sfx_race_foot_turf_w_L",
    "gaze_turf_snow_R_x4": "snd_sfx_race_foot_gaze_turf_snow_R; snd_sfx_race_foot_gaze_turf_w_R; snd_sfx_race_foot_turf_snow_R; snd_sfx_race_foot_turf_w_R",
    "gaze_turf_w_R_x2": "snd_sfx_race_foot_gaze_turf_w_R; snd_sfx_race_foot_turf_w_R",
}
FOOT_BANK = "sound/s/snd_sfx_race_000"
FX = [f"3d/effect/charaemotion/pfb_eff_chr_emo_eye_{i:03d}" for i in range(4)]


def _meta():
    db, ab = U.load_keys(paths.CONFIG_CS)
    return U.open_meta(db), ab


def _bundle(c, ab, name, to):
    r = c.execute("select h, e from a where n=?", (name,)).fetchone()
    if not r:
        raise RuntimeError(f"not in meta: {name}")
    if not (U.GAME / "dat" / r[0][:2] / r[0]).exists():
        raise RuntimeError(f"not downloaded in the Uma game: {name} (download all its data in the Uma game, then run again)")
    Path(to).write_bytes(U.read_bundle(ab, *r))
    return to


def pack_base(bones_json, pack):
    """Pack the base clips and the tail for one outfit (its .umamdl.bones.json). Returns the clip count."""
    n = 0
    for stem in BASE_CLIPS:
        j = paths.BASE_ANIM / f"{stem}.json"
        if j.exists():
            steps.run("pack_uma.py", "anim", bones_json, j, Path(pack) / f"{stem}.umaanim")
            n += 1
        else:
            print(f"no base clip {j.name} (shared.py clips)")
    tail = paths.BASE_ANIM / "tail.umaanim"
    if tail.exists():
        shutil.copyfile(tail, Path(pack) / "tail.umaanim")
    return n


def clips():
    anim = paths.BASE_ANIM
    if all((anim / f"{s}.json").exists() for s in BASE_CLIPS) and (anim / "tail.umaanim").exists():
        return "base clips: there"
    o = paths.ASSETS / SKELETON
    if not (o / "pack" / f"{SKELETON}.umamdl").exists():
        m = sqlite3.connect(f"file:{paths.MASTER}?mode=ro", uri=True)
        head = m.execute("select head_sub_id from dress_data where chara_id=1001 and body_type_sub=0 "
                         "and body_type >= 100").fetchone()[0]
        tail = m.execute("select tail_model_id from chara_data where id=1001").fetchone()[0]
        steps.run("make_outfit.py", 1001, "00", "--head", f"{head:02d}", "--tail", f"tail{tail:04d}_00")
    skel = o / "export" / "chara.json"
    bones = o / "pack" / f"{SKELETON}.umamdl.bones.json"
    c, ab = _meta()
    anim.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as t:  # UnityPy may keep the last bundle open
        for stem, name in BASE_CLIPS.items():
            if not (anim / f"{stem}.json").exists():
                steps.run("export_anim.py", _bundle(c, ab, name, Path(t) / f"{stem}.unity3d"), skel, anim / f"{stem}.json")
        steps.run("export_anim.py", _bundle(c, ab, TAIL_CLIP, Path(t) / "tail.unity3d"), skel, anim / "tail.json")
    steps.run("pack_uma.py", "anim", bones, anim / "tail.json", anim / "tail.umaanim")
    n = pack_base(bones, o / "pack")  # the skeleton outfit was built before the clips existed
    return f"base clips: {n} + tail"


def sounds():
    out = paths.ASSETS / "sound" / "foot"
    if all((out / f"{k}.wav").exists() for k in FOOTSTEPS):
        return "footsteps: there"
    c, _ = _meta()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as t:  # UnityPy may keep the last bundle open
        t = Path(t)
        for ext in ("acb", "awb"):
            r = c.execute("select h from a where n=?", (f"{FOOT_BANK}.{ext}",)).fetchone()
            src = U.GAME / "dat" / r[0][:2] / r[0] if r else None
            if not src or not src.exists():
                raise RuntimeError(f"not downloaded in the Uma game: {FOOT_BANK}.{ext} (download all its data in the Uma game, then run again)")
            shutil.copyfile(src, t / f"bank.{ext}")
        r = subprocess.run([str(paths.VGMSTREAM), "-S", "0", "-o", str(t / "?n.wav"), str(t / "bank.acb")],
                           capture_output=True, text=True, errors="replace")
        for k, cues in FOOTSTEPS.items():
            w = t / f"{cues}.wav"
            if not w.exists():
                raise RuntimeError(f"footstep {k}: vgmstream wrote no {w.name} ({r.stdout.strip()[-200:]})")
            shutil.copyfile(w, out / f"{k}.wav")
    return f"footsteps: {len(FOOTSTEPS)}"


def fx():
    out = paths.ASSETS / "fx_emo"
    names = ["tex_eff_chr_emo_eye_000", "tex_eff_chr_emo_eye_001", "mtl_eff_chr_emo_eye_002", "mtl_eff_chr_emo_eye_003"]
    if all((out / f"{n}.png").exists() for n in names):
        return "comic eyes: there"
    import UnityPy
    c, ab = _meta()
    out.mkdir(parents=True, exist_ok=True)
    n = 0
    for p in FX:
        r = c.execute("select h, e from a where n=?", (p,)).fetchone()
        if not r or not (U.GAME / "dat" / r[0][:2] / r[0]).exists():
            raise RuntimeError(f"not downloaded in the Uma game: {p} (download all its data in the Uma game, then run again)")
        for o in UnityPy.load(U.read_bundle(ab, *r)).objects:
            if o.type.name == "Texture2D":
                t = o.read()
                t.image.save(out / f"{t.m_Name}.png")
                n += 1
    return f"comic eyes: {n} textures"


PIECES = {"clips": clips, "sounds": sounds, "fx": fx}

if __name__ == "__main__":
    for name in sys.argv[1:] or PIECES:
        print(PIECES[name]())
