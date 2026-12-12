// Composite skin slots for UG2 (session 35): a copy of CARS\TEXTURES.BIN with DUMMY_SKIN / WHEEL / SPINNER (and
// WHEEL_REAR, SKIN n_MASK when the file has slot 1 of them) n added, so every studio car gets its own paint slot.
// Ported verbatim from Vasya's Ug2Online (client/src/carrename.cpp: helpers, JDLZ, AddSkinSlotsTpk / AddSkinSlots;
// evidence and history there). UG2 only (game folder).
#include "Underground2Skins.h"

#include <windows.h>
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<uint8_t>;

struct Fail : std::runtime_error {
    explicit Fail(const std::string& s) : std::runtime_error(s) {}
};

thread_local FILE* g_log = nullptr;      // per thread: carfiles merges while carbuild renames
bool g_refCompression = false;              // test: the reference (Python) JDLZ encoder

void Say(const char* fmt, ...) {
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

uint32_t Hash(const char* s, size_t n, uint32_t h = 0xFFFFFFFFu) {
    for (size_t i = 0; i < n; ++i) h = h * 33 + (uint8_t)s[i];
    return h;
}
uint32_t Hash(const std::string& s) { return Hash(s.data(), s.size()); }

uint32_t Rd32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
uint32_t Rd32(const Bytes& b, size_t o) {
    if (o + 4 > b.size()) throw Fail("read past the end of a block");
    return Rd32(&b[o]);
}
void Wr32(Bytes& b, size_t o, uint32_t v) {
    if (o + 4 > b.size()) throw Fail("write past the end of a block");
    memcpy(&b[o], &v, 4);
}
void Put32(Bytes& out, uint32_t v) { uint8_t t[4]; memcpy(t, &v, 4); out.insert(out.end(), t, t + 4); }

// Python's b[a:e] (clamped to the buffer) appended to out
void AppendSlice(Bytes& out, const Bytes& b, size_t a, size_t e) {
    a = std::min(a, b.size()); e = std::min(e, b.size());
    if (a < e) out.insert(out.end(), b.begin() + a, b.begin() + e);
}
Bytes Slice(const Bytes& b, size_t a, size_t e) { Bytes o; AppendSlice(o, b, a, e); return o; }

// Python's b[off:off+n].split(b"\0")[0]
std::string NameAt(const Bytes& b, size_t off, size_t n) {
    if (off >= b.size()) return {};
    n = std::min(n, b.size() - off);
    size_t k = 0;
    while (k < n && b[off + k]) ++k;
    return std::string((const char*)&b[off], k);
}

// put_name: text cut to size-1, zero padded
void PutName(Bytes& b, size_t off, size_t size, const std::string& text) {
    if (off + size > b.size()) throw Fail("name field past the end of a block");
    size_t n = std::min(text.size(), size - 1);
    memcpy(&b[off], text.data(), n);
    memset(&b[off + n], 0, size - n);
}

bool StartsWith(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && !memcmp(s.data(), p.data(), p.size());
}

std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
    size_t at = 0;
    while ((at = s.find(from, at)) != std::string::npos) { s.replace(at, from.size(), to); at += to.size(); }
    return s;
}

bool LoadFile(const std::string& path, Bytes& out) {
    HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart < (512ll << 20);
    if (ok) {
        out.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        ok = out.empty() || (ReadFile(f, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size());
    }
    CloseHandle(f);
    return ok;
}

void SaveFile(const std::string& path, const Bytes& b) {
    HANDLE f = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) throw Fail("cannot write " + path);
    DWORD put = 0;
    bool ok = b.empty() || (WriteFile(f, b.data(), (DWORD)b.size(), &put, nullptr) && put == b.size());
    CloseHandle(f);
    if (!ok) throw Fail("cannot write " + path);
}

