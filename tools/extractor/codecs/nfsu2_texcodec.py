"""
nfsu2_texcodec.py — texture pixels in and out of the UG2 formats.

- read_dds(bytes)      -> Pixels (format, width, height, mip count, raw data):
                          DXT1/3/5 and 32/24-bit DDS (incl. DX10 BC1-3 /
                          B8G8R8A8 / R8G8B8A8) are taken AS IS when the game
                          has that format, so nothing is re-encoded.
- encode(rgba, fmt)    -> Pixels from an RGBA image (numpy, uint8, top row
                          first): mips + DXT1 / DXT3 / DXT5 / ARGB32 encoding.
- decode(Pixels)       -> RGBA of the top mip (tests, previews).

UG2 formats (TEXCOMP_*): 34 DXTC1, 36 DXTC3, 38 DXTC5, 32 32BIT (in memory
B,G,R,A = D3DFMT_A8R8G8B8). Mip chains (vanilla): partial; the smallest mip is
always 8 px on its short side, and so is ours.
"""
import struct

import numpy as np

DXT1, DXT3, DXT5, ARGB32 = 34, 36, 38, 32
FOURCC = {b"DXT1": DXT1, b"DXT3": DXT3, b"DXT5": DXT5}
DXGI = {71: DXT1, 72: DXT1, 74: DXT3, 75: DXT3, 77: DXT5, 78: DXT5}
D3DFMT = {DXT1: 0x31545844, DXT3: 0x33545844, DXT5: 0x35545844, ARGB32: 0x15}


class CodecError(ValueError):
    pass


class Pixels:
    __slots__ = ("fmt", "width", "height", "mips", "data")

    def __init__(self, fmt, width, height, mips, data):
        self.fmt, self.width, self.height, self.mips, self.data = fmt, width, height, mips, data

    def __repr__(self):
        return f"<Pixels fmt={self.fmt} {self.width}x{self.height} mips={self.mips} {len(self.data)}B>"


def level_size(fmt, w, h):
    if fmt == DXT1:
        return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 8
    if fmt in (DXT3, DXT5):
        return max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16
    if fmt == ARGB32:
        return w * h * 4
    raise CodecError(f"unsupported format {fmt}")


def chain_size(fmt, w, h, mips):
    return sum(level_size(fmt, max(1, w >> i), max(1, h >> i)) for i in range(max(1, mips)))


def is_pow2(n):
    return n > 0 and n & (n - 1) == 0


def mip_count(w, h, min_side=8):
    """Mip levels down to `min_side` on the short side: vanilla's smallest mip
    is always exactly 8 px (2236/2236 textures)."""
    n = 1
    while min(w, h) >> n >= min_side:
        n += 1
    return n


