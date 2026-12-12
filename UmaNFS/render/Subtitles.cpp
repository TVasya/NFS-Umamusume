#include "Subtitles.h"
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>
#include <cstdio>

namespace render {
namespace subtitles {
namespace {

using EndSceneFn = HRESULT(WINAPI*)(IDirect3DDevice9*);
using ResetFn = HRESULT(WINAPI*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
EndSceneFn g_endScene = nullptr, g_base = nullptr;  // chained one, the first one we saw
unsigned g_calls = 0, g_draws = 0;                   // EndScene calls / of them into the back buffer (log)
ResetFn g_reset = nullptr;

ID3DXFont* g_font = nullptr;
ID3DXSprite* g_sprite = nullptr;
IDirect3DTexture9* g_white = nullptr;  // 1x1, for the box
int g_fontPx = 0;
IDirect3DTexture9* g_boxTex = nullptr;
int g_boxW = 0, g_boxH = 0, g_boxPx = 0;

float g_scale = 1;

std::string g_speaker, g_text;
bool g_shown = false;
float g_alpha = 0;
DWORD g_lastTick = 0;

constexpr float kSlant = 0.2f;  // as uistyle.h
constexpr D3DCOLOR kLime = D3DCOLOR_ARGB(255, 202, 244, 138), kFrame = D3DCOLOR_ARGB(255, 197, 218, 165);

D3DCOLOR Fade(D3DCOLOR c, float a) { return (c & 0xFFFFFF) | (D3DCOLOR(((c >> 24) & 0xFF) * a) << 24); }

void Release() {
    if (g_font) g_font->Release();
    if (g_sprite) g_sprite->Release();
    if (g_white) g_white->Release();
    if (g_boxTex) g_boxTex->Release();
    g_font = nullptr; g_sprite = nullptr; g_white = nullptr; g_fontPx = 0; g_boxTex = nullptr;
}

int CALLBACK HasFace(const LOGFONTA*, const TEXTMETRICA*, DWORD, LPARAM found) { *(bool*)found = true; return 0; }

bool FaceInstalled(const std::string& face) {
    LOGFONTA lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    strncpy_s(lf.lfFaceName, face.c_str(), _TRUNCATE);
    bool found = false;
    HDC dc = GetDC(nullptr);
    EnumFontFamiliesExA(dc, &lf, HasFace, (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    return found;
}

std::string g_fontDir, g_face = "Conduit ITC";
float g_slant = kSlant;  // 0 with the game's own (italic) font

bool Create(IDirect3DDevice9* dev, int px) {
    Release();
    static bool fontsAdded = false;
    if (!fontsAdded && !g_fontDir.empty()) {  // fonts the user put in NFSUmaData\fonts (private to this process)
        fontsAdded = true;
        WIN32_FIND_DATAA f;
        HANDLE h = FindFirstFileA((g_fontDir + "*.*").c_str(), &f);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                std::string n = f.cFileName;
                if (n.size() > 4 && (_stricmp(n.c_str() + n.size() - 4, ".ttf") == 0 || _stricmp(n.c_str() + n.size() - 4, ".otf") == 0))
                    printf("[Uma] subtitles: font %s %s\n", n.c_str(),
                           AddFontResourceExA((g_fontDir + n).c_str(), FR_PRIVATE, nullptr) ? "added" : "not loaded");
            } while (FindNextFileA(h, &f));
            FindClose(h);
        }
    }
    // the game's menu font (Conduit ITC Medium Italic: FNGs use ConduitMdITC_TT21i.ffn) if present, already italic;
    // else Bahnschrift SemiBold slanted (Windows 10+). Negative height = the letters' height, not the cell's.
    const bool own = FaceInstalled(g_face);
    g_slant = own ? 0.0f : kSlant;
    if (FAILED(D3DXCreateFontA(dev, -px, 0, own ? FW_MEDIUM : FW_SEMIBOLD, 1, own, DEFAULT_CHARSET, OUT_TT_PRECIS,
                               ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, own ? g_face.c_str() : "Bahnschrift", &g_font)))
        return false;
    static bool logged = false;
    if (!logged) { logged = true; printf("[Uma] subtitles: font %s\n", own ? g_face.c_str() : "Bahnschrift (fallback, slanted)"); }
    if (FAILED(D3DXCreateSprite(dev, &g_sprite))) { Release(); return false; }
    if (SUCCEEDED(dev->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_white, nullptr))) {
        D3DLOCKED_RECT r;
        if (SUCCEEDED(g_white->LockRect(0, &r, nullptr, 0))) { *(DWORD*)r.pBits = 0xFFFFFFFF; g_white->UnlockRect(0); }
    }
    g_fontPx = px;
    return true;
}

// The dialog box as uistyle.h Frame draws it: black backing (alpha 225 there, see-through here) with rounded corners
// (radius 0.55 x text size) and a pale lime frame. Drawn into a texture of the box's own size, remade when it changes.

void RoundedBox(IDirect3DDevice9* dev, int x0, int y0, int w, int h, int px, float alpha) {
    if (!g_boxTex || w != g_boxW || h != g_boxH || px != g_boxPx) {
        if (g_boxTex) g_boxTex->Release();
        g_boxTex = nullptr;
        if (FAILED(dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_boxTex, nullptr))) return;
        g_boxW = w; g_boxH = h; g_boxPx = px;
        const float rad = px * 0.55f, t = std::max(2.0f, px * 0.12f);
        D3DLOCKED_RECT lr;
        if (FAILED(g_boxTex->LockRect(0, &lr, nullptr, 0))) return;
        for (int y = 0; y < h; ++y) {
            DWORD* row = (DWORD*)((uint8_t*)lr.pBits + y * lr.Pitch);
            for (int x = 0; x < w; ++x) {
                // distance inside the rounded rectangle's edge (pixel centres)
                const float px_ = x + 0.5f, py = y + 0.5f;
                const float cx = std::min(std::max(px_, rad), w - rad), cy = std::min(std::max(py, rad), h - rad);
                const float dx = px_ - cx, dy = py - cy;
                const bool corner = (px_ < rad || px_ > w - rad) && (py < rad || py > h - rad);
                const float inside = corner ? rad - std::sqrt(dx * dx + dy * dy)
                                            : std::min(std::min(px_, w - px_), std::min(py, h - py));
                const float cover = std::min(std::max(inside + 0.5f, 0.0f), 1.0f);       // anti-aliased edge
                const float frame = std::min(std::max(t - inside + 0.5f, 0.0f), 1.0f);   // within t of the edge
                const float a = cover * (frame + (1 - frame) * (170.0f / 255.0f));
                const float r = 197 * frame, g = 218 * frame, b = 165 * frame;  // over black
                const float k = a > 0 ? 1 / a : 0;  // straight (not premultiplied) colour
                row[x] = D3DCOLOR_ARGB(int(a * 255), int(std::min(r * cover * k, 255.0f)),
                                       int(std::min(g * cover * k, 255.0f)), int(std::min(b * cover * k, 255.0f)));
            }
        }
        g_boxTex->UnlockRect(0);
    }
    D3DXMATRIX m;
    D3DXMatrixTranslation(&m, float(x0), float(y0), 0);
    g_sprite->SetTransform(&m);
    g_sprite->Draw(g_boxTex, nullptr, nullptr, nullptr, D3DCOLOR_ARGB(int(alpha * 255), 255, 255, 255));
}

// text in r, sheared around the middle of the rectangle like italics
void Slanted(const std::string& s, RECT r, DWORD fmt, D3DCOLOR c) {
    D3DXMATRIX m;
    D3DXMatrixIdentity(&m);
    m._21 = -g_slant;
    m._41 = g_slant * 0.5f * float(r.top + r.bottom);
    g_sprite->SetTransform(&m);
    g_font->DrawTextA(g_sprite, s.c_str(), -1, &r, fmt, c);
}

// The game's own menu font (tools/extractor/make_ui_font.py: fonts\conduit21i.png + .fnt): white glyphs in an
// atlas, coverage in alpha, tinted per draw.
struct GameFont {
    struct Glyph { uint8_t w, h; uint16_t x, y; int8_t xo, yo; uint16_t adv; };
    std::map<uint16_t, Glyph> glyphs;
    uint8_t ascent = 0, descent = 0;
    IDirect3DTexture9* tex = nullptr;
    bool tried = false;
} g_gf;

bool LoadGameFont(IDirect3DDevice9* dev) {
    if (g_gf.tex) return true;
    if (g_gf.tried || g_fontDir.empty()) return false;
    g_gf.tried = true;
    FILE* f = nullptr;
    if (fopen_s(&f, (g_fontDir + "conduit21i.fnt").c_str(), "rb") || !f) return false;
    char magic[4]; uint32_t ver = 0; uint16_t n = 0;
    bool ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "UFNT", 4) && fread(&ver, 4, 1, f) == 1 &&
              fread(&g_gf.ascent, 1, 1, f) == 1 && fread(&g_gf.descent, 1, 1, f) == 1 && fread(&n, 2, 1, f) == 1;
    for (uint16_t i = 0; ok && i < n; ++i) {
        uint16_t c; GameFont::Glyph g;
        ok = fread(&c, 2, 1, f) == 1 && fread(&g.w, 1, 1, f) == 1 && fread(&g.h, 1, 1, f) == 1 && fread(&g.x, 2, 1, f) == 1 &&
             fread(&g.y, 2, 1, f) == 1 && fread(&g.xo, 1, 1, f) == 1 && fread(&g.yo, 1, 1, f) == 1 && fread(&g.adv, 2, 1, f) == 1;
        if (ok) g_gf.glyphs[c] = g;
    }
    fclose(f);
    if (!ok || FAILED(D3DXCreateTextureFromFileExA(dev, (g_fontDir + "conduit21i.png").c_str(), D3DX_DEFAULT_NONPOW2,
                                                   D3DX_DEFAULT_NONPOW2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                                                   D3DX_FILTER_NONE, D3DX_FILTER_NONE, 0, nullptr, nullptr, &g_gf.tex))) {
        printf("[Uma] subtitles: the game font (fonts\\conduit21i) is missing, using a Windows font\n");
        g_gf.glyphs.clear();
        return false;
    }
    printf("[Uma] subtitles: the game's font, %zu glyphs\n", g_gf.glyphs.size());
    return true;
}

const GameFont::Glyph* GlyphOf(unsigned char c) {
    auto it = g_gf.glyphs.find(c);
    if (it == g_gf.glyphs.end()) it = g_gf.glyphs.find('?');
    return it == g_gf.glyphs.end() ? nullptr : &it->second;
}

float Width(const std::string& s, float scale) {
    float w = 0;
    for (unsigned char c : s) if (const auto* g = GlyphOf(c)) w += g->adv * scale;
    return w;
}

// the ink of a line (where its pixels are, not its advances): left = the first glyph's offset, right = the last
// glyph's right edge (italic letters lean past their advance)
void Ink(const std::string& s, float scale, float& left, float& right) {
    float pen = 0;
    left = right = 0;
    bool first = true;
    for (unsigned char c : s) {
        const auto* g = GlyphOf(c);
        if (!g) continue;
        if (g->w) {
            if (first) left = g->xo * scale;
            first = false;
            right = pen + (g->xo + g->w) * scale;
        }
        pen += g->adv * scale;
    }
}

std::vector<std::string> Wrap(const std::string& text, float maxW, float scale) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flush = [&]() {
        if (word.empty()) return;
        std::string t = line.empty() ? word : line + " " + word;
        if (!line.empty() && Width(t, scale) > maxW) { lines.push_back(line); line = word; }
        else line = t;
        word.clear();
    };
    for (char c : text) { if (c == ' ') flush(); else word += c; }
    flush();
    if (!line.empty()) lines.push_back(line);
    return lines;
}

