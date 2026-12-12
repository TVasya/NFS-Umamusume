"""catalog.py - the Uma slots from the player's own master.mdb (session 38; was the premade config/slots.json).

The Japanese client has more Umas than Global (~130 against 84), so the catalog is made on the player's PC:
  umas(m)                  every Uma with outfits of her own (dress_data chara_id 1..8999, body_type >= 100)
  slot_names(m)            chara id -> slot name: the shipped table data/slot_names.json (the 84 Global slots, the
                           same name on every PC: saves and Ug2Online name cars by it), else the rule below
  entry(m, chara, slot, folders, names)  her catalog entry (the slots.json record) from the outfit folders built
  order(entries)           slot order: the table's first, then new Umas by chara id (the game's car types follow it)

Rule for an Uma not in the table (was port_all.slot_names): U + her last name word (letters only, Special Week ->
UWEEK) when it has 3+ letters, else U + all her name's letters; cut to 13 characters (CTI geometry path), a digit
added when taken. It runs over every Uma of the master in chara id order, never only the player's selection, so a
name never depends on which Umas were picked.

Names (display, outfit names: ASCII after clean(), DBM DebugName / ini / the logo font): the master's text when it
has no Japanese characters (Global); else the English text_data translation UmaViewer uses (hachimi-tl-en text_data_dict.json, downloaded into
<work>\\names, the last download reused offline); else U<chara id> / Outfit <dress id>.
"""
import json
import re
import urllib.request
from pathlib import Path

PY = Path(__file__).resolve().parent
TABLE = PY / "data" / "slot_names.json"
DONOR = "COROLLA"
NAMES_URL = "https://raw.githubusercontent.com/UmaTL/hachimi-tl-en/refs/heads/main/localized_data/text_data_dict.json"
CHARA, DRESS = 6, 14  # text_data categories


def clean(name, uma):
    """ASCII only, "<Uma>'s " dropped (was make_slot.clean)."""
    name = name.replace(f"{uma}'s ", "")
    name = "".join(c if 32 <= ord(c) < 127 and c not in ":|" else " " for c in name)
    return re.sub(r" +", " ", name).strip()


def latin(s):
    """Text a player of the Global client reads: no Japanese / Chinese characters (Global's names have accents and
    curly quotes, e.g. Succes etoile with accents; clean() turns those into spaces as make_slot always did)."""
    return bool(s) and not any(0x3000 <= ord(c) <= 0x9FFF or 0xF900 <= ord(c) <= 0xFAFF or 0xFF00 <= ord(c) <= 0xFFEF
                               for c in s)


def catalog_text(s):
    """Something left after clean() (a name all in symbols would give an empty DebugName / logo)."""
    return bool(clean(s, "\0"))


class Names:
    """English text for text_data (category, index). force_dict: ignore the master's text (tests of the JP path)."""
    def __init__(self, m, work=None, force_dict=False):
        self.m, self.work, self.force = m, Path(work) if work else None, force_dict
        self._dict = None

    def master(self, cat, index):
        r = self.m.execute("select text from text_data where category=? and `index`=?", (cat, index)).fetchone()
        return r[0] if r else None

    def english_dict(self):
        if self._dict is None:
            self._dict = {}
            dst = self.work / "names" / "text_data_dict.json" if self.work else None
            try:
                with urllib.request.urlopen(urllib.request.Request(NAMES_URL, headers={"User-Agent": "NFSUma-extractor"}),
                                            timeout=60) as r:
                    raw = r.read()
                json.loads(raw)
                if dst:
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    dst.write_bytes(raw)
            except Exception:  # noqa: BLE001 - offline: the last download, else none
                raw = dst.read_bytes() if dst and dst.exists() else b"{}"
            self._dict = json.loads(raw)
        return self._dict

    def get(self, cat, index):
        t = None if self.force else self.master(cat, index)
        if latin(t):
            return t
        t = self.english_dict().get(str(cat), {}).get(str(index))
        return t if latin(t) and catalog_text(t) else None

    def uma(self, chara):
        return self.get(CHARA, chara) or f"U{chara}"

    def dress(self, dress):
        return self.get(DRESS, dress) or f"Outfit {dress}"


def umas(m):
    return [c for (c,) in m.execute("select distinct chara_id from dress_data where chara_id > 0 and chara_id < 9000 "
                                    "and body_type >= 100 order by chara_id")]


