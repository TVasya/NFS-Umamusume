"""Decrypt a set of Uma bundles plus all their dependencies (meta column d) into an output folder.
python dump_set.py <UmaViewer Config.cs> <out dir> <asset path> [<asset path> ...]"""
import sys
from pathlib import Path
import uma_meta as U

def main(cfg, out, roots):
    db, ab = U.load_keys(cfg)
    c = U.open_meta(db)
    out = Path(out); out.mkdir(parents=True, exist_ok=True)
    seen, todo = set(), list(roots)
    while todo:
        n = todo.pop()
        if n in seen: continue
        seen.add(n)
        r = c.execute("select h,e,d from a where n=?", (n,)).fetchone()
        if not r: print("missing", n); continue
        h, e, d = r
        if not (U.GAME / "dat" / h[:2] / h).exists():
            print("not downloaded:", n); continue
        (out / (n.replace("/", "__") + ".unity3d")).write_bytes(U.read_bundle(ab, h, e))
        if d: todo += [x for x in d.split(";") if x]
    print(len(seen), "bundles ->", out)

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
