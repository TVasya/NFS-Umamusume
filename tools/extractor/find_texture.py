"""Find a texture by name in the game's chunk files and save it as DDS, with its pack flags printed.
  python tools/extractor/find_texture.py <game dir> <NAME> <out folder> [glob ...]   (default globs: NIS/*.bun GLOBAL/*)
Used for CHARACTERSHADOW (the NIS character shadow, 2026-11-17): it lives only in the NIS bundles, so UmaNFS ships it
in its own texture pack (UmaUG2_FE.BIN)."""
import sys
from pathlib import Path

import paths  # noqa: E402
paths.use_codecs()
import nfsu2_tpkwrite as tw
import nfsu2_texcodec as codec


def main(game, name, out, globs):
    name = name.upper()
    for g in globs:
        for f in sorted(Path(game).glob(g)):
            if not f.is_file():
                continue
            try:
                packs = tw.read_packs(f.read_bytes())
            except Exception:
                continue
            for p in packs:
                for t in p.textures:
                    if str(t.get("name")).upper() != name:
                        continue
                    print(f"{f.relative_to(game)}: {name} alpha_blend {t.get('alpha_blend')} record+0x10 {t.record[0x10]}"
                          f" blob {'external' if t.blob is not None else 'inline'}")
                    t._load()
                    px = codec.Pixels(t.get("compression"), t.get("width"), t.get("height"), t.get("mipmaps"), t.data)
                    print("palette" if t.get("palette_size") else "no palette", "fmt", hex(t.get("compression")))
                    Path(out).mkdir(parents=True, exist_ok=True)
                    (Path(out) / f"{name}.dds").write_bytes(codec.write_dds(px))
                    print("saved", Path(out) / f"{name}.dds", px.width, "x", px.height, px.fmt)
                    return 0
    print("not found")
    return 1


if __name__ == "__main__":
    a = sys.argv[1:]
    sys.exit(main(a[0], a[1], a[2], a[3:] or ["NIS/*.bun", "GLOBAL/*"]))
