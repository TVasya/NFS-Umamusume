"""
nfsu2_geom.py — NFS Underground 2 GEOMETRY.BIN chunk library.

This is the shared foundation for both a correct importer and the compiler.
It parses the real nested chunk tree (no pattern-scanning heuristics) and can
re-serialize it byte-for-byte, so it doubles as a format spec and a validation
harness.

Chunk tree of a UG2 GEOMETRY.BIN (a "solid list"):

    0x80134000 SOLID_LIST                       container
    +- 0x80134001 HEADER_WRAP                   container
    |  +- 0x00134002 list info  (filename, group name, object count)
    |  +- 0x00134003 (%8 table)
    |  +- 0x00134004 (%24 table)
    |  +- 0x80134008 padding (size 0)
    +- 0x80134010 SOLID_OBJECT                  container   (one per object)
    |  +- 0x00134011 object header  (ver 0x16, hash, counts, bounds, transform, name)
    |  +- 0x00134012 texture hashes (%8)
    |  +- 0x00134013 light materials (%8)
    |  +- 0x0013401A position markers (optional)
    |  +- 0x80134100 PLATFORM                   container
    |     +- 0x00134900 descriptor  (NumMats, NumTris, NumVerts)
    |     +- 0x00134B01 vertex buffer  (data starts 0x80-aligned within chunk)
    |     +- 0x00134B02 shading groups / materials  (%60)
    |     +- 0x00134B03 index buffer  (0x10-aligned, u16 indices)
    +- (more SOLID_OBJECT ...)

null chunks (id == 0) between objects are alignment padding: their 8-byte
header is followed by `size` zero bytes, positioning the next object on a
0x80 boundary.

Chunk ids: the high bit (0x80000000) marks a *container* (parent) chunk whose
body is itself a sequence of chunks. All others are leaf chunks with raw data.
"""

import struct
from dataclasses import dataclass, field
from typing import List, Optional

# ---------------------------------------------------------------------------
# Chunk ids
# ---------------------------------------------------------------------------
SOLID_LIST      = 0x80134000
HEADER_WRAP     = 0x80134001
LIST_INFO       = 0x00134002
LIST_TBL_8      = 0x00134003
LIST_TBL_24     = 0x00134004
PAD0            = 0x80134008
SOLID_OBJECT    = 0x80134010
OBJ_HEADER      = 0x00134011
TEX_HASHES      = 0x00134012
LIGHT_MATERIALS = 0x00134013
NORMAL_SMOOTHER = 0x00134017
SMOOTH_VERTS_P  = 0x00134018
SMOOTH_VERTS    = 0x00134019
POS_MARKERS     = 0x0013401A
PLATFORM        = 0x80134100
DESCRIPTOR      = 0x00134900
VERTEX_BUFFER   = 0x00134B01
SHADING_GROUPS  = 0x00134B02
INDEX_BUFFER    = 0x00134B03

CHUNK_NAMES = {
    SOLID_LIST: "SOLID_LIST", HEADER_WRAP: "HEADER_WRAP", LIST_INFO: "list_info",
    LIST_TBL_8: "tbl_%8", LIST_TBL_24: "tbl_%24", PAD0: "pad0",
    SOLID_OBJECT: "SOLID_OBJECT", OBJ_HEADER: "obj_header", TEX_HASHES: "tex_hashes",
    LIGHT_MATERIALS: "light_mats", NORMAL_SMOOTHER: "normal_smoother",
    SMOOTH_VERTS_P: "smooth_verts_plat", SMOOTH_VERTS: "smooth_verts",
    POS_MARKERS: "pos_markers", PLATFORM: "PLATFORM", DESCRIPTOR: "descriptor",
    VERTEX_BUFFER: "vertex_buffer", SHADING_GROUPS: "shading_groups",
    INDEX_BUFFER: "index_buffer",
}


def is_container(chunk_id: int) -> bool:
    return (chunk_id & 0x80000000) != 0


# ---------------------------------------------------------------------------
# Generic chunk tree (lossless: preserves every byte)
# ---------------------------------------------------------------------------
@dataclass
class Chunk:
    id: int
    data: bytes = b""                       # leaf payload (containers ignore this)
    children: List["Chunk"] = field(default_factory=list)
    offset: int = -1                        # source offset (informational)

    @property
    def is_container(self) -> bool:
        return is_container(self.id)

    @property
    def name(self) -> str:
        return CHUNK_NAMES.get(self.id, f"0x{self.id:08X}")

    def size(self) -> int:
        """Body size in bytes (what goes in the chunk header's size field)."""
        if self.is_container:
            return sum(8 + c.size() for c in self.children)
        return len(self.data)

    def serialize(self) -> bytes:
        out = bytearray()
        out += struct.pack("<II", self.id, self.size())
        if self.is_container:
            for c in self.children:
                out += c.serialize()
        else:
            out += self.data
        return bytes(out)

    # convenience -----------------------------------------------------------
    def find(self, chunk_id: int) -> Optional["Chunk"]:
        for c in self.children:
            if c.id == chunk_id:
                return c
        return None

    def find_all(self, chunk_id: int) -> List["Chunk"]:
        return [c for c in self.children if c.id == chunk_id]