void Glyphs(const std::string& s, float x, float y, float scale, D3DCOLOR c) {
    for (unsigned char ch : s) {
        const auto* g = GlyphOf(ch);
        if (!g) continue;
        if (g->w && g->h) {
            RECT src{g->x, g->y, g->x + g->w, g->y + g->h};
            D3DXMATRIX m;
            D3DXMatrixTransformation2D(&m, nullptr, 0, &D3DXVECTOR2(scale, scale), nullptr, 0,
                                       &D3DXVECTOR2(x + g->xo * scale, y + g->yo * scale));
            g_sprite->SetTransform(&m);
            g_sprite->Draw(g_gf.tex, &src, nullptr, nullptr, c);
        }
        x += g->adv * scale;
    }
}

// anyTarget: the caller knows this is the final picture (the game's overlay point), whatever surface is bound
void Advance() {
    const DWORD now = GetTickCount();
    const float dt = g_lastTick ? std::min(float(now - g_lastTick) / 1000.0f, 0.1f) : 0.0f;
    g_lastTick = now;
    g_alpha = std::min(std::max(g_alpha + (g_shown ? dt : -dt) * 5.0f, 0.0f), 1.0f);  // ~0.2 s fades
}

void Draw(IDirect3DDevice9* dev, bool anyTarget = false) {
    Advance();
    if (g_alpha <= 0 || g_text.empty()) return;
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    D3DSURFACE_DESC d;
    bb->GetDesc(&d);
    const int px = std::max(12, int(d.Height * 0.032f * g_scale));
    if ((px != g_fontPx || !g_font) && !Create(dev, px)) { bb->Release(); return; }
    // inside the game's EndScene: only the scene drawn into the back buffer (not reflections / render targets)
    IDirect3DSurface9* rt = nullptr;
    dev->GetRenderTarget(0, &rt);
    const bool toScreen = anyTarget || rt == bb;
    if (rt) rt->Release();
    if (toScreen && LoadGameFont(dev)) {
        ++g_draws;
        dev->SetVertexShader(nullptr);
        dev->SetPixelShader(nullptr);
        // the game's own glyphs: left-aligned lines like its dialogs, wrapped at 60% of the width
        const float s = px / float(g_gf.ascent ? g_gf.ascent : 26) * 1.15f;
        // glyph cell: caps from 6 to the baseline at 26, descenders to 31 (make_ui_font.py); lines 34 apart, the
        // name a little further from the text; margins measured from the ink so left and right look the same
        const float capTop = 6 * s, inkBottom = 31 * s, lineH = 34 * s, nameGap = g_speaker.empty() ? 0 : 6 * s;
        const int padX = int(px * 0.6f), padY = int(px * 0.6f);  // same margin all round (Vasya: 1.1x read too wide)
        const auto lines = Wrap(g_text, d.Width * 0.6f, s);
        std::vector<std::string> rows;
        if (!g_speaker.empty()) rows.push_back(g_speaker);
        rows.insert(rows.end(), lines.begin(), lines.end());
        float inkL = 1e9f, inkR = -1e9f;
        for (const auto& r : rows) { float l, rr; Ink(r, s, l, rr); inkL = std::min(inkL, l); inkR = std::max(inkR, rr); }
        if (rows.empty()) { inkL = inkR = 0; }
        const int boxW = std::min(int(d.Width) - 2 * padX, int(inkR - inkL) + 2 * padX);
        const int boxH = int(2 * padY + (rows.size() - 1) * lineH + nameGap + inkBottom - capTop);
        const int x0 = (int(d.Width) - boxW) / 2, y1 = int(d.Height * 0.86f), y0 = y1 - boxH;
        g_sprite->Begin(D3DXSPRITE_ALPHABLEND);
        RoundedBox(dev, x0, y0, boxW, boxH, px, g_alpha);
        const float tx = x0 + padX - inkL;
        float y = y0 + padY - capTop;
        if (!g_speaker.empty()) { Glyphs(g_speaker, tx, y, s, Fade(kLime, g_alpha)); y += lineH + nameGap; }
        for (const auto& l : lines) { Glyphs(l, tx, y, s, Fade(0xFFFFFFFF, g_alpha)); y += lineH; }
        g_sprite->End();
    } else if (toScreen) {
        ++g_draws;
        dev->SetVertexShader(nullptr);  // the game may leave its shaders bound; the sprite draws fixed-function
        dev->SetPixelShader(nullptr);
        // up to 60% of the width, centred, low on the screen (above the bottom HUD gauges' tops)
        const int w = int(d.Width * 0.6f), pad = px / 2;
        const DWORD fmt = DT_CENTER | DT_WORDBREAK | DT_NOCLIP;
        RECT tr{0, 0, w, 0};
        g_font->DrawTextA(nullptr, g_text.c_str(), -1, &tr, fmt | DT_CALCRECT, 0);
        RECT nr0{0, 0, w, 0};
        if (!g_speaker.empty()) g_font->DrawTextA(nullptr, g_speaker.c_str(), -1, &nr0, DT_CALCRECT, 0);
        const int th = tr.bottom - tr.top, nameH = nr0.bottom - nr0.top;
        const int boxW = std::min(int(d.Width) - 2 * pad, std::max<int>(tr.right - tr.left, px * 8) + 4 * pad);
        const int boxH = nameH + th + 2 * pad;
        const int x0 = (int(d.Width) - boxW) / 2, y1 = int(d.Height * 0.86f), y0 = y1 - boxH;
        g_sprite->Begin(D3DXSPRITE_ALPHABLEND);
        RoundedBox(dev, x0, y0, boxW, boxH, px, g_alpha);
        const int tx0 = (int(d.Width) - w) / 2;
        if (nameH) {
            RECT nr{x0 + 2 * pad, y0 + pad / 2, x0 + boxW - 2 * pad, y0 + pad / 2 + nameH};
            Slanted(g_speaker, nr, DT_LEFT | DT_NOCLIP, Fade(kLime, g_alpha));
        }
        RECT r{tx0, y0 + pad + nameH, tx0 + w, y0 + pad + nameH + th};
        Slanted(g_text, r, fmt, Fade(D3DCOLOR_ARGB(255, 255, 255, 255), g_alpha));  // no shadow, as the game
        g_sprite->End();
    }
    bb->Release();
}

