"""Decrypt Uma Global/Steam 'meta' (SQLite3MultipleCiphers chacha20) into assets/meta_plain.db, and
decrypt asset bundles from Persistent/dat. Never writes to the game folder.

Keys are not stored in this repo: they are read from UmaViewer's Assets/Scripts/Config.cs
(github.com/katboi01/UmaViewer, public): DBBaseKey, GlobalDBKey, ABKey.
  python uma_meta.py <path to UmaViewer Config.cs>
Verified 2026-11-09 on the Steam build: GlobalDBKey ^ DBBaseKey[i % 13] opens meta (PRAGMA hexkey, not PRAGMA key).
"""
import apsw, os, re, shutil, struct, sys
import numpy as np
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
import paths  # noqa: E402
GAME = paths.PERSISTENT
OUT = paths.ASSETS


_keys, _meta = {}, {}  # per process (steps.py runs many steps in one)


def load_keys(config_cs):
    k = str(Path(config_cs).resolve())
    if k not in _keys:
        _keys[k] = _load_keys(config_cs)
    return _keys[k]


def _load_keys(config_cs):
    src = Path(config_cs).read_text(encoding="utf-8")

    def arr(name):
        m = re.search(r"byte\[\]\s+" + name + r"\s*=\s*new byte\[\]\s*\{([^}]*)\}", src)
        return bytes(int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\d+", m.group(1)))

    base = arr("DBBaseKey")
    db = bytes(b ^ base[i % 13] for i, b in enumerate(arr("GlobalDBKey")))
    return db, arr("ABKey")


def open_meta(db_key):
    if db_key not in _meta:
        _meta[db_key] = _open_meta(db_key)
    return _meta[db_key]


def _open_meta(db_key):
    """Read-only connection to a copy of meta. The copy is reused while it matches the game's file (size, mtime), so
    parallel extractor runs share it; a run that can't replace a stale copy (another has it open) keeps its own."""
    OUT.mkdir(exist_ok=True)
    src, dst = GAME / "meta", OUT / "meta_copy"
    s = src.stat()
    if not (dst.exists() and dst.stat().st_size == s.st_size and int(dst.stat().st_mtime) == int(s.st_mtime)):
        tmp = OUT / f"meta_copy.{os.getpid()}"
        shutil.copy2(src, tmp)
        try:
            os.replace(tmp, dst)
        except OSError:
            dst = tmp
    c = apsw.Connection(str(dst), flags=apsw.SQLITE_OPEN_READONLY)
    c.execute("PRAGMA cipher='chacha20'")
    c.execute("PRAGMA hexkey='%s'" % db_key.hex())
    c.execute("select count(*) from a").fetchone()
    return c


def asset_key(ab_key, e):
    if e == 0:
        return None
    kb = struct.pack("<q", e)
    return bytes(b ^ kb[j] for b in ab_key for j in range(8))


def read_bundle(ab_key, h, e):
    d = (GAME / "dat" / h[:2] / h).read_bytes()
    k = asset_key(ab_key, e)
    if not k or len(d) <= 256:
        return d
    a = np.frombuffer(d, dtype=np.uint8).copy()
    key = np.frombuffer(k, dtype=np.uint8)
    idx = np.arange(256, len(a)) % len(key)  # key index = absolute offset % key length, as before
    a[256:] ^= key[idx]
    return a.tobytes()


if __name__ == "__main__":
    db_key, ab_key = load_keys(sys.argv[1])
    c = open_meta(db_key)
    print("meta entries:", c.execute("select count(*) from a").fetchone()[0])
