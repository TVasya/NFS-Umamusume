#include "Studio.h"
#include <windows.h>
#include <d3dx9.h>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace studio {

// edge from our own last state: GetAsyncKeyState's "pressed since last call" bit is shared with every other caller
// (the game, other mods), which ate the first presses (Vasya 2026-11-21)
static bool Pressed(int vk) {
    static bool was[256];
    if (vk <= 0 || vk > 255) return false;
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool edge = down && !was[vk];
    was[vk] = down;
    return edge;
}
static bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool Studio::Update(bool focused, const float* camPos, const float* lookAt, bool typing) {
    LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f);
    float dt = lastQpc_ ? float(double(q.QuadPart - lastQpc_) / double(f.QuadPart)) : 0.0f;
    lastQpc_ = q.QuadPart;
    if (dt > 0.1f) dt = 0.1f;
    panelToggled = false;
    if (!focused) { dragging_ = false; return false; }
    if (typing) { dragging_ = false; return false; }
    const bool toggle = Pressed(keys.toggle);  // once: Pressed is an edge, a second call would miss it
    if (toggle && open_ && closeGuard) closeAsked = true;  // the panel's Unsaved changes popup decides
    else if (toggle) {
        open_ = !open_;
        if (open_ && camPos && lookAt) {  // start from where the game's camera is, looking where it looks
            for (int i = 0; i < 3; ++i) eye_[i] = camPos[i];
            const float d[3] = {lookAt[0] - camPos[0], lookAt[1] - camPos[1], lookAt[2] - camPos[2]};
            yaw_ = std::atan2(d[1], d[0]);
            pitch_ = std::atan2(d[2], std::sqrt(d[0] * d[0] + d[1] * d[1]));
        }
        printf("[Uma] studio %s\n", open_ ? "open (world frozen)" : "closed");
    }
    if (!open_) return false;
    if (Pressed(keys.camera) && !Down(VK_CONTROL)) {  // not Ctrl+C (copy keys)
        freeCam_ = !freeCam_;
        printf("[Uma] studio camera: %s\n", freeCam_ ? "free" : "game's");
    }
    const bool shot = Pressed(keys.shot);
    panelToggled = Pressed(keys.panel);
    if (Pressed(keys.fly)) { fly = !fly; printf("[Uma] studio camera: %s\n", fly ? "fly" : "orbit"); }
    if (!freeCam_ || !fly) { dragging_ = false; return shot; }  // W A S D / RMB look only in Fly
    // right mouse held: look around
    POINT p; GetCursorPos(&p);
    if (Down(VK_RBUTTON)) {
        if (dragging_) {
            yaw_ -= float(p.x - lastMouse_[0]) * mouseTurn;
            pitch_ -= float(p.y - lastMouse_[1]) * mouseTurn;
            pitch_ = std::fmax(-1.55f, std::fmin(1.55f, pitch_));
        }
        dragging_ = true;
    } else dragging_ = false;
    lastMouse_[0] = p.x; lastMouse_[1] = p.y;
    // W / S forward, A / D sideways, E / Q up / down (world up): only while RMB is held (Unity's scene view)
    if (!dragging_) return shot;
    float speed = moveSpeed * (Down(VK_SHIFT) ? 4.0f : 1.0f) * (Down(VK_CONTROL) ? 0.25f : 1.0f) * dt;
    const float fw[3] = {std::cos(yaw_) * std::cos(pitch_), std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_)};
    const float left[2] = {-std::sin(yaw_), std::cos(yaw_)};
    const float f1 = (Down('W') ? 1.f : 0.f) - (Down('S') ? 1.f : 0.f);
    const float s1 = (Down('A') ? 1.f : 0.f) - (Down('D') ? 1.f : 0.f);
    const float u1 = (Down('E') ? 1.f : 0.f) - (Down('Q') ? 1.f : 0.f);
    for (int i = 0; i < 3; ++i) eye_[i] += fw[i] * f1 * speed;
    for (int i = 0; i < 2; ++i) eye_[i] += left[i] * s1 * speed;
    eye_[2] += u1 * speed;
    return shot;
}

static float Dist3(const float* a, const float* b) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}
// look at focus from where the eye is (yaw / pitch from the direction)
static void LookAt(const float* eye, const float* focus, float& yaw, float& pitch) {
    const float d[3] = {focus[0] - eye[0], focus[1] - eye[1], focus[2] - eye[2]};
    yaw = std::atan2(d[1], d[0]);
    pitch = std::atan2(d[2], std::sqrt(d[0] * d[0] + d[1] * d[1]));
}
// Blender's default orbit: the pivot is the centre of the view at dist_ in front of the eye, so orbit and zoom never
// slide sideways and a moving bone (her motion) cannot drag the pivot; F (Frame) puts the pivot on the selection.
// The first gesture takes dist_ from the focus (picked bone, else her hip) (Vasya: the pivot drifted)
static void Fwd(float yaw, float pitch, float f[3]) {
    f[0] = std::cos(yaw) * std::cos(pitch); f[1] = std::sin(yaw) * std::cos(pitch); f[2] = std::sin(pitch);
}
void Studio::Orbit(const float focus[3], float dyaw, float dpitch) {
    if (dist_ <= 0) dist_ = std::fmax(Dist3(eye_, focus), 0.3f);
    float f[3]; Fwd(yaw_, pitch_, f);
    float piv[3]; for (int i = 0; i < 3; ++i) piv[i] = eye_[i] + f[i] * dist_;
    yaw_ += dyaw;
    pitch_ = std::fmax(-1.55f, std::fmin(1.55f, pitch_ + dpitch));
    Fwd(yaw_, pitch_, f);
    for (int i = 0; i < 3; ++i) eye_[i] = piv[i] - f[i] * dist_;
    freeCam_ = true;
}
void Studio::Pan(const float focus[3], float dx, float dy) {
    if (dist_ <= 0) dist_ = std::fmax(Dist3(eye_, focus), 0.3f);
    const float r = std::fmax(dist_, 0.3f) * 0.0015f;  // metres per pixel
    const float right[3] = {std::sin(yaw_), -std::cos(yaw_), 0};
    const float up[3] = {-std::cos(yaw_) * std::sin(pitch_), -std::sin(yaw_) * std::sin(pitch_), std::cos(pitch_)};
    for (int i = 0; i < 3; ++i) eye_[i] += (-right[i] * dx + up[i] * dy) * r;
    freeCam_ = true;
}
void Studio::Dolly(const float focus[3], float steps) {
    if (dist_ <= 0) dist_ = std::fmax(Dist3(eye_, focus), 0.3f);
    const float nr = std::fmax(0.15f, dist_ * std::pow(0.85f, steps));
    float f[3]; Fwd(yaw_, pitch_, f);
    for (int i = 0; i < 3; ++i) eye_[i] += f[i] * (dist_ - nr);  // along the view: the centre stays put
    dist_ = nr;
    freeCam_ = true;
}
void Studio::Frame(const float focus[3], float dist) {
    dist_ = dist;
    LookAt(eye_, focus, yaw_, pitch_);
    const float fw[3] = {std::cos(yaw_) * std::cos(pitch_), std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_)};
    for (int i = 0; i < 3; ++i) eye_[i] = focus[i] - fw[i] * dist;
    freeCam_ = true;
}

