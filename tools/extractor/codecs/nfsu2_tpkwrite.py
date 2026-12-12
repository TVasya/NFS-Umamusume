"""
nfsu2_tpkwrite.py — NFS Underground 2 texture pack (TPK) model + writer.

Reads every TPK of a file into an editable model and writes it back, either
as the PLAIN kind (garages: 0x7C headers + 0x20 records + pixel data) or the
COMPRESSED kind (cars: one JDLZ blob per texture = pixels + 0x9C header).
Textures that were not edited keep their original bytes (a compressed blob is
copied through untouched), so only edited textures are ever re-encoded.

Layout (measured on vanilla 350Z TEXTURES.BIN and FRONTEND Showroom.BIN):

  0xB3300000 TPK                          start 0x80-aligned
    0x00000000 pad (0x30)                 -> info block at TPK+0x40
    0xB3310000 info
      0x33310001 pack header (0x7C)       version 5, name[0x1C], file[0x40], key
      0x33310002 keys (8 bytes each)      sorted by key, second u32 = 0
      0x33310003 compressed slots (24 B)  key, offset from TPK start, enc, dec,
                                          userFlags 0, flags 1, refCount 0, 0
       or
      0x33310004 texture headers (0x7C)   key order
      0x33310005 texture records (0x20)   key order
    0x00000000 pad                        -> data block 0x80-aligned
    0xB3320000 data
      0x33320001 (0x18)                   0,0, 1, pack key, 0,0
      0x00000000 pad (0x50)
      0x33320002 pixels                   0x78 x 0x11, then the data at TPK
                                          data block + 0x100 (0x80-aligned)
  plain:      texture data in key order, each 0x80-aligned (header offset is
              relative to the pixel base), zero padding
  compressed: blobs 0x40-aligned, zero padding (vanilla gaps hold junk)
"""

import struct

import nfsu2_jdlz as jdlz
import nfsu2_huff as huff

TPK = 0xB3300000
TPK_INFO = 0xB3310000
TPK_DATA = 0xB3320000
INFO_HEADER = 0x33310001
INFO_KEYS = 0x33310002
INFO_COMPSLOTS = 0x33310003
INFO_TEXHEADERS = 0x33310004
INFO_TEXRECORDS = 0x33310005
DATA_HEADER = 0x33320001
DATA_PIXELS = 0x33320002

HDR = 0x7C
REC = 0x20


def _chunks(buf, start, end):
    p = start
    while p + 8 <= end:
        cid, size = struct.unpack_from("<II", buf, p)
        yield cid, p, p + 8, size
        p += 8 + size


def _chunk(cid, payload):
    return struct.pack("<II", cid, len(payload)) + payload


def _pad_chunk(pos, align):
    """Padding chunk (id 0) placed at `pos` so that the NEXT chunk starts on
    `align`. Empty when already aligned."""
    if pos % align == 0:
        return b""
    n = (-(pos + 8)) % align
    return _chunk(0, bytes(n))


def _align(n, a):
    return (n + a - 1) // a * a


_D3DFMT = {34: 0x31545844, 36: 0x33545844, 38: 0x35545844, 32: 0x15}


def _level_size(fmt, w, h):
    if fmt == 34:
        return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 8
    if fmt in (36, 38):
        return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16
    if fmt == 32:
        return w * h * 4
    if fmt == 8:
        return w * h
    return 0


def _bin_hash(name):
    h = 0xFFFFFFFF
    for c in name.encode("latin-1"):
        h = (h * 0x21 + c) & 0xFFFFFFFF
    return h


def _decompress(blob):
    if huff.is_huff(blob):
        return huff.decompress(blob)
    if jdlz.is_jdlz(blob):
        return jdlz.decompress(blob)
    return blob


