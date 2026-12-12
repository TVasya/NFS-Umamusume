"""
nfsu2_huff.py — EA "HUFF" decompression (Huffman + run-length escape), as used
by NFS Underground 2 compressed texture packs.

Ported from SPEED2.EXE (v1.2 US): dispatcher sub_574670 -> HUFF decoder
sub_573840 (called with src = blob+0x10, dst = output). The global that adds
extra bits to every number (dword_8650F8) is never written, i.e. always 0, and
is omitted here.

Blob header (16 bytes): 'HUFF', 0x01, ..., uncompressedLen(u32 LE) @8,
compressedLen(u32 LE) @12, then a big-endian MSB-first bitstream:

  type:16   (0x30FB/0xB0FB plain, 0x32FB/0xB2FB delta, 0x34FB/0xB4FB 2x delta;
             bit 0x8000 = 32-bit sizes, bit 0x100 = a compressed size precedes)
  [skip 24|32 bits if type & 0x100]  ulen:24|32  clue:8
  per code length n=1..: count = getnum()          (canonical Huffman table)
  per symbol: getnum() = how many unused byte values to skip (sorted order)
  data: Huffman symbols; the 'clue' symbol is an escape:
        getnum()=k>0 -> repeat previous byte k times
        k==0, bit 1  -> end of stream
        k==0, bit 0  -> literal byte (8 bits)
"""

MAGIC = b"HUFF"
HEADER_SIZE = 16


def is_huff(data: bytes) -> bool:
    return len(data) >= HEADER_SIZE and data[0:4] == MAGIC and data[4] == 0x01


class _Bits:
    """MSB-first bit reader; bits past the end read as zero."""
    __slots__ = ("data", "pos", "buf", "n")

    def __init__(self, data: bytes, pos: int):
        self.data = data
        self.pos = pos
        self.buf = 0   # self.n valid bits, right-aligned
        self.n = 0

    def _fill(self, need: int):
        data = self.data
        while self.n < need:
            b = data[self.pos] if self.pos < len(data) else 0
            self.pos += 1
            self.buf = ((self.buf << 8) | b) & 0xFFFFFFFFFFFF
            self.n += 8

    def peek(self, k: int) -> int:
        if self.n < k:
            self._fill(k)
        return (self.buf >> (self.n - k)) & ((1 << k) - 1)

    def get(self, k: int) -> int:
        if k == 0:
            return 0
        if k > 32:
            hi = self.get(k - 16)
            return (hi << 16) | self.get(16)
        if self.n < k:
            self._fill(k)
        self.n -= k
        return (self.buf >> self.n) & ((1 << k) - 1)

    def getnum(self) -> int:
        """Variable-length number (EA HUFF 'GETNUM')."""
        if self.peek(1):                       # '1xx' -> 0..3
            return self.get(3) - 4
        if self.peek(16):                      # zeros then a 1 (z >= 1)
            z = 1
            while not self.peek(z + 1) & 1:
                z += 1
            self.get(z + 1)
            n = 2 + z
        else:                                  # >= 16 leading zeros: the game's
            n = 2                              # slow path counts one more
            while True:
                n += 1
                if self.get(1):
                    break
        return self.get(n) + (1 << n) - 4


def decompress(data: bytes) -> bytes:
    if not is_huff(data):
        raise ValueError("input is not HUFF")
    bs = _Bits(data, HEADER_SIZE)

    # --- stream header ---
    typ = bs.get(16)
    if typ & 0x8000:
        if typ & 0x100:
            bs.get(32)
        ulen = bs.get(32)
    else:
        if typ & 0x100:
            bs.get(24)
        ulen = bs.get(24)
    typ &= ~0x100
    clue = bs.get(8)

    # --- canonical code lengths ---
    count = [0] * 40      # symbols per code length
    limit = [0] * 40      # left-justified 16-bit end code per length
    base = [0] * 40       # code - base[n] = index into symbol list
    numbits = 1
    code = 0
    total = 0
    while True:
        base[numbits] = 2 * code - total
        cnt = bs.getnum()
        count[numbits] = cnt
        nxt = 2 * code + cnt
        total += cnt
        lim = ((nxt << (16 - numbits)) & 0xFFFF) if cnt else 0
        limit[numbits] = lim
        numbits += 1
        if cnt and not lim:
            break
        code = nxt
    mostbits = numbits - 1
    limit[mostbits] = 0xFFFFFFFF

    # --- symbol order: each entry skips over still-unused byte values ---
    used = bytearray(256)
    symbols = bytearray(total)
    sym = 0xFF
    for i in range(total):
        skip = bs.getnum() + 1
        while True:
            sym = (sym + 1) & 0xFF
            if not used[sym]:
                skip -= 1
                if skip == 0:
                    break
        used[sym] = 1
        symbols[i] = sym

    # --- 8-bit quick tables (len 64 = longer code, 96 = clue) ---
    quick_len = bytearray([64]) * 256
    quick_sym = bytearray(256)
    clue_len = 0
    si = 0
    at = 0
    for n in range(1, min(mostbits, 8) + 1):
        span = 1 << (8 - n)
        for _ in range(count[n]):
            s = symbols[si]
            si += 1
            ln = n
            if s == clue:
                clue_len = n
                ln = 96
            quick_len[at:at + span] = bytes([ln]) * span
            quick_sym[at:at + span] = bytes([s]) * span
            at += span

    # --- decode ---
    out = bytearray()
    append = out.append
    get = bs.get
    peek = bs.peek
    while True:
        p = peek(8)
        ln = quick_len[p]
        if ln <= 8:
            get(ln)
            append(quick_sym[p])
            continue
        if ln == 96:
            n = clue_len
        else:
            top = peek(16)
            n = 9
            while top >= limit[n]:
                n += 1
        s = symbols[get(n) - base[n]]
        if s != clue:
            append(s)
            continue
        # escape
        k = bs.getnum()
        if k:
            out += bytes([out[-1]]) * k
            continue
        if get(1):
            break
        append(get(8))

    # --- delta post-filters ---
    if typ in (0x32FB, 0xB2FB):
        acc = 0
        for i in range(len(out)):
            acc = (acc + out[i]) & 0xFF
            out[i] = acc
    elif typ in (0x34FB, 0xB4FB):
        a = b = 0
        for i in range(len(out)):
            a = (a + out[i]) & 0xFF
            b = (b + a) & 0xFF
            out[i] = b

    if len(out) != ulen:
        raise ValueError(f"HUFF: decoded {len(out)} bytes, header says {ulen}")
    return bytes(out)