void Studio::Camera(float eye[3], float at[3]) const {
    const float fw[3] = {std::cos(yaw_) * std::cos(pitch_), std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_)};
    for (int i = 0; i < 3; ++i) { eye[i] = eye_[i]; at[i] = eye_[i] + fw[i]; }
}

// [Slot1] .. [Slot10]: Eye = x y z, Yaw, Pitch (radians)
void Studio::LoadSlots(const std::string& file) {
    for (int i = 0; i < 10; ++i) {
        char sec[16], b[128];
        sprintf_s(sec, "Slot%d", i + 1);
        GetPrivateProfileStringA(sec, "Eye", "", b, sizeof b, file.c_str());
        Slot& s = slots[i];
        s.used = sscanf_s(b, "%f %f %f", &s.eye[0], &s.eye[1], &s.eye[2]) == 3;
        GetPrivateProfileStringA(sec, "Yaw", "0", b, sizeof b, file.c_str()); s.yaw = float(atof(b));
        GetPrivateProfileStringA(sec, "Pitch", "0", b, sizeof b, file.c_str()); s.pitch = float(atof(b));
    }
}

void Studio::SaveSlots(const std::string& file) const {
    for (int i = 0; i < 10; ++i) {
        if (!slots[i].used) continue;
        char sec[16], b[128];
        sprintf_s(sec, "Slot%d", i + 1);
        sprintf_s(b, "%.3f %.3f %.3f", slots[i].eye[0], slots[i].eye[1], slots[i].eye[2]);
        WritePrivateProfileStringA(sec, "Eye", b, file.c_str());
        sprintf_s(b, "%.5f", slots[i].yaw); WritePrivateProfileStringA(sec, "Yaw", b, file.c_str());
        sprintf_s(b, "%.5f", slots[i].pitch); WritePrivateProfileStringA(sec, "Pitch", b, file.c_str());
    }
}

std::string SaveScreenshot(IDirect3DDevice9* dev, const std::string& dir) {
    CreateDirectoryA(dir.c_str(), nullptr);
    time_t t = time(nullptr); tm lt; localtime_s(&lt, &t);
    char name[64]; strftime(name, sizeof name, "UmaStudio_%Y%m%d_%H%M%S.png", &lt);
    return SaveScreenshotTo(dev, dir + "\\" + name);
}
// the back buffer into this PNG file (scene thumbnails); "" on failure
std::string SaveScreenshotTo(IDirect3DDevice9* dev, const std::string& file) {
    if (!dev) return "";
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return "";
    D3DSURFACE_DESC d; bb->GetDesc(&d);
    // a plain (non-multisampled) copy first: GetRenderTargetData takes no MSAA surface
    IDirect3DSurface9 *rt = nullptr, *mem = nullptr;
    std::string out;
    if (SUCCEEDED(dev->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &rt, nullptr)) &&
        SUCCEEDED(dev->StretchRect(bb, nullptr, rt, nullptr, D3DTEXF_NONE)) &&
        SUCCEEDED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &mem, nullptr)) &&
        SUCCEEDED(dev->GetRenderTargetData(rt, mem))) {
        out = file;
        D3DLOCKED_RECT lr;  // the back buffer's alpha holds UG2's depth-of-field terms (~0): opaque, or the PNG is see-through
        if (d.Format == D3DFMT_A8R8G8B8 && SUCCEEDED(mem->LockRect(&lr, nullptr, 0))) {
            for (UINT y = 0; y < d.Height; ++y) {
                BYTE* row = static_cast<BYTE*>(lr.pBits) + size_t(y) * lr.Pitch;
                for (UINT x = 0; x < d.Width; ++x) row[x * 4 + 3] = 255;
            }
            mem->UnlockRect();
        }
        if (FAILED(D3DXSaveSurfaceToFileA(out.c_str(), D3DXIFF_PNG, mem, nullptr, nullptr))) out.clear();
    }
    if (mem) mem->Release();
    if (rt) rt->Release();
    bb->Release();
    printf("[Uma] studio screenshot %s\n", out.empty() ? "FAILED" : out.c_str());
    return out;
}

}  // namespace studio
