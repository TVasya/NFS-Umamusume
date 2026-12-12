"""
make_slot_geometry.py - the GEOMETRY.BIN of an Uma car slot: the donor car's file with every model removed and one
added, <SLOT>_BASE_A (a box her size with her icon, texture <SLOT>_MISC from make_slot_textures.py).

The slot is the Uma's physics / collision proxy and UmaNFS draws her itself (and hides the box); the box gives the
car a render box (none = NaN shadow grid, huge fps drop) and players without UmaNFS something to see. The
collision pack (0x80034020, loaded whole from the place the list info names) is kept as it is (the copied parts
name the donor's volumes). Built locally from the user's own game files, never shipped.

Layout rules (Ug2Online tools/carrename.py, tested there in game): solid list first, a null chunk, then HEADER_WRAP;
the object tables tbl_%8 / tbl_%24 list every object; list info +0x0C = object count, +0x68/+0x6C = file offset and
size of the collision block.

Usage: python make_slot_geometry.py <game dir> <donor> <slot name> <out GEOMETRY.BIN> [<her height, m>]
       with a height the donor's collision is replaced by one of her size (Uma master.mdb chara_data.scale / 100)
       without it the donor's volumes are kept, renamed after the slot (COROLLA_CV -> UWEEK_CV)
       e.g. python make_slot_geometry.py "K:\\Need for Speed Underground 2 Online" COROLLA UWEEK
            package\\Scripts\\NFSUmaData\\UWEEK\\UG2\\GEOMETRY.BIN 1.58
"""

import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import geom_layout as cr  # noqa: E402  (session 38: carrename's layout helpers copied; NFSUG2ModdingTools on the path)
g = cr.g
import nfsu2_cv as cv  # noqa: E402

LIST_INFO_COUNT = 0x0C


def main():
    if len(sys.argv) not in (5, 6):
        raise SystemExit(__doc__)
    make(sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], float(sys.argv[5]) if len(sys.argv) == 6 else 0.0)


def make(game, donor, name, out, height=0.0):
    """The slot's GEOMETRY.BIN at out (height in m: her own collision; 0: the donor's, renamed). RuntimeError on
    failure (the player's extractor calls this in its process, session 38)."""
    donor, name = donor.upper(), name.upper()
    src = os.path.join(game, "CARS", donor, "GEOMETRY.BIN")
    if not os.path.isfile(src):
        raise RuntimeError(f"no donor geometry {src}")
    with open(src, "rb") as f:
        chunks = g.parse_geometry(f.read())
    sl = cr.solid_list(chunks)
    hw = sl.find(g.HEADER_WRAP)

    removed = sum(1 for c in sl.children if c.id == g.SOLID_OBJECT)
    sl.children = [c for c in sl.children if c.id != g.SOLID_OBJECT]
    hw.find(g.LIST_TBL_8).data = b""
    hw.find(g.LIST_TBL_24).data = b""
    li = hw.find(g.LIST_INFO)
    d = bytearray(li.data)
    struct.pack_into("<I", d, LIST_INFO_COUNT, 0)
    li.data = bytes(d)
    add_base_cube(sl, name, height or 1.6)

    if height:  # the collision sized like her instead of the donor car
        replace_collision(chunks, sl, name, height)
        return finish(chunks, sl, out, removed, src)

    # the collision volumes are named after the slot (COROLLA_CV -> UWEEK_CV): the slot's DBM.bin names them in its
    # CV attribute (Vasya's layout, 2026-11-10). Header: hash right before the name (Ug2Online carrename.py).
    for pack in (c for c in chunks if c.id == cr.CV_PACK):
        for c in pack.children:
            if c.id != cr.CV_HEADER:
                continue
            d = bytearray(c.data)
            at = d.find(donor.encode())
            if at < 4:
                continue
            end = d.index(b"\0", at)
            field = end - at
            while end < len(d) and d[end] == 0:
                end += 1
                field += 1
            old = d[at:d.index(b"\0", at)].decode("latin-1")
            new = name + old[len(donor):]
            if len(new) >= field:
                raise RuntimeError(f"collision name {new} does not fit its {field}-byte field")
            struct.pack_into("<I", d, at - 4, cr.h32(new))
            cr.put_name(d, at, field, new)
            c.data = bytes(d)
            print(f"collision {old} -> {new}")
    return finish(chunks, sl, out, removed, src)


# Her collision, made from scratch (Ug2 New Ctk nfsu2_cv: convex hull cloud, the game's limits checked there). Car
# space: x forward, y side, z up, z 0 = the ground (COROLLA_CV: x -2.08..2.22, y +-0.84, z 0.41..1.36 - roof at the
# real car's height). Hers: an upright rounded prism, rings of 8 points (ellipse depth x width) at the bottom, waist,
# shoulders and head, a point on top; bottom kept off the road like the donor's (0.41) so it never scrapes.
# metres. 0.55 x 0.45 (her body) let her slip through walls at speed and fall out of the world (Vasya 2026-11-10):
# a stride long and wider, so a physics step at race speed can't cross it.
WIDTH, DEPTH, BOTTOM = 0.8, 1.2, 0.35


