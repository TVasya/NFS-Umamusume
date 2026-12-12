"""The Uma car slots: config/slots.json (deployed to Scripts/NFSUmaData/slots.json, read by NFSUma.asi at boot).
  {"slots": [{"name": "UWEEK", "donor": "COROLLA", "display": "Special Week", "height": 158,
              "outfits": [{"name": "Special Dreamer", "folder": "chara_1001_00"}, ...]}, ...]}
Order = slot order (the game's added car types follow it). name: at most 13 characters (U + her name); donor: the
stock type copied for physics / collision; folder: under NFSUmaData/<name>/outfits. Session 16: this replaced the
[CarSlots] SlotN / SlotNOutfits lines of NFSUma.ini.
height: her height in cm (master.mdb chara_data.scale; session 32, every Uma was drawn at one size). The ASI scales her
model by height / 160.7529 (UmaViewer UmaContainerCharacter.SetHeight). Filled by set_slot; for every slot at once:
python slots_json.py --heights"""
import json
import re
import sqlite3
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PATH = ROOT / "config" / "slots.json"
import paths  # noqa: E402
MASTER = paths.MASTER


def chara_height(outfits):
    """Her height in cm from the first outfit folder's chara id (chara_<id>_...); None if unknown."""
    for o in outfits:
        folder = o["folder"] if isinstance(o, dict) else o[1]
        m = re.match(r"chara_(\d{4})_", folder or "")
        if m and MASTER.exists():
            r = sqlite3.connect(MASTER).execute("select scale from chara_data where id=?", (int(m.group(1)),)).fetchone()
            return int(r[0]) if r and r[0] else None
    return None


def load():
    """List of slot dicts, in slot order."""
    return json.loads(PATH.read_text(encoding="utf-8"))["slots"] if PATH.exists() else []


def save(slots):
    """Readable: one slot header per line, one outfit per line."""
    d = lambda v: json.dumps(v, ensure_ascii=False)
    out = ['{"slots": [']
    for i, s in enumerate(slots):
        h = f', "height": {int(s["height"])}' if s.get("height") else ""
        out.append(f'  {{"name": {d(s["name"])}, "donor": {d(s["donor"])}, "display": {d(s["display"])}{h}, "outfits": [')
        out += [f'    {{"name": {d(o["name"])}, "folder": {d(o["folder"])}}}' + ("," if j < len(s["outfits"]) - 1 else "")
                for j, o in enumerate(s["outfits"])]
        out.append("  ]}" + ("," if i < len(slots) - 1 else ""))
    out.append("]}")
    PATH.write_text("\n".join(out) + "\n", encoding="utf-8")


def set_slot(name, donor, display, outfits):
    """Adds or replaces a slot (outfits: [(name, folder)]); returns its 1-based number."""
    slots = load()
    entry = {"name": name, "donor": donor, "display": display,
             "outfits": [{"name": n, "folder": f} for n, f in outfits]}
    h = chara_height(outfits)
    if h:
        entry["height"] = h
    for i, s in enumerate(slots):
        if s["name"] == name:
            slots[i] = entry
            save(slots)
            return i + 1
    slots.append(entry)
    save(slots)
    return len(slots)


def from_ini(ini_text):
    """[CarSlots] SlotN=NAME:DONOR:Display / SlotNOutfits=Name:folder|... lines -> slot dicts (migration)."""
    out = []
    for n, value in re.findall(r"^Slot(\d+)\s*=\s*([^\r\n]*)$", ini_text, re.M):
        name, donor, *display = value.split(":", 2)
        m = re.search(rf"^Slot{n}Outfits\s*=\s*([^\r\n]*)$", ini_text, re.M)
        outfits = []
        for item in (m.group(1).split("|") if m else []):
            on, _, folder = item.partition(":")
            if on:
                outfits.append({"name": on, "folder": folder})
        out.append({"name": name.strip(), "donor": donor.strip(), "display": (display[0] if display else name).strip(),
                    "outfits": outfits})
    return out


if __name__ == "__main__":  # python slots_json.py --heights | migration: python slots_json.py <ini with [CarSlots]>
    import sys
    if sys.argv[1:] == ["--heights"]:
        slots = load()
        for sl in slots:
            h = chara_height(sl["outfits"])
            if h:
                sl["height"] = h
        save(slots)
        print(f"{PATH}: heights for {sum(1 for x in slots if x.get('height'))} of {len(slots)} slots")
        print(" ".join(f"{x['name']}={x.get('height')}" for x in slots))
        sys.exit(0)
    s = from_ini(Path(sys.argv[1]).read_text(encoding="utf-8"))
    save(s)
    print(f"{PATH}: {len(s)} slots, {sum(len(x['outfits']) for x in s)} outfits")
