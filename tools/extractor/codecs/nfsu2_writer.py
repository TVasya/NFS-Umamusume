"""
nfsu2_writer.py — writer / compiler for NFS Underground 2 GEOMETRY.BIN.

Builds a game-loadable (uncompressed) solid-list geometry file from decoded
SolidObjects. It is position-aware: alignment padding is computed from the
running absolute file offset, exactly like the game's AlignReader, and
container sizes are backpatched after their children are emitted.

Correctness contract (see test): rebuilding the vanilla GEOMETRY.BIN from its
own decoded model reproduces it BYTE-FOR-BYTE. Once that holds, swapping in new
mesh data (positions / uvs / colors / indices / materials) yields valid files.

For fields whose meaning is not yet reversed (assorted "blank"/unknown header
and descriptor dwords), the writer reuses the decoded raw bytes and patches only
the fields it understands (counts, bounds, hash, name, transform). A from-scratch
compile therefore borrows a template object's header/descriptor for those slots.
"""

import struct
from typing import List, Optional

import base64

import nfsu2_geom as g
from nfsu2_geom import (
    SolidObject, Material, Vertex,
    SOLID_LIST, HEADER_WRAP, LIST_INFO, LIST_TBL_8, LIST_TBL_24, PAD0,
    SOLID_OBJECT, OBJ_HEADER, TEX_HASHES, LIGHT_MATERIALS, POS_MARKERS,
    PLATFORM, DESCRIPTOR, VERTEX_BUFFER, SHADING_GROUPS, INDEX_BUFFER,
)


# ---------------------------------------------------------------------------
# Embedded known-good template (from vanilla 4DR_SEDAN02 BODY_A, a car body
# part proven to load & render in-game). Supplies the not-yet-reversed
# "blank"/unknown header & descriptor fields; everything meaningful (hash,
# name, counts, bounds, transform, material) is patched per-object. Transform
# is forced to identity since exported mesh coords are already final.
# ---------------------------------------------------------------------------
_TMPL_HEADER = base64.b64decode(
    "AAAAAAAAAAAAAAAAFgBAAKLhoQ3gAQAAAAQFAAAAAAAS7xbAZZuLv/4nN7wAAAAAJcMVQGWbiz8"
    "Uu5M/AAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAA"
    "AAAAAAAAAAAAAAAAAgD8AAAAAAAAAAIDlDgCA5Q4AAAAAAIsXP0GiwiBCAAAAAAAAAAA0RFJfU0"
    "VEQU4wMl9CT0RZX0EAAAAAAAAAAAAA")
_TMPL_DESCRIPTOR = base64.b64decode(
    "AAAAAAAAAAAQAAAAgMEAAAYAAAAAAAAAAAAAAAAAAAAAAAAA4AEAAAAAAAAAAAAAAAAAAHwCAAAA"
    "AAAAAAAAAAAAAAA=")
_TMPL_LIGHT = base64.b64decode(
    "vuzgGQAAAAA8RckSAAAAAEq2DAEAAAAANEy/UgAAAAApw/gfAAAAAA==")
_TMPL_MAT_SHADER_INDEX = 0
_TMPL_MAT_FLAGS = 0x4180

# WORLD-shader (prelit) template, harvested from the vanilla GLOBALB debug
# cube (STD_CUBE). World solids differ from cars in exactly four ways:
# header flags 0x0000 (not 0x40), NO light-materials table, shading-group
# shader_index 0xFF / flags 0x0, and 24-byte vertices (pos+color+uv — the
# lighting is baked into the vertex colors).
_WORLD_HEADER = base64.b64decode(
    "AAAAAAAAAAAAAAAAFgAAAKiVcwwMAAAAAAEAAAAAAABcjwK/XI8CvwrXI7wAAAAAXI8CP1yPAj+"
    "uR4E/AAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAA"
    "AAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAIDlDgCA5Q4AAAAAAKrVhz8H7TRBAAAAAAAAAABTVERfQ"
    "1VCRQAAAAAAAAAAAAAAAAAAAAAAAAAA")
_WORLD_DESCRIPTOR = base64.b64decode(
    "AAAAAAAAAAAQAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAAAAAADAAAAAAAAAAAAAAAAAAAABgAAAA"
    "AAAAAAAAAAAAAAAA=")
_WORLD_MAT_SHADER_INDEX = 0xFF      # "no shader" sentinel (no light materials)
_WORLD_MAT_FLAGS = 0x0
_WORLD_STRIDE = 24


def default_template() -> SolidObject:
    """A self-contained SolidObject usable as the `template` for new_object()."""
    o = SolidObject()
    o.raw_header = _TMPL_HEADER
    o.raw_descriptor = _TMPL_DESCRIPTOR
    o.raw_light_mats = _TMPL_LIGHT
    o.transform = struct.unpack_from("<16f", _TMPL_HEADER, 64)
    o.flags = struct.unpack_from("<H", _TMPL_HEADER, 14)[0]   # 0x40 (all car parts)
    o.materials = [Material(
        bounds_min=(0, 0, 0), bounds_max=(0, 0, 0), num_indices=0,
        texture_index=0, shader_index=_TMPL_MAT_SHADER_INDEX, d=(0, 0, 0, 0),
        index_offset=0, flags=_TMPL_MAT_FLAGS)]
    return o


