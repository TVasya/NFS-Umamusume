"""
nfsu2_jdlz.py — JDLZ compression (BlackBox NFS: UG..World), ported from
OpenNFSTools (compressor by zombie28). Cartoolkit compresses car geometry with
this; the game decompresses it transparently.

Header (16 bytes): 'JDLZ', 0x02, 0x10, 0x0000, uncompressedLen(u32 LE),
compressedLen-incl-header(u32 LE), then the stream.
"""

MAGIC = b"JDLZ"
HEADER_SIZE = 16
_MIN_MATCH = 3


def is_jdlz(data: bytes) -> bool:
    return len(data) >= HEADER_SIZE and data[0:4] == MAGIC and data[4] == 0x02


def decompress(data: bytes) -> bytes:
    if not is_jdlz(data):
        raise ValueError("input is not JDLZ")
    out_len = int.from_bytes(data[8:12], "little")
    out = bytearray(out_len)
    flags1 = 1
    flags2 = 1
    in_pos = HEADER_SIZE
    out_pos = 0
    n = len(data)
    while in_pos < n and out_pos < out_len:
        if flags1 == 1:
            flags1 = data[in_pos] | 0x100
            in_pos += 1
        if flags2 == 1:
            flags2 = data[in_pos] | 0x100
            in_pos += 1
        if flags1 & 1:
            if flags2 & 1:                      # short distance (1..16)
                length = (data[in_pos + 1] | ((data[in_pos] & 0xF0) << 4)) + 3
                t = (data[in_pos] & 0x0F) + 1
            else:                               # long distance (17..2064)
                t = (data[in_pos + 1] | ((data[in_pos] & 0xE0) << 3)) + 17
                length = (data[in_pos] & 0x1F) + 3
            in_pos += 2
            for i in range(length):
                out[out_pos + i] = out[out_pos + i - t]
            out_pos += length
            flags2 >>= 1
        else:
            if out_pos < out_len:
                out[out_pos] = data[in_pos]
                out_pos += 1
                in_pos += 1
        flags1 >>= 1
    return bytes(out)


def compress(data: bytes, hash_size: int = 0x2000, max_search_depth: int = 16) -> bytes:
    """JDLZ-compress. Produces a stream the GAME's decompressor (sub_574670 in
    SPEED2.EXE) reads correctly: the game is input-driven (`while(v7)`) with
    UNBOUNDED match-copies, so we emit the flag-reload bytes at exactly the
    positions it reads them (by co-simulating its v35/v37 registers). The
    zombie28/OpenNFSTools compressor is NOT game-compatible — its bounded
    decompressor masks the mismatch but the game overruns the output buffer.
    Validated: game-decodes byte-identical for every object of every stock car."""
    n = len(data)
    if n == 0:
        out = bytearray(HEADER_SIZE)
        out[0:4] = MAGIC
        out[4] = 0x02
        out[5] = 0x10
        out[12:16] = (HEADER_SIZE).to_bytes(4, "little")
        return bytes(out)

    # --- greedy LZ parse into ops: ('L', byte) or ('M', dist, length) ---
    hpos = [-1] * hash_size
    hchain = [-1] * n
    mask = hash_size - 1
    ops = []
    i = 0
    while i < n:
        best_len = 0
        best_dist = 0
        if i + _MIN_MATCH <= n:
            h = (-0x1A1 * (data[i] ^ ((data[i + 1] ^ (data[i + 2] << 4)) << 4))) & mask
            mp = hpos[h]
            hpos[h] = i
            hchain[i] = mp
            prev = i
            for _ in range(max_search_depth):
                if mp < 0:
                    break
                dist = i - mp
                if dist > 2064 or mp >= prev:
                    break
                limit = 4098 if dist <= 16 else 34
                maxl = min(n - i, limit)
                if best_len >= maxl:
                    break
                ml = 0
                while ml < maxl and data[i + ml] == data[mp + ml]:
                    ml += 1
                if ml > best_len:
                    best_len = ml
                    best_dist = dist
                prev = mp
                mp = hchain[mp]
        if best_len >= _MIN_MATCH:
            ops.append(("M", best_dist, best_len))
            i += best_len
        else:
            ops.append(("L", data[i]))
            i += 1

    # --- flag bytes: flags1 = 1 bit per op (match?), flags2 = 1 per match (short?) ---
    def _pack(bits):
        out = []
        for b in range(0, len(bits), 8):
            byte = 0
            for k, bit in enumerate(bits[b:b + 8]):
                if bit:
                    byte |= (1 << k)
            out.append(byte)
        return out
    f1 = _pack([1 if o[0] == "M" else 0 for o in ops])
    f2 = _pack([1 if o[1] < 17 else 0 for o in ops if o[0] == "M"])

    out = bytearray(HEADER_SIZE)
    out[0:4] = MAGIC
    out[4] = 0x02
    out[5] = 0x10
    out[8:12] = n.to_bytes(4, "little")
    b0 = f1[0] if f1 else 0
    b1 = f2[0] if f2 else 0
    out.append(b0)                              # @16 flags1[0]
    out.append(b1)                              # @17 flags2[0]
    v35 = b0 | 0x100
    v37 = b1 | 0x100
    f1i = 1
    f2i = 1
    for op in ops:
        if op[0] == "L":
            out.append(op[1])
        else:
            dist, length = op[1], op[2]
            enc = length - _MIN_MATCH
            if dist < 17:
                out.append(((dist - 1) | ((enc >> 4) & 0xF0)) & 0xFF)
                out.append(enc & 0xFF)
            else:
                d = dist - 17
                out.append((enc | ((d >> 3) & 0xE0)) & 0xFF)
                out.append(d & 0xFF)
        v35 >>= 1
        if op[0] == "M":
            v37 >>= 1
        if v35 == 1:                            # game reloads flags1 here
            nb = f1[f1i] if f1i < len(f1) else 0
            f1i += 1
            out.append(nb)
            v35 = nb | 0x100
        if v37 == 1:                            # game reloads flags2 here
            nb = f2[f2i] if f2i < len(f2) else 0
            f2i += 1
            out.append(nb)
            v37 = nb | 0x100

    out[12:16] = len(out).to_bytes(4, "little")
    return bytes(out)