bool g_inside = false;
HRESULT WINAPI Hook_EndScene(IDirect3DDevice9* dev) {
    if (g_inside) return g_base(dev);  // someone chained back to us: break the loop with the device's own
    g_inside = true;
    ++g_calls;
    Draw(dev);
    HRESULT hr = g_endScene(dev);
    g_inside = false;
    return hr;
}

HRESULT WINAPI Hook_Reset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* p) {
    if (g_font) g_font->OnLostDevice();
    if (g_sprite) g_sprite->OnLostDevice();
    HRESULT hr = g_reset(dev, p);
    if (g_font) g_font->OnResetDevice();
    if (g_sprite) g_sprite->OnResetDevice();
    return hr;
}

template <class F> void Patch(void** slot, F hook, F& original) {
    DWORD prot;
    VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &prot);
    original = F(*slot);
    *slot = (void*)hook;
    VirtualProtect(slot, sizeof(void*), prot, &prot);
}

}  // namespace

// IDirect3DDevice9 vtable: 16 Reset, 42 EndScene (the game calls it through the vtable once per frame, Ug2Online's
// overlay too); whoever patched before us is chained. Hooked once: hooking again over a mod that put the pointer
// back (the annihilator test harness does) crashed the game seconds later (2026-11-12). If our EndScene stops being
// called, Install draws the subtitles itself from the world draw (under the HUD, but shown).
// hook = false ([Voice] SubtitleHook=0): no EndScene hook at all, drawn from the world draw. The annihilator test
// harness's own EndScene hook and ours crash the game together (2026-11-12); deploy -FastTest sets it.
void Install(IDirect3DDevice9* dev, bool hook) {
    if (!dev) return;
    if (!hook) { Draw(dev); return; }
    void** vt = *(void***)dev;
    static unsigned lastCalls = 0, idleFrames = 0;
    if (!g_endScene) {
        Patch(&vt[42], &Hook_EndScene, g_endScene);
        g_base = g_endScene;
        printf("[Uma] subtitles: EndScene hooked (chained to %p)\n", (void*)g_endScene);
    } else if (g_calls == lastCalls) {
        if (++idleFrames == 3) printf("[Uma] subtitles: our EndScene is no longer called (another mod replaced it): drawn from the world draw\n");
        if (idleFrames >= 3) Draw(dev);
    } else idleFrames = 0;
    lastCalls = g_calls;
    if (!g_reset) Patch(&vt[16], &Hook_Reset, g_reset);
    static DWORD logAt = GetTickCount() + 10000;
    if (logAt && GetTickCount() > logAt) {
        logAt = 0;
        printf("[Uma] subtitles: %u EndScene calls in the first 10 s, %u into the back buffer\n", g_calls, g_draws);
    }
}

void DrawOverlay(IDirect3DDevice9* dev) {
    if (dev) Draw(dev, true);
}

void Show(const std::string& speaker, const std::string& text) { g_speaker = speaker; g_text = text; g_shown = true; }
void Hide() { g_shown = false; }
void Step(std::string& speaker, std::string& text, float& alpha, float& scale) {
    Advance();
    speaker = g_speaker; text = g_text; alpha = g_text.empty() ? 0.0f : g_alpha; scale = g_scale;
}
void SetFont(const std::string& dir, const std::string& face) {
    g_fontDir = dir;
    if (!face.empty()) g_face = face;
}
void SetScale(float s) { g_scale = std::min(std::max(s, 0.3f), 3.0f); }

}  // namespace subtitles
}  // namespace render