# ---------------------------------------------------------------------------
# texture header fields (offset, struct format). Up to 0x57 Binary and
# NFS-ModTools agree. From 0x58 the DATA decides: Binary's UG2 reader puts a
# MipmapBiasType byte + padding at 0x58, which would make every vanilla
# texture scale T = 0 / offset T = 256; NFS-ModTools' layout gives scale S =
# scale T = 256 (1.0) and offsets 0 on all 2236 vanilla textures -> used
# ---------------------------------------------------------------------------
FIELDS = {
    "name":               (0x0C, "24s"),
    "key":                (0x24, "<I"),
    "class_key":          (0x28, "<I"),
    "parent_key":         (0x2C, "<I"),
    "data_offset":        (0x30, "<i"),
    "palette_offset":     (0x34, "<i"),
    "data_size":          (0x38, "<i"),
    "palette_size":       (0x3C, "<i"),
    "base_image_size":    (0x40, "<i"),
    "width":              (0x44, "<H"),
    "height":             (0x46, "<H"),
    "shift_width":        (0x48, "B"),
    "shift_height":       (0x49, "B"),
    "compression":        (0x4A, "B"),
    "palette_comp":       (0x4B, "B"),
    "palette_entries":    (0x4C, "<H"),
    "mipmaps":            (0x4E, "B"),
    "tileable_uv":        (0x4F, "B"),
    "bias_level":         (0x50, "B"),
    "rendering_order":    (0x51, "B"),
    "scroll_type":        (0x52, "B"),
    "used_flag":          (0x53, "B"),
    "apply_alpha_sort":   (0x54, "B"),
    "alpha_usage":        (0x55, "B"),
    "alpha_blend":        (0x56, "b"),      # signed: TEXBLEND_DEFAULT = -1
    "flags":              (0x57, "B"),
    "scroll_timestep":    (0x58, "<h"),
    "scroll_speed_s":     (0x5A, "<h"),
    "scroll_speed_t":     (0x5C, "<h"),
    "offset_s":           (0x5E, "<h"),
    "offset_t":           (0x60, "<h"),
    "scale_s":            (0x62, "<h"),     # 8.8 fixed: 256 = 1.0 on every
    "scale_t":            (0x64, "<h"),     # vanilla texture
    # 0x66 padding
    "unknown1":           (0x68, "<i"),
    "unknown2":           (0x6C, "<i"),
    "unknown3":           (0x70, "<i"),
    "unknown4":           (0x74, "<i"),
    "unknown5":           (0x78, "<i"),
}