bool Exists(const std::string& path) { return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

void MakeDirs(const std::string& dir) {
    for (size_t i = 0; i <= dir.size(); ++i)
        if (i == dir.size() || ((dir[i] == '\\' || dir[i] == '/') && i > 2)) CreateDirectoryA(dir.substr(0, i).c_str(), nullptr);
}

// ============================================================================================ JDLZ / HUFF
bool IsJdlz(const uint8_t* p, size_t n) { return n >= 16 && !memcmp(p, "JDLZ", 4) && p[4] == 0x02; }
bool IsHuff(const uint8_t* p, size_t n) { return n >= 16 && !memcmp(p, "HUFF", 4) && p[4] == 0x01; }

// nfsu2_jdlz.decompress
Bytes JdlzDecompress(const uint8_t* d, size_t n) {
    if (!IsJdlz(d, n)) throw Fail("input is not JDLZ");
    uint32_t outLen = Rd32(d + 8);
    if (outLen > (256u << 20)) throw Fail("JDLZ: unpacked size too big");
    Bytes out(outLen);
    uint32_t f1 = 1, f2 = 1;
    size_t in = 16, o = 0;
    auto at = [&](size_t i) -> uint32_t { if (i >= n) throw Fail("JDLZ: input ends early"); return d[i]; };
    while (in < n && o < outLen) {
        if (f1 == 1) f1 = at(in++) | 0x100;
        if (f2 == 1) f2 = at(in++) | 0x100;
        if (f1 & 1) {
            uint32_t b0 = at(in), b1 = at(in + 1), len, t;
            if (f2 & 1) { len = (b1 | ((b0 & 0xF0) << 4)) + 3; t = (b0 & 0x0F) + 1; }
            else        { t = (b1 | ((b0 & 0xE0) << 3)) + 17; len = (b0 & 0x1F) + 3; }
            in += 2;
            if (t > o || o + len > outLen) throw Fail("JDLZ: bad match");
            for (uint32_t i = 0; i < len; ++i) out[o + i] = out[o + i - t];
            o += len;
            f2 >>= 1;
        } else {
            out[o++] = (uint8_t)at(in++);
        }
        f1 >>= 1;
    }
    return out;
}

// Writes the ops as the game's decoder (sub_574670) reads them: a flag byte is emitted exactly where the
// game reloads it (nfsu2_jdlz.compress). Op: dist 0 = literal (len = the byte).
struct LzOp { uint16_t dist; uint16_t len; };

Bytes JdlzEncode(const std::vector<LzOp>& ops, size_t n) {
    Bytes f1((ops.size() + 7) / 8), f2;
    size_t matches = 0;
    for (size_t i = 0; i < ops.size(); ++i)
        if (ops[i].dist) {
            f1[i / 8] |= (uint8_t)(1 << (i % 8));
            if (matches / 8 >= f2.size()) f2.push_back(0);
            if (ops[i].dist < 17) f2[matches / 8] |= (uint8_t)(1 << (matches % 8));
            ++matches;
        }
    Bytes out(16, 0);
    memcpy(out.data(), "JDLZ", 4);
    out[4] = 0x02; out[5] = 0x10;
    memcpy(&out[8], &n, 4);
    out.reserve(n / 2 + 64);
    uint8_t b0 = f1.empty() ? 0 : f1[0], b1 = f2.empty() ? 0 : f2[0];
    out.push_back(b0);
    out.push_back(b1);
    uint32_t v35 = b0 | 0x100u, v37 = b1 | 0x100u;
    size_t f1i = 1, f2i = 1;
    for (const LzOp& op : ops) {
        if (!op.dist) out.push_back((uint8_t)op.len);
        else {
            uint32_t enc = op.len - 3u;
            if (op.dist < 17) {
                out.push_back((uint8_t)(((op.dist - 1u) | ((enc >> 4) & 0xF0)) & 0xFF));
                out.push_back((uint8_t)(enc & 0xFF));
            } else {
                uint32_t dd = op.dist - 17u;
                out.push_back((uint8_t)((enc | ((dd >> 3) & 0xE0)) & 0xFF));
                out.push_back((uint8_t)(dd & 0xFF));
            }
        }
        v35 >>= 1;
        if (op.dist) v37 >>= 1;
        if (v35 == 1) {
            uint8_t nb = f1i < f1.size() ? f1[f1i] : 0;
            ++f1i;
            out.push_back(nb);
            v35 = nb | 0x100u;
        }
        if (v37 == 1) {
            uint8_t nb = f2i < f2.size() ? f2[f2i] : 0;
            ++f2i;
            out.push_back(nb);
            v37 = nb | 0x100u;
        }
    }
    uint32_t total = (uint32_t)out.size();
    memcpy(&out[12], &total, 4);
    return out;
}

// nfsu2_jdlz.compress: greedy parse, 0x2000-entry hash, chains 16 deep. Kept for the byte-identical test.
Bytes JdlzCompressRef(const uint8_t* data, size_t n) {
    std::vector<LzOp> ops;
    if (n) {
        const uint32_t mask = 0x2000 - 1;
        std::vector<int32_t> hpos(0x2000, -1), hchain(n, -1);
        size_t i = 0;
        while (i < n) {
            uint32_t bestLen = 0, bestDist = 0;
            if (i + 3 <= n) {
                uint32_t x = data[i] ^ ((data[i + 1] ^ ((uint32_t)data[i + 2] << 4)) << 4);
                uint32_t h = (0u - 0x1A1u) * x & mask;
                int32_t mp = hpos[h];
                hpos[h] = (int32_t)i;
                hchain[i] = mp;
                int32_t prev = (int32_t)i;
                for (int k = 0; k < 16; ++k) {
                    if (mp < 0) break;
                    size_t dist = i - mp;
                    if (dist > 2064 || mp >= prev) break;
                    size_t limit = dist <= 16 ? 4098 : 34, maxl = std::min(n - i, limit);
                    if (bestLen >= maxl) break;
                    size_t ml = 0;
                    while (ml < maxl && data[i + ml] == data[mp + ml]) ++ml;
                    if (ml > bestLen) { bestLen = (uint32_t)ml; bestDist = (uint32_t)dist; }
                    prev = mp;
                    mp = hchain[mp];
                }
            }
            if (bestLen >= 3) { ops.push_back({ (uint16_t)bestDist, (uint16_t)bestLen }); i += bestLen; }
            else { ops.push_back({ 0, data[i] }); ++i; }
        }
    }
    return JdlzEncode(ops, n);
}

Bytes JdlzCompress(const uint8_t* data, size_t n);   // the better one, below

// The game's own JDLZ decoder (SPEED2.EXE sub_574670 -> 0x573710), ported literally: it runs until exactly
// compLen-18 input bytes are used (a counter that must hit 0, not a bound) and copies matches without a
// bound on the output. True when the stream decodes to exactly `want` without writing past its size.
bool GameDecodes(const Bytes& s, const Bytes& want) {
    if (s.size() < 18 || Rd32(s, 8) != want.size() || Rd32(s, 12) != s.size()) return false;
    const size_t outLen = want.size();
    Bytes out(outLen);
    size_t o = 0, in = 18;
    uint32_t v35 = s[16] | 0x100u, v37 = s[17] | 0x100u;
    int64_t left = (int64_t)s.size() - 18;
    while (left != 0) {
        if (left < 0) return false;                         // the game would run on forever
        if (v35 & 1) {
            if (in + 2 > s.size()) return false;
            uint32_t b0 = s[in], b1 = s[in + 1], len, t;
            if (v37 & 1) { len = (b1 | ((b0 & 0xF0) << 4)) + 3; t = (b0 & 0xF) + 1; }
            else         { t = (b1 | ((b0 & 0xE0) << 3)) + 17; len = (b0 & 0x1F) + 3; }
            if (t > o || o + len > outLen) return false;    // reads before / writes past the buffer
            for (uint32_t i = 0; i < len; ++i) out[o + i] = out[o + i - t];
            v37 >>= 1;
            in += 2; left -= 2; o += len;
        } else {
            if (o < outLen) { if (in >= s.size()) return false; out[o++] = s[in++]; }
            --left;
        }
        v35 >>= 1;
        if (v35 == 1) { if (in >= s.size()) return false; v35 = s[in++] | 0x100u; --left; }
        if (v37 == 1) { if (in >= s.size()) return false; v37 = s[in++] | 0x100u; --left; }
    }
    return o == outLen && out == want;
}

// nfsu2_huff: EA HUFF (Huffman + run-length escape), port of the game's sub_573840
struct Bits {
    const uint8_t* d; size_t n, pos; uint64_t buf = 0; int cnt = 0;
    void Fill(int need) {
        while (cnt < need) { uint8_t b = pos < n ? d[pos] : 0; ++pos; buf = ((buf << 8) | b) & 0xFFFFFFFFFFFFull; cnt += 8; }
    }
    uint32_t Peek(int k) { if (cnt < k) Fill(k); return (uint32_t)((buf >> (cnt - k)) & ((1ull << k) - 1)); }
    uint64_t Get(int k) {
        if (k == 0) return 0;
        if (k > 32) { uint64_t hi = Get(k - 16); return (hi << 16) | Get(16); }
        if (cnt < k) Fill(k);
        cnt -= k;
        return (buf >> cnt) & ((1ull << k) - 1);
    }
    int64_t GetNum() {
        int nb;
        if (Peek(1)) return (int64_t)Get(3) - 4;
        if (Peek(16)) {
            int z = 1;
            while (!(Peek(z + 1) & 1)) ++z;
            Get(z + 1);
            nb = 2 + z;
        } else {
            nb = 2;
            for (;;) { ++nb; if (nb > 40) throw Fail("HUFF: bad number"); if (Get(1)) break; }
        }
        if (nb > 40) throw Fail("HUFF: bad number");
        return (int64_t)Get(nb) + (1ll << nb) - 4;
    }
};

Bytes HuffDecompress(const uint8_t* d, size_t n) {
    if (!IsHuff(d, n)) throw Fail("input is not HUFF");
    Bits bs{ d, n, 16 };
    uint32_t typ = (uint32_t)bs.Get(16);
    uint64_t ulen;
    if (typ & 0x8000) { if (typ & 0x100) bs.Get(32); ulen = bs.Get(32); }
    else              { if (typ & 0x100) bs.Get(24); ulen = bs.Get(24); }
    typ &= ~0x100u;
    uint32_t clue = (uint32_t)bs.Get(8);
    if (ulen > (256u << 20)) throw Fail("HUFF: unpacked size too big");

    int64_t count[40] = {}, base[40] = {};
    uint64_t limit[40] = {};
    int numbits = 1;
    int64_t code = 0, total = 0;
    for (;;) {
        if (numbits >= 39) throw Fail("HUFF: bad code table");
        base[numbits] = 2 * code - total;
        int64_t cnt = bs.GetNum();
        if (cnt < 0 || cnt > 256) throw Fail("HUFF: bad code table");
        count[numbits] = cnt;
        int64_t nxt = 2 * code + cnt;
        total += cnt;
        if (cnt && numbits > 16) throw Fail("HUFF: bad code table");
        uint64_t lim = cnt ? (((uint64_t)nxt << (16 - numbits)) & 0xFFFF) : 0;
        limit[numbits] = lim;
        ++numbits;
        if (cnt && !lim) break;
        code = nxt;
    }
    int mostbits = numbits - 1;
    limit[mostbits] = 0xFFFFFFFFull;
    if (total > 256) throw Fail("HUFF: bad symbol count");

    uint8_t used[256] = {}, symbols[256] = {};
    uint32_t sym = 0xFF;
    for (int64_t i = 0; i < total; ++i) {
        int64_t skip = bs.GetNum() + 1;
        if (skip < 1 || skip > 256) throw Fail("HUFF: bad symbol order");
        for (int guard = 0;; ++guard) {
            if (guard > 512) throw Fail("HUFF: bad symbol order");
            sym = (sym + 1) & 0xFF;
            if (!used[sym] && --skip == 0) break;
        }
        used[sym] = 1;
        symbols[i] = (uint8_t)sym;
    }

    uint8_t quickLen[256], quickSym[256] = {};
    memset(quickLen, 64, sizeof quickLen);
    int clueLen = 0;
    size_t si = 0, at = 0;
    for (int nb = 1; nb <= std::min(mostbits, 8); ++nb) {
        size_t span = (size_t)1 << (8 - nb);
        for (int64_t k = 0; k < count[nb]; ++k) {
            if (si >= (size_t)total || at + span > 256) throw Fail("HUFF: bad code table");
            uint8_t s = symbols[si++];
            uint8_t ln = (uint8_t)nb;
            if (s == clue) { clueLen = nb; ln = 96; }
            memset(quickLen + at, ln, span);
            memset(quickSym + at, s, span);
            at += span;
        }
    }

    Bytes out;
    out.reserve((size_t)ulen);
    for (;;) {
        if (out.size() > ulen) throw Fail("HUFF: stream longer than its size");
        uint32_t p = bs.Peek(8);
        uint32_t ln = quickLen[p];
        if (ln <= 8) { bs.Get((int)ln); out.push_back(quickSym[p]); continue; }
        int nb;
        if (ln == 96) nb = clueLen;
        else {
            uint32_t top = bs.Peek(16);
            nb = 9;
            while (top >= limit[nb]) { if (++nb > mostbits) throw Fail("HUFF: bad code"); }
        }
        int64_t idx = (int64_t)bs.Get(nb) - base[nb];
        if (idx < 0 || idx >= total) throw Fail("HUFF: bad code");
        uint8_t s = symbols[idx];
        if (s != clue) { out.push_back(s); continue; }
        int64_t k = bs.GetNum();
        if (k) {
            if (out.empty() || k < 0 || out.size() + (uint64_t)k > ulen) throw Fail("HUFF: bad run");
            out.insert(out.end(), (size_t)k, out.back());
            continue;
        }
        if (bs.Get(1)) break;
        out.push_back((uint8_t)bs.Get(8));
    }
    if (typ == 0x32FB || typ == 0xB2FB) {
        uint8_t acc = 0;
        for (auto& c : out) { acc = (uint8_t)(acc + c); c = acc; }
    } else if (typ == 0x34FB || typ == 0xB4FB) {
        uint8_t a = 0, b = 0;
        for (auto& c : out) { a = (uint8_t)(a + c); b = (uint8_t)(b + a); c = b; }
    }
    if (out.size() != ulen) throw Fail("HUFF: decoded size differs from the header");
    return out;
}

// nfsu2_tpk._decompress
Bytes Unpack(const uint8_t* p, size_t n) {
    if (IsHuff(p, n)) return HuffDecompress(p, n);
    if (IsJdlz(p, n)) return JdlzDecompress(p, n);
    return Bytes(p, p + n);
}


// ============================================================================================ textures
constexpr uint32_t TPK = 0xB3300000, TPK_INFO = 0xB3310000, TPK_DATA = 0xB3320000, INFO_HEADER = 0x33310001,
                   INFO_KEYS = 0x33310002, INFO_COMPSLOTS = 0x33310003, INFO_TEXHEADERS = 0x33310004,
                   DATA_PIXELS = 0x33320002;
constexpr size_t COMP_TEX_HEADER = 0x9C;

struct Kid { uint32_t id; size_t off; uint32_t size; };          // off = chunk header

std::vector<Kid> Children(const Bytes& b, size_t start, size_t end) {
    std::vector<Kid> v;
    size_t p = start;
    while (p + 8 <= end) {
        if (p + 8 > b.size()) throw Fail("chunk header past the end of the file");
        Kid k{ Rd32(&b[p]), p, Rd32(&b[p + 4]) };
        v.push_back(k);
        p += 8 + (size_t)k.size;
    }
    return v;
}

Bytes MakeChunk(uint32_t id, const Bytes& body) {
    Bytes o;
    o.reserve(body.size() + 8);
    Put32(o, id);
    Put32(o, (uint32_t)body.size());
    o.insert(o.end(), body.begin(), body.end());
    return o;
}

const Kid& First(const std::vector<Kid>& v, uint32_t id, const char* what) {
    for (const auto& k : v) if (k.id == id) return k;
    throw Fail(std::string("texture pack without ") + what);
}

#pragma pack(push, 1)
struct Slot { uint32_t key; int32_t rel, enc, dec; uint8_t userFlags, flags; uint16_t refs; uint32_t unk; };
#pragma pack(pop)
static_assert(sizeof(Slot) == 24, "slot");


// Same stream format, better parse: every position is indexed (the reference inserts only at the start of
// each op), chains searched deeper, and a one-step lazy match (take a literal when the next position
// gives a longer match). The format itself caps matches: distance 1..16 up to 4098 bytes, 17..2064 up
// to 34 bytes.
Bytes JdlzCompress(const uint8_t* data, size_t n) {
    std::vector<LzOp> ops;
    ops.reserve(n / 2 + 16);
    const uint32_t hashBits = 16, mask = (1u << hashBits) - 1;
    const int depth = 64;
    std::vector<int32_t> head(1u << hashBits, -1), chain(n, -1);
    size_t inserted = 0;
    auto hashAt = [&](size_t i) { return ((uint32_t)data[i] | ((uint32_t)data[i + 1] << 8) | ((uint32_t)data[i + 2] << 16)) * 2654435761u >> (32 - hashBits); };
    auto insertUpTo = [&](size_t end) {             // index positions [inserted, end)
        for (; inserted < end && inserted + 3 <= n; ++inserted) {
            uint32_t h = hashAt(inserted) & mask;
            chain[inserted] = head[h];
            head[h] = (int32_t)inserted;
        }
        if (inserted < end) inserted = end;
    };
    auto best = [&](size_t i, uint32_t& bl, uint32_t& bd) {
        bl = 0; bd = 0;
        if (i + 3 > n) return;
        // short distances first: a run (distance 1..16) may go up to 4098 bytes
        size_t maxShort = std::min<size_t>(n - i, 4098);
        for (size_t dist = 1; dist <= 16 && dist <= i; ++dist) {
            const uint8_t* a = data + i; const uint8_t* b = a - dist;
            if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) continue;
            size_t ml = 3;
            while (ml < maxShort && a[ml] == b[ml]) ++ml;
            if (ml > bl) { bl = (uint32_t)ml; bd = (uint32_t)dist; }
        }
        size_t maxLong = std::min<size_t>(n - i, 34);
        if (bl >= maxLong) return;
        int32_t mp = head[hashAt(i) & mask];
        for (int k = 0; k < depth && mp >= 0; ++k, mp = chain[mp]) {
            size_t dist = i - (size_t)mp;
            if (dist > 2064) break;
            if (dist <= 16) continue;
            const uint8_t* a = data + i; const uint8_t* b = data + mp;
            if (a[bl < maxLong ? bl : 0] != b[bl < maxLong ? bl : 0]) continue;
            size_t ml = 0;
            while (ml < maxLong && a[ml] == b[ml]) ++ml;
            if (ml > bl) { bl = (uint32_t)ml; bd = (uint32_t)dist; if (ml >= maxLong) break; }
        }
    };
    size_t i = 0;
    uint32_t curL, curD;
    insertUpTo(0);
    best(i, curL, curD);
    while (i < n) {
        insertUpTo(i + 1);
        if (curL >= 3) {
            uint32_t nl = 0, nd = 0;
            if (curL < 34 && i + 1 < n) { insertUpTo(i + 2); best(i + 1, nl, nd); }
            if (nl > curL + 1) {                    // lazy: a literal now, the longer match next
                ops.push_back({ 0, data[i] });
                ++i;
                curL = nl; curD = nd;
                continue;
            }
            ops.push_back({ (uint16_t)curD, (uint16_t)curL });
            i += curL;
        } else {
            ops.push_back({ 0, data[i] });
            ++i;
        }
        insertUpTo(i);
        best(i, curL, curD);
    }
    return JdlzEncode(ops, n);
}