def table():
    return [(int(c), s) for c, s in json.loads(TABLE.read_text(encoding="utf-8"))]


def rule_name(uma, taken):
    words = [re.sub(r"[^A-Za-z]", "", w).upper() for w in uma.split()] or [""]
    base = "U" + (words[-1] if len(words[-1]) >= 3 else "".join(words))
    base = base[:13]
    name, k = base, 2
    while name in taken or len(name) < 2:
        name = base[:12] + str(k); k += 1
    return name


def slot_names(m, names, have=None):
    """chara id -> slot name for every Uma of the master. have: chara id -> name already given (table by default)."""
    have = dict(table() if have is None else have)
    taken = set(have.values())
    out = {}
    for c in umas(m):
        if c in have:
            out[c] = have[c]
            continue
        out[c] = rule_name(names.uma(c), taken)
        taken.add(out[c])
    return out


def own_dresses(m, chara):
    """(dress id, outfit folder) of her own outfits, by dress id."""
    return [(d, f"chara_{chara}_{sub:02d}") for d, sub in m.execute(
        "select id, body_type_sub from dress_data where chara_id=? and body_type >= 100 order by id", (chara,))]


def entry(m, chara, slot, folders, names):
    """The slots.json record of an Uma from her built outfit folders: own by dress id, then shared by dress id."""
    uma = names.uma(chara)
    own_ids = {f: d for d, f in own_dresses(m, chara)}
    own, shared = [], []
    for f in folders:
        sub = f.split("_")[2]
        if sub.startswith("g"):
            shared.append((int(sub[1:]), f))
        else:
            own.append((own_ids.get(f, 10 ** 9), f))
    outfits = [{"name": clean(names.dress(d) if d < 10 ** 9 else f"Outfit {f}", uma), "folder": f}
               for d, f in sorted(own) + sorted(shared)]
    e = {"name": slot, "donor": DONOR, "display": clean(uma, "\0")}
    r = m.execute("select scale from chara_data where id=?", (chara,)).fetchone()
    if r and r[0]:
        e["height"] = int(r[0])  # cm; the ASI scales her by height / 160.7529
    e["outfits"] = outfits
    return e


def expected(m, meta, chara):
    """Outfit folders she must get: all her own + the generic ones her body shape has (make_generic_outfits.plan).
    -> (folders, generic dress ids, bundles of those generic outfits not downloaded)."""
    import make_generic_outfits
    gen, _ = make_generic_outfits.plan(chara, m, meta)
    return ([f for _, f in own_dresses(m, chara)] + [g["name"] for g in gen], [str(g["dress"]) for g in gen],
            [n for g in gen for n in g["need"]])


def write_slot(m, chara, slot, folders, names, out, game):
    """Her slot files in out (<work>\\slots\\<SLOT>): slot.json (catalog entry), DBM.bin, GEOMETRY.BIN (donor's
    collision replaced by one her height, from the player's UG2) and SECONDARY_LOGO_<SLOT>.dds (her name, packed
    into UmaUG2_FE.BIN at install). TEXTURES.BIN (her icon) comes from the icon step."""
    import dbm
    import make_logos
    import make_slot_geometry
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    e = entry(m, chara, slot, folders, names)
    dbm.write(str(out / "DBM.bin"), dbm.make(slot, [o["name"] for o in e["outfits"]]))
    import contextlib
    import io
    with contextlib.redirect_stdout(io.StringIO()):  # its report lines would break extract.py --json
        make_slot_geometry.make(str(game), DONOR, slot, str(out / "GEOMETRY.BIN"), e.get("height", 160) / 100)
    (out / f"SECONDARY_LOGO_{slot}.dds").write_bytes(make_logos.logo_dds(e["display"])[0])
    (out / "slot.json").write_text(json.dumps(e, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    return e


def chara_of(e):
    for o in e["outfits"]:
        mm = re.match(r"chara_(\d+)_", o.get("folder") or "")
        if mm:
            return int(mm.group(1))
    return None


def order(entries):
    pos = {s: i for i, (_, s) in enumerate(table())}
    return sorted(entries, key=lambda e: (pos.get(e["name"], len(pos)), chara_of(e) or 0, e["name"]))
