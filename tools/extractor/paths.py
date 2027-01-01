"""paths.py - every folder outside the extractor, in one place (session 37).

The player's run (extract.py) sets them from the paths the player gives (--uma / --ug2, no search of the PC); a
developer's run of a single script falls back to this PC's folders. Environment:
  UMA_PERSISTENT  Uma's ...\\UmamusumePrettyDerby_Data\\Persistent (meta, dat\\, master\\master.mdb)
  UMA_UG2         the UG2 game folder (SPEED2.EXE)
  UMA_ASSETS      where Uma assets are built (outfits, clips, voice, training)
  UMA_KEYS        UmaViewer's Config.cs (DBBaseKey, GlobalDBKey, ABKey)
  UMA_CODECS      NFSUG2ModdingTools, vendored as codecs\\ next to this file when shipped. Modules the player's run
                  uses: nfsu2_texcodec, nfsu2_tpkwrite, nfsu2_huff, nfsu2_jdlz (textures, FE pack), nfsu2_geom,
                  nfsu2_cv, nfsu2_writer (the slot's GEOMETRY.BIN, session 38)
  UMA_SLOTS       the developer's slot catalog config/slots.json (deploy.ps1, port_all; the player's run makes its
                  own from master.mdb: catalog.py)
  UMA_VGMSTREAM   vgmstream-cli.exe
  UMA_FONT        the secondary-logo font (Russo One, OFL, drawn slanted / wide / bold by make_logos.py; data\\fonts,
                  Vasya 2026-12-09: Nissan Opti is not ours to share)
  UMA_PACKAGE     the shipped Scripts\\ files (FE pack base, fng, fonts); the repo's package\\Scripts for developers
"""
import os
import sys
from pathlib import Path

PY = Path(__file__).resolve().parent
ROOT = PY.parents[1]  # the repo (developer runs)


def _env(name, default):
    v = os.environ.get(name)
    return Path(v) if v else Path(default)


PERSISTENT = _env("UMA_PERSISTENT", r"K:\Steam\steamapps\common\UmamusumePrettyDerby\UmamusumePrettyDerby_Data\Persistent")
MASTER = PERSISTENT / "master" / "master.mdb"
UG2 = _env("UMA_UG2", r"K:\Need for Speed Underground 2 Online")
ASSETS = _env("UMA_ASSETS", ROOT / "assets")
CONFIG_CS = _env("UMA_KEYS", PY / "keys" / "Config.cs")
CODECS = _env("UMA_CODECS", PY / "codecs" if (PY / "codecs").is_dir() else r"L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools")
SLOTS = _env("UMA_SLOTS", ROOT / "config" / "slots.json")
# shipped (tools\release\make_release.ps1): vgmstream\ and package\ sit next to this file, like codecs\
VGMSTREAM = _env("UMA_VGMSTREAM", PY / "vgmstream" / "vgmstream-cli.exe" if (PY / "vgmstream").is_dir()
                 else ROOT / "tools" / "vgmstream" / "vgmstream-cli.exe")
FONT = _env("UMA_FONT", PY / "data" / "fonts" / "RussoOne-Regular.ttf")
PACKAGE = _env("UMA_PACKAGE", PY / "package" if (PY / "package").is_dir() else ROOT / "package" / "Scripts")
BASE_ANIM =ASSETS / "chara_1001" / "anim"  # the shared base clips (base_clips.py), packed into every outfit


def use_codecs():
    """Put NFSUG2ModdingTools' modules (nfsu2_texcodec, nfsu2_tpkwrite, ...) on the import path."""
    if str(CODECS) not in sys.path:
        sys.path.insert(0, str(CODECS))


def template_pack(game):
    """The first plain TPK of UG2's GLOBAL\\GLOBALB.LZC: its texture entry is the layout our packs copy. Stock UG2 ships
    the file JDLZ-compressed; modded copies often have it unpacked (the .LZC name stays). Both are read."""
    use_codecs()
    import nfsu2_jdlz as jdlz
    import nfsu2_tpkwrite as tw
    src = Path(game) / "GLOBAL" / "GLOBALB.LZC"
    if not src.is_file():
        raise RuntimeError(f"UG2 file missing: {src}")
    buf = src.read_bytes()
    if jdlz.is_jdlz(buf):
        buf = jdlz.decompress(buf)
    for p in tw.read_packs(buf):
        if p.textures and all(t.blob is None for t in p.textures):
            return p
    raise RuntimeError(f"no plain texture pack in UG2's {src} (damaged or unusual file)")
