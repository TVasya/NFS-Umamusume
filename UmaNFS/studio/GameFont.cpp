// The game menus' own font in ImGui (Conduit ITC Medium Italic 21 px as UG2 has it: NFSUmaData\fonts\conduit21i.png
// + .fnt, made by tools\make_ui_font.py from GLOBAL\GLOBALA.BUN; EA-derived UG2 data may ship). Same files and format
// as Ug2Online's bmfont.cpp, but served through an ImFontLoader so every ImGui widget draws with it: each glyph is
// resampled from the sheet at the size ImGui asks for. Characters the sheet lacks come from the next (merged) font.
// .fnt "UFNT" v1: u8 ascent, descent, u16 count; count x {u16 char; u8 w, h; u16 x, y; i8 xOffset, yOffset; u16 advance}
// (yOffset from the line top).
#include "GameFont.h"
#include "../third_party/imgui/imgui_internal.h"
#include <d3dx9.h>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <vector>

namespace studio {
namespace {
struct Glyph { uint8_t w, h; uint16_t x, y; int8_t xo, yo; uint16_t adv; };
std::unordered_map<uint32_t, Glyph> g_glyphs;
std::vector<uint8_t> g_alpha;  // the sheet's coverage
int g_tw = 0, g_th = 0, g_ascent = 0, g_descent = 0;

// The sheet's line (ascent 26, descent 0) puts the capitals (rows 6..26) at its bottom: ImGui then draws text low in
// buttons and fields. Our line is rows kTop..kTop + kLine instead: capitals centred, descenders (to row 31) inside.
const float kTop = 1, kLine = 30;
float Scale(const ImFontBaked* b) { return b->Size / kLine; }

bool ContainsGlyph(ImFontAtlas*, ImFontConfig*, ImWchar c) { return g_glyphs.count(c) != 0; }

bool BakedInit(ImFontAtlas*, ImFontConfig* src, ImFontBaked* b, void*) {
    if (!src->MergeMode) {
        b->Ascent = std::ceil((g_ascent - kTop) * Scale(b));
        b->Descent = -std::ceil((kLine - (g_ascent - kTop)) * Scale(b));
    }
    return true;
}

// bilinear sample of the sheet's coverage
float Sample(float x, float y) {
    x -= 0.5f; y -= 0.5f;
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    auto at = [](int px, int py) -> float {
        if (px < 0 || py < 0 || px >= g_tw || py >= g_th) return 0;
        return g_alpha[size_t(py) * g_tw + px];
    };
    return (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) + (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
}

bool LoadGlyph(ImFontAtlas* atlas, ImFontConfig* src, ImFontBaked* b, void*, ImWchar c, ImFontGlyph* out, float* outAdvance) {
    auto it = g_glyphs.find(c);
    if (it == g_glyphs.end()) return false;
    const Glyph& g = it->second;
    const float s = Scale(b);
    const float density = src->RasterizerDensity * b->RasterizerDensity;
    if (outAdvance) { *outAdvance = g.adv * s; return true; }
    out->Codepoint = c;
    out->AdvanceX = g.adv * s;
    if (!g.w || !g.h) return true;  // space
    const float k = s * density;    // sheet pixels -> texture pixels
    const int w = std::max(1, int(std::ceil(g.w * k))), h = std::max(1, int(std::ceil(g.h * k)));
    const ImFontAtlasRectId id = ImFontAtlasPackAddRect(atlas, w, h);
    if (id == ImFontAtlasRectId_Invalid) return false;
    ImTextureRect* r = ImFontAtlasPackGetRect(atlas, id);
    std::vector<unsigned char> px(size_t(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float v = Sample(g.x + (x + 0.5f) / k, g.y + (y + 0.5f) / k);
            px[size_t(y) * w + x] = (unsigned char)std::min(255.0f, v + 0.5f);
        }
    out->X0 = g.xo * s;
    out->Y0 = (g.yo - kTop) * s;
    out->X1 = out->X0 + w / density;
    out->Y1 = out->Y0 + h / density;
    out->Visible = true;
    out->PackId = id;
    ImFontAtlasBakedSetFontGlyphBitmap(atlas, b, src, out, r, px.data(), ImTextureFormat_Alpha8, w);
    return true;
}

bool ReadAll(const std::string& p, std::vector<uint8_t>& out) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? size_t(n) : 0);
    const bool ok = n > 0 && fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}
}  // namespace

bool LoadGameFont(IDirect3DDevice9* dev, const std::string& png, const std::string& fnt) {
    std::vector<uint8_t> f;
    if (!ReadAll(fnt, f) || f.size() < 12 || memcmp(f.data(), "UFNT", 4) || *(const uint32_t*)(f.data() + 4) != 1) {
        printf("[Uma] studio font: no game font at %s\n", fnt.c_str());
        return false;
    }
    g_ascent = f[8]; g_descent = f[9];
    const uint16_t count = *(const uint16_t*)(f.data() + 10);
    if (f.size() < 12 + size_t(count) * 12 || g_ascent + g_descent <= 0) return false;
    IDirect3DTexture9* tex = nullptr;
    D3DXIMAGE_INFO info;
    if (FAILED(D3DXCreateTextureFromFileExA(dev, png.c_str(), D3DX_DEFAULT_NONPOW2, D3DX_DEFAULT_NONPOW2, 1, 0, D3DFMT_A8R8G8B8,
                                            D3DPOOL_SYSTEMMEM, D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0, &info, nullptr, &tex)) || !tex) {
        printf("[Uma] studio font: %s could not be read\n", png.c_str());
        return false;
    }
    D3DSURFACE_DESC d; tex->GetLevelDesc(0, &d);
    D3DLOCKED_RECT lr;
    if (FAILED(tex->LockRect(0, &lr, nullptr, D3DLOCK_READONLY))) { tex->Release(); return false; }
    g_tw = int(d.Width); g_th = int(d.Height);
    g_alpha.resize(size_t(g_tw) * g_th);
    for (int y = 0; y < g_th; ++y)
        for (int x = 0; x < g_tw; ++x) g_alpha[size_t(y) * g_tw + x] = ((const uint8_t*)lr.pBits)[y * lr.Pitch + x * 4 + 3];
    tex->UnlockRect(0);
    tex->Release();
    g_glyphs.clear();
    for (int i = 0; i < count; ++i) {
        const uint8_t* r = f.data() + 12 + i * 12;
        Glyph g;
        const uint16_t c = *(const uint16_t*)r;
        g.w = r[2]; g.h = r[3]; g.x = *(const uint16_t*)(r + 4); g.y = *(const uint16_t*)(r + 6);
        g.xo = (int8_t)r[8]; g.yo = (int8_t)r[9]; g.adv = *(const uint16_t*)(r + 10);
        if (g.x + g.w <= g_tw && g.y + g.h <= g_th) g_glyphs[c] = g;
    }
    printf("[Uma] studio font: the game's menu font, %d glyphs, sheet %dx%d\n", int(g_glyphs.size()), g_tw, g_th);
    return !g_glyphs.empty();
}

ImFont* AddGameFont(ImFontAtlas* atlas, float size) {
    static ImFontLoader loader;
    loader.Name = "ug2-glyph-sheet";
    loader.FontSrcContainsGlyph = ContainsGlyph;
    loader.FontBakedInit = BakedInit;
    loader.FontBakedLoadGlyph = LoadGlyph;
    ImFontConfig cfg;
    cfg.FontLoader = &loader;
    cfg.SizePixels = size;
    strcpy_s(cfg.Name, "UG2 Conduit ITC 21i");
    return atlas->AddFont(&cfg);
}

}  // namespace studio
