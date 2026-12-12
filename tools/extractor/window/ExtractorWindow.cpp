// NFS Uma Extractor: the player's window for extract.py (docs/EXTRACTOR.md "Window"; look chosen by Vasya in session
// 39: the studio's UG2 style, cleaned up, progress as the studio's slider with the text beside it).
// Win32 + D3D9 + Dear ImGui (UmaNFS/third_party/imgui) + the game's menu font (UmaNFS/studio/GameFont.cpp).
//
// It runs Python with extract.py and shows its --json events:
//   extract.py --list --json --uma <Uma> --work <build>          the Umas of the player's master.mdb and which are built
//   extract.py --json --uma <Uma> --ug2 <UG2> --work <build> --jobs N [--umas a,b]   build + install
// Python: <exe>\python\python.exe (shipped, embedded), else python.exe on PATH (developers).
// extract.py: <exe>\extractor\extract.py (shipped), else tools\extractor\extract.py above the exe (developers).
// Both can be set in UmaExtractor.ini ([Extractor] Python=, Script=), next to the exe with the remembered folders.
//
// Test switches: --shot <png> [--shot-after <s>] saves a frame and exits; --pick <id,id> picks only those Umas;
// --go presses Extract and install once the list is in; --shot-at-end takes the shot when that run has ended.
#include <windows.h>
#include <shobjidl.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>
#include "../../../UmaNFS/third_party/imgui/imgui.h"
#include "../../../UmaNFS/third_party/imgui/imgui_impl_dx9.h"
#include "../../../UmaNFS/studio/GameFont.h"
#include "Json.h"
#include "Runner.h"

namespace {
IDirect3D9* g_d3d = nullptr;
IDirect3DDevice9* g_dev = nullptr;
D3DPRESENT_PARAMETERS g_pp = {};
HWND g_wnd = nullptr;
bool g_gameFont = false;
const ImU32 kLime = IM_COL32(202, 244, 138, 255), kFrameCol = IM_COL32(197, 218, 165, 255);
const ImVec4 kRed(1, 0.42f, 0.36f, 1), kYellow(1, 0.85f, 0.4f, 1);
const float kSlant = 0.2f;
const char* const kSteps[] = {"outfits", "generic", "idles", "face", "voice", "umamat", "training", "icon", "slot"};  // extract.py STEPS
const int kStepCount = 9;

// Starts from StudioUi.cpp Ug2Style, cleaned up for a desktop window (Vasya, session 39): opaque, no outer frame,
// panels outlined, only buttons keep an outline (Btn).
void Ug2Style() {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 12; s.ChildRounding = 8; s.FrameRounding = 8; s.PopupRounding = 8;
    s.GrabRounding = 8; s.ScrollbarRounding = 6; s.TabRounding = 8;
    s.WindowBorderSize = 0; s.ChildBorderSize = 1.5f; s.FrameBorderSize = 0; s.PopupBorderSize = 2;
    s.WindowPadding = ImVec2(14, 12); s.FramePadding = ImVec2(10, 5); s.ItemSpacing = ImVec2(8, 7);
    s.GrabMinSize = 16; s.ScrollbarSize = 12;
    s.AntiAliasedLinesUseTex = false;
    const ImVec4 lime = ImGui::ColorConvertU32ToFloat4(kLime), pale = ImGui::ColorConvertU32ToFloat4(kFrameCol);
    const ImVec4 inset(52 / 255.f, 52 / 255.f, 52 / 255.f, 0.55f);
    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.02f, 0.02f, 0.02f, 1);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = ImVec4(0.04f, 0.04f, 0.04f, 1);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.6f);
    c[ImGuiCol_Border] = ImVec4(pale.x, pale.y, pale.z, 0.45f);
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = inset;
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.30f, 0.32f, 0.27f, 0.70f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.30f, 0.34f, 0.24f, 0.85f);
    c[ImGuiCol_Button] = ImVec4(0, 0, 0, 0.9f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.10f, 0.12f, 0.07f, 0.95f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.26f, 0.12f, 1);
    c[ImGuiCol_Header] = ImVec4(0.06f, 0.06f, 0.06f, 0.85f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.14f, 0.15f, 0.12f, 0.85f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.20f, 0.24f, 0.14f, 0.9f);
    c[ImGuiCol_CheckMark] = lime;
    c[ImGuiCol_CheckboxSelectedBg] = inset;
    c[ImGuiCol_Text] = ImVec4(1, 1, 1, 1);
    c[ImGuiCol_TextDisabled] = ImVec4(0.66f, 0.68f, 0.64f, 1);
    c[ImGuiCol_Separator] = ImVec4(1, 1, 1, 0.22f);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(1, 1, 1, 0.03f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(1, 1, 1, 0.10f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(1, 1, 1, 0.55f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1, 1, 1, 0.75f);
    c[ImGuiCol_ScrollbarGrabActive] = lime;
}
ImVec4 Lime() { return ImGui::ColorConvertU32ToFloat4(kLime); }

// UG2 text is italic; with the Bahnschrift fallback the glyph quads are sheared (as StudioUi's SlantGlyphs)
void SlantGlyphs(ImDrawData* dd) {
    const ImVec2 white = ImGui::GetIO().Fonts->TexUvWhitePixel;
    for (ImDrawList* dl : dd->CmdLists) {
        ImDrawVert* v = dl->VtxBuffer.Data;
        const int n = dl->VtxBuffer.Size;
        for (int i = 0; i + 3 < n;) {
            const bool glyph = (v[i].uv.x != white.x || v[i].uv.y != white.y) && v[i].pos.y == v[i + 1].pos.y &&
                               v[i + 2].pos.y == v[i + 3].pos.y && v[i].pos.x == v[i + 3].pos.x && v[i + 1].pos.x == v[i + 2].pos.x;
            if (!glyph) { ++i; continue; }
            const float base = v[i + 2].pos.y;
            for (int k = 0; k < 4; ++k) v[i + k].pos.x += (base - v[i + k].pos.y) * kSlant;
            i += 4;
        }
    }
}

// black button with a pale outline (the only outlined controls)
bool Btn(const char* label, ImVec2 size = ImVec2(0, 0), bool smallBtn = false, bool enabled = true) {
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.5f);
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(kFrameCol));
    const bool hit = smallBtn ? ImGui::SmallButton(label) : ImGui::Button(label, size);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImGui::EndDisabled();
    return hit;
}