// ---- composite skin slots (ghosts): DUMMY_SKIN/WHEEL/SPINNER n added to CARS\TEXTURES.BIN -----------------------
// A slot is three textures the game composites a car's paint into, found by name hash. Missing ones are copies of
// slot 1 under the new name. Existing blobs keep their bytes: the info block grows (key 8 B + slot 24 B per texture),
// the padding chunk before the data block absorbs it to a multiple of 0x80, every old offset moves by that, and the
// new blobs follow the old ones (0x80 aligned).
Bytes AddSkinSlotsTpk(const Bytes& buf, size_t tpkOff, uint32_t tpkSize, int upTo, int& added) {
    auto parts = Children(buf, tpkOff + 8, tpkOff + 8 + tpkSize);
    const Kid& info = First(parts, TPK_INFO, "an info block");
    const Kid& data = First(parts, TPK_DATA, "a data block");
    auto infoKids = Children(buf, info.off + 8, info.off + 8 + info.size);
    auto dataKids = Children(buf, data.off + 8, data.off + 8 + data.size);
    for (const auto& k : infoKids)
        if (k.id == INFO_TEXHEADERS) throw Fail("plain (uncompressed) texture packs are not handled");
    const Kid& sc = First(infoKids, INFO_COMPSLOTS, "compressed slots");
    if (sc.size % 24) throw Fail("bad compressed slot list");
    std::vector<Slot> slots(sc.size / 24);
    if (!slots.empty()) memcpy(slots.data(), &buf[sc.off + 8], sc.size);
    std::map<uint32_t, size_t> byKey;
    for (size_t i = 0; i < slots.size(); ++i) byKey[slots[i].key] = i;

    // Each texture header holds its image offset (+0x30) and size (+0x38) in the pack's image space; originals never
    // overlap. A copy that kept slot 1's offset made the game composite a ghost's skin into the player's slot-1 memory
    // (session 18) - so every added texture gets a fresh offset past the end of all the others.
    uint32_t nextImage = 0;
    for (const Slot& s : slots) {
        Bytes raw = Unpack(buf.data() + tpkOff + (size_t)s.rel, (size_t)s.enc);
        if (raw.size() < COMP_TEX_HEADER) continue;
        size_t h = raw.size() - COMP_TEX_HEADER;
        uint32_t end = Rd32(&raw[h + 0x30]) + Rd32(&raw[h + 0x38]);
        if (end > nextImage) nextImage = end;
    }
    nextImage = (nextImage + 0xFF) & ~0xFFu;

    std::vector<Slot> extra;
    std::vector<Bytes> blobs;
    // DUMMY_WHEEL_REAR n: Unlimiter's SeparateRims (default on) names the spinner slot DUMMY_WHEEL_REAR%d for a car
    // with its own rear rims; a ghost compositing into a missing one breaks the player's car skin too (session 18).
    // Only added when the file has DUMMY_WHEEL_REAR1 (Unlimiter's files do, vanilla ones do not).
    // DUMMY_SKIN n_MASK: ARCHIE's Custom Shaders (CarVinyslFix = 1) draws every DUMMY_SKIN n with its mask and crashes
    // (null TextureInfo, NFSU2CustomShaders.asi+0x2EB1) when there is none - added when the file has DUMMY_SKIN1_MASK.
    const char* kinds[5] = { "DUMMY_SKIN", "DUMMY_WHEEL", "DUMMY_SPINNER", "DUMMY_WHEEL_REAR", "DUMMY_SKIN%_MASK" };
    auto nameOf = [](const char* kind, int n) {
        std::string k = kind, num = std::to_string(n);
        size_t at = k.find('%');
        return at == std::string::npos ? k + num : k.substr(0, at) + num + k.substr(at + 1);
    };
    for (const char* kind : kinds) {
        bool optional = !strcmp(kind, "DUMMY_WHEEL_REAR") || strchr(kind, '%');
        auto src = byKey.find(Hash(nameOf(kind, 1)));
        if (src == byKey.end()) { if (optional) continue; throw Fail(std::string("no ") + kind + "1 to copy"); }
        const Slot& s = slots[src->second];
        Bytes raw = Unpack(buf.data() + tpkOff + (size_t)s.rel, (size_t)s.enc);
        if (raw.size() < COMP_TEX_HEADER) throw Fail("texture blob smaller than its header");
        for (int n = 2; n <= upTo; ++n) {
            std::string name = nameOf(kind, n);
            uint32_t key = Hash(name);
            if (byKey.count(key)) continue;
            Bytes r = raw;
            size_t h = r.size() - COMP_TEX_HEADER;
            PutName(r, h + 0x0C, 24, name);
            Wr32(r, h + 0x24, key);
            Wr32(r, h + 0x30, nextImage);
            nextImage = (nextImage + Rd32(&r[h + 0x38]) + 0xFF) & ~0xFFu;
            Bytes packed = JdlzCompress(r.data(), r.size());
            if (!GameDecodes(packed, r)) throw Fail("JDLZ: the game's decoder would not read the packed texture back");
            Slot ns = s;
            ns.key = key; ns.enc = (int32_t)packed.size(); ns.dec = (int32_t)r.size();
            extra.push_back(ns);
            blobs.push_back(std::move(packed));
            byKey[key] = SIZE_MAX;
        }
    }
    added = (int)extra.size();
    if (extra.empty()) return Slice(buf, tpkOff, tpkOff + 8 + tpkSize);

    // new info block
    std::vector<Slot> all = slots;
    all.insert(all.end(), extra.begin(), extra.end());
    Bytes newInfo;
    for (const auto& k : infoKids) {
        if (k.id == INFO_KEYS) {
            std::vector<uint32_t> ks;
            for (size_t i = 0; i < k.size; i += 8) ks.push_back(Rd32(&buf[k.off + 8 + i]));
            for (const auto& s : extra) ks.push_back(s.key);
            std::sort(ks.begin(), ks.end());
            Bytes d;
            for (uint32_t key : ks) { Put32(d, key); Put32(d, 0); }
            Bytes c = MakeChunk(k.id, d); newInfo.insert(newInfo.end(), c.begin(), c.end());
        } else if (k.id == INFO_COMPSLOTS) {
            newInfo.insert(newInfo.end(), 8 + all.size() * sizeof(Slot), 0);          // filled once offsets are known
        } else {
            AppendSlice(newInfo, buf, k.off, k.off + 8 + k.size);
        }
    }
    int64_t delta = (int64_t)newInfo.size() - (int64_t)info.size;

    // padding chunk (id 0) right before the data block takes the shift to a multiple of 0x80
    size_t padIndex = SIZE_MAX;
    for (size_t i = 0; i + 1 < parts.size(); ++i) if (parts[i].id == 0 && parts[i + 1].id == TPK_DATA) padIndex = i;
    if (padIndex == SIZE_MAX) throw Fail("no padding chunk before the data block");
    int64_t oldPad = parts[padIndex].size, newPad = oldPad - delta;
    while (newPad < 0 || (newPad - oldPad + delta) % 0x80) ++newPad;
    int64_t shift = delta + (newPad - oldPad);

    // data block: old pixel bytes as they were, new blobs after them
    const Kid& pix = First(dataKids, DATA_PIXELS, "pixel data");
    size_t pixBodyAbs = (size_t)((int64_t)(pix.off + 8 - tpkOff) + shift);
    Bytes body = Slice(buf, pix.off + 8, pix.off + 8 + pix.size);
    for (auto& s : slots) s.rel = (int32_t)(s.rel + shift);
    for (size_t i = 0; i < extra.size(); ++i) {
        while ((pixBodyAbs + body.size()) % 0x80) body.push_back(0);
        extra[i].rel = (int32_t)(pixBodyAbs + body.size());
        body.insert(body.end(), blobs[i].begin(), blobs[i].end());
    }
    while ((pixBodyAbs + body.size()) % 0x80) body.push_back(0);

    all = slots;
    all.insert(all.end(), extra.begin(), extra.end());
    std::stable_sort(all.begin(), all.end(), [](const Slot& x, const Slot& y) { return x.key < y.key; });
    {   // write the slot list into its place
        size_t at = 0;
        for (const auto& k : infoKids) { if (k.id == INFO_COMPSLOTS) break; at += 8 + (k.id == INFO_KEYS ? (k.size + extra.size() * 8) : k.size); }
        Wr32(newInfo, at, INFO_COMPSLOTS);
        Wr32(newInfo, at + 4, (uint32_t)(all.size() * sizeof(Slot)));
        memcpy(&newInfo[at + 8], all.data(), all.size() * sizeof(Slot));
    }

    Bytes newData;
    for (const auto& k : dataKids) {
        if (k.id == DATA_PIXELS) { Bytes c = MakeChunk(k.id, body); newData.insert(newData.end(), c.begin(), c.end()); }
        else AppendSlice(newData, buf, k.off, k.off + 8 + k.size);
    }
    Bytes tbody;
    for (size_t i = 0; i < parts.size(); ++i) {
        const Kid& k = parts[i];
        Bytes c;
        if (k.id == TPK_INFO) c = MakeChunk(k.id, newInfo);
        else if (k.id == TPK_DATA) c = MakeChunk(k.id, newData);
        else if (i == padIndex) c = MakeChunk(0, Bytes((size_t)newPad, 0));
        else c = Slice(buf, k.off, k.off + 8 + k.size);
        tbody.insert(tbody.end(), c.begin(), c.end());
    }
    // the pixel body must sit exactly where the offsets say
    if (tpkOff != 0) throw Fail("texture pack not at the start of the file");
    return MakeChunk(TPK, tbody);
}
}  // namespace

bool AddSkinSlots(const char* src, const char* dst, int upTo, int* added, FILE* log) {
    g_log = log;
    bool ok = false;
    try {
        Bytes buf;
        if (!LoadFile(src, buf)) throw Fail(std::string("cannot read ") + src);
        Bytes out;
        int n = 0, total = 0;
        for (const auto& k : Children(buf, 0, buf.size())) {
            if (k.id != TPK) { AppendSlice(out, buf, k.off, k.off + 8 + k.size); continue; }
            Bytes t = AddSkinSlotsTpk(buf, k.off, k.size, upTo, n);
            total += n;
            out.insert(out.end(), t.begin(), t.end());
        }
        if (added) *added = total;
        if (total) SaveFile(dst, out);
        ok = true;
    } catch (const std::exception& e) { Say("skin slots: %s", e.what()); }
    g_log = nullptr;
    return ok;
}