def parse_chunks(data: bytes, start: int = 0, end: Optional[int] = None) -> List[Chunk]:
    """Parse a flat sequence of chunks in data[start:end] into Chunk objects.

    null chunks (id == 0) are preserved verbatim as leaf chunks so that
    re-serialization is byte-identical (they carry alignment padding).
    """
    if end is None:
        end = len(data)
    chunks: List[Chunk] = []
    off = start
    while off + 8 <= end:
        cid, size = struct.unpack_from("<II", data, off)
        body = off + 8
        if is_container(cid) and cid != 0:
            ch = Chunk(id=cid, offset=off)
            ch.children = parse_chunks(data, body, body + size)
            chunks.append(ch)
        else:
            # leaf OR null chunk: keep raw bytes (id 0's payload is padding)
            ch = Chunk(id=cid, data=data[body:body + size], offset=off)
            chunks.append(ch)
        off = body + size
    return chunks


def parse_file(path: str) -> List[Chunk]:
    with open(path, "rb") as f:
        return parse_chunks(f.read())


def parse_geometry(data: bytes) -> List[Chunk]:
    """Parse a geometry file, transparently decompressing JDLZ:
      * whole-file JDLZ (rare), and
      * cartoolkit's per-object JDLZ blocks (each SOLID_OBJECT is a 'JDLZ...'
        blob in the SOLID_LIST body).
    Decompressed object chunks get 0-based offsets, which is correct for
    decode_object because objects always start on a 0x80 boundary (so does 0)."""
    import nfsu2_jdlz as jdlz
    if jdlz.is_jdlz(data):
        data = jdlz.decompress(data)
    return _parse_decompress(data, 0, len(data), jdlz)


def _parse_decompress(data, start, end, jdlz) -> List[Chunk]:
    chunks: List[Chunk] = []
    off = start
    while off + 8 <= end:
        if data[off:off + 4] == b"JDLZ" and data[off + 4] == 0x02:
            comp_len = struct.unpack_from("<I", data, off + 12)[0]
            dec = jdlz.decompress(data[off:off + comp_len])
            chunks.extend(parse_chunks(dec))
            off += comp_len
            continue
        cid, size = struct.unpack_from("<II", data, off)
        body = off + 8
        if is_container(cid) and cid != 0:
            ch = Chunk(id=cid, offset=off)
            ch.children = _parse_decompress(data, body, body + size, jdlz)
            chunks.append(ch)
        else:
            chunks.append(Chunk(id=cid, data=data[body:body + size], offset=off))
        off = body + size
    return chunks


def serialize_chunks(chunks: List[Chunk]) -> bytes:
    return b"".join(c.serialize() for c in chunks)


def dump_tree(chunks: List[Chunk], depth: int = 0) -> None:
    for c in chunks:
        pad = "  " * depth
        extra = "" if c.is_container else f" ({len(c.data)} bytes)"
        print(f"{pad}0x{c.offset:06X} id=0x{c.id:08X} size=0x{c.size():X} {c.name}{extra}")
        if c.is_container:
            dump_tree(c.children, depth + 1)


# ---------------------------------------------------------------------------
# Name hash (b_string_hash) — used for object & material name -> hash
# ---------------------------------------------------------------------------
def bin_hash(name: str) -> int:
    """NFS 'BChunk' string hash: h = h*0x21 + c, seeded at -1, over 32 bits."""
    h = 0xFFFFFFFF
    for ch in name:
        h = (h * 0x21 + ord(ch)) & 0xFFFFFFFF
    return h


# ---------------------------------------------------------------------------
# Decoded structures (semantic layer over the raw chunks)
# ---------------------------------------------------------------------------
@dataclass
class Vertex:
    pos: tuple            # (x, y, z)
    normal: Optional[tuple] = None
    color: int = 0xFFFFFFFF   # packed BGRA (little-endian uint32 as stored)
    uv: tuple = (0.0, 0.0)
    blend_weight: Optional[tuple] = None
    blend_index: Optional[tuple] = None


@dataclass
class Material:
    bounds_min: tuple
    bounds_max: tuple
    num_indices: int
    texture_index: int
    shader_index: int
    d: tuple              # D1..D4 (unknown dwords, preserved)
    index_offset: int
    flags: int
    indices: List[int] = field(default_factory=list)