// progress as the studio's slider (Ug2Slider), read-only: dark groove, darker green fill, white knob, text beside
void Progress(float t, const char* text, float textW) {
    const float h = ImGui::GetFrameHeight(), sp = ImGui::GetStyle().ItemSpacing.x;
    const float trackW = std::max(h * 2, ImGui::GetContentRegionAvail().x - textW - sp);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(trackW, h));
    t = std::min(1.0f, std::max(0.0f, t));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float knobR = h * 0.30f, x0 = p.x + knobR, x1 = p.x + trackW - knobR;
    const float cy = p.y + h * 0.5f, gh = h * 0.19f;
    dl->AddRectFilled(ImVec2(p.x, cy - gh), ImVec2(p.x + trackW, cy + gh), IM_COL32(20, 20, 20, 235), gh);
    const float kx = x0 + (x1 - x0) * t;
    if (kx > p.x + 2) dl->AddRectFilled(ImVec2(p.x + 1.5f, cy - gh + 1.5f), ImVec2(kx, cy + gh - 1.5f), IM_COL32(98, 190, 46, 255), gh);
    dl->AddRect(ImVec2(p.x, cy - gh), ImVec2(p.x + trackW, cy + gh), IM_COL32(110, 110, 110, 220), gh, 0, 1.5f);
    dl->AddCircleFilled(ImVec2(kx, cy), knobR, IM_COL32(20, 20, 20, 255));
    dl->AddCircleFilled(ImVec2(kx, cy), knobR * 0.72f, IM_COL32(255, 255, 255, 255));
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
}

void SectionTitle(const char* t) {
    ImGui::TextColored(Lime(), "%s", t);
    ImGui::Separator();
}

// ---------------------------------------------------------------- files and settings

std::wstring g_exeDir;
std::wstring g_ini;

