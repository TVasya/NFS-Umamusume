#pragma once
// A small JSON reader for extract.py --json events (one object per line). Numbers as double, strings UTF-8.
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace json {
struct Value {
    enum Kind { Null, Bool, Num, Str, Arr, Obj } kind = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Value> a;
    std::map<std::string, Value> o;

    const Value& operator[](const char* k) const {
        static const Value none;
        if (kind != Obj) return none;
        auto it = o.find(k);
        return it == o.end() ? none : it->second;
    }
    std::string str(const char* def = "") const { return kind == Str ? s : def; }
    int num(int def = 0) const { return kind == Num ? int(n) : def; }
    bool truth() const { return kind == Bool ? b : kind == Num ? n != 0 : false; }
};

namespace detail {
inline void Ws(const char*& p) { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p; }
inline void Utf8(std::string& out, unsigned c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
}
inline unsigned Hex4(const char*& p) {
    unsigned v = 0;
    for (int i = 0; i < 4 && *p; ++i, ++p) {
        const char c = *p;
        v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0);
    }
    return v;
}
inline bool Parse(const char*& p, Value& v, int depth);
inline bool String(const char*& p, std::string& out) {
    if (*p != '"') return false;
    ++p;
    while (*p && *p != '"') {
        if (*p != '\\') { out += *p++; continue; }
        ++p;
        switch (*p) {
        case 'n': out += '\n'; ++p; break; case 't': out += '\t'; ++p; break; case 'r': out += '\r'; ++p; break;
        case 'b': out += '\b'; ++p; break; case 'f': out += '\f'; ++p; break;
        case 'u': {
            ++p;
            unsigned c = Hex4(p);
            if (c >= 0xD800 && c < 0xDC00 && p[0] == '\\' && p[1] == 'u') {
                p += 2;
                const unsigned lo = Hex4(p);
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
            }
            Utf8(out, c);
            break;
        }
        default: if (*p) out += *p++;  // \" \\ \/
        }
    }
    if (*p != '"') return false;
    ++p;
    return true;
}
inline bool Parse(const char*& p, Value& v, int depth) {
    if (depth > 64) return false;
    Ws(p);
    if (*p == '{') {
        v.kind = Value::Obj; ++p; Ws(p);
        if (*p == '}') { ++p; return true; }
        for (;;) {
            Ws(p);
            std::string k;
            if (!String(p, k)) return false;
            Ws(p);
            if (*p++ != ':') return false;
            if (!Parse(p, v.o[k], depth + 1)) return false;
            Ws(p);
            if (*p == ',') { ++p; continue; }
            if (*p == '}') { ++p; return true; }
            return false;
        }
    }
    if (*p == '[') {
        v.kind = Value::Arr; ++p; Ws(p);
        if (*p == ']') { ++p; return true; }
        for (;;) {
            v.a.emplace_back();
            if (!Parse(p, v.a.back(), depth + 1)) return false;
            Ws(p);
            if (*p == ',') { ++p; continue; }
            if (*p == ']') { ++p; return true; }
            return false;
        }
    }
    if (*p == '"') { v.kind = Value::Str; return String(p, v.s); }
    if (!strncmp(p, "true", 4)) { v.kind = Value::Bool; v.b = true; p += 4; return true; }
    if (!strncmp(p, "false", 5)) { v.kind = Value::Bool; p += 5; return true; }
    if (!strncmp(p, "null", 4)) { p += 4; return true; }
    char* end = nullptr;
    v.n = strtod(p, &end);
    if (end == p) return false;
    v.kind = Value::Num; p = end;
    return true;
}
}  // namespace detail

// false when the line is not one JSON value (a stray print from a script)
inline bool Parse(const std::string& text, Value& out) {
    const char* p = text.c_str();
    out = Value();
    if (!detail::Parse(p, out, 0)) return false;
    detail::Ws(p);
    return *p == 0;
}
}  // namespace json
