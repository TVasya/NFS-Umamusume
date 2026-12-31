#include "StudioUi.h"
#include "Anim.h"
#define PanelPos(win, pos, pivot) PanelPosXY(win, (pos).x, (pos).y, (pivot).x, (pivot).y)
#include "GameFont.h"
#include "Ik.h"
#include "../third_party/imgui/imgui.h"
#include "../third_party/imgui/imgui_internal.h"
#include "../third_party/imgui/imgui_impl_dx9.h"
#include "../render/SelectionOutline.h"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <utility>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace studio {

// ---- input: polled mouse position / buttons; the wheel and typed text come from the game window's messages ----
namespace {
CRITICAL_SECTION g_lock;
struct Event { UINT msg; WPARAM w; };
std::vector<Event> g_events;
WNDPROC g_oldProc = nullptr;
bool g_collect = false;  // only while the panel is drawn (else nothing piles up)
// closing the game window with unsaved scene changes: held back, the panel asks (Unsaved changes popup)
volatile bool g_guardClose = false, g_closeRequested = false, g_closeBypass = false;

LRESULT CALLBACK StudioWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_guardClose && !g_closeBypass && (m == WM_CLOSE || (m == WM_SYSCOMMAND && (w & 0xFFF0) == SC_CLOSE))) {
        g_closeRequested = true;
        return 0;
    }
    if (g_collect && (m == WM_MOUSEWHEEL || m == WM_CHAR || m == WM_KEYDOWN || m == WM_KEYUP)) {
        EnterCriticalSection(&g_lock);
        g_events.push_back({m, w});
        LeaveCriticalSection(&g_lock);
    }
    return CallWindowProcW(g_oldProc, h, m, w, l);
}

ImGuiKey KeyOf(WPARAM vk) {
    switch (vk) {
    case VK_BACK: return ImGuiKey_Backspace;
    case VK_DELETE: return ImGuiKey_Delete;
    case VK_LEFT: return ImGuiKey_LeftArrow;
    case VK_RIGHT: return ImGuiKey_RightArrow;
    case VK_UP: return ImGuiKey_UpArrow;
    case VK_DOWN: return ImGuiKey_DownArrow;
    case VK_HOME: return ImGuiKey_Home;
    case VK_END: return ImGuiKey_End;
    case VK_RETURN: return ImGuiKey_Enter;
    case VK_ESCAPE: return ImGuiKey_Escape;
    case VK_TAB: return ImGuiKey_Tab;
    case 'A': return ImGuiKey_A;
    case 'C': return ImGuiKey_C;
    case 'V': return ImGuiKey_V;
    case 'X': return ImGuiKey_X;
    case 'Y': return ImGuiKey_Y;
    case 'Z': return ImGuiKey_Z;
    case 'R': return ImGuiKey_R;
    case 'S': return ImGuiKey_S;
    case 'F': return ImGuiKey_F;
    case 'G': return ImGuiKey_G;
    case 'I': return ImGuiKey_I;
    case 'M': return ImGuiKey_M;
    case 'O': return ImGuiKey_O;
    case VK_NUMPAD0: return ImGuiKey_Keypad0;  // (was missing: Numpad 0 never looked through a camera)
    case VK_OEM_PERIOD: return ImGuiKey_Period;
    case VK_SPACE: return ImGuiKey_Space;
    default: return ImGuiKey_None;
    }
}

// ---- device reset: ImGui's buffers and font texture are in the default pool ----
typedef HRESULT(__stdcall* ResetFn)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
ResetFn g_origReset = nullptr;
ImGuiContext* g_ctx = nullptr;
HRESULT __stdcall HkReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* p) {
    ImGuiContext* cur = ImGui::GetCurrentContext();
    if (g_ctx) { ImGui::SetCurrentContext(g_ctx); ImGui_ImplDX9_InvalidateDeviceObjects(); }
    render::ReleaseSelectionOutline();
    HRESULT hr = g_origReset(dev, p);
    if (g_ctx && SUCCEEDED(hr)) ImGui_ImplDX9_CreateDeviceObjects();
    ImGui::SetCurrentContext(cur);
    return hr;
}
void HookReset(IDirect3DDevice9* dev) {
    if (g_origReset) return;
    void** vt = *(void***)dev;
    DWORD old;
    if (!VirtualProtect(&vt[16], 4, PAGE_READWRITE, &old)) return;
    g_origReset = (ResetFn)vt[16];  // whatever is there (Ug2Online hooks it too): chained
    vt[16] = (void*)&HkReset;
    VirtualProtect(&vt[16], 4, old, &old);
}

// UG2's look (its pause / options screens; colours from Ug2Online's uistyle.h): rounded black panels with a pale lime
// edge, see-through grey insets, black buttons with a light outline, lime titles and picks, white slanted text.
const ImU32 kLime = IM_COL32(202, 244, 138, 255), kFrameCol = IM_COL32(197, 218, 165, 255);
// selected but not the active one (Blender: the active is the lighter colour, the rest darker)
const ImU32 kLimeDim = IM_COL32(120, 175, 45, 255);
const float kSlant = 0.2f;  // ~11 degrees, as the game's Conduit ITC Italic
void Ug2Style() {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 12; s.ChildRounding = 8; s.FrameRounding = 8; s.PopupRounding = 8;
    s.GrabRounding = 8; s.ScrollbarRounding = 6; s.TabRounding = 8;
    s.WindowBorderSize = 2.5f; s.FrameBorderSize = 1.5f; s.PopupBorderSize = 2;
    s.WindowPadding = ImVec2(14, 12); s.FramePadding = ImVec2(10, 5); s.ItemSpacing = ImVec2(8, 7);
    s.GrabMinSize = 16; s.ScrollbarSize = 12;
    s.WindowTitleAlign = ImVec2(0, 0.5f);
    s.AntiAliasedLinesUseTex = false;  // only glyphs sample the font atlas (SlantGlyphs tells them apart by that)
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime), pale = ImGui::ColorConvertU32ToFloat4(kFrameCol);
    const ImVec4 black(0.0f, 0.0f, 0.0f, 0.82f), inset(52 / 255.f, 52 / 255.f, 52 / 255.f, 0.55f);
    const ImVec4 outline(215 / 255.f, 215 / 255.f, 215 / 255.f, 0.85f), limeLow(lime.x, lime.y, lime.z, 0.22f);
    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg] = black;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = ImVec4(0.02f, 0.02f, 0.02f, 0.95f);
    c[ImGuiCol_Border] = pale;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = inset;                       // sliders, fields, lists: the grey see-through inset
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.30f, 0.32f, 0.27f, 0.70f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.30f, 0.34f, 0.24f, 0.85f);
    c[ImGuiCol_TitleBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TitleBgActive] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TitleBgCollapsed] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_Button] = ImVec4(0, 0, 0, 0.9f);        // black, light outline (Border while a button is drawn)
    c[ImGuiCol_ButtonHovered] = ImVec4(0.10f, 0.12f, 0.07f, 0.95f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.26f, 0.12f, 1);
    c[ImGuiCol_Header] = ImVec4(0.06f, 0.06f, 0.06f, 0.85f);   // the picked row: dark (+ lime outline / text)
    c[ImGuiCol_HeaderHovered] = ImVec4(0.14f, 0.15f, 0.12f, 0.85f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.20f, 0.24f, 0.14f, 0.9f);
    c[ImGuiCol_CheckMark] = lime;
    c[ImGuiCol_CheckboxSelectedBg] = inset;  // ImGui's default is blue (Vasya)
    c[ImGuiCol_SliderGrab] = ImVec4(1, 1, 1, 0.95f);   // the white knob
    c[ImGuiCol_SliderGrabActive] = lime;
    c[ImGuiCol_Text] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_TextDisabled] = ImVec4(0.66f, 0.68f, 0.64f, 1);
    c[ImGuiCol_Separator] = ImVec4(1, 1, 1, 0.22f);    // the dialogs' thin bar
    c[ImGuiCol_ScrollbarBg] = ImVec4(1, 1, 1, 0.10f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.55f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.75f);
    c[ImGuiCol_ScrollbarGrabActive] = lime;
    c[ImGuiCol_NavHighlight] = lime;
    (void)outline;
}

// UG2's text is italic: every glyph quad is sheared around its own bottom edge. Glyphs are the only quads that
// sample the atlas away from its white pixel (AntiAliasedLinesUseTex off); PrimRectUV writes tl, tr, br, bl.
void SlantGlyphs(ImDrawData* dd) {
    const ImVec2 white = ImGui::GetIO().Fonts->TexUvWhitePixel;
    for (ImDrawList* dl : dd->CmdLists) {
        ImDrawVert* v = dl->VtxBuffer.Data;
        const int n = dl->VtxBuffer.Size;
        for (int i = 0; i + 3 < n;) {
            const bool glyph = (v[i].uv.x != white.x || v[i].uv.y != white.y) &&
                               v[i].pos.y == v[i + 1].pos.y && v[i + 2].pos.y == v[i + 3].pos.y &&
                               v[i].pos.x == v[i + 3].pos.x && v[i + 1].pos.x == v[i + 2].pos.x;
            if (!glyph) { ++i; continue; }
            const float base = v[i + 2].pos.y;
            for (int k = 0; k < 4; ++k) v[i + k].pos.x += (base - v[i + k].pos.y) * kSlant;
            i += 4;
        }
    }
}

// a section title as the game draws them: lime text on a thin bar
// a round arrow button as on the game's option rows (light ring, lime when hovered); dir -1 left, +1 right
bool ArrowButton(const char* id, int dir, float size) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool hit = ImGui::InvisibleButton(id, ImVec2(size, size));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 col = ImGui::IsItemHovered() ? kLime : IM_COL32(215, 215, 215, 255);
    const ImVec2 c(p.x + size * 0.5f, p.y + size * 0.5f);
    const float r = size * 0.42f;
    dl->AddCircleFilled(c, r, IM_COL32(0, 0, 0, 120));
    dl->AddCircle(c, r, col, 0, std::max(1.5f, size * 0.07f));
    const float a = r * 0.45f;  // an arrow: shaft and head
    const float t = std::max(1.5f, size * 0.07f);
    dl->AddLine(ImVec2(c.x - a * dir, c.y), ImVec2(c.x + a * dir, c.y), col, t);
    dl->AddLine(ImVec2(c.x + a * dir, c.y), ImVec2(c.x + a * dir * 0.1f, c.y - a * 0.8f), col, t);
    dl->AddLine(ImVec2(c.x + a * dir, c.y), ImVec2(c.x + a * dir * 0.1f, c.y + a * 0.8f), col, t);
    return hit;
}

// Blender's property colours for the active Uma's animated fields (manual, Animation > Introduction > state colors):
// yellow = keyed on this frame, green = animated (keys elsewhere), orange = changed from the keyed value (not keyed
// yet), none = no keys. A field is found by its address in the live pose / FK (so every widget that edits one gets
// its colour without per-widget code); option buttons and pickers say their field with AnimField.
struct AnimTint {
    const PoseSettings* live = nullptr; const Fk* liveFk = nullptr;
    const UndoState* eval = nullptr; bool keyHere = false;
    const std::set<std::string>* keyed = nullptr, *keyedHere = nullptr;  // per channel (keying rework)
    const void* field = nullptr; size_t fieldSize = 0;  // AnimField: the option group being drawn
    std::string hovered;  // the channel of the field under the mouse this frame (I keys it)
    // the camera / light panel being drawn (polish): its fields share one state, worked out once for the object
    const void* obj = nullptr; size_t objSize = 0; ImU32 objState = 0;
} g_tint;
std::string g_hoveredPrev;  // ...last frame's (I may be read before the panels are drawn)
// the animator channel (studio/Anim.h) a live pose / FK field belongs to; "" = not keyable
std::string FieldChannel(const void* p, size_t n) {
    const AnimTint& t = g_tint;
    if (!t.live || !p) return {};
    const char* c = static_cast<const char*>(p);
    auto in = [&](const void* f, size_t fn) { const char* F = static_cast<const char*>(f); return c >= F && c + n <= F + fn; };
    const PoseSettings& L = *t.live;
#define UMA_IN(x) in(&L.x, sizeof L.x)
    if (UMA_IN(pos) || UMA_IN(rot) || UMA_IN(scale) || UMA_IN(yaw) || UMA_IN(stayOnGround)) return "place";
    if (UMA_IN(clipOn) || UMA_IN(tpose) || UMA_IN(clipFile) || UMA_IN(speed)) return "motion";
    if (UMA_IN(partFace) || UMA_IN(partWeight) || UMA_IN(comicEye) || UMA_IN(comicSize) || UMA_IN(comicDepth) || UMA_IN(comicHideEyes) || UMA_IN(blink)) return "face";
    if (UMA_IN(gaze) || UMA_IN(headLook) || UMA_IN(headWeight) || UMA_IN(neckShare) || UMA_IN(lookTarget) || UMA_IN(lookTargetSet)) return "look";
    if (UMA_IN(hipsOn) || UMA_IN(hipsSet) || UMA_IN(hipsTarget) || UMA_IN(hipsRot)) return "hips";
    if (UMA_IN(tailSway)) return "tail";
    for (int l = 0; l < 4; ++l) {
        if (UMA_IN(ikOn[l]) || UMA_IN(ikSet[l]) || UMA_IN(ikTarget[l]) || UMA_IN(ikRot[l])) return "ik:" + std::to_string(l);
        if (UMA_IN(poleOn[l]) || UMA_IN(poleSet[l]) || UMA_IN(poleTarget[l])) return "pole:" + std::to_string(l);
    }
    for (int f = 0; f < 2; ++f) if (UMA_IN(footRoll[f])) return "roll:" + std::to_string(f);
#undef UMA_IN
    if (t.liveFk) {
        for (int h = 0; h < 2; ++h)
            if (in(t.liveFk->curl[h], sizeof t.liveFk->curl[h]) || in(&t.liveFk->handCurl[h], sizeof t.liveFk->handCurl[h])) return "curl:" + std::to_string(h);
        for (const auto& [name, b] : t.liveFk->bones) if (in(b.euler, sizeof b.euler)) return "fk:" + name;
    }
    for (const auto& [k, w] : L.keys) if (p == &w) return "shape:" + std::to_string(k);
    return {};
}
const ImU32 kKeyYellow = IM_COL32(214, 200, 20, 255), kAnimGreen = IM_COL32(83, 153, 46, 255), kChangedOrange = IM_COL32(214, 120, 40, 255);
ImU32 FieldState(const void* p, size_t n, bool rowHover = true) {
    AnimTint& t = g_tint;
    if (t.obj && p) {
        const char* c = static_cast<const char*>(p), *o = static_cast<const char*>(t.obj);
        if (c >= o && c + n <= o + t.objSize) return t.objState;
    }
    if (!t.live || !p) return 0;
    const std::string ch = FieldChannel(p, n);
    if (rowHover && !ch.empty() && ImGui::IsWindowHovered()) {  // this field's row under the mouse: I keys its channel
        const float y = ImGui::GetCursorScreenPos().y, my = ImGui::GetIO().MousePos.y;
        if (my >= y && my < y + ImGui::GetFrameHeight()) t.hovered = ch;
    }
    if (!t.eval) return 0;
    if (t.keyed && !ch.empty() && !t.keyed->count(ch)) return 0;  // this channel has no keys
    const bool keyHere = t.keyedHere && !ch.empty() ? t.keyedHere->count(ch) > 0 : t.keyHere;
    bool differ = false, found = false;
    const char* c = static_cast<const char*>(p);
    const char* L = reinterpret_cast<const char*>(t.live);
    if (c >= L && c + n <= L + sizeof(PoseSettings)) {
        if (p == &t.live->time || p == &t.live->playing) return 0;  // clip playback: not keyed
        found = true;
        differ = memcmp(reinterpret_cast<const char*>(&t.eval->pose) + (c - L), c, n) != 0;
    } else if (t.liveFk) {
        const char* F = reinterpret_cast<const char*>(t.liveFk->curl);
        const char* G = reinterpret_cast<const char*>(t.liveFk->handCurl);
        if (c >= F && c + n <= F + sizeof t.liveFk->curl) { found = true; differ = memcmp(reinterpret_cast<const char*>(t.eval->curl) + (c - F), c, n) != 0; }
        else if (c >= G && c + n <= G + sizeof t.liveFk->handCurl) { found = true; differ = memcmp(reinterpret_cast<const char*>(t.eval->handCurl) + (c - G), c, n) != 0; }
        else
            for (const auto& [name, b] : t.liveFk->bones) {
                const char* E = reinterpret_cast<const char*>(b.euler);
                if (c < E || c + n > E + sizeof b.euler) continue;
                found = true;
                const auto it = t.eval->bones.find(name);
                const float zero[3] = {};
                differ = memcmp((it != t.eval->bones.end() ? reinterpret_cast<const char*>(it->second.euler) : reinterpret_cast<const char*>(zero)) + (c - E), c, n) != 0;
                break;
            }
    }
    if (!found)
        for (const auto& [k, w] : t.live->keys)  // shape keys
            if (p == &w) {
                found = true;
                const auto it = t.eval->pose.keys.find(k);
                differ = (it != t.eval->pose.keys.end() ? it->second : 0.0f) != w;
                break;
            }
    if (!found) return 0;
    return differ ? kChangedOrange : keyHere ? kKeyYellow : kAnimGreen;
}
// a scene object's key state (Blender's colours) at the playhead: none / keyed here / animated / changed
ImU32 ObjState(const std::vector<ObjKey>& keys, const std::vector<float>& now, const Timeline* tl) {
    if (keys.empty() || !tl) return 0;
    std::vector<float> v;
    if (!ObjEvaluate(keys, tl->time, v)) return 0;
    if (!SameValues(v, now)) return kChangedOrange;
    return ObjFind(keys, tl->time, tl->fps) >= 0 ? kKeyYellow : kAnimGreen;
}
struct ObjTint {  // a camera / light panel: its fields coloured as one
    ObjTint(bool on, const void* o, size_t n, ImU32 st) { if (on) { g_tint.obj = o; g_tint.objSize = n; g_tint.objState = st; } }
    ~ObjTint() { g_tint.obj = nullptr; }
};
struct AnimField {  // option buttons / pickers of one field: the picked one takes the field's colour
    AnimField(const void* p, size_t n) { g_tint.field = p; g_tint.fieldSize = n; }
    ~AnimField() { g_tint.field = nullptr; }
};
ImVec4 Tinted(ImU32 c, float a) { ImVec4 v = ImGui::ColorConvertU32ToFloat4(c); v.w = a; return v; }
bool AnimCheckbox(const char* label, bool* v) {
    const ImU32 c = FieldState(v, sizeof *v);
    if (c) { ImGui::PushStyleColor(ImGuiCol_FrameBg, Tinted(c, 0.75f)); ImGui::PushStyleColor(ImGuiCol_CheckboxSelectedBg, Tinted(c, 0.75f)); }
    const bool r = ImGui::Checkbox(label, v);
    if (c) ImGui::PopStyleColor(2);
    return r;
}

// The game's slider: label, round arrows, a dark groove with a green fill up to a white knob, the value after it.
// Drag on the groove, or step with the arrows.
bool g_sliderDef = false;  // the last Ug2Slider's def was pressed (the caller may reset more than the value)
bool Ug2Slider(const char* label, float* v, float mn, float mx, const char* fmt, float step, const float* def = nullptr) {
    ImGui::PushID(label);
    bool changed = false;
    const float h = ImGui::GetFrameHeight(), sp = ImGui::GetStyle().ItemSpacing.x;
    if (label[0] != '#') {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(std::max(h * 3.2f, ImGui::CalcTextSize(label).x + ImGui::GetStyle().ItemSpacing.x * 2));
    }
    const float valW = h * 3.0f, defW = def ? h * 1.9f + sp : 0;
    const float trackW = std::max(h * 2, ImGui::GetContentRegionAvail().x - 2 * h - valW - 3 * sp - defW);
    if (ArrowButton("<", -1, h)) { *v -= step; changed = true; }
    ImGui::SameLine();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("track", ImVec2(trackW, h));
    const float knobR = h * 0.30f, x0 = p.x + knobR, x1 = p.x + trackW - knobR;
    if (ImGui::IsItemActive()) {
        const float t = (ImGui::GetIO().MousePos.x - x0) / std::max(1.0f, x1 - x0);
        *v = mn + std::min(1.0f, std::max(0.0f, t)) * (mx - mn);
        changed = true;
    }
    *v = std::min(mx, std::max(mn, *v));
    const float t = mx > mn ? (*v - mn) / (mx - mn) : 0;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float cy = p.y + h * 0.5f, gh = h * 0.19f;   // groove half height
    dl->AddRectFilled(ImVec2(p.x, cy - gh), ImVec2(p.x + trackW, cy + gh), IM_COL32(20, 20, 20, 235), gh);
    const float kx = x0 + (x1 - x0) * t;
    if (kx > p.x + 2) dl->AddRectFilled(ImVec2(p.x + 1.5f, cy - gh + 1.5f), ImVec2(kx, cy + gh - 1.5f), IM_COL32(98, 190, 46, 255), gh);
    dl->AddRect(ImVec2(p.x, cy - gh), ImVec2(p.x + trackW, cy + gh), IM_COL32(110, 110, 110, 220), gh, 0, 1.5f);
    const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    dl->AddCircleFilled(ImVec2(kx, cy), knobR, IM_COL32(20, 20, 20, 255));
    dl->AddCircleFilled(ImVec2(kx, cy), knobR * 0.72f, hot ? kLime : IM_COL32(255, 255, 255, 255));
    ImGui::SameLine();
    if (ArrowButton(">", 1, h)) { *v += step; changed = true; }
    *v = std::min(mx, std::max(mn, *v));
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    if (const ImU32 st = FieldState(v, sizeof *v)) {  // animated: Blender's colour behind the value
        const ImVec2 q = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(q.x - 3, q.y), ImVec2(q.x + valW - sp, q.y + h), (st & 0x00FFFFFF) | 0xB0000000, 4);
    }
    ImGui::Text(fmt, *v);
    if (def) {
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - h * 1.9f);
        if (ImGui::Button("def", ImVec2(h * 1.9f, 0))) { *v = *def; changed = true; g_sliderDef = true; }
    }
    ImGui::PopID();
    return changed;
}

bool MenuButton(const char* label, bool open, float width, bool enabled = true) {
    if (!enabled) ImGui::BeginDisabled();
    const ImU32 st = open && g_tint.field ? FieldState(g_tint.field, g_tint.fieldSize) : 0;  // AnimField
    const ImVec4 on = st ? ImGui::ColorConvertU32ToFloat4(st) : ImGui::ColorConvertU32ToFloat4(kLime);
    ImGui::PushStyleColor(ImGuiCol_Text, open ? on : ImVec4(1, 1, 1, 1));
    ImGui::PushStyleColor(ImGuiCol_Border, open ? on : ImVec4(215 / 255.f, 215 / 255.f, 215 / 255.f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Button, open ? (st ? Tinted(st, 0.30f) : ImVec4(0.10f, 0.13f, 0.06f, 0.95f)) : ImVec4(0, 0, 0, 0.9f));
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.08f, 0.5f));
    const bool hit = ImGui::Button(label, ImVec2(width, 0));
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    if (!enabled) ImGui::EndDisabled();
    return hit;
}

// clip groups from the Uma file names (CharaStudio: category > group > clip)
const char* const kGroups[] = {"All", "Idle", "Motion", "Event", "Race", "Home", "Gesture", "Other"};
int GroupOf(const std::string& f) {
    auto has = [&](const char* k) { return f.find(k) != std::string::npos; };
    if (has("idle")) return 1;
    if (has("_mot")) return 2;
    if (has("eve_")) return 3;
    if (has("rac_") || has("run") || has("walk") || has("dash")) return 4;
    if (has("home")) return 5;
    if (has("type00_") || has("type01_")) return 6;
    return 7;
}

const ImGuiWindowFlags kPanelFlags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                     ImGuiWindowFlags_NoSavedSettings;  // movable (Vasya): drag a panel by its empty space

bool Section(const char* name) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kLime));
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(1, 1, 1, 0.07f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(1, 1, 1, 0.13f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(1, 1, 1, 0.18f));
    const bool open = ImGui::CollapsingHeader(name, ImGuiTreeNodeFlags_DefaultOpen);
    ImGui::PopStyleColor(4);
    return open;
}

bool Contains(const std::string& s, const char* f) {
    if (!*f) return true;
    std::string a = s, b = f;
    for (auto& ch : a) ch = char(tolower((unsigned char)ch));
    for (auto& ch : b) ch = char(tolower((unsigned char)ch));
    return a.find(b) != std::string::npos;
}
}  // namespace

bool Ui::Init(IDirect3DDevice9* dev, HWND wnd) {
    if (ready_ || failed_) return ready_;
    if (!dev || !wnd) return false;
    InitializeCriticalSection(&g_lock);
    IMGUI_CHECKVERSION();
    g_ctx = ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.MouseDrawCursor = true;  // the game hides the system cursor
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    char win[MAX_PATH];
    GetWindowsDirectoryA(win, MAX_PATH);
    strcat_s(win, "\\Fonts\\bahnschrift.ttf");
    const bool haveTtf = GetFileAttributesA(win) != INVALID_FILE_ATTRIBUTES;
    // the game's menu font (NFSUmaData\fonts\conduit21i.*, next to this ASI's data); Bahnschrift fills in what it lacks
    char mod[MAX_PATH];
    GetModuleFileNameA((HMODULE)&__ImageBase, mod, MAX_PATH);
    std::string fonts = mod;
    fonts = fonts.substr(0, fonts.find_last_of('\\') + 1) + "NFSUmaData\\fonts\\conduit21i";
    ImFont* f = nullptr;
    gameFont_ = LoadGameFont(dev, fonts + ".png", fonts + ".fnt");
    if (gameFont_) {
        f = AddGameFont(io.Fonts, 22.0f);
        if (haveTtf) { ImFontConfig m; m.MergeMode = true; io.Fonts->AddFontFromFileTTF(win, 20.0f, &m); }
    } else if (haveTtf) f = io.Fonts->AddFontFromFileTTF(win, 20.0f);
    if (!f) io.Fonts->AddFontDefault();
    titleFont_ = f;  // the same font, drawn bigger (PushFont with a size)
    Ug2Style();
    if (!ImGui_ImplDX9_Init(dev)) {
        printf("[Uma] studio panel: ImGui_ImplDX9_Init failed\n");
        ImGui::DestroyContext(g_ctx);
        g_ctx = nullptr;
        failed_ = true;
        return false;
    }
    HookReset(dev);
    wnd_ = wnd;
    g_oldProc = (WNDPROC)SetWindowLongW(wnd, GWL_WNDPROC, (LONG)(LONG_PTR)&StudioWndProc);
    ready_ = true;
    printf("[Uma] studio panel: ImGui %s, font %s\n", ImGui::GetVersion(), f ? "Bahnschrift" : "default");
    return true;
}

void Ui::Idle() {
    g_guardClose = false; g_closeRequested = false;  // no panel to ask in: closing the game is not held back
    if (!ready_ || !g_collect) return;
    g_collect = false;
    EnterCriticalSection(&g_lock);
    g_events.clear();
    LeaveCriticalSection(&g_lock);
    wantMouse_ = wantKeys_ = false;
    lastQpc_ = 0;
}

// CharaStudio's Kinematics > FK: on / off, copy the clip's pose, the bone groups, the picked bone's X / Y / Z
void Ui::KinematicsPanel(PoseSettings& pose, const PanelData& data, PanelActions& act) {
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime);
    const float h = ImGui::GetFrameHeight();
    ImGui::TextColored(lime, "FK");
    Fk* fk = data.fk;
    if (!fk) { ImGui::TextDisabled("no Uma"); return; }
    AnimCheckbox("FK on", &fk->on);
    ImGui::SameLine();
    AnimCheckbox("Show bones", &showBones_);
    if (ImGui::Button("Copy pose from motion", ImVec2(h * 9, 0))) act.copyFk = true;
    ImGui::SameLine();
    if (ImGui::Button("Reset all", ImVec2(-1, 0))) { fk->Reset(); }
    {   // the idle tail sway on top of the tail FK (keyable); def = the ini's [Render] TailSway
        float v = pose.tailSway >= 0 ? pose.tailSway : data.tailSwayIni;
        if (Ug2Slider("Tail sway", &v, 0, 1, "%.2f", 0.05f, &data.tailSwayIni)) pose.tailSway = v;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyle().Colors[ImGuiCol_TextDisabled]);
    ImGui::TextWrapped("Copy holds this frame of the clip; without it FK turns bones on top of the playing clip");
    ImGui::PopStyleColor();
    const auto& groups = FkGroups();
    for (int g = 0; g < int(groups.size()); ++g) {
        if (g) {
            const float next = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x +
                               ImGui::CalcTextSize(groups[g].name).x + ImGui::GetStyle().FramePadding.x * 2;
            if (next < ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
        }
        // CharaStudio's FKInfo: each group is a toggle (several on at once); off = it follows the motion
        if (g < kFkGroups && MenuButton(groups[g].name, fk->groupOn[g], 0)) fk->groupOn[g] = !fk->groupOn[g];
    }
    // our addition: the bones of the groups that are on (fingers are small to click)
    if (ImGui::BeginListBox("##bones", ImVec2(-1, ListHeight(6)))) {
        for (int g = 0; g < int(groups.size()) && g < kFkGroups; ++g) {
            if (!fk->groupOn[g]) continue;
            for (const char* b : groups[g].bones) {
                const bool posed = fk->bones.count(b) != 0;
                ImGui::PushStyleColor(ImGuiCol_Text, posed ? lime : ImVec4(1, 1, 1, 1));
                if (ImGui::Selectable(b, selBone_ == b)) SelectBone(b);
                ImGui::PopStyleColor();
            }
        }
        ImGui::EndListBox();
    }
    if (!selBone_.empty() && !fk->BoneOn(selBone_)) { selBone_.clear(); if (selKind_ == SelBone) selKind_ = SelNone; }  // its group was switched off
    if (selBone_.empty()) { ImGui::TextDisabled("pick a bone (list or a dot on her)"); return; }
    ImGui::TextColored(lime, "%s", selBone_.c_str());
    auto it = fk->bones.find(selBone_);
    FkBone tmp;
    FkBone& b = it != fk->bones.end() ? it->second : tmp;
    static const float zero = 0;
    bool changed = false;
    changed |= Ug2Slider("X", &b.euler[0], -180, 180, "%.0f deg", 5, &zero);
    changed |= Ug2Slider("Y", &b.euler[1], -180, 180, "%.0f deg", 5, &zero);
    changed |= Ug2Slider("Z", &b.euler[2], -180, 180, "%.0f deg", 5, &zero);
    if (changed && it == fk->bones.end()) { fk->bones[selBone_] = tmp; fk->on = true; }
    if (changed) fk->on = true;
    if (it != fk->bones.end() && ImGui::Button("Bone back to motion", ImVec2(-1, 0))) fk->bones.erase(it);
}

// Hands (CharaStudio's handInfo; the curl itself after Rigify's finger master, docs/navyki/rigging_controls.md):
// per finger degrees per joint toward the palm, and the whole hand on top
void Ui::HandsPanel(const PanelData& data) {
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime);
    const float h = ImGui::GetFrameHeight();
    ImGui::TextColored(lime, "Hands");
    Fk* fk = data.fk;
    if (!fk) { ImGui::TextDisabled("no Uma"); return; }
    ImGui::PushID("hands");
    for (int s = 0; s < 2; ++s) {
        if (s) ImGui::SameLine();
        if (MenuButton(s ? "Right hand" : "Left hand", handSide_ == s, h * 7)) handSide_ = s;
    }
    static const float zero = 0;
    const int s = handSide_;
    if (!fk->groupOn[s ? 5 : 4]) ImGui::TextDisabled("its FK group (Hand %s) is off: curl not applied", s ? "R" : "L");
    bool ch = Ug2Slider("Whole hand", &fk->handCurl[s], -30, 100, "%.0f deg", 5, &zero);
    ImGui::Separator();
    const char* names[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
    for (int f = 0; f < 5; ++f) ch |= Ug2Slider(names[f], &fk->curl[s][f], -30, 100, "%.0f deg", 5, &zero);
    if (ch) fk->on = true;
    if (ImGui::Button("Open hand", ImVec2(h * 7, 0))) { fk->handCurl[s] = 0; for (float& c : fk->curl[s]) c = 0; }
    ImGui::SameLine();
    if (ImGui::Button("Fist", ImVec2(h * 7, 0))) { fk->handCurl[s] = 75; for (float& c : fk->curl[s]) c = 0; fk->curl[s][0] = -45; fk->on = true; }
    ImGui::SameLine();
    if (ImGui::Button("Copy to other", ImVec2(-1, 0))) {
        fk->handCurl[1 - s] = fk->handCurl[s];
        for (int f = 0; f < 5; ++f) fk->curl[1 - s][f] = fk->curl[s][f];
    }
    ImGui::PopID();
    ImGui::TextDisabled("degrees per joint, + toward the palm; on top of FK / the motion");
}

// IK (Vasya, session 26: one switch, not twelve). CharaStudio's IK master + per-part row; Rigify's rule that an
// elbow / knee target always comes with its limb (placed along the current bend, so it changes nothing until dragged)
void Ui::IkSection(PoseSettings& pose, PanelActions& act) {
    const float h = ImGui::GetFrameHeight();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "IK");
    ImGui::PushID("ik");
    auto setLimb = [&](int l, bool on) {
        if (pose.ikOn[l] == on) return;
        pose.ikOn[l] = on; pose.ikSet[l] = false;   // placed on the hand / foot as it is now
        pose.poleOn[l] = on; pose.poleSet[l] = false;
    };
    bool any = pose.hipsOn;
    for (bool o : pose.ikOn) any |= o;
    // one on/off for all of IK: a checkbox like "FK on" (UI pass, Vasya session 39; was a lit "IK: on / off" button)
    bool ikAll = any;
    if (ImGui::Checkbox("IK on", &ikAll)) {
        for (int l = 0; l < 4; ++l) setLimb(l, ikAll);
        pose.hipsOn = ikAll; pose.hipsSet = false;
    }
    // parts, one row (each limb brings its elbow / knee target)
    static const char* const parts[5] = {"Hand L", "Hand R", "Foot L", "Foot R", "Hips"};
    const float pw = (h * 15.5f - ImGui::GetStyle().ItemSpacing.x * 4) / 5;
    for (int i = 0; i < 5; ++i) {
        if (i) ImGui::SameLine();
        const bool on = i < 4 ? pose.ikOn[i] : pose.hipsOn;
        if (MenuButton(parts[i], on, pw)) {
            if (i < 4) setLimb(i, !on);
            else { pose.hipsOn = !on; pose.hipsSet = false; }
        }
    }
    for (int f = 0; f < 2; ++f) {  // Rigify's foot roll
        if (!pose.ikOn[2 + f]) continue;
        static const float zero = 0;
        ImGui::PushID(f);
        Ug2Slider(f ? "Roll R" : "Roll L", &pose.footRoll[f], -60, 90, "%.0f deg", 5, &zero);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("+ heel up on the ball of the foot (toes stay flat), - toes up on the heel");
        ImGui::PopID();
    }
    if (ImGui::Button("Reset targets", ImVec2(h * 7.6f, 0))) {
        for (bool& s : pose.ikSet) s = false;
        for (bool& s : pose.poleSet) s = false;
        pose.hipsSet = false;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("every target back onto her pose as it is now");
    ImGui::SameLine();
    bool limbs = false;
    for (bool o : pose.ikOn) limbs |= o;
    if (!limbs) ImGui::BeginDisabled();
    if (ImGui::Button("Bake to FK", ImVec2(h * 7.6f, 0))) act.bakeIk = true;
    if (!limbs) ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("the solved arms / legs into FK, their IK off: fine-tune them in FK (Rigify's IK -> FK snap)");
    ImGui::PopID();
    ImGui::TextDisabled("select a cross: G moves, R turns (hands / feet keep their turn); hips move her body; finger sticks: S curls, R turns");
}

// CharaStudio's Pose: save / load the FK bones by name (any Uma)
void Ui::PosePanel(const PanelData& data, PanelActions& act) {
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime);
    const float h = ImGui::GetFrameHeight();
    ImGui::TextColored(lime, "Pose");
    ImGui::SetNextItemWidth(-h * 4 - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputText("##posename", poseName_, sizeof poseName_);
    ImGui::SameLine();
    if (ImGui::Button("Save", ImVec2(-1, 0)) && poseName_[0]) act.savePose = std::string(poseName_) + ".umapose";
    ImGui::TextDisabled("saves what she shows now (clip or FK)");
    if (data.poseFiles && ImGui::BeginListBox("##poses", ImVec2(-1, ListHeight(8)))) {
        for (const std::string& f : *data.poseFiles)
            if (ImGui::Selectable(f.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(0))
                act.loadPose = f;
        ImGui::EndListBox();
    }
    ImGui::TextDisabled("double-click loads (FK on, held); <game>\\UmaStudio\\poses");
}

namespace {
// XYZ euler (degrees) of q = qx * qy * qz (R = Rx Ry Rz), the inverse of EulerDeg
void QuatToEulerDeg(const uma::Quat& q, float e[3]) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    const float r00 = 1 - 2 * (y * y + z * z), r01 = 2 * (x * y - z * w), r02 = 2 * (x * z + y * w);
    const float r12 = 2 * (y * z - x * w), r22 = 1 - 2 * (x * x + y * y);
    const float k = 57.2957795f;
    e[1] = std::asin(std::max(-1.0f, std::min(1.0f, r02))) * k;
    e[0] = std::atan2(-r12, r22) * k;
    e[2] = std::atan2(-r01, r00) * k;
}
bool Project(const float vp[16], const float port[4], const float p[3], ImVec2& out) {
    const float cx = p[0] * vp[0] + p[1] * vp[4] + p[2] * vp[8] + vp[12];
    const float cy = p[0] * vp[1] + p[1] * vp[5] + p[2] * vp[9] + vp[13];
    const float cw = p[0] * vp[3] + p[1] * vp[7] + p[2] * vp[11] + vp[15];
    if (cw < 0.05f) return false;
    out = ImVec2(port[0] + (cx / cw * 0.5f + 0.5f) * port[2], port[1] + (0.5f - cy / cw * 0.5f) * port[3]);
    return true;
}
void Unproject(const float inv[16], const float port[4], ImVec2 s, float z, float out[3]) {
    const float x = (s.x - port[0]) / port[2] * 2 - 1, y = 1 - (s.y - port[1]) / port[3] * 2;
    const float X = x * inv[0] + y * inv[4] + z * inv[8] + inv[12];
    const float Y = x * inv[1] + y * inv[5] + z * inv[9] + inv[13];
    const float Z = x * inv[2] + y * inv[6] + z * inv[10] + inv[14];
    const float W = x * inv[3] + y * inv[7] + z * inv[11] + inv[15];
    out[0] = X / W; out[1] = Y / W; out[2] = Z / W;
}
// the mouse ray's hit on the plane through c with normal n, as a unit direction from c (false: parallel / at c)
bool RayPlaneDir(const PanelData::Gizmo& g, ImVec2 mouse, const float c[3], const float n[3], float out[3]) {
    float p0[3], p1[3];
    Unproject(g.inv, g.port, mouse, 0.0f, p0);
    Unproject(g.inv, g.port, mouse, 1.0f, p1);
    const float d[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
    const float dn = d[0] * n[0] + d[1] * n[1] + d[2] * n[2];
    if (std::fabs(dn) < 1e-6f) return false;
    const float t = ((c[0] - p0[0]) * n[0] + (c[1] - p0[1]) * n[1] + (c[2] - p0[2]) * n[2]) / dn;
    float h[3] = {p0[0] + d[0] * t - c[0], p0[1] + d[1] * t - c[1], p0[2] + d[2] * t - c[2]};
    const float l = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
    if (l < 1e-5f) return false;
    for (int i = 0; i < 3; ++i) out[i] = h[i] / l;
    return true;
}
float Dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void Cross3(const float* a, const float* b, float* o) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
void Norm3(float* a) { const float l = std::sqrt(Dot3(a, a)); if (l > 1e-8f) for (int i = 0; i < 3; ++i) a[i] /= l; }
uma::Quat AxisAngle(const float a[3], float rad) {
    const float s = std::sin(rad * 0.5f);
    return {a[0] * s, a[1] * s, a[2] * s, std::cos(rad * 0.5f)};
}
}  // namespace

// Rotate gizmo (CharaStudio's GuideRotation, MapEditor's EditorGizmo): a ring per local axis of the picked bone,
// and Blender's keys over the scene: R turns about the view axis, X / Y / Z lock it to the bone's own axis,
// R again rolls it as a trackball, Ctrl snaps to 15 deg, LMB / Enter apply, Esc cancels.
// Every drag measures from what was captured at grab time and sets offset = start * turn (no feedback: the rings
// read again each frame turned with the bone, and the angle jumped between two values, Vasya 2026-11-21).
void Ui::DrawGizmo(const PanelData& data) {
    // several bones: the rings sit on their median (Vasya; Active Element: on the active one). Each bone still turns
    // about its own joint (FK only turns)
    PanelData::Gizmo g = data.gizmo;
    if (data.selBones.size() > 1 && pivot_ != PivotActive) {
        float sum[3] = {}; int n = 0;
        for (const auto& sb : data.selBones) { for (int i = 0; i < 3; ++i) sum[i] += sb.c[i]; ++n; }
        for (int i = 0; i < 3; ++i) g.c[i] = sum[i] / n;
    }
    ImGuiIO& io = ImGui::GetIO();
    const bool usable = g.on && data.fk && g.bone == selBone_;
    if (!usable) { drag_.on = false; readout_.clear(); return; }
    Drag& d = drag_;
    auto camAxes = [&](Drag& t) {  // the camera's forward / right / up, from the matrices
        float a[3], b[3], r[3], s[3];
        const ImVec2 mid(g.port[0] + g.port[2] * 0.5f, g.port[1] + g.port[3] * 0.5f);
        Unproject(g.inv, g.port, mid, 0.0f, a); Unproject(g.inv, g.port, mid, 1.0f, b);
        for (int i = 0; i < 3; ++i) t.fwd[i] = b[i] - a[i];
        Norm3(t.fwd);
        Unproject(g.inv, g.port, mid, 0.5f, a);
        Unproject(g.inv, g.port, ImVec2(mid.x + 50, mid.y), 0.5f, r);
        Unproject(g.inv, g.port, ImVec2(mid.x, mid.y - 50), 0.5f, s);
        for (int i = 0; i < 3; ++i) { t.right[i] = r[i] - a[i]; t.up[i] = s[i] - a[i]; }
        Norm3(t.right); Norm3(t.up);
    };
    // ring axes: the bone's own (Local) or the world's (Global); the turn is still applied in the bone's frame
    float ra[3][3];
    auto ringAxes = [&](bool flip, float o[3][3]) {
        for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) o[i][k] = (localAxes_ != flip) ? g.ax[i][k] : (i == k ? 1.0f : 0.0f);
    };
    ringAxes(false, ra);
    auto begin = [&](int kind, bool modal, bool flip = false) -> bool {
        Drag t;
        t.flip = flip;
        float fa[3][3]; ringAxes(flip, fa);
        t.on = true; t.modal = modal; t.kind = kind; t.bone = selBone_;
        auto it = data.fk->bones.find(selBone_);
        if (it != data.fk->bones.end()) for (int i = 0; i < 3; ++i) t.start[i] = it->second.euler[i];
        for (int i = 0; i < 3; ++i) { t.c[i] = g.c[i]; for (int k = 0; k < 3; ++k) { t.ax[i][k] = g.ax[i][k]; t.rax[i][k] = fa[i][k]; } }
        float cr[3]; Cross3(t.ax[0], t.ax[1], cr);
        t.det = Dot3(cr, t.ax[2]) < 0 ? -1.0f : 1.0f;  // a mirrored bone frame turns the other way
        camAxes(t);
        t.grab[0] = io.MousePos.x; t.grab[1] = io.MousePos.y;
        if (kind <= 2 && !RayPlaneDir(g, io.MousePos, t.c, t.rax[kind], t.grabV)) return false;
        for (const auto& sb : data.selBones) {  // multiple selection: the other bones turn with it
            // (a chain turns every bone, each about its own joint: a curl, Blender's Individual Origins; Vasya: skipping
            // the bones under a selected parent left only the finger base turning)
            if (sb.bone == selBone_) continue;
            Drag::Other o; o.bone = sb.bone;
            auto ob = data.fk->bones.find(sb.bone);
            for (int i = 0; i < 3; ++i) { o.start[i] = ob != data.fk->bones.end() ? ob->second.euler[i] : 0.0f; for (int k = 0; k < 3; ++k) o.ax[i][k] = sb.ax[i][k]; }
            float oc[3]; Cross3(o.ax[0], o.ax[1], oc);
            o.det = Dot3(oc, o.ax[2]) < 0 ? -1.0f : 1.0f;
            t.others.push_back(o);
        }
        d = t;
        return true;
    };
    auto restart = [&](int kind, bool flip = false) {  // X / Y / Z / second R: back to the start, re-anchored at the cursor
        FkBone& b = data.fk->bones[d.bone];
        for (int i = 0; i < 3; ++i) b.euler[i] = d.start[i];
        for (const auto& o : d.others) { FkBone& ob = data.fk->bones[o.bone]; for (int i = 0; i < 3; ++i) ob.euler[i] = o.start[i]; }
        if (!begin(kind, d.modal, flip)) d.on = false;
    };
    // Blender: X = the bar's orientation, X again = the other one, a third time = free (the view axis)
    auto axisKey = [&](int a) {
        if (d.kind != a) restart(a, false);
        else if (!d.flip) restart(a, true);
        else restart(3, false);
    };
    // a world rotation about w by rad, as a turn in the bone's own frame at grab
    // (in a given bone frame: the other selected bones turn by the same world turn, each about its own head;
    // a ring of the bone's own axis in Local = each bone's own same axis, Blender's Individual Origins + Local)
    auto localIn = [&](const float (*ax)[3], float det, const float w[3], float rad) {
        float l[3] = {Dot3(w, ax[0]), Dot3(w, ax[1]), Dot3(w, ax[2])};
        Norm3(l);
        return AxisAngle(l, rad * det);
    };
    auto applyAll = [&](auto&& turnFor) {  // turnFor(bone axes, det, own ring axis or null) -> the turn in that frame
        FkBone& b = data.fk->bones[d.bone];
        if (!d.skipActive) QuatToEulerDeg(Mul(EulerDeg(d.start), turnFor(d.ax, d.det, d.ax)), b.euler);
        for (const auto& o : d.others) {
            FkBone& ob = data.fk->bones[o.bone];
            QuatToEulerDeg(Mul(EulerDeg(o.start), turnFor(o.ax, o.det, o.ax)), ob.euler);
        }
        data.fk->on = true;
    };
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    auto snap = [&](float deg) { return ctrl ? std::round(deg / 15.0f) * 15.0f : deg; };

    // keys over the scene (not while typing)
    if (!io.WantTextInput) {
        if (d.on && d.modal) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {  // Blender: RMB cancels too
                FkBone& b = data.fk->bones[d.bone];
                for (int i = 0; i < 3; ++i) b.euler[i] = d.start[i];
                for (const auto& o : d.others) { FkBone& ob = data.fk->bones[o.bone]; for (int i = 0; i < 3; ++i) ob.euler[i] = o.start[i]; }
                d.on = false; readout_.clear();
            } else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) { d.on = false; readout_.clear(); }
            else if (ImGui::IsKeyPressed(ImGuiKey_R, false)) restart(d.kind == 4 ? 3 : 4);
            else if (ImGui::IsKeyPressed(ImGuiKey_X, false)) axisKey(0);
            else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) axisKey(1);
            else if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) axisKey(2);
        } else if (!d.on && !io.WantCaptureMouse && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
            begin(3, true);
        }
    }

    // a bone dot under the mouse wins the click over the rings (Vasya 2026-11-21): the dots are small and the rings
    // pass right over the neighbouring bones
    bool dotNear = false;
    if (showBones_ && data.dots) {
        const float pr = ImGui::GetFrameHeight() * 0.6f;
        for (const auto& dot : *data.dots) {
            if (dot.bone == selBone_) continue;
            const float dx = dot.x - io.MousePos.x, dy = dot.y - io.MousePos.y;
            if (dx * dx + dy * dy < pr * pr) { dotNear = true; break; }
        }
    }
    // rings
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImU32 cols[3] = {IM_COL32(235, 60, 60, 255), IM_COL32(98, 200, 46, 255), IM_COL32(70, 120, 255, 255)};
    const int N = 64;
    int hot = -1; float hotD = 10.0f * 10.0f;
    ImVec2 pts[3][N];
    bool ok[3][N];
    for (int a = 0; a < 3; ++a) {
        const float* u = ra[(a + 1) % 3]; const float* v = ra[(a + 2) % 3];
        for (int i = 0; i < N; ++i) {
            const float t = 6.2831853f * i / N, cu = std::cos(t) * g.r, sv = std::sin(t) * g.r;
            const float p[3] = {g.c[0] + u[0] * cu + v[0] * sv, g.c[1] + u[1] * cu + v[1] * sv, g.c[2] + u[2] * cu + v[2] * sv};
            ok[a][i] = Project(g.vp, g.port, p, pts[a][i]);
        }
        if (io.WantCaptureMouse || d.on || dotNear) continue;
        for (int i = 0; i < N; ++i) {
            const int j = (i + 1) % N;
            if (!ok[a][i] || !ok[a][j]) continue;
            const ImVec2 A = pts[a][i], B = pts[a][j], M = io.MousePos;
            const float bx = B.x - A.x, by = B.y - A.y, l2 = bx * bx + by * by;
            float t = l2 > 0 ? ((M.x - A.x) * bx + (M.y - A.y) * by) / l2 : 0;
            t = std::max(0.0f, std::min(1.0f, t));
            const float dx = A.x + bx * t - M.x, dy = A.y + by * t - M.y;
            if (dx * dx + dy * dy < hotD) { hotD = dx * dx + dy * dy; hot = a; }
        }
    }
    // mouse: a ring grabbed with LMB (released = done); a modal drag ends on a click
    bool clickUsed = false;
    if (!d.on && hot >= 0 && ImGui::IsMouseClicked(0)) { begin(hot, false); clickUsed = true; }
    else if (d.on && d.modal && ImGui::IsMouseClicked(0)) { d.on = false; readout_.clear(); clickUsed = true; }
    if (d.on && !d.modal && !io.MouseDown[0]) { d.on = false; readout_.clear(); }

    if (d.on) {
        const char* names[3] = {"X", "Y", "Z"};
        char rb[96];
        auto accumulate = [&](float raw) {  // summed across the +-pi seam, so a full turn keeps counting
            float delta = raw - d.lastRaw;
            if (delta > 3.14159265f) delta -= 6.2831853f;
            if (delta < -3.14159265f) delta += 6.2831853f;
            d.lastRaw = raw; d.angle += delta;
        };
        if (d.kind <= 2) {  // the angle swept about the bone's axis as it was at grab
            float v[3];
            if (RayPlaneDir(g, io.MousePos, d.c, d.rax[d.kind], v)) {
                float cr[3]; Cross3(d.grabV, v, cr);
                accumulate(std::atan2(Dot3(cr, d.rax[d.kind]), Dot3(d.grabV, v)));
            }
            const float deg = snap(d.angle * 57.2957795f);
            const bool own = localAxes_ != d.flip;
            const int kd = d.kind;
            applyAll([&](const float (*ax)[3], float det, const float (*oax)[3]) {
                return localIn(ax, det, own ? oax[kd] : d.rax[kd], deg / 57.2957795f);
            });
            sprintf_s(rb, "%s %s %.1f deg", (localAxes_ != d.flip) ? "local" : "global", names[d.kind], deg);
        } else if (d.kind == 3) {  // about the view axis: the sweep around the bone's centre on screen
            ImVec2 o;
            if (Project(g.vp, g.port, d.c, o)) {
                const float v0x = d.grab[0] - o.x, v0y = d.grab[1] - o.y, v1x = io.MousePos.x - o.x, v1y = io.MousePos.y - o.y;
                // screen y grows down: atan2 is clockwise-positive = a positive turn about the axis pointing away
                if (v0x * v0x + v0y * v0y > 4 && v1x * v1x + v1y * v1y > 4)
                    accumulate(std::atan2(v1y, v1x) - std::atan2(v0y, v0x));
                dl->AddLine(o, io.MousePos, IM_COL32(255, 255, 255, 140), 1.5f);
            }
            const float deg = snap(d.angle * 57.2957795f);
            applyAll([&](const float (*ax)[3], float det, const float (*)[3]) { return localIn(ax, det, d.fwd, deg / 57.2957795f); });
            sprintf_s(rb, "view %.1f deg", deg);
        } else {  // trackball: the bone rolls under the cursor (right -> about up, down -> about right)
            const float dx = snap((io.MousePos.x - d.grab[0]) * 0.4f), dy = snap((io.MousePos.y - d.grab[1]) * 0.4f);
            // right -> about +up, down -> about +right (Vasya 2026-11-22: both earlier signs were inverted)
            applyAll([&](const float (*ax)[3], float det, const float (*)[3]) {
                return Mul(localIn(ax, det, d.up, dx / 57.2957795f), localIn(ax, det, d.right, dy / 57.2957795f));
            });
            sprintf_s(rb, "trackball %.0f, %.0f deg", dx, dy);
        }
        readout_ = d.bone + (d.others.empty() ? std::string() : " +" + std::to_string(d.others.size())) + ": " + rb + (d.modal ? "    X / Y / Z axis   R trackball   Ctrl snap   LMB / Enter apply   Esc cancel"
                                                  : "    Ctrl snap");
    }

    for (int a = 0; a < 3; ++a) {
        const bool lit = (d.on && d.kind == a) || (!d.on && a == hot);
        for (int i = 0; i < N; ++i) {
            const int j = (i + 1) % N;
            if (ok[a][i] && ok[a][j]) dl->AddLine(pts[a][i], pts[a][j], lit ? IM_COL32(255, 230, 60, 255) : cols[a], lit ? 4.0f : 2.5f);
        }
    }
    if (d.on && !readout_.empty()) {  // Blender's header line: what the drag does now
        const ImVec2 sz = ImGui::CalcTextSize(readout_.c_str());
        // under the camera slots, right-aligned (the panels hold the left side and the bottom-left)
        const ImVec2 p(io.DisplaySize.x - sz.x - 26, ImGui::GetFrameHeight() * 2.6f);
        dl->AddRectFilled(ImVec2(p.x - 10, p.y - 6), ImVec2(p.x + sz.x + 10, p.y + sz.y + 6), IM_COL32(0, 0, 0, 200), 4);
        dl->AddText(p, IM_COL32(255, 255, 255, 255), readout_.c_str());
    }
    if (d.on || hot >= 0 || clickUsed) wantGizmo_ = true;
}

// Gallop.LiveTimelineDefine FacialEyeId / FacialEyebrowId / FacialMouthId (UmaViewer LiveTimelineDefine.cs, the
// same lists as tools/extractor/export_face.py TAGS), index = morph id; romaji glossed: Warai smile, Ikari anger,
// Kanasi sad, Dere shy, Odoroki surprise, Jito stare, Kusyo wry smile, Urei worry, Doya smug, Komari troubled
const char* const kEyeNames[] = {"Base", "HalfA", "CloseA", "HalfB", "HalfC", "WaraiA", "WaraiB", "WaraiC", "WaraiD",
    "IkariA", "KanasiA", "DereA", "OdorokiA", "OdorokiB", "OdorokiC", "JitoA", "KusyoA", "UreiA", "RunA", "DrivenA",
    "XRange (look X)", "YRange (look Y)", "EyeHideA", "SeriousA", "PupilA", "PupilB", "PupilC", "EyelidHideA", "EyelidHideB"};
const char* const kBrowNames[] = {"Base", "WaraiA", "WaraiB", "WaraiC", "WaraiD", "IkariA", "KanasiA", "DoyaA", "DereA",
    "OdorokiA", "OdorokiB", "JitoA", "KomariA", "KusyoA", "UreiA", "RunA", "RunB", "SeriousA", "SeriousB", "ShiwaA",
    "ShiwaB", "Offset_U", "Offset_D", "Offset_L", "Offset_R"};
const char* const kMouthNames[] = {"Base", "Normal", "CheekA_L", "CheekA_R", "WaraiA", "WaraiB", "WaraiC", "WaraiD",
    "WaraiE", "IkariA", "IkariB", "KanasiA", "DoyaA", "DereA", "OdorokiA", "OdorokiB", "JitoA", "KomariA", "KusyoA_L",
    "KusyoA_R", "KusyoB_L", "KusyoB_R", "UreiA", "TalkA_A_S", "TalkA_A_L", "TalkA_I_S", "TalkA_I_L", "TalkA_U_S",
    "TalkA_U_L", "TalkA_E_S", "TalkA_E_L", "TalkA_O_S", "TalkA_O_L", "TalkB_A_S", "TalkB_A_L", "TalkB_I_S", "TalkB_I_L",
    "TalkB_E_S", "TalkB_E_L", "RunA", "RunB", "DrivenA", "ToothHide", "TalkC_I", "TanA", "TanB", "TanC_L", "TanD_L",
    "TanC_R", "TanD_R", "Offset_U", "Offset_D", "Offset_L", "Offset_R", "Scale_U", "Scale_D", "LowAngle"};
// English for the same ids (our translation of the romaji; A / B / C = the game's variants)
const char* const kEyeEn[] = {"Base", "Half closed A", "Closed (blink)", "Half closed B", "Half closed C", "Smile A",
    "Smile B", "Smile C", "Smile D", "Angry", "Sad", "Shy", "Surprised A", "Surprised B", "Surprised C", "Stare (jito)",
    "Wry smile", "Worried", "Running", "Driven", "Look left / right", "Look up / down", "Hide eye", "Serious",
    "Pupil A", "Pupil B", "Pupil C", "Hide eyelid A", "Hide eyelid B"};
const char* const kBrowEn[] = {"Base", "Smile A", "Smile B", "Smile C", "Smile D", "Angry", "Sad", "Smug", "Shy",
    "Surprised A", "Surprised B", "Stare (jito)", "Troubled", "Wry smile", "Worried", "Running A", "Running B",
    "Serious A", "Serious B", "Frown A", "Frown B", "Move up", "Move down", "Move left", "Move right"};
const char* const kMouthEn[] = {"Base", "Normal", "Cheek L", "Cheek R", "Smile A", "Smile B", "Smile C", "Smile D",
    "Smile E", "Angry A", "Angry B", "Sad", "Smug", "Shy", "Surprised A", "Surprised B", "Stare (jito)", "Troubled",
    "Wry smile A L", "Wry smile A R", "Wry smile B L", "Wry smile B R", "Worried", "Talk A: a small", "Talk A: a big",
    "Talk A: i small", "Talk A: i big", "Talk A: u small", "Talk A: u big", "Talk A: e small", "Talk A: e big",
    "Talk A: o small", "Talk A: o big", "Talk B: a small", "Talk B: a big", "Talk B: i small", "Talk B: i big",
    "Talk B: e small", "Talk B: e big", "Running A", "Running B", "Driven", "Hide teeth", "Talk C: i", "Tan A",
    "Tan B", "Tan C L", "Tan D L", "Tan C R", "Tan D R", "Move up", "Move down", "Move left", "Move right",
    "Scale up", "Scale down", "Low angle"};
const char* MorphName(int part, int id, bool english) {
    const char* const* t = part == 0 ? (english ? kEyeEn : kEyeNames) : part == 1 ? (english ? kBrowEn : kBrowNames)
                                                                                  : (english ? kMouthEn : kMouthNames);
    const int n = part == 0 ? int(sizeof kEyeNames / sizeof *kEyeNames) : part == 1 ? int(sizeof kBrowNames / sizeof *kBrowNames)
                                                                       : int(sizeof kMouthNames / sizeof *kMouthNames);
    return id >= 0 && id < n ? t[id] : "?";
}

// CharaStudio's Face (EtcInfo): eyebrow / eye / mouth pickers, each from any preset she has (an idle's or a voice
// line's expression, its part only), and free shape keys on top (the clips do not reach every morph, Vasya 2026-11-22)
void Ui::FacePanel(PoseSettings& pose, const PanelData& data) {
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime);
    const float h = ImGui::GetFrameHeight();
    ImGui::TextColored(lime, "Face");
    const int nf = data.faces ? int(data.faces->size()) : 0;
    auto nameOf = [&](int i) { return i < 0 || i >= nf ? std::string("Neutral") : (*data.faces)[i].name; };
    auto combo = [&](const char* id, int& v) {
        bool hit = false;
        const ImU32 st = FieldState(&v, sizeof v);  // a keyed part: the picker in Blender's colour
        if (st) ImGui::PushStyleColor(ImGuiCol_FrameBg, Tinted(st, 0.55f));
        const bool open = ImGui::BeginCombo(id, nameOf(v).c_str(), ImGuiComboFlags_HeightLarge);
        if (st) ImGui::PopStyleColor();
        if (open) {
            if (ImGui::Selectable("Neutral", v < 0)) { v = -1; hit = true; }
            for (int i = 0; i < nf; ++i)
                if (ImGui::Selectable(((*data.faces)[i].name + "##" + std::to_string(i)).c_str(), v == i)) { v = i; hit = true; }
            ImGui::EndCombo();
        }
        return hit;
    };
    // all three parts at once
    int all = pose.partFace[0] == pose.partFace[1] && pose.partFace[1] == pose.partFace[2] ? pose.partFace[0] : -2;
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("All"); ImGui::SameLine(h * 3.2f);
    ImGui::SetNextItemWidth(-1);
    if (all == -2) {  // the parts differ
        if (ImGui::BeginCombo("##all", "(mixed)", ImGuiComboFlags_HeightLarge)) {
            if (ImGui::Selectable("Neutral", false)) for (int& f : pose.partFace) f = -1;
            for (int i = 0; i < nf; ++i)
                if (ImGui::Selectable(((*data.faces)[i].name + "##a" + std::to_string(i)).c_str(), false)) for (int& f : pose.partFace) f = i;
            ImGui::EndCombo();
        }
    } else if (combo("##all", all)) for (int& f : pose.partFace) f = all;
    const char* parts[3] = {"Eyes", "Brows", "Mouth"};
    static const float one = 1, zero = 0;
    for (int p = 0; p < 3; ++p) {
        ImGui::PushID(p);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(parts[p]); ImGui::SameLine(h * 3.2f);
        ImGui::SetNextItemWidth(-1);
        combo("##part", pose.partFace[p]);
        if (pose.partFace[p] >= 0) Ug2Slider("#amount", &pose.partWeight[p], 0, 1, "%.2f", 0.05f, &one);
        ImGui::PopID();
    }
    AnimCheckbox("Blink", &pose.blink);

    ImGui::Separator();
    ImGui::TextColored(lime, "Shape keys");
    ImGui::SameLine();
    AnimCheckbox("Mirror L / R", &keyMirror_);
    for (int p = 0; p < 3; ++p) {
        if (p) ImGui::SameLine();
        if (MenuButton(parts[p], keyPart_ == p, h * 3.6f)) keyPart_ = p;
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset", ImVec2(-1, 0))) {
        for (auto it = pose.keys.begin(); it != pose.keys.end();)
            if (int(it->first >> 16) == keyPart_) it = pose.keys.erase(it); else ++it;
    }
    const std::vector<int>* ids = data.faceIds ? &data.faceIds[keyPart_] : nullptr;
    if (!ids || ids->empty()) {
        ImGui::TextDisabled("no face rig on this Uma");
    } else {
        ImGui::BeginChild("##keys", ImVec2(-1, 9 * h));
        for (int id : *ids) {
            if (id == 0) continue;  // Base: every morph is added to it
            if (keyPart_ == 0 && (id == 20 || id == 21)) continue;  // look X / Y: the gaze owns them (Eyes look at)
            // pupils her eye texture does not draw (a copy of an earlier column) would change nothing: not listed
            if (keyPart_ == 0 && id >= 24 && id <= 26 && !(data.pupils >> (id - 24) & 1)) continue;
            const char* known = MorphName(keyPart_, id, englishNames_);
            // eyes 27 / 28 scale Eye_double / Eye_sub_04 to nothing: a few vertices of the eyelid crease (5 on Special
            // Week, none on Eye_sub_04), so often hard to see (umaface + chara.json, session 25)
            const bool faint = keyPart_ == 0 && (id == 27 || id == 28);
            // the game's SetEyeTrack negates the right eye's Y: mirrored, R gets -v so both eyes look the same way
            const bool flipR = keyPart_ == 0 && id == 21;
            const bool range = keyPart_ == 0 && (id == 20 || id == 21);
            for (int side = 0; side < (keyMirror_ ? 1 : 2); ++side) {
                const uint32_t k = uint32_t(keyPart_) << 16 | uint32_t(id) << 8 | uint32_t(keyMirror_ && flipR ? 1 : side);
                auto it = pose.keys.find(k);
                float v = it != pose.keys.end() ? it->second : 0;
                char name[32];
                if (keyMirror_) sprintf_s(name, "%d %s", id, known);
                else sprintf_s(name, "%d %s %s", id, side ? "L" : "R", known);
                ImGui::PushStyleColor(ImGuiCol_Text, v != 0 ? lime : ImVec4(1, 1, 1, 1));
                // names are long: their own wider label column, the slider without one
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(name);
                if (faint && ImGui::IsItemHovered()) ImGui::SetTooltip("hides the eyelid crease line: only a few vertices, may be barely visible");
                ImGui::SameLine(h * 7.0f);
                char sid[24]; sprintf_s(sid, "#key%d_%d", id, side);
                const bool ch = Ug2Slider(sid, &v, range ? -1.0f : 0.0f, 1, "%.2f", 0.05f, &zero);
                ImGui::PopStyleColor();
                if (!ch) continue;
                const int s0 = keyMirror_ ? 0 : side, s1 = keyMirror_ ? 1 : side;
                for (int s = s0; s <= s1; ++s) {
                    const uint32_t k2 = uint32_t(keyPart_) << 16 | uint32_t(id) << 8 | uint32_t(s);
                    const float v2 = keyMirror_ && flipR && s == 0 ? -v : v;
                    if (v == 0) pose.keys.erase(k2); else pose.keys[k2] = v2;
                }
            }
        }
        ImGui::EndChild();
    }
    ImGui::TextDisabled("the game's morph id and name, added on top of the pickers");

    ImGui::Separator();
    ImGui::TextColored(lime, "Comic eyes");
    const char* comics[5] = {"Off", "Swirl @", "Sparkle", "> <", "O O"};
    ImGui::PushID("comic");
    for (int i = 0; i < 5; ++i) {
        if (i) ImGui::SameLine();
        AnimField af(&pose.comicEye, sizeof pose.comicEye);
        if (MenuButton(comics[i], pose.comicEye == i - 1, h * 3.0f)) pose.comicEye = i - 1;
    }
    ImGui::PopID();
    if (pose.comicEye >= 0) {
        static const float depthDef = 0.02f;
        Ug2Slider("Size", &pose.comicSize, 0.3f, 3, "%.2f x", 0.05f, &one);
        Ug2Slider("Depth", &pose.comicDepth, -0.05f, 0.08f, "%.3f m", 0.005f, &depthDef);
        AnimCheckbox("Hide her eyes under it", &pose.comicHideEyes);
    }

    ImGui::Separator();
    // CharaStudio's Gaze (eyes) and Neck (head): the camera or a free direction shared by both
    // (each row in its own ID scope: "Off" / "Camera" / "Free" repeat in this panel, and a repeated label made
    // the clicks land on the first one: the head row stayed on Off, Vasya 2026-11-22)
    ImGui::TextColored(lime, "Eyes look at");
    const char* gz[] = {"Game's", "Camera", "Ahead", "Target"};
    ImGui::PushID("eyes");
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine();
        AnimField af(&pose.gaze, sizeof pose.gaze);
        if (MenuButton(gz[i], pose.gaze == i, h * 3.6f)) pose.gaze = i;
    }
    ImGui::PopID();
    ImGui::TextColored(lime, "Head looks at");
    const char* hl[] = {"Off", "Camera", "Target"};
    ImGui::PushID("head");
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        AnimField af(&pose.headLook, sizeof pose.headLook);
        if (MenuButton(hl[i], pose.headLook == i, h * 4.8f)) pose.headLook = i;
    }
    ImGui::PopID();
    if (pose.headLook) {
        static const float neckDef = 0.4f;
        Ug2Slider("Amount", &pose.headWeight, 0, 1, "%.2f", 0.05f, &one);
        Ug2Slider("Neck", &pose.neckShare, 0, 1, "%.2f", 0.05f, &neckDef);
    }
    if (pose.gaze == 3 || pose.headLook == 2) {
        ImGui::TextDisabled("Target: drag the lime cross on screen");
        if (ImGui::Button("Target in front of her", ImVec2(-1, 0))) pose.lookTargetSet = false;
    }
}

namespace {
// her place for a mouse move (pixels) from start: right = the camera's right, up = away from the camera (world Z up)
void GroundMove(const PanelData& data, float dx, float dy, float k, const float start[3], float out[3]) {
    const float fx = data.camFwd[0], fy = data.camFwd[1];
    const float rx = fy, ry = -fx;  // right of the heading
    out[0] = start[0] + (rx * dx - fx * dy) * k;
    out[1] = start[1] + (ry * dx - fy * dy) * k;
    out[2] = start[2];
}
}  // namespace

// The free look target: a lime cross in the world; LMB on it drags it in the view plane (at its depth)
void Ui::LookTarget(PoseSettings& pose, const PanelData& data) {
    if (!data.haveView) { pointDrag_ = -1; return; }
    if (pose.gaze == 3 || pose.headLook == 2) {
        if (!pose.lookTargetSet) {  // 0.8 m in front of her face
            for (int i = 0; i < 3; ++i) pose.lookTarget[i] = data.headPos[i] + data.headFwd[i] * 0.8f;
            pose.lookTargetSet = true;
        }
        DragPoint(data, pose.lookTarget, 0, kLime, "look target");
    } else if (pointDrag_ == 0) pointDrag_ = -1;
    // colours by role, not by side (Rigify: IK red, Special yellow; docs/navyki/rigging_controls.md 5); its bright IK red
    // (the theme's 0.60, 0, 0 reads as black on a night street)
    const ImU32 ikRed = IM_COL32(235, 50, 45, 255), poleRed = IM_COL32(235, 90, 80, 255), special = IM_COL32(245, 201, 13, 255);
    for (int l = 0; l < 4; ++l) {
        const bool fitted = l < 2 ? data.haveHand[l] : data.haveFoot[l - 2];
        const float* frame = !fitted ? (l < 2 ? pose.ikRot[l] : nullptr) : l < 2 ? data.handAx[l] : data.footAx[l - 2];
        // the shape sits on the target, not on her hand (Rigify: the IK control is free; the limb follows if it reaches)
        float atW[3];
        const float* off = !fitted ? nullptr : l < 2 ? data.handAt[l] : data.footSole[l - 2];
        if (off) for (int k = 0; k < 3; ++k) atW[k] = pose.ikTarget[l][k] + off[k];
        const float* at = off ? atW : nullptr;
        if (pose.ikOn[l] && pose.ikSet[l])
            DragPoint(data, pose.ikTarget[l], l + 1, ikRed, IkLimbName(l), l < 2 ? 1 : 2, frame, at, l < 2 && fitted ? data.handHalf[l] : nullptr);
        else if (pointDrag_ == l + 1) pointDrag_ = -1;
        if (pose.ikOn[l] && pose.poleOn[l] && pose.poleSet[l]) DragPoint(data, pose.poleTarget[l], l + 5, poleRed, IkPoleName(l), 3);
        else if (pointDrag_ == l + 5) pointDrag_ = -1;
    }
    if (pose.hipsOn && pose.hipsSet) {
        // her body's axes (her turn with the yaw on top), each turned by the hips' world turn (row * D)
        float body[9];
        const float cy = std::cos(pose.yaw * 0.0174533f), sy = std::sin(pose.yaw * 0.0174533f);
        for (int a = 0; a < 3; ++a) {
            const float* r = &pose.rot[a * 3];
            const float v[3] = {r[0] * cy - r[1] * sy, r[0] * sy + r[1] * cy, r[2]};  // about world Z by the yaw
            const float* D = pose.hipsRot;
            for (int k = 0; k < 3; ++k) body[a * 3 + k] = v[0] * D[k] + v[1] * D[3 + k] + v[2] * D[6 + k];
        }
        DragPoint(data, pose.hipsTarget, 9, special, "Hips", 4, body);
    }
    else if (pointDrag_ == 9) pointDrag_ = -1;
}

void Ui::DragPoint(const PanelData& data, float pt[3], int id, ImU32Lite colIdle, const char* label, int shape, const float* rot,
                   const float* shapeAt, const float* half) {
    ImGuiIO& io = ImGui::GetIO();
    const float* p = pt;
    const float cz = p[0] * data.vp[2] + p[1] * data.vp[6] + p[2] * data.vp[10] + data.vp[14];
    const float cw = p[0] * data.vp[3] + p[1] * data.vp[7] + p[2] * data.vp[11] + data.vp[15];
    ImVec2 s;
    if (cw < 0.05f || !Project(data.vp, data.port, p, s)) { if (pointDrag_ == id) pointDrag_ = -1; return; }
    // the shape's segments in the world -> screen (Rigify's widgets, wire only)
    float ax[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    if (rot && (rot[0] != 0 || rot[1] != 0 || rot[2] != 0))
        for (int a = 0; a < 3; ++a) for (int k = 0; k < 3; ++k) ax[a][k] = rot[a * 3 + k];
    std::vector<std::pair<ImVec2, ImVec2>> seg;
    const float* sc = shapeAt ? shapeAt : p;
    auto line = [&](const float a[3], const float b[3]) {
        ImVec2 A, B;
        if (Project(data.vp, data.port, a, A) && Project(data.vp, data.port, b, B)) seg.push_back({A, B});
    };
    auto box = [&](const float h[3]) {  // half sizes along ax
        float v[8][3];
        for (int k = 0; k < 8; ++k)
            for (int i = 0; i < 3; ++i)
                v[k][i] = sc[i] + ax[0][i] * h[0] * ((k & 1) ? 1 : -1) + ax[1][i] * h[1] * ((k & 2) ? 1 : -1) + ax[2][i] * h[2] * ((k & 4) ? 1 : -1);
        for (int k = 0; k < 8; ++k)
            for (int b = 1; b < 8; b <<= 1)
                if (!(k & b)) line(v[k], v[k | b]);
    };
    if (shape == 1) { const float h0[3] = {0.06f, 0.06f, 0.06f}; box(half ? half : h0); }
    else if (shape == 2) {  // a flat plate along the foot (frame rows: forward, side, up)
        const float h[3] = {0.10f, 0.05f, 0.01f};
        box(h);
    } else if (shape == 3) {  // a sphere: three circles
        const float r = 0.035f;
        for (int a = 0; a < 3; ++a) {
            const int u = (a + 1) % 3, w = (a + 2) % 3;
            float prev[3];
            for (int k = 0; k <= 24; ++k) {
                const float t = 6.2831853f * k / 24, cu = std::cos(t) * r, sw = std::sin(t) * r;
                float q[3];
                for (int i = 0; i < 3; ++i) q[i] = p[i] + ax[u][i] * cu + ax[w][i] * sw;
                if (k) line(prev, q);
                for (int i = 0; i < 3; ++i) prev[i] = q[i];
            }
        }
    } else if (shape == 4) { const float h[3] = {0.13f, 0.13f, 0.13f}; box(h); }

    const float r = ImGui::GetFrameHeight() * 0.5f;
    const float dx = io.MousePos.x - s.x, dy = io.MousePos.y - s.y;
    bool hot = dx * dx + dy * dy < r * r * 1.6f;
    auto segDist = [](ImVec2 m, ImVec2 a, ImVec2 b) {
        const float vx = b.x - a.x, vy = b.y - a.y, l2 = vx * vx + vy * vy;
        float t = l2 > 0 ? ((m.x - a.x) * vx + (m.y - a.y) * vy) / l2 : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        const float ex = a.x + vx * t - m.x, ey = a.y + vy * t - m.y;
        return std::sqrt(ex * ex + ey * ey);
    };
    for (const auto& e : seg) if (!hot && segDist(io.MousePos, e.first, e.second) < 6) hot = true;  // the outline picks too
    hot = hot && !io.WantCaptureMouse;
    // a click selects (Blender): moving is the gizmo's or G's, never a drag on the shape itself (Vasya)
    if (hot && pointDrag_ < 0 && !grab_.on && !drag_.on && !move_.on && !eatClick_ && ImGui::IsMouseClicked(0)) { eatClick_ = true; SelectPoint(id); }
    if (pointDrag_ == id && !io.MouseDown[0]) pointDrag_ = -1;
    const bool dragging = pointDrag_ == id;
    if (dragging) {  // the mouse at the point's depth, back into the world
        float out[3];
        Unproject(data.inv, data.port, io.MousePos, cz / cw, out);
        for (int i = 0; i < 3; ++i) pt[i] = out[i];
        wantGizmo_ = true;
    }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const bool sel = IsSelectedPoint(id), act = sel && selKind_ == SelPoint && selPoint_ == id;
    // Blender: selected = the lighter theme colour, thicker; hover = yellow
    const ImU32 col = dragging || hot ? IM_COL32(255, 230, 60, 255) : sel ? IM_COL32(255, 200, 150, 255) : colIdle;
    const float th = sel ? 3.5f : 2.0f;
    if (shape == 0) {
        dl->AddCircleFilled(s, r * 0.55f, IM_COL32(0, 0, 0, 150));
        if (sel) dl->AddCircle(s, r * 1.15f, act ? kLime : kLimeDim, 0, 3);
        dl->AddLine(ImVec2(s.x - r, s.y), ImVec2(s.x + r, s.y), col, 2.5f);
        dl->AddLine(ImVec2(s.x, s.y - r), ImVec2(s.x, s.y + r), col, 2.5f);
        dl->AddCircle(s, r * 0.55f, col, 0, 2);
    } else {
        for (const auto& e : seg) dl->AddLine(e.first, e.second, IM_COL32(0, 0, 0, 140), th + 2.5f);
        for (const auto& e : seg) dl->AddLine(e.first, e.second, col, th);
        if (sel && !act) for (const auto& e : seg) dl->AddLine(e.first, e.second, kLimeDim, 1.2f);  // one of several
        dl->AddCircleFilled(s, 3, col);  // its centre (what the gizmo sits on)
    }
    if (const ImU32 st = FieldState(pt, sizeof(float) * 3, false)) {  // keyed / animated / changed (Blender's colours)
        const float k = r * 0.35f;
        const ImVec2 c(s.x + r * 0.9f, s.y + r * 0.9f);
        const ImVec2 d[4] = {ImVec2(c.x, c.y - k), ImVec2(c.x + k, c.y), ImVec2(c.x, c.y + k), ImVec2(c.x - k, c.y)};
        dl->AddConvexPolyFilled(d, 4, st);
        dl->AddPolyline(d, 4, IM_COL32(0, 0, 0, 200), ImDrawFlags_Closed, 1.5f);
    }
    if (hot || dragging) dl->AddText(ImVec2(s.x + r + 4, s.y - r), IM_COL32(255, 255, 255, 255), label);
}

// Blender's G over the scene: she follows the mouse on the ground (Z: height instead), LMB / Enter apply, Esc cancel
void Ui::GrabKeys(PoseSettings& pose, const PanelData& data) {
    ImGuiIO& io = ImGui::GetIO();
    Grab& g = grab_;
    const float k = 0.01f * moveScale_;
    if (!g.on) {
        if (false &&  // (session 31: her G is the gizmo's modal move now, Blender's; G G slides on the ground)
            !io.WantTextInput && !io.WantCaptureMouse && !drag_.on && !move_.on && (selKind_ == SelUma || selKind_ == SelNone) && extra_.empty() &&
            !(GetAsyncKeyState(VK_RBUTTON) & 0x8000) && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
            g.on = true; g.height = false; g.axis = -1; gizmoMode_ = 0;
            for (int i = 0; i < 3; ++i) g.start[i] = pose.pos[i];
            g.m0.x = io.MousePos.x; g.m0.y = io.MousePos.y;
        }
        return;
    }
    // X / Y / Z lock to that world axis (Z = height), the same key again frees it; from the start, as Blender
    const ImGuiKey axk[3] = {ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z};
    for (int a = 0; a < 3; ++a)
        if (!io.KeyCtrl && ImGui::IsKeyPressed(axk[a], false)) { g.axis = g.axis == a ? -1 : a; for (int i = 0; i < 3; ++i) pose.pos[i] = g.start[i]; }
    g.height = g.axis == 2;
    const float dx = io.MousePos.x - g.m0.x, dy = io.MousePos.y - g.m0.y;
    if (g.height) { pose.pos[0] = g.start[0]; pose.pos[1] = g.start[1]; pose.pos[2] = g.start[2] - dy * k * 0.5f; }
    else {
        GroundMove(data, dx, dy, k, g.start, pose.pos);
        if (g.axis == 0) pose.pos[1] = g.start[1];
        if (g.axis == 1) pose.pos[0] = g.start[0];
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) { for (int i = 0; i < 3; ++i) pose.pos[i] = g.start[i]; g.on = false; }
    else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsMouseClicked(0)) { g.on = false; eatClick_ = true; }
    if (!g.on) return;
    char rb[128];
    sprintf_s(rb, "move %.2f, %.2f, %.2f m    X / Y / Z axis (Z height)   LMB / Enter apply   Esc cancel",
              pose.pos[0] - g.start[0], pose.pos[1] - g.start[1], pose.pos[2] - g.start[2]);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 sz = ImGui::CalcTextSize(rb);
    const ImVec2 p(io.DisplaySize.x - sz.x - 26, ImGui::GetFrameHeight() * 2.6f);
    dl->AddRectFilled(ImVec2(p.x - 10, p.y - 6), ImVec2(p.x + sz.x + 10, p.y + sz.y + 6), IM_COL32(0, 0, 0, 200), 4);
    dl->AddText(p, IM_COL32(255, 255, 255, 255), rb);
}

// CharaStudio's Move Controller (BetterRepack), bottom-right: hold a button and drag to move / lift / turn her
void Ui::MoveController(PoseSettings& pose, const PanelData& data) {
    ImGuiIO& io = ImGui::GetIO();
    const float m = 16, h = ImGui::GetFrameHeight();
    PanelPos("##move", ImVec2(io.DisplaySize.x - m, io.DisplaySize.y - m - bottomInset_), ImVec2(1, 1));
    ImGui::SetNextWindowSizeConstraints(ImVec2(h * 12, 0), ImVec2(h * 12, FLT_MAX));
    ImGui::Begin("##move", nullptr, kPanelFlags);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Move Controller");
    const float bw = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3;
    const ImVec2 d = io.MouseDelta;
    const float k = 0.01f * moveScale_;
    auto dragBtn = [&](const char* label) {
        ImGui::Button(label, ImVec2(bw, h * 1.6f));
        return ImGui::IsItemActive() && (d.x != 0 || d.y != 0);
    };
    if (dragBtn("Move")) {
        float out[3];
        GroundMove(data, d.x, d.y, k, pose.pos, out);
        for (int i = 0; i < 3; ++i) pose.pos[i] = out[i];
    }
    ImGui::SameLine();
    if (dragBtn("Height")) pose.pos[2] -= d.y * k * 0.5f;
    ImGui::SameLine();
    if (dragBtn("Turn")) {
        pose.yaw += d.x * 0.5f * moveScale_;
        pose.yaw = std::fmod(std::fmod(pose.yaw + 180, 360.0f) + 360, 360.0f) - 180;
    }
    static const float one = 1;
    Ug2Slider("Speed", &moveScale_, 0.1f, 5, "%.1f x", 0.1f, &one);
    ImGui::TextDisabled("hold a button and drag; G over the scene");
    ImGui::End();
}

// Scene tree (CharaStudio's workspace, Blender's outliner): everything selectable, under the camera slots on the
// right. A row click selects; the arrow opens. Picking a bone of a switched-off FK group switches the group on.
void Ui::SceneTree(PoseSettings& pose, const PanelData& data, float top) {
    ImGuiIO& io = ImGui::GetIO();
    const float m = 16, h = ImGui::GetFrameHeight(), w = h * 11;
    PanelPos("##scene", ImVec2(io.DisplaySize.x - m, top), ImVec2(1, 0));
    PanelLimits("##scene", w, h * 8, w, io.DisplaySize.y * 0.55f);  // room to click empty
    ImGui::Begin("##scene", nullptr, kPanelFlags);
    PanelEdges("##scene", true);
    struct InTree { bool& f; InTree(bool& x) : f(x) { f = true; } ~InTree() { f = false; } } inTree(inTree_);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Scene");
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime);
    auto row = [&](const char* label, bool sel, bool leaf, bool open) {
        ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (sel) f |= ImGuiTreeNodeFlags_Selected;
        if (leaf) f |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (open) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        if (sel) {
            // the picked row as the panel buttons: dark fill, lime text and outline (Vasya: the green bar was off)
            ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.10f, 0.13f, 0.06f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.14f, 0.18f, 0.08f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_Text, lime);
        }
        const bool o = ImGui::TreeNodeEx(label, f);
        if (sel) {
            ImGui::PopStyleColor(3);
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), kLime, ImGui::GetStyle().FrameRounding, 0, 1.5f);
        }
        const bool clicked = ImGui::IsItemClicked(0) && !ImGui::IsItemToggledOpen();
        return std::make_pair(o, clicked);
    };
    // phase 5: every Uma of the scene; the active one opens into her bones / targets, a click on another makes her
    // the active one (selected)
    // rows keep the scene order (Vasya): the ones before the active Uma, her (open), the ones after
    // Every Uma has an arrow (Vasya session 36: only the selected one could fold). The tree lists the active Uma's
    // bones / targets only, so opening another one's arrow makes her the active one, unfolded.
    static bool openActive = false;
    auto otherRows = [&](int from, int to) {
        for (int u = from; u < to && u < int(data.sceneUmas.size()); ++u) {
            const auto& su = data.sceneUmas[u];
            if (su.absent) continue;
            std::string nm = su.name + (su.loading ? " (loading)" : "") + "##uma" + std::to_string(u);
            ImGui::SetNextItemOpen(false, ImGuiCond_Always);
            const auto r = row(nm.c_str(), IsSelected(SelItem{SelUma, u, {}}), su.loading, false);
            if (r.first && !su.loading) ImGui::TreePop();
            if ((r.second || r.first) && !su.loading) { SelectOtherUma(u); if (r.first) openActive = true; }
        }
    };
    otherRows(0, data.activeUma);
    const std::string name = data.activeUma < int(data.sceneUmas.size()) ? data.sceneUmas[data.activeUma].name : std::string("no Uma");
    const bool absent = data.activeUma < int(data.sceneUmas.size()) && data.sceneUmas[data.activeUma].absent;
    std::pair<bool, bool> uma{false, false};
    if (absent) ImGui::TextDisabled("no Uma (a car)");  // no bones / targets to list (session 32: ghost entries)
    else {
        const bool force = openActive;  // after row()'s own first-time open, which would replace it
        openActive = false;
        if (force) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        uma = row((name + "##umaact").c_str(), IsSelected(SelItem{SelUma, -1, {}}), false, !force);
    }
    if (uma.second) SelectUma();
    if (uma.first) {
        auto bones = row("Bones##bones", false, false, false);
        if (bones.first) {
            const auto& groups = FkGroups();
            for (int g = 0; g < int(groups.size()) && g < kFkGroups; ++g) {
                ImGui::PushID(g);
                auto gr = row(groups[g].name, false, false, false);
                if (gr.first) {
                    for (const char* b : groups[g].bones) {
                        const bool posed = data.fk && data.fk->bones.count(b) != 0;
                        if (posed) ImGui::PushStyleColor(ImGuiCol_Text, lime);
                        auto br = row(b, IsSelectedBone(b), true, false);
                        if (posed) ImGui::PopStyleColor();
                        if (br.second) { SelectBone(b); if (data.fk) data.fk->groupOn[g] = true; }
                    }
                    ImGui::TreePop();
                }
                ImGui::PopID();
            }
            ImGui::TreePop();
        }
        auto tg = row("Targets##targets", false, false, true);
        if (tg.first) {
            int shown = 0;
            if (pose.lookTargetSet && (pose.gaze == 3 || pose.headLook == 2)) {
                ++shown;
                if (row("Look target", IsSelectedPoint(0), true, false).second) SelectPoint(0);
            }
            for (int l = 0; l < 4; ++l) {
                if (!(pose.ikOn[l] && pose.ikSet[l])) continue;
                ++shown;
                if (row(IkLimbName(l), IsSelectedPoint(l + 1), true, false).second) SelectPoint(l + 1);
                if (pose.poleOn[l] && pose.poleSet[l] &&
                    row(IkPoleName(l), IsSelectedPoint(l + 5), true, false).second) SelectPoint(l + 5);
            }
            if (pose.hipsOn && pose.hipsSet) {
                ++shown;
                if (row("Hips", IsSelectedPoint(9), true, false).second) SelectPoint(9);
            }
            if (!shown) ImGui::TextDisabled("none (IK / Face look)");
            ImGui::TreePop();
        }
        ImGui::TreePop();
    }
    otherRows(data.activeUma + 1, int(data.sceneUmas.size()));
    if (cams_)
        for (int i = 0; i < int(cams_->size()); ++i) {
            std::string nm = (*cams_)[i].name + (i == data.lookCam ? "  (view)" : "") + "##cam" + std::to_string(i);
            if (row(nm.c_str(), IsSelectedPoint(kCamPoint + i), true, false).second) SelectPoint(kCamPoint + i);
        }
    if (lights_)
        for (int i = 0; i < int(lights_->size()); ++i) {
            std::string nm = (*lights_)[i].name + "##light" + std::to_string(i);
            if (row(nm.c_str(), IsSelectedPoint(kLightPoint + i), true, false).second) SelectPoint(kLightPoint + i);
        }
    for (int ci = 0; ci < int(data.cars.size()); ++ci) {
        StudioCar* tc = data.cars[ci];
        if (!tc || (!tc->present && tc->model.empty())) continue;
        std::string nm = tc->name + " (" + (tc->type.empty() ? tc->model : tc->type) + (tc->present ? "" : tc->failed ? ", not loaded" : ", loading") + ")##car" + std::to_string(ci);
        const bool act1 = ci == activeCar_;
        auto cr = row(nm.c_str(), act1 && IsSelectedPoint(kCarPoint), false, false);
        if (cr.second && tc->present) PickCar(data, ci);
        if (cr.first && !act1) ImGui::TreePop();
        else if (cr.first) {
            static const char* const cn[6] = {"Wheel FL", "Wheel FR", "Wheel RR", "Wheel RL", "Steering", "Body"};
            for (int i = 0; i < 6; ++i)
                if (row((std::string(cn[i]) + "##carctl").c_str(), IsSelectedPoint(kCarPoint + 1 + i), true, false).second) SelectPoint(kCarPoint + 1 + i);
            ImGui::TreePop();
        }
    }
    ImGui::Spacing();
    ImGui::TextDisabled("%.0f MB", data.memMB);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the game's memory (each Uma ~70 MB of textures)");
    // a click on the tree's empty part deselects (Blender's outliner)
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseClicked(0) && !ImGui::IsAnyItemHovered() &&
        !ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl)
        ClearSelection();
    // a selected target that went away (its IK / look switched off)
    PruneSelection(pose, data);
    ImGui::End();
}

// The selected Uma: a lime ring on the ground around her root (a mesh outline comes with the renderer later).
// Bones show through their dot and gizmo, targets through their own ring (DragPoint).
void Ui::DrawSelection(const PanelData& data) {
    if (!data.haveView) return;
    for (const SelItem& s : extra_) {  // other selected Umas: a darker ring
        if (s.kind != SelUma || s.point < 0 || s.point >= int(data.sceneUmas.size()) || !data.sceneUmas[s.point].haveRoot) continue;
        const float* rt = data.sceneUmas[s.point].root;
        ImVec2 q[40]; int kk = 0;
        for (int i = 0; i < 40; ++i) {
            const float a = 6.2831853f * i / 40;
            const float p[3] = {rt[0] + 0.45f * std::cos(a), rt[1] + 0.45f * std::sin(a), rt[2] + 0.02f};
            if (!Project(data.vp, data.port, p, q[kk])) { kk = 0; break; }
            ++kk;
        }
        if (kk == 40) {
            ImGui::GetBackgroundDrawList()->AddPolyline(q, 40, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, 5.0f);
            ImGui::GetBackgroundDrawList()->AddPolyline(q, 40, kLimeDim, ImDrawFlags_Closed, 2.5f);
        }
    }
    if (!IsSelected(SelItem{SelUma, -1, {}}) || !data.haveRoot) return;
    const ImU32 ringCol = selKind_ == SelUma ? kLime : kLimeDim;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const int n = 40; ImVec2 pts[n]; int k = 0;
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * i / n;
        const float p[3] = {data.rootPos[0] + 0.45f * std::cos(a), data.rootPos[1] + 0.45f * std::sin(a), data.rootPos[2] + 0.02f};
        if (!Project(data.vp, data.port, p, pts[k])) { k = 0; break; }
        ++k;
    }
    if (k == n) { dl->AddPolyline(pts, n, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, 5.0f); dl->AddPolyline(pts, n, ringCol, ImDrawFlags_Closed, 2.5f); }
}

float* Ui::SelectedPoint(PoseSettings& pose) {
    if (selKind_ == SelUma) return pose.pos;
    if (RenderCam* cam = SelectedCam()) return cam->eye;
    if (StudioLight* li = SelectedLight()) return li->pos;
    if (StudioCar* car = SelectedCar()) return car->pos;
    if (selKind_ == SelPoint && selPoint_ > kCarPoint && selPoint_ <= kCarPoint + 6 && car_ && car_->ctlOk) return car_->ctl[selPoint_ - kCarPoint - 1];
    if (selKind_ != SelPoint) return nullptr;
    if (selPoint_ == 0) return pose.lookTarget;
    if (selPoint_ >= 1 && selPoint_ <= 4) return pose.ikTarget[selPoint_ - 1];
    if (selPoint_ >= 5 && selPoint_ <= 8) return pose.poleTarget[selPoint_ - 5];
    if (selPoint_ == 9) return pose.hipsTarget;
    return nullptr;
}

// ---- multiple selection (Blender: click = only it, Shift+click = add / make active / drop the active) ----
void Ui::Pick(const SelItem& it) {
    // Shift adds / drops; in the scene tree Ctrl does too (Blender's outliner, session 33)
    const bool shift = ImGui::GetCurrentContext() && (ImGui::GetIO().KeyShift || (inTree_ && ImGui::GetIO().KeyCtrl));
    auto family = [](int k) { return k == SelBone ? 1 : k == SelNone ? 0 : 2; };
    const SelItem a = Active();
    if (it.kind == SelUma && it.point >= 0) {  // another scene Uma: never the active item (the panels edit the active Uma)
        if (!shift || a.kind == SelNone || family(a.kind) != family(it.kind)) { ClearSelection(); pickedUma_ = it.point; return; }
        const auto f = std::find(extra_.begin(), extra_.end(), it);
        if (f != extra_.end()) extra_.erase(f); else extra_.push_back(it);
        return;
    }
    fingerMaster_ = false;
    struct Sync { Ui& u; ~Sync() { u.fingerMaster_ = u.selKind_ == SelBone && u.selPoint_ == 1; u.Normalize(); } } sync{*this};
    if (!shift || a.kind == SelNone || family(a.kind) != family(it.kind)) { extra_.clear(); SetActive(it); return; }
    if (a == it) { DropActive(); return; }  // Shift+click on the active one drops it
    const auto f = std::find(extra_.begin(), extra_.end(), it);
    if (f != extra_.end()) extra_.erase(f);  // already selected: it becomes the active one
    extra_.push_back(a);
    SetActive(it);
}
bool Ui::IsSelected(const SelItem& it) const {
    if (it == Active()) return it.kind != SelNone;
    return std::find(extra_.begin(), extra_.end(), it) != extra_.end();
}
std::vector<Ui::SelItem> Ui::AllSelected() const {
    std::vector<SelItem> v;
    if (selKind_ != SelNone) v.push_back(Active());
    for (auto it = extra_.rbegin(); it != extra_.rend(); ++it) v.push_back(*it);
    return v;
}
std::vector<std::string> Ui::SelectedBones() const {
    std::vector<std::string> v;
    for (const SelItem& s : AllSelected())
        if (s.kind == SelBone && !s.bone.empty() && std::find(v.begin(), v.end(), s.bone) == v.end()) v.push_back(s.bone);
    return v;
}
// her target active with her selected too: she becomes the active one (she carries the target; the target driving
// the gizmo moved it twice and Esc left her up, Vasya)
void Ui::Normalize() {
    if (!ActiveCarried()) return;
    const SelItem t = Active();
    const auto f = std::find(extra_.begin(), extra_.end(), SelItem{SelUma, -1, {}});
    if (f != extra_.end()) *f = t;
    selKind_ = SelUma; selPoint_ = -1; selBone_.clear();
}
// Box select (Blender's Select Box tool, session 33): a left drag that starts on nothing draws a box; on release
// what is inside is selected - bones when FK dots are shown and some fall inside, else the objects (Umas by their
// root, targets, cameras, lights). Shift adds to the selection, Ctrl takes out. A click without a drag deselects
// (Shift / Ctrl: keeps it).
void Ui::BoxSelect(PoseSettings& pose, const PanelData& data) {
    if (!box_.on) return;
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 b = io.MousePos;
    const ImVec2 a0(box_.ax, box_.ay);
    const bool dragged = std::fabs(b.x - a0.x) > 4 || std::fabs(b.y - a0.y) > 4;
    const ImVec2 lo(std::min(a0.x, b.x), std::min(a0.y, b.y)), hi(std::max(a0.x, b.x), std::max(a0.y, b.y));
    if (io.MouseDown[0]) {
        if (dragged) {
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            dl->AddRectFilled(lo, hi, IM_COL32(170, 230, 60, 30));
            dl->AddRect(lo, hi, IM_COL32(0, 0, 0, 160), 0, 0, 3.0f);
            dl->AddRect(lo, hi, kLime, 0, 0, 1.5f);
        }
        return;
    }
    box_.on = false;
    const bool add = io.KeyShift, sub = io.KeyCtrl && !add;
    if (!dragged) { if (!add && !sub) ClearSelection(); return; }
    auto inside = [&](const float* w) {
        ImVec2 q;
        return data.haveView && Project(data.vp, data.port, w, q) && q.x >= lo.x && q.x <= hi.x && q.y >= lo.y && q.y <= hi.y;
    };
    // an Uma: any point of her body line (feet to head) in the box (Vasya: only her feet picked)
    auto bodyIn = [&](const float* root, const float* head) {
        for (int i = 0; i <= 10; ++i) {
            float p[3]; for (int k = 0; k < 3; ++k) p[k] = root[k] + (head[k] - root[k]) * i / 10;
            if (inside(p)) return true;
        }
        return false;
    };
    auto umaIn = [&](int u, const float* root, const float* head) {  // the body line or any limb joint
        if (bodyIn(root, head)) return true;
        if (u < 0 || u >= int(data.sceneUmas.size())) return false;
        const auto& L = data.sceneUmas[u].limbs;
        for (size_t i = 0; i + 3 <= L.size(); i += 3) if (inside(&L[i])) return true;
        return false;
    };
    std::vector<SelItem> hits;
    // finger masters (stick + square) where they are drawn: the square in the box
    {
        static const char* const fn[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
        for (int hnd = 0; hnd < 2; ++hnd)
            for (int f = 0; f < 5; ++f)
                if (FingerMastersShown(data, hnd) && data.haveFinger[hnd][f] && inside(data.fingerTip[hnd][f])) {
                    char nm[32]; sprintf_s(nm, "%s_01_%s", fn[f], hnd ? "R" : "L");
                    hits.push_back(SelItem{SelBone, 1, nm});
                }
    }
    if ((KinematicsOpen() || (data.fk && data.fk->on)) && showBones_ && data.dots)
        for (const auto& d : *data.dots)
            if (d.x >= lo.x && d.x <= hi.x && d.y >= lo.y && d.y <= hi.y) hits.push_back(SelItem{SelBone, -1, d.bone});
    if (hits.empty()) {
        const bool absent = data.activeUma < int(data.sceneUmas.size()) && data.sceneUmas[data.activeUma].absent;
        if (!absent && data.haveRoot && umaIn(data.activeUma, data.rootPos, data.headPos)) hits.push_back(SelItem{SelUma, -1, {}});
        for (int u = 0; u < int(data.sceneUmas.size()); ++u)
            if (u != data.activeUma && data.sceneUmas[u].haveRoot && !data.sceneUmas[u].loading && umaIn(u, data.sceneUmas[u].root, data.sceneUmas[u].head))
                hits.push_back(SelItem{SelUma, u, {}});
        if (!absent) {
            SelItem t; t.kind = SelPoint;
            for (int id = 0; id <= 9; ++id) {
                if (!PointAlive(pose, id)) continue;
                t.point = id; const int k0 = selKind_, p0 = selPoint_; selKind_ = SelPoint; selPoint_ = id;
                const float* w = SelectedPoint(pose); selKind_ = k0; selPoint_ = p0;
                if (w && inside(w)) hits.push_back(t);
            }
        }
        if (cams_) for (int i = 0; i < int(cams_->size()); ++i) if (inside((*cams_)[i].eye)) hits.push_back(SelItem{SelPoint, kCamPoint + i, {}});
        if (lights_) for (int i = 0; i < int(lights_->size()); ++i) if (inside((*lights_)[i].pos)) hits.push_back(SelItem{SelPoint, kLightPoint + i, {}});
        if (car_ && car_->present && inside(car_->pos)) hits.push_back(SelItem{SelPoint, kCarPoint, {}});
        else for (int ci = 0; ci < int(data.cars.size()); ++ci)  // another car: it becomes the active one (one car at a time)
            if (data.cars[ci] && data.cars[ci]->present && inside(data.cars[ci]->pos)) { activeCar_ = ci; UseCars(data); hits.push_back(SelItem{SelPoint, kCarPoint, {}}); break; }
    }
    auto family = [](int k) { return k == SelBone ? 1 : k == SelNone ? 0 : 2; };
    if (sub) {
        for (const SelItem& it : hits) {
            if (it == Active()) DropActive();
            else { const auto f = std::find(extra_.begin(), extra_.end(), it); if (f != extra_.end()) extra_.erase(f); }
        }
        fingerMaster_ = selKind_ == SelBone && selPoint_ == 1;
        return;
    }
    if (hits.empty()) { if (!add) ClearSelection(); return; }
    if (!add || family(selKind_) != family(hits[0].kind)) ClearSelection();
    fingerMaster_ = false;
    std::vector<SelItem> others;  // other Umas: never the active item
    for (const SelItem& it : hits) {
        if (IsSelected(it)) continue;
        if (it.kind == SelUma && it.point >= 0) { others.push_back(it); continue; }
        if (selKind_ == SelNone) SetActive(it); else extra_.push_back(it);
    }
    if (selKind_ == SelNone && !others.empty()) {
        // only other Umas: the first becomes the active Uma (the host switches), the rest stay selected after it
        pickedUma_ = others[0].point;
        boxAfterSwitch_.assign(others.begin() + 1, others.end());
    } else
        for (const SelItem& it : others) extra_.push_back(it);
    fingerMaster_ = selKind_ == SelBone && selPoint_ == 1;  // (Vasya: box-picked masters did not curl with S)
    Normalize();
}
// the active item leaves the selection; the last other selected item that can be active takes its place, else another
// selected Uma becomes the active Uma (the host switches; the rest stay selected after). Session 33, Vasya: dropping
// the active Uma cleared everything.
// a hand's finger masters show while that hand's IK is on (Vasya session 33), and while a master is picked
bool Ui::FingerMastersShown(const PanelData& data, int hand) const {
    if (selKind_ == SelBone && fingerMaster_) return true;
    if (data.activeUma < 0 || data.activeUma >= int(data.sceneUmas.size())) return false;
    const PoseSettings* p = data.sceneUmas[data.activeUma].pose;
    return p && p->ikOn[hand];
}
void Ui::DropActive() {
    selKind_ = SelNone; selPoint_ = -1; selBone_.clear();
    for (int i = int(extra_.size()) - 1; i >= 0; --i)
        if (!(extra_[i].kind == SelUma && extra_[i].point >= 0)) { SetActive(extra_[i]); extra_.erase(extra_.begin() + i); return; }
    if (extra_.empty()) return;
    pickedUma_ = extra_.back().point; extra_.pop_back();
    boxAfterSwitch_ = extra_; extra_.clear();
}
bool Ui::PointAlive(const PoseSettings& pose, int id) const {
    if (id >= kLightPoint) return lights_ && id - kLightPoint < int(lights_->size());
    if (id >= kCamPoint) return cams_ && id - kCamPoint < int(cams_->size());
    if (id >= kCarPoint && id <= kCarPoint + 6) return car_ && car_->present;
    if (id == 0) return pose.lookTargetSet && (pose.gaze == 3 || pose.headLook == 2);
    if (id <= 4) return pose.ikOn[id - 1] && pose.ikSet[id - 1];
    if (id <= 8) return pose.ikOn[id - 5] && pose.poleOn[id - 5] && pose.poleSet[id - 5];
    if (id == 9) return pose.hipsOn && pose.hipsSet;
    return false;
}
// selected items that went away (a target switched off, a camera deleted, another Uma made active)
void Ui::PruneSelection(PoseSettings& pose, const PanelData& data) {
    static int lastUma = -1;
    if (data.activeUma != lastUma) { lastUma = data.activeUma; extra_.clear(); extra_.swap(boxAfterSwitch_); }
    auto alive = [&](const SelItem& s) {
        if (s.kind == SelPoint) return PointAlive(pose, s.point);
        if (s.kind == SelBone) return data.fk && !s.bone.empty() && data.fk->BoneOn(s.bone);
        if (s.kind == SelUma && s.point >= 0)
            return s.point < int(data.sceneUmas.size()) && s.point != data.activeUma && !data.sceneUmas[s.point].loading;
        return s.kind == SelUma;
    };
    extra_.erase(std::remove_if(extra_.begin(), extra_.end(), [&](const SelItem& s) { return !alive(s); }), extra_.end());
    if (selKind_ != SelNone && selKind_ != SelBone && !alive(Active())) {  // (bones: the Kinematics panel's own check)
        if (extra_.empty()) { selKind_ = SelNone; selPoint_ = -1; selBone_.clear(); }
        else { SetActive(extra_.back()); extra_.pop_back(); }
    }
}
bool Ui::Ref(PoseSettings& pose, const PanelData& data, const SelItem& it, XfRef& r) {
    r = XfRef();
    if (it.kind == SelUma) {
        if (it.point >= 0) {  // another scene Uma: her own pose, her root
            if (it.point >= int(data.sceneUmas.size()) || it.point == data.activeUma) return false;
            const auto& su = data.sceneUmas[it.point];
            if (!su.pose || !su.haveRoot || !su.pose->posSet) return false;
            r.pos = su.pose->pos; r.rot = su.pose->rot; r.yaw = &su.pose->yaw; r.scale = su.pose->scale;
            for (int i = 0; i < 3; ++i) r.at[i] = su.root[i];
            return true;
        }
        if (!data.haveRoot) return false;
        r.pos = pose.pos; r.rot = pose.rot; r.yaw = &pose.yaw; r.scale = pose.scale;
        for (int i = 0; i < 3; ++i) r.at[i] = data.rootPos[i];
        return true;
    }
    if (it.kind != SelPoint) return false;
    const int id = it.point;
    if (id >= kLightPoint) {
        if (!lights_ || id - kLightPoint >= int(lights_->size())) return false;
        StudioLight& l = (*lights_)[id - kLightPoint]; r.pos = l.pos; r.rot = l.rot;
    } else if (id >= kCamPoint) {
        if (!cams_ || id - kCamPoint >= int(cams_->size())) return false;
        RenderCam& c = (*cams_)[id - kCamPoint]; r.pos = c.eye; r.rot = c.rot;
    } else if (id == kCarPoint) {
        if (!car_ || !car_->present) return false;
        r.pos = car_->pos; r.rot = car_->rot;
    } else if (id > kCarPoint && id <= kCarPoint + 6) {  // the car's controllers (moved only)
        if (!car_ || !car_->present || !car_->ctlOk) return false;
        r.pos = car_->ctl[id - kCarPoint - 1];
    } else if (id == 0) r.pos = pose.lookTarget;
    else if (id <= 4) { r.pos = pose.ikTarget[id - 1]; r.rot = pose.ikRot[id - 1]; }
    else if (id <= 8) r.pos = pose.poleTarget[id - 5];
    else if (id == 9) { r.pos = pose.hipsTarget; r.rot = pose.hipsRot; }
    else return false;
    for (int i = 0; i < 3; ++i) r.at[i] = r.pos[i];
    return true;
}
namespace {
// her targets (look, IK, poles, hips) ride with her: with her selected they are not moved again (Blender: children)
bool CarriedTarget(int kind, int point) { return kind == 3 && point >= 0 && point <= 9; }  // 3 = Ui::SelPoint (private)
}  // namespace
bool Ui::ActiveCarried() const {
    if (!CarriedTarget(selKind_, selPoint_)) return false;
    return std::any_of(extra_.begin(), extra_.end(), [](const SelItem& s) { return s.kind == SelUma && s.point < 0; });
}
bool Ui::PivotPoint(PoseSettings& pose, const PanelData& data, float out[3]) {
    if (pivot_ == PivotCursor && cursorSet_) { for (int i = 0; i < 3; ++i) out[i] = cursor_[i]; return true; }
    const auto all = AllSelected();
    const bool her = std::any_of(all.begin(), all.end(), [](const SelItem& s) { return s.kind == SelUma && s.point < 0; });
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, sum[3] = {}; int n = 0;
    for (size_t k = 0; k < all.size(); ++k) {
        const SelItem& s = all[k];
        if (s.kind == SelBone) continue;
        XfRef r;
        if (!Ref(pose, data, s, r)) continue;
        if (pivot_ == PivotActive && k == 0) { for (int i = 0; i < 3; ++i) out[i] = r.at[i]; return true; }
        if (her && CarriedTarget(s.kind, s.point)) continue;
        for (int i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], r.at[i]); hi[i] = std::max(hi[i], r.at[i]); sum[i] += r.at[i]; }
        ++n;
    }
    if (!n) return false;
    for (int i = 0; i < 3; ++i) out[i] = pivot_ == PivotBox ? (lo[i] + hi[i]) * 0.5f : sum[i] / n;
    return true;
}
void Ui::MultiBegin(PoseSettings& pose, const PanelData& data, bool includeActive) {
    multi_.clear();
    const auto all = AllSelected();
    const bool her = std::any_of(all.begin(), all.end(), [](const SelItem& s) { return s.kind == SelUma && s.point < 0; });
    for (size_t k = includeActive ? 0 : 1; k < all.size(); ++k) {
        const SelItem& s = all[k];
        if (s.kind == SelBone || (her && CarriedTarget(s.kind, s.point))) continue;
        XfRef r;
        if (!Ref(pose, data, s, r)) continue;
        if (s.kind == SelUma && k != 0 && r.yaw && r.rot) {  // fold her yaw into her turn: one rotation to turn from (as her own R does)
            const float c = std::cos(*r.yaw * 0.0174533f), sn = std::sin(*r.yaw * 0.0174533f);
            for (int a = 0; a < 3; ++a) {
                float* v = &r.rot[a * 3];
                const float x = v[0] * c - v[1] * sn, y = v[0] * sn + v[1] * c;
                v[0] = x; v[1] = y;
            }
            *r.yaw = 0;
        }
        MultiStart m; m.it = s;
        for (int i = 0; i < 3; ++i) { m.pos[i] = r.pos[i]; m.at[i] = r.at[i]; }
        m.hasRot = r.rot != nullptr;
        for (int i = 0; i < 9; ++i) m.rot[i] = r.rot ? r.rot[i] : 0.0f;
        for (int i = 0; i < 3; ++i) m.scale[i] = r.scale ? r.scale[i] : 1.0f;
        multi_.push_back(m);
    }
    if (!PivotPoint(pose, data, multiPivot_)) for (int i = 0; i < 3; ++i) multiPivot_[i] = 0;
}
void Ui::MultiMove(PoseSettings& pose, const PanelData& data, const float d[3], bool keepUmaZ) {
    for (const MultiStart& m : multi_) {
        XfRef r;
        if (!Ref(pose, data, m.it, r)) continue;
        for (int i = 0; i < 3; ++i) if (!(keepUmaZ && i == 2 && m.it.kind == SelUma)) r.pos[i] = m.pos[i] + d[i];
    }
}
// every selected Uma's pose (the active one first when selected); idx: their scene index (-1 the active one)
std::vector<PoseSettings*> Ui::SelectedUmaPoses(PoseSettings& pose, const PanelData& data, std::vector<int>* idx) {
    std::vector<PoseSettings*> v;
    if (idx) idx->clear();
    for (const SelItem& s : AllSelected()) {
        if (s.kind != SelUma) continue;
        PoseSettings* p = s.point < 0 ? &pose : s.point < int(data.sceneUmas.size()) && s.point != data.activeUma ? data.sceneUmas[s.point].pose : nullptr;
        if (!p) continue;
        v.push_back(p);
        if (idx) idx->push_back(s.point);
    }
    return v;
}
void Ui::MultiTurn(PoseSettings& pose, const PanelData& data, const float M[9], const float s[3], const float ax[3][3]) {
    const SelItem act = Active();
    for (const MultiStart& m : multi_) {
        XfRef r;
        if (!Ref(pose, data, m.it, r)) continue;
        float at[3];
        if (pivot_ == PivotIndividual) for (int i = 0; i < 3; ++i) at[i] = m.at[i];
        else {
            const float v[3] = {m.at[0] - multiPivot_[0], m.at[1] - multiPivot_[1], m.at[2] - multiPivot_[2]};
            float w[3];
            for (int i = 0; i < 3; ++i) w[i] = M[i * 3] * v[0] + M[i * 3 + 1] * v[1] + M[i * 3 + 2] * v[2];
            float o[3] = {};
            for (int a = 0; a < 3; ++a) {
                const float t = Dot3(w, ax[a]) * s[a];
                for (int i = 0; i < 3; ++i) o[i] += ax[a][i] * t;
            }
            for (int i = 0; i < 3; ++i) at[i] = multiPivot_[i] + o[i];
        }
        for (int i = 0; i < 3; ++i) r.pos[i] = m.pos[i] + (at[i] - m.at[i]);
        if (m.it == act) continue;  // the active one's own turn is the gizmo's
        if (r.scale && !onlyLocations_)  // another Uma: her size by the same factors (Vasya: only the active one grew)
            for (int i = 0; i < 3; ++i) r.scale[i] = std::max(0.05f, std::min(20.0f, m.scale[i] * s[i]));
        if (m.hasRot && r.rot) {
            if (onlyLocations_) for (int i = 0; i < 9; ++i) r.rot[i] = m.rot[i];
            else for (int row = 0; row < 3; ++row) for (int i = 0; i < 3; ++i)
                r.rot[row * 3 + i] = M[i * 3] * m.rot[row * 3] + M[i * 3 + 1] * m.rot[row * 3 + 1] + M[i * 3 + 2] * m.rot[row * 3 + 2];
        }
    }
}
void Ui::MultiCancel(PoseSettings& pose, const PanelData& data) {
    for (const MultiStart& m : multi_) {
        XfRef r;
        if (!Ref(pose, data, m.it, r)) continue;
        for (int i = 0; i < 3; ++i) r.pos[i] = m.pos[i];
        if (m.hasRot && r.rot) for (int i = 0; i < 9; ++i) r.rot[i] = m.rot[i];
        if (r.scale) for (int i = 0; i < 3; ++i) r.scale[i] = m.scale[i];
    }
    multi_.clear();
}
// Blender's 3D cursor: a red / white ring with a cross
void Ui::DrawCursor(const PanelData& data) {
    if (!cursorSet_ || !data.haveView) return;
    ImVec2 s;
    if (!Project(data.vp, data.port, cursor_, s)) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float r = ImGui::GetFrameHeight() * 0.55f;
    for (int i = 0; i < 8; ++i) {
        dl->PathArcTo(s, r, 6.2831853f * i / 8, 6.2831853f * (i + 1) / 8, 6);
        dl->PathStroke(i % 2 ? IM_COL32(255, 255, 255, 255) : IM_COL32(230, 40, 40, 255), 0, 2.5f);
    }
    const ImU32 k = IM_COL32(0, 0, 0, 220);
    dl->AddLine(ImVec2(s.x - r * 1.6f, s.y), ImVec2(s.x - r * 0.5f, s.y), k, 1.5f);
    dl->AddLine(ImVec2(s.x + r * 0.5f, s.y), ImVec2(s.x + r * 1.6f, s.y), k, 1.5f);
    dl->AddLine(ImVec2(s.x, s.y - r * 1.6f), ImVec2(s.x, s.y - r * 0.5f), k, 1.5f);
    dl->AddLine(ImVec2(s.x, s.y + r * 0.5f), ImVec2(s.x, s.y + r * 1.6f), k, 1.5f);
}
// Blender's Transform Pivot Point menu (its header button, or the . key)
void Ui::PivotMenu() {
    static const char* names[5] = {"Bounding Box Center", "3D Cursor", "Individual Origins", "Median Point", "Active Element"};
    static const char* tips[5] = {"turn / size about the middle of the box round the selection",
                                  "turn / size about the 3D cursor (Shift + right click places it)",
                                  "each item turns / sizes in place, about itself",
                                  "about the average place of the selection",
                                  "about the active item (the last picked)"};
    static const char* shortN[5] = {"Box", "Cursor", "Individual", "Median", "Active"};
    const float h = ImGui::GetFrameHeight();
    char l[64]; sprintf_s(l, "%s##pivbtn", shortN[pivot_ < 0 || pivot_ > 4 ? 3 : pivot_]);
    if (ImGui::Button(l, ImVec2(h * 3.6f, 0))) ImGui::OpenPopup("##pivot");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Transform Pivot Point (the . key)");
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Period, false)) ImGui::OpenPopup("##pivot");
    if (ImGui::BeginPopup("##pivot")) {
        ImGui::TextDisabled("Transform Pivot Point");
        for (int i = 0; i < 5; ++i) {
            if (ImGui::Selectable(names[i], pivot_ == i)) { pivot_ = i; SavePanels(); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tips[i]);
        }
        ImGui::Separator();
        if (ImGui::Checkbox("Only Locations", &onlyLocations_)) SavePanels();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the items move round the pivot but keep their own turn");
        ImGui::Separator();
        if (ImGui::Selectable("Cursor to Selected")) cursorToSel_ = true;
        if (ImGui::Selectable("Hide cursor", false, cursorSet_ ? 0 : ImGuiSelectableFlags_Disabled)) cursorSet_ = false;
        ImGui::EndPopup();
    }
}

namespace {
// the mouse ray in the world (from the view's inverse: near and far plane points)
void MouseRay(const PanelData& d, ImVec2 m, float o[3], float dir[3]) {
    float a[3], b[3];
    Unproject(d.inv, d.port, m, 0.0f, a);
    Unproject(d.inv, d.port, m, 1.0f, b);
    float l = 0;
    for (int i = 0; i < 3; ++i) { o[i] = a[i]; dir[i] = b[i] - a[i]; l += dir[i] * dir[i]; }
    l = std::sqrt(l);
    for (int i = 0; i < 3; ++i) dir[i] /= l;
}
bool RayPlane(const float ro[3], const float rd[3], const float p[3], const float n[3], float out[3]) {
    const float den = Dot3(rd, n);
    if (std::fabs(den) < 1e-5f) return false;
    const float v[3] = {p[0] - ro[0], p[1] - ro[1], p[2] - ro[2]};
    const float t = Dot3(v, n) / den;
    if (t < 0) return false;
    for (int i = 0; i < 3; ++i) out[i] = ro[i] + rd[i] * t;
    return true;
}
// the point on the line (p, axis) closest to the ray
bool ClosestOnAxis(const float ro[3], const float rd[3], const float p[3], const float ax[3], float out[3]) {
    const float w[3] = {p[0] - ro[0], p[1] - ro[1], p[2] - ro[2]};
    const float b = Dot3(ax, rd), d = Dot3(ax, w), e = Dot3(rd, w);
    const float den = 1 - b * b;
    if (den < 1e-4f) return false;
    const float s = (b * e - d) / den;
    for (int i = 0; i < 3; ++i) out[i] = p[i] + ax[i] * s;
    return true;
}
float SegDist(ImVec2 m, ImVec2 a, ImVec2 b) {
    const float vx = b.x - a.x, vy = b.y - a.y, l2 = vx * vx + vy * vy;
    float t = l2 > 0 ? ((m.x - a.x) * vx + (m.y - a.y) * vy) / l2 : 0;
    t = std::max(0.0f, std::min(1.0f, t));
    const float dx = a.x + vx * t - m.x, dy = a.y + vy * t - m.y;
    return std::sqrt(dx * dx + dy * dy);
}
const ImU32 kAxisCol[3] = {IM_COL32(230, 66, 71, 255), IM_COL32(107, 199, 56, 255), IM_COL32(61, 133, 242, 255)};
const ImU32 kHoverCol = IM_COL32(255, 209, 38, 255);
}  // namespace

void Ui::MoveGizmo(PoseSettings& pose, const PanelData& data) {
    moveWant_ = false;
    if (SelectedCamIndex() >= 0 && SelectedCamIndex() == data.lookCam) return;  // looking through it: the view moves it, no gizmo in the shot
    ImGuiIO& kio = ImGui::GetIO();
    const bool hipsSel = (selKind_ == SelPoint && (selPoint_ == 9 || (selPoint_ >= 1 && selPoint_ <= 4))) || SelectedCam() || SelectedLight() || SelectedCar();  // turnable targets, cameras, lights, the car
    if (hipsSel && !kio.WantTextInput && !move_.on && !grab_.on && !kio.WantCaptureMouse && !(GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
        if (ImGui::IsKeyPressed(ImGuiKey_R, false)) { gizmoMode_ = 1; modalStart_ = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_G, false)) gizmoMode_ = 0;
    }
    // several selected (or the 3D cursor as the pivot): R / S work on any of them, turning / sizing about the pivot
    const bool group = selKind_ != SelBone && selKind_ != SelNone && (!extra_.empty() || (pivot_ == PivotCursor && cursorSet_));
    if (group && selKind_ != SelUma && !kio.WantTextInput && !move_.on && !grab_.on && !kio.WantCaptureMouse && !(GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
        if (!hipsSel && ImGui::IsKeyPressed(ImGuiKey_R, false)) { gizmoMode_ = 1; modalStart_ = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_S, false)) { gizmoMode_ = 2; modalStart_ = true; }
    }
    if (selKind_ == SelUma && !kio.WantTextInput && !move_.on && !grab_.on) {  // MapEditor's keys pick the mode
        const bool rmb = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;  // flying: W A S D are the camera's
        if (!rmb && !kio.WantCaptureMouse && ImGui::IsKeyPressed(ImGuiKey_R, false)) { gizmoMode_ = 1; modalStart_ = true; }
        if (!rmb && !kio.WantCaptureMouse && ImGui::IsKeyPressed(ImGuiKey_S, false)) { gizmoMode_ = 2; modalStart_ = true; }
    }
    {   // the toolbar's mode stays across selections (Blender's active tool); G / R / S change it as well
        const long long key = (long long)selKind_ * 100000 + selPoint_;
        if (key != toolSel_) { toolSel_ = key; gizmoMode_ = tool_; }
        else tool_ = gizmoMode_;
    }
    if (selKind_ != SelUma && !hipsSel && !group) gizmoMode_ = 0;
    if (hipsSel && gizmoMode_ == 2 && !group) gizmoMode_ = 0;
    if (gizmoMode_ != 0) { RotScaleGizmo(pose, data); return; }
    float* target = SelectedPoint(pose);
    ImGuiIO& io = ImGui::GetIO();
    if (!target || !data.haveView || grab_.on || drag_.on || (selKind_ == SelUma && !data.haveRoot)) { move_.on = false; return; }
    float origin[3];
    for (int i = 0; i < 3; ++i) origin[i] = selKind_ == SelUma ? data.rootPos[i] : target[i];
    if (!extra_.empty()) {  // several: the gizmo sits on the pivot (Blender); the grab moves them all by one offset
        if (move_.on) for (int i = 0; i < 3; ++i) origin[i] = move_.origin[i];
        else PivotPoint(pose, data, origin);
    }
    ImVec2 o;
    // off screen (behind the camera, e.g. looking through a camera standing in front of her, session 39): no
    // handles to grab or draw, but G (modal) still starts and runs; this was a plain return, so G did nothing
    const bool onScreen = Project(data.vp, data.port, origin, o);
    if (!onScreen) {
        if (move_.on && !move_.modal) { move_.on = false; return; }  // a handle drag cannot go on off screen
        o = ImVec2(data.port[0] + data.port[2] * 0.5f, data.port[1] + data.port[3] * 0.5f);
    }
    // world size of 90 px at the origin's depth (MapEditor's PixelRadius 90)
    const float cz = origin[0] * data.vp[2] + origin[1] * data.vp[6] + origin[2] * data.vp[10] + data.vp[14];
    const float cw = origin[0] * data.vp[3] + origin[1] * data.vp[7] + origin[2] * data.vp[11] + data.vp[15];
    float side[3];
    Unproject(data.inv, data.port, ImVec2(o.x + 90, o.y), cz / cw, side);
    const float ws = std::sqrt((side[0] - origin[0]) * (side[0] - origin[0]) + (side[1] - origin[1]) * (side[1] - origin[1]) +
                               (side[2] - origin[2]) * (side[2] - origin[2]));
    float axes[3][3];
    LocalFrame(pose, axes, localAxes_ != (move_.on && move_.flip));  // Global: the world's; Local: hers / the target's own
    ImVec2 tip[3];
    bool tipOk[3];
    for (int a = 0; a < 3; ++a) {
        const float p[3] = {origin[0] + axes[a][0] * ws, origin[1] + axes[a][1] * ws, origin[2] + axes[a][2] * ws};
        tipOk[a] = Project(data.vp, data.port, p, tip[a]);
    }
    // plane squares (MapEditor: 0.24 .. 0.48 of the size), plane i = the two axes other than i
    ImVec2 quad[3][4]; bool quadOk[3];
    for (int i = 0; i < 3; ++i) {
        const int a = (i + 1) % 3, b = (i + 2) % 3;
        const float f[4][2] = {{0.24f, 0.24f}, {0.48f, 0.24f}, {0.48f, 0.48f}, {0.24f, 0.48f}};
        quadOk[i] = true;
        for (int k = 0; k < 4; ++k) {
            float p[3];
            for (int c = 0; c < 3; ++c) p[c] = origin[c] + (axes[a][c] * f[k][0] + axes[b][c] * f[k][1]) * ws;
            quadOk[i] &= Project(data.vp, data.port, p, quad[i][k]);
        }
    }
    float ro[3], rd[3];
    MouseRay(data, io.MousePos, ro, rd);
    float fwd[3];  // the view direction (the ray through the origin)
    {
        float r2[3]; MouseRay(data, o, r2, fwd);
    }

    int hot = -1;
    if (move_.on) hot = move_.handle;
    else if (onScreen && !io.WantCaptureMouse && pointDrag_ < 0) {
        const ImVec2 m = io.MousePos;
        const float dc = std::sqrt((m.x - o.x) * (m.x - o.x) + (m.y - o.y) * (m.y - o.y));
        if (dc <= 0.09f * 90 + 5) hot = 6;
        if (false) {  // (old turn ring, replaced by the R mode) on the ground, 1.25 of the size (outside the arrow tips)
            const int n = 48; ImVec2 prev; bool prevOk = false; float best = 8;
            for (int i = 0; i <= n; ++i) {
                const float a = 6.2831853f * i / n;
                const float p[3] = {origin[0] + std::cos(a) * ws * 1.25f, origin[1] + std::sin(a) * ws * 1.25f, origin[2]};
                ImVec2 s; const bool ok = Project(data.vp, data.port, p, s);
                if (ok && prevOk) { const float d = SegDist(m, prev, s); if (d < best) { best = d; hot = 7; } }
                prev = s; prevOk = ok;
            }
        }
        for (int i = 0; i < 3 && hot < 0; ++i) {
            if (!quadOk[i]) continue;
            // inside the projected square (two triangles)
            auto inTri = [&](ImVec2 a, ImVec2 b, ImVec2 c) {
                const float d1 = (m.x - b.x) * (a.y - b.y) - (a.x - b.x) * (m.y - b.y);
                const float d2 = (m.x - c.x) * (b.y - c.y) - (b.x - c.x) * (m.y - c.y);
                const float d3 = (m.x - a.x) * (c.y - a.y) - (c.x - a.x) * (m.y - a.y);
                return !((d1 < 0 || d2 < 0 || d3 < 0) && (d1 > 0 || d2 > 0 || d3 > 0));
            };
            if (inTri(quad[i][0], quad[i][1], quad[i][2]) || inTri(quad[i][0], quad[i][2], quad[i][3])) hot = 3 + i;
        }
        if (hot < 0) {
            float best = 8;
            for (int a = 0; a < 3; ++a) {
                if (!tipOk[a]) continue;
                const float d = SegDist(m, o, tip[a]);
                if (d < best) { best = d; hot = a; }
            }
        }
        // refuse handles seen end-on (MapEditor: an axis under 12 px, a plane within 0.05 of edge-on)
        if (hot >= 0 && hot < 3) {
            const float l = std::sqrt((tip[hot].x - o.x) * (tip[hot].x - o.x) + (tip[hot].y - o.y) * (tip[hot].y - o.y));
            if (l < 12) hot = -1;
        } else if (hot >= 3 && hot < 6 && std::fabs(Dot3(axes[hot - 3], fwd)) < 0.05f) hot = -1;
        if (hot >= 0 && ImGui::IsMouseClicked(0) && !eatClick_) {
            float g[3]; bool ok;
            if (hot < 3) ok = ClosestOnAxis(ro, rd, origin, axes[hot], g);
            else if (hot < 6 || hot == 7) ok = RayPlane(ro, rd, origin, axes[hot < 6 ? hot - 3 : 2], g);
            else ok = RayPlane(ro, rd, origin, fwd, g);
            if (ok) {
                move_.on = true; move_.flip = false; move_.handle = hot; move_.modal = false;
                for (int i = 0; i < 3; ++i) { move_.origin[i] = origin[i]; move_.start[i] = target[i]; move_.grab[i] = g[i]; move_.fwd[i] = fwd[i]; }
                move_.startYaw = pose.yaw;
                move_.grabAngle = std::atan2(g[1] - origin[1], g[0] - origin[0]);
                MultiBegin(pose, data, false);
                eatClick_ = true;
            }
        }
    }
    // G on a selected target (the Uma has her own G in GrabKeys): Blender's grab, in the view plane at its depth
    bool gStarted = false;
    if (!move_.on && (selKind_ == SelPoint || selKind_ == SelUma) && !io.WantTextInput && !io.WantCaptureMouse &&
        !(GetAsyncKeyState(VK_RBUTTON) & 0x8000) && ImGui::IsKeyPressed(ImGuiKey_G, false)) {  // (hips: the mode went back to Move above, same press)
        // behind the camera (or at it) the plane through her faced away and the mouse ray never met it: G did
        // nothing (Vasya session 39: an Uma picked in the tree while looking through a camera standing in front of
        // her). Then the plane is put as far IN FRONT of the camera, facing it: the same moves, screen-parallel.
        float cro[3], cf[3];
        MouseRay(data, ImVec2(data.port[0] + data.port[2] * 0.5f, data.port[1] + data.port[3] * 0.5f), cro, cf);
        const float depth = (origin[0] - cro[0]) * cf[0] + (origin[1] - cro[1]) * cf[1] + (origin[2] - cro[2]) * cf[2];
        float po[3] = {origin[0], origin[1], origin[2]}, pn[3] = {fwd[0], fwd[1], fwd[2]};  // the grab plane
        if (depth < 0.3f) {
            const float dist = std::max(1.0f, std::fabs(depth));
            for (int i = 0; i < 3; ++i) { po[i] = cro[i] + cf[i] * dist; pn[i] = cf[i]; }
        }
        float g[3];
        if (RayPlane(ro, rd, po, pn, g)) {
            gStarted = true; slide_ = false;
            move_.on = true; move_.flip = false; move_.modal = true; move_.handle = 6; hot = 6;
            for (int i = 0; i < 3; ++i) { move_.origin[i] = po[i]; move_.start[i] = target[i]; move_.grab[i] = g[i]; move_.fwd[i] = pn[i]; }
            MultiBegin(pose, data, false);
        }
    }
    // modal: X / Y / Z lock to that world axis (again: free); re-measured from the start at the cursor
    if (move_.on && move_.modal) {
        const ImGuiKey axk[3] = {ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z};
        for (int a = 0; a < 3; ++a) {
            if (io.KeyCtrl || !ImGui::IsKeyPressed(axk[a], false)) continue;
            // Blender: X = the bar's orientation, X again = the other one, a third time = free
            if (move_.handle != a) { move_.handle = a; move_.flip = false; }
            else if (!move_.flip) move_.flip = true;
            else { move_.handle = 6; move_.flip = false; }
            slide_ = false;
            LocalFrame(pose, axes, localAxes_ != move_.flip);
            for (int i = 0; i < 3; ++i) target[i] = move_.start[i];
            { const float z0[3] = {}; MultiMove(pose, data, z0); }
            float g[3];
            const bool ok = move_.handle < 3 ? ClosestOnAxis(ro, rd, move_.origin, axes[move_.handle], g)
                                             : RayPlane(ro, rd, move_.origin, move_.fwd, g);
            if (ok) for (int i = 0; i < 3; ++i) move_.grab[i] = g[i];
        }
        // G again (Blender's G G slides along a surface): along the ground, each moved Uma dropped onto the road; G a
        // third time: free again. From the start, re-anchored at the cursor
        const bool carCtl = selKind_ == SelPoint && selPoint_ > kCarPoint && selPoint_ <= kCarPoint + 6;  // no G G on the car's controllers (Vasya)
        if (!gStarted && !carCtl && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
            slide_ = !slide_;
            move_.handle = 6; move_.flip = false;
            for (int i = 0; i < 3; ++i) target[i] = move_.start[i];
            { const float z0[3] = {}; MultiMove(pose, data, z0); }
            const float up[3] = {0, 0, 1};
            float g[3];
            if (slide_ ? RayPlane(ro, rd, move_.origin, up, g) : RayPlane(ro, rd, move_.origin, move_.fwd, g))
                for (int i = 0; i < 3; ++i) move_.grab[i] = g[i];
        }
        hot = move_.handle;
    }
    if (!move_.on) slide_ = false;
    if (move_.on) {
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (move_.modal && (GetAsyncKeyState(VK_RBUTTON) & 0x8000));
        const bool apply = move_.modal ? (ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) : !io.MouseDown[0];
        if (cancel) {  // put it back
            for (int i = 0; i < 3; ++i) target[i] = move_.start[i];
            if (move_.handle == 7) pose.yaw = move_.startYaw;
            MultiCancel(pose, data);
            move_.on = false;
        } else if (apply) {
            move_.on = false; multi_.clear();
            if (move_.modal) eatClick_ = true;
        } else if (move_.handle == 7) {  // turn: the mouse angle on the ground around her, from the grab
            float p[3];
            if (RayPlane(ro, rd, move_.origin, axes[2], p)) {
                float d = (std::atan2(p[1] - move_.origin[1], p[0] - move_.origin[0]) - move_.grabAngle) * 57.2957795f;
                while (d > 180) d -= 360;
                while (d < -180) d += 360;
                if (io.KeyCtrl) d = std::round(d / 15) * 15;  // snap (MapEditor's 15 deg)
                float y = move_.startYaw + d;
                while (y > 180) y -= 360;
                while (y < -180) y += 360;
                pose.yaw = y;
            }
        } else {
            const int h = move_.handle;
            float p[3]; bool ok;
            const float up[3] = {0, 0, 1};
            if (slide_) ok = RayPlane(ro, rd, move_.origin, up, p);  // G G: across the ground, her height from the road
            else if (h < 3) ok = ClosestOnAxis(ro, rd, move_.origin, axes[h], p);
            else if (h < 6) ok = RayPlane(ro, rd, move_.origin, axes[h - 3], p);
            else ok = RayPlane(ro, rd, move_.origin, move_.fwd, p);
            if (ok) {
                float d[3];
                for (int i = 0; i < 3; ++i) {
                    d[i] = p[i] - move_.grab[i];
                    if (slide_ && i == 2) d[i] = 0;
                    if (io.KeyCtrl) d[i] = std::round(d[i] / 0.1f) * 0.1f;  // snap
                    if (slide_ && i == 2 && selKind_ == SelUma) continue;  // her height stays the road's (dropped each frame)
                    if (!ActiveCarried()) target[i] = move_.start[i] + d[i];  // (her target with her selected: she carries it)
                }
                MultiMove(pose, data, d, slide_);
                if (slide_) { std::vector<int> ix; SelectedUmaPoses(pose, data, &ix); for (int u : ix) snapReq_.push_back(u); }
                char rb[192];
                if (move_.modal && slide_) sprintf_s(rb, "slide on the ground %.2f, %.2f m   G free   Ctrl snap   LMB / Enter apply   Esc cancel", d[0], d[1]);
                else sprintf_s(rb, move_.modal ? "move %.2f, %.2f, %.2f m   G G on the ground   X / Y / Z axis   Ctrl snap   LMB / Enter apply   Esc cancel"
                                               : "move %.2f, %.2f, %.2f m   Ctrl snap   Esc cancel", d[0], d[1], d[2]);
                ImDrawList* fl = ImGui::GetForegroundDrawList();
                const ImVec2 sz = ImGui::CalcTextSize(rb);
                const ImVec2 rp(io.DisplaySize.x - sz.x - 26, io.DisplaySize.y * 0.6f);
                fl->AddRectFilled(ImVec2(rp.x - 10, rp.y - 6), ImVec2(rp.x + sz.x + 10, rp.y + sz.y + 6), IM_COL32(0, 0, 0, 200), 4);
                fl->AddText(rp, IM_COL32(255, 255, 255, 255), rb);
            }
        }
    }
    moveWant_ = hot >= 0 || move_.on;
    if (!onScreen) return;  // nothing of the gizmo to draw

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < 3; ++i) {
        if (!quadOk[i]) continue;
        const ImU32 c = hot == 3 + i ? kHoverCol : ((kAxisCol[i] & 0x00FFFFFFu) | 0x60000000u);
        dl->AddConvexPolyFilled(quad[i], 4, c);
    }
    for (int a = 0; a < 3; ++a) {
        if (!tipOk[a]) continue;
        const ImU32 c = hot == a ? kHoverCol : kAxisCol[a];
        const ImVec2 s0(o.x + (tip[a].x - o.x) * 0.14f, o.y + (tip[a].y - o.y) * 0.14f);
        const ImVec2 s1(o.x + (tip[a].x - o.x) * 0.80f, o.y + (tip[a].y - o.y) * 0.80f);
        dl->AddLine(s0, s1, IM_COL32(0, 0, 0, 150), 5);
        dl->AddLine(s0, s1, c, 3);
        // the head: a triangle from 0.8 to the tip, as wide as it is long / 2
        const float vx = tip[a].x - s1.x, vy = tip[a].y - s1.y, l = std::sqrt(vx * vx + vy * vy);
        if (l > 1) {
            const float nx = -vy / l * l * 0.45f, ny = vx / l * l * 0.45f;
            dl->AddTriangleFilled(tip[a], ImVec2(s1.x + nx, s1.y + ny), ImVec2(s1.x - nx, s1.y - ny), c);
        }
    }
    dl->AddCircle(o, 0.09f * 90, hot == 6 ? kHoverCol : IM_COL32(217, 217, 224, 255), 0, 2.5f);
    if (false) {  // (old turn ring)
        const int n = 48; ImVec2 pts[n]; int k = 0;
        for (int i = 0; i < n; ++i) {
            const float a = 6.2831853f * i / n;
            const float p[3] = {origin[0] + std::cos(a) * ws * 1.25f, origin[1] + std::sin(a) * ws * 1.25f, origin[2]};
            if (!Project(data.vp, data.port, p, pts[k])) { k = 0; break; }
            ++k;
        }
        if (k == n) {
            dl->AddPolyline(pts, n, IM_COL32(0, 0, 0, 150), ImDrawFlags_Closed, 5.0f);
            dl->AddPolyline(pts, n, hot == 7 ? kHoverCol : kAxisCol[2], ImDrawFlags_Closed, 2.5f);
        }
        if (move_.on && move_.handle == 7) {
            char rb[64]; sprintf_s(rb, "turn %.0f deg   Ctrl snap 15   Esc cancel", pose.yaw - move_.startYaw);
            ImGui::GetForegroundDrawList()->AddText(ImVec2(o.x + 20, o.y + 20), IM_COL32(255, 255, 255, 255), rb);
        }
    }
}

namespace {
// v about the unit axis by a radians (right hand), in place
void TurnVec(float v[3], const float ax[3], float a) {
    const float c = std::cos(a), s = std::sin(a), d = ax[0] * v[0] + ax[1] * v[1] + ax[2] * v[2];
    const float cr[3] = {ax[1] * v[2] - ax[2] * v[1], ax[2] * v[0] - ax[0] * v[2], ax[0] * v[1] - ax[1] * v[0]};
    for (int i = 0; i < 3; ++i) v[i] = v[i] * c + cr[i] * s + ax[i] * d * (1 - c);
}
}  // namespace

// R / S on the selected Uma (MapEditor's EditorGizmo Rotate / Scale): world X / Y / Z rings and the view ring, the
// angle measured on screen around the centre (sign by the axis facing the camera, as its RingScreenMode); scale along
// her own axes (cubes) or all three (centre), as the ratio of screen distances from the centre
void Ui::RotScaleGizmo(PoseSettings& pose, const PanelData& data) {
    ImGuiIO& io = ImGui::GetIO();
    // the hips target turns too (R only): its own turn, about itself
    // the hips and the hand / foot targets turn too (R only): their own turn, about themselves
    RenderCam* cam = SelectedCam();  // a render camera turns as a target does (its rows: forward, left, up)
    StudioLight* lit = SelectedLight();
    StudioCar* scar = SelectedCar();
    const bool her = selKind_ == SelUma;
    const bool hips = !her;  // (named for the first one: anything but her turns about itself, no yaw)
    // several selected (or the 3D cursor as the pivot): any of them turns / sizes the group about the pivot; one with no
    // turn of its own (a pole, the look target) drives a scratch turn the others follow
    const bool group = selKind_ != SelNone && selKind_ != SelBone && (!extra_.empty() || (pivot_ == PivotCursor && cursorSet_));
    const bool ownRot = her || (selKind_ == SelPoint && (selPoint_ == 9 || (selPoint_ >= 1 && selPoint_ <= 4))) || cam || lit || scar;
    if (!move_.on) {
        for (int i = 0; i < 9; ++i) scratchRot_[i] = i % 4 == 0 ? 1.0f : 0.0f;
        for (int i = 0; i < 3; ++i) scratchScale_[i] = 1;
    }
    float* R = scar ? scar->rot : lit ? lit->rot : cam ? cam->rot : her ? pose.rot : selPoint_ == 9 ? pose.hipsRot
             : (selPoint_ >= 1 && selPoint_ <= 4) ? pose.ikRot[selPoint_ - 1] : scratchRot_;
    float* Sc = her ? pose.scale : scratchScale_;
    if (!ownRot && !group) { move_.on = false; return; }
    if (!data.haveView || (her && !data.haveRoot) || grab_.on || drag_.on) { move_.on = false; return; }
    if (!her && gizmoMode_ != 1 && !group) { move_.on = false; return; }
    float origin[3] = {data.rootPos[0], data.rootPos[1], data.rootPos[2]};  // her root: what the turn pivots on
    if (!her) if (const float* sp = SelectedPoint(pose)) for (int i = 0; i < 3; ++i) origin[i] = sp[i];
    if (group) {  // the pivot (fixed while turning: the items move round it)
        if (move_.on) for (int i = 0; i < 3; ++i) origin[i] = multiPivot_[i];
        else PivotPoint(pose, data, origin);
    }
    ImVec2 o;
    if (!Project(data.vp, data.port, origin, o)) { move_.on = false; return; }
    const float cz = origin[0] * data.vp[2] + origin[1] * data.vp[6] + origin[2] * data.vp[10] + data.vp[14];
    const float cw = origin[0] * data.vp[3] + origin[1] * data.vp[7] + origin[2] * data.vp[11] + data.vp[15];
    float side[3];
    Unproject(data.inv, data.port, ImVec2(o.x + 90, o.y), cz / cw, side);
    const float ws = std::sqrt((side[0] - origin[0]) * (side[0] - origin[0]) + (side[1] - origin[1]) * (side[1] - origin[1]) +
                               (side[2] - origin[2]) * (side[2] - origin[2]));
    float fwd[3], r2[3];
    MouseRay(data, o, r2, fwd);
    static const float waxes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    const bool rotate = gizmoMode_ == 1;
    // scale axes: hers (with the yaw on top), unit
    float laxes[3][3];
    for (int a = 0; a < 3; ++a) {
        for (int i = 0; i < 3; ++i) laxes[a][i] = R[a * 3 + i];
        const float z[3] = {0, 0, 1};
        if (!hips) TurnVec(laxes[a], z, pose.yaw * 0.0174533f);
    }
    // rotate rings: the world's (Global) or her / the target's own (Local); a turn about its own axis keeps that axis
    float raxes[3][3];
    for (int a = 0; a < 3; ++a) for (int i = 0; i < 3; ++i) raxes[a][i] = localAxes_ ? laxes[a][i] : waxes[a][i];
    // ring polylines (rotate) / axis tips (scale)
    const int n = 48;
    ImVec2 ring[4][n]; bool ringOk[4] = {true, true, true, true};
    if (rotate) {
        float u[3], v[3];
        for (int r = 0; r < 4; ++r) {
            const float* ax = r < 3 ? raxes[r] : fwd;
            const float rad = (r < 3 ? 1.0f : 1.18f) * ws;
            // two unit vectors across the axis
            const float t[3] = {std::fabs(ax[2]) < 0.9f ? 0.0f : 1.0f, 0, std::fabs(ax[2]) < 0.9f ? 1.0f : 0.0f};
            u[0] = ax[1] * t[2] - ax[2] * t[1]; u[1] = ax[2] * t[0] - ax[0] * t[2]; u[2] = ax[0] * t[1] - ax[1] * t[0];
            const float ul = std::sqrt(Dot3(u, u)); for (int i = 0; i < 3; ++i) u[i] /= ul;
            v[0] = ax[1] * u[2] - ax[2] * u[1]; v[1] = ax[2] * u[0] - ax[0] * u[2]; v[2] = ax[0] * u[1] - ax[1] * u[0];
            for (int k = 0; k < n && ringOk[r]; ++k) {
                const float a = 6.2831853f * k / n, ca = std::cos(a) * rad, sa = std::sin(a) * rad;
                const float p[3] = {origin[0] + u[0] * ca + v[0] * sa, origin[1] + u[1] * ca + v[1] * sa, origin[2] + u[2] * ca + v[2] * sa};
                ringOk[r] = Project(data.vp, data.port, p, ring[r][k]);
            }
        }
    }
    ImVec2 tip[3]; bool tipOk[3];
    for (int a = 0; a < 3; ++a) {
        const float p[3] = {origin[0] + laxes[a][0] * ws, origin[1] + laxes[a][1] * ws, origin[2] + laxes[a][2] * ws};
        tipOk[a] = Project(data.vp, data.port, p, tip[a]);
    }

    int hot = -1;  // rotate: 0..2 world rings, 3 view ring; scale: 0..2 her axes, 6 centre (uniform)
    const ImVec2 m = io.MousePos;
    // a modal start (R / S pressed): about the view axis / all three axes, from where the mouse is
    const bool startModal = modalStart_ && !move_.on;
    modalStart_ = false;
    if (move_.on) hot = move_.handle;
    else if (startModal) hot = rotate ? 3 : 6;
    else if (!io.WantCaptureMouse && pointDrag_ < 0) {
        float best = 8;
        if (rotate) {
            for (int r = 0; r < 4; ++r) {
                if (!ringOk[r]) continue;
                for (int k = 0; k < n; ++k) {
                    const float d = SegDist(m, ring[r][k], ring[r][(k + 1) % n]);
                    if (d < best) { best = d; hot = r; }
                }
            }
        } else {
            const float dc = std::sqrt((m.x - o.x) * (m.x - o.x) + (m.y - o.y) * (m.y - o.y));
            if (dc <= 0.09f * 90 + 5) hot = 6;
            for (int a = 0; a < 3 && hot < 0; ++a) {
                if (!tipOk[a]) continue;
                const float l = std::sqrt((tip[a].x - o.x) * (tip[a].x - o.x) + (tip[a].y - o.y) * (tip[a].y - o.y));
                const float d = SegDist(m, o, tip[a]);
                if (l >= 12 && d < best) { best = d; hot = a; }
            }
        }
    }
    if (!move_.on && hot >= 0 && (startModal || (ImGui::IsMouseClicked(0) && !eatClick_ && !io.WantCaptureMouse))) {
        {
            move_.on = true; move_.flip = false; move_.handle = hot; move_.modal = startModal;
            move_.grabScreen.x = m.x; move_.grabScreen.y = m.y;
            move_.angle = 0; move_.lastRaw = 0;
            // fold the yaw into her rotation: one rotation to turn from
            const float z[3] = {0, 0, 1};
            if (!hips) {
                for (int a = 0; a < 3; ++a) TurnVec(&R[a * 3], z, pose.yaw * 0.0174533f);
                pose.yaw = 0;
            }
            for (int i = 0; i < 9; ++i) move_.startRot[i] = R[i];
            for (int i = 0; i < 3; ++i) { move_.startScale[i] = Sc[i]; move_.fwd[i] = fwd[i]; }
            if (group) { MultiBegin(pose, data, true); for (int i = 0; i < 3; ++i) multiPivot_[i] = origin[i]; }
            eatClick_ = true;
        }
    }
    char rb[128] = "";
    if (move_.on && move_.modal) {
        // X / Y / Z: lock to that axis (world for R, hers for S); the same key again frees it. Re-measured from the
        // start, as Blender: the whole move so far is redone about the new axis
        const ImGuiKey axk[3] = {ImGuiKey_X, ImGuiKey_Y, ImGuiKey_Z};
        for (int a = 0; a < 3; ++a) {
            if (io.KeyCtrl || !ImGui::IsKeyPressed(axk[a], false)) continue;
            if (rotate) {  // Blender: X = the bar's orientation, X again = the other one, a third time = free
                if (move_.handle != a) { move_.handle = a; move_.flip = false; }
                else if (!move_.flip) move_.flip = true;
                else { move_.handle = 3; move_.flip = false; }
                for (int i = 0; i < 9; ++i) R[i] = move_.startRot[i];
                move_.grabScreen.x = m.x; move_.grabScreen.y = m.y; move_.angle = 0; move_.lastRaw = 0;
            } else move_.handle = move_.handle == a ? 6 : a;
        }
        if (rotate && !startModal && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
            for (int i = 0; i < 9; ++i) R[i] = move_.startRot[i];
            move_.handle = move_.handle == 4 ? 3 : 4;
            move_.grabScreen.x = m.x; move_.grabScreen.y = m.y; move_.angle = 0; move_.lastRaw = 0;
            float px[3], py[3];  // the screen's right and up through her root, in the world
            Unproject(data.inv, data.port, ImVec2(o.x + 50, o.y), cz / cw, px);
            Unproject(data.inv, data.port, ImVec2(o.x, o.y - 50), cz / cw, py);
            for (int i = 0; i < 3; ++i) { move_.vr[i] = px[i] - origin[i]; move_.vu[i] = py[i] - origin[i]; }
            Norm3(move_.vr); Norm3(move_.vu);
        }
        hot = move_.handle;
    }
    if (move_.on) {
        const int hd = move_.handle;
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                            (move_.modal && (GetAsyncKeyState(VK_RBUTTON) & 0x8000));
        const bool apply = move_.modal ? (ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) : !io.MouseDown[0];
        if (cancel) {
            for (int i = 0; i < 9; ++i) R[i] = move_.startRot[i];
            for (int i = 0; i < 3; ++i) Sc[i] = move_.startScale[i];
            MultiCancel(pose, data);
            move_.on = false;
        } else if (apply) {
            move_.on = false; multi_.clear();
            if (move_.modal) eatClick_ = true;  // the applying click picks nothing
        } else if (rotate && hd == 4) {  // trackball (MapEditor's DragTrackball: 0.4 deg per pixel)
            float ax = (m.x - move_.grabScreen.x) * 0.4f, ay = (m.y - move_.grabScreen.y) * 0.4f;
            if (io.KeyCtrl) { ax = std::round(ax / 15) * 15; ay = std::round(ay / 15) * 15; }
            for (int i = 0; i < 9; ++i) R[i] = move_.startRot[i];
            for (int r = 0; r < 3; ++r) {
                TurnVec(&R[r * 3], move_.vr, ay * 0.0174533f);
                TurnVec(&R[r * 3], move_.vu, ax * 0.0174533f);
            }
            sprintf_s(rb, "trackball %.0f, %.0f deg   R: back to the view axis   Ctrl snap 15   LMB / Enter apply   Esc cancel", ax, ay);
        } else if (rotate) {
            float lax[3] = {};  // Local: her / the target's own axis as at grab (the rows of the start turn)
            if (hd < 3) { for (int i = 0; i < 3; ++i) lax[i] = move_.startRot[hd * 3 + i]; Norm3(lax); }
            const float* ax = hd < 3 ? ((localAxes_ != move_.flip) ? lax : waxes[hd]) : move_.fwd;
            const float v0x = move_.grabScreen.x - o.x, v0y = move_.grabScreen.y - o.y, v1x = m.x - o.x, v1y = m.y - o.y;
            if (v0x * v0x + v0y * v0y >= 4 && v1x * v1x + v1y * v1y >= 4) {
                // screen y grows down: atan2 measures clockwise; clockwise = + about an axis pointing away
                float raw = (std::atan2(v1y, v1x) - std::atan2(v0y, v0x)) * (Dot3(ax, move_.fwd) >= 0 ? 1.0f : -1.0f);
                float step = raw - move_.lastRaw;  // summed across +-pi
                while (step > 3.14159265f) step -= 6.2831853f;
                while (step < -3.14159265f) step += 6.2831853f;
                move_.angle += step; move_.lastRaw = raw;
                float a = move_.angle;
                if (io.KeyCtrl) a = std::round(a / 0.261799f) * 0.261799f;  // 15 deg
                for (int i = 0; i < 9; ++i) R[i] = move_.startRot[i];
                for (int r = 0; r < 3; ++r) TurnVec(&R[r * 3], ax, a);
                sprintf_s(rb, move_.modal ? "%s %.0f deg   X / Y / Z axis   R trackball   Ctrl snap 15   LMB / Enter apply   Esc cancel"
                                          : "%s %.0f deg   Ctrl snap 15   Esc cancel",
                          hd == 0 ? ((localAxes_ != move_.flip) ? "local X" : "global X") : hd == 1 ? ((localAxes_ != move_.flip) ? "local Y" : "global Y")
                          : hd == 2 ? ((localAxes_ != move_.flip) ? "local Z" : "global Z") : "view", a * 57.2957795f);
            }
        } else {
            float f;
            if (hd == 6) {  // uniform: distance from the centre now / at grab (a grab on the centre: a pixel ramp)
                const float g = std::sqrt((move_.grabScreen.x - o.x) * (move_.grabScreen.x - o.x) + (move_.grabScreen.y - o.y) * (move_.grabScreen.y - o.y));
                const float cnow = std::sqrt((m.x - o.x) * (m.x - o.x) + (m.y - o.y) * (m.y - o.y));
                f = g > 4 ? cnow / g : 1 + (cnow - g) / 100;
            } else {        // along the axis's screen direction
                const float dx = tip[hd].x - o.x, dy = tip[hd].y - o.y, l2 = dx * dx + dy * dy;
                const float g = ((move_.grabScreen.x - o.x) * dx + (move_.grabScreen.y - o.y) * dy) / l2;
                const float cnow = ((m.x - o.x) * dx + (m.y - o.y) * dy) / l2;
                f = std::fabs(g) > 0.05f ? cnow / g : 1 + (cnow - g);
            }
            f = std::max(0.05f, f);
            if (io.KeyCtrl) f = std::max(0.1f, std::round(f * 10) / 10);
            for (int i = 0; i < 3; ++i) Sc[i] = std::max(0.05f, std::min(20.0f, move_.startScale[i] * (hd == 6 || hd == i ? f : 1)));
            sprintf_s(rb, move_.modal ? "%s x%.2f   X / Y / Z axis   Ctrl snap 0.1   LMB / Enter apply   Esc cancel"
                                      : "%s x%.2f   Ctrl snap 0.1   Esc cancel", hd == 6 ? "all" : hd == 0 ? "X" : hd == 1 ? "Y" : "Z", f);
        }
    }
    if (move_.on && group && !multi_.empty()) {  // the group follows the gizmo's turn / size (about the pivot)
        float M[9], sf[3];  // M = R^T * start: the world turn (new row = M row)
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
            float v = 0;
            for (int k = 0; k < 3; ++k) v += R[k * 3 + i] * move_.startRot[k * 3 + j];
            M[i * 3 + j] = v;
        }
        for (int a = 0; a < 3; ++a) sf[a] = move_.startScale[a] > 1e-5f ? Sc[a] / move_.startScale[a] : 1.0f;
        float sax[3][3];
        for (int a = 0; a < 3; ++a) { for (int i = 0; i < 3; ++i) sax[a][i] = laxes[a][i]; Norm3(sax[a]); }
        MultiTurn(pose, data, M, sf, sax);
        if (onlyLocations_ && ownRot && pivot_ != PivotIndividual) {  // the active keeps its own turn / size too
            for (int i = 0; i < 9; ++i) R[i] = move_.startRot[i];
            for (int i = 0; i < 3; ++i) Sc[i] = move_.startScale[i];
        }
    }
    moveWant_ = hot >= 0 || move_.on;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    if (rotate) {
        for (int r = 0; r < 4; ++r) {
            if (!ringOk[r]) continue;
            const ImU32 c = hot == r ? kHoverCol : r < 3 ? kAxisCol[r] : IM_COL32(158, 163, 179, 255);
            dl->AddPolyline(ring[r], n, IM_COL32(0, 0, 0, 150), ImDrawFlags_Closed, 5.0f);
            dl->AddPolyline(ring[r], n, c, ImDrawFlags_Closed, 2.5f);
        }
    } else {
        for (int a = 0; a < 3; ++a) {
            if (!tipOk[a]) continue;
            const ImU32 c = hot == a ? kHoverCol : kAxisCol[a];
            dl->AddLine(o, tip[a], IM_COL32(0, 0, 0, 150), 5);
            dl->AddLine(o, tip[a], c, 3);
            const float q = 6;
            dl->AddRectFilled(ImVec2(tip[a].x - q, tip[a].y - q), ImVec2(tip[a].x + q, tip[a].y + q), c);
        }
        dl->AddCircle(o, 0.09f * 90, hot == 6 ? kHoverCol : IM_COL32(217, 217, 224, 255), 0, 2.5f);
    }
    if (rb[0]) {
        ImDrawList* fl = ImGui::GetForegroundDrawList();
        const ImVec2 sz = ImGui::CalcTextSize(rb);
        const ImVec2 rp(io.DisplaySize.x - sz.x - 26, io.DisplaySize.y * 0.6f);
        fl->AddRectFilled(ImVec2(rp.x - 10, rp.y - 6), ImVec2(rp.x + sz.x + 10, rp.y + sz.y + 6), IM_COL32(0, 0, 0, 200), 4);
        fl->AddText(rp, IM_COL32(255, 255, 255, 255), rb);
    }
}

// Finger masters, Rigify super_finger's look: a stick along each finger with a small square at its tip, FK green.
// Shown with the FK / IK / Hands panel open (Rigify keeps them beside the IK arm; the curl runs under IK) or a master selected. A click selects it (its _01 bone + the master flag):
// R turns the whole finger from its base, S curls it.
// the selection's own axes (rows, unit): her turn with the yaw on top, a hand / foot / hips target's held turn;
// Global, or a point with no turn (pole, look target): the world's
void Ui::LocalFrame(const PoseSettings& pose, float out[3][3], bool local) const {
    for (int a = 0; a < 3; ++a) for (int i = 0; i < 3; ++i) out[a][i] = a == i ? 1.0f : 0.0f;
    if (!local) return;
    const float* R = nullptr;
    if (selKind_ == SelUma) R = pose.rot;
    else if (RenderCam* cam = SelectedCam()) R = cam->rot;
    else if (StudioLight* li = SelectedLight()) R = li->rot;
    else if (StudioCar* car = SelectedCar()) R = car->rot;
    else if (selKind_ == SelPoint && selPoint_ > kCarPoint && selPoint_ <= kCarPoint + 6 && car_) R = car_->rot;  // its controllers: the car's axes
    else if (selKind_ == SelPoint && selPoint_ == 9) R = pose.hipsRot;
    else if (selKind_ == SelPoint && selPoint_ >= 1 && selPoint_ <= 4) R = pose.ikRot[selPoint_ - 1];
    if (!R) return;
    const float z[3] = {0, 0, 1};
    for (int a = 0; a < 3; ++a) {
        for (int i = 0; i < 3; ++i) out[a][i] = R[a * 3 + i];
        if (selKind_ == SelUma) TurnVec(out[a], z, pose.yaw * 0.0174533f);
        Norm3(out[a]);
    }
}

// Blender's header Transform Orientation: Global / Local, top centre of the viewport; the gizmos (her move / turn
// rings, the targets, the FK bone rings) follow it. Scale always works on her own axes
// Panels are movable (Vasya: the Face panel ran off the screen). Each is placed by the layout until the user drags
// it; then it stays where it was put (this session) until System > Reset panel places.
void Ui::PanelPosXY(const char* win, float x, float y, float px, float py) {
    lastPanel_ = win;
    const auto sv = savedPanels_.find(win);  // a place kept from an earlier run (polish: saved panel places)
    if (sv != savedPanels_.end()) {
        ImGui::SetNextWindowPos(ImVec2(sv->second.first, sv->second.second), ImGuiCond_Always);
        movedPanels_.insert(win);
        savedPanels_.erase(sv);
        return;
    }
    if (movedPanels_.count(win)) return;
    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always, ImVec2(px, py));
}
// Unsaved changes (Vasya: an in-game popup instead of "Sure?"): before New scene, closing the studio, quitting
void Ui::ConfirmPopup(PanelActions& act) {
    auto doIt = [&](int what) {
        if (what == 1) { act.newScene = true; sceneName_[0] = 0; scenePick_.clear(); }
        else if (what == 2) act.close = true;
        else if (what == 3) { g_closeBypass = true; if (wnd_) PostMessageW(wnd_, WM_CLOSE, 0, 0); }
    };
    if (afterSave_) {  // Save picked: the action once the save has landed (the scene is clean), or give up
        if (!dirtyNow_) { doIt(afterSave_); afterSave_ = 0; }
        else if (--afterSaveWait_ <= 0) afterSave_ = 0;
    }
    if (!confirm_) return;
    if (!ImGui::IsPopupOpen("##unsaved")) { ImGui::OpenPopup("##unsaved"); strncpy_s(saveAs_, sceneName_, _TRUNCATE); }
    const ImGuiIO& io = ImGui::GetIO();
    const float h = ImGui::GetFrameHeight();
    const float W = std::min(io.DisplaySize.x - 32, h * 22);
    // the game's dialog (Quit to Main Menu?): black frame, light border, a grey inner box, centred text, wide buttons
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.45f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(W, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0.94f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(kFrameCol));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, h * 0.4f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(h * 0.6f, h * 0.6f));
    const bool open = ImGui::BeginPopupModal("##unsaved", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    if (!open) return;
    // GenericDialog_ThreeButton.fng (FEngLib): a grey inner backing holding everything; lime header top-left,
    // the message centred in white, then the buttons stacked full width (dark bars, grey text, lime when picked)
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float inner = ImGui::GetContentRegionAvail().x, pad = h * 0.6f;
    static const char* what[4] = {"", "Start a new scene?", "Close the studio?", "Quit the game?"};
    const float bh = h * 1.55f, gap = h * 0.3f, lh = ImGui::GetTextLineHeight();
    const float boxH = pad + lh * 1.3f + lh * 2.8f + h * 1.3f + 3 * (bh + gap) + pad;
    const ImVec2 b0 = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(b0, ImVec2(b0.x + inner, b0.y + boxH), IM_COL32(62, 62, 62, 240), h * 0.35f);
    ImGui::SetCursorScreenPos(ImVec2(b0.x + pad, b0.y + pad));
    if (titleFont_) ImGui::PushFont(titleFont_, ImGui::GetFontSize() * 1.15f);
    ImGui::TextColored(ImVec4(207 / 255.f, 244 / 255.f, 138 / 255.f, 1), "Unsaved changes");  // HEADER_TEXT_02's colour
    if (titleFont_) ImGui::PopFont();
    auto centred = [&](const char* t, float y) {
        const ImVec2 ts = ImGui::CalcTextSize(t);
        dl->AddText(ImVec2(b0.x + (inner - ts.x) * 0.5f, y), IM_COL32(255, 255, 255, 255), t);
    };
    const float my = ImGui::GetCursorScreenPos().y + lh * 0.3f;
    centred(what[confirm_], my);
    centred("This scene has changes that are not saved.", my + lh * 1.2f);
    ImGui::SetCursorScreenPos(ImVec2(b0.x + pad, my + lh * 2.8f));
    const float iw = inner - 2 * pad;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("save as");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(iw - ImGui::CalcTextSize("save as").x - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##saveas", "scene name", saveAs_, sizeof saveAs_);
    std::string nm = saveAs_;
    for (char& ch : nm) if (strchr("\\/:*?\"<>|", ch)) ch = '_';
    float by = ImGui::GetCursorScreenPos().y + gap;
    auto slab = [&](const char* id, const char* label, bool enabled) {
        const ImVec2 p0(b0.x + pad, by);
        ImGui::SetCursorScreenPos(p0);
        const bool hit = ImGui::InvisibleButton(id, ImVec2(iw, bh)) && enabled;
        const bool hot = ImGui::IsItemHovered() && enabled;
        dl->AddRectFilled(p0, ImVec2(p0.x + iw, p0.y + bh), hot ? IM_COL32(30, 34, 26, 235) : IM_COL32(24, 24, 24, 200), bh * 0.5f);
        const ImVec2 ts = ImGui::CalcTextSize(label);
        dl->AddText(ImVec2(p0.x + (iw - ts.x) * 0.5f, p0.y + (bh - ts.y) * 0.5f),
                    !enabled ? IM_COL32(110, 110, 110, 255) : hot ? kLime : IM_COL32(225, 225, 225, 255), label);
        by += bh + gap;
        return hit;
    };
    int pick = 0;
    if (slab("##save", "Save", !nm.empty())) pick = 1;
    if (slab("##discard", confirm_ == 3 ? "Don't save" : "Discard", true)) pick = 2;
    if (slab("##cancel", "Cancel", true) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) pick = 3;
    ImGui::SetCursorScreenPos(ImVec2(b0.x, b0.y + boxH));
    ImGui::Dummy(ImVec2(inner, 0));
    if (pick == 1) {
        act.saveScene = nm; strncpy_s(sceneName_, nm.c_str(), _TRUNCATE);
        afterSave_ = confirm_; afterSaveWait_ = 120;  // ~2 s for the save (next frame) to land
    } else if (pick == 2) doIt(confirm_);
    if (pick) { confirm_ = 0; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

void Ui::SavePanels() {
    if (panelFile.empty()) return;
    FILE* f = nullptr;
    if (fopen_s(&f, panelFile.c_str(), "w") != 0 || !f) return;
    for (const std::string& n : movedPanels_)
        if (const ImGuiWindow* w = ImGui::FindWindowByName(n.c_str())) fprintf(f, "%.0f %.0f %s\n", w->Pos.x, w->Pos.y, n.c_str());
    if (timelineH_ > 0) fprintf(f, "0 %.0f #timeline\n", timelineH_);
    for (const auto& [n, wh] : panelSize_) fprintf(f, "%.0f %.0f #size:%s\n", wh.first, wh.second, n.c_str());
    fprintf(f, "%d %d #pivot\n", pivot_, onlyLocations_ ? 1 : 0);
    fprintf(f, "%d 0 #movectl\n", showMoveCtl ? 1 : 0);
    for (const auto& [n, xy] : savedPanels_) fprintf(f, "%.0f %.0f %s\n", xy.first, xy.second, n.c_str());  // not opened yet this run
    fclose(f);
}
// Panels sized by their edges (Vasya session 41). They size themselves (AlwaysAutoResize: ImGui's own edge dragging is
// off then), so a dragged size is given as equal limits; 0 on an axis = not dragged, the layout's own limits
void Ui::PanelLimits(const char* win, float w0, float h0, float w1, float h1) {
    const auto it = panelSize_.find(win);
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    if (it != panelSize_.end()) {
        if (it->second.first > 0) w0 = w1 = std::min(it->second.first, ds.x);
        if (it->second.second > 0) h0 = h1 = std::min(it->second.second, ds.y);
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(w0, h0), ImVec2(w1, h1));
}
// right after Begin: a drag of the left / right / bottom edge (both at a bottom corner). tall = false: the height is its
// content's (or its own: the timeline), only the width is dragged
void Ui::PanelEdges(const char* win, bool tall) {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    const ImGuiIO& io = ImGui::GetIO();
    const float h = ImGui::GetFrameHeight(), band = 6;
    const ImVec2 a = w->Pos, b(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y), mp = io.MousePos;
    const ImGuiID id = w->GetID("##edge");
    if (edge_.win != win) {
        const bool over = g.HoveredWindow && g.HoveredWindow->RootWindow == w->RootWindow && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        const bool r = over && mp.x >= b.x - band, l = over && mp.x < a.x + band, d = tall && over && mp.y >= b.y - band;
        if (!edge_.win.empty() || !(r || l || d) || io.MouseDown[0] && !ImGui::IsMouseClicked(0)) return;
        if (ImGui::IsMouseClicked(0)) {
            edge_ = {win, l, r, d, mp.x, mp.y, w->Size.x, w->Size.y, a.x};
            movedPanels_.insert(win);  // it keeps this place from now on, or the layout would pull the other edge along
        } else {
            const ImU32 c = (kLime & 0x00FFFFFF) | 0xB0000000;
            ImDrawList* dl = ImGui::GetForegroundDrawList();
            if (r) dl->AddLine(ImVec2(b.x - 1, a.y + 4), ImVec2(b.x - 1, b.y - 4), c, 3);
            if (l) dl->AddLine(ImVec2(a.x + 1, a.y + 4), ImVec2(a.x + 1, b.y - 4), c, 3);
            if (d) dl->AddLine(ImVec2(a.x + 4, b.y - 1), ImVec2(b.x - 4, b.y - 1), c, 3);
            return;
        }
    }
    if (!io.MouseDown[0]) {
        if (g.ActiveId == id) ImGui::ClearActiveID();
        edge_ = PanelEdge();
        SavePanels();
        return;
    }
    ImGui::SetActiveID(id, w);  // the press is the edge's: nothing in the panel takes it, and the panel does not move
    ImGui::KeepAliveID(id);
    auto& sz = panelSize_[win];
    const float minW = edge_.win == "##timeline" ? std::max(h * 12, timelineMinW_) : h * (tall ? 7.0f : 12.0f);
    if (edge_.l || edge_.r) sz.first = std::max(minW, std::min(io.DisplaySize.x, edge_.w + (mp.x - edge_.x) * (edge_.r ? 1 : -1)));
    if (edge_.l) ImGui::SetWindowPos(ImVec2(edge_.px + edge_.w - sz.first, w->Pos.y));
    if (edge_.d) sz.second = std::max(h * 4, std::min(io.DisplaySize.y - w->Pos.y, edge_.h + mp.y - edge_.y));
}
// a list in the options panel: n lines, more when the panel was dragged taller than its content
float Ui::ListHeight(int n) {
    const auto it = panelSize_.find("##panel");
    if (it == panelSize_.end() || it->second.second <= 0) listExtra_ = 0;
    else {
        const ImGuiWindow* w = ImGui::GetCurrentWindow();
        const float room = w->Size.y - ImGui::GetStyle().WindowPadding.y * 2 - w->ContentSize.y;  // (last frame's content)
        if (std::fabs(room) > 1.5f) listExtra_ = std::max(0.0f, std::floor(listExtra_ + room));
    }
    return n * ImGui::GetTextLineHeightWithSpacing() + listExtra_;
}
// the height left below the next window's top (last frame's place): taller content scrolls
float Ui::PanelMaxH() const {
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    float top = g.NextWindowData.HasFlags & ImGuiNextWindowDataFlags_HasPos ? g.NextWindowData.PosVal.y : 16;
    if (!(g.NextWindowData.HasFlags & ImGuiNextWindowDataFlags_HasPos))  // a dragged panel: where it is now
        if (const ImGuiWindow* w = ImGui::FindWindowByName(lastPanel_.c_str())) top = w->Pos.y;
    return std::max(ImGui::GetFrameHeight() * 8, ImGui::GetIO().DisplaySize.y - top - 16 - bottomInset_);
}

// the camera V / Numpad 0 / O and the top-right buttons act on: looked through, else selected, else the one before, else
// the first; -1 none
int Ui::HotCam(const PanelData& data) {
    const int n = data.cams ? int(data.cams->size()) : 0;
    if (data.lookCam >= 0) lastCam_ = data.lookCam;
    else if (selKind_ == SelPoint && selPoint_ >= kCamPoint && selPoint_ < kCamPoint + n) lastCam_ = selPoint_ - kCamPoint;
    if (lastCam_ >= n) lastCam_ = n - 1;
    if (lastCam_ < 0 && n) lastCam_ = 0;
    return lastCam_;
}
void Ui::OrientationBar(const PanelData& data, PanelActions& act) {
    ImGuiIO& io = ImGui::GetIO();
    const float h = ImGui::GetFrameHeight();
    // fixed at the top-right, above the scene tree: it no longer moves with the panel widths (Vasya)
    PanelPos("##orient", ImVec2(io.DisplaySize.x - 16, 16), ImVec2(1, 0));
    ImGui::Begin("##orient", nullptr, kPanelFlags | ImGuiWindowFlags_AlwaysAutoResize);
    const int hc = HotCam(data);  // through the camera and its overlay, whatever is selected (Vasya session 41)
    if (hc >= 0) {
        if (MenuButton("Look through", data.lookCam >= 0, h * 6)) act.lookCam = data.lookCam >= 0 ? -1 : hc;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("V or Numpad 0: through %s and back", (*data.cams)[hc].name.c_str());
        CamVideo& v = (*data.cams)[hc].video;
        ImGui::SameLine();
        if (MenuButton("Overlay", v.on && !v.file.empty(), h * 4.2f, !v.file.empty())) v.on = !v.on;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(v.file.empty() ? "%s has no video overlay (Camera panel)" : "O: %s's video overlay on / off", (*data.cams)[hc].name.c_str());
        ImGui::SameLine(0, h);
    }
    ImGui::BeginGroup();
    if (MenuButton("Global", !localAxes_, h * 4)) localAxes_ = false;
    ImGui::SameLine();
    if (MenuButton("Local", localAxes_, h * 4)) localAxes_ = true;
    ImGui::EndGroup();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("gizmo axes: the world's or the selection's own (her, a hand / foot / hips target, an FK bone)");
    ImGui::End();
}

// Rigify's foot roll control (our own drawing): a yellow arc behind the heel of each IK foot, in the foot's
// forward / up plane. Drag it up: the heel lifts on the ball of the foot (+); down: the toes lift on the heel (-).
// 0.4 deg per pixel, Ctrl snaps 5, Esc / RMB cancel, double click back to 0. The panel's Roll sliders show the value
void Ui::FootRollHandles(PoseSettings& pose, const PanelData& data) {
    ImGuiIO& io = ImGui::GetIO();
    if (!data.haveView) { roll_.on = false; return; }
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const ImU32 yellow = IM_COL32(245, 201, 13, 255);
    int hot = -1; float best = 8;
    ImVec2 arc[2][17]; bool ok[2] = {};
    for (int f = 0; f < 2; ++f) {
        const int l = 2 + f;
        if (!pose.ikOn[l] || !pose.ikSet[l] || !data.haveFoot[f]) continue;
        const float* F = data.footAx[f];  // rows: forward, side, up
        float heel[3];
        for (int i = 0; i < 3; ++i) heel[i] = pose.ikTarget[l][i] + data.footSole[f][i] - F[i] * 0.15f + F[6 + i] * 0.03f;
        ok[f] = true;
        for (int k = 0; k <= 16 && ok[f]; ++k) {  // a half circle bulging back from the heel, up to down
            const float t = 3.14159265f * k / 16, cu = std::cos(t) * 0.045f, su = std::sin(t) * 0.045f;
            float p[3];
            for (int i = 0; i < 3; ++i) p[i] = heel[i] + F[6 + i] * cu - F[i] * su;
            ok[f] = Project(data.vp, data.port, p, arc[f][k]);
        }
        if (!ok[f] || io.WantCaptureMouse || roll_.on) continue;
        for (int k = 0; k < 16; ++k) {
            const float d = SegDist(io.MousePos, arc[f][k], arc[f][k + 1]);
            if (d < best) { best = d; hot = f; }
        }
    }
    if (roll_.on) hot = roll_.foot;
    if (!roll_.on && hot >= 0 && !eatClick_ && !grab_.on && !move_.on && !drag_.on) {
        if (ImGui::IsMouseDoubleClicked(0)) { pose.footRoll[hot] = 0; eatClick_ = true; }
        else if (ImGui::IsMouseClicked(0)) {
            roll_.on = true; roll_.foot = hot; roll_.startY = io.MousePos.y; roll_.start = pose.footRoll[hot];
            eatClick_ = true;
        }
    }
    if (roll_.on) {
        float v = roll_.start + (roll_.startY - io.MousePos.y) * 0.4f;
        if (io.KeyCtrl) v = std::round(v / 5) * 5;
        pose.footRoll[roll_.foot] = std::max(-60.0f, std::min(90.0f, v));
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
            pose.footRoll[roll_.foot] = roll_.start; roll_.on = false;
        } else if (!io.MouseDown[0]) roll_.on = false;
        wantGizmo_ = true;
        char rb[96];
        sprintf_s(rb, "roll %s %.0f deg   up: heel   down: toes   Ctrl snap 5   Esc cancel", roll_.foot ? "R" : "L", pose.footRoll[roll_.foot]);
        ImDrawList* fl = ImGui::GetForegroundDrawList();
        const ImVec2 sz = ImGui::CalcTextSize(rb);
        const ImVec2 rp(io.DisplaySize.x - sz.x - 26, io.DisplaySize.y * 0.6f);
        fl->AddRectFilled(ImVec2(rp.x - 10, rp.y - 6), ImVec2(rp.x + sz.x + 10, rp.y + sz.y + 6), IM_COL32(0, 0, 0, 200), 4);
        fl->AddText(rp, IM_COL32(255, 255, 255, 255), rb);
    }
    for (int f = 0; f < 2; ++f) {
        if (!ok[f]) continue;
        const bool lit = f == hot;
        const float th = lit ? 3.0f : 2.0f;
        dl->AddPolyline(arc[f], 17, IM_COL32(0, 0, 0, 130), 0, th + 2);
        dl->AddPolyline(arc[f], 17, lit ? IM_COL32(255, 245, 150, 255) : yellow, 0, th);
        // an arrow head at each end (the roll goes both ways)
        for (int e = 0; e < 2; ++e) {
            const ImVec2 tip = arc[f][e ? 16 : 0], prev = arc[f][e ? 14 : 2];
            const float dx = tip.x - prev.x, dy = tip.y - prev.y, l = std::sqrt(dx * dx + dy * dy);
            if (l < 1) continue;
            const float ux = dx / l * 7, uy = dy / l * 7;
            dl->AddTriangleFilled(ImVec2(tip.x + ux, tip.y + uy), ImVec2(tip.x - uy * 0.6f, tip.y + ux * 0.6f),
                                  ImVec2(tip.x + uy * 0.6f, tip.y - ux * 0.6f), lit ? IM_COL32(255, 245, 150, 255) : yellow);
        }
        if (lit && !roll_.on) {
            char t[48]; sprintf_s(t, "Foot roll %s  %.0f", f ? "R" : "L", pose.footRoll[f]);
            dl->AddText(ImVec2(arc[f][8].x + 10, arc[f][8].y - 8), IM_COL32(255, 255, 255, 255), t);
        }
    }
}

// a camera's video into a rect (its frame, or its preview): Fit (bars), Crop (fill) or Stretch, at its opacity
void DrawCamVideo(ImDrawList* dl, ImVec2 a, ImVec2 b, const CamVideo& v, const PanelData::CamVideoInfo& info) {
    if (!info.tex || info.w <= 0 || info.h <= 0 || v.opacity <= 0) return;
    const float rw = b.x - a.x, rh = b.y - a.y, va = float(info.w) / float(info.h), ra = rw / std::max(1.0f, rh);
    ImVec2 p0 = a, p1 = b, uv0(0, 0), uv1(1, 1);
    if (v.fit == 1) {  // fit: the whole picture, bars where the aspects differ
        if (va > ra) { const float hh = rw / va; p0.y = a.y + (rh - hh) * 0.5f; p1.y = p0.y + hh; }
        else { const float ww = rh * va; p0.x = a.x + (rw - ww) * 0.5f; p1.x = p0.x + ww; }
    } else if (v.fit == 2) {  // crop: fill the frame, cut the rest
        if (va > ra) { const float u = ra / va; uv0.x = (1 - u) * 0.5f; uv1.x = 1 - uv0.x; }
        else { const float t = va / ra; uv0.y = (1 - t) * 0.5f; uv1.y = 1 - uv0.y; }
    }
    const int al = int(std::min(1.0f, std::max(0.0f, v.opacity)) * 255);
    dl->AddImage(ImTextureRef(ImTextureID(reinterpret_cast<uintptr_t>(info.tex))), p0, p1, uv0, uv1, IM_COL32(255, 255, 255, al));
}

// Blender's toolbar (left of the viewport): the gizmo's mode for the selection; G / R / S pick it too
void Ui::Toolbar() {
    ImGuiIO& io = ImGui::GetIO();
    const float h = ImGui::GetFrameHeight();
    PanelPos("##tools", ImVec2(16, io.DisplaySize.y * 0.42f), ImVec2(0, 0.5f));
    ImGui::Begin("##tools", nullptr, kPanelFlags | ImGuiWindowFlags_AlwaysAutoResize);
    static const char* names[3] = {"Move", "Rotate", "Scale"};
    static const char* tips[3] = {"G: move the selection", "R: turn the selection", "S: size (her; several selected: their places)"};
    for (int i = 0; i < 3; ++i) {
        // FK bones only turn (S on a finger master curls): the bar shows Rotate for them
        const int shown = selKind_ == SelBone ? (curl_.on ? 2 : 1) : tool_;
        if (MenuButton(names[i], shown == i, h * 3.6f)) { tool_ = i; gizmoMode_ = i; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tips[i]);
    }
    ImGui::Separator();
    PivotMenu();
    ImGui::End();
}

// the pinned camera's live picture in its own movable panel (with its video), whatever is selected
void Ui::PinnedPreview(const PanelData& data) {
    if (!data.cams || pinCam < 0 || pinCam >= int(data.cams->size())) { pinCam = -1; return; }
    if (pinCam == data.lookCam || !data.camPreview) return;  // looking through it: the view is the shot
    ImGuiIO& io = ImGui::GetIO();
    const float h = ImGui::GetFrameHeight(), w = h * 16;
    const int pin = pinCam;  // Unpin below sets pinCam to -1 (Vasya's crash: it was an index after that)
    const RenderCam& cm = (*data.cams)[pin];
    PanelPos("##campin", ImVec2(io.DisplaySize.x * 0.5f, 16), ImVec2(0.5f, 0));
    PanelLimits("##campin", w, 0, w, FLT_MAX);
    ImGui::Begin("##campin", nullptr, kPanelFlags);
    PanelEdges("##campin", false);  // (its height follows the picture)
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "%s", cm.name.c_str());
    ImGui::SameLine(ImGui::GetContentRegionMax().x - h * 3.2f);
    if (ImGui::Button("Unpin", ImVec2(h * 3.2f, 0))) pinCam = -1;
    const float pw = ImGui::GetContentRegionAvail().x;
    float aspect = 9.0f / 16;
    D3DSURFACE_DESC td;
    if (SUCCEEDED(static_cast<IDirect3DTexture9*>(data.camPreview)->GetLevelDesc(0, &td)) && td.Width) aspect = float(td.Height) / float(td.Width);
    ImGui::Image(ImTextureRef(ImTextureID(reinterpret_cast<uintptr_t>(data.camPreview))), ImVec2(pw, pw * aspect));
    if (cm.video.on && pin < int(data.camVideo.size()))
        DrawCamVideo(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), cm.video, data.camVideo[pin]);
    ImGui::End();
}

int Ui::VideoCam(const PanelData& data) const {
    if (!data.cams) return -1;
    auto has = [&](int i) { return i >= 0 && i < int(data.cams->size()) && !(*data.cams)[i].video.file.empty(); };
    if (has(data.lookCam)) return data.lookCam;
    const int sel = selKind_ == SelPoint && selPoint_ >= kCamPoint && selPoint_ < kCamPoint + int(data.cams->size()) ? selPoint_ - kCamPoint : -1;
    return has(sel) ? sel : -1;
}

// Blender's camera view: the frame (the render's picture) inside a wider view, the passepartout darkening the rest,
// the frame's border and the camera's name; the camera's video over the frame (Front). Not while rendering.
void Ui::CameraFrame(const PanelData& data) {
    if (!data.cams || data.lookCam < 0 || data.lookCam >= int(data.cams->size()) || data.rendering || data.shooting || !data.haveView) return;
    const RenderCam& cm = (*data.cams)[data.lookCam];
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float X = data.port[0], Y = data.port[1], W = data.port[2], H = data.port[3];
    const float s = std::min(1.0f, std::max(0.2f, frameSize));
    const ImVec2 a(X + W * (1 - s) * 0.5f, Y + H * (1 - s) * 0.5f), b(a.x + W * s, a.y + H * s);
    if (data.lookCam < int(data.camVideo.size()) && cm.video.on) DrawCamVideo(dl, a, b, cm.video, data.camVideo[data.lookCam]);
    if (s < 1) {
        const int al = int(std::min(1.0f, std::max(0.0f, cm.passepartout)) * 255);
        if (al > 0) {
            const ImU32 c = IM_COL32(0, 0, 0, al);
            dl->AddRectFilled(ImVec2(X, Y), ImVec2(X + W, a.y), c);
            dl->AddRectFilled(ImVec2(X, b.y), ImVec2(X + W, Y + H), c);
            dl->AddRectFilled(ImVec2(X, a.y), ImVec2(a.x, b.y), c);
            dl->AddRectFilled(ImVec2(b.x, a.y), ImVec2(X + W, b.y), c);
        }
        dl->AddRect(a, b, IM_COL32(0, 0, 0, 160), 0.0f, 0, 3.0f);
        dl->AddRect(a, b, IM_COL32(255, 255, 255, 150), 0.0f, 0, 1.0f);
        dl->AddText(ImVec2(a.x, a.y - ImGui::GetTextLineHeight() - 2), IM_COL32(255, 255, 255, 200), cm.name.c_str());
    }
}

// The picture just saved: a small box in the bottom-right corner for 4 s (fading the last second), over everything
void Ui::ShotToast(const PanelData& data) {
    if (data.shotToast.empty() || data.shotToastAge > 4) return;
    const float al = std::min(1.0f, 4 - data.shotToastAge);
    const size_t cut = data.shotToast.find_last_of('\\');
    const std::string file = cut == std::string::npos ? data.shotToast : data.shotToast.substr(cut + 1);
    const std::string dir = cut == std::string::npos ? "" : data.shotToast.substr(0, cut);
    char l1[300]; sprintf_s(l1, "Picture saved: %s", file.c_str());
    char l2[300]; sprintf_s(l2, "in %s", dir.c_str());
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 t1 = ImGui::CalcTextSize(l1), t2 = ImGui::CalcTextSize(l2);
    const float pad = 8, w = std::max(t1.x, t2.x) + pad * 2, hh = t1.y + t2.y + pad * 2 + 2;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    const ImVec2 a(ds.x - w - 16, ds.y - hh - 16), b(ds.x - 16, ds.y - 16);
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, int(190 * al)), 3.0f);
    dl->AddRect(a, b, (kLime & 0x00FFFFFF) | (ImU32(int(220 * al)) << 24), 3.0f, 0, 1.5f);
    dl->AddText(ImVec2(a.x + pad, a.y + pad), IM_COL32(255, 255, 255, int(255 * al)), l1);
    dl->AddText(ImVec2(a.x + pad, a.y + pad + t1.y + 2), IM_COL32(200, 200, 200, int(255 * al)), l2);
}

// Render cameras (M4): each drawn as a frustum (Blender's camera: a pyramid from the eye, a triangle on top for up),
// picked on its lines; the selected one gets a panel (FOV, roll, Look through, Delete). Numpad 0 looks through the
// selected camera / back (Blender). The one looked through is not drawn.
void Ui::RenderCams(const PanelData& data, PanelActions& act) {
    cams_ = data.cams;
    if (!cams_ || !data.haveView) return;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    int hot = -1; float best = 7;
    for (int i = 0; i < int(cams_->size()); ++i) {
        if (i == data.lookCam) continue;
        const RenderCam& cm = (*cams_)[i];
        const float* f = cm.rot; const float* l = cm.rot + 3; const float* u = cm.rot + 6;
        const float d = 0.45f, w = d * std::tan(cm.fov * 0.5f * 0.0174533f), hh = w * 9 / 16;
        float pts[6][3];
        for (int k = 0; k < 3; ++k) {
            pts[0][k] = cm.eye[k];
            pts[1][k] = cm.eye[k] + f[k] * d + l[k] * w + u[k] * hh;
            pts[2][k] = cm.eye[k] + f[k] * d - l[k] * w + u[k] * hh;
            pts[3][k] = cm.eye[k] + f[k] * d - l[k] * w - u[k] * hh;
            pts[4][k] = cm.eye[k] + f[k] * d + l[k] * w - u[k] * hh;
            pts[5][k] = cm.eye[k] + f[k] * d + u[k] * hh * 1.8f;  // the up triangle's tip
        }
        ImVec2 s[6]; bool ok = true;
        for (int k = 0; k < 6 && ok; ++k) ok = Project(data.vp, data.port, pts[k], s[k]);
        if (!ok) continue;
        static const int seg[11][2] = {{0, 1}, {0, 2}, {0, 3}, {0, 4}, {1, 2}, {2, 3}, {3, 4}, {4, 1}, {1, 5}, {5, 2}, {1, 2}};
        const bool sel = IsSelectedPoint(kCamPoint + i);
        if (!io.WantCaptureMouse)
            for (const auto& sg : seg) { const float dd = SegDist(io.MousePos, s[sg[0]], s[sg[1]]); if (dd < best) { best = dd; hot = i; } }
        const ImU32 col = sel ? (selPoint_ == kCamPoint + i ? kLime : kLimeDim) : IM_COL32(20, 20, 20, 255);
        for (const auto& sg : seg) {
            dl->AddLine(s[sg[0]], s[sg[1]], IM_COL32(255, 255, 255, 120), sel ? 4.0f : 3.0f);
            dl->AddLine(s[sg[0]], s[sg[1]], col, sel ? 2.2f : 1.4f);
        }
        dl->AddTriangleFilled(s[1], s[2], s[5], sel ? IM_COL32(150, 240, 110, 120) : IM_COL32(20, 20, 20, 110));
        dl->AddText(ImVec2(s[5].x + 6, s[5].y - 8), IM_COL32(255, 255, 255, 220), cm.name.c_str());
    }
    if (hot >= 0 && ImGui::IsMouseClicked(0) && !eatClick_ && !grab_.on && !move_.on && !drag_.on && pointDrag_ < 0 && !roll_.on) {
        SelectPoint(kCamPoint + hot); eatClick_ = true;
    }
    RenderCam* cam = SelectedCam();
    // Numpad 0 / V: through a camera and back; with none selected the one used last, else the first (Vasya session 41).
    // O: that camera's video overlay on / off
    const int hc = HotCam(data);
    if (!io.WantTextInput && !io.KeyCtrl && !io.KeyAlt && hc >= 0) {
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad0, false) || ImGui::IsKeyPressed(ImGuiKey_V, false)) act.lookCam = data.lookCam >= 0 ? -1 : hc;
        CamVideo& v = (*cams_)[hc].video;
        if (ImGui::IsKeyPressed(ImGuiKey_O, false) && !v.file.empty()) v.on = !v.on;
    }
    if (!cam) { lastCamSel_ = -1; return; }
    lastCamSel_ = selPoint_;  // its panel shows in the inspector on the right
}
// the selected render camera's panel (in the Manipulate area, the left column)
void Ui::CamPanel(const PanelData& data, PanelActions& act) {
    RenderCam* cam = SelectedCam();
    if (!cam) return;
    const int idx = selPoint_ - kCamPoint;
    const float h = ImGui::GetFrameHeight();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Camera");
    if (MenuButton("Pin preview", pinCam == idx, h * 7)) pinCam = pinCam == idx ? -1 : idx;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("keep this camera's picture in its own panel while you select and pose other things");
    if (data.camPreview && data.lookCam != idx && (pinCam < 0 || pinCam == data.lookCam)) {  // a pinned one owns the preview  // its live picture (the world without cars / Umas / sky yet)
        const float pw = ImGui::GetContentRegionAvail().x;
        float aspect = 9.0f / 16;  // the picture's own (the screen's)
        D3DSURFACE_DESC td;
        if (SUCCEEDED(static_cast<IDirect3DTexture9*>(data.camPreview)->GetLevelDesc(0, &td)) && td.Width) aspect = float(td.Height) / float(td.Width);
        ImGui::Image(ImTextureRef(ImTextureID(reinterpret_cast<uintptr_t>(data.camPreview))), ImVec2(pw, pw * aspect));
        if (cam->video.on && idx < int(data.camVideo.size()))
            DrawCamVideo(ImGui::GetWindowDrawList(), ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), cam->video, data.camVideo[idx]);
    }
    char nm[64]; strncpy_s(nm, cam->name.c_str(), _TRUNCATE);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##camname", nm, sizeof nm)) cam->name = nm;
    static const float def55 = 55, zero = 0;
    ObjTint tint(animMode_, cam, sizeof *cam, ObjState(cam->keys, PackCam(*cam), data.timeline));
    Ug2Slider("FOV", &cam->fov, 10, 120, "%.0f deg", 1, &def55);
    float roll = CamRoll(*cam);
    const float before = roll;
    Ug2Slider("Roll", &roll, -90, 90, "%.0f deg", 1, &zero);
    if (roll != before) { float y, p; CamYawPitch(*cam, y, p); CamSet(*cam, y, p, roll); }
    const bool looking = data.lookCam == idx;
    if (MenuButton("Look through", looking, h * 8)) act.lookCam = looking ? -1 : idx;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Numpad 0 or V, also with no camera selected; moving the view moves this camera (Blender's camera to view)");
    ImGui::SameLine();
    if (ImGui::Button("Delete", ImVec2(h * 6, 0))) { act.deleteCam = idx; ClearSelection(); }
    if (ImGui::Button("Take picture", ImVec2(h * 8, 0))) act.camShot = idx;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("a PNG of what this camera sees (its own FOV, no passepartout) into <game>\\Screenshots");
    ImGui::TextDisabled("G moves, R turns, V looks through, O overlay");
    if (looking) {  // Blender's camera view: the frame inside the view, the passepartout round it
        static const float defFrame = 0.8f, defPp = 0.5f;
        Ug2Slider("Frame size", &frameSize, 0.4f, 1, "%.2f", 0.01f, &defFrame);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the shot's share of the screen while looking through (1 = whole screen); renders use the camera alone");
        Ug2Slider("Passepartout", &cam->passepartout, 0, 1, "%.2f", 0.05f, &defPp);
    }
#ifdef NFSUMA_SHOWCASE
    {   // Orbit (session 41, the beat-swap shot): circles the active Uma on the timeline, evenly
        ImGui::Separator();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Orbit");
        const bool umaOk = data.haveRoot && data.activeUma >= 0 && data.activeUma < int(data.sceneUmas.size()) && !data.sceneUmas[data.activeUma].absent;
        const float t = data.timeline ? data.timeline->time : 0;
        // the camera as it is now becomes the orbit, round the active Uma; its time-0 place is the present one
        // turned back by speed x playhead, so the camera does not jump
        auto start = [&](bool newPivot) {
            if (newPivot) memcpy(cam->orbitPivot, data.rootPos, sizeof cam->orbitPivot);
            const float ang = -cam->orbitSpeed * t * 0.0174533f, ca = std::cos(ang), sa = std::sin(ang);
            auto turn = [&](const float* in, float* out) { out[0] = in[0] * ca - in[1] * sa; out[1] = in[0] * sa + in[1] * ca; out[2] = in[2]; };
            const float d[3] = {cam->eye[0] - cam->orbitPivot[0], cam->eye[1] - cam->orbitPivot[1], cam->eye[2] - cam->orbitPivot[2]};
            float r[3];
            turn(d, r);
            for (int k = 0; k < 3; ++k) cam->orbitEye[k] = cam->orbitPivot[k] + r[k];
            for (int row = 0; row < 3; ++row) turn(cam->rot + row * 3, cam->orbitRot + row * 3);
        };
        if (MenuButton("Orbit", cam->orbit, h * 5, cam->orbit || umaOk)) {
            if (!cam->orbit) start(true);
            cam->orbit = !cam->orbit;
            act.keysEdited = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(umaOk || cam->orbit ? "on the timeline (Animation mode) the camera circles the active Uma from where it is, at this speed; its keys keep only the FOV"
                                                   : "pick an Uma first: the camera circles her");
        ImGui::SameLine();
        ImGui::BeginDisabled(!cam->orbit || !umaOk);
        if (ImGui::Button("Start here", ImVec2(h * 6, 0))) { start(true); act.keysEdited = true; }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("the orbit starts again from where the camera is now (move it with G / R first), round the active Uma");
        static const float def20 = 20;
        const float sp = cam->orbitSpeed;
        Ug2Slider("Speed", &cam->orbitSpeed, -120, 120, "%.0f deg/s", 1, &def20);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("degrees per second; + counter-clockwise seen from above, - clockwise");
        if (cam->orbitSpeed != sp) {  // the shot at the playhead stays where it is (same pivot, new time-0 place)
            if (cam->orbit) start(false);
            act.keysEdited = true;
        }
    }
#endif  // NFSUMA_SHOWCASE
    VideoPanel(data, act, *cam, idx);
}

// the camera's video overlay (Blender's Background Images, a movie): file, opacity, fit, timing, and finding its start
void Ui::VideoPanel(const PanelData& data, PanelActions& act, RenderCam& cam, int idx) {
    const float h = ImGui::GetFrameHeight();
    CamVideo& v = cam.video;
    const PanelData::CamVideoInfo* info = idx < int(data.camVideo.size()) ? &data.camVideo[idx] : nullptr;
    ImGui::Separator();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Video overlay");
    {   // copy one camera's overlay (file, opacity, fit, timing, sound) onto another
        static CamVideo clip; static bool have = false;
        ImGui::SameLine(ImGui::GetContentRegionMax().x - h * 6.6f);
        if (ImGui::Button("Copy##vid", ImVec2(h * 3.2f, 0)) && !v.file.empty()) { clip = v; have = true; }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("copy this camera's video overlay");
        ImGui::SameLine();
        ImGui::BeginDisabled(!have);
        if (ImGui::Button("Paste##vid", ImVec2(h * 3.2f, 0))) v = clip;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("its video overlay onto this camera");
    }
    const std::string label = (v.file.empty() ? std::string("(no video)") : v.file) + "##camvideo";
    if (ImGui::Button(label.c_str(), ImVec2(-1, 0))) ImGui::OpenPopup("##videofiles");
    if (ImGui::BeginPopup("##videofiles")) {
        ImGui::TextDisabled("files in <game>\\UmaStudio\\video (mp4 mov wmv avi mkv)");
        if (ImGui::Selectable("Add new video...")) act.addVideo = idx;
        ImGui::Separator();
        if (ImGui::Selectable("(none)", v.file.empty())) { v.file.clear(); cueCam = -1; }
        for (const std::string& f : data.videoFiles)
            if (ImGui::Selectable(f.c_str(), f == v.file)) { v.file = f; v.on = true; }
        if (data.videoFiles.empty()) ImGui::TextDisabled("(no files there yet)");
        ImGui::EndPopup();
    }
    if (v.file.empty()) { if (cueCam == idx) cueCam = -1; return; }
    if (info && !info->status.empty()) ImGui::TextColored(ImVec4(1, 0.67f, 0.35f, 1), "%s", info->status.c_str());
    else if (info && info->length > 0) ImGui::TextDisabled("%dx%d  %.3g fps  %.1f s", info->w, info->h, info->fps, info->length);
    ImGui::Checkbox("Show", &v.on);
    ImGui::SameLine();
    ImGui::Checkbox("Sound", &v.sound);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("play the video's own sound with the timeline (By time only)");
    if (v.sound) { static const float one = 1; Ug2Slider("Volume", &v.volume, 0, 1, "%.2f", 0.05f, &one); }
    static const float defOp = 0.5f;
    Ug2Slider("Opacity", &v.opacity, 0, 1, "%.2f", 0.05f, &defOp);
    static const char* fits[3] = {"Stretch", "Fit", "Crop"};
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        if (MenuButton(fits[i], v.fit == i, h * 3.2f)) v.fit = i;
    }
    // timing (Vasya): by time = its own speed; by frame = Blender's one video frame per timeline frame
    if (MenuButton("By time", !v.byFrame, h * 4.8f)) v.byFrame = false;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("plays at its own speed (a 30 fps video stays real-time under a 60 fps timeline)");
    ImGui::SameLine();
    if (MenuButton("By frame", v.byFrame, h * 4.8f)) v.byFrame = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("one video frame per timeline frame (Blender's way)");
    const Timeline* tl = data.timeline;
    if (!tl) return;
    int sf = tl->Frame(v.start);
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("starts at frame"); ImGui::SameLine();
    ImGui::SetNextItemWidth(h * 3);
    if (ImGui::InputInt("##vstart", &sf, 0, 0) || ImGui::IsItemDeactivatedAfterEdit()) v.start = float(sf) / tl->fps;
    ImGui::SameLine();
    if (ImGui::Button("At playhead", ImVec2(-1, 0))) v.start = tl->time;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the video's beginning at the playhead; or drag its strip in the timeline");
    // "video at the playhead" (Vasya: the old cue slider froze playback until Match): dragging it moves the start so
    // that moment sits on the playhead's frame, the same as dragging the strip; < > step one video frame
    const float len = info ? info->length : 0, vfps = info && info->fps > 0 ? info->fps : 30;
    if (len > 0) {
        cueCam = -1;
        float vt = std::max(0.0f, std::min(len, CamVideoTime(v, tl->time, tl->fps, vfps)));
        char fmt[48]; sprintf_s(fmt, "at playhead: %%.2f s (frame %d)", int(vt * vfps + 0.5f));
        if (ImGui::Button("<", ImVec2(h * 1.4f, 0))) { vt = std::max(0.0f, vt - 1 / vfps); v.start = CamVideoMatch(v, vt, tl->time, tl->fps, vfps); }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - h * 1.4f - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::SliderFloat("##vcue", &vt, 0, len, fmt)) v.start = CamVideoMatch(v, vt, tl->time, tl->fps, vfps);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the video moment on the playhead's frame: drag to slide the video (its start follows)");
        ImGui::SameLine();
        if (ImGui::Button(">", ImVec2(h * 1.4f, 0))) { vt = std::min(len, vt + 1 / vfps); v.start = CamVideoMatch(v, vt, tl->time, tl->fps, vfps); }
    }
}

// Studio lights (M5): a sun (circle) at its place and an arrow the way it shines, yellow (Blender's light colour);
// picked on either. A newly picked light opens its panel.
void Ui::LightIcons(const PanelData& data) {
    lights_ = data.lights;
    if (!lights_ || !data.haveView) return;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    int hot = -1; float best = 8;
    for (int i = 0; i < int(lights_->size()); ++i) {
        const StudioLight& li = (*lights_)[i];
        float tip[3];
        for (int k = 0; k < 3; ++k) tip[k] = li.pos[k] + li.rot[k] * 0.8f;
        ImVec2 a, b;
        if (!Project(data.vp, data.port, li.pos, a) || !Project(data.vp, data.port, tip, b)) continue;
        const bool sel = IsSelectedPoint(kLightPoint + i);
        if (!io.WantCaptureMouse) {
            const float dc = std::sqrt((io.MousePos.x - a.x) * (io.MousePos.x - a.x) + (io.MousePos.y - a.y) * (io.MousePos.y - a.y));
            const float d = std::min(std::max(dc - 9, 0.0f), SegDist(io.MousePos, a, b));
            if (d < best) { best = d; hot = i; }
        }
        const ImU32 col = sel ? (selPoint_ == kLightPoint + i ? kLime : kLimeDim) : li.kind ? IM_COL32(120, 200, 255, 255) : IM_COL32(255, 210, 60, 255);
        dl->AddCircle(a, 9, IM_COL32(0, 0, 0, 150), 0, 4);
        dl->AddCircle(a, 9, col, 0, 2);
        for (int r = 0; r < 8; ++r) {  // the sun's rays
            const float an = 6.2831853f * r / 8, cx = std::cos(an), sy = std::sin(an);
            dl->AddLine(ImVec2(a.x + cx * 12, a.y + sy * 12), ImVec2(a.x + cx * 16, a.y + sy * 16), col, 2);
        }
        dl->AddLine(a, b, IM_COL32(0, 0, 0, 150), 4);
        dl->AddLine(a, b, col, 2);
        dl->AddCircleFilled(b, 4, col);
        dl->AddText(ImVec2(a.x + 18, a.y - 20), IM_COL32(255, 255, 255, 220), li.name.c_str());
    }
    if (hot >= 0 && ImGui::IsMouseClicked(0) && !eatClick_ && !grab_.on && !move_.on && !drag_.on && pointDrag_ < 0 && !roll_.on) {
        SelectPoint(kLightPoint + hot); eatClick_ = true;
    }
    if (!SelectedLight()) { lastLightSel_ = -1; return; }
    lastLightSel_ = selPoint_;
}
// The studio car (session 33): a wire box round it (a click inside picks the car; selected: the game's own outline) and
// the rig, after Rigacar / Launch Control (docs/navyki or the session 33 log): controllers are points the move gizmo
// moves like IK targets (G, axis locks, Local = the car's axes):
//  11..14 a square at each wheel's centre: forward / sideways = slide that wheel (Vasya: free wheel moves), up = its height
//  15 the steer diamond ahead of the nose: only its sideways move counts (Rigacar: X slide only), it stays on its line
//  16 the body circle over the roof: forward / sideways = pitch / roll, up = lift; the wheels stay on the ground
// and the ring on each wheel, dragged along: roll (an offset on top of the automatic roll from the distance travelled).
namespace {
constexpr float kCarSteerD = 1.6f, kCarBodyH = 1.7f, kCarBodyDegPerM = 25.0f;
}
// the mouse inside a car's box (the same box CarIcons draws for the active car): picking any car by its body
static bool CarBoxHit(const PanelData& data, const StudioCar& c, ImVec2 m) {
    float bp[3], br[9], bs[4];
    CarBodyPose(c, bp, br, bs);
    float xMin = 1e9f, xMax = -1e9f, yMax = 0.5f, rMax = 0.3f;
    for (int w = 0; w < 4; ++w) {
        xMin = std::min(xMin, c.wheel[w][0]); xMax = std::max(xMax, c.wheel[w][0]);
        yMax = std::max(yMax, std::fabs(c.wheel[w][1])); rMax = std::max(rMax, c.wheel[w][3]);
    }
    if (xMin > xMax) { xMin = -1.3f; xMax = 1.3f; }
    const float bx0 = xMin - rMax * 1.6f, bx1 = xMax + rMax * 1.6f, by = yMax + 0.15f, bz = 1.35f;
    const float cx[8] = {bx1, bx1, bx0, bx0, bx1, bx1, bx0, bx0}, cy[8] = {by, -by, -by, by, by, -by, -by, by};
    ImVec2 b[8];
    for (int i = 0; i < 8; ++i) {
        const float z = i < 4 ? 0.03f : bz;
        float p[3];
        for (int k = 0; k < 3; ++k) p[k] = bp[k] + br[k] * cx[i] + br[3 + k] * cy[i] + br[6 + k] * z;
        if (!Project(data.vp, data.port, p, b[i])) return false;
    }
    auto inQuad = [&](ImVec2 q0, ImVec2 q1, ImVec2 q2, ImVec2 q3) {
        const ImVec2 q[4] = {q0, q1, q2, q3};
        auto side = [](ImVec2 a, ImVec2 bb, ImVec2 p) { return (bb.x - a.x) * (p.y - a.y) - (bb.y - a.y) * (p.x - a.x); };
        int pos = 0, neg = 0;
        for (int i = 0; i < 4; ++i) (side(q[i], q[(i + 1) % 4], m) >= 0 ? pos : neg)++;
        return !pos || !neg;
    };
    return inQuad(b[0], b[1], b[2], b[3]) || inQuad(b[4], b[5], b[6], b[7]) || inQuad(b[0], b[1], b[5], b[4]) ||
           inQuad(b[1], b[2], b[6], b[5]) || inQuad(b[2], b[3], b[7], b[6]) || inQuad(b[3], b[0], b[4], b[7]);
}
void Ui::CarIcons(const PanelData& data) {
    UseCars(data);
    {   // the other cars: a click on the body makes that car the active one
        ImDrawList* dl0 = ImGui::GetBackgroundDrawList();
        const bool free0 = !eatClick_ && !grab_.on && !move_.on && !drag_.on && pointDrag_ < 0 && !roll_.on && !ImGui::GetIO().WantCaptureMouse;
        for (int ci = 0; ci < int(data.cars.size()) && data.haveView; ++ci) {
            StudioCar* oc = data.cars[ci];
            if (ci == activeCar_ || !oc || !oc->present) continue;
            float gp[3] = {oc->pos[0] + oc->rot[6] * 0.6f, oc->pos[1] + oc->rot[7] * 0.6f, oc->pos[2] + oc->rot[8] * 0.6f};
            ImVec2 sp;
            if (!Project(data.vp, data.port, gp, sp)) continue;
            const ImVec2 mp = ImGui::GetIO().MousePos;
            const bool hov = false;  // (no dot: Vasya, the box picks it)
            // a click on the dot or anywhere on its body (Vasya: only the dot picked it); the active car's own
            // controllers and box are tried first (below), so its handles win where boxes overlap
            if ((hov || CarBoxHit(data, *oc, mp)) && free0 && ImGui::IsMouseClicked(0) &&
                !(car_ && car_->present && car_->ctlOk && CarBoxHit(data, *car_, mp))) { PickCar(data, ci); return; }
        }
    }
    if (!car_ || !car_->present || !data.haveView) { wheelDrag_.on = false; if (car_) car_->ctlOk = false; return; }
    StudioCar& c = *car_;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    float bp[3], br[9], bs[4];
    auto frame = [&]() { CarBodyPose(c, bp, br, bs); };
    frame();
    const float* f = br; const float* l = br + 3; const float* u = br + 6;
    auto world = [&](float x, float y, float z, float out[3]) {  // car space (body frame, origin = the ground point)
        for (int k = 0; k < 3; ++k) out[k] = bp[k] + f[k] * x + l[k] * y + u[k] * z;
    };
    auto proj = [&](float x, float y, float z, ImVec2& out) { float p[3]; world(x, y, z, p); return Project(data.vp, data.port, p, out); };
    float xMin = 1e9f, xMax = -1e9f, yMax = 0.5f, rMax = 0.3f;
    for (int w = 0; w < 4; ++w) {
        xMin = std::min(xMin, c.wheel[w][0]); xMax = std::max(xMax, c.wheel[w][0]);
        yMax = std::max(yMax, std::fabs(c.wheel[w][1])); rMax = std::max(rMax, c.wheel[w][3]);
    }
    if (xMin > xMax) { xMin = -1.3f; xMax = 1.3f; }
    const float xFront = 0.5f * (c.wheel[0][0] + c.wheel[1][0]);
    auto wheelZ = [&](int w) { return c.ground + c.wheel[w][2] + bs[w]; };
    // ---- the gizmo's moves of the controllers -> the car's values (deltas along the body's axes)
    if (c.ctlOk) {
        auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        for (int i = 0; i < 6; ++i) {
            float d[3]; bool moved = false;
            for (int k = 0; k < 3; ++k) { d[k] = c.ctl[i][k] - c.ctlSet[i][k]; moved |= std::fabs(d[k]) > 1e-6f; }
            if (!moved) continue;
            if (i < 4) {
                c.susp[i] += dot(d, u);  // height only (Rigacar's damper: Z only; Vasya: lock it like that)
                c.susp[i] = std::max(-0.5f, std::min(0.5f, c.susp[i]));
            } else if (i == 4) {
                float a[3]; world(xFront, 0, 0.05f, a);
                float v[3]; for (int k = 0; k < 3; ++k) v[k] = c.ctl[4][k] - a[k];
                c.steer = std::max(-45.0f, std::min(45.0f, std::atan2(dot(v, l), std::max(0.2f, dot(v, f))) * 57.29578f));
            } else {
                const float* cf = c.rot; const float* cl = c.rot + 3; const float* cu = c.rot + 6;
                c.body[0] = std::max(-20.0f, std::min(20.0f, c.body[0] - dot(d, cf) * kCarBodyDegPerM));  // forward: nose down
                c.body[1] = std::max(-20.0f, std::min(20.0f, c.body[1] - dot(d, cl) * kCarBodyDegPerM));  // left: left side down
                c.body[2] = std::max(-0.5f, std::min(0.5f, c.body[2] + dot(d, cu)));
            }
        }
        frame();
    }
    // ---- the controllers' places from the values
    for (int w = 0; w < 4; ++w) world(c.wheel[w][0] + c.slide[w][0], c.wheel[w][1] + c.slide[w][1], wheelZ(w), c.ctl[w]);
    {
        const float st = c.steer * 0.0174533f;
        world(xFront + kCarSteerD * std::cos(st), kCarSteerD * std::sin(st), 0.05f, c.ctl[4]);
    }
    world(0.5f * (xMin + xMax), 0, c.ground + kCarBodyH, c.ctl[5]);
    memcpy(c.ctlSet, c.ctl, sizeof c.ctl);
    c.ctlOk = true;
    // ---- the box
    const bool sel = IsSelectedPoint(kCarPoint);
    bool rigShown = sel;
    for (int i = 0; i < 6; ++i) rigShown |= IsSelectedPoint(kCarPoint + 1 + i);
    const float bx0 = xMin - rMax * 1.6f, bx1 = xMax + rMax * 1.6f, by = yMax + 0.15f, bz = 1.35f;
    const float cx[8] = {bx1, bx1, bx0, bx0, bx1, bx1, bx0, bx0}, cy[8] = {by, -by, -by, by, by, -by, -by, by};
    ImVec2 b[8]; bool okb = true;
    for (int i = 0; i < 8; ++i) okb &= proj(cx[i], cy[i], i < 4 ? 0.03f : bz, b[i]);
    if (okb && !sel) {  // (selected: the game's outline round the car itself)
        static const int e[12][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};
        for (auto& ed : e) dl->AddLine(b[ed[0]], b[ed[1]], IM_COL32(255, 160, 60, rigShown ? 110 : 70), 1.0f);
    }
    // ---- the rig
    int hot = -1; float best = 9;
    ImVec2 ring[4][24]; bool okw[4] = {};
    ImVec2 sc[6]; bool oks[6] = {};
    ImVec2 steerBase; bool okSB = false;
    if (rigShown) {
        for (int i = 0; i < 6; ++i) oks[i] = Project(data.vp, data.port, c.ctl[i], sc[i]);
        okSB = proj(xFront, 0, 0.05f, steerBase);
        const float rollDeg = c.spin + (c.autoRoll ? c.rolled : 0);
        for (int w = 0; w < 4; ++w) {
            const float r = std::max(0.1f, c.wheel[w][3]);
            const float st = w < 2 ? c.steer * 0.0174533f : 0, cs = std::cos(st), sn = std::sin(st);
            okw[w] = true;
            for (int k = 0; k < 24; ++k) {
                const float a = 6.2831853f * k / 24 - rollDeg * 0.0174533f;  // forward roll: the top goes forward
                const float dx = std::cos(a) * r, dz = std::sin(a) * r;
                okw[w] &= proj(c.wheel[w][0] + c.slide[w][0] + dx * cs, c.wheel[w][1] + c.slide[w][1] + dx * sn, wheelZ(w) + dz, ring[w][k]);
            }
        }
        if (!io.WantCaptureMouse && !wheelDrag_.on) {
            auto dist = [&](ImVec2 p) { return std::sqrt((io.MousePos.x - p.x) * (io.MousePos.x - p.x) + (io.MousePos.y - p.y) * (io.MousePos.y - p.y)); };
            for (int i = 4; i < 6; ++i) if (oks[i] && dist(sc[i]) < best) { best = dist(sc[i]); hot = 100 + i; }
            for (int w = 0; w < 4; ++w) {  // a wheel's controller is its ring (Vasya: rings, not separate squares)
                if (!okw[w]) continue;
                for (int k = 0; k < 24; ++k) {
                    const float dd = SegDist(io.MousePos, ring[w][k], ring[w][(k + 1) % 24]);
                    if (dd < best) { best = dd; hot = 100 + w; }
                }
            }
        }
        const ImU32 yel = IM_COL32(255, 230, 60, 255);
        auto ctlCol = [&](int i, ImU32 idle) {
            const int id = kCarPoint + 1 + i;
            return IsSelectedPoint(id) ? (selKind_ == SelPoint && selPoint_ == id ? kLime : kLimeDim) : hot == 100 + i ? yel : idle;
        };
        static const char* const wn[4] = {"FL", "FR", "RR", "RL"};
        for (int w = 0; w < 4; ++w) {  // the wheel controllers: rings (G: height, R: roll)
            if (!okw[w]) continue;
            const bool on = (wheelDrag_.on && wheelDrag_.wheel == w) || hot == 100 + w || IsSelectedPoint(kCarPoint + 1 + w);
            const ImU32 wc = (wheelDrag_.on && wheelDrag_.wheel == w) ? yel : ctlCol(w, IM_COL32(60, 200, 255, 220));
            dl->AddPolyline(ring[w], 24, IM_COL32(0, 0, 0, 150), ImDrawFlags_Closed, 4.0f);
            dl->AddPolyline(ring[w], 24, wc, ImDrawFlags_Closed, on ? 2.6f : 1.6f);
            dl->AddCircleFilled(ring[w][6], on ? 4.0f : 3.0f, wc);  // a mark on the rim: the roll shows
            if (hot == 100 + w) dl->AddText(ImVec2(ring[w][6].x + 8, ring[w][6].y - 8), IM_COL32(255, 255, 255, 255), wn[w]);
        }
        if (oks[4]) {  // steer diamond on its line
            const ImU32 col = ctlCol(4, IM_COL32(255, 140, 40, 255));
            if (okSB) { dl->AddLine(steerBase, sc[4], IM_COL32(0, 0, 0, 150), 4); dl->AddLine(steerBase, sc[4], col, 2); }
            const ImVec2 d4[4] = {ImVec2(sc[4].x, sc[4].y - 9), ImVec2(sc[4].x + 9, sc[4].y), ImVec2(sc[4].x, sc[4].y + 9), ImVec2(sc[4].x - 9, sc[4].y)};
            dl->AddPolyline(d4, 4, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, 4.5f);
            dl->AddPolyline(d4, 4, col, ImDrawFlags_Closed, 2.2f);
            if (hot == 104) dl->AddText(ImVec2(sc[4].x + 11, sc[4].y - 8), IM_COL32(255, 255, 255, 255), "steer");
        }
        if (oks[5]) {  // body circle
            const ImU32 col = ctlCol(5, IM_COL32(255, 120, 220, 255));
            dl->AddCircle(sc[5], 11, IM_COL32(0, 0, 0, 160), 0, 4.5f);
            dl->AddCircle(sc[5], 11, col, 0, 2.2f);
            if (hot == 105) dl->AddText(ImVec2(sc[5].x + 14, sc[5].y - 8), IM_COL32(255, 255, 255, 255), "body");
        }
    }
    // ---- R on a wheel square: roll (Rigacar's Wheel control rotates about its axle only; Vasya: one way for every
    // controller, select then G / R). Modal like the gizmo's R: the mouse along the car's forward on screen rolls the
    // wheels as if they rolled there; LMB / Enter apply, Esc / RMB cancel, Shift slower
    const int selW = selKind_ == SelPoint && selPoint_ > kCarPoint && selPoint_ <= kCarPoint + 4 ? selPoint_ - kCarPoint - 1 : -1;
    if (!wheelDrag_.on && selW >= 0 && !io.WantTextInput && !move_.on && !grab_.on && !io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false)) {
        wheelDrag_.on = true; wheelDrag_.wheel = selW; wheelDrag_.startX = io.MousePos.x; wheelDrag_.startY = io.MousePos.y;
        wheelDrag_.start = c.spin;
        return;
    }
    if (wheelDrag_.on) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(1)) { c.spin = wheelDrag_.start; wheelDrag_.on = false; return; }
        if (ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) { wheelDrag_.on = false; eatClick_ = true; return; }
        const int w = wheelDrag_.wheel;
        const float k = io.KeyShift ? 0.1f : 1.0f;
        const float mx = (io.MousePos.x - wheelDrag_.startX) * k, my = (io.MousePos.y - wheelDrag_.startY) * k;
        ImVec2 a0, a1; float p0[3], p1[3];
        world(c.wheel[w][0], c.wheel[w][1], 0, p0); for (int q = 0; q < 3; ++q) p1[q] = p0[q] + f[q];
        if (Project(data.vp, data.port, p0, a0) && Project(data.vp, data.port, p1, a1)) {
            const float sx = a1.x - a0.x, sy = a1.y - a0.y, l2 = sx * sx + sy * sy;
            const float r = std::max(0.1f, c.wheel[w][3]);
            if (l2 > 1) c.spin = wheelDrag_.start + (mx * sx + my * sy) / l2 / r * 57.29578f;  // (Vasya: flipped twice, this way round)
        }
        char rb[96]; sprintf_s(rb, "roll %.0f deg   LMB / Enter apply   Esc cancel", c.spin - wheelDrag_.start);
        dl->AddText(ImVec2(io.MousePos.x + 16, io.MousePos.y + 16), IM_COL32(255, 255, 255, 255), rb);
        eatClick_ = true;
        return;
    }
    const bool free = !eatClick_ && !grab_.on && !move_.on && !drag_.on && pointDrag_ < 0 && !roll_.on && !io.WantCaptureMouse;
    if (hot >= 100 && free && ImGui::IsMouseClicked(0)) { SelectPoint(kCarPoint + 1 + (hot - 100)); eatClick_ = true; return; }
    // a click inside the box picks the car
    if (okb && free && ImGui::IsMouseClicked(0)) {
        auto inQuad = [&](const ImVec2* q) {
            auto side = [](ImVec2 a, ImVec2 bb, ImVec2 p) { return (bb.x - a.x) * (p.y - a.y) - (bb.y - a.y) * (p.x - a.x); };
            int pos = 0, neg = 0;
            for (int i = 0; i < 4; ++i) (side(q[i], q[(i + 1) % 4], io.MousePos) >= 0 ? pos : neg)++;
            return !pos || !neg;
        };
        const ImVec2 sides[4][4] = {{b[0], b[1], b[5], b[4]}, {b[1], b[2], b[6], b[5]}, {b[2], b[3], b[7], b[6]}, {b[3], b[0], b[4], b[7]}};
        bool in = inQuad(b) || inQuad(b + 4);
        for (const auto& sq : sides) in = in || inQuad(sq);
        if (in) { SelectPoint(kCarPoint); eatClick_ = true; }
    }
}
void Ui::CarPanel(const PanelData& data, PanelActions& act) {
    StudioCar* c = CarSelected() ? car_ : nullptr;
    if (!c) return;
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Car");
    ImGui::SameLine(); ImGui::TextDisabled(c->model.empty() ? "%s (your car)" : "%s", c->type.c_str());
    ObjTint tint(animMode_, c, sizeof *c, ObjState(c->keys[0], PackCarGroup(*c, 0), data.timeline));
    static const float zero = 0;
    // (the viewport's controllers do the same: the steer diamond, the height squares, the wheel rings)
    Ug2Slider("Steer", &c->steer, -45, 45, "%.1f deg", 0.5f, &zero);
    Ug2Slider("Wheel roll", &c->spin, -720, 720, "%.0f deg", 5, &zero);
    static const char* const wn[4] = {"Height FL", "Height FR", "Height RR", "Height RL"};
    for (int w = 0; w < 4; ++w) Ug2Slider(wn[w], &c->susp[w], -0.5f, 0.5f, "%.2f m", 0.01f, &zero);
    Ug2Slider("Body pitch", &c->body[0], -20, 20, "%.1f deg", 0.5f, &zero);
    Ug2Slider("Body roll", &c->body[1], -20, 20, "%.1f deg", 0.5f, &zero);
    Ug2Slider("Body lift", &c->body[2], -0.5f, 0.5f, "%.2f m", 0.01f, &zero);
    ImGui::Checkbox("Wheels roll as it moves", &c->autoRoll);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the distance travelled / the wheel radius (Rigacar's bake); Wheel roll adds to it");
    if (ImGui::Button("Wheels back in place")) memset(c->slide, 0, sizeof c->slide);
    if (c->model.empty()) {
        if (ImGui::Button("Back to the game's place")) act.resetCar = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("where the car was when the studio took it");
    } else ImGui::TextDisabled("a borrowed traffic car: no physics, no collisions");
    ImGui::TextDisabled("G / R the car; wheel rings: G height, R roll; diamond: G steer; circle: G body");
}

void Ui::LightPanel(const PanelData& data, PanelActions& act) {
    StudioLight* li = SelectedLight();
    if (!li) return;
    const float h = ImGui::GetFrameHeight();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), li->kind ? "Rim light" : "Key light");
    char nm[64]; strncpy_s(nm, li->name.c_str(), _TRUNCATE);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##lightname", nm, sizeof nm)) li->name = nm;
    ObjTint tint(animMode_, li, sizeof *li, ObjState(li->keys, PackLight(*li), data.timeline));
    ImGui::ColorEdit3("Colour", li->color, ImGuiColorEditFlags_NoInputs);
    static const float one = 1;
    Ug2Slider("Strength", &li->strength, 0, 3, "%.2f", 0.05f, &one);
    if (data.ambient) Ug2Slider("Game light", data.ambient, 0, 2, "%.2f", 0.05f, &one);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("the street's own light on her (all studio lights share it)");
    if (ImGui::Button("Delete", ImVec2(h * 6, 0))) { act.deleteLight = selPoint_ - kLightPoint; ClearSelection(); }
    ImGui::TextDisabled("R turns it (the arrow: the way it shines), G moves the icon");
    ImGui::TextDisabled("Toon render modes only (Camera > Render mode 3 / 4)");
}

void Ui::FingerMasters(const PanelData& data) {
    if (!data.haveView) return;
    // shown like the other controllers (Vasya session 33: only on the FK / IK / Hands tabs); Show bones hides them
    const bool show = FingerMastersShown(data, 0) || FingerMastersShown(data, 1);
    if (!show) return;
    ImGuiIO& io = ImGui::GetIO();
    static const char* const names[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    int hotH = -1, hotF = -1; float best = 7;
    ImVec2 b2[2][5], t2[2][5]; bool ok[2][5] = {};
    for (int hnd = 0; hnd < 2; ++hnd)
        for (int f = 0; f < 5; ++f) {
            if (!data.haveFinger[hnd][f] || !FingerMastersShown(data, hnd)) continue;
            ok[hnd][f] = Project(data.vp, data.port, data.fingerBase[hnd][f], b2[hnd][f]) && Project(data.vp, data.port, data.fingerTip[hnd][f], t2[hnd][f]);
            if (!ok[hnd][f] || io.WantCaptureMouse) continue;
            const ImVec2 m = io.MousePos, a = b2[hnd][f], b = t2[hnd][f];
            const float vx = b.x - a.x, vy = b.y - a.y, l2 = vx * vx + vy * vy;
            float t = l2 > 0 ? ((m.x - a.x) * vx + (m.y - a.y) * vy) / l2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float d = std::sqrt((a.x + vx * t - m.x) * (a.x + vx * t - m.x) + (a.y + vy * t - m.y) * (a.y + vy * t - m.y));
            if (d < best) { best = d; hotH = hnd; hotF = f; }
        }
    if (hotH >= 0 && ImGui::IsMouseClicked(0) && !eatClick_ && !grab_.on && !drag_.on && !move_.on && !curl_.on) {
        char nm[32]; sprintf_s(nm, "%s_01_%s", names[hotF], hotH ? "R" : "L");
        SelectBone(nm, true); eatClick_ = true;
    }
    for (int hnd = 0; hnd < 2; ++hnd)
        for (int f = 0; f < 5; ++f) {
            if (!ok[hnd][f]) continue;
            char nm[32]; sprintf_s(nm, "%s_01_%s", names[f], hnd ? "R" : "L");
            const bool sel = IsSelected(SelItem{SelBone, 1, nm});
            const bool hot = hnd == hotH && f == hotF;
            const ImU32 col = hot ? IM_COL32(255, 230, 60, 255) : sel ? IM_COL32(150, 240, 110, 255) : IM_COL32(40, 160, 20, 255);
            const float th = sel ? 3.0f : 1.8f;
            const ImVec2 a = b2[hnd][f], b = t2[hnd][f];
            dl->AddLine(a, b, IM_COL32(0, 0, 0, 130), th + 2);
            dl->AddLine(a, b, col, th);
            const float q = sel ? 5.0f : 4.0f;
            dl->AddRect(ImVec2(b.x - q, b.y - q), ImVec2(b.x + q, b.y + q), IM_COL32(0, 0, 0, 130), 0, 0, th + 2);
            dl->AddRect(ImVec2(b.x - q, b.y - q), ImVec2(b.x + q, b.y + q), col, 0, 0, th);
            if (hot) dl->AddText(ImVec2(b.x + 8, b.y - 8), IM_COL32(255, 255, 255, 255), names[f]);
        }
}

void Ui::FingerCurl(const PanelData& data) {
    ImGuiIO& io = ImGui::GetIO();
    Fk* fk = data.fk;
    Curl& k = curl_;
    if (!fk || selKind_ != SelBone || !data.gizmo.on || data.gizmo.bone != selBone_) { k.on = false; return; }
    ImVec2 o;
    if (!Project(data.gizmo.vp, data.gizmo.port, data.gizmo.c, o)) { k.on = false; return; }
    const float dist = std::sqrt((io.MousePos.x - o.x) * (io.MousePos.x - o.x) + (io.MousePos.y - o.y) * (io.MousePos.y - o.y));
    if (!k.on) {
        // a finger bone: Thumb / Index / Middle / Ring / Pinky _01.._03 _L / _R
        static const char* const fingers[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
        int f = -1;
        for (int i = 0; i < 5; ++i) if (selBone_.compare(0, strlen(fingers[i]), fingers[i]) == 0) f = i;
        if (f < 0 || selBone_.size() < 2) return;
        const int hand = selBone_.back() == 'R' ? 1 : 0;
        if (!fingerMaster_) return;  // single joints turn with R; the master curls (Vasya)
        if (io.WantTextInput || io.WantCaptureMouse || drag_.on || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ||
            !ImGui::IsKeyPressed(ImGuiKey_S, false))
            return;
        k.on = true; k.hand = hand; k.finger = f; k.start = fk->curl[hand][f]; k.grabDist = std::max(20.0f, dist);
        k.others.clear();  // the other selected finger masters curl by the same amount
        for (const SelItem& s : extra_) {
            if (s.kind != SelBone || s.point != 1) continue;
            int of = -1;
            for (int i = 0; i < 5; ++i) if (s.bone.compare(0, strlen(fingers[i]), fingers[i]) == 0) of = i;
            if (of < 0 || s.bone.size() < 2) continue;
            const int oh = s.bone.back() == 'R' ? 1 : 0;
            if (oh == hand && of == f) continue;
            k.others.push_back({oh * 5 + of, fk->curl[oh][of]});
        }
        return;  // (FK stays as it is: the curl applies without it)
    }
    float deg = k.start + (1 - dist / k.grabDist) * 90;  // halfway to the bone = 45 deg more per joint
    if (io.KeyCtrl) deg = std::round(deg / 5) * 5;
    deg = std::max(-30.0f, std::min(120.0f, deg));
    fk->curl[k.hand][k.finger] = deg;
    for (const auto& o : k.others) fk->curl[o.first / 5][o.first % 5] = std::max(-30.0f, std::min(120.0f, o.second + deg - k.start));
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
        fk->curl[k.hand][k.finger] = k.start;
        for (const auto& o : k.others) fk->curl[o.first / 5][o.first % 5] = o.second;
        k.on = false; return;
    }
    if (ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) { k.on = false; eatClick_ = true; return; }
    wantGizmo_ = true;
    static const char* const names[5] = {"thumb", "index", "middle", "ring", "pinky"};
    char rb[128];
    sprintf_s(rb, "curl %s %s%s %.0f deg per joint   Ctrl snap 5   LMB / Enter apply   Esc cancel", k.hand ? "R" : "L", names[k.finger],
              k.others.empty() ? "" : (" +" + std::to_string(k.others.size())).c_str(), deg);
    ImDrawList* fl = ImGui::GetForegroundDrawList();
    const ImVec2 sz = ImGui::CalcTextSize(rb);
    const ImVec2 rp(io.DisplaySize.x - sz.x - 26, io.DisplaySize.y * 0.6f);
    fl->AddRectFilled(ImVec2(rp.x - 10, rp.y - 6), ImVec2(rp.x + sz.x + 10, rp.y + sz.y + 6), IM_COL32(0, 0, 0, 200), 4);
    fl->AddText(rp, IM_COL32(255, 255, 255, 255), rb);
    ImGui::GetBackgroundDrawList()->AddLine(o, io.MousePos, IM_COL32(255, 255, 255, 120), 1.5f);  // Blender's dashed line
}

bool Ui::Busy() const {
    if (!ready_) return false;
    const bool held = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ||
                      (GetAsyncKeyState(VK_MBUTTON) & 0x8000);
    return held || grab_.on || drag_.on || move_.on || curl_.on || roll_.on || pointDrag_ >= 0 || wantKeys_ || wheelDrag_.on;
}

// Animator timeline (M1, Blender's timeline + dope sheet): controls, a frame ruler (click / drag scrubs), markers
// (M adds; drag moves; right click: name, camera switch, delete), one row of key diamonds per scene Uma, render
// camera and light (M3). Keys: click picks, Shift toggles, Ctrl picks the range from the last clicked key (Blender's
// extend range), drag moves on frames, right click: interpolation / delete, Delete / X removes, Ctrl+C / Ctrl+V.
// Space plays, Left / Right step a frame, Shift+Left to the start, I keys the selection (Blender's keys).
namespace {
// one dope sheet row: an Uma's whole-pose keys or a scene object's keys, seen through the same few fields
struct KeyRow {
    std::string name;
    AnimTrack* uma = nullptr;            // or
    std::vector<ObjKey>* obj = nullptr;
    int umaIndex = -1, cam = -1, light = -1;
    bool car = false; int carGroup = -1, carIndex = -1; // a studio car's rows (session 33): one per key group
    bool carHead = false;                // the car's own row: no keys, folds its group rows (Vasya: a parent, for added cars later)
    bool active = false;
    // keying rework: a sub-row of an Uma (one channel group, or one channel): the keys that hold it. Its diamonds
    // pick / move the whole key; Delete takes only the row's channels out of the key (the key goes when none are left)
    bool sub = false; int group = -1; std::string channel;
    std::vector<int> idx;
    int K(int i) const { return sub ? idx[i] : i; }
    int Count() const { return sub ? int(idx.size()) : uma ? int(uma->keys.size()) : obj ? int(obj->size()) : 0; }
    float& T(int i) { return uma ? uma->keys[K(i)].t : (*obj)[i].t; }
    bool& Sel(int i) { return uma ? uma->keys[K(i)].sel : (*obj)[i].sel; }
    int& Interp(int i) { return uma ? uma->keys[K(i)].interp : (*obj)[i].interp; }
    void Erase(int i) {
        if (sub) {
            AnimKey& k = uma->keys[idx[i]];
            std::vector<std::string> drop;
            if (!channel.empty()) drop.push_back(channel);
            else for (const std::string& c : k.Held()) if (ChannelGroupOf(c) == group) drop.push_back(c);
            const int at = idx[i];
            idx.erase(idx.begin() + i);
            if (!k.Drop(drop)) { uma->keys.erase(uma->keys.begin() + at); for (int& j : idx) if (j > at) --j; }
            return;
        }
        if (uma) uma->keys.erase(uma->keys.begin() + i); else if (obj) obj->erase(obj->begin() + i);
    }
    void Sort() {
        if (sub) return;  // its Uma's row sorts the keys
        if (uma) uma->Sort();
        else if (obj) std::stable_sort(obj->begin(), obj->end(), [](const ObjKey& a, const ObjKey& b) { return a.t < b.t; });  // (a car head row has none: crash, session 34)
    }
};
// copied keys (Ctrl+C): the row kind and index, and the key
struct ClipKey { int kind = 0, index = 0; AnimKey a; ObjKey o; };  // kind 0 Uma, 1 camera, 2 light
std::vector<ClipKey> g_keyClip;
}  // namespace

// the animator channels of the selected bone / target (keying rework); none for the Uma herself (I keys every channel)
std::vector<std::string> Ui::SelectionChannels() const {
    std::vector<std::string> c;
    for (const SelItem& it : AllSelected()) {  // multiple selection: every selected bone / target
        const bool active = it == Active();
        if (it.kind == SelUma) return {};  // her selected: every channel (as before)
        if (it.kind == SelBone && !it.bone.empty()) {
            const bool left = it.bone.size() > 2 && it.bone.compare(it.bone.size() - 2, 2, "_L") == 0;
            c.push_back(it.point == 1 ? (left ? "curl:0" : "curl:1") : "fk:" + it.bone);
        } else if (it.kind == SelPoint) {
            const int p = it.point;
            if (p == 0) c.push_back("look");
            else if (p >= 1 && p <= 4) {
                c.push_back("ik:" + std::to_string(p - 1));
                if (p >= 3) c.push_back("roll:" + std::to_string(p - 3));  // a foot: its roll too
            } else if (p >= 5 && p <= 8) c.push_back("pole:" + std::to_string(p - 5));
            else if (p == 9) c.push_back("hips");
        }
    }
    return c;
}

void Ui::TimelinePanel(const PanelData& data, PanelActions& act, const PoseSettings& live) {
    Timeline* tl = data.timeline;
    if (!tl) { bottomInset_ = 0; return; }
    ImGuiIO& io = ImGui::GetIO();
    const float m = 16, h = ImGui::GetFrameHeight();
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime);
    // the rows: Umas, then render cameras, then lights
    std::vector<KeyRow> rowsV;
    for (int u = 0; u < std::max(1, int(data.sceneUmas.size())); ++u) {
        KeyRow r;
        r.name = u < int(data.sceneUmas.size()) ? data.sceneUmas[u].name : "Uma";
        r.uma = u < int(data.tracks.size()) ? data.tracks[u] : nullptr;
        r.umaIndex = u; r.active = u == data.activeUma && SelectedCamIndex() < 0 && SelectedLightIndex() < 0;
        rowsV.push_back(r);
        // keying rework: her channel groups (Blender's dope sheet channels), then the selected bone / target's channel
        if (r.uma && umaUnfold_ && (r.active || !onlySelected_)) {
            for (int g = 0; g < kChannelGroups; ++g) {
                KeyRow s = r; s.sub = true; s.group = g; s.name = std::string("   ") + ChannelGroupName(g);
                for (int i = 0; i < int(r.uma->keys.size()); ++i) if (r.uma->keys[i].HasGroup(g)) s.idx.push_back(i);
                if (!s.idx.empty()) rowsV.push_back(s);
            }
            if (r.active)
                for (const std::string& c : SelectionChannels()) {
                    KeyRow s = r; s.sub = true; s.channel = c; s.name = "   > " + ChannelLabel(c);
                    for (int i = 0; i < int(r.uma->keys.size()); ++i) if (r.uma->keys[i].Has(c)) s.idx.push_back(i);
                    rowsV.push_back(s);
                }
        }
    }
    if (data.cams)
        for (int c = 0; c < int(data.cams->size()); ++c) {
            KeyRow r; r.name = (*data.cams)[c].name; r.obj = &(*data.cams)[c].keys; r.cam = c; r.active = SelectedCamIndex() == c;
            rowsV.push_back(r);
        }
    if (data.lights)
        for (int l = 0; l < int(data.lights->size()); ++l) {
            KeyRow r; r.name = (*data.lights)[l].name; r.obj = &(*data.lights)[l].keys; r.light = l; r.active = SelectedLightIndex() == l;
            rowsV.push_back(r);
        }
    for (int ci = 0; ci < int(data.cars.size()); ++ci) {
        StudioCar* tc = data.cars[ci];
        if (!tc || !tc->present) continue;
        KeyRow h; h.name = tc->name; h.car = true; h.carHead = true; h.carIndex = ci; h.active = ci == activeCar_ && CarSelected();
        rowsV.push_back(h);
        if (carUnfold_)
            for (int g = 0; g < StudioCar::kGroups; ++g) {
                KeyRow r; r.name = std::string("   ") + CarGroupName(g); r.obj = &tc->keys[g]; r.car = true; r.carGroup = g; r.carIndex = ci;
                r.active = h.active;
                rowsV.push_back(r);
            }
    }
    // Blender's dope sheet "Only Show Selected" (on by default, Vasya: all rows ran off the screen): a Summary row with
    // every key of the scene (frames only, for orientation), then the selected one's row; "All rows" lists them all
    std::vector<float> summary;
    for (KeyRow& r : rowsV) for (int i = 0; i < r.Count(); ++i) summary.push_back(r.T(i));
    std::sort(summary.begin(), summary.end());
    if (onlySelected_) {
        std::vector<KeyRow> keep;
        std::set<const void*> shown;  // keys a kept row holds (an Uma's sub-rows share her keys)
        for (KeyRow& r : rowsV) if (r.active) for (int i = 0; i < r.Count(); ++i) shown.insert(&r.Sel(i));
        for (KeyRow& r : rowsV) {
            if (r.active) keep.push_back(r);
            else for (int i = 0; i < r.Count(); ++i) if (!shown.count(&r.Sel(i))) r.Sel(i) = false;  // hidden rows keep no picked keys (Delete / copy act on what is seen)
        }
        rowsV.swap(keep);
    }
    const int allRows = int(rowsV.size());  // before the scrolling cut (the scrollbar)
    {   // polish: the timeline's height (its top edge dragged) shows this many rows; the wheel over the names and the
        // scrollbar scroll. Not dragged: its rows, up to about a third of the screen
        const float rowH0 = ImGui::GetFrameHeight() * 0.95f;
        const int all = allRows;
        const int fit = std::max(1, int((timelineH_ > 0 ? timelineH_ : std::max(rowH0 * 3, io.DisplaySize.y * 0.33f)) / rowH0));
        rowScroll_ = std::max(0, std::min(rowScroll_, all - fit));
        if (fit < all) {
            // rows scrolled away keep no picked keys (as hidden rows) - but only keys no shown row holds: an Uma's
            // sub-rows show her keys too (Vasya: with a short timeline keys could not be picked)
            std::set<const void*> shown;
            for (int u = rowScroll_; u < rowScroll_ + fit && u < all; ++u)
                for (int i = 0; i < rowsV[u].Count(); ++i) shown.insert(&rowsV[u].Sel(i));
            for (int u = 0; u < all; ++u)
                if (u < rowScroll_ || u >= rowScroll_ + fit)
                    for (int i = 0; i < rowsV[u].Count(); ++i) if (!shown.count(&rowsV[u].Sel(i))) rowsV[u].Sel(i) = false;
            rowsV = std::vector<KeyRow>(rowsV.begin() + rowScroll_, rowsV.begin() + rowScroll_ + fit);
        }
    }
    const int rows = int(rowsV.size());
    auto deselectKeys = [&]() { for (KeyRow& r : rowsV) for (int i = 0; i < r.Count(); ++i) r.Sel(i) = false; };
    tl->fps = std::max(1.0f, std::min(240.0f, tl->fps));
    tl->end = std::max(1.0f / tl->fps, tl->end);
    const int endF = tl->Frame(tl->end);

    // playback (real time: the world is frozen)
    if (tl->playing) {
        tl->time += io.DeltaTime;
        if (tl->time > tl->end) {
            if (tl->loop) tl->time = std::fmod(tl->time, tl->end);
            else { tl->time = tl->end; tl->playing = false; }
        }
    }
    auto addMarker = [&]() {
        Marker mk; mk.t = tl->Snap(tl->time);
        char n[16]; sprintf_s(n, "F_%02d", int(tl->markers.size()) + 1); mk.name = n;
        tl->markers.push_back(mk);
        selMarker_ = int(tl->markers.size()) - 1;
    };
    // keys (not while typing or in a modal grab)
    const bool keysFree = !io.WantTextInput && !grab_.on && !drag_.on && !move_.on;
    if (keysFree) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) tl->playing = !tl->playing;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) { tl->playing = false; tl->time = std::min(tl->end, tl->Snap(tl->time) + 1 / tl->fps); }
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)) {
            tl->playing = false;
            tl->time = io.KeyShift ? 0 : std::max(0.0f, tl->Snap(tl->time) - 1 / tl->fps);
        }
        if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_I, false)) act.insertKey = true;
        if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_M, false)) addMarker();
        // Blender's Ctrl+C / Ctrl+V on keys: paste puts the first copied key at the playhead (Frame Start), keeping
        // the spacing. Keys from one row go to the selected one of that kind (an Uma's keys onto the active Uma,
        // shifted to where she stands; a camera's onto the picked camera), from several rows to their own rows.
        // A pasted key on an existing key's frame replaces it; the pasted keys end up picked
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            g_keyClip.clear();
            for (KeyRow& r : rowsV)
                for (int i = 0; i < r.Count(); ++i) {
                    if (!r.Sel(i) || r.sub) continue;  // sub-rows show their Uma row's keys
                    ClipKey c;
                    if (r.uma) { c.kind = 0; c.index = r.umaIndex; c.a = r.uma->keys[r.K(i)]; }
                    else { c.kind = r.car ? 3 : r.cam >= 0 ? 1 : 2; c.index = r.car ? r.carIndex * 16 + r.carGroup : r.cam >= 0 ? r.cam : r.light; c.o = (*r.obj)[i]; }
                    g_keyClip.push_back(c);
                }
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && !g_keyClip.empty()) {
            float t0 = 1e30f; bool oneRow = true;
            for (const ClipKey& c : g_keyClip) {
                t0 = std::min(t0, c.kind ? c.o.t : c.a.t);
                oneRow &= c.kind == g_keyClip.front().kind && c.index == g_keyClip.front().index;
            }
            deselectKeys();
            const AnimKey* firstUma = nullptr;
            for (const ClipKey& c : g_keyClip) if (c.kind == 0) { firstUma = &c.a; break; }
            for (const ClipKey& c : g_keyClip) {
                int idx = c.index;
                if (oneRow) idx = c.kind == 0 ? data.activeUma : c.kind == 1 ? (SelectedCamIndex() >= 0 ? SelectedCamIndex() : c.index)
                                                                          : (SelectedLightIndex() >= 0 ? SelectedLightIndex() : c.index);
                KeyRow* r = nullptr;
                for (KeyRow& rr : rowsV)
                    if ((c.kind == 0 && rr.umaIndex == idx && rr.uma && !rr.sub) || (c.kind == 1 && rr.cam == idx) || (c.kind == 2 && rr.light == idx && rr.obj) || (c.kind == 3 && rr.car && rr.carIndex * 16 + rr.carGroup == idx)) r = &rr;
                AnimTrack* track = r && r->uma ? r->uma : nullptr;
                if (!r && c.kind == 0 && idx >= 0 && idx < int(data.tracks.size())) track = data.tracks[idx];  // its row scrolled away
                if (!r && !track) continue;
                const float t = tl->Snap(tl->time + (c.kind ? c.o.t : c.a.t) - t0);
                int i = -1;
                if (c.kind == 0) {
                    UndoState s = c.a.s;
                    if (idx != c.index && idx == data.activeUma && live.posSet && firstUma) {
                        // onto another Uma: the motion moves to where she stands (her place and targets shifted by
                        // the gap between her and the first copied key), so the two do not stack on one spot
                        float d[3];
                        for (int a = 0; a < 3; ++a) d[a] = live.pos[a] - firstUma->s.pose.pos[a];
                        for (int a = 0; a < 3; ++a) {
                            s.pose.pos[a] += d[a]; s.pose.hipsTarget[a] += d[a]; s.pose.lookTarget[a] += d[a];
                            for (int l = 0; l < 4; ++l) { s.pose.ikTarget[l][a] += d[a]; s.pose.poleTarget[l][a] += d[a]; }
                        }
                    }
                    if (!track) continue;
                    i = track->Set(t, s, tl->fps, c.a.interp, c.a.ch);  // its channels (none = a whole-pose key)
                    if (i >= 0 && i < int(track->keys.size())) track->keys[i].sel = true;
                } else {
                    i = ObjSet(*r->obj, t, c.o.v, tl->fps, c.o.interp);
                    if (i >= 0 && i < r->Count()) r->Sel(i) = true;
                }
            }
            act.keysEdited = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_X, false)) {
            bool any = false;
            // the last clicked row decides: on a sub-row only its channels go, else whole keys
            const bool subDel = anchorRow_ >= 0 && anchorRow_ < int(rowsV.size()) && rowsV[anchorRow_].sub;
            if (subDel) {
                KeyRow& r = rowsV[anchorRow_];
                for (int i = r.Count(); i-- > 0;) if (r.Sel(i)) { r.Erase(i); any = true; }
                for (KeyRow& rr : rowsV) for (int i = 0; i < rr.Count(); ++i) rr.Sel(i) = false;
            } else
                for (KeyRow& r : rowsV)
                    if (!r.sub) for (int i = r.Count(); i-- > 0;) if (r.Sel(i)) { r.Erase(i); any = true; }
            if (any) act.keysEdited = true;
            else if (selMarker_ >= 0 && selMarker_ < int(tl->markers.size())) {  // the picked marker (Vasya)
                tl->markers.erase(tl->markers.begin() + selMarker_); selMarker_ = -1; any = true;
            }
            ateDelete_ = any;
        }
    }

    const float w = io.DisplaySize.x - 2 * m;
    PanelPos("##timeline", ImVec2(m, io.DisplaySize.y - m), ImVec2(0, 1));
    PanelLimits("##timeline", w, 0, w, io.DisplaySize.y * 0.8f);
    ImGui::Begin("##timeline", nullptr, kPanelFlags);
    PanelEdges("##timeline", false);  // (its height: the grip on top)
    {   // polish: a grip along the top (an item, so pressing it never moves the window): drag for more / fewer rows
        const ImVec2 g0 = ImGui::GetCursorScreenPos();
        const float gw = ImGui::GetContentRegionAvail().x, gh = h * 0.35f;
        ImGui::InvisibleButton("##tlgrip", ImVec2(gw, gh));
        const bool hot = ImGui::IsItemHovered();
        if (ImGui::IsItemActivated()) {
            timelineDrag_ = true;
            if (timelineH_ <= 0) timelineH_ = std::max(1, rows) * h * 0.95f;
        }
        if (timelineDrag_) {
            if (!ImGui::IsMouseDown(0)) { timelineDrag_ = false; SavePanels(); }
            else {
                const float was = timelineH_;
                timelineH_ = std::max(h * 0.95f, std::min(io.DisplaySize.y * 0.6f, timelineH_ - io.MouseDelta.y));
                // a moved (or saved) panel keeps its top-left, so the grip at its top grew it downward (Vasya): move
                // the panel up by what it grows, its bottom stays put (unmoved, PanelPos pins the bottom already)
                if (movedPanels_.count("##timeline") && timelineH_ != was) {
                    const ImVec2 wp = ImGui::GetWindowPos();
                    ImGui::SetWindowPos(ImVec2(wp.x, std::max(0.0f, wp.y - (timelineH_ - was))));
                }
            }
        }
        const ImU32 gc = hot || timelineDrag_ ? kLime : IM_COL32(255, 255, 255, 70);
        const float cx = g0.x + gw * 0.5f, cy = g0.y + gh * 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(cx - h * 2, cy), ImVec2(cx + h * 2, cy), gc, 3);
        if (hot || timelineDrag_) { ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS); ImGui::SetTooltip("drag: timeline height"); }
    }
    if (ImGui::IsMouseClicked(0) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        deselectKeys();
        selMarker_ = -1;
    }
    // controls
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(lime, "Timeline");
    ImGui::SameLine();
    if (ImGui::Button("|<", ImVec2(h * 1.4f, 0))) { tl->time = 0; tl->playing = false; }
    ImGui::SameLine();
    if (ImGui::Button("<", ImVec2(h * 1.2f, 0))) { tl->playing = false; tl->time = std::max(0.0f, tl->Snap(tl->time) - 1 / tl->fps); }
    ImGui::SameLine();
    if (MenuButton(tl->playing ? "Pause" : "Play", tl->playing, h * 3)) tl->playing = !tl->playing;
    ImGui::SameLine();
    if (ImGui::Button(">", ImVec2(h * 1.2f, 0))) { tl->playing = false; tl->time = std::min(tl->end, tl->Snap(tl->time) + 1 / tl->fps); }
    ImGui::SameLine();
    if (ImGui::Button(">|", ImVec2(h * 1.4f, 0))) { tl->time = tl->end; tl->playing = false; }
    ImGui::SameLine();
    {   // one click types (Vasya: no double click), the value counts on Enter or leaving the field
        auto field = [&](const char* label, const char* id, int cur, float width, int& out) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", label);
            ImGui::SameLine(0, 4);
            const ImGuiID key = ImGui::GetID(id);
            const bool editing = ImGui::GetActiveID() == key;
            int& v = intEdit_[key];
            if (!editing) v = cur;
            ImGui::SetNextItemWidth(width);
            ImGui::InputInt(id, &v, 0, 0);
            ImGui::SameLine();
            if (ImGui::IsItemDeactivatedAfterEdit()) { out = v; return true; }
            return false;
        };
        int f = 0, e = 0, fps = 0;
        if (field("frame", "##frame", tl->Frame(tl->time), h * 2.4f, f)) { tl->playing = false; tl->time = float(std::max(0, std::min(endF, f))) / tl->fps; }
        if (field("end", "##end", endF, h * 2.4f, e)) tl->end = float(std::max(1, e)) / tl->fps;
        // the fps changes, the keys keep their time (Vasya: 30 by default, higher or lower)
        if (field("fps", "##fps", int(tl->fps + 0.5f), h * 2.0f, fps)) tl->fps = float(std::max(1, std::min(240, fps)));
    }
    AnimCheckbox("Loop", &tl->loop);
    // header groups (Vasya: it was messy, the hint ran off): playback | keying ........ rows, audio, export, ?
    auto divider = [&]() {
        ImGui::SameLine(0, h * 0.5f);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + 3), ImVec2(p.x, p.y + h - 3), IM_COL32(255, 255, 255, 60), 1.5f);
        ImGui::Dummy(ImVec2(1, h));
        ImGui::SameLine(0, h * 0.5f);
    };
    divider();
    if (ImGui::Button("Key (I)", ImVec2(h * 3.4f, 0))) act.insertKey = true;
    ImGui::SameLine();
    {   // Blender's record button: red while on (kept a button: the timeline header is a row of buttons, Vasya session 39)
        ImGui::PushStyleColor(ImGuiCol_Text, tl->autoKey ? ImVec4(1, 0.35f, 0.3f, 1) : ImVec4(1, 1, 1, 1));
        ImGui::PushStyleColor(ImGuiCol_Border, tl->autoKey ? ImVec4(1, 0.35f, 0.3f, 1) : ImGui::GetStyle().Colors[ImGuiCol_Border]);
        if (ImGui::Button("Auto-key", ImVec2(h * 3.8f, 0))) tl->autoKey = !tl->autoKey;
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Auto-key %s: every finished edit keys the selection", tl->autoKey ? "on" : "off");
    }
    ImGui::SameLine();
    if (ImGui::Button("Marker (M)", ImVec2(h * 4.4f, 0))) addMarker();
#ifdef NFSUMA_SHOWCASE  // session 41: tools for the showcase video, not in the public build
    // their own small movable panel (Vasya: in the timeline header they overlapped the right-aligned buttons)
    PanelPos("##showcase", ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.55f), ImVec2(0.5f, 1));
    ImGui::Begin("##showcase", nullptr, kPanelFlags);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Video");
    ImGui::SameLine();
    if (MenuButton("Ripple", ripple_, h * 3.2f)) ripple_ = !ripple_;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("on: dragging a marker moves every later marker by the same amount (Alt flips it for one drag)");
    ImGui::SameLine();
    // session 41, the beat-swap shot: Uma switch markers on the music's beats for the active added Uma
    const bool umaAdded = data.activeUma > 0 && data.activeUma < int(data.sceneUmas.size());
    const int umaId = umaAdded ? data.sceneUmas[data.activeUma].id : -1;
    // Insert (Vasya): a switch marker at the playhead between hers, the times of the others kept; the Uma order goes
    // on through it: the new one takes the next marker's Uma, each later one the Uma after it, the last a new one
    // (the next in the game's order not used yet by her markers)
    ImGui::BeginDisabled(!umaAdded || data.switchList.empty());
    if (ImGui::Button("Insert", ImVec2(h * 3.0f, 0))) {
        std::vector<int> mine;  // her switch markers by time
        for (int i = 0; i < int(tl->markers.size()); ++i) if (tl->markers[i].uma == umaId && !tl->markers[i].outfit.empty()) mine.push_back(i);
        std::sort(mine.begin(), mine.end(), [&](int a, int b) { return tl->markers[a].t < tl->markers[b].t; });
        const float t0 = tl->Snap(tl->time);
        bool taken = false;
        for (int i : mine) taken |= tl->Frame(tl->markers[i].t) == tl->Frame(t0);
        if (!taken) {
            auto at = [&](const std::string& f) { for (size_t k = 0; k < data.switchList.size(); ++k) if (data.switchList[k].second == f) return int(k); return -1; };
            auto used = [&](const std::string& f) { for (int i : mine) if (tl->markers[i].outfit == f) return true; return false; };
            // the Uma after her last marker's, in the game's order, not used yet (else simply the next one)
            const int last = mine.empty() ? -1 : at(tl->markers[mine.back()].outfit);
            int next = -1;
            for (size_t s = 1; s <= data.switchList.size() && next < 0; ++s) {
                const int k = int((last + s) % data.switchList.size());
                if (!used(data.switchList[k].second)) next = k;
            }
            if (next < 0) next = int((last + 1) % data.switchList.size());
            size_t k0 = 0;
            while (k0 < mine.size() && tl->markers[mine[k0]].t < t0) ++k0;
            Marker mk; mk.t = t0; mk.uma = umaId;
            if (k0 == mine.size()) { mk.outfit = data.switchList[next].second; mk.name = data.switchList[next].first; }
            else {
                mk.outfit = tl->markers[mine[k0]].outfit; mk.name = tl->markers[mine[k0]].name;
                for (size_t j = k0; j + 1 < mine.size(); ++j) {  // each later one: the Uma of the one after it
                    tl->markers[mine[j]].outfit = tl->markers[mine[j + 1]].outfit;
                    tl->markers[mine[j]].name = tl->markers[mine[j + 1]].name;
                }
                tl->markers[mine.back()].outfit = data.switchList[next].second;
                tl->markers[mine.back()].name = data.switchList[next].first;
            }
            tl->markers.push_back(mk);
            selMarker_ = int(tl->markers.size()) - 1;
            act.keysEdited = true;
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip(umaAdded ? "an Uma switch marker at the playhead; the others keep their times, the Umas after it move one marker on"
                                   : "pick an added Uma first: the switch markers are hers");
    ImGui::SameLine();
    if (ImGui::Button("Beats...", ImVec2(h * 3.6f, 0))) ImGui::OpenPopup("##beats");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Uma switch markers on the music's beats: the active added Uma becomes another Uma on each one");
    if (ImGui::BeginPopup("##beats")) {
        static float bpm = 129.2f, first = 0;
        static int every = 1, count = 16;
        static int order = 0;  // 0 random, 1 A to Z, 2 the game's (car select)
        if (ImGui::IsWindowAppearing()) first = tl->time;
        if (!umaAdded) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), "Pick an added Uma first (Add > Uma): she is the one who switches.");
        else ImGui::TextDisabled("switches %s", data.sceneUmas[data.activeUma].name.c_str());
        ImGui::SetNextItemWidth(h * 6); ImGui::InputFloat("BPM", &bpm, 0.1f, 1, "%.2f");
        ImGui::SetNextItemWidth(h * 6); ImGui::InputFloat("First beat (s)", &first, 1.0f / tl->fps, 0.1f, "%.3f");
        ImGui::SameLine();
        if (ImGui::SmallButton("Playhead")) first = tl->time;
        ImGui::SetNextItemWidth(h * 6); ImGui::InputInt("Every N beats", &every);
        ImGui::SetNextItemWidth(h * 6); ImGui::InputInt("Markers", &count);
        bpm = std::max(1.0f, std::min(400.0f, bpm)); first = std::max(0.0f, first);
        every = std::max(1, std::min(64, every)); count = std::max(1, std::min(500, count));
        if (ImGui::RadioButton("Random order", order == 0)) order = 0;
        ImGui::SameLine();
        if (ImGui::RadioButton("A to Z", order == 1)) order = 1;
        ImGui::SameLine();
        if (ImGui::RadioButton("Game order", order == 2)) order = 2;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("the order the Umas are added to the game in (slots.json), which the car select should follow");
        const float step = 60.0f / bpm * every;
        ImGui::TextDisabled("%d markers, %.3f s apart, %.2f s .. %.2f s", count, step, first, first + step * (count - 1));
        ImGui::BeginDisabled(!umaAdded || data.switchList.empty());
        if (ImGui::Button("Add markers", ImVec2(h * 6, 0))) {
            std::vector<std::pair<std::string, std::string>> list = data.switchList;
            if (order == 0) { static std::mt19937 rng(std::random_device{}()); std::shuffle(list.begin(), list.end(), rng); }
            else if (order == 1) std::stable_sort(list.begin(), list.end());
            for (int i = 0; i < count; ++i) {
                Marker mk;
                mk.t = tl->Snap(first + step * i);
                mk.uma = umaId;
                mk.outfit = list[i % list.size()].second;
                mk.name = list[i % list.size()].first;
                tl->markers.push_back(mk);
            }
            if (first + step * (count - 1) > tl->end) tl->end = tl->Snap(first + step * count);
            act.keysEdited = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Remove hers", ImVec2(h * 6, 0))) {
            tl->markers.erase(std::remove_if(tl->markers.begin(), tl->markers.end(), [&](const Marker& m) { return m.uma == umaId; }), tl->markers.end());
            selMarker_ = -1;
            act.keysEdited = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("delete every Uma switch marker of this Uma");
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    ImGui::End();  // ##showcase
#endif  // NFSUMA_SHOWCASE
    // the extras, right-aligned
    const float extrasW = h * 3.6f + h * 4.0f + h * 4.4f + h * 4.4f + h * 1.3f + ImGui::GetStyle().ItemSpacing.x * 4;
    // a narrow timeline: on a second line (they lay over the first group); never narrower than the first group
    const float leftEnd = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
    timelineMinW_ = leftEnd + ImGui::GetStyle().WindowPadding.x;
    if (leftEnd + h + extrasW <= ImGui::GetWindowContentRegionMax().x) ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - extrasW);
    if (MenuButton("All rows", !onlySelected_, h * 3.6f)) { onlySelected_ = !onlySelected_; anchorRow_ = -1; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("off: Summary + the selected one's row (Blender's Only Show Selected)");
    ImGui::SameLine();
    if (MenuButton("Audio", !tl->audio.empty(), h * 4.0f)) ImGui::OpenPopup("##audio");  // lit while a track is set
    if (ImGui::BeginPopup("##audio")) {  // the scene's audio track (Vasya: animate to premade audio)
        ImGui::TextDisabled("files in <game>\\UmaStudio\\audio (wav mp3 ogg flac m4a wma)");
        if (ImGui::Selectable("Add new audio...")) act.addAudio = true;  // a Windows file picker; copied into that folder
        ImGui::Separator();
        if (ImGui::Selectable("(none)", tl->audio.empty())) tl->audio.clear();
        for (const std::string& f : data.audioFiles)
            if (ImGui::Selectable(f.c_str(), f == tl->audio)) tl->audio = f;
        if (data.audioFiles.empty()) ImGui::TextDisabled("(no files there yet)");
        if (!data.audioStatus.empty()) ImGui::TextDisabled("%s", data.audioStatus.c_str());
        ImGui::Separator();
        static const float one = 1;
        Ug2Slider("Volume", &tl->audioVolume, 0, 1, "%.2f", 0.05f, &one);
        int of = tl->Frame(tl->audioOffset);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("starts at frame"); ImGui::SameLine();
        ImGui::SetNextItemWidth(h * 3);
        if (ImGui::InputInt("##aoff", &of, 0, 0) || ImGui::IsItemDeactivatedAfterEdit()) tl->audioOffset = float(of) / tl->fps;
        ImGui::TextDisabled("or drag the waveform row");
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(data.exporting ? "Exporting" : "Export clip", ImVec2(h * 4.4f, 0)) && !data.exporting) ImGui::OpenPopup("##exportclip");
    if (ImGui::IsItemHovered() && !data.exportStatus.empty()) ImGui::SetTooltip("%s", data.exportStatus.c_str());
    if (ImGui::BeginPopup("##exportclip")) {  // the active Uma's keys -> UmaStudio\clips\<name>.umaanim (Motion list)
        ImGui::TextDisabled("the active Uma, frame 0 to end, as a clip");
        ImGui::SetNextItemWidth(h * 9);
        const bool enter = ImGui::InputText("##clipname", clipName_, sizeof clipName_, ImGuiInputTextFlags_EnterReturnsTrue);
        std::string nm = clipName_;
        for (char& ch : nm) if (strchr("\\/:*?\"<>|", ch)) ch = '_';
        ImGui::SameLine();
        if ((ImGui::Button("Export", ImVec2(h * 3.5f, 0)) || enter) && !nm.empty()) { act.exportClip = nm; ImGui::CloseCurrentPopup(); }
        if (!data.exportStatus.empty()) ImGui::TextDisabled("%s", data.exportStatus.c_str());
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    {   // Render: frame 0 .. end through what the view shows (camera switches included), no UI, to UmaStudio\renders
        char lbl[48];
        // "###": the ID is "render" alone; with "##" the changing frame counter was part of it, a new button every
        // frame, so a click on it while rendering never registered (Stop did nothing, Vasya session 41)
        if (data.rendering) sprintf_s(lbl, "%s###render", data.renderStatus.c_str());
        else sprintf_s(lbl, "Render###render");
        if (MenuButton(lbl, data.rendering, h * 4.4f)) {
            if (data.rendering) act.renderCancel = true;
            else ImGui::OpenPopup("##renderpop");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(data.rendering ? "click to stop" : (data.renderStatus.empty() ? "render the animation" : data.renderStatus.c_str()));
        if (ImGui::BeginPopup("##renderpop")) {
            ImGui::TextDisabled("frame 0 to end at %.0f fps, as the view shows it", tl->fps);
            ImGui::TextDisabled("(look through a camera, or use camera markers)");
            ImGui::SetNextItemWidth(h * 9);
            const bool enter = ImGui::InputText("##rname", renderName_, sizeof renderName_, ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::Checkbox("MP4 video (with the audio track)", &renderMp4_);
            ImGui::Checkbox("PNG frames", &renderPng_);
            ImGui::Checkbox("Run the world (traffic, environment move)", &renderWorld_);
            std::string nm = renderName_;
            for (char& ch : nm) if (strchr("\\/:*?\"<>|", ch)) ch = '_';
            if ((ImGui::Button("Render", ImVec2(h * 4, 0)) || enter) && !nm.empty() && (renderPng_ || renderMp4_)) {
                act.render = nm; act.renderPng = renderPng_; act.renderMp4 = renderMp4_; act.renderWorld = renderWorld_;
                ImGui::CloseCurrentPopup();
            }
            ImGui::TextDisabled("to <game>\\UmaStudio\\renders\\<name>");
            if (!data.renderStatus.empty()) ImGui::TextDisabled("%s", data.renderStatus.c_str());
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine();
    ImGui::Button("?", ImVec2(h * 1.3f, 0));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Space  play / pause\nLeft / Right  a frame,  Shift+Left  to the start\nI  key the selection,  M  marker\n"
                          "click a key: pick,  Shift: add,  Ctrl: the range\ndrag keys: move,  Delete / X: remove,  Ctrl+C / Ctrl+V\n"
                          "right click a key / marker: its menu\nwheel: zoom,  over the names: scroll the rows\nCtrl+wheel / middle drag: pan,  Home: all");

    // the sheet
    const float labelW = h * 7, rulerH = h * 0.9f, markH = h * 0.9f, rowH = h * 0.95f;
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float sheetW = ImGui::GetContentRegionAvail().x;
    const bool audioRow = !tl->audio.empty();
    const float audioH = audioRow ? rowH * 1.5f : 0;
    const int vcam = VideoCam(data);  // the looked-through / selected camera's video: a strip to drag its start
    const float videoH = vcam >= 0 ? rowH * 1.2f : 0;
    // the rows area: its dragged height when set (Blender's area: room to spare stays empty), else its rows
    const float rowsH = timelineH_ > 0 ? std::max(rowH * rows, timelineH_) : rowH * rows;
    const float sheetH = rulerH + markH + rowH + rowsH + audioH + videoH;
    ImGui::InvisibleButton("##sheet", ImVec2(sheetW, sheetH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float x0 = o.x + labelW + h * 0.5f, x1 = o.x + sheetW - h * 0.5f;
    const float frames = float(std::max(1, endF));
    (void)frames;
    {   // the shown time window (Vasya: drag the timeline like Blender's): 0 length = all of it
        const float all = tl->end, minLen = 10 / tl->fps;
        if (viewLen_ <= 0) { viewLen_ = all; viewStart_ = 0; }
        const bool over = hov || (ImGui::IsWindowHovered() && io.MousePos.y >= o.y);
        const float tAt = viewStart_ + (io.MousePos.x - x0) / std::max(1.0f, x1 - x0) * viewLen_;
        if (over && io.MouseWheel != 0 && (io.MousePos.x < x0 - h * 0.5f || (allRows > rows && io.MousePos.x > x1)) && io.MousePos.y >= o.y + rulerH + markH) {
            rowScroll_ -= int(io.MouseWheel);  // over the row names or the scrollbar: scroll the rows
        } else if (over && io.MouseWheel != 0) {
            if (io.KeyCtrl) viewStart_ -= io.MouseWheel * viewLen_ * 0.1f;  // Ctrl+wheel: pan
            else {  // wheel: zoom around the frame under the mouse
                const float len = std::max(minLen, std::min(all * 4, viewLen_ * std::pow(0.85f, io.MouseWheel)));
                viewStart_ = tAt - (tAt - viewStart_) * len / viewLen_;
                viewLen_ = len;
            }
        }
        if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) panning_ = true;
        if (panning_) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) panning_ = false;
            else viewStart_ -= io.MouseDelta.x / std::max(1.0f, x1 - x0) * viewLen_;
        }
        if (over && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Home, false)) { viewStart_ = 0; viewLen_ = all; }
        // past either end is fine (Blender: the end frame can sit in the middle); not lost entirely
        viewStart_ = std::max(-viewLen_ * 0.9f, std::min(viewStart_, all - viewLen_ * 0.1f));
    }
    auto fx = [&](float t) { return x0 + (x1 - x0) * (t - viewStart_) / viewLen_; };
    auto xt = [&](float x) { return std::max(0.0f, std::min(tl->end, viewStart_ + (x - x0) / (x1 - x0) * viewLen_)); };
    auto shown = [&](float x) { return x >= x0 - 2 && x <= x1 + 2; };  // inside the time view (zoomed / panned)
    const float yRuler = o.y, yMark = o.y + rulerH, ySum = yMark + markH, yAudio = ySum + rowH, yVideo = yAudio + audioH, yRows = yVideo + videoH, yEnd = yRows + rowH * rows;
    // ruler: a tick step that keeps the numbers apart
    dl->AddRectFilled(ImVec2(x0 - h * 0.5f, yRuler), ImVec2(x1 + h * 0.5f, yRuler + rulerH), IM_COL32(255, 255, 255, 18), 4);
    int step = 1;
    {   // outside 0 .. end (the view may go past both, Blender): shaded
        const float xa = fx(0), xb = fx(tl->end);
        if (xa > x0) dl->AddRectFilled(ImVec2(x0, yRuler), ImVec2(std::min(xa, x1), yRuler + sheetH), IM_COL32(0, 0, 0, 90));
        if (xb < x1) dl->AddRectFilled(ImVec2(std::max(xb, x0), yRuler), ImVec2(x1, yRuler + sheetH), IM_COL32(0, 0, 0, 90));
    }
    const float shownFrames = std::max(1.0f, viewLen_ * tl->fps);
    for (int s : {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000}) { step = s; if ((x1 - x0) / shownFrames * s >= h * 1.8f) break; }
    for (int f = std::max(0, int(viewStart_ * tl->fps) / step * step); f <= endF && f <= (viewStart_ + viewLen_) * tl->fps + 1; f += step) {
        const float x = fx(float(f) / tl->fps);
        dl->AddLine(ImVec2(x, yRuler + rulerH * 0.6f), ImVec2(x, yEnd), IM_COL32(255, 255, 255, 28));
        char n[12]; sprintf_s(n, "%d", f);
        dl->AddText(ImVec2(x + 2, yRuler), IM_COL32(210, 210, 210, 255), n);
    }
    // markers (camera switches in blue, named after the camera)
    const ImVec2 mp = io.MousePos;
    int hotMarker = -1;
    for (int i = 0; i < int(tl->markers.size()); ++i) {
        const Marker& mk = tl->markers[i];
        const float x = fx(mk.t);
        if (!shown(x)) continue;
        const bool sel = i == selMarker_;
        const ImU32 col = sel ? kLime : mk.cam >= 0 ? IM_COL32(120, 200, 255, 255) : mk.uma >= 0 ? IM_COL32(255, 150, 210, 255) : IM_COL32(235, 235, 235, 255);
        dl->AddTriangleFilled(ImVec2(x - h * 0.3f, yMark + 2), ImVec2(x + h * 0.3f, yMark + 2), ImVec2(x, yMark + markH * 0.6f), col);
        dl->AddLine(ImVec2(x, yMark + markH * 0.6f), ImVec2(x, yEnd), (col & 0x00FFFFFF) | 0x50000000);
        std::string label = mk.name;
        if (mk.cam >= 0 && data.cams && mk.cam < int(data.cams->size())) label += " > " + (*data.cams)[mk.cam].name;
        dl->AddText(ImVec2(x + h * 0.35f, yMark), col, label.c_str());
        if (mp.y >= yMark && mp.y < ySum && std::fabs(mp.x - x) < h * 0.4f) hotMarker = i;
    }
    {   // the Summary row: a small grey diamond on every frame that has any key
        dl->AddRectFilled(ImVec2(o.x, ySum), ImVec2(o.x + sheetW, ySum + rowH), IM_COL32(255, 255, 255, 12), 3);
        dl->AddText(ImVec2(o.x + 4, ySum + (rowH - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(170, 170, 170, 255), "Summary");
        float last = -1;
        for (float t : summary) {
            if (std::fabs(t - last) < 0.5f / tl->fps) continue;
            last = t;
            if (!shown(fx(t))) continue;
            const float x = fx(t), cy = ySum + rowH * 0.5f, rad = rowH * 0.22f;
            const ImVec2 pts[4] = {ImVec2(x, cy - rad), ImVec2(x + rad, cy), ImVec2(x, cy + rad), ImVec2(x - rad, cy)};
            dl->AddConvexPolyFilled(pts, 4, IM_COL32(160, 160, 160, 255));
        }
    }
    if (audioRow) {  // the audio track: its waveform from where it starts (drag it to move the start)
        dl->AddRectFilled(ImVec2(o.x, yAudio), ImVec2(o.x + sheetW, yAudio + audioH), IM_COL32(60, 120, 200, 30), 3);
        dl->PushClipRect(ImVec2(o.x, yAudio), ImVec2(o.x + labelW, yAudio + audioH), true);
        dl->AddText(ImVec2(o.x + 4, yAudio + (audioH - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(140, 190, 255, 255), tl->audio.c_str());
        dl->PopClipRect();
        if (data.audioPeaks && !data.audioPeaks->empty()) {
            const std::vector<float>& pk = *data.audioPeaks;
            const float cy = yAudio + audioH * 0.5f, amp = audioH * 0.45f;
            dl->PushClipRect(ImVec2(x0, yAudio), ImVec2(x1, yAudio + audioH), true);
            for (float x = std::max(x0, fx(tl->audioOffset)); x < x1; x += 1) {
                const float ta = xt(x) - tl->audioOffset, tb = xt(x + 1) - tl->audioOffset;
                if (ta >= data.audioLength) break;
                int ia = int(ta * data.audioPeakRate), ib = std::max(ia + 1, int(tb * data.audioPeakRate));
                float v = 0;
                for (int i = std::max(0, ia); i < ib && i < int(pk.size()); ++i) v = std::max(v, pk[i]);
                dl->AddLine(ImVec2(x, cy - v * amp), ImVec2(x, cy + v * amp + 1), IM_COL32(120, 180, 255, 200));
            }
            dl->PopClipRect();
            if (!data.audioStatus.empty())  // e.g. a silent file: say it over the flat line
                dl->AddText(ImVec2(x0 + 4, yAudio + 2), IM_COL32(255, 170, 90, 255), data.audioStatus.c_str());
        } else dl->AddText(ImVec2(x0 + 4, yAudio + (audioH - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(160, 160, 160, 255),
                           data.audioStatus.empty() ? "loading..." : data.audioStatus.c_str());
    }
    if (vcam >= 0) {  // the camera's video: a strip from its start over the span it plays (drag it to move the start)
        const CamVideo& v = (*data.cams)[vcam].video;
        const PanelData::CamVideoInfo* vi = vcam < int(data.camVideo.size()) ? &data.camVideo[vcam] : nullptr;
        dl->AddRectFilled(ImVec2(o.x, yVideo), ImVec2(o.x + sheetW, yVideo + videoH), IM_COL32(200, 120, 60, 25), 3);
        const std::string nm = (*data.cams)[vcam].name + ": video";
        dl->PushClipRect(ImVec2(o.x, yVideo), ImVec2(o.x + labelW, yVideo + videoH), true);
        dl->AddText(ImVec2(o.x + 4, yVideo + (videoH - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(255, 190, 130, 255), nm.c_str());
        dl->PopClipRect();
        const float span = vi && vi->length > 0 ? CamVideoSpan(v, vi->length, tl->fps, vi->fps) : 0;
        dl->PushClipRect(ImVec2(x0, yVideo), ImVec2(x1, yVideo + videoH), true);
        const float sa = fx(v.start), sb = span > 0 ? fx(v.start + span) : x1;
        dl->AddRectFilled(ImVec2(sa, yVideo + 2), ImVec2(sb, yVideo + videoH - 2), IM_COL32(200, 120, 60, 120), 3);
        dl->AddRect(ImVec2(sa, yVideo + 2), ImVec2(sb, yVideo + videoH - 2), IM_COL32(255, 170, 100, 220), 3);
        dl->AddText(ImVec2(sa + 4, yVideo + (videoH - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(255, 255, 255, 230),
                    vi && !vi->status.empty() ? vi->status.c_str() : v.file.c_str());
        dl->PopClipRect();
    }
    // rows: key diamonds (Umas white, cameras blue-ish, lights yellow-ish names)
    int hotU = -1, hotK = -1;
    for (int u = 0; u < rows; ++u) {
        KeyRow& r = rowsV[u];
        const float y = yRows + rowH * u;
        if (r.active) dl->AddRectFilled(ImVec2(o.x, y), ImVec2(o.x + sheetW, y + rowH), IM_COL32(202, 244, 138, 22), 3);
        if (u > 0 && (r.cam == 0 || r.light == 0 || r.carHead))  // a line between the kinds
            dl->AddLine(ImVec2(o.x, y), ImVec2(o.x + sheetW, y), IM_COL32(255, 255, 255, 40));
        const ImU32 nameCol = r.active ? kLime : r.cam >= 0 ? IM_COL32(150, 210, 255, 255) : r.light >= 0 ? IM_COL32(255, 225, 140, 255) : r.car ? IM_COL32(255, 170, 90, 255) : IM_COL32(255, 255, 255, 255);
        dl->PushClipRect(ImVec2(o.x, y), ImVec2(o.x + labelW, y + rowH), true);
        const bool fold = (r.uma && !r.sub) || r.carHead;
        const bool unfolded = r.carHead ? carUnfold_ : umaUnfold_;
        dl->AddText(ImVec2(o.x + 4 + (fold ? h * 0.8f : 0), y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
                    r.sub || (r.car && !r.carHead) ? IM_COL32(190, 190, 190, 255) : nameCol, r.name.c_str());
        if (fold) {  // Blender's disclosure arrow: the channel groups below
            const float cx = o.x + 4 + h * 0.3f, cy = y + rowH * 0.5f, a = h * 0.22f;
            if (unfolded) dl->AddTriangleFilled(ImVec2(cx - a, cy - a * 0.6f), ImVec2(cx + a, cy - a * 0.6f), ImVec2(cx, cy + a * 0.7f), nameCol);
            else dl->AddTriangleFilled(ImVec2(cx - a * 0.6f, cy - a), ImVec2(cx + a * 0.7f, cy), ImVec2(cx - a * 0.6f, cy + a), nameCol);
        }
        dl->PopClipRect();
        for (int k = 0; k < r.Count(); ++k) {
            const float x = fx(r.T(k)), cy = y + rowH * 0.5f, rad = rowH * 0.3f;
            if (!shown(x)) continue;
            if (k + 1 < r.Count() && r.Interp(k) == InterpConstant)  // a hold: a bar to the next key
                dl->AddRectFilled(ImVec2(x, cy - rad * 0.35f), ImVec2(std::min(x1, fx(r.T(k + 1))), cy + rad * 0.35f), IM_COL32(255, 255, 255, 50));
            const ImU32 fill = r.Sel(k) ? IM_COL32(255, 200, 60, 255) : r.sub ? IM_COL32(190, 190, 190, 255) : IM_COL32(235, 235, 235, 255);
            const ImVec2 pts[4] = {ImVec2(x, cy - rad), ImVec2(x + rad, cy), ImVec2(x, cy + rad), ImVec2(x - rad, cy)};
            dl->AddConvexPolyFilled(pts, 4, fill);
            dl->AddPolyline(pts, 4, IM_COL32(0, 0, 0, 200), ImDrawFlags_Closed, 1.5f);
            if (std::fabs(mp.x - x) <= rad + 3 && std::fabs(mp.y - cy) <= rad + 3) { hotU = u; hotK = k; }
        }
    }
    // the rows' scrollbar, in the right margin (Vasya session 41: only the wheel over the names scrolled, nothing showed it)
    const float barW = h * 0.34f, barX = o.x + sheetW - barW, barH = rowH * rows;
    const bool bar = allRows > rows;
    const float knobH = bar ? std::max(h * 0.8f, barH * rows / allRows) : 0;
    const float knobY = bar ? yRows + (barH - knobH) * rowScroll_ / (allRows - rows) : 0;
    const bool overBar = bar && mp.x >= barX - 3 && mp.y >= yRows && mp.y < yRows + barH;
    if (bar) {
        dl->AddRectFilled(ImVec2(barX, yRows), ImVec2(barX + barW, yRows + barH), IM_COL32(255, 255, 255, 22), barW * 0.5f);
        dl->AddRectFilled(ImVec2(barX, knobY), ImVec2(barX + barW, knobY + knobH), keyDrag_ == 7 || (hov && overBar) ? kLime : IM_COL32(200, 200, 200, 150), barW * 0.5f);
    }
    // the playhead
    {
        const float x = fx(tl->playing ? std::floor(tl->time * tl->fps + 1e-4f) / tl->fps : tl->time);
        if (shown(x)) {
            dl->AddLine(ImVec2(x, yRuler), ImVec2(x, yEnd), kLime, 2);
            char n[12]; sprintf_s(n, "%d", tl->Frame(tl->time));
            const ImVec2 ts = ImGui::CalcTextSize(n);
            dl->AddRectFilled(ImVec2(x - ts.x * 0.5f - 4, yRuler), ImVec2(x + ts.x * 0.5f + 4, yRuler + rulerH), kLime, 4);
            dl->AddText(ImVec2(x - ts.x * 0.5f, yRuler), IM_COL32(0, 0, 0, 255), n);
        }
    }

    // mouse: 1 pressed on a key, 2 moving keys, 3 scrubbing, 4 moving a marker, 5 the audio, 6 the video, 7 the scrollbar
    if (hov && ImGui::IsMouseClicked(0)) {
        if (overBar) {  // beside the knob: it comes to the mouse
            keyDrag_ = 7; barGrab_ = mp.y >= knobY && mp.y < knobY + knobH ? mp.y - knobY : knobH * 0.5f;
        } else if (mp.y < yMark) { deselectKeys(); selMarker_ = -1; keyDrag_ = 3; tl->playing = false; }
        else if (mp.y >= yAudio && mp.y < yVideo && mp.x >= x0 - h * 0.5f) { keyDrag_ = 5; dragT0_ = tl->audioOffset; dragLast_ = xt(mp.x); }  // move the audio
        else if (vcam >= 0 && mp.y >= yVideo && mp.y < yRows && mp.x >= x0 - h * 0.5f) { keyDrag_ = 6; videoDragCam_ = vcam; dragT0_ = (*data.cams)[vcam].video.start; dragLast_ = xt(mp.x); }  // move the video
        else if (mp.y >= ySum && mp.y < yRows) { deselectKeys(); selMarker_ = -1; keyDrag_ = 3; tl->playing = false; }
        else if (mp.y < ySum) {
            selMarker_ = hotMarker;
            if (hotMarker >= 0) deselectKeys();
            if (hotMarker >= 0) {
                keyDrag_ = 4; dragT0_ = tl->markers[hotMarker].t; dragLast_ = xt(mp.x);
                rippleFrom_.clear();
#ifdef NFSUMA_SHOWCASE
                if (ripple_ != io.KeyAlt)  // Ripple on (Alt flips it for this drag): the later markers come along
                    for (int i = 0; i < int(tl->markers.size()); ++i)
                        if (i != hotMarker && tl->markers[i].t > dragT0_ + 1e-4f) rippleFrom_.push_back({i, tl->markers[i].t});
#endif
            }
        } else if (hotK >= 0) {
            KeyRow& r = rowsV[hotU];
            selMarker_ = -1;
            if (io.KeyCtrl && anchorRow_ >= 0) {
                // Blender's extend range: every key between the last clicked one and this one (rows and frames)
                const float ta = std::min(anchorT_, r.T(hotK)) - 1e-4f, tb = std::max(anchorT_, r.T(hotK)) + 1e-4f;
                const int ra = std::min(anchorRow_, hotU), rb = std::max(anchorRow_, hotU);
                for (int u = ra; u <= rb && u < rows; ++u)
                    for (int i = 0; i < rowsV[u].Count(); ++i) if (rowsV[u].T(i) >= ta && rowsV[u].T(i) <= tb) rowsV[u].Sel(i) = true;
            } else if (io.KeyShift) r.Sel(hotK) = !r.Sel(hotK);
            else if (!r.Sel(hotK)) { deselectKeys(); r.Sel(hotK) = true; }
            if (!io.KeyCtrl) { anchorRow_ = hotU; anchorT_ = r.T(hotK); }
            keyDrag_ = 1; dragLast_ = xt(mp.x);
        } else if (mp.x < x0 - h * 0.5f) {  // a row's name: that Uma / camera / light becomes the selection
            const int u = int((mp.y - yRows) / rowH);
            if (u >= 0 && u < rows) {
                const KeyRow& r = rowsV[u];
                if (r.uma && !r.sub && mp.x < o.x + h) umaUnfold_ = !umaUnfold_;  // the fold arrow
                else if (r.carHead && mp.x < o.x + h) carUnfold_ = !carUnfold_;
                else if (r.umaIndex >= 0 && r.umaIndex < int(data.sceneUmas.size())) act.selectUma = r.umaIndex;
                else if (r.cam >= 0) { SelectPoint(kCamPoint + r.cam); eatClick_ = true; }
                else if (r.light >= 0) { SelectPoint(kLightPoint + r.light); eatClick_ = true; }
                else if (r.car) PickCar(data, r.carIndex);
            }
        } else { deselectKeys(); selMarker_ = -1; keyDrag_ = 3; tl->playing = false; }  // empty sheet: scrub (Blender)
    }
    if (keyDrag_ && ImGui::IsMouseDown(0)) {
        if (keyDrag_ == 7) {
            if (bar && barH > knobH) rowScroll_ = std::max(0, std::min(allRows - rows, int((mp.y - barGrab_ - yRows) / (barH - knobH) * (allRows - rows) + 0.5f)));
        } else if (keyDrag_ == 3) tl->time = tl->Snap(xt(mp.x));
        else if (keyDrag_ == 5) tl->audioOffset = std::max(0.0f, tl->Snap(dragT0_ + xt(mp.x) - dragLast_));
        else if (keyDrag_ == 6) { if (videoDragCam_ >= 0 && videoDragCam_ < int(data.cams->size())) (*data.cams)[videoDragCam_].video.start = tl->Snap(dragT0_ + xt(mp.x) - dragLast_); }
        else if (keyDrag_ == 4) {
            if (selMarker_ >= 0 && selMarker_ < int(tl->markers.size())) {
                tl->markers[selMarker_].t = tl->Snap(dragT0_ + xt(mp.x) - dragLast_);
                const float moved = tl->markers[selMarker_].t - dragT0_;
                for (const auto& [i, t0] : rippleFrom_) if (i < int(tl->markers.size())) tl->markers[i].t = tl->Snap(t0 + moved);
            }
        } else {
            const float d = tl->Snap(xt(mp.x)) - tl->Snap(dragLast_);
            if (std::fabs(d) > 0.5f / tl->fps) {
                keyDrag_ = 2;
                for (KeyRow& r : rowsV)
                    if (!r.sub) for (int i = 0; i < r.Count(); ++i) if (r.Sel(i)) r.T(i) = std::max(0.0f, tl->Snap(r.T(i) + d));
                dragLast_ = xt(mp.x);
                act.keysEdited = true;
            }
        }
    }
    if (keyDrag_ && !ImGui::IsMouseDown(0)) {
        if (keyDrag_ == 2)  // dropped: sorted; a key landing on another's frame replaces it (Blender)
            for (KeyRow& r : rowsV) {
                if (r.sub) continue;
                r.Sort();
                for (int i = 1; i < r.Count();)
                    if (tl->Frame(r.T(i)) == tl->Frame(r.T(i - 1))) r.Erase(r.Sel(i) ? i - 1 : i);
                    else ++i;
            }
        keyDrag_ = 0;
    }
    // right click menus
    if (hov && ImGui::IsMouseClicked(1)) {
        if (hotK >= 0) { popKeyUma_ = hotU; popKey_ = hotK; ImGui::OpenPopup("##keymenu"); }
        else if (hotMarker >= 0) {
            selMarker_ = hotMarker;
            strncpy_s(markerName_, tl->markers[hotMarker].name.c_str(), _TRUNCATE);
            ImGui::OpenPopup("##markermenu");
        }
    }
    if (ImGui::BeginPopup("##keymenu")) {
        if (popKeyUma_ >= 0 && popKeyUma_ < rows && popKey_ >= 0 && popKey_ < rowsV[popKeyUma_].Count()) {
            KeyRow& r = rowsV[popKeyUma_];
            ImGui::TextDisabled("to the next key");
            const char* modes[3] = {"Smooth", "Linear", "Constant"};
            for (int i = 0; i < 3; ++i)
                if (ImGui::Selectable(modes[i], r.Interp(popKey_) == i)) {  // all picked keys, when this one is picked
                    if (r.Sel(popKey_)) { for (KeyRow& rr : rowsV) for (int k = 0; k < rr.Count(); ++k) if (rr.Sel(k)) rr.Interp(k) = i; }
                    else r.Interp(popKey_) = i;
                    act.keysEdited = true;
                }
            ImGui::Separator();
            if (ImGui::Selectable("Delete key")) { r.Erase(popKey_); act.keysEdited = true; }
        } else ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopup("##markermenu")) {
        if (selMarker_ >= 0 && selMarker_ < int(tl->markers.size())) {
            Marker& mk = tl->markers[selMarker_];
            ImGui::SetNextItemWidth(h * 8);
            if (ImGui::InputText("##mname", markerName_, sizeof markerName_)) mk.name = markerName_;
            ImGui::TextDisabled("camera switch (look through from here)");
            if (ImGui::Selectable("none", mk.cam < 0)) mk.cam = -1;
            if (data.cams)
                for (int c = 0; c < int(data.cams->size()); ++c)
                    if (ImGui::Selectable((*data.cams)[c].name.c_str(), mk.cam == c)) mk.cam = c;
            ImGui::Separator();
#ifdef NFSUMA_SHOWCASE
            ImGui::Separator();  // session 41: Uma switch (the active added Uma becomes the picked one from here)
            if (mk.uma >= 0) {
                std::string who = "an Uma";
                for (const auto& su : data.sceneUmas) if (su.id == mk.uma) who = su.name;
                ImGui::TextDisabled("Uma switch (%s)", who.c_str());
                if (ImGui::Selectable("Remove the Uma switch")) { mk.uma = -1; mk.outfit.clear(); act.keysEdited = true; }
            } else ImGui::TextDisabled("Uma switch: the active added Uma becomes");
            if (data.activeUma > 0 && data.activeUma < int(data.sceneUmas.size())) {
                if (ImGui::BeginChild("##switchto", ImVec2(h * 10, h * 7), ImGuiChildFlags_Borders)) {
                    static std::vector<std::pair<std::string, std::string>> az;  // A to Z for picking by name
                    if (az.size() != data.switchList.size()) { az = data.switchList; std::sort(az.begin(), az.end()); }
                    for (const auto& [n, folder] : az)
                        if (ImGui::Selectable(n.c_str(), mk.uma >= 0 && mk.outfit == folder)) {
                            mk.uma = data.sceneUmas[data.activeUma].id; mk.outfit = folder; mk.name = n;
                            strncpy_s(markerName_, n.c_str(), _TRUNCATE);
                            act.keysEdited = true;
                        }
                }
                ImGui::EndChild();
            } else ImGui::TextDisabled("(pick an added Uma first)");
#endif  // NFSUMA_SHOWCASE
            ImGui::Separator();
            if (ImGui::Selectable("Delete marker")) { tl->markers.erase(tl->markers.begin() + selMarker_); selMarker_ = -1; }
        } else ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    // the other panels keep clear of it only while it sits docked at the bottom: moved away, it does not touch them any
    // more (Vasya session 41: they were squeezed wherever it stood)
    bottomInset_ = movedPanels_.count("##timeline") ? 0 : ImGui::GetWindowSize().y + 8;
    ImGui::End();
}

PanelActions Ui::Frame(IDirect3DDevice9* dev, PoseSettings& pose, const PanelData& data) {
    PanelActions act;
    if (!ready_) return act;
    const int sel0Kind = selKind_, sel0Point = selPoint_;  // a click that changed nothing else deselects
    const std::string sel0Bone = selBone_;
    const size_t sel0Extra = extra_.size();
    ImGuiContext* prev = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_ctx);
    ImGuiIO& io = ImGui::GetIO();
    // display = the back buffer; the mouse from window client pixels into it
    float bw = 1280, bh = 720;
    IDirect3DSurface9* bb = nullptr;
    if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        D3DSURFACE_DESC d; bb->GetDesc(&d); bb->Release();
        bw = float(d.Width); bh = float(d.Height);
    }
    io.DisplaySize = ImVec2(bw, bh);
    LARGE_INTEGER q, fq; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&fq);
    io.DeltaTime = lastQpc_ ? std::max(0.001f, std::min(0.1f, float(double(q.QuadPart - lastQpc_) / double(fq.QuadPart)))) : 1.0f / 60;
    lastQpc_ = q.QuadPart;
    const bool focused = GetForegroundWindow() == wnd_;
    POINT p; GetCursorPos(&p); ScreenToClient(wnd_, &p);
    RECT rc; GetClientRect(wnd_, &rc);
    const float cw = float(std::max(1L, rc.right - rc.left)), ch = float(std::max(1L, rc.bottom - rc.top));
    // Shift while dragging a gizmo / G / R / S / roll / curl: Blender's precision, the mouse counts a tenth of its
    // motion (Vasya session 32). The panel sees a slowed cursor; it catches up with the real one when the drag ends
    {
        const float rx = p.x * bw / cw, ry = p.y * bh / ch;
        const bool dragging = move_.on || drag_.on || grab_.on || roll_.on || curl_.on;
        const bool fine = dragging && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        if (!dragging || !precisionSet_) { precisePos_[0] = rx; precisePos_[1] = ry; }
        else {
            const float k = fine ? 0.1f : 1.0f;
            precisePos_[0] += (rx - precisePrev_[0]) * k; precisePos_[1] += (ry - precisePrev_[1]) * k;
        }
        precisePrev_[0] = rx; precisePrev_[1] = ry; precisionSet_ = true;
        if (focused) io.AddMousePosEvent(precisePos_[0], precisePos_[1]);
        else io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    }
    io.AddMouseButtonEvent(0, focused && (GetAsyncKeyState(VK_LBUTTON) & 0x8000));
    // right (key / marker menus) and middle (timeline pan) too: only the left one was passed before
    io.AddMouseButtonEvent(1, focused && (GetAsyncKeyState(VK_RBUTTON) & 0x8000));
    io.AddMouseButtonEvent(2, focused && (GetAsyncKeyState(VK_MBUTTON) & 0x8000));
    io.AddKeyEvent(ImGuiMod_Ctrl, focused && (GetAsyncKeyState(VK_CONTROL) & 0x8000));
    io.AddKeyEvent(ImGuiMod_Shift, focused && (GetAsyncKeyState(VK_SHIFT) & 0x8000));
    g_collect = true;
    EnterCriticalSection(&g_lock);
    std::vector<Event> ev;
    ev.swap(g_events);
    LeaveCriticalSection(&g_lock);
    for (const Event& e : ev) {
        if (e.msg == WM_MOUSEWHEEL) io.AddMouseWheelEvent(0, float((short)HIWORD(e.w)) / WHEEL_DELTA);
        else if (e.msg == WM_CHAR) { if (e.w >= 32) io.AddInputCharacterUTF16((ImWchar16)e.w); }
        else if (ImGuiKey k = KeyOf(e.w)) io.AddKeyEvent(k, e.msg == WM_KEYDOWN);
    }
    ImGui_ImplDX9_NewFrame();
    ImGui::NewFrame();
    if (!panelsRead_) {  // dragged panel places from an earlier run: "x y name" per line
        panelsRead_ = true;
        FILE* f = nullptr;
        if (!panelFile.empty() && fopen_s(&f, panelFile.c_str(), "r") == 0 && f) {
            char line[256];
            while (fgets(line, sizeof line, f)) {
                float x, y; int at = 0;
                if (sscanf_s(line, "%f %f %n", &x, &y, &at) < 2 || at <= 0) continue;
                std::string n = line + at;
                while (!n.empty() && (n.back() == '\r' || n.back() == '\n')) n.pop_back();
                if (n == "#timeline") timelineH_ = y;
                else if (n.rfind("#size:", 0) == 0) panelSize_[n.substr(6)] = {std::max(0.0f, x), std::max(0.0f, y)};
                else if (n == "#pivot") { pivot_ = std::max(0, std::min(4, int(x))); onlyLocations_ = y != 0; }
                else if (n == "#movectl") showMoveCtl = x != 0;
                else if (n == "#pause") pauseWorld = x != 0;
                else if (!n.empty()) savedPanels_[n] = {x, y};
            }
            fclose(f);
        }
    }
    g_hoveredPrev = g_tint.hovered;
    g_tint = AnimTint();
    if (animMode_) {
        g_tint.live = &pose; g_tint.liveFk = data.fk;
        g_tint.eval = data.animEval; g_tint.keyHere = data.animKeyHere;
        g_tint.keyed = data.animKeyed; g_tint.keyedHere = data.animKeyedHere;
    }

    // CharaStudio's layout (docs/navyki/charastudio_ui.md): root column, the Uma column, one panel; the transform
    // bar at the bottom-left. One menu open per column; clicking the open one closes it.
    const float m = 16, gap = 8, h = ImGui::GetFrameHeight();
    const float rootW = h * 6.0f, colW = h * 6.0f, panelW = h * 19.0f;
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(215 / 255.f, 215 / 255.f, 215 / 255.f, 0.85f));  // buttons: light edge
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0.82f));

    // root
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::GetStyle().Colors[ImGuiCol_Separator]);
    ImGui::PopStyleColor();
    PanelPos("##root", ImVec2(m, m), ImVec2(0, 0));
    ImGui::Begin("##root", nullptr, kPanelFlags);
    if (titleFont_) ImGui::PushFont(titleFont_, ImGui::GetFontSize() * 1.3f);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Uma Studio");
    if (titleFont_) ImGui::PopFont();
    {   // Image / Animate (Vasya): Animate puts the timeline at the bottom; Ctrl+Tab switches
        const float half = (rootW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (MenuButton("Image", !animMode_, half)) animMode_ = false;
        ImGui::SameLine();
        if (MenuButton("Video", animMode_, half)) animMode_ = true;
        if (!io.WantTextInput && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) animMode_ = !animMode_;
        ImGui::Separator();
    }
    // root_ ids: 3 System (camera + system), 4 Scene; Add first. The selection's panels (Uma / camera / light)
    // are the inspector on the right, shown while something is selected (Blender's properties, Vasya)
    const RenderCam* selCam = SelectedCam();
    lights_ = data.lights;
    UseCars(data);
    const StudioLight* selLight = SelectedLight();
    // FK / IK open: the inspector stays until that tab is closed (Vasya), even with nothing picked
    inspector_ = selKind_ != SelNone || (inspector_ && (umaTab_ == 3 || umaTab_ == 4));
    if (MenuButton("Add", ImGui::IsPopupOpen("##addmenu"), rootW)) ImGui::OpenPopup("##addmenu");
    if (ImGui::BeginPopup("##addmenu")) {  // Add: an Uma (beside the active one) or a render camera (at the view)
        if (ImGui::Selectable("Camera")) pendingAddCam_ = true;
        if (ImGui::Selectable("Key light")) pendingAddLight_ = 0;
        if (ImGui::Selectable("Rim light")) pendingAddLight_ = 1;
        // Car (session 34): a stock model, render-only (no physics), at the view
        // session 35: how many more fit (Vasya went past the limit without knowing)
        char carItem[48];
        snprintf(carItem, sizeof carItem, "Car  %s   %d / %d##addcar", addCarOpen_ ? "-" : "+", data.carsAdded, data.carRoom);
        if (!data.carModels.empty() && ImGui::Selectable(carItem, addCarOpen_, ImGuiSelectableFlags_NoAutoClosePopups)) {
            addCarOpen_ = !addCarOpen_; addUmaOpen_ = false; addFilter_[0] = 0; addFocus_ = addCarOpen_;
        }
        if (addCarOpen_) {
            ImGui::SetNextItemWidth(h * 12);
            if (addFocus_) { ImGui::SetKeyboardFocusHere(); addFocus_ = false; }
            ImGui::InputTextWithHint("##addcarfilter", "filter", addFilter_, sizeof addFilter_);
            std::string f = addFilter_;
            for (char& ch : f) ch = char(std::tolower((unsigned char)ch));
            ImGui::BeginChild("##addcarlist", ImVec2(h * 12, h * 12));
            // session 35: the player's cars first ("custom:<handle>:MODEL", career, preset), then the stock models
            static const char* const kinds[][2] = {{"custom", "Customized"}, {"career", "Career"}, {"preset", "Preset"}, {"", "Stock"}};
            int no = 0;
            for (const auto& kd : kinds) {
                bool header = false;
                for (const std::string& m : data.carModels) {
                    const size_t c1 = m.find(':'), c2 = c1 == std::string::npos ? c1 : m.find(':', c1 + 1);
                    const std::string kind = c2 == std::string::npos ? std::string() : m.substr(0, c1);
                    if (kind != kd[0]) continue;
                    const std::string label = c2 == std::string::npos ? m : m.substr(c2 + 1) + "  #" + m.substr(c1 + 1, c2 - c1 - 1);
                    std::string l = std::string(kd[1]) + " " + label;
                    for (char& ch : l) ch = char(std::tolower((unsigned char)ch));
                    if (!f.empty() && l.find(f) == std::string::npos) continue;
                    if (!header) { header = true; ImGui::TextDisabled("%s", kd[1]); }
                    ImGui::PushID(no++);
                    if (data.carsAdded >= data.carRoom) ImGui::BeginDisabled();
                    if (ImGui::Selectable(label.c_str())) { pendingAddCar_ = m; ImGui::CloseCurrentPopup(); }
                    if (data.carsAdded >= data.carRoom) ImGui::EndDisabled();
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
        }
        // Uma: the list opens inside this menu (a submenu with a text field kept the focus, so the other items
        // took two clicks, Vasya)
        if (ImGui::Selectable(addUmaOpen_ ? "Uma  -" : "Uma  +", addUmaOpen_, ImGuiSelectableFlags_NoAutoClosePopups)) {
            addUmaOpen_ = !addUmaOpen_; addCarOpen_ = false; addFilter_[0] = 0; addFocus_ = addUmaOpen_;
        }
        if (addUmaOpen_) {
            ImGui::SetNextItemWidth(h * 12);
            if (addFocus_) { ImGui::SetKeyboardFocusHere(); addFocus_ = false; }
            ImGui::InputTextWithHint("##addfilter", "filter", addFilter_, sizeof addFilter_);
            std::string f = addFilter_;
            for (char& ch : f) ch = char(std::tolower((unsigned char)ch));
            ImGui::BeginChild("##addlist", ImVec2(h * 12, h * 12));
            for (const auto& [label, idx] : data.addList) {
                if (!f.empty()) {
                    std::string l = label;
                    for (char& ch : l) ch = char(std::tolower((unsigned char)ch));
                    if (l.find(f) == std::string::npos) continue;
                }
                ImGui::PushID(idx);
                if (ImGui::Selectable(label.c_str())) { pendingAddUma_ = idx; ImGui::CloseCurrentPopup(); }
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
        ImGui::EndPopup();
    }
    const char* roots[] = {"Scene", "System"};
    const int rootIds[] = {4, 3};
    for (int i = 0; i < 2; ++i)
        if (MenuButton(roots[i], root_ == rootIds[i], rootW)) root_ = root_ == rootIds[i] ? 0 : rootIds[i];
    ImGui::Separator();
    if (ImGui::Button("Screenshot (P)", ImVec2(rootW, 0))) act.screenshot = true;
    if (ImGui::Button("Close", ImVec2(rootW, 0))) { if (data.sceneDirty) confirm_ = 2; else act.close = true; }
    const ImVec2 rootEnd(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x, ImGui::GetWindowPos().y);
    ImGui::End();

    float x = rootEnd.x + gap;
    // inspector top: under the scene tree (last frame's size)
    float inspTop = m + h * 2.4f + h * 8;
    if (ImGuiWindow* w = ImGui::FindWindowByName("##scene"); w && w->WasActive) inspTop = w->Pos.y + w->Size.y + gap;
    const float inspRight = io.DisplaySize.x - m;
    if (selLight || CarSelected()) {  // a studio light / the car selected: its panel in the inspector
        PanelPos("##insp", ImVec2(inspRight, inspTop), ImVec2(1, 0));
        PanelLimits("##insp", panelW, 0, panelW, PanelMaxH());
        ImGui::Begin("##insp", nullptr, kPanelFlags);
        PanelEdges("##insp", true);
        LightPanel(data, act);
        CarPanel(data, act);
        ImGui::End();
    } else if (selCam) {  // a render camera selected: its panel in the inspector
        PanelPos("##insp", ImVec2(inspRight, inspTop), ImVec2(1, 0));
        PanelLimits("##insp", panelW, 0, panelW, PanelMaxH());
        ImGui::Begin("##insp", nullptr, kPanelFlags);
        PanelEdges("##insp", true);
        CamPanel(data, act);
        ImGui::End();
    } else if (inspector_) {  // her column at the right edge, the chosen panel to its left
        PanelPos("##uma", ImVec2(inspRight, inspTop), ImVec2(1, 0));
        ImGui::Begin("##uma", nullptr, kPanelFlags);
        {
            const bool haveAct = data.activeUma >= 0 && data.activeUma < int(data.sceneUmas.size());
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "%s", haveAct ? data.sceneUmas[data.activeUma].name.c_str() : "no Uma");
        }
        if (!data.outfits.empty()) {  // her outfit (the studio's pick; her car keeps its part)
            const char* cur = "?";
            for (const auto& [n, o] : data.outfits) if (o == data.outfit) cur = n.c_str();
            ImGui::TextDisabled("Outfit");
            if (MenuButton(cur, ImGui::IsPopupOpen("##outfits"), colW)) ImGui::OpenPopup("##outfits");
            if (ImGui::BeginPopup("##outfits")) {
                for (const auto& [n, o] : data.outfits)
                    if (ImGui::Selectable(n.c_str(), o == data.outfit) && o != data.outfit) pendingOutfit_ = o;
                ImGui::EndPopup();
            }
            ImGui::Separator();
        }
        // CharaStudio's character column: FK and IK are separate panels (MPCharCtrl fkInfo / ikInfo)
        const char* tabs[] = {"Motion clips", "Face", "FK", "IK", "Hands", "Pose"};  // Hands: CharaStudio's handInfo
        for (int i = 0; i < 6; ++i)
            if (MenuButton(tabs[i], umaTab_ == i + 1, colW)) umaTab_ = umaTab_ == i + 1 ? 0 : i + 1;
        const float colLeft = ImGui::GetWindowPos().x - gap;
        ImGui::End();
        if (umaTab_ >= 1 && umaTab_ <= 6) {
            PanelPos("##panel", ImVec2(colLeft, inspTop), ImVec2(1, 0));
            PanelLimits("##panel", panelW, 0, panelW, PanelMaxH());
            ImGui::Begin("##panel", nullptr, kPanelFlags);
            PanelEdges("##panel", true);
            if (umaTab_ == 1) {
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Motion clips");
                {   // what she plays: one pick of three (UI pass, Vasya session 39; were two checkboxes that turned
                    // each other off). Each chip takes its own field's key colour (tpose / clipOn).
                    const int cur = pose.tpose ? 2 : pose.clipOn ? 1 : 0;
                    static const char* const plays[3] = {"Game idle", "Own clip", "T-pose"};
                    static const char* const tips[3] = {"the game's own idle, as in the menus", "the clip picked below",
                                                        "the bind pose, no clip"};
                    const float cw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
                    for (int i = 0; i < 3; ++i) {
                        if (i) ImGui::SameLine();
                        AnimField af(i == 2 ? static_cast<const void*>(&pose.tpose) : &pose.clipOn, sizeof(bool));
                        if (MenuButton(plays[i], cur == i, cw)) { pose.tpose = i == 2; pose.clipOn = i == 1; }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tips[i]);
                    }
                }
                for (int g = 0; g < 8; ++g) {  // group tabs, wrapped
                    if (g) {
                        const float next = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x +
                                           ImGui::CalcTextSize(kGroups[g]).x + ImGui::GetStyle().FramePadding.x * 2;
                        if (next < ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
                    }
                    if (MenuButton(kGroups[g], clipGroup_ == g, 0)) clipGroup_ = g;
                }
                ImGui::SetNextItemWidth(-1);
                ImGui::InputTextWithHint("##filter", "filter (e.g. hello, run05)", filter_, sizeof filter_);
                if (data.clips && ImGui::BeginListBox("##clips", ImVec2(-1, ListHeight(10)))) {
                    for (const std::string& c : *data.clips) {
                        if (!Contains(c, filter_) || (clipGroup_ && GroupOf(c) != clipGroup_)) continue;
                        const bool sel = c == pose.clipFile;
                        std::string shown = c.size() > 8 && c.compare(c.size() - 8, 8, ".umaanim") == 0 ? c.substr(0, c.size() - 8) : c;
                        if (shown.find(':') != std::string::npos) shown = "[mine] " + shown.substr(shown.find_last_of('\\') + 1);  // exported (UmaStudio\clips)
                        if (ImGui::Selectable((shown + "##" + c).c_str(), sel)) {
                            pose.clipFile = c; pose.time = 0; pose.clipOn = true; pose.playing = true; pose.tpose = false;
                        }
                    }
                    ImGui::EndListBox();
                }
                if (pose.clipOn && data.clipLength > 0) {
                    if (MenuButton(pose.playing ? "Pause" : "Play", pose.playing, h * 3)) pose.playing = !pose.playing;  // as the timeline's
                    ImGui::SameLine();
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("frame %d / %d", int(pose.time * 30 + 0.5f), int(data.clipLength * 30 + 0.5f));
                    if (Ug2Slider("Time", &pose.time, 0, data.clipLength, "%.2f s", 1.0f / 30)) pose.playing = false;
                    static const float one = 1;
                    Ug2Slider("Speed", &pose.speed, 0, 2, "%.2f x", 0.05f, &one);
                }
            } else if (umaTab_ == 3) {
                KinematicsPanel(pose, data, act);
            } else if (umaTab_ == 4) {
                IkSection(pose, act);
            } else if (umaTab_ == 5) {
                HandsPanel(data);
            } else if (umaTab_ == 6) {
                PosePanel(data, act);
            } else {
                FacePanel(pose, data);
            }
            ImGui::End();
        }
    }
    if (root_ == 4) {  // Scene (CharaStudio's scene save / load list): every Uma, her pose, the view
        PanelPos("##panel2", ImVec2(x, m), ImVec2(0, 0));
        PanelLimits("##panel2", panelW, 0, panelW, PanelMaxH());
        ImGui::Begin("##panel2", nullptr, kPanelFlags);
        PanelEdges("##panel2", true);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Scene");
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - h * 4.9f);
        // after a load / New: the scene worked on (loading Autosave gives the scene it autosaved, not "Autosave": an
        // Overwrite then went to Autosave and the real scene stayed old, Vasya session 41)
        if (data.sceneNameSerial != sceneNameSeen_) { sceneNameSeen_ = data.sceneNameSerial; strncpy_s(sceneName_, data.sceneName.c_str(), _TRUNCATE); }
        ImGui::InputTextWithHint("##scenename", "scene name", sceneName_, sizeof sceneName_);
        ImGui::SameLine();
        std::string nm = sceneName_;
        for (char& ch : nm) if (strchr("\\/:*?\"<>|", ch)) ch = '_';
        if (nm.empty()) ImGui::BeginDisabled();
        bool exists = false;
        for (const auto& s : data.scenes) exists |= _stricmp(s.name.c_str(), nm.c_str()) == 0;
        if (ImGui::Button(exists ? "Overwrite" : "Save", ImVec2(h * 4.5f, 0))) act.saveScene = nm;
        if (nm.empty()) ImGui::EndDisabled();
        // New: a clean scene (asks once: the current one is not saved by it)
        if (ImGui::Button("New scene", ImVec2(-1, 0))) {
            if (data.sceneDirty) confirm_ = 1;
            else { act.newScene = true; sceneName_[0] = 0; scenePick_.clear(); }
        }
        if (!data.sceneStatus.empty()) ImGui::TextDisabled("%s", data.sceneStatus.c_str());
        ImGui::Separator();
        if (data.scenes.empty()) ImGui::TextDisabled("no saved scenes");
        else {
            // CharaStudio's scene list: names on the left, the picked one's picture big on the right, its buttons under it
            const PanelData::SceneEntry* pick = nullptr;
            for (const auto& s : data.scenes) if (s.name == scenePick_) pick = &s;
            if (!pick) { pick = &data.scenes.front(); scenePick_ = pick->name; }
            const float listW = h * 6.5f, sp = ImGui::GetStyle().ItemSpacing.x;
            const float pw = std::max(h * 4, ImGui::GetContentRegionAvail().x - listW - sp), ph = pw * 9 / 16;
            const float listH = std::max(ph + h * 1.4f, std::min(io.DisplaySize.y * 0.5f, h * 1.1f * float(data.scenes.size()) + 8));
            ImGui::BeginChild("##scenes", ImVec2(listW, listH), ImGuiChildFlags_Borders);
            for (const auto& s : data.scenes) {
                ImGui::PushID(s.name.c_str());
                if (ImGui::Selectable(s.name.c_str(), s.name == scenePick_, ImGuiSelectableFlags_AllowDoubleClick)) {
                    scenePick_ = s.name; sceneDelete_.clear();
                    if (ImGui::IsMouseDoubleClicked(0)) act.loadScene = s.name;  // the name box: the scene's own name (an Autosave's origin), below
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginGroup();
            if (pick->thumb) ImGui::Image(ImTextureRef(ImTextureID(reinterpret_cast<uintptr_t>(pick->thumb))), ImVec2(pw, ph));
            else { ImGui::Dummy(ImVec2(pw, ph)); }
            const float bw = (pw - sp) * 0.5f;
            if (ImGui::Button("Load", ImVec2(bw, 0))) act.loadScene = pick->name;
            ImGui::SameLine();
            const bool armed = sceneDelete_ == pick->name;
            if (ImGui::Button(armed ? "Sure?" : "Delete", ImVec2(bw, 0))) {
                if (armed) { act.deleteScene = pick->name; sceneDelete_.clear(); scenePick_.clear(); } else sceneDelete_ = pick->name;
            }
            ImGui::EndGroup();
        }
        ImGui::End();
    } else if (root_ == 3) {
        PanelPos("##panel2", ImVec2(x, m), ImVec2(0, 0));
        PanelLimits("##panel2", panelW, 0, panelW, PanelMaxH());
        ImGui::Begin("##panel2", nullptr, kPanelFlags);
        PanelEdges("##panel2", true);
        {   // camera, then system (one panel, Vasya)
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Camera");
            { bool fc = data.freeCamera; if (ImGui::Checkbox("Free camera", &fc)) act.toggleCamera = true; }  // on/off = checkbox (UI pass)
            if (data.moveSpeed) { static const float four = 4; Ug2Slider("Speed", data.moveSpeed, 0.5f, 20, "%.1f m/s", 0.5f, &four); }
            if (data.nearAuto) {
                AnimCheckbox("Auto near clip", data.nearAuto);
                if (*data.nearAuto) { ImGui::SameLine(); ImGui::TextDisabled("now %.2f m (game 0.50)", data.nearNow); }
            }
            if (data.nearClip && data.nearAuto && !*data.nearAuto) { static const float n0 = 0.05f; Ug2Slider("Near clip", data.nearClip, 0.01f, 1.0f, "%.2f m", 0.01f, &n0); }
            if (MenuButton("Orbit", !data.fly, h * 4)) { if (data.fly) act.toggleFly = true; }
            ImGui::SameLine();
            if (MenuButton("Fly", data.fly, h * 4)) { if (!data.fly) act.toggleFly = true; }
            ImGui::SameLine();
            ImGui::TextDisabled("~ toggles");
            if (data.fly) {
                ImGui::TextDisabled("right mouse: look   W A S D: move");
                ImGui::TextDisabled("Q / E: down / up   wheel: speed   Shift fast, Ctrl slow");
            } else {
                ImGui::TextDisabled("middle mouse: orbit   Shift + middle: pan");
                ImGui::TextDisabled("wheel: zoom   F: focus the selection");
            }
            if (!animMode_) ImGui::TextDisabled("slots at the bottom: Save, then a number");
            else {  // Animate mode: the slots live here (the bottom is the timeline)
                ImGui::TextDisabled("view slots: Save, then a number");
                if (MenuButton(saveMode_ ? "Save: pick" : "Save", saveMode_, h * 4.2f)) saveMode_ = !saveMode_;
                for (int i = 0; i < 10; ++i) {
                    if (i % 5) ImGui::SameLine();
                    const bool used = (data.slotsUsed >> i) & 1;
                    char l[8]; sprintf_s(l, "%d", i + 1);
                    ImGui::PushStyleColor(ImGuiCol_Text, used ? ImVec4(1, 1, 1, 1) : ImVec4(0.5f, 0.5f, 0.5f, 1));
                    if (ImGui::Button(l, ImVec2(h * 1.6f, 0))) {
                        if (saveMode_) { act.storeSlot = i; saveMode_ = false; }
                        else if (used) act.recallSlot = i;
                    }
                    ImGui::PopStyleColor();
                }
            }
            ImGui::Separator();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "System");
            if (ImGui::Button("Screenshot (P)", ImVec2(h * 8, 0))) act.screenshot = true;
            if (!data.lastShot.empty()) ImGui::TextDisabled("saved %s", data.lastShot.c_str());
            ImGui::TextDisabled("to <game>\\Screenshots");
            ImGui::Separator();
            if (data.renderMode) {  // her shading (the same modes as F7 / [Render] Mode)
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Render mode");
                const char* modes[4] = {"1 Game lit", "2 Game unlit", "3 Toon", "4 Toon + road light"};
                for (int i = 0; i < 4; ++i) {
                    if (i % 2) ImGui::SameLine();
                    if (MenuButton(modes[i], *data.renderMode == i + 1, h * 8.5f)) *data.renderMode = i + 1;
                }
                ImGui::Separator();
            }
            if (ImGui::Checkbox("Move Controller box", &showMoveCtl)) SavePanels();
            if (ImGui::Checkbox("Pause world", &pauseWorld)) SavePanels();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stop the game while the studio is open (traffic, menu animations). Game input is blocked either way.");
            if (ImGui::Button("Reset panel places", ImVec2(h * 8, 0))) { movedPanels_.clear(); savedPanels_.clear(); panelSize_.clear(); timelineH_ = 0; SavePanels(); }
            ImGui::TextDisabled("drag a panel by its empty space to move it");
            ImGui::Separator();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Face key names");
            if (MenuButton("English", englishNames_, h * 5)) englishNames_ = true;
            ImGui::SameLine();
            if (MenuButton("Game's (romaji)", !englishNames_, h * 7)) englishNames_ = false;
            ImGui::Separator();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Undo");
            {
                char l[48];
                sprintf_s(l, "Undo (%zu)", data.undoSteps);
                if (ImGui::Button(l, ImVec2(h * 6, 0))) act.undo = true;
                ImGui::SameLine();
                sprintf_s(l, "Redo (%zu)", data.redoSteps);
                if (ImGui::Button(l, ImVec2(h * 6, 0))) act.redo = true;
                ImGui::TextDisabled("Ctrl+Z   Ctrl+Shift+Z / Ctrl+Y");
            }
            ImGui::Separator();
            ImGui::TextDisabled("F3 studio   C camera   P shot   H panel");
        }
        ImGui::End();
    }

    CameraFrame(data);  // under every marker / gizmo
    ShotToast(data);
    eatClick_ = false;
    GrabKeys(pose, data);
    MoveGizmo(pose, data);
    LookTarget(pose, data);

    // FK bone dots on her (Kinematics open): click one to turn it (only where the panel is not)
    if ((KinematicsOpen() || (data.fk && data.fk->on)) && showBones_ && data.dots && data.fk) {  // Vasya: FK on = its bones shown
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        const ImVec2 mp = io.MousePos;
        // Rigify's FK look (our own drawing): a green circle round each bone, picked on its line (or the joint)
        int best = -1; float bestD = 7.0f * 7.0f;
        for (int i = 0; i < int(data.dots->size()); ++i) {
            const auto& d = (*data.dots)[i];
            float dd = (d.x - mp.x) * (d.x - mp.x) + (d.y - mp.y) * (d.y - mp.y);
            if (d.ringOk)
                for (int k = 0; k < 24; ++k) {
                    const float s = SegDist(mp, ImVec2(d.ring[k][0], d.ring[k][1]), ImVec2(d.ring[(k + 1) % 24][0], d.ring[(k + 1) % 24][1]));
                    dd = std::min(dd, s * s);
                }
            if (dd < bestD) { bestD = dd; best = i; }
        }
        for (int i = 0; i < int(data.dots->size()); ++i) {
            const auto& d = (*data.dots)[i];
            const bool sel = IsSelectedBone(d.bone), hot = i == best && !io.WantCaptureMouse;
            const bool posed = data.fk->bones.count(d.bone) != 0;
            const ImU32 col = sel ? (d.bone == selBone_ && selKind_ == SelBone ? kLime : kLimeDim) : hot ? IM_COL32(255, 230, 60, 255) : posed ? IM_COL32(98, 220, 46, 255) : IM_COL32(40, 160, 20, 255);
            const float th = sel || hot ? 2.6f : 1.6f;
            if (d.ringOk) {
                ImVec2 pts[24];
                for (int k = 0; k < 24; ++k) pts[k] = ImVec2(d.ring[k][0], d.ring[k][1]);
                bg->AddPolyline(pts, 24, IM_COL32(0, 0, 0, 120), ImDrawFlags_Closed, th + 2);
                bg->AddPolyline(pts, 24, col, ImDrawFlags_Closed, th);
            } else {
                bg->AddCircle(ImVec2(d.x, d.y), h * 0.3f, col, 0, th);
            }
            if (hot) bg->AddText(ImVec2(d.x + h * 0.6f, d.y - h * 0.5f), IM_COL32(255, 255, 255, 255), d.bone.c_str());
        }
        if (best >= 0 && !io.WantCaptureMouse && !drag_.on && !wantGizmo_ && !grab_.on && !eatClick_ && ImGui::IsMouseClicked(0)) SelectBone((*data.dots)[best].bone);
    }

    wantGizmo_ = false;
    FingerMasters(data);
    FootRollHandles(pose, data);
    RenderCams(data, act);
    LightIcons(data);
    CarIcons(data);
    OrientationBar(data, act);
    Toolbar();          // every selection (it was drawn with her Place panel only)
    PinnedPreview(data);
    if (selKind_ == SelBone && !selBone_.empty() && !grab_.on && !eatClick_) FingerCurl(data);
    if (selKind_ == SelBone && !selBone_.empty() && !grab_.on && !eatClick_ && !curl_.on) DrawGizmo(data);  // any panel
    if (grab_.on || eatClick_) wantGizmo_ = true;

    // Blender's view keys over the scene: middle mouse orbits around the picked bone (else her), wheel zooms, F frames
    {
        static bool mmb = false; static ImVec2 last;
        const bool down = focused && (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
        // Orbit (Blender): MMB orbits, Shift + MMB pans, wheel zooms. Fly (Unity): RMB look + W A S D in Studio,
        // the wheel sets the fly speed; MMB does nothing
        if (down && !data.fly && (mmb || !io.WantCaptureMouse)) {
            if (mmb) {
                const float dx = io.MousePos.x - last.x, dy = io.MousePos.y - last.y;
                if (io.KeyShift) { act.pan[0] = dx; act.pan[1] = dy; }
                else { act.orbit[0] = -dx * 0.006f; act.orbit[1] = -dy * 0.006f; }
            }
            mmb = true; last = io.MousePos;
        } else mmb = false;
        if (!io.WantCaptureMouse && io.MouseWheel != 0) {
            if (!data.fly) act.dolly = io.MouseWheel;
            else if (data.moveSpeed) *data.moveSpeed = std::max(0.5f, std::min(40.0f, *data.moveSpeed * std::pow(1.25f, io.MouseWheel)));
        }
        if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F, false)) act.frame = true;
        // undo / redo (Blender: Ctrl+Z, Ctrl+Shift+Z; also Ctrl+Y); not during a drag or a grab
        if (!io.WantTextInput && io.KeyCtrl && !grab_.on && !drag_.on && !move_.on) {
            if (ImGui::IsKeyPressed(ImGuiKey_Z, true)) { if (io.KeyShift) act.redo = true; else act.undo = true; }
            if (ImGui::IsKeyPressed(ImGuiKey_Y, true)) act.redo = true;
        }
    }

    // camera slots, bottom, right of the Place bar (CharaStudio: Save, then a slot stores; a slot alone recalls);
    // moved off the top so the Global / Local bar keeps one place (Vasya)
    if (animMode_) TimelinePanel(data, act, pose);
    else bottomInset_ = 0;
    if (!animMode_) {
        const float sw = h * 1.6f;
        PanelPos("##slots", ImVec2(m + h * 21.0f + gap, io.DisplaySize.y - m), ImVec2(0, 1));
        ImGui::Begin("##slots", nullptr, kPanelFlags);
        if (MenuButton(saveMode_ ? "Save: pick" : "Save", saveMode_, h * 4.2f)) saveMode_ = !saveMode_;
        for (int i = 0; i < 10; ++i) {
            ImGui::SameLine();
            const bool used = (data.slotsUsed >> i) & 1;
            char l[8]; sprintf_s(l, "%d", i + 1);
            ImGui::PushStyleColor(ImGuiCol_Text, used ? ImVec4(1, 1, 1, 1) : ImVec4(0.5f, 0.5f, 0.5f, 1));
            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.5f, 0.5f));
            if (ImGui::Button(l, ImVec2(sw, 0))) {
                if (saveMode_) { act.storeSlot = i; saveMode_ = false; }
                else if (used) act.recallSlot = i;
            }
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }
        ImGui::End();
    }

    SceneTree(pose, data, m + h * 2.4f);
    DrawSelection(data);
    SelectionKeys(pose, data);
    DrawCursor(data);
    if (selKind_ == SelUma && data.haveRoot) {
        act.haveFocus = true;
        for (int i = 0; i < 3; ++i) act.focus[i] = data.rootPos[i];
        act.focus[2] += 0.9f;
    } else if (float* p = selKind_ == SelPoint ? SelectedPoint(pose) : nullptr) {
        act.haveFocus = true;
        for (int i = 0; i < 3; ++i) act.focus[i] = p[i];
    }

    // transform bar, bottom-left (CharaStudio: Pos / Rot with def per row): only with her selected (Vasya)
    static const float zero = 0;
    if (selKind_ == SelUma) {
    const float barW = h * 20.0f;
    PanelPos("##transform", ImVec2(m, io.DisplaySize.y - m - bottomInset_), ImVec2(0, 1));
    ImGui::SetNextWindowSizeConstraints(ImVec2(barW, 0), ImVec2(barW, FLT_MAX));
    ImGui::Begin("##transform", nullptr, kPanelFlags);
    // several Umas selected: every change here goes to each of them (the fields show the active one; a drag moves
    // them all by the same amount, Turn / Size add the same change)
    std::vector<int> umaIdx;
    std::vector<PoseSettings*> umas = SelectedUmaPoses(pose, data, &umaIdx);
    const float pos0[3] = {pose.pos[0], pose.pos[1], pose.pos[2]}; float yaw0 = pose.yaw, scale0[3] = {pose.scale[0], pose.scale[1], pose.scale[2]};
    if (umas.size() > 1) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Place  +%d", int(umas.size()) - 1);
    else ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Place");
    {   // her world position: no range (the gizmo takes her anywhere on the map); drag or type
        const char* ax[3] = {"X", "Y", "Z"};
        const float fw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine();
            ImGui::SetNextItemWidth(fw);
            char l[8]; sprintf_s(l, "##p%s", ax[i]);
            char f[16]; sprintf_s(f, "%s %%.2f", ax[i]);
            const ImU32 st = FieldState(&pose.pos[i], sizeof pose.pos[i]);  // polish: Place has Blender's colours too
            if (st) ImGui::PushStyleColor(ImGuiCol_FrameBg, Tinted(st, 0.75f));
            ImGui::DragFloat(l, &pose.pos[i], 0.02f, 0, 0, f);
            if (st) ImGui::PopStyleColor();
        }
    }
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
    if (ImGui::Button("Snap to ground", ImVec2(half, 0))) for (int u : umaIdx) act.snapUmas.push_back(u);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("drop onto the road under her (G G slides along the ground)");
    ImGui::SameLine();
    // Reset place (was "Back to her car": players see no car under their Uma, and the added Umas have none; Vasya
    // session 32): the player's Uma back to her own spot, an added one to where she was added / loaded; every selected
    if (ImGui::Button("Reset place", ImVec2(-1, 0)))
        for (PoseSettings* p : umas) {
            if (!p->homeSet) { p->posSet = false; continue; }
            for (int i = 0; i < 3; ++i) p->pos[i] = p->homePos[i];
            for (int i = 0; i < 9; ++i) p->rot[i] = p->homeRot[i];
            p->yaw = 0;
        }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("back to where she started: your Uma to her own spot, an added Uma to where she was added");
    g_sliderDef = false;
    Ug2Slider("Turn", &pose.yaw, -180, 180, "%.0f deg", 5, &zero);
    // def: her whole turn back (the old Reset turn), on every selected Uma
    const bool turnDef = g_sliderDef;
    if (turnDef) for (PoseSettings* p : umas) { for (int i = 0; i < 9; ++i) p->rot[i] = p->homeRot[i]; p->yaw = 0; }
    g_sliderDef = false;
    {   // size: one number for all three (the gizmo's S scales per axis too)
        float u = pose.scale[0];
        static const float one = 1;
        if (Ug2Slider("Size", &u, 0.2f, 3, "%.2f x", 0.05f, &one) && g_sliderDef) {  // def: size 1 on every axis, every selected Uma
            for (PoseSettings* p : umas) for (int i = 0; i < 3; ++i) p->scale[i] = 1;
            for (int i = 0; i < 3; ++i) scale0[i] = 1;
        } else if (u != pose.scale[0]) {
            const float k = pose.scale[0] > 1e-4f ? u / pose.scale[0] : 1;
            for (int i = 0; i < 3; ++i) pose.scale[i] = i == 0 ? u : pose.scale[i] * k;
        }
    }
    {   // gizmo mode (G / R / S)
        const char* modes[3] = {"Move (G)", "Rotate (R)", "Scale (S)"};
        for (int i = 0; i < 3; ++i) {
            if (i) ImGui::SameLine();
            if (MenuButton(modes[i], gizmoMode_ == i, h * 5.6f)) gizmoMode_ = i;
        }
    }
    if (turnDef) yaw0 = pose.yaw;  // (already applied to each)
    for (PoseSettings* p : umas) {  // the fields' and sliders' change, onto the others
        if (p == &pose) continue;
        for (int i = 0; i < 3; ++i) p->pos[i] += pose.pos[i] - pos0[i];
        if (pose.yaw != yaw0) { p->yaw += pose.yaw - yaw0; p->yaw = std::fmod(std::fmod(p->yaw + 180, 360.0f) + 360, 360.0f) - 180; }
        for (int i = 0; i < 3; ++i) if (pose.scale[i] != scale0[i] && scale0[i] > 1e-5f) p->scale[i] *= pose.scale[i] / scale0[i];
    }
    ImGui::End();
    if (showMoveCtl) MoveController(pose, data);
    }
    ImGui::PopStyleColor(2);

    if (ImGui::IsMouseClicked(0) && !io.WantCaptureMouse && !eatClick_ && !moveWant_ && !wantGizmo_ && !grab_.on &&
        !drag_.on && !move_.on && pointDrag_ < 0 && selKind_ == sel0Kind && selPoint_ == sel0Point && selBone_ == sel0Bone && extra_.size() == sel0Extra) {
        // a body: a capsule from her root to her head, 0.25 m round; of all Umas under the cursor the one whose
        // centre line is nearest wins (overlapping Umas, Vasya: the added one was picked over hers)
        int pick = -2; float bestRel = 1.0f;  // -1 the active Uma, >= 0 another scene Uma
        auto test = [&](int id, const float* root, const float* head) {
            ImVec2 a2, b2, c3;
            if (!Project(data.vp, data.port, root, a2) || !Project(data.vp, data.port, head, b2)) return;
            const float side[3] = {head[0], head[1], head[2] + 0.25f};
            const float rad = std::max(10.0f, Project(data.vp, data.port, side, c3) ? std::fabs(c3.y - b2.y) : 20.0f);
            const float rel = SegDist(io.MousePos, a2, b2) / rad;  // 0 on the line, 1 at the edge
            if (rel < bestRel) { bestRel = rel; pick = id; }
            // her arms and legs (Vasya: only her centre was clickable): ~7 cm round each segment, at least 6 px
            const int su = id < 0 ? data.activeUma : id;
            if (su < 0 || su >= int(data.sceneUmas.size())) return;
            const auto& L = data.sceneUmas[su].limbs;
            for (size_t i = 0; i + 6 <= L.size(); i += 6) {
                ImVec2 p2, q2, e2;
                if (!Project(data.vp, data.port, &L[i], p2) || !Project(data.vp, data.port, &L[i + 3], q2)) continue;
                const float up[3] = {L[i], L[i + 1], L[i + 2] + 0.07f};
                const float r = std::max(6.0f, Project(data.vp, data.port, up, e2) ? std::fabs(e2.y - p2.y) : 8.0f);
                const float rl = SegDist(io.MousePos, p2, q2) / r;
                if (rl < bestRel) { bestRel = rl; pick = id; }
            }
        };
        if (data.haveView && data.haveRoot) test(-1, data.rootPos, data.headPos);
        if (data.haveView)
            for (int u = 0; u < int(data.sceneUmas.size()); ++u)
                if (u != data.activeUma && data.sceneUmas[u].haveRoot) test(u, data.sceneUmas[u].root, data.sceneUmas[u].head);
        if (pick == -1) SelectUma();
        else if (pick >= 0) SelectOtherUma(pick);
        else { box_.on = true; box_.ax = io.MousePos.x; box_.ay = io.MousePos.y; }  // nothing hit: a box select or, without a drag, deselect
    }
    BoxSelect(pose, data);
    if (pickedUma_ >= 0) { pendingSelectUma_ = pickedUma_; pickedUma_ = -1; selKind_ = SelUma; }  // she, alone, the active one
    if (pendingSelectUma_ >= 0) { act.selectUma = pendingSelectUma_; pendingSelectUma_ = -1; }
    if (pendingAddUma_ >= 0) { act.addUma = pendingAddUma_; pendingAddUma_ = -1; }
    if (pendingOutfit_ >= 0) { act.changeOutfit = pendingOutfit_; pendingOutfit_ = -1; }
    if (pendingAddCam_) { act.addCam = true; pendingAddCam_ = false; }
    for (int u : snapReq_) act.slideUmas.push_back(u);
    snapReq_.clear();
    if (pendingAddLight_ >= 0) { act.addLight = pendingAddLight_; pendingAddLight_ = -1; }
    if (!pendingAddCar_.empty()) { act.addCar = pendingAddCar_; pendingAddCar_.clear(); }
    const bool keysSel = ateDelete_;
    ateDelete_ = false;
    // Del: everything selected that can go - added Umas, render cameras, lights (Vasya session 32: cameras did not
    // react, only an added Uma did); the player's Uma, bones and targets stay
    if (!keysSel && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        std::vector<SelItem> all = extra_;
        all.push_back(SelItem{selKind_, selKind_ == SelUma ? data.activeUma : selPoint_, selBone_});
        for (const SelItem& it : all) {
            if (it.kind == SelUma && it.point > 0) act.deleteUmas.push_back(it.point);
            else if (it.kind == SelPoint && it.point == kCarPoint && car_ && !car_->model.empty()) act.deleteCars.push_back(activeCar_);
            else if (it.kind == SelPoint && it.point >= kLightPoint) act.deleteLights.push_back(it.point - kLightPoint);
            else if (it.kind == SelPoint && it.point >= kCamPoint) act.deleteCams.push_back(it.point - kCamPoint);
        }
        if (!act.deleteUmas.empty() || !act.deleteLights.empty() || !act.deleteCams.empty() || !act.deleteCars.empty()) ClearSelection();
    }
    g_guardClose = data.sceneDirty;
    if (g_closeRequested) { g_closeRequested = false; confirm_ = 3; }
    if (data.askClose) confirm_ = 2;
    dirtyNow_ = data.sceneDirty;
    ConfirmPopup(act);
    if (!warning_.empty()) {  // a message with OK (session 33: the scene was saved with another player)
        if (!ImGui::IsPopupOpen("##warn")) ImGui::OpenPopup("##warn");
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(ImGui::GetFrameHeight() * 22, 0));
        if (ImGui::BeginPopupModal("##warn", nullptr, kPanelFlags | ImGuiWindowFlags_NoMove)) {
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kLime), "Scene loaded with another player");
            ImGui::TextWrapped("%s", warning_.c_str());
            if (ImGui::Button("OK", ImVec2(-1, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                warning_.clear(); ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    if (act.insertKey) {  // keying rework: I keys the hovered field's channel, else the selection's, else every channel
        const std::string hov = !g_tint.hovered.empty() ? g_tint.hovered : g_hoveredPrev;
        act.keyChannels.clear();
        if (!hov.empty() && io.WantCaptureMouse) act.keyChannels.push_back(hov);
        else act.keyChannels = SelectionChannels();
    }
    const ImGuiWindow* mw = ImGui::GetCurrentContext()->MovingWindow;
    if (mw) movedPanels_.insert(mw->Name);
    if (wasMoving_ && !mw) SavePanels();  // a drag ended: kept for the next run
    wasMoving_ = mw != nullptr;
    wantMouse_ = io.WantCaptureMouse || wantGizmo_ || moveWant_;
    wantKeys_ = io.WantTextInput;
    ImGui::EndFrame();
    ImGui::Render();
    if (!gameFont_) SlantGlyphs(ImGui::GetDrawData());  // the game font is italic already
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    ImGui::SetCurrentContext(prev);
    return act;
}

// Blender's selection keys over the scene: A selects all (bones with a bone active, else her, her targets, cameras,
// lights), Alt+A none; Shift + right click puts the 3D cursor on the ground under the mouse (at her feet's height)
void Ui::SelectionKeys(PoseSettings& pose, const PanelData& data) {
    ImGuiIO& io = ImGui::GetIO();
    if (cursorToSel_) {
        cursorToSel_ = false;
        const int pv = pivot_; pivot_ = PivotMedian;
        float c[3];
        bool ok = PivotPoint(pose, data, c);
        if (!ok && selKind_ == SelBone && data.gizmo.on) { for (int i = 0; i < 3; ++i) c[i] = data.gizmo.c[i]; ok = true; }
        pivot_ = pv;
        if (ok) { for (int i = 0; i < 3; ++i) cursor_[i] = c[i]; cursorSet_ = true; }
    }
    if (data.haveView && io.KeyShift && !io.WantCaptureMouse && ImGui::IsMouseReleased(1) && io.MouseDragMaxDistanceSqr[1] < 36) {
        // what is under the mouse (Blender snaps the cursor to the surface; we have no depth, so): a bone joint, a
        // target / camera / light, an Uma's body (the nearest point of her root-head line), else the ground at her feet
        float ro[3], rd[3], g[3];
        MouseRay(data, io.MousePos, ro, rd);
        const ImVec2 mp = io.MousePos;
        bool done = false; float best = 12;
        auto take = [&](const float* w, float px) { if (px < best) { best = px; for (int i = 0; i < 3; ++i) g[i] = w[i]; done = true; } };
        if (showBones_ && data.dots)
            for (const auto& dt : *data.dots) take(dt.w, std::sqrt((dt.x - mp.x) * (dt.x - mp.x) + (dt.y - mp.y) * (dt.y - mp.y)));
        for (int id = 0; id <= 9; ++id) {
            if (!PointAlive(pose, id)) continue;
            XfRef r; ImVec2 s2;
            if (Ref(pose, data, SelItem{SelPoint, id, {}}, r) && Project(data.vp, data.port, r.at, s2))
                take(r.at, std::sqrt((s2.x - mp.x) * (s2.x - mp.x) + (s2.y - mp.y) * (s2.y - mp.y)));
        }
        if (!done) {  // an Uma's body: the closest point of her root-head line to the mouse ray
            float bestRel = 1;
            auto body = [&](const float* a, const float* b) {
                ImVec2 a2, b2, c3;
                if (!Project(data.vp, data.port, a, a2) || !Project(data.vp, data.port, b, b2)) return;
                const float side[3] = {b[0], b[1], b[2] + 0.25f};
                const float rad = std::max(10.0f, Project(data.vp, data.port, side, c3) ? std::fabs(c3.y - b2.y) : 20.0f);
                const float rel = SegDist(mp, a2, b2) / rad;
                if (rel >= bestRel) return;
                float ax[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
                const float len = std::sqrt(Dot3(ax, ax));
                if (len < 1e-4f) return;
                for (int i = 0; i < 3; ++i) ax[i] /= len;
                float q[3];
                if (!ClosestOnAxis(ro, rd, a, ax, q)) return;
                float t = (q[0] - a[0]) * ax[0] + (q[1] - a[1]) * ax[1] + (q[2] - a[2]) * ax[2];
                t = std::max(0.0f, std::min(len, t));
                for (int i = 0; i < 3; ++i) g[i] = a[i] + ax[i] * t;
                bestRel = rel; done = true;
            };
            if (data.haveRoot) body(data.rootPos, data.headPos);
            for (int u = 0; u < int(data.sceneUmas.size()); ++u)
                if (u != data.activeUma && data.sceneUmas[u].haveRoot) body(data.sceneUmas[u].root, data.sceneUmas[u].head);
        }
        if (!done) {
            const float n[3] = {0, 0, 1};
            const float p[3] = {0, 0, data.haveRoot ? data.rootPos[2] : cursorSet_ ? cursor_[2] : 0.0f};
            done = RayPlane(ro, rd, p, n, g);
        }
        if (done) { for (int i = 0; i < 3; ++i) cursor_[i] = g[i]; cursorSet_ = true; }
    }
    if (io.WantTextInput || io.WantCaptureMouse || io.KeyCtrl || move_.on || drag_.on || grab_.on || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) ||
        !ImGui::IsKeyPressed(ImGuiKey_A, false))
        return;
    if (GetAsyncKeyState(VK_MENU) & 0x8000) { ClearSelection(); return; }  // Alt+A
    if (selKind_ == SelBone) {
        if (!data.dots) return;
        for (const auto& d : *data.dots) {
            SelItem s; s.kind = SelBone; s.bone = d.bone;
            if (!IsSelected(s)) extra_.insert(extra_.begin(), s);
        }
        return;
    }
    std::vector<SelItem> all;
    if (data.haveRoot) all.push_back(SelItem{SelUma, -1, {}});
    for (int u = 0; u < int(data.sceneUmas.size()); ++u)
        if (u != data.activeUma && data.sceneUmas[u].haveRoot && !data.sceneUmas[u].loading) all.push_back(SelItem{SelUma, u, {}});
    for (int id = 0; id <= 9; ++id) if (PointAlive(pose, id)) all.push_back(SelItem{SelPoint, id, {}});
    if (cams_) for (int i = 0; i < int(cams_->size()); ++i) if (i != data.lookCam) all.push_back(SelItem{SelPoint, kCamPoint + i, {}});
    if (lights_) for (int i = 0; i < int(lights_->size()); ++i) all.push_back(SelItem{SelPoint, kLightPoint + i, {}});
    if (all.empty()) return;
    if (selKind_ == SelNone) { SetActive(all[0].kind == SelUma && all[0].point >= 0 ? SelItem{SelUma, -1, {}} : all[0]); extra_.clear(); }
    for (const SelItem& s : all) if (!IsSelected(s)) extra_.insert(extra_.begin(), s);
}

}  // namespace studio