@dataclass
class SolidObject:
    name: str = ""
    hash: int = 0
    flags: int = 0
    bounds_min: tuple = (0.0, 0.0, 0.0)
    bounds_max: tuple = (0.0, 0.0, 0.0)
    transform: tuple = ()          # 16 floats (row-major 4x4)
    texture_hashes: List[int] = field(default_factory=list)
    materials: List[Material] = field(default_factory=list)
    vertices: List[Vertex] = field(default_factory=list)
    stride: int = 36
    desc_flags: int = 0            # descriptor Flags@12: car 0xC180, world 0x0,
                                   # world-reflect 0x40 (alpha = reflectivity)
    raw_header: bytes = b""        # keep full header bytes for faithful re-emit
    raw_descriptor: bytes = b""    # keep descriptor bytes (patch counts on compile)
    raw_light_mats: bytes = b""
    raw_pos_markers: Optional[bytes] = None
    num_polys: int = 0             # from object header (== total tris)
    # position markers for NEW objects: list of (name_hash, (16 floats row-major)).
    # Leave empty for decoded/rebuilt objects (those use raw_pos_markers).
    markers: List = field(default_factory=list)
    # optional smooth-normal chunks (0x134017/18/19), preserved OPAQUELY in file
    # order so a direct chunk round-trip is byte-identical. list of (id, bytes).
    # Empty on Blender-built objects (they'd be stale after a mesh edit).
    smooth_chunks: List = field(default_factory=list)


def _read_vec3(b, o):
    return struct.unpack_from("<3f", b, o)


def decode_vertex(buf: bytes, off: int, stride: int) -> Vertex:
    if stride == 60:
        return Vertex(
            pos=_read_vec3(buf, off),
            normal=_read_vec3(buf, off + 12),
            color=struct.unpack_from("<I", buf, off + 24)[0],
            uv=struct.unpack_from("<2f", buf, off + 28),
            blend_weight=_read_vec3(buf, off + 36),
            blend_index=_read_vec3(buf, off + 48),
        )
    if stride == 36:
        return Vertex(
            pos=_read_vec3(buf, off),
            normal=_read_vec3(buf, off + 12),
            color=struct.unpack_from("<I", buf, off + 24)[0],
            uv=struct.unpack_from("<2f", buf, off + 28),
        )
    if stride == 24:
        return Vertex(
            pos=_read_vec3(buf, off),
            color=struct.unpack_from("<I", buf, off + 12)[0],
            uv=struct.unpack_from("<2f", buf, off + 16),
        )
    raise ValueError(f"unhandled vertex stride {stride}")