def world_template() -> SolidObject:
    """Template for WORLD-shader (prelit) solids — see _WORLD_HEADER notes."""
    o = SolidObject()
    o.raw_header = _WORLD_HEADER
    o.raw_descriptor = _WORLD_DESCRIPTOR
    o.raw_light_mats = b""
    o.stride = _WORLD_STRIDE
    o.transform = struct.unpack_from("<16f", _WORLD_HEADER, 64)   # identity
    o.flags = struct.unpack_from("<H", _WORLD_HEADER, 14)[0]      # 0x0000
    return o


# ---------------------------------------------------------------------------
# Position-aware chunk emitter
# ---------------------------------------------------------------------------
class Emitter:
    def __init__(self):
        self.buf = bytearray()

    def pos(self) -> int:
        return len(self.buf)

    def raw(self, b: bytes):
        self.buf += b

    def leaf(self, chunk_id: int, payload: bytes, align: int = 1,
             fill: int = 0x11):
        """Emit a leaf chunk. `align` aligns the *body* to the given boundary
        by inserting leading padding (counted in the chunk size), matching the
        game's AlignReader on the absolute stream position. Aligned data chunks
        in real files pad with 0x11 (not 0x00), so that is the default fill."""
        body_pos = self.pos() + 8
        pad = (align - (body_pos % align)) % align
        self.buf += struct.pack("<II", chunk_id, pad + len(payload))
        self.buf += bytes([fill]) * pad
        self.buf += payload

    def null(self, size: int):
        """Emit a null (id=0) chunk carrying `size` bytes of zero padding."""
        self.buf += struct.pack("<II", 0, size)
        self.buf += b"\x00" * size

    def pad_to(self, align: int):
        """Emit a null chunk sized so the NEXT chunk header lands on an
        `align` boundary."""
        after_hdr = self.pos() + 8
        self.null((align - (after_hdr % align)) % align)

    class _Container:
        def __init__(self, em, chunk_id):
            self.em = em
            self.chunk_id = chunk_id

        def __enter__(self):
            self.start = self.em.pos()
            self.em.buf += struct.pack("<II", self.chunk_id, 0)  # placeholder
            return self.em

        def __exit__(self, *exc):
            size = self.em.pos() - (self.start + 8)
            struct.pack_into("<I", self.em.buf, self.start + 4, size)
            return False

    def container(self, chunk_id: int):
        return Emitter._Container(self, chunk_id)


# ---------------------------------------------------------------------------
# Payload encoders
# ---------------------------------------------------------------------------
def encode_vertex(v: Vertex, stride: int) -> bytes:
    if stride == 60:
        return (struct.pack("<3f", *v.pos)
                + struct.pack("<3f", *(v.normal or (0.0, 0.0, 0.0)))
                + struct.pack("<I", v.color)
                + struct.pack("<2f", *v.uv)
                + struct.pack("<3f", *(v.blend_weight or (0.0, 0.0, 0.0)))
                + struct.pack("<3f", *(v.blend_index or (0.0, 0.0, 0.0))))
    if stride == 36:
        return (struct.pack("<3f", *v.pos)
                + struct.pack("<3f", *(v.normal or (0.0, 0.0, 0.0)))
                + struct.pack("<I", v.color)
                + struct.pack("<2f", *v.uv))
    if stride == 24:
        return (struct.pack("<3f", *v.pos)
                + struct.pack("<I", v.color)
                + struct.pack("<2f", *v.uv))
    raise ValueError(f"unhandled stride {stride}")


def encode_vertex_buffer(obj: SolidObject) -> bytes:
    return b"".join(encode_vertex(v, obj.stride) for v in obj.vertices)


def encode_shading_groups(obj: SolidObject) -> bytes:
    out = bytearray()
    for m in obj.materials:
        out += struct.pack("<3f", *m.bounds_min)
        out += struct.pack("<I", m.num_indices)
        out += struct.pack("<3f", *m.bounds_max)
        out += struct.pack("<8I", m.texture_index, m.shader_index,
                           m.d[0], m.d[1], m.d[2], m.d[3],
                           m.index_offset, m.flags)
    return bytes(out)


def encode_index_buffer(obj: SolidObject) -> bytes:
    out = bytearray()
    for m in obj.materials:
        out += struct.pack(f"<{len(m.indices)}H", *m.indices)
    # pad the index data to a 4-byte (dword) boundary with 0x00 (vanilla does
    # this when the total u16 index count is odd; the game reads exactly
    # sum(num_indices) indices, so the pad is inert)
    out += b"\x00" * (-len(out) % 4)
    return bytes(out)


def encode_texture_hashes(obj: SolidObject) -> bytes:
    out = bytearray()
    for h in obj.texture_hashes:
        out += struct.pack("<II", h, 0)
    return bytes(out)