class Texture:
    """One texture: its 0x7C header + 0x20 record (raw, editable through
    get/set) and its pixel data (+ palette). `blob` = the original compressed
    bytes, kept while the texture is untouched."""

    def __init__(self, header, record, data, palette=b"", blob=None):
        self._header = bytearray(header)
        self._record = bytearray(record)
        self._data = data
        self._palette = palette
        self.blob = blob
        self._key = struct.unpack_from("<I", self._header, 0x24)[0]
        self.dec_size = None                 # known for lazy compressed slots

    @classmethod
    def lazy(cls, key, blob, dec_size):
        """Compressed slot that is only decompressed when something asks for
        its header or pixels (listing a pack needs just the key)."""
        t = cls.__new__(cls)
        t._header = None
        t._record = t._data = t._palette = None
        t.blob = blob
        t._key = key
        t.dec_size = dec_size
        return t

    @property
    def loaded(self):
        return self._header is not None

    def _load(self):
        if self._header is None:
            h, r, d, p = _split_comp(_decompress(self.blob))
            self._header, self._record = bytearray(h), bytearray(r)
            self._data, self._palette = d, p

    def _prop(name):
        def fget(self):
            self._load()
            return getattr(self, "_" + name)

        def fset(self, v):
            self._load()
            setattr(self, "_" + name, v)
        return property(fget, fset)

    header = _prop("header")
    record = _prop("record")
    data = _prop("data")
    palette = _prop("palette")
    del _prop

    def get(self, field):
        off, fmt = FIELDS[field]
        v = struct.unpack_from(fmt, self.header, off)[0]
        if field == "name":
            v = v.split(b"\0", 1)[0].decode("latin-1")
        return v

    def set(self, field, value):
        off, fmt = FIELDS[field]
        if self.get(field) == value:
            return
        if field == "name":
            value = value.encode("latin-1")[:23]
        struct.pack_into(fmt, self.header, off, value)
        self.blob = None                     # header changed: re-encode on save
        if field == "key":
            self._key = value

    @property
    def key(self):
        return self._key

    @property
    def name(self):
        return self.get("name")

    def replace_pixels(self, fmt, width, height, mips, data):
        """New pixel data (all mips, the game's layout for `fmt`). Updates the
        size/format fields; the record follows on save (sync_record)."""
        self._load()
        self._data, self._palette = bytes(data), b""
        for f, v in (("width", width), ("height", height), ("compression", fmt),
                     ("mipmaps", mips), ("shift_width", max(width, 1).bit_length() - 1),
                     ("shift_height", max(height, 1).bit_length() - 1),
                     ("base_image_size", _level_size(fmt, width, height)),
                     ("data_size", len(data)), ("palette_size", 0),
                     ("palette_offset", 0), ("palette_entries", 0), ("palette_comp", 0)):
            off, sf = FIELDS[f]
            struct.pack_into(sf, self._header, off, v)
        self.blob = None

    def sync_record(self):
        """The 0x20 record is the texture's D3D render state, derived from the
        header (all 2236 vanilla textures follow it): [0, 0, alpha-blend
        enable, src blend 5 (SRCALPHA), dest blend 2 (ONE, additive) / 6
        (INVSRCALPHA), D3DFORMAT, 0, 0]."""
        blend = self.get("alpha_blend")
        fourcc = _D3DFMT.get(self.get("compression"))
        r = bytearray(self.record)
        struct.pack_into("<I", r, 8, 0 if blend in (0, -1) else 1)
        struct.pack_into("<I", r, 12, 5)
        struct.pack_into("<I", r, 16, 2 if blend == 2 else 6)
        if fourcc is not None:
            struct.pack_into("<I", r, 20, fourcc)
        self.record = r

    @classmethod
    def new(cls, name, fmt, width, height, mips, data, template=None):
        """A new texture. Header defaults = Binary's (ClassKey 0x001A93CF,
        rendering order 5, scale 1.0) unless a template texture is given."""
        if template is not None:
            header, record = bytearray(template.header), bytearray(template.record)
        else:
            header, record = bytearray(HDR), bytearray(REC)
            struct.pack_into("<I", header, 0x28, 0x001A93CF)
            header[0x51] = 5                        # rendering order
            struct.pack_into("<hh", header, 0x62, 256, 256)   # scale S/T = 1.0
        t = cls(header, record, b"")
        t.set("name", name)
        t.set("key", _bin_hash(name))
        t.replace_pixels(fmt, width, height, mips, data)
        return t

    def __repr__(self):
        return f"<Texture {self.name} 0x{self.key:08X} {self.get('width')}x{self.get('height')}>"


