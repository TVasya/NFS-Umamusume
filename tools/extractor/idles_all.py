"""Re-run make_idles.py for every Uma with built outfits (assets\\chara_<id>_*), N in parallel.
Usage: python idles_all.py [--jobs N]   Log: assets\\port\\idles_all.log"""
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PY = Path(__file__).resolve().parent


def one(chara):
    r = subprocess.run([sys.executable, str(PY / "make_idles.py"), str(chara)], capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    tail = (r.stdout + r.stderr).strip().splitlines()[-1:] or [""]
    return chara, r.returncode, tail[0]


def main():
    jobs = int(sys.argv[sys.argv.index("--jobs") + 1]) if "--jobs" in sys.argv else 6
    ids = sorted({int(m.group(1)) for d in (ROOT / "assets").glob("chara_*_*")
                  if (m := re.fullmatch(r"chara_(\d{4})_\w+", d.name)) and (d / "pack").is_dir()})
    ids = [i for i in ids if i < 9000]  # staff not ported
    log = ROOT / "assets" / "port" / "idles_all.log"
    with open(log, "w", encoding="utf-8") as f, ThreadPoolExecutor(jobs) as ex:
        f.write(f"{len(ids)} Umas\n"); f.flush()
        for chara, rc, tail in ex.map(one, ids):
            f.write(f"{chara} {'ok' if rc == 0 else 'FAIL'} {tail}\n"); f.flush()
        f.write("done\n")


if __name__ == "__main__":
    main()
