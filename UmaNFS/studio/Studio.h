#pragma once
// Uma Studio (docs/STUDIO_PLAN.md), phase 1: open / close, a free camera, screenshots. Shared code: no game
// addresses; the game side (freezing the world, taking the camera, hiding the HUD) is behind game::Game.
#include <windows.h>
#include <d3d9.h>
#include <string>

namespace studio {

struct Keys {
    int toggle = VK_F3;   // open / close the studio (world frozen while open)
    int camera = 'C';     // our free camera on / off while open (off: the game's or another mod's camera)
    int shot = 'P';       // screenshot
    int panel = 'H';      // the panel on / off
    int fly = VK_OEM_3;   // ` / ~: camera Orbit <-> Fly ([Studio] FlyKey, 0 = none)
};

class Studio {
public:
    Keys keys;
    float moveSpeed = 4.0f;    // m/s, Shift x4, Ctrl x0.25
    float mouseTurn = 0.004f;  // rad per pixel, right mouse button held

    bool Open() const { return open_; }
    bool FreeCamera() const { return open_ && freeCam_; }
    // camera mode (docs/STUDIO_PLAN.md): Fly (Unity: RMB look + W A S D, default since session 40, Vasya) or Orbit
    // (Blender, for posing)
    bool fly = true;
    // Orbit: Shift + MMB pan by pixels; the step scales with the distance to the focus
    void Pan(const float focus[3], float dx, float dy);
    // once per frame (real time). camPos / lookAt: where the game's camera is and what it looks at (seeds the free
    // camera when the studio opens). Returns true when a screenshot was asked for this frame.
    // typing: a panel text field has the keyboard (no studio keys, no camera moves)
    bool Update(bool focused, const float* camPos, const float* lookAt, bool typing = false);
    void ToggleCamera() { freeCam_ = !freeCam_; }
    void Close() { open_ = false; }
    void ForceOpen() { open_ = true; }  // debug: Scripts\NFSUma.studiotest opens it without the key
    bool closeGuard = false;  // unsaved scene changes: the toggle key asks first (closeAsked) instead of closing
    bool closeAsked = false;
    // camera slots (CharaStudio's 1-10): the free camera's eye, yaw, pitch; saved next to the ASI (SaveSlots)
    struct Slot { bool used = false; float eye[3] = {}, yaw = 0, pitch = 0; };
    Slot slots[10];
    void StoreSlot(int i) { if (i >= 0 && i < 10) { auto& s = slots[i]; s.used = true; for (int k = 0; k < 3; ++k) s.eye[k] = eye_[k]; s.yaw = yaw_; s.pitch = pitch_; } }
    bool RecallSlot(int i) {
        if (i < 0 || i >= 10 || !slots[i].used) return false;
        for (int k = 0; k < 3; ++k) eye_[k] = slots[i].eye[k];
        yaw_ = slots[i].yaw; pitch_ = slots[i].pitch; freeCam_ = true;
        return true;
    }
    // the viewport camera as a whole (scene files)
    void GetView(float eye[3], float& yaw, float& pitch) const { for (int k = 0; k < 3; ++k) eye[k] = eye_[k]; yaw = yaw_; pitch = pitch_; }
    // the whole viewport camera, kept while looking through a render camera and put back after (Vasya)
    struct ViewState { float eye[3], yaw, pitch, dist; bool freeCam; };
    ViewState SaveView() const { ViewState v{{eye_[0], eye_[1], eye_[2]}, yaw_, pitch_, dist_, freeCam_}; return v; }
    void RestoreView(const ViewState& v) { for (int k = 0; k < 3; ++k) eye_[k] = v.eye[k]; yaw_ = v.yaw; pitch_ = v.pitch; dist_ = v.dist; freeCam_ = v.freeCam; }
    void SetView(const float eye[3], float yaw, float pitch) { for (int k = 0; k < 3; ++k) eye_[k] = eye[k]; yaw_ = yaw; pitch_ = pitch; dist_ = 0; freeCam_ = true; }
    void LoadSlots(const std::string& file);
    void SaveSlots(const std::string& file) const;
    bool panelToggled = false;  // the panel key was pressed this frame
    // Blender-style view around a point (the picked bone, else her hip): orbit by angles (rad), dolly by wheel steps
    // (+ = closer), frame = look at it from dist metres. Each turns the free camera on.
    void Orbit(const float focus[3], float dyaw, float dpitch);
    void Dolly(const float focus[3], float steps);
    void Frame(const float focus[3], float dist);
    // the free camera's eye and a point it looks at (Z up)
    void Camera(float eye[3], float at[3]) const;

private:
    bool open_ = false, freeCam_ = true;
    float eye_[3] = {}, yaw_ = 0, pitch_ = 0;
    float dist_ = 0;
public:
    // the studio camera's near clip (m); 0 = the game's 0.5 (Vasya: could not get close to her). Auto (default):
    // the game's, lowered only as the camera nears an Uma (a fixed 0.05 made her eyes z-fight and moved the fog)
    float nearClip = 0.05f;
    bool nearAuto = true;
private:  // Blender's view distance: the pivot = the view centre at this distance; 0 = take it from the focus
    long long lastQpc_ = 0;
    int lastMouse_[2] = {};
    bool dragging_ = false;
};

// The back buffer to a PNG in dir (made if missing): dir\UmaStudio_YYYYMMDD_HHMMSS.png. Returns the file or "".
std::string SaveScreenshot(IDirect3DDevice9* dev, const std::string& dir);
std::string SaveScreenshotTo(IDirect3DDevice9* dev, const std::string& file);

}  // namespace studio