def decode_object(obj_chunk: Chunk) -> SolidObject:
    """Decode a SOLID_OBJECT container chunk into a SolidObject."""
    o = SolidObject()

    hdr = obj_chunk.find(OBJ_HEADER)
    if hdr:
        # The header body is 0x10-aligned by ABSOLUTE file position. Vanilla
        # objects start 0x80-aligned so the pad is 0 there, but extracted
        # chunk dumps (e.g. Binary's BCHUNK exports) can start anywhere.
        hpad = _leading_align_pad(hdr.offset + 8, 0x10)
        b = hdr.data[hpad:]
        o.raw_header = b
        o.flags = struct.unpack_from("<H", b, 14)[0]
        o.hash = struct.unpack_from("<I", b, 16)[0]
        o.num_polys = struct.unpack_from("<H", b, 20)[0]
        o.bounds_min = _read_vec3(b, 32)
        o.bounds_max = _read_vec3(b, 48)
        o.transform = struct.unpack_from("<16f", b, 64)
        o.name = b[164:164 + 0x1C].split(b"\x00", 1)[0].decode("ascii", "replace")

    tex = obj_chunk.find(TEX_HASHES)
    if tex:
        for j in range(len(tex.data) // 8):
            o.texture_hashes.append(struct.unpack_from("<I", tex.data, j * 8)[0])

    lm = obj_chunk.find(LIGHT_MATERIALS)
    if lm:
        o.raw_light_mats = lm.data
    pm = obj_chunk.find(POS_MARKERS)
    if pm:
        o.raw_pos_markers = pm.data

    # smooth-normal chunks (after PLATFORM), preserved verbatim in file order
    o.smooth_chunks = [(ch.id, ch.data) for ch in obj_chunk.children
                       if ch.id in (NORMAL_SMOOTHER, SMOOTH_VERTS_P, SMOOTH_VERTS)]

    plat = obj_chunk.find(PLATFORM)
    if not plat:
        return o

    desc = plat.find(DESCRIPTOR)
    num_verts = 0
    if desc:
        # SolidObjectDescriptor layout (see AssetDumper), after 0x10 align:
        # Blank1(8) Version(4) Flags(4) NumMats(4) Blank2-5(16) NumTris(4)@36
        # Blank6-8(12) NumVerts(4)@52 Blank9-11(12)
        # STRIP the leading 0x10-align pad so raw_descriptor is the bare struct
        # (offset 0 = struct start). _patch_descriptor patches at fixed offsets
        # and emit re-adds the pad — storing it WITH the pad double-pads on
        # re-emit (only objects whose descriptor needed a pad were affected).
        dpad = _leading_align_pad(desc.offset + 8, 0x10)
        o.raw_descriptor = desc.data[dpad:]
        o.desc_flags = struct.unpack_from("<I", o.raw_descriptor, 12)[0]
        num_verts = struct.unpack_from("<I", o.raw_descriptor, 52)[0]

    sg = plat.find(SHADING_GROUPS)
    if sg:
        # ReadSolidPlatMeshEntries aligns the body to 0x10 first.
        spad = _leading_align_pad(sg.offset + 8, 0x10)
        n = (len(sg.data) - spad) // 60
        for j in range(n):
            base = spad + j * 60
            bmin = _read_vec3(sg.data, base)
            length = struct.unpack_from("<I", sg.data, base + 12)[0]
            bmax = _read_vec3(sg.data, base + 16)
            tex_i, shd_i, d1, d2, d3, d4, off, flags = struct.unpack_from(
                "<8I", sg.data, base + 28)
            o.materials.append(Material(
                bounds_min=bmin, bounds_max=bmax, num_indices=length,
                texture_index=tex_i, shader_index=shd_i, d=(d1, d2, d3, d4),
                index_offset=off, flags=flags))

    vb = plat.find(VERTEX_BUFFER)
    if vb and num_verts:
        # Vertex data starts on a 0x80 boundary *in the file*: the game does
        # AlignReader(0x80) on the absolute stream position at the chunk body.
        # The padding bytes live inside vb.data, so recompute from vb.offset.
        pad = _leading_align_pad(vb.offset + 8, 0x80)
        payload = vb.data[pad:]
        stride = len(payload) // num_verts if num_verts else 0
        # The buffer size is NOT authoritative: ctk+VertexColorsPorter files
        # keep the car-sized (36B/vert) buffer but hold 24-byte world records
        # in it (tail zero-padded). The game picks the vertex format from the
        # descriptor flags (car 0xC180, world 0x0, world-reflect 0x40) — do
        # the same when the flags say "world".
        if o.desc_flags in (0x0, 0x40):
            stride = 24
        elif stride not in (24, 36, 60):
            stride = 36
        o.stride = stride
        o.vertices = [decode_vertex(payload, i * stride, stride)
                      for i in range(num_verts)] if stride else []

    idx = plat.find(INDEX_BUFFER)
    if idx and o.materials:
        # 0x10-aligned indices; each material reads NumIndices u16 sequentially.
        ib = idx.data
        pos = _leading_align_pad(idx.offset + 8, 0x10)
        for m in o.materials:
            m.indices = list(struct.unpack_from(f"<{m.num_indices}H", ib, pos))
            pos += m.num_indices * 2

    return o


def decode_markers(pos_markers_chunk: "Chunk") -> List:
    """Decode a POS_MARKERS (0x13401A) chunk into [(name_hash, (16 floats)), ...]."""
    pad = _leading_align_pad(pos_markers_chunk.offset + 8, 0x10)
    data = pos_markers_chunk.data[pad:]
    out = []
    for k in range(len(data) // 80):
        base = k * 80
        name_hash = struct.unpack_from("<I", data, base)[0]
        mat = struct.unpack_from("<16f", data, base + 16)
        out.append((name_hash, mat))
    return out


def _leading_align_pad(abs_body_offset: int, align: int) -> int:
    """Bytes of zero-padding at the start of a chunk body needed to bring the
    absolute file offset up to the next `align` boundary (AlignReader)."""
    return (align - (abs_body_offset % align)) % align


def load_objects(path: str) -> List[SolidObject]:
    """High-level: parse a GEOMETRY.BIN and return decoded SolidObjects."""
    chunks = parse_file(path)
    result = []
    for top in chunks:
        if top.id == SOLID_LIST:
            for oc in top.find_all(SOLID_OBJECT):
                result.append(decode_object(oc))
    return result


if __name__ == "__main__":
    import sys
    if len(sys.argv) < 2:
        print("usage: python nfsu2_geom.py GEOMETRY.BIN [--verify]")
        sys.exit(1)
    path = sys.argv[1]
    raw = open(path, "rb").read()
    chunks = parse_chunks(raw)
    dump_tree(chunks)
    if "--verify" in sys.argv:
        out = serialize_chunks(chunks)
        print("\nround-trip byte-identical:", raw == out)
        for o in load_objects(path):
            print(f"  {o.name!r} hash=0x{o.hash:08X} verts={len(o.vertices)} "
                  f"stride={o.stride} mats={len(o.materials)} "
                  f"hash_ok={bin_hash(o.name) == o.hash}")