def _patch_header(obj: SolidObject) -> bytes:
    """Return object-header bytes: raw template with understood fields patched."""
    b = bytearray(obj.raw_header)
    struct.pack_into("<H", b, 14, obj.flags & 0xFFFF)
    struct.pack_into("<I", b, 16, obj.hash & 0xFFFFFFFF)
    struct.pack_into("<H", b, 20, obj.num_polys & 0xFFFF)
    # header NumVerts (offset 22) stays 0 in real files — real count is in the
    # descriptor — so we don't touch it. Count fields must match emitted data:
    b[24] = 0                                       # NumBones
    b[25] = len(obj.texture_hashes) & 0xFF          # NumTextureTableEntries
    b[26] = (len(obj.raw_light_mats) // 8) & 0xFF   # NumLightMaterials
    b[27] = 0                                       # @27 is ALWAYS 0 in vanilla
    # (NOT the marker count — AssetDumper mislabels it; vanilla keeps 0 even
    #  with 24 markers, and the count is derived from the chunk size).
    struct.pack_into("<3f", b, 32, *obj.bounds_min)
    struct.pack_into("<3f", b, 48, *obj.bounds_max)
    if obj.transform and len(obj.transform) == 16:
        struct.pack_into("<16f", b, 64, *obj.transform)
    name = obj.name.encode("ascii", "replace")[:0x1B]
    b[164:164 + 0x1C] = name + b"\x00" * (0x1C - len(name))
    return bytes(b)


def _patch_descriptor(obj: SolidObject) -> bytes:
    """Descriptor bytes: raw template with NumMats/NumTris/NumVerts patched.
    NOTE: assumes the template descriptor body was 0x10-aligned (no leading
    pad), which holds for real files; offsets are relative to body start."""
    b = bytearray(obj.raw_descriptor)
    num_tris = sum(m.num_indices for m in obj.materials) // 3
    struct.pack_into("<I", b, 16, len(obj.materials))
    struct.pack_into("<I", b, 36, num_tris)
    struct.pack_into("<I", b, 52, len(obj.vertices))
    return bytes(b)


# ---------------------------------------------------------------------------
# Object + file builders
# ---------------------------------------------------------------------------
def encode_position_markers(markers) -> bytes:
    """Encode the position-markers chunk (0x13401A). Each marker (80 bytes) is
    name_hash(u32) + 12 zero bytes + a 4x4 matrix (16 floats, row-major; last
    row = position, 3x3 = orientation)."""
    out = bytearray()
    for name_hash, mat16 in markers:
        out += struct.pack("<I", name_hash & 0xFFFFFFFF)
        out += b"\x00" * 12
        out += struct.pack("<16f", *mat16)
    return bytes(out)


def emit_object(em: Emitter, obj: SolidObject):
    with em.container(SOLID_OBJECT):
        em.leaf(OBJ_HEADER, _patch_header(obj))
        em.leaf(TEX_HASHES, encode_texture_hashes(obj))
        if obj.raw_light_mats:      # world solids have NO light-materials chunk
            em.leaf(LIGHT_MATERIALS, obj.raw_light_mats)
        if obj.markers:
            em.leaf(POS_MARKERS, encode_position_markers(obj.markers), align=0x10)
        elif obj.raw_pos_markers is not None:
            em.leaf(POS_MARKERS, obj.raw_pos_markers)
        with em.container(PLATFORM):
            em.leaf(DESCRIPTOR, _patch_descriptor(obj), align=0x10)
            em.leaf(VERTEX_BUFFER, encode_vertex_buffer(obj), align=0x80)
            em.leaf(SHADING_GROUPS, encode_shading_groups(obj), align=0x10)
            em.leaf(INDEX_BUFFER, encode_index_buffer(obj), align=0x10)
        # optional smooth-normal chunks (0x134017/18/19), verbatim, AFTER the
        # platform — preserved only on chunk round-trips (empty on new objects)
        for cid, cdata in getattr(obj, "smooth_chunks", ()):
            em.leaf(cid, cdata)


def _object_block(obj: SolidObject) -> bytes:
    """The on-disk bytes for one object: a complete SOLID_OBJECT chunk. Emitted
    into a standalone buffer (offset 0). This is byte-identical to emitting it
    at any 0x80-aligned position, because objects always start 0x80-aligned and
    all internal alignment is relative to that start."""
    sub = Emitter()
    emit_object(sub, obj)
    return bytes(sub.buf)


def verify_game_walk(data: bytes, expected_objects: int) -> int:
    """Walk `data` exactly like the game's solid-list reader and return the
    number of SOLID_OBJECTs it would actually hand to the object loader.

    Exact port of sub_494060 @ 0x494060 (SPEED2.EXE v1.2 US), verified against
    the installed exe's bytes:

        if (*a1 != 0x80134000) return 0;
        v2 = a1 + 8; v3 = a1 + a1[1] + 8;
        while (v2 < v3) {
            if (*v2 == 0x80134001) hdr = ReadSolidListHeader(v2);
            else if (*v2 == 0x80134010) ReadSolidObject(v2, hdr);
            v2 = v2 + v2[1] + 8;            // BLIND stride, no compression check
        }

    The walker knows nothing about JDLZ: it strides purely on each chunk's size
    field. Anything it cannot stride over correctly costs you every object that
    follows — silently, with no crash, which is exactly how a car or a set of
    licence plates "vanishes" in-game while loading fine in cartoolkit/Blender.
    Raises ValueError when the count does not match, so a layout bug can never
    ship as a quietly empty file.
    """
    if len(data) < 8 or struct.unpack_from("<I", data, 0)[0] != SOLID_LIST:
        raise ValueError("file does not start with a SOLID_LIST chunk")
    v2 = 8
    v3 = 8 + struct.unpack_from("<I", data, 4)[0]
    seen = 0
    while v2 < v3:
        if v2 + 8 > len(data):
            raise ValueError(
                f"the game's chunk walker runs past end of file at {v2:#x} "
                f"(file is {len(data):#x} bytes) — a chunk size field is wrong")
        cid, size = struct.unpack_from("<II", data, v2)
        if cid == SOLID_OBJECT:
            seen += 1
        v2 += size + 8
    if seen != expected_objects:
        raise ValueError(
            f"the game would load {seen} of {expected_objects} object(s): its "
            f"chunk walker lost the rest. Every SOLID_OBJECT must be reachable "
            f"by striding chunk size fields from the start of the SOLID_LIST.")
    return seen


def verify_chunk_tree(data: bytes) -> int:
    """Walk the WHOLE file like the game's recursive chunk re-packer and raise if
    that walk would leave the buffer. Returns the number of chunks visited.

    Port of sub_570DD0 @ 0x570DD0 (SPEED2.EXE), the pass the memory-file loader
    runs over a freshly loaded file (sub_577DE0 -> sub_577C70 -> here):

        if (depth+1 > 10) bBreak();                  // __debugbreak, 0x80000003
        while (p < end) {
            if ((int)*p >= 0) copy_leaf(p);          // high bit clear = leaf
            else recurse(p+8, p[1], depth+1);        // high bit set = container
            p += p[1] + 8;                           // blind stride again
        }

    A bad size field sends it into unmapped memory: the id read `mov eax,[esi]`
    at 0x570E6C faults with 0xC0000005, which is how a malformed geometry file
    crashes with no bBreak assert and (depending on the junk it lands on) no
    useful log. Deep garbage recursion trips the depth>10 bBreak instead. Both
    outcomes are data-dependent, which is why the same malformed layout can
    "just not load" for one file and hard-crash for another.
    """
    visited = 0

    def walk(start: int, end: int, depth: int):
        nonlocal visited
        if depth > 10:
            raise ValueError(
                f"chunk nesting deeper than 10 at {start:#x}: the game calls "
                f"bBreak() (__debugbreak) here")
        p = start
        while p < end:
            if p + 8 > len(data):
                raise ValueError(
                    f"the game's chunk walker reads a header at {p:#x}, past "
                    f"end of file ({len(data):#x}) — access violation")
            cid, size = struct.unpack_from("<II", data, p)
            nxt = p + size + 8
            if nxt > end:
                raise ValueError(
                    f"chunk {cid:#010x} at {p:#x} claims size {size:#x}, which "
                    f"overruns its parent's end ({end:#x}) — the walker would "
                    f"stride into unrelated data")
            visited += 1
            if cid & 0x80000000:
                walk(p + 8, nxt, depth + 1)
            p = nxt

    walk(0, len(data), 1)
    return visited


def verify_streamed_objects(data: bytes, expected_objects: int) -> int:
    """Validate a per-object-JDLZ (car) file the way the streaming loader reads
    it, and raise if the game could not fetch an object. Returns the count.

    The game does not walk a car's objects — it fetches each one from its
    tbl_%24 row, which is the descriptor struct sub_48CF90 consumes:

        hash@0  fileOffset@4  compSize@8  uncompSize@12  flags@16  ptr@20

    with `flags & 0x100` meaning compressed (it tests byte 17 & 1), uncompSize
    the malloc size, and ptr a runtime slot that must be 0 on disk. So every row
    must point at a real JDLZ block whose sizes match and whose payload expands
    to exactly one SOLID_OBJECT chunk.
    """
    chunks = g.parse_chunks(data)
    sl = next((c for c in chunks if c.id == SOLID_LIST), None)
    hw = sl.find(HEADER_WRAP) if sl else None
    tbl = hw.find(LIST_TBL_24) if hw else None
    if tbl is None:
        raise ValueError("no tbl_%24 (0x00134004) — the game cannot locate any object")
    rows = [struct.unpack_from("<6I", tbl.data, i * 24)
            for i in range(len(tbl.data) // 24)]
    if len(rows) != expected_objects:
        raise ValueError(f"tbl_%24 has {len(rows)} rows for {expected_objects} object(s)")
    hashes = [r[0] for r in rows]
    if hashes != sorted(hashes):
        raise ValueError("tbl_%24 is not hash-sorted — the game binary-searches it")

    import nfsu2_jdlz as jdlz
    for h, off, comp, uncomp, flags, ptr in rows:
        if ptr != 0:
            raise ValueError(f"object {h:#010x}: tbl_%24 runtime pointer slot must be 0")
        if not flags & 0x100:
            raise ValueError(f"object {h:#010x}: compressed block but flags {flags:#x} "
                             f"lacks 0x100 — the game would read the JDLZ bytes raw")
        if off % 0x80:
            raise ValueError(f"object {h:#010x}: block at {off:#x} is not 0x80-aligned")
        if off + comp > len(data):
            raise ValueError(f"object {h:#010x}: block at {off:#x}+{comp:#x} is past EOF")
        blk = data[off:off + comp]
        if not jdlz.is_jdlz(blk):
            raise ValueError(f"object {h:#010x}: no JDLZ header at {off:#x}")
        if struct.unpack_from("<I", blk, 12)[0] != comp:
            raise ValueError(f"object {h:#010x}: JDLZ compLen != tbl_%24 size {comp:#x}")
        dec = jdlz.decompress(blk)
        if len(dec) != uncomp:
            raise ValueError(f"object {h:#010x}: expands to {len(dec):#x}, tbl_%24 "
                             f"says {uncomp:#x} — the game mallocs the table value")
        inner = g.parse_chunks(dec)
        if len(inner) != 1 or inner[0].id != SOLID_OBJECT:
            raise ValueError(f"object {h:#010x}: block is not exactly one "
                             f"SOLID_OBJECT chunk")
        if g.decode_object(inner[0]).hash != h:
            raise ValueError(f"object {h:#010x}: block holds a different object hash")
    return len(rows)


def build_geometry(objects: List[SolidObject],
                   list_info: bytes,
                   trailer: bytes = b"",
                   compress: bool = False,
                   cv_block: bytes = None,
                   preserve_order: bool = False) -> bytes:
    """Assemble a full solid-list GEOMETRY.BIN.

    list_info : raw bytes for the 0x00134002 chunk (filename/group/count).
    trailer   : raw bytes emitted after the SOLID_LIST (CV block etc.),
                or b"" for a geometry-only file.
    compress  : per-object JDLZ (cartoolkit format). **CAR FILES ONLY** — the
                CALLER decides, because only the caller knows what the file is
                for; nothing here can tell a car part from a generic part
                reliably. The output is structurally verified either way (see
                the guards at the end), but no check can rescue a compressed
                GENERIC-PART file: see the note below.
    preserve_order : keep the given object BODY order (for a byte-identical
                rebuild of a vanilla file, whose bodies are NOT hash-sorted).
                The lookup TABLES are always hash-sorted regardless.

    Why compression is car-only (2026-10-01, two in-game tests that disagreed:
    UG2NET's compressed 350z with 683 blocks LOADS FINE; 45 compressed licence
    plates do not). A car's parts are pulled one at a time by the streaming
    loader sub_48CF90, which operates on a tbl_%24 row directly — the 24-byte
    row IS its descriptor struct:
        hash@0  fileOffset@4  compSize@8  uncompSize@12  flags@16  ptr@20
    it tests byte 17 & 1 (= flags bit 0x100, our "compressed" flag), and when
    set it mallocs uncompSize, calls the JDLZ decompressor sub_574670 and parks
    the buffer in the row's ptr slot (field[5], 0 on disk). A generic-part file
    is instead loaded whole and walked by sub_570DD0 and sub_494060, neither of
    which ever decompresses: they stride chunk size fields, read a 'JDLZ' blob
    as id 0x5A4C444A size 0x00001002 (the 0x02,0x10 version pair!), stride a
    bogus 4106 bytes into compressed payload, and then either end early (0
    objects -> every part silently missing) or recurse into junk (0xC0000005 at
    0x570E6C). One byte of the compressed stream decides which. This is also
    why cartoolkit compresses cars but not generic parts.
    """
    # The game binary-searches the tbl 0x134003 / 0x134004 HASH TABLES to locate
    # parts, so those tables MUST be hash-sorted (built sorted below) or parts
    # vanish. The object BODIES may sit in any order (the table maps hash ->
    # offset); vanilla does NOT hash-sort bodies. By default we sort bodies too
    # (simple, groups LODs); preserve_order keeps them for byte-identical rebuild.
    if not preserve_order:
        objects = sorted(objects, key=lambda o: o.hash & 0xFFFFFFFF)

    # Pre-build each object's on-disk block (raw chunk, or JDLZ-compressed).
    raw_blocks = [_object_block(o) for o in objects]
    uncomp_sizes = [len(b) for b in raw_blocks]     # decompressed chunk size
    if compress:
        import nfsu2_jdlz as jdlz
        blocks = [jdlz.compress(b) for b in raw_blocks]
        comp_flag = 0x100                           # tbl 0x134004 "compressed" flag
    else:
        blocks = raw_blocks
        comp_flag = 0

    def emit(tbl24, info):
        em = Emitter()
        offsets, sizes = [], []
        with em.container(SOLID_LIST):
            em.null(0)                              # leading size-0 marker
            with em.container(HEADER_WRAP):
                em.leaf(LIST_INFO, info)
                em.leaf(LIST_TBL_8, _build_tbl8(objects))
                em.leaf(LIST_TBL_24, tbl24)
                em.leaf(PAD0, b"")                  # 0x80134008 size 0
            for block in blocks:
                # 0x80-align the object header — but ONLY emit a null when a pad
                # is actually needed. If we're already on a 0x80 boundary vanilla
                # emits NO null; pad_to would wrongly insert a full 0x78 one (its
                # own 8-byte header knocks it off alignment, then it re-pads).
                if em.pos() % 0x80 != 0:
                    em.pad_to(0x80)
                offsets.append(em.pos())
                sizes.append(len(block))
                em.raw(block)
            if not trailer and cv_block is None:
                # Pad the FILE to 0x80 with a trailing null inside the SOLID_LIST
                # (matches CTK). Without it the game's chunk walker runs off the
                # end into uninitialised heap and asserts (bBreak @ 0x43BD50).
                here = em.pos()
                em.null((0x80 - ((here + 8) % 0x80)) % 0x80)
        cv_pos = None
        if cv_block is not None:
            # CV block goes AFTER the SOLID_LIST, 0x80-aligned, then a final pad
            # (like vanilla). list_info offsets 104/108 point at it.
            em.null((0x80 - ((em.pos() + 8) % 0x80)) % 0x80)
            cv_pos = em.pos()
            em.raw(cv_block)
            em.null((0x80 - ((em.pos() + 8) % 0x80)) % 0x80)
        em.raw(trailer)
        return bytes(em.buf), offsets, sizes, cv_pos

    # pass 1: placeholder table + no CV pointer -> discover block offsets and
    # the CV block's file position.
    _, offsets, sizes, cv_pos = emit(b"\x00" * (24 * len(objects)), list_info)
    info = list_info
    if cv_block is not None and cv_pos is not None:
        info = bytearray(list_info)
        struct.pack_into("<I", info, 104, cv_pos)
        struct.pack_into("<I", info, 108, len(cv_block))
        info = bytes(info)
    # pass 2: real table. tbl 0x134004 per object =
    #   (hash, fileOffset, onDiskSize, uncompressedSize, compFlag, 0)
    # Both sizes are the chunk size and compFlag is 0 (UG2 has no per-object
    # compression — see build_geometry's `compress` guard).
    tbl24 = _build_tbl24(objects, offsets, sizes, uncomp_sizes, comp_flag)
    data, _, _, _ = emit(tbl24, info)
    # Final guards. Which ones apply depends on how the game will load the file.
    if compress:
        # Streamed per object via tbl_%24 — the bundle walkers never see the
        # blocks, so check what the streaming loader actually needs instead.
        verify_streamed_objects(data, len(objects))
    else:
        # Loaded whole and walked: (1) the recursive chunk re-packer must stay
        # inside the buffer (else 0xC0000005 / bBreak) and (2) the solid-list
        # walker must reach every object (else parts silently vanish).
        verify_chunk_tree(data)
        verify_game_walk(data, len(objects))
    return data


def _build_tbl8(objects) -> bytes:
    # HASH-SORTED (the game binary-searches this), independent of body order.
    out = bytearray()
    for o in sorted(objects, key=lambda o: o.hash & 0xFFFFFFFF):
        out += struct.pack("<II", o.hash & 0xFFFFFFFF, 0)
    return bytes(out)


def _build_tbl24(objects, offsets, sizes, uncomp_sizes=None, comp_flag=0) -> bytes:
    if uncomp_sizes is None:
        uncomp_sizes = sizes
    # HASH-SORTED entries (same order as tbl_%8), each offset pointing at the
    # object's ACTUAL body position — so bodies need not be hash-sorted.
    rows = sorted(zip(objects, offsets, sizes, uncomp_sizes),
                  key=lambda t: t[0].hash & 0xFFFFFFFF)
    out = bytearray()
    for o, off, sz, usz in rows:
        out += struct.pack("<6I", o.hash & 0xFFFFFFFF, off, sz, usz, comp_flag, 0)
    return bytes(out)


# ---------------------------------------------------------------------------
# Compiler API: build a fresh object from mesh arrays using a template object
# ---------------------------------------------------------------------------
def _bounds(vertices):
    xs = [v.pos[0] for v in vertices]
    ys = [v.pos[1] for v in vertices]
    zs = [v.pos[2] for v in vertices]
    return (min(xs), min(ys), min(zs)), (max(xs), max(ys), max(zs))


def new_object(name: str,
               vertices: List[Vertex],
               indices: List[int],
               template: Optional[SolidObject] = None,
               texture_hash: Optional[int] = None,
               shader_index: int = 0,
               flags: int = 0,
               stride: int = 36) -> SolidObject:
    """Build a single-material SolidObject from raw mesh arrays.

    `template` supplies the not-yet-reversed header/descriptor/light-material
    bytes; defaults to the embedded known-good car-body template so the writer
    works with no external file. `indices` is a flat list of u16 triangle
    indices (len % 3 == 0).
    """
    if template is None:
        template = default_template()
    if len(indices) % 3 != 0:
        raise ValueError("indices length must be a multiple of 3")
    if max(indices) >= len(vertices):
        raise ValueError("index references vertex out of range")

    obj = SolidObject()
    obj.name = name
    obj.hash = g.bin_hash(name)
    obj.flags = template.flags if flags == 0 else flags
    obj.stride = stride
    obj.vertices = list(vertices)
    obj.num_polys = len(indices) // 3
    obj.bounds_min, obj.bounds_max = _bounds(vertices)
    obj.transform = template.transform
    tex = texture_hash if texture_hash is not None else (
        template.texture_hashes[0] if template.texture_hashes else 0)
    obj.texture_hashes = [tex]

    # template raw blobs (patched later by the writer)
    obj.raw_header = template.raw_header
    obj.raw_descriptor = template.raw_descriptor
    obj.raw_light_mats = template.raw_light_mats
    obj.raw_pos_markers = None  # position markers are optional; omit for now

    mmin, mmax = obj.bounds_min, obj.bounds_max
    tmpl_mat = template.materials[0] if template.materials else None
    obj.materials = [Material(
        bounds_min=mmin, bounds_max=mmax,
        num_indices=len(indices),
        texture_index=0,
        shader_index=(tmpl_mat.shader_index if tmpl_mat else shader_index),
        d=(tmpl_mat.d if tmpl_mat else (0, 0, 0, 0)),
        index_offset=0,
        flags=(tmpl_mat.flags if tmpl_mat else flags),
        indices=list(indices),
    )]
    return obj


def build_light_materials(preset_hashes: List[int]) -> bytes:
    """Encode the light-materials chunk (0x134013): the material-preset table.
    Each entry is bin_hash(PRESET_NAME) followed by a zero dword."""
    return b"".join(struct.pack("<II", h & 0xFFFFFFFF, 0) for h in preset_hashes)


def new_object_multi(name: str,
                     groups: List[dict],
                     template: Optional[SolidObject] = None,
                     markers: Optional[List] = None,
                     name_hash: Optional[int] = None,
                     stride: int = 36,
                     shader: str = "CAR") -> SolidObject:
    """Build a multi-material SolidObject from per-material vertex groups.

    Each item in `groups` is a dict:
        {'vertices': [Vertex, ...],   # fully-split corners (3 per triangle)
         'texture_hash': int,         # bin_hash(TEXTURE_NAME)
         'preset_hash': int,          # bin_hash(PRESET_NAME) -> light material
         'flags': int (optional)}     # shading-group flags (default 0x4180)

    All materials share one vertex buffer; the texture and preset tables are
    de-duplicated, and each shading group's texture_index / shader_index point
    into them. Identical corners (same pos/normal/color/uv) are merged into
    one shared vertex, with indices pointing at it — same as vanilla files;
    fully-split input compiles ~3x smaller.

    Format hard limits (16-bit index buffer / 16-bit header NumPolys) are
    enforced with a clear error instead of silently corrupting the file.

    shader selects the render path (VertexColorsPorter naming):
      "CAR"           - lit car shader (default): 36-byte verts, preset table.
      "WORLD"         - prelit world shader: 24-byte verts (pos+color+uv,
                        normals dropped), no light-materials table, group
                        shader_index 0xFF / flags 0x0, header flags 0x0000.
                        preset_hash is not required.
      "WORLD_REFLECT" - same as WORLD but descriptor Flags@12 = 0x40 (road
                        shader; vertex ALPHA = reflection intensity).
    """
    if shader not in ("CAR", "WORLD", "WORLD_REFLECT"):
        raise ValueError(f"unknown shader {shader!r} "
                         f"(expected CAR / WORLD / WORLD_REFLECT)")
    world = shader != "CAR"
    if template is None:
        template = world_template() if world else default_template()
    if world:
        stride = _WORLD_STRIDE

    obj = SolidObject()
    obj.name = name
    obj.hash = name_hash if name_hash is not None else g.bin_hash(name)
    obj.flags = template.flags
    obj.stride = stride
    obj.transform = template.transform
    obj.raw_header = template.raw_header
    obj.raw_descriptor = template.raw_descriptor
    if shader == "WORLD_REFLECT":
        d = bytearray(template.raw_descriptor)
        struct.pack_into("<I", d, 12, 0x40)     # descriptor Flags: road shader
        obj.raw_descriptor = bytes(d)
    obj.raw_pos_markers = None
    obj.markers = list(markers) if markers else []

    tex_table: List[int] = []
    tex_index = {}
    preset_table: List[int] = []
    preset_index = {}
    all_verts: List[Vertex] = []
    vert_index = {}                     # corner attributes -> shared vertex idx
    materials: List[Material] = []
    idx_cursor = 0

    for grp in groups:
        gverts = grp["vertices"]
        if not gverts:
            continue
        thash = grp["texture_hash"] & 0xFFFFFFFF
        gflags = grp.get("flags",
                         _WORLD_MAT_FLAGS if world else _TMPL_MAT_FLAGS)

        if thash not in tex_index:
            tex_index[thash] = len(tex_table)
            tex_table.append(thash)
        if world:
            shader_i = _WORLD_MAT_SHADER_INDEX      # no light-materials table
        else:
            phash = grp["preset_hash"] & 0xFFFFFFFF
            if phash not in preset_index:
                preset_index[phash] = len(preset_table)
                preset_table.append(phash)
            shader_i = preset_index[phash]

        idxs = []
        for v in gverts:
            # world verts carry no normal on disk — don't let it block merging
            key = (v.pos, None if world else v.normal, v.color, v.uv,
                   v.blend_weight, v.blend_index)
            i = vert_index.get(key)
            if i is None:
                i = vert_index[key] = len(all_verts)
                all_verts.append(v)
            idxs.append(i)
        bmin, bmax = _bounds(gverts)
        materials.append(Material(
            bounds_min=bmin, bounds_max=bmax,
            num_indices=len(idxs),
            texture_index=tex_index[thash],
            shader_index=shader_i,
            d=(0, 0, 0, 0),
            index_offset=idx_cursor,
            flags=gflags,
            indices=idxs,
        ))
        idx_cursor += len(idxs)

    if not materials:
        raise ValueError(f"'{name}': no non-empty material groups")
    if len(all_verts) > 0x10000:        # index buffer entries are u16
        raise ValueError(
            f"Part '{name}' exceeds the max vertex limit "
            f"(max = 65,536, got {len(all_verts):,}). Please reduce the polycount.")
    if idx_cursor // 3 > 0xFFFF:        # header NumPolys is u16
        raise ValueError(
            f"Part '{name}' exceeds the max face limit "
            f"(max = 65,535, got {idx_cursor // 3:,}). Please reduce the polycount.")

    obj.vertices = all_verts
    obj.texture_hashes = tex_table
    obj.raw_light_mats = b"" if world else build_light_materials(preset_table)
    obj.materials = materials
    obj.num_polys = idx_cursor // 3
    obj.bounds_min, obj.bounds_max = _bounds(all_verts)
    return obj


def make_list_info(filename: str, group: str, num_objects: int,
                   template_info: bytes = None,
                   cv_offset: int = 0, cv_size: int = 0) -> bytes:
    """Build a 0x00134002 SolidListInfo blob (144 bytes) from scratch.

    Layout: Blank(8) Marker(4)@8=0x1D NumObjects(4)@12 Filename(56)@16
    GroupName(32)@72 CvOffset(4)@104 CvSize(4)@108 Const(4)@112=0x80 pad@116..

    Offsets 104/108 point (absolute file offset + size) to the CV / collision
    block that follows the solid list; for a geometry-only file with no CV
    block they MUST be 0, else the loader reads a phantom CV block off the end
    of the buffer and crashes in the chunk walker (bBreak @ 0x43BD50).

    `template_info` is accepted for compatibility but ignored; the blob is
    synthesised so the writer needs no external file.
    """
    b = bytearray(144)
    struct.pack_into("<i", b, 8, 0x1D)                  # Marker
    struct.pack_into("<i", b, 12, num_objects)          # NumObjects
    fn = filename.encode("ascii", "replace")[:0x37]
    b[16:16 + 0x38] = fn + b"\x00" * (0x38 - len(fn))
    gn = group.encode("ascii", "replace")[:0x1F]
    b[16 + 0x38:16 + 0x38 + 0x20] = gn + b"\x00" * (0x20 - len(gn))
    struct.pack_into("<I", b, 104, cv_offset)           # CV block file offset
    struct.pack_into("<I", b, 108, cv_size)             # CV block size
    struct.pack_into("<I", b, 112, 0x80)                # constant (both vanilla & CTK)
    return bytes(b)


def compile_objects(objects: List[SolidObject],
                    filename: str = "..\\PC\\CDUG2\\CARS\\CUSTOM\\GEOMETRY.BIN",
                    group: str = "DEFAULT",
                    compress: bool = False,
                    cv_block: bytes = None) -> bytes:
    """Top-level: compile decoded SolidObjects into a GEOMETRY.BIN, ready to
    write to disk. compress -> per-object JDLZ, CAR FILES ONLY (the caller
    decides — see build_geometry). cv_block -> append a collision (0x80034020)
    block after the solid list and point list_info at it."""
    info = make_list_info(filename, group, len(objects))
    return build_geometry(objects, info, compress=compress, cv_block=cv_block)


# ---------------------------------------------------------------------------
# Convenience: rebuild a file from its own decoded model (identity check)
# ---------------------------------------------------------------------------
def rebuild_from_file(path: str) -> bytes:
    chunks = g.parse_file(path)
    solid_list = next(c for c in chunks if c.id == SOLID_LIST)
    objects = [g.decode_object(oc) for oc in solid_list.find_all(SOLID_OBJECT)]
    list_info = solid_list.find(HEADER_WRAP).find(LIST_INFO).data

    # Everything after the SOLID_LIST body is preserved verbatim (CV + nulls).
    raw = open(path, "rb").read()
    sl_end = 8 + solid_list.size()
    trailer = raw[sl_end:]

    # preserve_order: vanilla stores bodies in their original (non-hash) order,
    # so keep it for a byte-identical rebuild (tables are hash-sorted regardless).
    return build_geometry(objects, list_info, trailer, preserve_order=True)