def her_cloud(height):
    pts = []
    rings = ((BOTTOM, 0.8), (BOTTOM + 0.35 * (height - BOTTOM), 1.0), (height - 0.35, 1.0), (height - 0.12, 0.6))
    for z, k in rings:
        for i in range(8):
            a = math.pi * 2 * i / 8 + math.pi / 8
            pts.append((DEPTH / 2 * k * math.cos(a), WIDTH / 2 * k * math.sin(a), z))
    pts.append((0.0, 0.0, height))
    return pts


def add_base_cube(sl, name, height):
    """<SLOT>_BASE_A: a box her size (car space x forward, y side, z up) showing <SLOT>_MISC (her icon) on every face,
    both windings. The slot's BASE part names it (dbm.make), so CarRenderInfo always gets a real box at creation (an
    empty one makes the car's shadow grid NaN: re/ug2/NOTES.md). UmaNFS hides it; players without UmaNFS (Ug2Online)
    see it instead of nothing."""
    import nfsu2_writer as w
    x, y, z0, z1 = DEPTH / 2, WIDTH / 2, BOTTOM, height
    faces = (  # 4 corners each, counter-clockwise from outside, normal
        (((x, -y, z0), (x, y, z0), (x, y, z1), (x, -y, z1)), (1, 0, 0)),
        (((-x, y, z0), (-x, -y, z0), (-x, -y, z1), (-x, y, z1)), (-1, 0, 0)),
        (((x, y, z0), (-x, y, z0), (-x, y, z1), (x, y, z1)), (0, 1, 0)),
        (((-x, -y, z0), (x, -y, z0), (x, -y, z1), (-x, -y, z1)), (0, -1, 0)),
        (((x, -y, z1), (x, y, z1), (-x, y, z1), (-x, -y, z1)), (0, 0, 1)),
        (((-x, -y, z0), (-x, y, z0), (x, y, z0), (x, -y, z0)), (0, 0, -1)),
    )
    uvs = ((0, 1), (1, 1), (1, 0), (0, 0))
    verts, idx = [], []
    for corners, n in faces:
        b = len(verts)
        verts += [g.Vertex(pos=c, normal=n, color=0xFFFFFFFF, uv=uv) for c, uv in zip(corners, uvs)]
        idx += [b, b + 1, b + 2, b, b + 2, b + 3, b, b + 2, b + 1, b, b + 3, b + 2]  # both windings
    obj = w.new_object(f"{name}_BASE_A", verts, idx, texture_hash=cr.h32(f"{name}_MISC"))
    chunk = g.parse_chunks(w._object_block(obj))[0]
    sl.children.append(chunk)
    hw = sl.find(g.HEADER_WRAP)
    t8, t24 = hw.find(g.LIST_TBL_8), hw.find(g.LIST_TBL_24)
    t8.data += struct.pack("<II", obj.hash, 0)
    size = 8 + chunk.size()
    t24.data += struct.pack(cr.TBL24, obj.hash, 0, size, size, 0, 0)  # offset set in finish()
    li = hw.find(g.LIST_INFO)
    d = bytearray(li.data)
    struct.pack_into("<I", d, LIST_INFO_COUNT, struct.unpack_from("<I", d, LIST_INFO_COUNT)[0] + 1)
    li.data = bytes(d)
    print(f"model {obj.name}: {len(verts)} vertices, texture {name}_MISC")


def replace_collision(chunks, sl, name, height):
    clouds = [cv.build_cloud_payloads(n, her_cloud(height))
              for n in (f"{name}_CV", f"{name}_W01_CV", f"{name}_W02_CV", f"{name}_W03_CV", f"{name}_W04_CV")]
    at = next(i for i, c in enumerate(chunks) if c.id == cr.CV_PACK)
    # the block's chunks are 0x10-aligned by absolute file offset: phase from where it will land (after the solid list)
    blob = cv.assemble_cv_block(clouds, base_offset=0)
    chunks[at] = g.parse_chunks(blob)[0]
    print(f"collision: {len(clouds)} clouds, {len(her_cloud(height))} points, {WIDTH} x {DEPTH} m, "
          f"z {BOTTOM}..{height} m")


def finish(chunks, sl, out, removed, src):
    hw = sl.find(g.HEADER_WRAP)
    chunks = cr.stock_layout(chunks)
    t = hw.find(g.LIST_TBL_24)
    if t.data:  # the base box: its table entry points at its place in the file
        places = cr.object_places(chunks)
        t.data = b"".join(struct.pack(cr.TBL24, e[0], *places[e[0]], places[e[0]][1], e[4], e[5])
                          for e in struct.iter_unpack(cr.TBL24, t.data))
    li = hw.find(g.LIST_INFO)
    d = bytearray(li.data)
    struct.pack_into("<II", d, cr.INFO_RESIDENT, *cr.resident_block(chunks, sl))
    li.data = bytes(d)
    if not cr.check_resident(chunks, sl):
        raise RuntimeError("list info does not name the collision block's place")
    if chunks[0] is not sl or len(sl.children) < 2 or sl.children[1].id != g.HEADER_WRAP:
        raise RuntimeError("HEADER_WRAP must be the second chunk of the solid list")

    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    data = g.serialize_chunks(chunks)
    with open(out, "wb") as f:
        f.write(data)
    print(f"{out}: {removed} models removed, {len(data)} bytes (donor {os.path.getsize(src)})")


if __name__ == "__main__":
    main()
