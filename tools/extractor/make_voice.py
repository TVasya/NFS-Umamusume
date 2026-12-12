"""make_voice.py - an Uma's voiced lines for UmaNFS: audio, lip sync, the motion + expression each line plays with.

  python make_voice.py <chara id>          (after make_idles.py: it appends to each outfit's clips.txt)

Lines (master.mdb character_system_text, re/uma/VOICE.md), by what UmaNFS plays them for:
  notice   10015, 10115  a new career message (SMS)
  prerace  20021-20037   race countdown (mood lines before a race)
  home     10000-10999   menus, now and then while she stands (minus notice)
  outfit   70004-70099   a new outfit fitted in customization
  start    31000-31099   race start
  shout    40000-40099   during a race
  win      30004, 30006, 30206   race won (crossing the line)
  postwin  93000-93299   ending NIS after a win ("Are you proud of me, Trainer?")
  postrace 30005, 30007, 30207   ending NIS after a loss ("I'll do my best next time")
  result   30000-30003   race finished, not first
  crash    20042-20043, 140002, 140005   a hard wall hit (short reactions)
Audio: sound/v/<cue_sheet>.acb/.awb (CRI HCA; vgmstream-cli knows the key), the wave named <cue_sheet>_<cue_id 4
digits>. Lip sync: lipsync/system/<id>/<lip_sync_data>, a CRI lip-sync TextAsset: "LSP " header, "LSD " block
(u16 header size, u16 record size 32, u16 count), records {u32 time ms, float a, i, u, e, o (vowel weights 0..1),
float volume dB, u32 0} at 60 Hz. Motion + expression: motion_set -> chara_motion_set (as make_idles.py).

Out: assets\\chara_<id>_voice\\ <cue>.wav, <cue>.lip (u32 n; n x float t, a, i, u, e, o), voice.txt
  (category|wav|lip|clip file|face spec|text|mouth shape type;open twin mouth spec, one line each; deploy.ps1 copies the folder to NFSUmaData\\<SLOT>\\voice);
each motion packed into every outfit (pack\\<clip>.umaanim) and listed in its clips.txt as extra=<clip>."""
import struct
import subprocess
import sqlite3
import sys
import tempfile
from pathlib import Path

import UnityPy

import uma_meta as U
import steps
from make_idles import face_spec, run

ROOT = Path(__file__).resolve().parents[2]
PY = Path(__file__).resolve().parent
import paths  # noqa: E402
CFG = paths.CONFIG_CS
MASTER = U.GAME / "master" / "master.mdb"
VGM = paths.VGMSTREAM
CATEGORIES = [  # first match wins
              # "A new notice!" (55 Umas; Gold Ship "Bing, bong, bing!"): a new career message (SMS) arrived
              ("notice", 10015, 10015), ("notice", 10115, 10115),
              # before a race, by mood ("It's finally race time...", "I-I'm starting to get nervous..."): countdown
              ("prerace", 20021, 20037),
              ("home", 10000, 10999), ("outfit", 70004, 70099), ("start", 31000, 31099), ("shout", 40000, 40099),
              # crossing the line: won / not first; the ending NIS after it: other lines (postwin / postrace)
              ("win", 30004, 30004), ("win", 30006, 30006), ("win", 30206, 30206),
              ("postrace", 30005, 30005), ("postrace", 30007, 30007), ("postrace", 30207, 30207),
              ("postwin", 93000, 93299), ("result", 30000, 30003),
              # short surprised / failure reactions (training fail "...Eh?", minigame miss) for hard wall hits
              ("crash", 20042, 20043), ("crash", 140002, 140002), ("crash", 140005, 140005)]


def category(voice_id):
    return next((c for c, a, b in CATEGORIES if a <= voice_id <= b), None)


def clean(text):
    text = text.replace("<i>", "").replace("</i>", "").replace("\\n", " ").replace("\n", " ").replace("|", "/")
    return "".join(ch if ord(ch) < 127 else {"★": "*", "☆": "*", "♪": "~", "—": "-",
                                               "…": "..."}.get(ch, "") for ch in text).strip()


