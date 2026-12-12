"""steps.py - run an extractor script inside this Python process (session 36, the player's extractor).

Every outfit used to start ~18 new Python processes (dump_set, export_chara, pack_uma model, export_cloth, one
pack_uma anim per clip), each spending up to ~1 s importing UnityPy / numpy / apsw before doing ~0.2-1 s of work.
run() executes the script's __main__ block here instead (runpy, a fresh namespace each time, so scripts behave as
when started alone); the heavy modules stay imported, uma_meta keeps its keys and meta connection open.

run(script, *args) -> the script's stdout; raises RuntimeError (last lines of its output) when it fails, like the
old subprocess helpers. UMA_STEPS_SUBPROCESS=1 in the environment runs every step as a process again (comparison).
"""
import contextlib
import io
import os
import runpy
import subprocess
import sys
from pathlib import Path

PY = Path(__file__).resolve().parent
SUBPROCESS = os.environ.get("UMA_STEPS_SUBPROCESS") == "1"
# the assets folder the steps read and write (UMA_ASSETS: tests build into another one)
import paths  # noqa: E402
ASSETS = paths.ASSETS


def replace_synced(tmp, final):
    """tmp -> final once tmp's bytes are on disk: after a power cut final is the old file or the whole new one."""
    with open(tmp, "rb+") as f:
        os.fsync(f.fileno())
    os.replace(tmp, final)


def write_safe(path, data):
    """Bytes or text written next to path, then swapped in (replace_synced); never a half-written path."""
    path = Path(path)
    tmp = path.with_name(path.name + ".tmp")
    if isinstance(data, str):
        tmp.write_text(data, encoding="utf-8")
    else:
        tmp.write_bytes(data)
    replace_synced(tmp, path)


def read_json(path, default):
    """A JSON file, or default when it is missing or unreadable (cut short by a power loss)."""
    import json
    try:
        return json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return default


# An outfit counts as built when pack\<name>.umamdl exists (extract.py, install.py, make_all_outfits ...). The model
# is packed as <name>.umamdl.part and renamed only after the springs and clips are written, so a build cut short
# (power off, killed) is never taken for a finished one and is made again on the next run (session 40).

def pack_model(chara_json, final):
    """pack_uma model into final + '.part'; its bones.json goes to final's name at once (springs and clips read it).
    -> the .part path for finish_model."""
    final = Path(final)
    part = final.with_name(final.name + ".part")
    run("pack_uma.py", "model", chara_json, part)
    os.replace(str(part) + ".bones.json", str(final) + ".bones.json")
    return part


def finish_model(part, final):
    replace_synced(part, final)


def _fail(text):
    raise RuntimeError(" | ".join(text.strip().splitlines()[-4:]) or "failed")


def run(script, *args):
    script = Path(script)
    if not script.is_absolute():
        script = PY / script
    argv = [str(script), *map(str, args)]
    if SUBPROCESS:
        r = subprocess.run([sys.executable, *argv], capture_output=True, text=True, encoding="utf-8", errors="replace")
        if r.returncode:
            _fail(r.stdout + r.stderr)
        return r.stdout
    out = io.StringIO()
    old_argv, old_path = sys.argv, list(sys.path)
    sys.argv = argv
    if str(PY) not in sys.path:
        sys.path.insert(0, str(PY))
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            runpy.run_path(str(script), run_name="__main__")
    except SystemExit as e:
        if e.code not in (None, 0):
            _fail(out.getvalue() + ("" if isinstance(e.code, int) else str(e.code)))
    except Exception as e:  # noqa: BLE001 - a step's failure is reported, the next outfit still runs
        _fail(out.getvalue() + f"{type(e).__name__}: {e}")
    finally:
        sys.argv, sys.path[:] = old_argv, old_path
    return out.getvalue()