# ---------------------------------------------------------------------------
# DDS
# ---------------------------------------------------------------------------
def read_dds(buf):
    if buf[:4] != b"DDS " or len(buf) < 128:
        raise CodecError("not a DDS file")
    flags, h, w = struct.unpack_from("<III", buf, 8)
    mips = struct.unpack_from("<I", buf, 28)[0] if flags & 0x20000 else 1
    pf_flags, fourcc, bits, rm, gm, bm, am = struct.unpack_from("<I4sIIIII", buf, 80)
    caps2 = struct.unpack_from("<I", buf, 112)[0]
    if caps2 & 0x200:
        raise CodecError("cube-map DDS: replace each face as its own texture")
    off = 128
    if pf_flags & 0x4:                                  # FOURCC
        if fourcc == b"DX10":
            dxgi = struct.unpack_from("<I", buf, 128)[0]
            off = 148
            if dxgi in DXGI:
                fmt = DXGI[dxgi]
            elif dxgi in (87, 88, 91, 28, 29):          # BGRA / RGBA 8-bit
                fmt = ARGB32
                rm, gm, bm, am = ((0xFF0000, 0xFF00, 0xFF, 0xFF000000) if dxgi in (87, 88, 91)
                                  else (0xFF, 0xFF00, 0xFF0000, 0xFF000000))
                bits = 32
            else:
                raise CodecError(f"DDS format DXGI {dxgi} is not supported")
        elif fourcc in FOURCC:
            fmt = FOURCC[fourcc]
        else:
            raise CodecError(f"DDS format {fourcc!r} is not supported "
                             "(use DXT1, DXT3, DXT5 or 32-bit)")
    elif pf_flags & 0x40:                               # RGB(A)
        fmt = ARGB32
    else:
        raise CodecError("DDS pixel format not supported")
    mips = max(1, mips)
    if fmt != ARGB32:
        need = chain_size(fmt, w, h, mips)
        data = bytes(buf[off:off + need])
        if len(data) < need:
            raise CodecError("DDS file is truncated")
        return Pixels(fmt, w, h, mips, data)
    # uncompressed: convert to B,G,R,A bytes
    bpp = bits // 8
    if bpp not in (3, 4):
        raise CodecError(f"{bits}-bit DDS is not supported (use 24 or 32-bit)")
    n = sum(max(1, w >> i) * max(1, h >> i) for i in range(mips))
    raw = np.frombuffer(buf, np.uint8, n * bpp, off)
    if bpp == 4:
        px = raw.view("<u4").astype(np.uint64)
    else:
        b3 = raw.reshape(-1, 3).astype(np.uint64)
        px = b3[:, 0] | (b3[:, 1] << 8) | (b3[:, 2] << 16)

    def chan(mask, default):
        if not mask:
            return np.full(px.shape, default, np.uint8)
        shift = (mask & -mask).bit_length() - 1
        return ((px & mask) >> shift).astype(np.uint8)
    out = np.stack([chan(bm, 0), chan(gm, 0), chan(rm, 0),
                    chan(am if pf_flags & 0x1 or am else 0, 255)], 1)
    return Pixels(ARGB32, w, h, mips, out.tobytes())