def read_lip(raw):
    i = raw.index(b"LSD ")
    head, size, count = struct.unpack_from("<HHH", raw, i + 8)
    recs = []
    for k in range(count):
        t, a, ii, u, e, o, _vol, _ = struct.unpack_from("<I6fI", raw, i + head + k * size)
        recs.append((t / 1000.0, a, ii, u, e, o))
    return recs


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    chara = int(sys.argv[1])
    outfits = sorted(d for d in (steps.ASSETS).glob(f"chara_{chara}_*")
                     if (d / "pack" / f"{d.name}.umamdl").exists())
    skeleton = next((d / "export" / "chara.json" for d in outfits if (d / "export" / "chara.json").exists()), None)
    if not outfits or not skeleton:
        raise SystemExit(f"no built outfits for chara {chara}")
    m = sqlite3.connect(MASTER)
    db, ab = U.load_keys(CFG)
    c = U.open_meta(db)
    out = steps.ASSETS / f"chara_{chara}_voice"
    out.mkdir(parents=True, exist_ok=True)
    anim = steps.ASSETS / f"chara_{chara}_idles" / "anim"
    anim.mkdir(parents=True, exist_ok=True)

    rows = m.execute("select voice_id, cue_sheet, cue_id, motion_set, lip_sync_data, text from character_system_text "
                     "where character_id=? order by voice_id", (chara,)).fetchall()
    lines, motions, decoded = [], {}, set()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:  # UnityPy may keep the last bundle open
        tmp = Path(tmp)
        for voice_id, sheet, cue, motion_set, lip, text in rows:
            cat = category(voice_id)
            if not cat or not sheet:
                continue
            if sheet not in decoded:  # the whole bank once: one wav per wave, named after it
                decoded.add(sheet)
                for ext in ("acb", "awb"):
                    r = c.execute("select h from a where n=?", (f"sound/v/{sheet}.{ext}",)).fetchone()
                    if r and (U.GAME / "dat" / r[0][:2] / r[0]).exists():
                        (tmp / f"{sheet}.{ext}").write_bytes((U.GAME / "dat" / r[0][:2] / r[0]).read_bytes())
                if (tmp / f"{sheet}.awb").exists():
                    subprocess.run([str(VGM), "-S", "0", "-o", str(tmp / "?n.wav"), str(tmp / f"{sheet}.awb")],
                                   capture_output=True)
            name = f"{sheet}_{cue:04d}"
            wav = tmp / f"{name}.wav"
            if not wav.exists():
                print(f"{voice_id}: no audio {name}")
                continue
            (out / f"{name}.wav").write_bytes(wav.read_bytes())
            lip_file = ""
            r = c.execute("select h, e from a where n=?", (f"lipsync/system/{chara}/{lip}",)).fetchone() if lip else None
            if r and (U.GAME / "dat" / r[0][:2] / r[0]).exists():
                env = UnityPy.load(U.read_bundle(ab, r[0], r[1]))
                for o in env.objects:
                    if o.type.name == "TextAsset":
                        s = o.read().m_Script
                        raw = s.encode("utf-8", "surrogateescape") if isinstance(s, str) else bytes(s)
                        recs = read_lip(raw)
                        data = struct.pack("<I", len(recs)) + b"".join(struct.pack("<6f", *x) for x in recs)
                        (out / f"{lip}.lip").write_bytes(data)
                        lip_file = f"{lip}.lip"
            clip, face, talk = "", "", ""
            ms = m.execute("select body_motion, body_motion_type, face_type from chara_motion_set where id=?",
                           (motion_set,)).fetchone() if motion_set else None
            if ms:
                body, kind, face_type = ms
                face = face_spec(m, face_type)
                # how she talks with this face (face_type_data): 0 = a fixed mouth (no lip sync), else the mouth
                # swaps between the expression's and its open twin (inverce_face_type: WaraiA <-> WaraiB)
                ft = m.execute("select mouth_shape_type, inverce_face_type from face_type_data where label=?",
                               (face_type,)).fetchone()
                if ft:
                    twin = " ".join(x for x in face_spec(m, ft[1]).split() if x.startswith("2."))
                    talk = f"{ft[0]};{twin}"
                body = body.replace("_mirror", "")  # mirrored variants: the plain clip (mirroring not supported)
                if kind == 2:
                    n = f"3d/motion/event/body/chara/chr{chara}_00/anm_eve_chr{chara}_00_{body}_loop"
                elif kind == 3:
                    n = f"3d/motion/event/body/type00/anm_eve_type00_{body}_loop"
                else:
                    n = None
                if n and c.execute("select 1 from a where n=?", (n,)).fetchone():
                    clip = n.split("/")[-1].replace("anm_eve_", "") + ".umaanim"
                    motions[n] = clip
            lines.append((cat, f"{name}.wav", lip_file, clip, face, clean(text), talk))

        for n, clip in motions.items():  # export each motion once, pack it for every outfit
            stem = clip[:-len(".umaanim")]
            if not (anim / f"{stem}.json").exists():
                h, e = c.execute("select h, e from a where n=?", (n,)).fetchone()
                if not (U.GAME / "dat" / h[:2] / h).exists():
                    print(f"not downloaded: {n}")
                    continue
                bundle = tmp / f"{stem}.unity3d"
                bundle.write_bytes(U.read_bundle(ab, h, e))
                run(PY / "export_anim.py", bundle, skeleton, anim / f"{stem}.json")
    clips = [clip for clip in motions.values() if (anim / f"{clip[:-8]}.json").exists()]
    lines = [l if not l[3] or l[3] in clips else (*l[:3], "", *l[4:]) for l in lines]
    for d in outfits:
        pack = d / "pack"
        for clip in clips:
            if not (pack / clip).exists():
                run(PY / "pack_uma.py", "anim", pack / f"{d.name}.umamdl.bones.json", anim / f"{clip[:-8]}.json",
                    pack / clip)
        txt = pack / "clips.txt"
        old = [l for l in txt.read_text(encoding="utf-8").splitlines() if not l.startswith("extra=")] if txt.exists() else []
        txt.write_text("\n".join(old + [f"extra={clip}" for clip in clips]) + "\n", encoding="utf-8")
    (out / "voice.txt").write_text("".join("|".join(l) + "\n" for l in lines), encoding="utf-8")
    by = {}
    for l in lines:
        by[l[0]] = by.get(l[0], 0) + 1
    print(f"{len(lines)} lines {by}, {len(clips)} motions packed into {len(outfits)} outfits -> {out}")


if __name__ == "__main__":
    main()
