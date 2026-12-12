"""Build a front-end texture pack (one plain TPK) from DDS files, loaded at boot by UmaNFS (LoadResourceFile).
The game finds front-end textures by name hash, so a DDS named CARSELECT_MANUFACTURER_UMA.dds becomes that texture.
Template = the first plain TPK in a stock file (its pack header / layout is kept, its textures replaced by ours).
Usage: python make_fe_textures.py <game dir> <out .BIN> [--base <old .BIN>] [--drop <NAME_PREFIX> ...] <folder or file.dds> [...]
A folder adds every .dds in it. The pack is always written whole, so pass ALL textures (the folder) every time."""
import struct, sys
from pathlib import Path

import paths  # noqa: E402
paths.use_codecs()
import nfsu2_tpkwrite as tw
import nfsu2_texcodec as codec

TEMPLATE = "GLOBAL/GLOBALB.LZC"  # uncompressed chunk file despite the name; first plain TPK used


def main(game, out, ddss, base=None, drop=()):
    buf = (Path(game) / TEMPLATE).read_bytes()
    packs = tw.read_packs(buf)
    pack = next(p for p in packs if p.textures and all(t.blob is None for t in p.textures))
    template = pack.textures[0]
    textures = []
    for d in ddss:
        name = Path(d).stem.upper()
        px = codec.read_dds(Path(d).read_bytes())
        t = tw.Texture(template.header, template.record, template.data, template.palette)
        # as the stock UI logos in FRONTEND\FrontB.lzc (SECONDARY_LOGO_CELICA, CARSELECT_MANUFACTURER_*): one level, no
        # mips, alpha_blend 1, no palette, record +0x10 = 6. The template's values (9 mips, blend 2) drew the logo
        # differently from the stock ones (Vasya 2026-11-10).
        level0 = codec.level_size(px.fmt, px.width, px.height)
        t.replace_pixels(px.fmt, px.width, px.height, 1, px.data[:level0])
        t.set("name", name)
        t.set("key", tw._bin_hash(name))
        t.set("alpha_blend", 1)
        t.set("palette_offset", -1)
        rec = bytearray(t.record)
        rec[0x10] = 6
        if name in ("UMA_NOS_ALPHA", "UMA_DRAG_NOS_FILL"):  # as the stock TACH_NOS_ALPHA / DRAG_NOS_FILL: additive, tinted by the HUD
            t.set("alpha_blend", 2)
            rec[0x10] = 2
        if name == "UMA_NOS":  # as the stock TACH_NOS (InGameRace.bun): blend 6 = cut by the NOS mask, order 1
            t.set("alpha_blend", 6)
            t.set("alpha_usage", 0)
            t.set("rendering_order", 1)
            t.set("apply_alpha_sort", 1)
            rec[0x08:0x14] = bytes.fromhex("010000000500000006000000")
        if name.startswith(("UMA_REDLINE_", "UMA_DRAG_REDLINE_")):
            # as the stock 3RDPERSON_REDLINE_* (InGameCommon): additive (alpha_blend 2, dest blend ONE) and rendering
            # order 5; normal blending drew ours darker than the stock arc (Vasya 2026-11-13)
            t.set("alpha_blend", 2)
            t.set("rendering_order", 5)
            rec[0x10] = 2
        t.record = rec
        textures.append(t)
        print(f"{name}: {px.width}x{px.height} fmt {px.fmt} mips {px.mips} key {tw._bin_hash(name):08X}")
    if base:  # keep the base pack's other textures (its hand-made ones have no DDS source in the repo)
        ours = {t.name for t in textures}
        old = tw.read_packs(Path(base).read_bytes())[0].textures
        kept = [t for t in old if t.name not in ours and not t.name.startswith(tuple(drop))]
        print(f"base {base}: kept {len(kept)} of {len(old)}")
        textures += kept
    pack.textures = sorted(textures, key=lambda t: t.key)
    # own pack identity (the template's is already loaded): name, file name, key in the header and the data header
    print("template pack", pack.name, f"{pack.key:08X}")
    key = tw._bin_hash("UMANFS_FE")
    pack.set_name("UMANFS_FE")
    pack.header[0x20:0x60] = b"NFSUmaData\\UMA_FE.BIN".ljust(0x40, b"\0")
    struct.pack_into("<I", pack.header, 0x60, key)
    dh = bytearray(pack.data_header)
    struct.pack_into("<I", dh, 12, key)
    pack.data_header = bytes(dh)
    data = tw.write_pack(pack, compressed=False)
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_bytes(data)
    print(out, len(data), "bytes")


if __name__ == "__main__":
    files, base, drop, args = [], None, [], sys.argv[3:]
    if args[:1] == ["--base"]:  # --base <existing .BIN>: add to / replace in it instead of writing ours only
        base, args = args[1], args[2:]
    while args[:1] == ["--drop"]:  # --drop <NAME_PREFIX>: leave the base's textures with that prefix out
        drop, args = drop + [args[1]], args[2:]
    for a in args:
        p = Path(a)
        files += sorted(str(x) for x in p.glob("*.dds")) if p.is_dir() else [a]
    main(sys.argv[1], sys.argv[2], files, base, drop)
