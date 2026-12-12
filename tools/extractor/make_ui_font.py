"""make_ui_font.py - the UG2 menus' own font (ConduitMdITC_TT21i: Conduit ITC Medium Italic, 21 px) for our subtitles.

  python make_ui_font.py [<UG2 dir>]   -> package\\Scripts\\NFSUmaData\\fonts\\conduit21i.png + conduit21i.fnt

Source: GLOBAL\\GLOBALA.BUN. FEngFont chunk 0x30201 (NFS_CustomFont / NFSRealFont, xan1242: @8 font name, @0x108
texture name, @0x208 an EA RealFont "FNTF" block): header {char[4] FNTF; u32 size; u16 version; u16 count; i32 flags;
i8 centerX, centerY; u8 ascent, descent; i32 glyphTable, kernTable, shape} (offsets in the block). Glyph = 16 bytes
{u16 char; u8 w, h; u16 x, y (in the atlas); u8 0; i8 xOffset; u8 yOffset (from the line top: baseline at 26);
u8 kern count; u16 kern index; u16 advance} (read 2026-11-11 from the data: 'g' y 11 + h 20 = 31, 'm' 11 + 15 = 26,
'j' x -3, 'A' 9 kern pairs). Kerning entries 4 bytes {u16 next char; i8 adjust;
u8 char} (not used yet). Atlas: texture CONDUITMDITC_TT21I in the same file's TPK (256x256, compression 0x24).
EA-derived UG2 data: may ship (DECISIONS 2026-11-10).
Out .fnt: char[4] "UFNT"; u32 version 1; u8 ascent, descent, u16 count; count x {u16 char; u8 w, h; u16 x, y;
i8 xOffset, yOffset; u16 advance}."""
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

import paths  # noqa: E402
paths.use_codecs()
import nfsu2_tpkwrite as tw
import nfsu2_texcodec as codec

ROOT = Path(__file__).resolve().parents[2]
NAME = "conduitmditc_tt21i"


def main():
    game = Path(sys.argv[1] if len(sys.argv) > 1 else paths.UG2)
    buf = (game / "GLOBAL" / "GLOBALA.BUN").read_bytes()
    at = buf.find(b"\x01\x02\x03\x00")
    while at >= 0 and buf[at + 8:at + 8 + len(NAME)] != NAME.encode():
        at = buf.find(b"\x01\x02\x03\x00", at + 4)
    if at < 0:
        raise SystemExit("FEngFont chunk not found")
    f = buf[at + 8 + 0x200:]
    sig, _size, _ver, count, _flags, _cx, _cy, asc, desc, gt, _kt, _sh = struct.unpack_from("<4sIHHibbBBiii", f)
    assert sig == b"FNTF", sig
    glyphs = [struct.unpack_from("<HBBHHBbBBHH", f, gt + k * 16) for k in range(count)]

    t = next(t for p in tw.read_packs(buf) for t in p.textures if t.name.upper() == NAME.upper())
    w, h = t.get("width"), t.get("height")
    # compression 0x24: DXT3 or DXT5 (same size); the one whose alpha looks like glyphs (mostly 0 / 255) wins
    best = None
    for fmt in (codec.DXT5, codec.DXT3):
        img = codec.decode(codec.Pixels(fmt, w, h, 1, bytes(t.data[:codec.level_size(fmt, w, h)])))
        a = img[..., 3]
        score = np.mean((a < 16) | (a > 240))
        if best is None or score > best[0]:
            best = (score, fmt, img)
    _, fmt, img = best
    out = ROOT / "package" / "Scripts" / "NFSUmaData" / "fonts"
    out.mkdir(parents=True, exist_ok=True)
    rgba = img.copy()
    rgba[..., :3] = 255  # white glyphs, coverage in alpha: tinted when drawn
    Image.fromarray(rgba, "RGBA").save(out / "conduit21i.png")
    data = b"UFNT" + struct.pack("<IBBH", 1, asc, desc, count)
    for c, gw, gh, x, y, _pad, xo, yo, _kc, _ki, adv in glyphs:
        data += struct.pack("<HBBHHbbH", c, gw, gh, x, y, xo, yo, adv)
    (out / "conduit21i.fnt").write_bytes(data)
    print(f"{count} glyphs, ascent {asc} descent {desc}, atlas {w}x{h} as {'DXT5' if fmt == codec.DXT5 else 'DXT3'} "
          f"-> {out}")


if __name__ == "__main__":
    main()