class Pack:
    """One TPK. `compressed` = written as the compressed (car) kind.
    `span` = (start, end) of the TPK chunk in the file it was read from."""

    def __init__(self, header, data_header, textures, compressed, span=None):
        self.header = bytearray(header)
        self.data_header = bytes(data_header)
        self.textures = textures
        self.compressed = compressed
        self.span = span

    def _str(self, off, n):
        return self.header[off:off + n].split(b"\0", 1)[0].decode("latin-1")

    @property
    def name(self):
        return self._str(4, 0x1C)

    @property
    def filename(self):
        return self._str(0x20, 0x40)

    @property
    def key(self):
        return struct.unpack_from("<I", self.header, 0x60)[0]

    @property
    def version(self):
        return struct.unpack_from("<I", self.header, 0)[0]

    def set_name(self, s):
        self.header[4:0x20] = s.encode("latin-1")[:0x1B].ljust(0x1C, b"\0")

    def set_filename(self, s):
        """File name + the pack key, which is its hash on every vanilla pack
        (and is repeated in the data block header)."""
        if s == self.filename:
            return
        self.header[0x20:0x60] = s.encode("latin-1")[:0x3F].ljust(0x40, b"\0")
        key = _bin_hash(s)
        struct.pack_into("<I", self.header, 0x60, key)
        if len(self.data_header) >= 16:
            dh = bytearray(self.data_header)
            struct.pack_into("<I", dh, 12, key)
            self.data_header = bytes(dh)

    @classmethod
    def new(cls, name, filename, compressed=True):
        """An empty pack: version 5, name, file name, key = hash(file name)."""
        header = bytearray(0x7C)
        struct.pack_into("<I", header, 0, 5)
        p = cls(header, b"", [], compressed)
        p.set_name(name)
        p.set_filename(filename)
        p.data_header = struct.pack("<IIIIII", 0, 0, 1, p.key, 0, 0)
        return p

    def retarget(self, old_xname, new_xname, full_names):
        """Car pack under a new XNAME: <OLD>_* textures become <NEW>_* and the
        file name follows (CarTemplateTextures_<NEW>.tpk). The file keeps only
        23 characters of a name, so renaming needs the FULL names:
        full_names = {key: name} (hash list). Returns (renamed, unknown):
        textures whose full name is unknown keep their name and key."""
        old, new = old_xname.upper(), new_xname.upper()
        renamed, unknown = 0, []
        if not old or not new or old == new:
            return renamed, unknown
        for t in self.textures:
            full = full_names.get(t.key)
            if not full or _bin_hash(full) != t.key:
                if t.name.upper().startswith(old + "_"):
                    unknown.append(t.name)
                continue
            if full.upper().startswith(old + "_"):
                newname = new + full[len(old):]
                t.set("name", newname)
                t.set("key", _bin_hash(newname))
                renamed += 1
        keys = [t.key for t in self.textures]
        if len(keys) != len(set(keys)):
            raise ValueError("two textures would share a name after the XNAME change")
        fn = self.filename
        if fn.upper().endswith("_" + old + ".TPK"):
            self.set_filename(fn[:len(fn) - len(old) - 4] + new + fn[-4:])
        return renamed, unknown

    def get(self, key):
        return next((t for t in self.textures if t.key == key), None)

    def __repr__(self):
        kind = "compressed" if self.compressed else "plain"
        return f"<Pack {self.name} {kind} {len(self.textures)} textures>"


# ---------------------------------------------------------------------------
# read
# ---------------------------------------------------------------------------
def _split_comp(raw):
    """Decompressed slot -> (header, record, data, palette)."""
    h = len(raw) - (HDR + REC)
    header, record = raw[h:h + HDR], raw[h + HDR:]
    doff, poff, size, psize = struct.unpack_from("<iiii", header, 0x30)
    # exactly the game's / Binary's unpacking, palette or not: a wrong
    # palette offset must show up here, not only in game
    datoff = paloff = 0
    if poff > psize:
        paloff = poff - doff
    else:
        datoff = doff - poff
    palette = raw[paloff:paloff + psize] if psize else b""
    return header, record, raw[datoff:datoff + size], palette