bool IsFile(const std::wstring& p) { const DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
bool IsDir(const std::wstring& p) { const DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
std::wstring Join(std::wstring a, const std::wstring& b) {
    while (!a.empty() && (a.back() == L'\\' || a.back() == L'/')) a.pop_back();
    return a + L"\\" + b;
}
std::wstring Parent(std::wstring p) {
    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    const size_t at = p.find_last_of(L"\\/");
    return at == std::wstring::npos ? L"" : p.substr(0, at);
}
std::wstring Trim(std::wstring s) {
    while (!s.empty() && (s.back() == L' ' || s.back() == L'"')) s.pop_back();
    while (!s.empty() && (s.front() == L' ' || s.front() == L'"')) s.erase(0, 1);
    return s;
}

std::wstring IniGet(const wchar_t* key, const std::wstring& def = L"") {
    wchar_t buf[2048];
    GetPrivateProfileStringW(L"Extractor", key, def.c_str(), buf, 2048, g_ini.c_str());
    return buf;
}
void IniSet(const wchar_t* key, const std::wstring& v) { WritePrivateProfileStringW(L"Extractor", key, v.c_str(), g_ini.c_str()); }

// the same checks as extract.py's find_persistent / check_paths, so the window can say what is wrong before a run
std::wstring UmaProblem(const std::wstring& dir) {
    if (dir.empty()) return L"pick the Umamusume game folder (...\\steamapps\\common\\UmamusumePrettyDerby)";
    for (const std::wstring& c : {dir, Join(dir, L"Persistent"), Join(dir, L"UmamusumePrettyDerby_Data\\Persistent")})
        if (IsFile(Join(c, L"meta")) && IsFile(Join(c, L"master\\master.mdb")) && IsDir(Join(c, L"dat"))) return L"";
    return L"no Uma game data here (meta, dat\\, master\\master.mdb). Pick the Umamusume game folder; start the game once so it downloads its data";
}
std::wstring Ug2Problem(const std::wstring& dir) {
    if (dir.empty()) return L"pick the Need for Speed Underground 2 folder";
    if (!IsFile(Join(dir, L"SPEED2.EXE"))) return L"no SPEED2.EXE in this folder";
    if (!IsFile(Join(dir, L"Scripts\\NFSUma.asi"))) return L"the mod is not installed here (no Scripts\\NFSUma.asi): install it first";
    return L"";
}

// SPEED2.EXE's 4GB patch = IMAGE_FILE_LARGE_ADDRESS_AWARE (0x20) in its PE file header. 1 patched, 0 not, -1 unreadable.
// The game needs it with the Umas loaded (memory); the extractor does not, so it only warns (Vasya, session 39).
int LargeAddressAware(const std::wstring& exe) {
    HANDLE f = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return -1;
    unsigned char h[1024] = {};
    DWORD n = 0;
    ReadFile(f, h, sizeof h, &n, nullptr);
    CloseHandle(f);
    if (n < 0x40 || h[0] != 'M' || h[1] != 'Z') return -1;
    const DWORD pe = *(DWORD*)(h + 0x3C);
    if (pe + 24 > n || memcmp(h + pe, "PE\0\0", 4) != 0) return -1;
    const WORD chars = *(WORD*)(h + pe + 4 + 18);  // IMAGE_FILE_HEADER.Characteristics
    return (chars & 0x20) ? 1 : 0;
}

std::wstring FindPython() {
    std::wstring p = IniGet(L"Python");
    if (!p.empty()) return p;
    p = Join(g_exeDir, L"python\\python.exe");
    if (IsFile(p)) return p;
    wchar_t buf[MAX_PATH];
    if (SearchPathW(nullptr, L"python.exe", nullptr, MAX_PATH, buf, nullptr)) return buf;
    return L"";
}
std::wstring FindScript() {
    std::wstring p = IniGet(L"Script");
    if (!p.empty()) return p;
    p = Join(g_exeDir, L"extractor\\extract.py");
    if (IsFile(p)) return p;
    for (std::wstring d = g_exeDir; !d.empty(); d = Parent(d))
        if (IsFile(Join(d, L"tools\\extractor\\extract.py"))) return Join(d, L"tools\\extractor\\extract.py");
    return L"";
}

bool PickFolder(char* buf, size_t size, const wchar_t* title) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD opt = 0;
    dlg->GetOptions(&opt);
    dlg->SetOptions(opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(title);
    const std::wstring cur = Wide(buf);
    IShellItem* start = nullptr;
    if (IsDir(cur) && SUCCEEDED(SHCreateItemFromParsingName(cur.c_str(), nullptr, IID_PPV_ARGS(&start)))) { dlg->SetFolder(start); start->Release(); }
    bool ok = false;
    if (SUCCEEDED(dlg->Show(g_wnd))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                strncpy_s(buf, size, Utf8(path).c_str(), _TRUNCATE);
                CoTaskMemFree(path);
                ok = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

// ---------------------------------------------------------------- state

enum UmaState { NotBuilt, Built, Queued, Building, Failed, Skipped, Stopped };
struct Uma {
    int id = 0;
    std::string slot, name;
    bool on = true, built = false;
    UmaState state = NotBuilt;
    int stepIdx = -1;
    std::string step;
};
struct LogLine { std::string text; ImVec4 col; };

std::vector<Uma> g_umas;
std::vector<LogLine> g_log;
bool g_logScroll = false;
char g_umaDir[1024] = "", g_ug2Dir[1024] = "", g_workDir[1024] = "";
int g_jobs = 4;
std::set<int> g_unpicked;              // remembered between runs (UmaExtractor.ini Unpicked=)
std::set<int> g_pickOnly;              // --pick
bool g_autoGo = false, g_shotAtEnd = false, g_wentAuto = false;
std::wstring g_python, g_script;

Runner g_listRun, g_run;
bool g_listing = false, g_running = false, g_stopping = false, g_installing = false;
std::string g_listError, g_sharedPiece, g_status;  // g_status: what the run does before the Umas start
int g_total = 0, g_done = 0, g_failed = 0;
ULONGLONG g_runStart = 0, g_firstUmaStart = 0;
std::string g_listedFor;               // uma + work folder the list was made for
bool g_closeAsked = false, g_closeNow = false;

const ImVec4 kText(1, 1, 1, 1), kDim(0.66f, 0.68f, 0.64f, 1);
void Log(const std::string& t, ImVec4 c = kText) {
    g_log.push_back({t, c});
    if (g_log.size() > 4000) g_log.erase(g_log.begin(), g_log.begin() + 500);
    g_logScroll = true;
}

Uma* FindUma(int id) {
    for (auto& u : g_umas) if (u.id == id) return &u;
    return nullptr;
}

// the extracted Umas by default sit next to the program, where the player sees them (Vasya, session 39; extract.py's
// own default work\ next to it was out of sight)
std::wstring DefaultWork() { return Join(g_exeDir, L"Extracted Umas"); }

void SaveSettings() {
    IniSet(L"UmaFolder", Wide(g_umaDir));
    IniSet(L"Ug2Folder", Wide(g_ug2Dir));
    IniSet(L"BuildFolder", Wide(g_workDir));
    IniSet(L"Jobs", std::to_wstring(g_jobs));
    std::wstring un;
    for (auto& u : g_umas) if (!u.on) un += (un.empty() ? L"" : L",") + std::to_wstring(u.id);
    if (!g_umas.empty() && g_pickOnly.empty()) IniSet(L"Unpicked", un);  // --pick (tests) is not remembered
}

void LoadSettings() {
    strncpy_s(g_umaDir, Utf8(IniGet(L"UmaFolder")).c_str(), _TRUNCATE);
    strncpy_s(g_ug2Dir, Utf8(IniGet(L"Ug2Folder")).c_str(), _TRUNCATE);
    std::wstring work = IniGet(L"BuildFolder");
    if (work.empty()) work = DefaultWork();
    strncpy_s(g_workDir, Utf8(work).c_str(), _TRUNCATE);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const int def = std::max(1, std::min(6, int(si.dwNumberOfProcessors) / 2));  // extract.py's default
    g_jobs = _wtoi(IniGet(L"Jobs", std::to_wstring(def)).c_str());
    g_jobs = std::max(1, std::min(12, g_jobs));
    const std::wstring un = IniGet(L"Unpicked");
    for (size_t i = 0; i < un.size();) {
        const size_t e = un.find(L',', i);
        const int id = _wtoi(un.substr(i, e - i).c_str());
        if (id) g_unpicked.insert(id);
        if (e == std::wstring::npos) break;
        i = e + 1;
    }
}

std::wstring PyCommand(const std::vector<std::wstring>& args) {
    std::wstring cmd = ArgQuote(g_python) + L" -u " + ArgQuote(g_script);
    for (const auto& a : args) cmd += L" " + ArgQuote(a);
    return cmd;
}

void StartList() {
    if (g_listing || g_running || g_python.empty() || g_script.empty()) return;
    const std::wstring uma = Trim(Wide(g_umaDir)), work = Trim(Wide(g_workDir));
    if (!UmaProblem(uma).empty() || work.empty()) return;
    g_listedFor = Utf8(uma) + "|" + Utf8(work);
    g_listError.clear();
    std::string err;
    if (!g_listRun.Start(PyCommand({L"--list", L"--json", L"--uma", uma, L"--work", work}), Parent(g_script), &err)) {
        g_listError = err;
        return;
    }
    g_listing = true;
}

void StartRun() {
    const std::wstring uma = Trim(Wide(g_umaDir)), ug2 = Trim(Wide(g_ug2Dir)), work = Trim(Wide(g_workDir));
    std::wstring picked;
    int n = 0;
    for (auto& u : g_umas) if (u.on) { picked += (picked.empty() ? L"" : L",") + std::to_wstring(u.id); ++n; }
    std::vector<std::wstring> args = {L"--json", L"--uma", uma, L"--ug2", ug2, L"--work", work, L"--jobs", std::to_wstring(g_jobs)};
    if (n != int(g_umas.size())) { args.push_back(L"--umas"); args.push_back(picked); }
    SaveSettings();
    g_log.clear();
    std::string err;
    if (!g_run.Start(PyCommand(args), Parent(g_script), &err)) { Log(err, kRed); return; }
    g_running = true; g_stopping = false; g_installing = false;
    g_total = n; g_done = 0; g_failed = 0;
    g_runStart = GetTickCount64(); g_firstUmaStart = 0;
    g_sharedPiece.clear(); g_status = "starting";
    for (auto& u : g_umas) { u.stepIdx = -1; u.step.clear(); u.state = u.on ? Queued : (u.built ? Built : NotBuilt); }
    Log("started: " + std::to_string(n) + " Umas, " + std::to_string(g_jobs) + " at once", kDim);
}

// one line of extract.py's output
void OnRunLine(const std::string& line) {
    json::Value e;
    if (!json::Parse(line, e) || e.kind != json::Value::Obj) {  // a stray print or a traceback line
        if (!line.empty()) Log(line, kDim);
        return;
    }
    const std::string ev = e["event"].str(), text = e["text"].str(), state = e["state"].str();
    Uma* u = e["uma"].kind == json::Value::Num ? FindUma(e["uma"].num()) : nullptr;
    if (ev == "start") {
        g_total = int(e["umas"].a.size());
        std::set<int> todo;
        for (auto& v : e["umas"].a) todo.insert(v.num());
        for (auto& x : g_umas) if (x.state == Queued && !todo.count(x.id)) x.state = Skipped;
        g_status.clear();
        Log(text, kDim);
    } else if (ev == "warn") {
        if (u) u->state = Skipped;
        Log(text, kYellow);
    } else if (ev == "shared") {
        g_sharedPiece = state == "start" ? e["piece"].str() : "";
        if (state == "done") Log(text, kDim);
    } else if (ev == "uma") {
        if (!u) return;
        if (state == "start") {
            if (u->state == Failed) { --g_done; --g_failed; }  // tried again one at a time (extract.py)
            u->state = Building; u->stepIdx = -1; u->step = "starting";
            if (!g_firstUmaStart) g_firstUmaStart = GetTickCount64();
        } else if (state == "done") {
            u->state = Built; u->built = true; ++g_done;
            Log(u->name + "  built (" + std::to_string(e["s"].num()) + " s)", Lime());
        } else if (state == "fail") {
            if (u->state != Failed) { ++g_done; ++g_failed; }
            u->state = Failed; u->built = false;
            if (!text.empty() && text.find("NOT built") == std::string::npos) Log(text, kRed);
            else Log(u->name + "  NOT built", kRed);
        }
    } else if (ev == "step") {
        if (!u) return;
        const std::string step = e["step"].str();
        int idx = -1;
        for (int i = 0; i < kStepCount; ++i) if (step == kSteps[i]) idx = i;
        if (state == "start") { u->stepIdx = idx; u->step = step; }
        else if (state == "done") u->stepIdx = idx + 1;
        else if (state == "fail") Log(u->name + "  " + step + " FAILED: " + e["error"].str(), kRed);
    } else if (ev == "install") {
        g_installing = state != "done";
        if (state == "start") Log(text, kDim);
        else if (state == "done") Log(text, Lime());
        else Log(text, kDim);
    } else if (ev == "status") {
        g_status = text;
    } else if (ev == "keys") {
        Log(text, state == "cached" ? kYellow : kDim);
    } else if (ev == "end") {
        Log(text, e["ok"].truth() ? Lime() : kYellow);
    } else if (ev == "error") {
        Log(text.empty() ? e["error"].str() : text, kRed);
    } else if (!text.empty()) {
        Log(text, kDim);
    }
}

void OnListLine(const std::string& line) {
    json::Value e;
    if (!json::Parse(line, e) || e.kind != json::Value::Obj) return;
    const std::string ev = e["event"].str();
    if (ev == "error") { g_listError = e["error"].str(); return; }
    if (ev != "list") return;
    std::vector<Uma> umas;
    for (auto& v : e["umas"].a) {
        Uma u;
        u.id = v["uma"].num(); u.slot = v["slot"].str(); u.name = v["name"].str(); u.built = v["built"].truth();
        u.state = u.built ? Built : NotBuilt;
        u.on = g_pickOnly.empty() ? !g_unpicked.count(u.id) : g_pickOnly.count(u.id) != 0;
        if (Uma* old = FindUma(u.id)) u.on = old->on;  // a refresh keeps the picks made in the window
        umas.push_back(u);
    }
    g_umas = std::move(umas);
}

void Pump() {
    std::string line;
    while (g_listRun.Pop(line)) OnListLine(line);
    if (g_listing && !g_listRun.Running() && !g_listRun.Pop(line)) {
        g_listing = false;
        if (g_listRun.ExitCode() != 0 && g_listError.empty()) g_listError = "the Uma list could not be read (exit code " + std::to_string(g_listRun.ExitCode()) + ")";
    }
    while (g_run.Pop(line)) OnRunLine(line);
    if (g_running && !g_run.Running() && !g_run.Pop(line)) {
        g_running = false; g_installing = false; g_sharedPiece.clear();
        for (auto& u : g_umas)
            if (u.state == Queued || u.state == Building) u.state = g_stopping ? Stopped : (u.built ? Built : NotBuilt);
        if (g_stopping) Log("stopped. What was finished stays in the build folder; the next run goes on from there", kYellow);
        else if (g_run.ExitCode() == 2) Log("the run ended with an error (see above)", kRed);
        g_stopping = false;
        g_listedFor.clear();  // read the list again: built states from the build folder
    }
}

// ---------------------------------------------------------------- the frame

// hint: a dim line under the row saying what the folder is for (shown while nothing is wrong)
// def: the folder's default; a Default button puts it back (greyed while the folder is the default)
void FolderRow(const char* label, char* buf, size_t size, const char* id, const std::wstring& problem, const wchar_t* title,
               const char* hint = nullptr, const std::wstring* def = nullptr) {
    const float bw = 110, lw = 170, sp = ImGui::GetStyle().ItemSpacing.x;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(lw);
    ImGui::BeginDisabled(g_running);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - bw - 40 - (def ? bw + sp : 0));
    ImGui::InputText(id, buf, size);
    ImGui::SameLine();
    ImGui::TextColored(problem.empty() ? Lime() : kRed, problem.empty() ? "OK" : " ! ");
    if (!problem.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Utf8(problem).c_str());
    if (def) {
        ImGui::SameLine();
        const std::string d = Utf8(*def);
        if (Btn((std::string("Default") + id).c_str(), ImVec2(bw, 0), false, _stricmp(Utf8(Trim(Wide(buf))).c_str(), d.c_str()) != 0))
            strncpy_s(buf, size, d.c_str(), _TRUNCATE);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", d.c_str());
    }
    ImGui::SameLine();
    if (Btn((std::string("Browse") + id).c_str(), ImVec2(-1, 0))) PickFolder(buf, size, title);
    ImGui::EndDisabled();
    if (!problem.empty() && buf[0]) {
        ImGui::SetCursorPosX(lw);
        ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
        ImGui::TextColored(kRed, "%s", Utf8(problem).c_str());
        ImGui::PopTextWrapPos();
    } else if (hint) {
        ImGui::SetCursorPosX(lw);
        ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
        ImGui::TextDisabled("%s", hint);
        ImGui::PopTextWrapPos();
    }
}

void Frame() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##main", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.45f);
    ImGui::TextColored(Lime(), "NFS UMAMUSUME EXTRACTOR");
    ImGui::PopFont();
    ImGui::Spacing();

    const std::wstring umaProblem = UmaProblem(Trim(Wide(g_umaDir))), ug2Problem = Ug2Problem(Trim(Wide(g_ug2Dir)));
    FolderRow("Umamusume folder", g_umaDir, sizeof g_umaDir, "##uma", umaProblem, L"The Umamusume game folder");
    FolderRow("UG2 folder", g_ug2Dir, sizeof g_ug2Dir, "##ug2", ug2Problem, L"The Need for Speed Underground 2 folder");
    if (ug2Problem.empty()) {  // read once per folder, not every frame
        static std::wstring checked;
        static int laa = -1;
        const std::wstring exe = Join(Trim(Wide(g_ug2Dir)), L"SPEED2.EXE");
        if (exe != checked) { checked = exe; laa = LargeAddressAware(exe); }
        if (laa == 0) {
            ImGui::SetCursorPosX(170);
            ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x);
            ImGui::TextColored(kYellow, "SPEED2.EXE has no 4GB patch: the game may run out of memory with the Umas. "
                                        "Apply a 4GB patch to it (e.g. NTCore's 4GB Patch) before playing.");
            ImGui::PopTextWrapPos();
        }
    }
    // Vasya (session 39): "build folder" did not say what it is; the label says what is in it, the line what it is for
    const std::wstring defWork = DefaultWork();
    FolderRow("Extracted Umas", g_workDir, sizeof g_workDir, "##work", g_workDir[0] ? L"" : L"pick a folder to keep the extracted Umas in",
              L"Where the extracted Umas are kept",
              "The Umas are made here from your Umamusume game, then copied into UG2. Keep this folder: later runs only make what is "
              "new, and you can install into other UG2 copies without extracting again. Default: next to this program.",
              &defWork);
    // the list follows the Uma and build folders
    if (umaProblem.empty() && g_workDir[0] && !g_listing && !g_running &&
        g_listedFor != Utf8(Trim(Wide(g_umaDir))) + "|" + Utf8(Trim(Wide(g_workDir))))
        StartList();
    ImGui::Spacing();

    const float bottom = ImGui::GetFrameHeightWithSpacing() * 2 + 10;
    const float h = ImGui::GetContentRegionAvail().y - bottom;
    const float leftW = ImGui::GetContentRegionAvail().x * 0.42f;
    // ---- left: the Umas ----
    ImGui::BeginChild("umas", ImVec2(leftW, h), ImGuiChildFlags_Borders);
    int on = 0, built = 0;
    for (auto& u : g_umas) { on += u.on; built += u.built; }
    SectionTitle("UMAS");
    if (g_python.empty() || g_script.empty()) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(kRed, "%s", g_python.empty() ? "Python not found: it should be in the python folder next to this program"
                                                        : "extract.py not found: it should be in the extractor folder next to this program");
        ImGui::PopTextWrapPos();
    } else if (!umaProblem.empty()) ImGui::TextDisabled("pick the Umamusume folder first");
    else if (g_umas.empty() && g_listing) ImGui::TextDisabled("reading the Umas ...");
    else if (!g_listError.empty()) { ImGui::PushTextWrapPos(0); ImGui::TextColored(kRed, "%s", g_listError.c_str()); ImGui::PopTextWrapPos(); }
    if (!g_umas.empty()) {
        ImGui::TextDisabled("%d picked, %d built of %d", on, built, int(g_umas.size()));
        ImGui::BeginDisabled(g_running);
        if (Btn("All", ImVec2(0, 0), true)) for (auto& u : g_umas) u.on = true;
        ImGui::SameLine();
        if (Btn("None", ImVec2(0, 0), true)) for (auto& u : g_umas) u.on = false;
        ImGui::SameLine();
        if (Btn("Not built", ImVec2(0, 0), true)) for (auto& u : g_umas) u.on = !u.built;
        ImGui::EndDisabled();
        if (ImGui::BeginTable("umat", 2, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg, ImVec2(0, ImGui::GetContentRegionAvail().y))) {
            ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("state", ImGuiTableColumnFlags_WidthFixed, 110);
            for (int i = 0; i < int(g_umas.size()); ++i) {
                Uma& u = g_umas[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(i);
                ImGui::BeginDisabled(g_running);
                ImGui::Checkbox(u.name.c_str(), &u.on);
                ImGui::EndDisabled();
                ImGui::PopID();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                switch (u.state) {
                case Built: ImGui::TextColored(Lime(), "built"); break;
                case Queued: ImGui::TextDisabled("waiting"); break;
                case Building: ImGui::TextUnformatted("building"); break;
                case Failed: ImGui::TextColored(kRed, "failed"); break;
                case Skipped: ImGui::TextColored(kYellow, "not downloaded"); break;
                case Stopped: ImGui::TextColored(kYellow, "stopped"); break;
                default: ImGui::TextDisabled("not built");
                }
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    // ---- right: progress and log ----
    ImGui::BeginChild("prog", ImVec2(0, h), ImGuiChildFlags_Borders);
    SectionTitle("PROGRESS");
    if (g_running || g_done) {
        ImGui::TextUnformatted(g_running ? "All picked Umas" : "Last run");
        char t[128];
        int left = -1;
        if (g_running && g_done > 0 && g_firstUmaStart && g_total > g_done)
            left = int((GetTickCount64() - g_firstUmaStart) / 1000 * (g_total - g_done) / g_done / 60) + 1;
        if (g_installing) snprintf(t, sizeof t, "%d / %d, installing", g_done, g_total);
        else if (left > 0) snprintf(t, sizeof t, "%d / %d, about %d min left", g_done, g_total, left);
        else snprintf(t, sizeof t, "%d / %d%s", g_done, g_total, g_failed ? (", " + std::to_string(g_failed) + " failed").c_str() : "");
        Progress(g_total ? float(g_done) / g_total : 0, t, 230);
        if (g_running && !g_status.empty()) ImGui::TextDisabled("%s...", g_status.c_str());
        ImGui::Spacing();
        // the Umas being built: a list of its own, at most what leaves the log ~8 lines (8 at once squeezed it out)
        int rows = g_sharedPiece.empty() ? 0 : 1;
        for (auto& u : g_umas) rows += u.state == Building;
        const float rowH = ImGui::GetFrameHeightWithSpacing();
        const float logMin = ImGui::GetTextLineHeightWithSpacing() * 8 + ImGui::GetFrameHeightWithSpacing() * 2;
        const float listH = std::min(rows * rowH, std::max(rowH, ImGui::GetContentRegionAvail().y - logMin));
        if (rows) ImGui::BeginChild("building", ImVec2(0, listH));
        if (!g_sharedPiece.empty()) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Shared pieces");
            ImGui::SameLine(180);
            Progress(0, g_sharedPiece.c_str(), 120);
        }
        for (auto& u : g_umas) {
            if (u.state != Building) continue;
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(u.name.c_str());
            ImGui::SameLine(180);
            Progress(u.stepIdx < 0 ? 0 : float(u.stepIdx) / kStepCount, u.step.c_str(), 120);
        }
        if (rows) ImGui::EndChild();
    } else ImGui::TextDisabled("pick the Umas and press Extract and install");
    ImGui::Spacing();
    SectionTitle("LOG");
    ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_FrameStyle);
    ImGui::PushTextWrapPos(0);
    for (const auto& l : g_log) ImGui::TextColored(l.col, "%s", l.text.c_str());
    ImGui::PopTextWrapPos();
    if (g_logScroll) { ImGui::SetScrollHereY(1.0f); g_logScroll = false; }
    ImGui::EndChild();
    ImGui::EndChild();

    // ---- bottom ----
    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("At once");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(130);
    ImGui::BeginDisabled(g_running);
    if (ImGui::InputInt("##jobs", &g_jobs, 1, 1)) g_jobs = std::max(1, std::min(12, g_jobs));
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("Umas built side by side (more = faster, more memory)");
    const float gw = 260;
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - gw * 2 - ImGui::GetStyle().WindowPadding.x - 8);
    if (Btn("Stop", ImVec2(gw, 0), false, g_running && !g_stopping)) { g_stopping = true; g_run.Stop(); }
    ImGui::SameLine();
    const bool canGo = !g_running && !g_listing && umaProblem.empty() && ug2Problem.empty() && g_workDir[0] && on > 0;
    ImGui::PushStyleColor(ImGuiCol_Text, Lime());
    if (Btn("EXTRACT AND INSTALL", ImVec2(gw, 0), false, canGo) || (g_autoGo && canGo)) { g_wentAuto = g_autoGo; g_autoGo = false; StartRun(); }
    ImGui::PopStyleColor();

    // closing while a run is on asks first
    if (g_closeAsked) { ImGui::OpenPopup("Close?"); g_closeAsked = false; }
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Close?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(Lime(), "THE EXTRACTOR IS STILL RUNNING");
        ImGui::TextUnformatted("Stop it and close? What is finished stays in the build folder.");
        ImGui::Spacing();
        if (Btn("Stop and close", ImVec2(200, 0))) { g_run.Stop(); g_closeNow = true; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (Btn("Keep running", ImVec2(200, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}

// ---------------------------------------------------------------- window

ImGuiKey VkToKey(WPARAM vk) {
    switch (vk) {
    case VK_BACK: return ImGuiKey_Backspace; case VK_DELETE: return ImGuiKey_Delete; case VK_RETURN: return ImGuiKey_Enter;
    case VK_LEFT: return ImGuiKey_LeftArrow; case VK_RIGHT: return ImGuiKey_RightArrow; case VK_UP: return ImGuiKey_UpArrow;
    case VK_DOWN: return ImGuiKey_DownArrow; case VK_HOME: return ImGuiKey_Home; case VK_END: return ImGuiKey_End;
    case VK_TAB: return ImGuiKey_Tab; case VK_ESCAPE: return ImGuiKey_Escape;
    case 'A': return ImGuiKey_A; case 'C': return ImGuiKey_C; case 'V': return ImGuiKey_V; case 'X': return ImGuiKey_X;
    case 'Z': return ImGuiKey_Z; case 'Y': return ImGuiKey_Y;
    case VK_CONTROL: return ImGuiKey_LeftCtrl; case VK_SHIFT: return ImGuiKey_LeftShift;
    default: return ImGuiKey_None;
    }
}

LRESULT CALLBACK WndProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        switch (m) {
        case WM_MOUSEMOVE: io.AddMousePosEvent((float)(short)LOWORD(lp), (float)(short)HIWORD(lp)); return 0;
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: SetCapture(w); io.AddMouseButtonEvent(0, true); return 0;
        case WM_LBUTTONUP: ReleaseCapture(); io.AddMouseButtonEvent(0, false); return 0;
        case WM_RBUTTONDOWN: io.AddMouseButtonEvent(1, true); return 0;
        case WM_RBUTTONUP: io.AddMouseButtonEvent(1, false); return 0;
        case WM_MOUSEWHEEL: io.AddMouseWheelEvent(0, (float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA); return 0;
        case WM_CHAR: if (wp >= 32) io.AddInputCharacterUTF16((ImWchar16)wp); return 0;
        case WM_KEYDOWN: case WM_KEYUP: {
            const bool down = m == WM_KEYDOWN;
            if (wp == VK_CONTROL) io.AddKeyEvent(ImGuiMod_Ctrl, down);
            if (wp == VK_SHIFT) io.AddKeyEvent(ImGuiMod_Shift, down);
            const ImGuiKey k = VkToKey(wp);
            if (k != ImGuiKey_None) io.AddKeyEvent(k, down);
            return 0;
        }
        case WM_KILLFOCUS: io.AddFocusEvent(false); break;
        case WM_SETFOCUS: io.AddFocusEvent(true); break;
        case WM_GETMINMAXINFO: ((MINMAXINFO*)lp)->ptMinTrackSize = {820, 560}; return 0;
        case WM_SIZE:
            if (g_dev && wp != SIZE_MINIMIZED && LOWORD(lp) && HIWORD(lp)) {
                g_pp.BackBufferWidth = LOWORD(lp); g_pp.BackBufferHeight = HIWORD(lp);
                ImGui_ImplDX9_InvalidateDeviceObjects();
                g_dev->Reset(&g_pp);
                ImGui_ImplDX9_CreateDeviceObjects();
            }
            return 0;
        case WM_CLOSE:
            if (g_running && !g_closeNow) { g_closeAsked = true; return 0; }
            break;
        }
    }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(w, m, wp, lp);
}
}  // namespace

int main(int argc, char** argv) {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) { FILE* f; freopen_s(&f, "CONOUT$", "w", stdout); }  // test runs from a shell
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_exeDir = Parent(exe);
    g_ini = Join(g_exeDir, L"UmaExtractor.ini");
    std::string shot, fontDir = Utf8(Join(g_exeDir, L"fonts")) + "\\";
    double shotAfter = 0;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--shot" && i + 1 < argc) shot = argv[++i];
        else if (a == "--shot-after" && i + 1 < argc) shotAfter = atof(argv[++i]);
        else if (a == "--go") g_autoGo = true;
        else if (a == "--shot-at-end") g_shotAtEnd = true;
        else if (a == "--pick" && i + 1 < argc) {
            std::string s = argv[++i];
            for (size_t p = 0; p < s.size();) {
                size_t e = s.find(',', p);
                g_pickOnly.insert(atoi(s.substr(p, e - p).c_str()));
                if (e == std::string::npos) break;
                p = e + 1;
            }
        } else if (a == "--font" && i + 1 < argc) { fontDir = argv[++i]; if (fontDir.back() != '\\') fontDir += '\\'; }
    }
    g_python = FindPython();
    g_script = FindScript();
    LoadSettings();
    // UTF-8 output from Python whatever the console code page; unbuffered so progress arrives as it happens
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");
    SetEnvironmentVariableW(L"PYTHONUNBUFFERED", L"1");

    WNDCLASSEXW wc = {sizeof(wc), CS_CLASSDC, WndProc, 0, 0, GetModuleHandleW(nullptr), LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)),
                      LoadCursor(nullptr, IDC_ARROW), nullptr, nullptr, L"UmaExtractor",
                      (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0)};  // UmaExtractor.rc
    RegisterClassExW(&wc);
    // 1000 x 900: room for ~6 Umas building and the log (700 showed one building row, Vasya's rc3 test); never taller
    // than the screen's work area
    RECT wa = {0, 0, 1000, 900};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    RECT r = {0, 0, 1000, std::min(900L, wa.bottom - wa.top - 60)};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    g_wnd = CreateWindowW(wc.lpszClassName, L"NFS Umamusume Extractor", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                          r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    RECT cr;
    GetClientRect(g_wnd, &cr);
    g_d3d = Direct3DCreate9(D3D_SDK_VERSION);
    g_pp.Windowed = TRUE;
    g_pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    g_pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    g_pp.BackBufferWidth = cr.right; g_pp.BackBufferHeight = cr.bottom;
    g_pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    g_pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    if (!g_d3d || FAILED(g_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_wnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &g_pp, &g_dev))) {
        MessageBoxW(nullptr, L"Direct3D 9 device could not be made", L"NFS Umamusume Extractor", MB_ICONERROR);
        return 1;
    }
    if (shot.empty()) { ShowWindow(g_wnd, SW_SHOWDEFAULT); UpdateWindow(g_wnd); }

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    const std::string bahn = Utf8(win) + "\\Fonts\\bahnschrift.ttf";
    ImFont* f = nullptr;
    g_gameFont = studio::LoadGameFont(g_dev, fontDir + "conduit21i.png", fontDir + "conduit21i.fnt");
    const bool haveBahn = IsFile(Wide(bahn));
    if (g_gameFont) {
        f = studio::AddGameFont(io.Fonts, 22.0f);
        if (haveBahn) { ImFontConfig m; m.MergeMode = true; io.Fonts->AddFontFromFileTTF(bahn.c_str(), 20.0f, &m); }
    } else if (haveBahn) f = io.Fonts->AddFontFromFileTTF(bahn.c_str(), 20.0f);
    if (!f) io.Fonts->AddFontDefault();
    Ug2Style();
    ImGui_ImplDX9_Init(g_dev);
    printf("python %s\nscript %s\n", Utf8(g_python).c_str(), Utf8(g_script).c_str());

    const ULONGLONG t0 = GetTickCount64();
    ULONGLONG last = t0;
    MSG msg = {};
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) goto done;
        }
        if (g_closeNow && !g_run.Running()) DestroyWindow(g_wnd);
        Pump();
        const ULONGLONG now = GetTickCount64();
        io.DisplaySize = ImVec2((float)g_pp.BackBufferWidth, (float)g_pp.BackBufferHeight);
        io.DeltaTime = std::max(0.001f, (now - last) / 1000.0f);
        last = now;
        ImGui_ImplDX9_NewFrame();
        ImGui::NewFrame();
        Frame();
        ImGui::EndFrame();
        g_dev->Clear(0, nullptr, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
        if (SUCCEEDED(g_dev->BeginScene())) {
            ImGui::Render();
            if (!g_gameFont) SlantGlyphs(ImGui::GetDrawData());
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            g_dev->EndScene();
        }
        if (!shot.empty() && (now - t0) / 1000.0 >= std::max(0.2, shotAfter) && (!g_shotAtEnd || (g_wentAuto && !g_running))) {
            IDirect3DSurface9* bb = nullptr;
            g_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
            const HRESULT hr = D3DXSaveSurfaceToFileA(shot.c_str(), D3DXIFF_PNG, bb, nullptr, nullptr);
            bb->Release();
            printf("shot %s: %s\n", shot.c_str(), SUCCEEDED(hr) ? "saved" : "FAILED");
            for (auto& l : g_log) printf("log: %s\n", l.text.c_str());
            break;
        }
        const HRESULT pr = g_dev->Present(nullptr, nullptr, nullptr, nullptr);
        if (pr == D3DERR_DEVICELOST && g_dev->TestCooperativeLevel() == D3DERR_DEVICENOTRESET) {
            ImGui_ImplDX9_InvalidateDeviceObjects();
            g_dev->Reset(&g_pp);
            ImGui_ImplDX9_CreateDeviceObjects();
        }
        if (!g_running && !g_listing && shot.empty()) Sleep(10);  // idle: no need for 60 busy frames
    }
done:
    if (shot.empty()) SaveSettings();
    ImGui_ImplDX9_Shutdown();
    ImGui::DestroyContext();
    g_dev->Release();
    g_d3d->Release();
    CoUninitialize();
    return 0;
}
