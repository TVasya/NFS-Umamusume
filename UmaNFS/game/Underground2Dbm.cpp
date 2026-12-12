#include "Underground2Dbm.h"
#include "DbmKeys.h"
#include <cstdio>
#include <cstring>

namespace game {

namespace {
struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    template <typename T> T Get() {
        T v{};
        if (end - p < ptrdiff_t(sizeof(T))) { ok = false; return v; }
        memcpy(&v, p, sizeof(T)); p += sizeof(T);
        return v;
    }
    std::string Str() {
        const uint8_t* e = p;
        while (e < end && *e) ++e;
        if (e >= end) { ok = false; return {}; }
        std::string s((const char*)p, e - p);
        p = e + 1;
        return s;
    }
};

Dbm::Type KeyType(uint32_t key, bool& known) {
    for (const auto& k : kDbmKeys)
        if (k.key == key) { known = true; return k.type; }
    known = false;
    return Dbm::Unsupported;
}

bool ReadValue(Reader& r, Dbm::Attr& a) {
    switch (a.type) {
    case Dbm::Bool: a.value = r.Get<uint8_t>(); return true;
    case Dbm::Int: case Dbm::Float: a.value = r.Get<uint32_t>(); return true;
    case Dbm::Key: a.text = r.Str(); a.hasText = true; return true;
    case Dbm::String: a.hasText = r.Get<uint8_t>() != 0; if (a.hasText) a.text = r.Str(); return true;
    default: return false;
    }
}
}  // namespace

bool Dbm::Read(const std::string& path, std::string& error) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") || !f) { error = "missing"; return false; }
    std::vector<uint8_t> b;
    fseek(f, 0, SEEK_END); b.resize(size_t(ftell(f))); fseek(f, 0, SEEK_SET);
    size_t got = fread(b.data(), 1, b.size(), f);
    fclose(f);
    // header {'gMpB', size, game, manager hash}, array length, then RAWW {'RAWW', flags, data size, data size + 16}
    if (got != b.size() || b.size() < 36 || memcmp(b.data(), "gMpB", 4)) { error = "not a Binary export (gMpB)"; return false; }
    uint32_t alen, dlen;
    memcpy(&alen, b.data() + 16, 4);
    if (memcmp(b.data() + 20, "RAWW", 4)) { error = "compressed export: save it uncompressed (RAWW)"; return false; }
    memcpy(&dlen, b.data() + 28, 4);
    if (20 + size_t(alen) > b.size() || 16 + size_t(dlen) > alen) { error = "truncated"; return false; }
    Reader r{b.data() + 36, b.data() + 36 + dlen};
    name = r.Str();
    int32_t count = r.Get<int32_t>();
    for (int32_t i = 0; r.ok && i < count; ++i) {
        Part p;
        int32_t na = r.Get<int32_t>();
        p.label = r.Str(); p.debug = r.Str();
        p.group = r.Get<uint8_t>(); p.upgrade = r.Get<uint16_t>();
        p.hasLod = r.Get<uint8_t>() != 0;
        if (p.hasLod) {
            p.lod.templated = r.Get<uint8_t>() != 0;
            p.lod.hasConcat = r.Get<uint8_t>() != 0;
            if (p.lod.hasConcat) p.lod.concat = r.Str();
            for (bool& h : p.lod.has) h = r.Get<uint8_t>() != 0;
            for (int g = 0; g < 8; ++g) if (p.lod.has[g]) p.lod.geom[g] = r.Str();
        }
        for (int32_t a = 0; r.ok && a < na; ++a) {
            Attr at{};
            at.key = r.Get<uint32_t>();
            bool known;
            at.type = KeyType(at.key, known);
            if (!known) {  // Custom: name, i32 type (Boolean, Integer, Floating, String, Key)
                r.Str();
                static const Type kCustom[] = {Bool, Int, Float, String, Key};
                int32_t t = r.Get<int32_t>();
                at.type = t >= 0 && t < 5 ? kCustom[t] : Unsupported;
            }
            if (!ReadValue(r, at)) {
                char m[96]; snprintf(m, sizeof m, "part %s: attribute %08X has a type not handled", p.label.c_str(), at.key);
                error = m; return false;
            }
            p.attrs.push_back(std::move(at));
        }
        parts.push_back(std::move(p));
    }
    if (!r.ok) { error = "truncated part data"; return false; }
    return true;
}

}  // namespace game
