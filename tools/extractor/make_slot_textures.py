"""make_slot_textures.py - an Uma car slot's own TEXTURES.BIN: <SLOT>_MISC = her character icon, the texture of the
slot's <SLOT>_BASE_A box (make_slot_geometry.py). UmaNFS hides that box; on Ug2Online a player without UmaNFS sees it,
with her face on it, instead of an empty car.

Icon: Uma's chara/chr<id>/chr_icon_<id> (256x256 RGBA, round portrait), read from the player's own Uma install
(uma_meta.py keys). Built locally like every Uma asset, never shipped.
Pack: one plain TPK made like a stock car's (COROLLA: pack name CARTEXTURES, path
Global\\Pipeline\\CarTemplateTextures_<CAR>.tpk, key = bin hash of that path). Template texture entry from GLOBALB.

  python make_slot_textures.py <chara id> <SLOT> <out TEXTURES.BIN> [--game <UG2 dir>]
  e.g. python make_slot_textures.py 1001 UWEEK package\\Scripts\\NFSUmaData\\UWEEK\\UG2\\TEXTURES.BIN"""
import io
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

import paths  # noqa: E402
paths.use_codecs()
import nfsu2_tpkwrite as tw  # noqa: E402
import nfsu2_texcodec as codec  # noqa: E402
import uma_meta as U  # noqa: E402

PY = Path(__file__).resolve().parent
CFG = paths.CONFIG_CS
GAME = str(paths.UG2)
TEMPLATE = "GLOBAL/GLOBALB.LZC"  # uncompressed chunk file: its first plain TPK lends the texture entry layout
SIZE = 256


def icon(chara):
    import UnityPy
    db, ab = U.load_keys(CFG)
    c = U.open_meta(db)
    name = f"chara/chr{chara}/chr_icon_{chara}"
    h, e = c.execute("select h,e from a where n=?", (name,)).fetchone()
    env = UnityPy.load(io.BytesIO(U.read_bundle(ab, h, e)))
    tex = next(o.read() for o in env.objects if o.type.name == "Texture2D")
    im = tex.image.convert("RGBA")
    # the round portrait on white: outside the circle transparent white would bleed grey; keep it opaque white
    bg = Image.new("RGBA", im.size, (255, 255, 255, 255))
    bg.alpha_composite(im)
    return bg.resize((SIZE, SIZE), Image.LANCZOS).convert("RGBA")


def main(chara, slot, out, game):
    im = icon(chara)
    buf = (Path(game) / TEMPLATE).read_bytes()
    pack = next(p for p in tw.read_packs(buf) if p.textures and all(t.blob is None for t in p.textures))
    tmpl = pack.textures[0]
    px = codec.encode(np.asarray(im), codec.DXT1, mips=True)
    t = tw.Texture(tmpl.header, tmpl.record, tmpl.data, tmpl.palette)
    t.replace_pixels(px.fmt, px.width, px.height, px.mips, px.data)
    name = f"{slot}_MISC"
    t.set("name", name)
    t.set("key", tw._bin_hash(name))
    t.set("palette_offset", -1)
    # TEXBLEND_SRCCOPY (0): opaque, depth writes on. The template's value is additive (2): the box came out washed
    # out, nearly white and see-through (Vasya 2026-11-15)
    t.set("alpha_blend", 0)
    pack.textures = [t]
    path = f"Global\\Pipeline\\CarTemplateTextures_{slot}.tpk"
    key = tw._bin_hash(path)
    pack.set_name("CARTEXTURES")
    pack.header[0x20:0x60] = path.encode().ljust(0x40, b"\0")
    struct.pack_into("<I", pack.header, 0x60, key)
    dh = bytearray(pack.data_header)
    struct.pack_into("<I", dh, 12, key)
    pack.data_header = bytes(dh)
    # compressed like every stock car pack: the car loader streams textures one by one through the pack's
    # compression-slot table (a plain pack loads its index but no texture: GetTextureInfo stayed null)
    data = tw.write_pack(pack, compressed=True)
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_bytes(data)
    print(f"{out}: {name} {px.width}x{px.height} DXT1 {px.mips} mips, pack {path} ({key:08X}), {len(data)} bytes")


if __name__ == "__main__":
    a = sys.argv[1:]
    game = GAME
    if "--game" in a:
        i = a.index("--game")
        game = a[i + 1]
        del a[i:i + 2]
    if len(a) != 3:
        raise SystemExit(__doc__)
    main(a[0], a[1].upper(), a[2], game)
