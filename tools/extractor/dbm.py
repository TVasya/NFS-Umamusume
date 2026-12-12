"""DBM.bin: one car's DBModelParts in Binary's own export format (Binary: DBModelPart Serialize / Deserialize,
Nikki Support.Underground2), so it can be edited in Binary and loaded by UmaNFS as it is.

File: SerializationHeader {u32 id 'gMpB' 0x42704D67, u32 size = array length + 12, u32 game (3 = UG2), u32 BinHash(manager
name)} + u32 array length + array. Array = RAWW (16 B: 'RAWW', u32 1|0x1000, u32 data size, u32 data size + 16) + data:
  cstr collection name, i32 part count, per part:
    i32 attribute count, cstr PartLabel, cstr DebugName, u8 CarPartGroupID, u16 UpgradeGroupID,
    LodStruct: u8 Exists; if 1: u8 Templated, u8 ConcatenatorExists [cstr], 8 x u8 GeometryNLodXExists, then a cstr
               per existing one (0A 0B 0C 0D 1A 1B 1C 1D),
    attributes: u32 key + value by the key's type (dbm_keys.py): Boolean u8, Integer i32, Floating f32, Key cstr,
               String u8 exists [cstr]; unknown key = Custom: cstr name, i32 type, value of that type.

  python dbm.py dump <DBM.bin>                         print it
  python dbm.py make <out DBM.bin> <SLOT> <outfit name>... generate a slot's DBM (see make())"""
import struct, sys
from dbm_keys import KEYS

MAGIC, GAME_UG2 = 0x42704D67, 3
MANAGER = "DBModelParts"
GEOMS = ("Geometry0LodA", "Geometry0LodB", "Geometry0LodC", "Geometry0LodD",
         "Geometry1LodA", "Geometry1LodB", "Geometry1LodC", "Geometry1LodD")
TYPES = {"Boolean": 0, "Integer": 1, "Floating": 2, "String": 3, "Key": 4}  # Custom's i32 type (CarPartAttribType order)

# PartUnderground2 (byte) values used here; the full enum is in Binary (Reflection/Enum/PartID/PartUnderground2.cs)
GROUP = {"BASE": 0, "BODY": 5, "DAMAGE_FRONT": 32, "CV": 68}


def bin_hash(s):
    h = 0xFFFFFFFF
    for c in s.encode("latin-1"):
        h = (h * 33 + c) & 0xFFFFFFFF
    return h


class R:
    def __init__(self, b): self.b, self.p = b, 0
    def take(self, fmt):
        v = struct.unpack_from("<" + fmt, self.b, self.p); self.p += struct.calcsize("<" + fmt)
        return v[0] if len(v) == 1 else v
    def cstr(self):
        e = self.b.index(b"\0", self.p); s = self.b[self.p:e].decode("utf-8"); self.p = e + 1
        return s


def read_value(r, typ):
    if typ == "Boolean": return r.take("B")
    if typ == "Integer": return r.take("i")
    if typ == "Floating": return r.take("f")
    if typ == "Key": return r.cstr()
    if typ == "String": return r.cstr() if r.take("B") else None
    raise ValueError(f"attribute type {typ} not handled")


def read(path):
    b = open(path, "rb").read()
    magic, size, game, mgr, alen = struct.unpack_from("<5I", b, 0)
    if magic != MAGIC: raise ValueError("not a Binary export (gMpB)")
    raw = b[20:20 + alen]
    if raw[:4] != b"RAWW": raise ValueError("compressed export: only RAWW (stored) is handled")
    r = R(raw[16:16 + struct.unpack_from("<I", raw, 8)[0]])
    coll = {"name": r.cstr(), "game": game, "parts": []}
    for _ in range(r.take("i")):
        n = r.take("i")
        p = {"label": r.cstr(), "debug": r.cstr(), "group": r.take("B"), "upgrade": r.take("H"), "lod": None, "attrs": []}
        if r.take("B"):  # LodStruct exists
            lod = {"templated": r.take("B"), "concat": r.cstr() if r.take("B") else None}
            flags = [r.take("B") for _ in GEOMS]
            for g, f in zip(GEOMS, flags):
                lod[g] = r.cstr() if f else None
            p["lod"] = lod
        for _ in range(n):
            key = r.take("I")
            if key in KEYS:
                name, typ = KEYS[key]
                p["attrs"].append((key, typ, read_value(r, typ)))
            else:  # Custom
                name = r.cstr(); t = r.take("i")
                typ = {v: k for k, v in TYPES.items()}.get(t)
                p["attrs"].append((key, typ, read_value(r, typ), name))
        coll["parts"].append(p)
    if r.p != len(r.b): raise ValueError(f"{len(r.b) - r.p} bytes left over")
    return coll