def read_pack(buf, start):
    """Pack from the TPK chunk at buf[start]."""
    cid, size = struct.unpack_from("<II", buf, start)
    assert cid == TPK
    end = start + 8 + size
    info = data = None
    for c, q, o, z in _chunks(buf, start + 8, end):
        if c == TPK_INFO:
            info = (o, o + z)
        elif c == TPK_DATA:
            data = (o, o + z)
    parts = {}
    for c, q, o, z in _chunks(buf, *info):
        parts[c] = buf[o:o + z]
    data_header = b""
    pixels = None
    for c, q, o, z in _chunks(buf, *data):
        if c == DATA_HEADER:
            data_header = buf[o:o + z]
        elif c == DATA_PIXELS:
            pixels = o + 0x78
    keys = [struct.unpack_from("<I", parts[INFO_KEYS], i * 8)[0]
            for i in range(len(parts[INFO_KEYS]) // 8)]
    textures = []
    if INFO_COMPSLOTS in parts:
        sl = parts[INFO_COMPSLOTS]
        for i in range(len(sl) // 24):
            key, rel, enc, dec, uf, fl = struct.unpack_from("<IiiiBB", sl, i * 24)
            textures.append(Texture.lazy(key, buf[start + rel:start + rel + enc], dec))
        compressed = True
    else:
        hs, rs = parts[INFO_TEXHEADERS], parts.get(INFO_TEXRECORDS, b"")
        for i in range(len(hs) // HDR):
            header = hs[i * HDR:(i + 1) * HDR]
            record = rs[i * REC:(i + 1) * REC] if rs else bytes(REC)
            doff, poff, size, psize = struct.unpack_from("<iiii", header, 0x30)
            d = buf[pixels + doff:pixels + doff + size]
            pal = buf[pixels + poff:pixels + poff + psize] if psize else b""
            textures.append(Texture(header, record, d, pal))
        compressed = False
    order = {k: i for i, k in enumerate(keys)}
    textures.sort(key=lambda t: order.get(t.key, 1 << 40))
    return Pack(parts[INFO_HEADER], data_header, textures, compressed,
                span=(start, end))


def read_packs(buf):
    """Every top-level TPK of a file (car TEXTURES.BIN: 1, garage: 2)."""
    return [read_pack(buf, q) for c, q, o, z in _chunks(buf, 0, len(buf)) if c == TPK]


# ---------------------------------------------------------------------------
# write
# ---------------------------------------------------------------------------
def _plain_layout(textures):
    """Assign 0x80-aligned data/palette offsets; returns the pixel blob."""
    out = bytearray()
    for t in textures:
        out += bytes(_align(len(out), 0x80) - len(out))
        struct.pack_into("<i", t.header, 0x30, len(out))
        struct.pack_into("<i", t.header, 0x38, len(t.data))
        out += t.data
        if t.palette:
            out += bytes(_align(len(out), 0x80) - len(out))
            struct.pack_into("<i", t.header, 0x34, len(out))
            struct.pack_into("<i", t.header, 0x3C, len(t.palette))
            out += t.palette
        else:
            struct.pack_into("<i", t.header, 0x34, 0)
            struct.pack_into("<i", t.header, 0x3C, 0)
    return out


def write_pack(pack, compressed=None, tail_mod=None):
    """TPK chunk bytes. Must be placed at a 0x80-aligned file position.
    compressed: None = the pack's own kind. tail_mod: wanted total size modulo
    0x80 (so a pack patched into a file keeps everything after it aligned)."""
    if compressed is None:
        compressed = pack.compressed
    texs = sorted(pack.textures, key=lambda t: t.key)
    for t in texs:
        if t.blob is None and t.loaded:     # edited: render state follows header
            t.sync_record()
    keys = b"".join(struct.pack("<II", t.key, 0) for t in texs)

    # plain layout first: compressed blobs store these offsets in their header
    plain_pixels = _plain_layout(texs) if not compressed else None
    if compressed:
        pos = 0
        for t in texs:
            if t.blob is None:
                pos = _align(pos, 0x80)
                struct.pack_into("<i", t.header, 0x30, pos)
                struct.pack_into("<i", t.header, 0x38, len(t.data))
                pos += len(t.data)
                if not t.palette:
                    # every vanilla compressed texture (2186/2186): palette
                    # offset = data end rounded to 0x80. The game unpacks the
                    # blob by comparing the two offsets: 0 here makes it read
                    # the pixels from data_offset -> texture invisible
                    # (in-game test 2026-10-20)
                    struct.pack_into("<i", t.header, 0x34, _align(pos, 0x80))

    def info_bytes(slots):
        body = _chunk(INFO_HEADER, bytes(pack.header)) + _chunk(INFO_KEYS, keys)
        if compressed:
            body += _chunk(INFO_COMPSLOTS, slots)
        else:
            body += _chunk(INFO_TEXHEADERS, b"".join(bytes(t.header) for t in texs))
            body += _chunk(INFO_TEXRECORDS, b"".join(bytes(t.record) for t in texs))
        return _chunk(TPK_INFO, body)

    # the slot table has a fixed size, so the data position is known up front
    slots_len = 24 * len(texs)
    head = _chunk(0, bytes(0x30))                       # info at TPK+0x40
    info_len = len(info_bytes(bytes(slots_len)))
    pos = 8 + len(head) + info_len                      # relative to TPK start
    pad = _pad_chunk(pos, 0x80)
    data_start = pos + len(pad)                         # data block, 0x80-aligned
    base = data_start + 0x100                           # pixel base

    dh = pack.data_header or struct.pack("<IIIIII", 0, 0, 1, pack.key, 0, 0)
    # data payload: 0x33320001 chunk + pad chunk = 0x78, then the pixel chunk
    # header (8) and 0x78 x 0x11 -> pixel base at data block + 0x100
    prologue = _chunk(DATA_HEADER, dh)
    prologue += _chunk(0, bytes(0x78 - len(prologue) - 8))

    if compressed:
        blob_area = bytearray()
        slot_rows = []
        for t in texs:
            blob = t.blob
            if blob is None:
                raw = bytes(t.data) + bytes(t.palette) + bytes(t.header) + bytes(t.record)
                if t.palette:   # palette before data, like vanilla (Binary)
                    struct.pack_into("<i", t.header, 0x34, 0)
                    raw = (bytes(t.palette) + bytes(t.data) +
                           bytes(t.header) + bytes(t.record))
                blob = jdlz.compress(raw)
                dec = len(raw)
            else:
                dec = t.dec_size if t.dec_size is not None else len(_decompress(blob))
            blob_area += bytes(_align(len(blob_area), 0x40) - len(blob_area))
            slot_rows.append(struct.pack("<IiiiBBHI", t.key, base + len(blob_area),
                                         len(blob), dec, 0, 1, 0, 0))
            blob_area += blob
        pixels = bytes(blob_area)
        info = info_bytes(b"".join(slot_rows))
    else:
        pixels = bytes(plain_pixels)
        info = info_bytes(b"")
    assert len(info) == info_len

    pix_payload = b"\x11" * 0x78 + pixels
    # end of TPK: 0x80 boundary (or tail_mod) — padding inside the pixel chunk
    total = data_start + 8 + len(prologue) + 8 + len(pix_payload)
    want = 0 if tail_mod is None else tail_mod
    extra = (want - total) % 0x80
    pix_payload += bytes(extra)
    data = _chunk(TPK_DATA, prologue + _chunk(DATA_PIXELS, pix_payload))
    body = head + info + pad + data
    out = _chunk(TPK, body)
    assert data_start == 8 + len(head) + len(info) + len(pad)
    return out


def write_textures_bin(packs, compressed=True, allow_plain=False):
    """A standalone TEXTURES.BIN (car): the packs back to back, ALWAYS the
    compressed kind. In-game test 2026-10-19: an uncompressed car pack loses
    its headlights and crashes the game (0xC0000005 at SPEED2+0x8D398) when
    switching cars. allow_plain is for the round-trip tests only."""
    if not compressed and not allow_plain:
        raise ValueError("car texture packs must be written compressed")
    out = bytearray()
    for p in packs:
        out += _pad_chunk(len(out), 0x80) if out else b""
        out += write_pack(p, compressed)
    return bytes(out)


def embed_packs(geometry, source):
    """Garage export: the new geometry chunk(s) + every chunk of `source`
    (the original garage .BIN, its packs already patched) that is not
    geometry - texture packs and the rest kept in order. A chunk that sat on
    a 0x80 boundary in the source gets one here too (padding chunks are
    rebuilt)."""
    GEOM = 0x80134000
    out = bytearray(geometry)
    for cid, q, o, z in _chunks(source, 0, len(source)):
        if cid in (GEOM, 0):
            continue
        if q % 0x80 == 0:
            out += _pad_chunk(len(out), 0x80)
        out += source[q:o + z]
    return bytes(out)


def patch_packs(buf, packs, compressed=None):
    """Replace the TPKs of an existing file (e.g. a garage GEOMETRY .BIN) with
    `packs` (same order as read_packs). Everything else is kept byte for byte;
    each new pack keeps its old size modulo 0x80, so all later chunks stay on
    the same alignment."""
    old = [q for c, q, o, z in _chunks(buf, 0, len(buf)) if c == TPK]
    if len(old) != len(packs):
        raise ValueError(f"file has {len(old)} texture pack(s), got {len(packs)}")
    out = bytearray()
    prev = 0
    for q, p in zip(old, packs):
        if q % 0x80:
            raise ValueError("texture pack not 0x80-aligned in the source file")
        size = struct.unpack_from("<I", buf, q + 4)[0] + 8
        out += buf[prev:q]
        new = write_pack(p, compressed, tail_mod=size % 0x80)
        out += new
        prev = q + size
    out += buf[prev:]
    return bytes(out)
