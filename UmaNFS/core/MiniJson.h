// Minimal JSON reader (session 16: Scripts\NFSUmaData\slots.json). Objects, arrays, strings (with \uXXXX -> UTF-8),
// numbers, true / false / null. Game-agnostic. Parse() returns a Null value and sets `error` on bad input.
#pragma once
#include <string>
#include <utility>
#include <vector>

namespace core {

struct Json {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> a;
    std::vector<std::pair<std::string, Json>> o;

    const Json& operator[](const char* key) const {
        static const Json none;
        for (const auto& [k, v] : o) if (k == key) return v;
        return none;
    }
    const std::string& str() const { return s; }

    static Json Parse(const std::string& text, std::string* error = nullptr) {
        size_t i = 0;
        std::string err;
        Json v = Value(text, i, err);
        Skip(text, i);
        if (err.empty() && i != text.size()) err = "trailing characters at " + std::to_string(i);
        if (error) *error = err;
        return err.empty() ? v : Json{};
    }

private:
    static void Skip(const std::string& t, size_t& i) {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) ++i;
        if (i == 0 && t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB) i = 3;  // BOM
    }
    static void Utf8(std::string& out, unsigned c) {
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 63)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
    }
    static bool Str(const std::string& t, size_t& i, std::string& out, std::string& err) {
        ++i;  // opening quote
        while (i < t.size() && t[i] != '"') {
            char c = t[i++];
            if (c != '\\') { out += c; continue; }
            if (i >= t.size()) break;
            switch (char e = t[i++]) {
                case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break;
                case 'b': out += '\b'; break; case 'f': out += '\f'; break;
                case 'u': {
                    if (i + 4 > t.size()) { err = "bad \\u escape"; return false; }
                    unsigned c1 = std::stoul(t.substr(i, 4), nullptr, 16); i += 4;
                    if (c1 >= 0xD800 && c1 < 0xDC00 && i + 6 <= t.size() && t[i] == '\\' && t[i + 1] == 'u') {
                        unsigned c2 = std::stoul(t.substr(i + 2, 4), nullptr, 16); i += 6;
                        c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                    }
                    Utf8(out, c1);
                    break;
                }
                default: out += e;  // \" \\ \/
            }
        }
        if (i >= t.size()) { err = "unterminated string"; return false; }
        ++i;
        return true;
    }
    static Json Value(const std::string& t, size_t& i, std::string& err) {
        Json v;
        Skip(t, i);
        if (i >= t.size()) { err = "unexpected end"; return v; }
        const char c = t[i];
        if (c == '{') {
            v.type = Object; ++i; Skip(t, i);
            if (i < t.size() && t[i] == '}') { ++i; return v; }
            while (err.empty()) {
                Skip(t, i);
                if (i >= t.size() || t[i] != '"') { err = "key expected at " + std::to_string(i); break; }
                std::string k;
                if (!Str(t, i, k, err)) break;
                Skip(t, i);
                if (i >= t.size() || t[i] != ':') { err = "':' expected at " + std::to_string(i); break; }
                ++i;
                Json item = Value(t, i, err);
                v.o.emplace_back(std::move(k), std::move(item));
                Skip(t, i);
                if (i < t.size() && t[i] == ',') { ++i; continue; }
                if (i < t.size() && t[i] == '}') { ++i; break; }
                err = "',' or '}' expected at " + std::to_string(i);
            }
        } else if (c == '[') {
            v.type = Array; ++i; Skip(t, i);
            if (i < t.size() && t[i] == ']') { ++i; return v; }
            while (err.empty()) {
                v.a.push_back(Value(t, i, err));
                Skip(t, i);
                if (i < t.size() && t[i] == ',') { ++i; continue; }
                if (i < t.size() && t[i] == ']') { ++i; break; }
                err = "',' or ']' expected at " + std::to_string(i);
            }
        } else if (c == '"') {
            v.type = String;
            Str(t, i, v.s, err);
        } else if (t.compare(i, 4, "true") == 0) { v.type = Bool; v.b = true; i += 4; }
        else if (t.compare(i, 5, "false") == 0) { v.type = Bool; i += 5; }
        else if (t.compare(i, 4, "null") == 0) { i += 4; }
        else {
            size_t used = 0;
            try { v.n = std::stod(t.substr(i, 32), &used); } catch (...) { used = 0; }
            if (!used) err = "bad value at " + std::to_string(i);
            v.type = Number; i += used;
        }
        return v;
    }
};

}  // namespace core