def write(path, coll):
    d = bytearray()
    cs = lambda s: d.extend(s.encode("utf-8") + b"\0")
    cs(coll["name"]); d += struct.pack("<i", len(coll["parts"]))
    for p in coll["parts"]:
        d += struct.pack("<i", len(p["attrs"])); cs(p["label"]); cs(p["debug"])
        d += struct.pack("<BH", p["group"], p["upgrade"])
        lod = p.get("lod")
        d += struct.pack("<B", 1 if lod else 0)
        if lod:
            d += struct.pack("<BB", lod.get("templated", 0), 1 if lod.get("concat") is not None else 0)
            if lod.get("concat") is not None: cs(lod["concat"])
            d += bytes(1 if lod.get(g) is not None else 0 for g in GEOMS)
            for g in GEOMS:
                if lod.get(g) is not None: cs(lod[g])
        for a in p["attrs"]:
            key, typ, val = a[:3]
            d += struct.pack("<I", key)
            if key not in KEYS:
                cs(a[3]); d += struct.pack("<i", TYPES[typ])
            if typ == "Boolean": d += struct.pack("<B", val)
            elif typ == "Integer": d += struct.pack("<i", val)
            elif typ == "Floating": d += struct.pack("<f", val)
            elif typ == "Key": cs(val)
            elif typ == "String":
                d += struct.pack("<B", 0 if val is None else 1)
                if val is not None: cs(val)
            else: raise ValueError(typ)
    raw = b"RAWW" + struct.pack("<III", 0x1001, len(d), len(d) + 16) + bytes(d)
    body = struct.pack("<I", len(raw)) + raw
    out = struct.pack("<4I", MAGIC, len(body) + 8, coll.get("game", GAME_UG2), bin_hash(MANAGER)) + body
    open(path, "wb").write(out)


def make(slot, outfits):
    """A slot's parts as Vasya laid them out (2026-11-10): BASE (model <SLOT>_BASE_A since 2026-11-15), KIT00_BODY (collision attribute CV = <SLOT>_CV),
    one DAMAGE_FRONT part per outfit (no models: LodStruct off; the name shown in the list = DebugName, no
    LANGUAGEHASH), and the CV part with the <SLOT>_CV model."""
    parts = [  # BASE and KIT00_BODY as in COROLLA's (renamed), upgrade group 0x100
        # BASE's model as COROLLA's (read from the game, 2026-11-15): templated, concatenator "_BASE", LOD A "" ->
        # <SLOT>_BASE_A = the box with her icon (make_slot_geometry.py). Without a model the car's render box stays
        # empty and its shadow grid goes NaN (huge fps drop, re/ug2/NOTES.md).
        {"label": f"{slot}_BASE", "debug": "BASE KIT00", "group": GROUP["BASE"], "upgrade": 0x100,
         "lod": {"templated": 1, "concat": "_BASE", "Geometry0LodA": ""}, "attrs": []},
        {"label": f"{slot}_KIT00_BODY", "debug": "STOCK BODY", "group": GROUP["BODY"], "upgrade": 0x100, "lod": None,
         "attrs": [(0x4B8, "Key", f"{slot}_CV"), (0x4732DA07, "Key", "KIT00_BODY")]},
    ]
    for i, name in enumerate(outfits):
        parts.append({"label": f"{slot}_OUTFIT_{i:02d}", "debug": name, "group": GROUP["DAMAGE_FRONT"], "upgrade": 0,
                      "lod": None, "attrs": []})
    parts.append({"label": f"{slot}_CV", "debug": "ColVol KIT00", "group": GROUP["CV"], "upgrade": 0,
                  "lod": {"templated": 0, "concat": None, "Geometry0LodA": f"{slot}_CV"}, "attrs": []})
    return {"name": slot, "game": GAME_UG2, "parts": parts}


def dump(coll):
    print(f"collection {coll['name']} (game {coll['game']}), {len(coll['parts'])} parts")
    for p in coll["parts"]:
        print(f"  {p['label']:<24} debug {p['debug']!r:<16} group {p['group']:3} upgrade {p['upgrade']}")
        if p["lod"]: print(f"    lod {p['lod']}")
        for a in p["attrs"]:
            print(f"    {KEYS.get(a[0], (a[3] if len(a) > 3 else '?',))[0]} ({a[0]:08X}, {a[1]}) = {a[2]!r}")


if __name__ == "__main__":
    if sys.argv[1] == "dump":
        dump(read(sys.argv[2]))
    elif sys.argv[1] == "make":
        write(sys.argv[2], make(sys.argv[3], sys.argv[4:]))
        dump(read(sys.argv[2]))
