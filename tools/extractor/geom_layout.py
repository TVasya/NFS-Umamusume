"""geom_layout.py - GEOMETRY.BIN layout helpers for make_slot_geometry.py, copied (session 38) from Ug2Online
tools/carrename.py (Vasya's, tested there in game) so the player's extractor needs only NFSUG2ModdingTools' plain
modules (nfsu2_geom, nfsu2_cv, nfsu2_writer, nfsu2_jdlz), not Ug2Online and carrename's other imports.

Rules: solid list first, a null chunk, then HEADER_WRAP; objects and top-level chunks on 0x80 boundaries; tbl_%24 gives
each object's place in the file; list info +0x68/+0x6C = file offset and size of the collision block loaded whole.
"""
import struct

import paths
paths.use_codecs()
import nfsu2_geom as g  # noqa: E402

h32 = g.bin_hash
CV_PACK, CV_HEADER = 0x80034020, 0x00039200
TBL24 = "<IIIIII"      # object hash, file offset, size in the file, unpacked size, flags (0x100 = JDLZ), 0
INFO_RESIDENT = 0x68    # list info (0x134002): u32 file offset + u32 size of the part loaded whole (collision)


def put_name(buf, off, size, text):
    b = text.encode("latin-1")[:size - 1]
    buf[off:off + size] = b + b"\0" * (size - len(b))


def solid_list(chunks):
    """The solid list: SOLID_LIST (0x80134000) in a stock file; cartoolkit writes its compressed list with
    the id 0x80134001 (= HEADER_WRAP's) and every object as a JDLZ blob."""
    for c in chunks:
        if c.is_container and c.find(g.HEADER_WRAP) is not None:
            return c
    raise RuntimeError("no solid list in the geometry")


def object_places(chunks):
    """File offset and size (with its chunk header) of every object as the chunks would be written."""
    places, off = {}, 0
    for top in chunks:
        if top.is_container and top.find(g.HEADER_WRAP) is not None:
            o = off + 8
            for c in top.children:
                if c.id == g.SOLID_OBJECT:
                    places[struct.unpack_from("<I", c.find(g.OBJ_HEADER).data, 0x10)[0]] = (o, 8 + c.size())
                o += 8 + c.size()
        off += 8 + top.size()
    return places


def pad_chunk(off):
    """A null chunk at off after which the next chunk starts on a 0x80 boundary."""
    return g.Chunk(id=0, data=b"\0" * ((-(off + 8)) % 0x80))


def stock_layout(chunks):
    """Objects unpacked and laid out as in a stock file: SOLID_LIST id, every object and every top-level chunk on a
    0x80 boundary. The old padding is dropped."""
    out, off = [], 0
    for top in (c for c in chunks if c.id != 0):
        if off % 0x80:
            p = pad_chunk(off)
            out.append(p)
            off += 8 + p.size()
        if top.is_container and top.find(g.HEADER_WRAP) is not None:
            top.id = g.SOLID_LIST
            # the game's header locator (0x48B410) skips the chunk right after the list's own header and takes the
            # next one as HEADER_WRAP: a null chunk must stay first (stock and cartoolkit have one)
            kids, o = [g.Chunk(id=0, data=b"")], off + 16
            for c in (c for c in top.children if c.id != 0):
                if c.id == g.SOLID_OBJECT and o % 0x80:
                    p = pad_chunk(o)
                    kids.append(p)
                    o += 8 + p.size()
                kids.append(c)
                o += 8 + c.size()
            top.children = kids
        out.append(top)
        off += 8 + top.size()
    return out


def resident_block(chunks, sl):
    """File offset and size of the top-level chunks after the solid list (the collision pack 0x80034020)."""
    off, start, end, after = 0, None, None, False
    for top in chunks:
        if top is sl:
            after = True
        elif after and top.id != 0:
            if start is None:
                start = off
            end = off + 8 + top.size()
        off += 8 + top.size()
    return (start, end - start) if start is not None else (0, 0)


def check_resident(chunks, sl):
    info = sl.find(g.HEADER_WRAP).find(g.LIST_INFO).data
    return struct.unpack_from("<II", info, INFO_RESIDENT) == resident_block(chunks, sl)