def write_dds(p):
    """DDS file bytes for Pixels (P8 must be converted before)."""
    w, h, mips = p.width, p.height, max(1, p.mips)
    if p.fmt in (DXT1, DXT3, DXT5):
        four = {DXT1: b"DXT1", DXT3: b"DXT3", DXT5: b"DXT5"}[p.fmt]
        pf = struct.pack("<II4sIIIII", 32, 0x4, four, 0, 0, 0, 0, 0)
        flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000
        pitch = level_size(p.fmt, w, h)
    else:
        pf = struct.pack("<II4sIIIII", 32, 0x41, b"\0\0\0\0", 32,
                         0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
        flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x8
        pitch = w * 4
    caps = 0x1000
    if mips > 1:
        flags |= 0x20000
        caps |= 0x400000 | 0x8
    hdr = struct.pack("<IIIIIII", 124, flags, h, w, pitch, 0, mips)
    hdr += b"\0" * 44 + pf + struct.pack("<IIIII", caps, 0, 0, 0, 0)
    return b"DDS " + hdr + bytes(p.data)


# ---------------------------------------------------------------------------
# encode
# ---------------------------------------------------------------------------
def _blocks(rgba):
    """(H, W, 4) -> (N, 16, 4) 4x4 blocks, row-major; pads small levels."""
    h, w, _ = rgba.shape
    ph, pw = max(4, (h + 3) // 4 * 4), max(4, (w + 3) // 4 * 4)
    if (ph, pw) != (h, w):
        rgba = np.pad(rgba, ((0, ph - h), (0, pw - w), (0, 0)), mode="edge")
    b = rgba.reshape(ph // 4, 4, pw // 4, 4, 4).transpose(0, 2, 1, 3, 4)
    return b.reshape(-1, 16, 4)


def _to565(c):
    c = np.clip(np.rint(c), 0, 255).astype(np.uint32)
    return ((c[..., 0] * 31 + 127) // 255 << 11) | ((c[..., 1] * 63 + 127) // 255 << 5) \
        | ((c[..., 2] * 31 + 127) // 255)


def _from565(v):
    v = v.astype(np.uint32)
    r = (v >> 11) & 31
    g = (v >> 5) & 63
    b = v & 31
    return np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1).astype(np.float32)


def _endpoints(col, weight):
    """Principal-axis extremes of each block's colours. col (N,16,3) float,
    weight (N,16) 1 = pixel counts (opaque), 0 = ignored."""
    wsum = np.maximum(weight.sum(1, keepdims=True), 1e-6)
    mean = (col * weight[..., None]).sum(1, keepdims=True) / wsum[..., None]
    d = (col - mean) * weight[..., None]
    cov = np.einsum("nki,nkj->nij", d, d)
    axis = np.ones((col.shape[0], 3), np.float32)
    for _ in range(8):                                   # power iteration
        axis = np.einsum("nij,nj->ni", cov, axis)
        axis /= np.maximum(np.linalg.norm(axis, axis=1, keepdims=True), 1e-9)
    proj = np.einsum("nki,ni->nk", col - mean, axis)
    big = np.where(weight > 0, proj, -np.inf)
    small = np.where(weight > 0, proj, np.inf)
    i_hi, i_lo = big.argmax(1), small.argmin(1)
    n = np.arange(col.shape[0])
    return col[n, i_hi], col[n, i_lo]


def _color_block(col, alpha, punch):
    """DXT colour blocks (N, 8 bytes). punch: DXT1 1-bit alpha (3-colour
    mode for blocks with transparent pixels)."""
    N = col.shape[0]
    transparent = (alpha < 128) if punch else np.zeros(alpha.shape, bool)
    weight = (~transparent).astype(np.float32)
    hi, lo = _endpoints(col, weight)
    c0, c1 = _to565(hi), _to565(lo)
    three = transparent.any(1)
    # 4-colour mode needs c0 > c1; 3-colour (punch-through) needs c0 <= c1
    swap4 = ~three & (c0 < c1)
    swap3 = three & (c0 > c1)
    sw = swap4 | swap3
    c0, c1 = np.where(sw, c1, c0), np.where(sw, c0, c1)
    p0, p1 = _from565(c0), _from565(c1)
    pal4 = np.stack([p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3], 1)
    pal3 = np.stack([p0, p1, (p0 + p1) / 2, np.full_like(p0, 1e9)], 1)
    pal = np.where(three[:, None, None], pal3, pal4)
    dist = ((col[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(-1)
    idx = dist.argmin(2).astype(np.uint32)
    idx = np.where(transparent, 3, idx)
    idx = np.where((c0 == c1)[:, None] & ~transparent, 0, idx)
    bits = (idx << (2 * np.arange(16, dtype=np.uint32))).sum(1).astype(np.uint32)
    out = np.zeros((N, 8), np.uint8)
    out[:, 0:2] = c0.astype("<u2").view(np.uint8).reshape(N, 2)
    out[:, 2:4] = c1.astype("<u2").view(np.uint8).reshape(N, 2)
    out[:, 4:8] = bits.astype("<u4").view(np.uint8).reshape(N, 4)
    return out


def _alpha_dxt3(alpha):
    a4 = (alpha.astype(np.uint32) * 15 + 127) // 255
    lo, hi = a4[:, 0::2], a4[:, 1::2]
    return (lo | (hi << 4)).astype(np.uint8)              # (N, 8)


def _alpha_dxt5(alpha):
    a = alpha.astype(np.float32)
    a0, a1 = a.max(1), a.min(1)
    N = a.shape[0]
    t = np.arange(8, dtype=np.float32)
    w0 = np.array([1, 0, 6, 5, 4, 3, 2, 1], np.float32) / np.array([1, 1, 7, 7, 7, 7, 7, 7], np.float32)
    pal = a0[:, None] * w0 + a1[:, None] * (1 - w0)
    pal[:, 1] = a1
    idx = np.abs(a[:, :, None] - pal[:, None, :]).argmin(2).astype(np.uint64)
    idx = np.where((a0 == a1)[:, None], 0, idx)
    bits = (idx << (3 * np.arange(16, dtype=np.uint64))).sum(1)
    out = np.zeros((N, 8), np.uint8)
    out[:, 0] = a0.astype(np.uint8)
    out[:, 1] = a1.astype(np.uint8)
    for k in range(6):
        out[:, 2 + k] = ((bits >> np.uint64(8 * k)) & np.uint64(0xFF)).astype(np.uint8)
    return out


def _encode_level(rgba, fmt):
    if fmt == ARGB32:
        return rgba[..., [2, 1, 0, 3]].tobytes()
    b = _blocks(rgba)
    col = b[..., :3].astype(np.float32)
    alpha = b[..., 3]
    if fmt == DXT1:
        return _color_block(col, alpha, punch=True).tobytes()
    cb = _color_block(col, alpha, punch=False)
    ab = _alpha_dxt3(alpha) if fmt == DXT3 else _alpha_dxt5(alpha)
    return np.concatenate([ab, cb], 1).tobytes()


def _downsample(rgba):
    h, w, _ = rgba.shape
    a = rgba.astype(np.float32)
    if h > 1:
        a = (a[0::2] + a[1::2]) / 2
    if w > 1:
        a = (a[:, 0::2] + a[:, 1::2]) / 2
    return np.clip(np.rint(a), 0, 255).astype(np.uint8)


def has_alpha(rgba):
    return bool((rgba[..., 3] < 255).any())


def encode(rgba, fmt, mips=True):
    """Pixels for an (H, W, 4) uint8 RGBA image (top row first)."""
    rgba = np.ascontiguousarray(rgba, dtype=np.uint8)
    h, w, _ = rgba.shape
    if not (is_pow2(w) and is_pow2(h)):
        raise CodecError(f"{w}x{h} is not a power of two")
    n = mip_count(w, h) if mips else 1
    out = bytearray()
    lvl = rgba
    for i in range(n):
        out += _encode_level(lvl, fmt)
        if i + 1 < n:
            lvl = _downsample(lvl)
    return Pixels(fmt, w, h, n, bytes(out))


# ---------------------------------------------------------------------------
# decode (top mip) — tests and quality checks
# ---------------------------------------------------------------------------
def _decode_color(cb, punch):
    N = cb.shape[0]
    c0 = cb[:, 0:2].copy().view("<u2").reshape(N)
    c1 = cb[:, 2:4].copy().view("<u2").reshape(N)
    p0, p1 = _from565(c0), _from565(c1)
    four = (c0 > c1) | ~punch
    pal4 = np.stack([p0, p1, (2 * p0 + p1) / 3, (p0 + 2 * p1) / 3], 1)
    pal3 = np.stack([p0, p1, (p0 + p1) / 2, np.zeros_like(p0)], 1)
    pal = np.where(four[:, None, None], pal4, pal3)
    bits = cb[:, 4:8].copy().view("<u4").reshape(N)
    idx = (bits[:, None] >> (2 * np.arange(16, dtype=np.uint32))) & 3
    rgb = np.take_along_axis(pal, idx[..., None].astype(np.int64).repeat(3, 2), 1)
    a = np.where(~four[:, None] & (idx == 3), 0, 255)
    return rgb, a


def decode(p):
    w, h = p.width, p.height
    if p.fmt == ARGB32:
        a = np.frombuffer(p.data, np.uint8, w * h * 4).reshape(h, w, 4)
        return a[..., [2, 1, 0, 3]].copy()
    n = level_size(p.fmt, w, h)
    raw = np.frombuffer(p.data, np.uint8, n)
    bs = 8 if p.fmt == DXT1 else 16
    blk = raw.reshape(-1, bs)
    if p.fmt == DXT1:
        rgb, a = _decode_color(blk, np.ones(len(blk), bool))
    else:
        rgb, _ = _decode_color(blk[:, 8:], np.zeros(len(blk), bool))
        ab = blk[:, :8]
        if p.fmt == DXT3:
            a = np.stack([ab & 15, ab >> 4], 2).reshape(-1, 16).astype(np.float32) * 17
        else:
            a0, a1 = ab[:, 0].astype(np.float32), ab[:, 1].astype(np.float32)
            bits = np.zeros(len(ab), np.uint64)
            for k in range(6):
                bits |= ab[:, 2 + k].astype(np.uint64) << np.uint64(8 * k)
            idx = ((bits[:, None] >> (np.uint64(3) * np.arange(16, dtype=np.uint64))) & np.uint64(7)).astype(np.int64)
            pal8 = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) / 7 for k in range(1, 7)], 1)
            pal6 = np.stack([a0, a1] + [((5 - k) * a0 + k * a1) / 5 for k in range(1, 5)]
                            + [np.zeros_like(a0), np.full_like(a0, 255)], 1)
            pal = np.where((a0 > a1)[:, None], pal8, pal6)
            a = np.take_along_axis(pal, idx, 1)
    px = np.concatenate([rgb, np.asarray(a, np.float32)[..., None]], 2)
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    img = px.reshape(bh, bw, 4, 4, 4).transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)
    return np.clip(np.rint(img[:h, :w]), 0, 255).astype(np.uint8)
