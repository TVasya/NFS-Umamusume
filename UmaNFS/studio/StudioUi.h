#pragma once
// Uma Studio panel (docs/STUDIO_PLAN.md, phase 2): Dear ImGui (third_party/imgui, MIT) drawn after the HUD, styled
// like the game's UI (Bahnschrift, black panels, lime highlights as Ug2Online does). Shared code: no game addresses;
// the caller gives the device, the window and what to list.
#include "../core/uma_face.h"
#include "Fk.h"
namespace studio { struct Timeline; struct AnimTrack; struct AnimKey; struct UndoState; }
#include <windows.h>
#include <d3d9.h>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

struct ImFont;
struct ImVec2Lite { float x = 0, y = 0; };
typedef unsigned int ImU32Lite;
namespace studio {

// What the studio does to the player's Uma while it is open (applied in dllmain's draw).
struct PoseSettings {
    bool clipOn = false;        // play clipFile instead of the game's gaits / idles
    // the bind pose (Uma's T-pose) as the base instead of any motion: the studio's default each time it opens
    // (Vasya, session 25), so FK and finger curl start from the rest; picking a clip switches it off
    bool tpose = true;
    std::string clipFile;       // *.umaanim (found in her folder, then the shared folders)
    float time = 0, speed = 1;  // seconds into the clip; speed 0 = hold the frame
    bool playing = true;
    // face by part (CharaStudio's Eyes / Brows / Mouth): a preset index per part (-1 = the game's), its amount;
    // then free shape keys (morph weights by part.id.side) added on top
    int partFace[3] = {-1, -1, -1};
    float partWeight[3] = {1, 1, 1};
    std::map<uint32_t, float> keys;  // part << 16 | id << 8 | side -> weight
    // comic eyes (3d/effect/charaemotion pfb_eff_chr_emo_eye_000..003): -1 off; a quad on each eye
    int comicEye = -1;
    float comicSize = 1, comicDepth = 0.02f;  // x the game's size; metres in front of the eyeball pivot
    bool comicHideEyes = true;                // EyeHideA (eye 22) under it
    bool blink = true;
    int gaze = 1;               // 0 the game's, 1 the camera, 2 straight ahead, 3 free (lookYaw / lookPitch)
    // head look-at (phase 4, CharaStudio's Neck): 0 off, 1 the camera, 2 free; free = degrees from her body's front
    int headLook = 0;
    float headWeight = 1, neckShare = 0.4f;
    // the free target (CharaStudio's LookAt target): a point in the world, dragged on screen; placed in front of her
    // face the first time Free is picked
    float lookTarget[3] = {}; bool lookTargetSet = false;
    // IK (phase 4): per limb (studio::IkLimb) on, its target in the world (placed on the hand / foot when switched on)
    bool ikOn[4] = {}, ikSet[4] = {};
    float ikTarget[4][3] = {};
    // the hand / foot orientation each target holds (world, rows = the end bone's axes, as rot): captured with the
    // target, turned by R; the end bone keeps it whatever the arm / leg does (Rigify / CharaStudio IK ends)
    float ikRot[4][9] = {};
    // foot roll (Rigify's foot roll, deg) per foot (L, R): + lifts the heel on the ball of the foot (toes stay flat),
    // - lifts the toes on the heel; the foot target and its plate stay where they are
    float footRoll[2] = {};
    bool poleOn[4] = {}, poleSet[4] = {};  // elbow / knee targets (placed out from the joint when switched on)
    float poleTarget[4][3] = {};
    // hips / body target (docs/navyki/rigging_controls.md 2: FinalIK body effector, Rigify torso): the Hip bone goes
    // to this world point; IK hands / feet keep their targets and re-solve (a crouch with the feet pinned)
    bool hipsOn = false, hipsSet = false;
    float hipsTarget[3] = {};
    // its turn in the world (rows = turned world X / Y / Z, as rot): identity = the hip as the motion / FK has it
    float hipsRot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // where she stands: a world position of her own (Z up), not tied to her car (a scene node, as extra Umas will
    // be). Set from her car when the studio opens (posSet false); "Back to her car" clears posSet.
    bool posSet = false;
    float pos[3] = {};
    bool stayOnGround = false;  // (old switch, session 31: replaced by G G; still read from old scene files, ignored)
    // her turn and size (gizmo R / S): rows = her own X / Y / Z in the world (row vectors, as D3DX); set with pos
    // from her car; home = the car's, for Reset. Yaw (Turn, Move Controller) turns about world Z on top.
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, homeRot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float homePos[3] = {}; bool homeSet = false;  // an added Uma's start place (Reset place; Uma 0's is her car)
    float scale[3] = {1, 1, 1};
    float yaw = 0;              // degrees, turned around her own spot
    // the idle tail sway's strength (0..1) on top of the tail FK; -1 = the ini's [Render] TailSway. Keyable (animator)
    float tailSway = -1;
};

struct FacePreset { std::string name; std::vector<uma::FaceWeight> weights; };

// Phase 5 M4: a render camera, a scene object (Blender's camera / CharaStudio's OCICamera): its place, its turn
// (rows = forward, left, up in the world, Z up: the gizmo turns it, up carries the roll) and field of view (deg)
// Animator M3: a key of a scene object (render camera, light): its numbers packed (studio/Anim.h PackCam / PackLight;
// [3..12) is always its turn, blended as a rotation)
struct ObjKey {
    float t = 0;
    int interp = 0;          // KeyInterp
    std::vector<float> v;
    bool sel = false;        // picked in the dope sheet (not saved)
};

// Per-camera video overlay (Blender's camera Background Image with a movie; docs/navyki/camera_overlays.md): a file in
// UmaStudio\video drawn over the camera's frame while looking through it (and on its preview), never in renders.
// Timing (Vasya): by time = the video plays at its own speed from start (timeline s); by frame = one video frame per
// timeline frame from start (Blender's way: a 30 fps video under a 60 fps timeline plays at half speed).
struct CamVideo {
    std::string file;      // "" none
    bool on = true;
    float opacity = 0.5f;
    int fit = 1;           // 0 stretch, 1 fit (bars), 2 crop (fill)
    bool byFrame = false;
    float start = 0;       // the timeline time (s) where the video's beginning sits
    bool sound = false;    // play the video's own sound with the timeline (By time only: by frame it is not real speed)
    float volume = 1;
};
// the video time (s) shown at timeline time t
inline float CamVideoTime(const CamVideo& v, float t, float tlFps, float vidFps) {
    if (!v.byFrame || vidFps <= 0) return t - v.start;
    return std::floor((t - v.start) * tlFps + 0.5f) / vidFps;
}
// the timeline length the video covers
inline float CamVideoSpan(const CamVideo& v, float length, float tlFps, float vidFps) {
    return v.byFrame && tlFps > 0 && vidFps > 0 ? length * vidFps / tlFps : length;
}
// start so that video time vt shows at timeline time t ("Match here")
inline float CamVideoMatch(const CamVideo& v, float vt, float t, float tlFps, float vidFps) {
    if (!v.byFrame || tlFps <= 0 || vidFps <= 0) return t - vt;
    return t - std::floor(vt * vidFps + 0.5f) / tlFps;
}
struct RenderCam {
    CamVideo video;
    float passepartout = 0.5f;     // Blender's: the dark outside the frame while looking through (0 off, 1 black)
    std::vector<ObjKey> keys;      // animator M3
    std::vector<float> applied;    // the values the animator last set / keyed (auto-key compares; not saved)
    std::string name;
    float eye[3] = {};
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float fov = 55;
    // Orbit (session 41, the beat-swap shot): on the timeline the camera circles orbitPivot (world, Z up) at orbitSpeed
    // deg / s (+ = counter-clockwise from above), from orbitEye / orbitRot at time 0; its keys still give the FOV
    bool orbit = false;
    float orbitSpeed = 20;
    float orbitPivot[3] = {}, orbitEye[3] = {}, orbitRot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
};
// Phase 5 M5: a studio light (Key / Rim): place (where its icon is), turn (rows as a camera: row 0 = the way it
// shines), colour, strength. The first Key and the first Rim light the toon shader.
struct StudioLight {
    std::vector<ObjKey> keys;      // animator M3
    std::vector<float> applied;
    std::string name;
    int kind = 0;          // 0 key, 1 rim
    float pos[3] = {};
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float color[3] = {1, 1, 1};
    float strength = 1;
};
// Studio car (session 33): the player's car when it is a stock car (game::Game StudioCarInfo / StudioCarSet). Its place
// is the ground under it; rows forward / left / up; steer = front wheels (deg, + left); spin = wheel roll (deg);
// susp = each wheel's height (m, + up), wheels FL FR RR RL. Keyed like a light (PackCar).
struct StudioCar {
    // keys per channel group (Vasya: steer must interpolate apart from the moves): 0 place (pos + turn), 1 steer, 2 roll,
    // 3 wheel heights, 4 wheel slides, 5 body; each group its own keys and dope sheet row (PackCarGroup)
    static constexpr int kGroups = 6;
    std::vector<ObjKey> keys[kGroups];
    std::vector<float> applied[kGroups];  // what the animator last set / keyed, per group (auto-key compares)
    std::string name = "Car", type;   // type: the car model's name (the game's)
    std::string model;                // session 34: added by model (Add > Car) = that model; "" = the player's car
    int handle = 0;                   // the game's handle of an added car (0 = not asked; not saved)
    bool failed = false;              // an added car that could not load (not saved)
    bool present = false;             // the player's car is a stock car here / an added car is loaded (else nothing to show)
    bool placed = false;              // pos / rot hold its place (else taken from the game's car)
    float pos[3] = {};
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float steer = 0, spin = 0, susp[4] = {};
    float slide[4][2] = {};           // each wheel moved forward / left from its place (m), session 33 (free wheel moves)
    float body[3] = {};               // the body control: pitch (deg, + nose up), roll (deg, + left side up), lift (m)
    bool autoRoll = true;             // the wheels roll by the distance the car travels (Rigacar's bake, live)
    float rolled = 0;                 // that roll so far (deg; not saved, not keyed)
    float lastPos[3] = {}; bool haveLast = false;
    float wheel[4][4] = {}; float ground = 0;  // the game's wheels (x forward, y left, z, radius), not saved
    // the controllers as world points (the studio's move gizmo moves them like IK targets): 0..3 wheels, 4 steer, 5 body
    float ctl[6][3] = {}, ctlSet[6][3] = {}; bool ctlOk = false;
};
// The car as drawn (session 33): the body control's pitch / roll turn it about its origin (the ground point + ground
// height), lift raises it; each wheel's height takes back what the body moved it, so the wheels stay where they were
// (Rigacar: the body moves over the wheels). out: ground point, rows, wheel heights.
inline void CarBodyPose(const StudioCar& c, float pos[3], float rot[9], float susp[4]) {
    const float* f = c.rot; const float* l = c.rot + 3; const float* u = c.rot + 6;
    const float p = c.body[0] * 0.0174533f, r = c.body[1] * 0.0174533f, lift = c.body[2];
    float f1[3], u1[3], l2[3], u2[3];
    for (int k = 0; k < 3; ++k) { f1[k] = f[k] * std::cos(p) + u[k] * std::sin(p); u1[k] = u[k] * std::cos(p) - f[k] * std::sin(p); }
    for (int k = 0; k < 3; ++k) { l2[k] = l[k] * std::cos(r) + u1[k] * std::sin(r); u2[k] = u1[k] * std::cos(r) - l[k] * std::sin(r); }
    for (int k = 0; k < 3; ++k) { rot[k] = f1[k]; rot[3 + k] = l2[k]; rot[6 + k] = u2[k]; }
    const float g = c.ground;
    for (int k = 0; k < 3; ++k) pos[k] = c.pos[k] + u[k] * (g + lift) - u2[k] * g;  // the origin turns in place, then lifts
    for (int w = 0; w < 4; ++w) {
        const float x = c.wheel[w][0] + c.slide[w][0], y = c.wheel[w][1] + c.slide[w][1], z = g + c.wheel[w][2];
        float before = 0, after = lift;  // the wheel centre's height along the car's own up, without / with the body move
        for (int k = 0; k < 3; ++k) {
            before += (f[k] * x + l[k] * y + u[k] * z) * u[k];
            after += (f1[k] * x + l2[k] * y + u2[k] * z) * u[k];
        }
        susp[w] = c.susp[w] - (after - before);
    }
}
// level frame helpers: yaw / pitch (rad) of its forward, its roll (deg) against the level up, and back
inline void CamYawPitch(const RenderCam& c, float& yaw, float& pitch) {
    yaw = std::atan2(c.rot[1], c.rot[0]);
    pitch = std::atan2(c.rot[2], std::sqrt(c.rot[0] * c.rot[0] + c.rot[1] * c.rot[1]));
}
inline void CamLevel(const float f[3], float left[3], float up[3]) {  // left = Z x f, up = f x left (unit)
    left[0] = -f[1]; left[1] = f[0]; left[2] = 0;
    float l = std::sqrt(left[0] * left[0] + left[1] * left[1]);
    if (l < 1e-5f) { left[0] = 0; left[1] = 1; l = 1; }
    left[0] /= l; left[1] /= l;
    up[0] = f[1] * left[2] - f[2] * left[1]; up[1] = f[2] * left[0] - f[0] * left[2]; up[2] = f[0] * left[1] - f[1] * left[0];
}
inline float CamRoll(const RenderCam& c) {
    float L[3], U[3];
    CamLevel(c.rot, L, U);
    const float* up = c.rot + 6;
    return std::atan2(up[0] * L[0] + up[1] * L[1] + up[2] * L[2], up[0] * U[0] + up[1] * U[1] + up[2] * U[2]) * 57.2957795f;
}
inline void CamSet(RenderCam& c, float yaw, float pitch, float rollDeg) {
    float* f = c.rot; float* left = c.rot + 3; float* up = c.rot + 6;
    f[0] = std::cos(yaw) * std::cos(pitch); f[1] = std::sin(yaw) * std::cos(pitch); f[2] = std::sin(pitch);
    float L[3], U[3];
    CamLevel(f, L, U);
    const float r = rollDeg * 0.0174533f, cr = std::cos(r), sr = std::sin(r);
    for (int i = 0; i < 3; ++i) { up[i] = U[i] * cr + L[i] * sr; left[i] = L[i] * cr - U[i] * sr; }
}

// What the panel shows this frame.
struct PanelData {
    // phase 5: every Uma in the scene (tree rows, viewport pick); the panels edit the active one
    struct SceneUma { std::string name; int id = -1; bool loading = false, haveRoot = false, absent = false;  // absent: Uma 0 not drawn (a stock car)
                       float root[3] = {}, head[3] = {};
                       std::vector<float> limbs;  // her limb segments in the world (6 floats each): picking
                      PoseSettings* pose = nullptr; };  // pose: hers (several Umas selected move together)
    std::vector<SceneUma> sceneUmas;
    int activeUma = 0;
    std::vector<std::pair<std::string, int>> addList;  // Add Uma: the Uma's name and her slot
    // Uma switch markers (session 41): every Uma's name and her first outfit's folder (game order)
    std::vector<std::pair<std::string, std::string>> switchList;
    std::vector<std::pair<std::string, int>> outfits;  // the active Uma's outfits (menu name, outfit index)
    int outfit = -1;                                   // the active Uma's outfit index
    float memMB = 0;                                   // the game's private memory (watching many Umas)
    struct SceneEntry { std::string name; void* thumb = nullptr; };  // a saved scene (thumb: IDirect3DTexture9*)
    std::vector<SceneEntry> scenes;
    std::string sceneStatus;                           // the last save / load result
    std::string sceneName; int sceneNameSerial = 0;    // the scene worked on (an Autosave's origin); serial: changed by a load / new
    std::vector<RenderCam>* cams = nullptr;            // render cameras (M4): edited in place by the gizmo / panel
    int lookCam = -1;                                  // the camera looked through (-1: the viewport camera)
    struct CamVideoInfo { void* tex = nullptr; float length = 0, fps = 0, shown = -1; int w = 0, h = 0; std::string status; };
    std::vector<CamVideoInfo> camVideo;                // per render camera: its video's state (tex: IDirect3DTexture9*)
    std::vector<std::string> videoFiles;               // the files in UmaStudio\video
    void* camPreview = nullptr;                        // the selected camera's live picture (IDirect3DTexture9*, 16:9)
    std::vector<StudioLight>* lights = nullptr;        // studio lights (M5), edited in place
    std::vector<StudioCar*> cars;                      // studio cars, edited in place: [0] the player's (session 33), then added
    int carRoom = 0, carsAdded = 0;                     // Add > Car: cars that fit / added (session 35)
    std::vector<std::string> carModels;                // Add > Car: the game's stock models (session 34)
    float* ambient = nullptr;                          // the game light's share while studio lights are on
    std::string uma;                              // her outfit folder
    const std::vector<std::string>* clips = nullptr;
    const std::vector<FacePreset>* faces = nullptr;
    float clipLength = 0;                         // of the clip playing (0 = none)
    bool freeCamera = false;
    std::string lastShot;
    std::string shotToast; float shotToastAge = 99;  // the last picture's full path, seconds since it was saved (corner popup)
    bool shooting = false;                        // a picture through a camera is being taken (its frame not drawn)
    float* moveSpeed = nullptr;
    float* nearClip = nullptr;                    // studio camera near clip (m), 0 = the game's (System panel)
    bool* nearAuto = nullptr;                     // near clip follows the distance to the nearest Uma
    float nearNow = 0;                            // the near clip in use (auto)
    // animator (M1): the scene timeline, each scene Uma's keys (same order as sceneUmas; null = none yet)
    Timeline* timeline = nullptr;
    std::vector<AnimTrack*> tracks;
    std::string exportStatus; bool exporting = false;  // animator: Export clip
    std::string renderStatus; bool rendering = false;  // animator: Render (PNG / MP4)
    // animator audio track: the files in UmaStudio\audio, the loaded one's waveform (peaks per 1/200 s) and length
    std::vector<std::string> audioFiles;
    const std::vector<float>* audioPeaks = nullptr; int audioPeakRate = 200;
    float audioLength = 0; std::string audioStatus;
    // animator: the active Uma's keyed pose at the playhead (null: no keys) and a key on this frame: the panels
    // colour animated fields as Blender does
    const UndoState* animEval = nullptr; bool animKeyHere = false;
    const std::set<std::string>* animKeyed = nullptr;      // channels with keys (studio/Anim.h); the rest stay uncoloured
    const std::set<std::string>* animKeyedHere = nullptr;  // channels keyed on this frame (yellow)
    bool sceneDirty = false;   // changes since the scene was saved / loaded / made new (Unsaved changes popup)
    bool askClose = false;     // the studio key was pressed with unsaved changes: ask before closing
    float tailSwayIni = 0.3f;                     // [Render] TailSway: the tail sway slider's "default"                    // studio camera near clip (m), 0 = the game's (System panel)
    unsigned slotsUsed = 0;                       // bit i: camera slot i+1 holds a camera
    int* renderMode = nullptr;                    // 1..4 (game::RenderMode), System panel
    Fk* fk = nullptr;                             // her FK (Kinematics panel)
    // FK bones on screen (back-buffer pixels): the joint, and Rigify's FK circle round the bone (a quarter along it,
    // across it) as a projected polyline; ringOk false = no ring (behind the camera)
    struct BoneDot { std::string bone; float x, y; float ring[24][2]; bool ringOk; float w[3]; };  // w: the joint in the world
    const std::vector<BoneDot>* dots = nullptr;
    // rotate gizmo of the picked bone (world, Z up): centre, its local X / Y / Z in the world (unit), ring radius,
    // world -> clip (D3DX row vectors, 16 floats) and back, viewport x y w h
    struct Gizmo { bool on = false; std::string bone; float c[3], ax[3][3], r; float vp[16], inv[16], port[4]; } gizmo;
    // the other selected bones (multiple selection): their own axes in the world (rows, unit), and whether an
    // ancestor is selected too (then the ancestor's turn carries it: it is not turned again, Blender's pose mode)
    struct SelBoneAx { std::string bone; float ax[3][3]; bool underSel = false; float c[3] = {}; };  // c: its joint
    std::vector<SelBoneAx> selBones;
    const std::vector<std::string>* poseFiles = nullptr;  // *.umapose names (Pose panel)
    const std::vector<int>* faceIds = nullptr;    // [3]: her face rig's morph ids per part (shape key sliders)
    float camFwd[2] = {1, 0};
    bool fly = false;                             // camera mode: Fly (Unity) or Orbit (Blender)
    unsigned pupils = 7;
    size_t undoSteps = 0, redoSteps = 0;          // for the System panel
    // the main view (world -> clip, D3DX row vectors; its inverse; viewport x y w h) and her face (world): for the
    // free look target
    bool haveView = false; float vp[16], inv[16], port[4]; float headPos[3], headFwd[3];
    bool haveRoot = false; float rootPos[3] = {};
    // each foot's frame for its plate (world rows: forward ankle -> toe, side, up), from the bones as posed
    bool haveFoot[2] = {}; float footAx[2][9] = {}, footSole[2][3] = {};  // + the plate's centre on the sole
    // each hand's box (world rows: along the fingers, across, palm normal), centre and half sizes, from the bind pose
    bool haveHand[2] = {}; float handAx[2][9] = {}, handAt[2][3] = {}, handHalf[2][3] = {};
    // finger masters (Rigify super_finger): [hand][finger] base (_01) and tip (past _03), world; false = missing
    bool haveFinger[2][5] = {}; float fingerBase[2][5][3] = {}, fingerTip[2][5][3] = {};  // her root in the world (the scene tree's selection marker)                          // eye keys 24 / 25 / 26 (PupilA / B / C): bit set = her texture has it                     // the camera's heading on the ground (world X / Y, unit)
};

// Buttons pressed in the panel (handled by the caller).
struct PanelActions {
    bool screenshot = false, toggleCamera = false, close = false; int storeSlot = -1, recallSlot = -1;
    bool copyFk = false;                 // Kinematics: the clip's current pose into FK
    float orbit[2] = {0, 0};             // middle mouse drag over the scene: yaw / pitch (rad)
    float dolly = 0;                     // wheel over the scene: steps (+ = closer)
    bool frame = false;                  // F: frame the picked bone (else her)
    float pan[2] = {0, 0};               // Orbit: Shift + middle mouse drag (pixels)
    bool toggleFly = false;              // Camera panel: Orbit <-> Fly
    bool haveFocus = false; float focus[3] = {};  // the selected Uma / target: orbit pivot and F (bones: the gizmo)
    std::string savePose, loadPose;      // Pose: a file name (no folder) to save / load
    bool snapGround = false;             // Place: drop her onto the road now
    std::vector<int> snapUmas;           // drop these Umas onto the road now (scene index; -1 the active one)
    std::vector<int> slideUmas;          // G G: onto the road within a step of where she is (walls are not climbed)
    bool bakeIk = false;                 // IK: the solved limbs into FK, their IK off
    bool undo = false, redo = false;     // Ctrl+Z / Ctrl+Y or Ctrl+Shift+Z (studio/Undo.h)
    int selectUma = -1;                  // phase 5: make this scene Uma the active one (tree row / body click)
    int addUma = -1;                     // Add Uma: this slot (her first outfit)
    int changeOutfit = -1;               // the active added Uma: switch to this outfit index
    std::string saveScene, loadScene, deleteScene;  // Scene panel: a scene name (no folder, no extension)
    bool newScene = false;               // Scene panel: New (only her, in the T-pose; no cameras, lights, keys)
    bool addCam = false;                 // Add camera: where the view is
    int addLight = -1;                   // Add: 0 key light, 1 rim light
    int deleteLight = -1;
    bool resetCar = false;               // the car back to where the studio took it (its keys stay)
    std::string addCar;                  // Add > Car: this model, at the view (session 34)
    std::vector<int> deleteCars;         // Del on added cars (index in PanelData::cars)
    int lookCam = -2;                    // -2 no change, -1 back to the viewport camera, >= 0 look through it
    int deleteCam = -1;
    int camShot = -1;                    // Take picture: through this camera at its own FOV (session 36)
    bool deleteUma = false;              // Del on a selected extra Uma
    std::vector<int> deleteCams, deleteLights, deleteUmas;  // Del on the selection (session 32: every kind, several)
    bool insertKey = false;              // animator: I / Key: the active Uma's pose at the playhead
    std::vector<std::string> keyChannels;  // ...on these channels: the hovered field's, else the selection's (empty = every channel)
    bool keysEdited = false;             // animator: keys moved / deleted / re-interpolated: pose again
    std::string exportClip;              // animator: the active Uma's animation as a clip of this name
    std::string render; bool renderPng = false, renderMp4 = true, renderWorld = false, renderCancel = false;  // animator: Render
    int addVideo = -1;                   // camera panel: pick a video file for this camera (Windows dialog), copy it into UmaStudio\video
    bool addAudio = false;               // animator: pick an audio file (Windows dialog), copy it into UmaStudio\audio
};

class Ui {
public:
    bool visible = true;  // [Studio] PanelKey (H) hides it for a clean view
    // looking through a camera: its frame's width share of the screen (Blender's camera view zoom; the game's view
    // widens to show the passepartout around it). 1 = the whole screen (renders always use the camera's own FOV)
    float frameSize = 0.8f;
    // camera panel "Find the start": the video shown at cueTime instead of by the playhead (cueCam -1 off)
    int cueCam = -1; float cueTime = 0;
    // a camera's preview pinned in its own panel (Vasya: animate in the viewport from one angle, watch the shot); -1 none
    int pinCam = -1;
    bool pauseWorld = true;    // System: stop the world while the studio is open (Vasya session 32: on by default, saved)
    bool showMoveCtl = false;  // System: the Move Controller box (Vasya: off by default, saved with the panel places)
    std::string panelFile;  // where dragged panel places are kept between runs (Scripts\NFSUma.panels.ini)
    // once, on the game thread, with the device and the game's window (for the mouse wheel and typed text)
    bool Init(IDirect3DDevice9* dev, HWND wnd);
    bool Ready() const { return ready_; }
    // a whole ImGui frame: input, the panel, drawn into the current back buffer. Call between BeginScene / EndScene.
    PanelActions Frame(IDirect3DDevice9* dev, PoseSettings& pose, const PanelData& data);
    // a frame without the panel: stop collecting window input
    void Idle();
    // the mouse is over the panel / a text field has the keyboard: the studio's own keys and mouse look stay off
    bool WantsMouse() const { return wantMouse_; }
    bool WantsKeyboard() const { return wantKeys_; }
    // a gesture is running (a drag, a modal grab, a held button, typing): undo waits for it to end
    bool Busy() const;
    // Image (photo) or Animate mode (Vasya): Animate shows the timeline at the bottom instead of the camera slots
    bool Animating() const { return animMode_; }
    void SetAnimating(bool on) { animMode_ = on; }  // a scene load puts back the mode it was saved in
    void Warn(const std::string& text) { warning_ = text; }  // a message box with OK (scene load: another player)
    std::string warning_;

private:
    bool ready_ = false, failed_ = false, wantMouse_ = false, wantKeys_ = false;
    HWND wnd_ = nullptr;
    long long lastQpc_ = 0;
    char filter_[64] = {};
    bool saveMode_ = false;  // camera slots: the next slot click stores
    bool inspector_ = false;  // something selected: its panels on the right
    bool animMode_ = false;   // Animate mode (timeline) vs Image mode
    float bottomInset_ = 0;   // the timeline's height: the bottom panels sit above it
    int selMarker_ = -1;      // timeline: the picked marker
    int keyDrag_ = 0;         // dope sheet: 0 none, 1 pending (pressed on a key), 2 moving keys, 3 scrubbing
    float dragT0_ = 0, dragLast_ = 0;
    float barGrab_ = 0;       // the rows' scrollbar: where its knob was taken
    // ripple (session 41, showcase build): dragging a marker carries every later marker along (index, its time at the press)
    bool ripple_ = false;
    std::vector<std::pair<int, float>> rippleFrom_;
    int videoDragCam_ = -1;  // timeline: the camera whose video strip is dragged
    int popKeyUma_ = -1, popKey_ = -1;  // the key whose right-click menu is open
    int anchorRow_ = -1; float anchorT_ = 0;
    bool onlySelected_ = true;
    bool carUnfold_ = true;   // dope sheet: the car's key group rows shown under its row (session 33)
    bool umaUnfold_ = true;   // dope sheet: the Uma row's channel group sub-rows shown (keying rework)
    std::vector<std::string> SelectionChannels() const;  // the selected bone / target's animator channels
    float viewStart_ = 0, viewLen_ = 0; bool panning_ = false;  // timeline time view (zoom / pan)  // dope sheet: Summary + the selected one's row (Blender's Only Show Selected)  // the last clicked key (Ctrl+click picks the range to it)
    char markerName_[48] = {};
    char clipName_[48] = "my_clip";
    char renderName_[48] = "my_render"; bool renderPng_ = false, renderMp4_ = true, renderWorld_ = true;
    std::vector<std::pair<int, AnimKey>>* keyClip_ = nullptr;  // copied keys (scene Uma row, key); Ctrl+C / Ctrl+V
    bool ateDelete_ = false;  // the timeline used this Delete (keys / a marker): no Uma is deleted with it
    std::map<unsigned, int> intEdit_;  // single-click number fields: the typed value until Enter / leaving
    void TimelinePanel(const PanelData& data, PanelActions& act, const PoseSettings& live);
    std::set<std::string> movedPanels_;  // windows the user dragged: no longer placed by the layout
    std::map<std::string, std::pair<float, float>> panelSize_;  // panels sized by their edges: width, height (0 = the layout's)
    struct PanelEdge { std::string win; bool l = false, r = false, d = false; float x = 0, y = 0, w = 0, h = 0, px = 0; } edge_;  // the edge held
    float listExtra_ = 0, timelineMinW_ = 0;
    void PanelLimits(const char* win, float w0, float h0, float w1, float h1);
    void PanelEdges(const char* win, bool tall);
    float ListHeight(int n);
    std::map<std::string, std::pair<float, float>> savedPanels_;  // read from panelFile, applied once per window
    bool panelsRead_ = false, wasMoving_ = false;
    void SavePanels();
    float timelineH_ = 0;  // the timeline's height dragged by its top edge (0 = fits its rows)
    bool timelineDrag_ = false;
    int rowScroll_ = 0;    // the first dope sheet row shown when they do not all fit (wheel over the row names)
    std::string lastPanel_;
    void PanelPosXY(const char* win, float x, float y, float px, float py);  // PanelPos(win, ImVec2, ImVec2) in the .cpp
    float PanelMaxH() const;
    int root_ = 0, umaTab_ = 0, clipGroup_ = 0;  // open root menu (0 none, 3 System, 4 Scene), Uma panel, clip group
    ::ImFont* titleFont_ = nullptr;
    bool gameFont_ = false;
    std::string selBone_;   // FK: the bone being turned
    float precisePos_[2] = {}, precisePrev_[2] = {}; bool precisionSet_ = false;  // Shift precision while dragging
    bool wantGizmo_ = false;  // the mouse is on a ring (no camera look, no dot pick)
    // a rotate drag (after MapEditor's EditorGizmo): everything captured at grab time, the angle summed and applied
    // to the bone's starting offset, so the bone turning under the rings does not feed back into the measure
    struct Drag {
        bool on = false, modal = false;  // modal: Blender's R (follows the mouse, LMB / Enter apply, Esc cancel)
        int kind = 0;                    // 0..2 a ring of the bone's own axis, 3 the view axis, 4 trackball
        std::string bone;
        float start[3] = {};             // the bone's euler at grab
        float c[3] = {}, ax[3][3] = {}, det = 1;  // centre and the bone's axes in the world at grab
        float rax[3][3] = {};            // the ring axes at grab: the bone's (Local) or the world's (Global)
        bool flip = false;               // the axis key pressed twice (Blender): the other orientation than the bar's
        float fwd[3] = {}, right[3] = {}, up[3] = {};  // camera at grab
        float grab[2] = {}, grabV[3] = {};  // mouse at grab; on a ring: the hit direction from the centre
        float lastRaw = 0, angle = 0;
        // the other selected bones (multiple selection): each turns about its own head by the same turn
        struct Other { std::string bone; float start[3], ax[3][3], det; };
        std::vector<Other> others;
        bool skipActive = false;  // the active bone's ancestor is selected: it carries it
    } drag_;
    std::string readout_;
    void DrawGizmo(const PanelData& data);
public:
    const std::string& SelectedBone() const { return selBone_; }
    std::vector<std::string> SelectedBones() const;  // the active bone first, then the other selected bones
    bool UmaSelected() const { return selKind_ == SelUma; }
    int ActiveCar() const { return activeCar_; }  // the car points 10..16 belong to (index in PanelData::cars)
    bool CarInSelection() const { SelItem it; it.kind = SelPoint; it.point = 10; return IsSelected(it); }  // active or among the others
    std::vector<int> CarKeyGroups() const {  // the car key groups I keys for the picked controller
        if (!CarSelected()) return {};
        if (selPoint_ == 10) return {0};
        if (selPoint_ <= 14) return {3, 4, 2};
        return {selPoint_ == 15 ? 1 : 5};
    }
    bool CarSelected() const { return selKind_ == SelPoint && selPoint_ >= 10 && selPoint_ <= 16 && car_ && car_->present; }  // the car or one of its controllers  // the studio car is the active item
    int SelectedLightIndex() const { return selKind_ == SelPoint && selPoint_ >= kLightPoint && lights_ && selPoint_ - kLightPoint < int(lights_->size()) ? selPoint_ - kLightPoint : -1; }
    int SelectedCamIndex() const { return selKind_ == SelPoint && selPoint_ >= kCamPoint && selPoint_ < 60 ? selPoint_ - kCamPoint : -1; }  // the renderer draws her selection outline
    bool KinematicsOpen() const { return inspector_ && umaTab_ == 3; }
private:
    // moving her (CharaStudio's Move Controller box, Blender's G): what was captured at grab
    // axis: -1 on the ground, 0 / 1 world X / Y only, 2 = Z = height (Blender's G then X / Y / Z)
    struct Grab { bool on = false, height = false; int axis = -1; float start[3] = {}, startYaw = 0; ImVec2Lite m0; } grab_;
    float moveScale_ = 1;     // Move Controller speed
    bool eatClick_ = false;   // a click that ended a grab: no bone pick / ring grab with it
    int keyPart_ = 0;         // shape keys: the part shown
    bool keyMirror_ = true;   // shape keys: one slider for both sides
public:
    bool englishNames_ = true;  // shape key names: English or the game's romaji (System; [Studio] FaceNames)
private:
    void MoveController(PoseSettings& pose, const PanelData& data);
    void GrabKeys(PoseSettings& pose, const PanelData& data);
    void FacePanel(PoseSettings& pose, const PanelData& data);
    void LookTarget(PoseSettings& pose, const PanelData& data);
    int pointDrag_ = -1;  // the world point being dragged: 0 the look target, 1..4 IK targets, 5..8 elbow / knee
    // a draggable cross at p (world), moved in the view plane at its depth; id as pointDrag_
    // shape (Rigify's widgets): 0 cross, 1 hand box, 2 foot plate, 3 pole sphere, 4 torso cube; rot = its turn (rows)
    void DragPoint(const PanelData& data, float p[3], int id, ImU32Lite col, const char* label, int shape = 0,
                   const float* rot = nullptr, const float* shapeAt = nullptr,  // shapeAt: the shape's centre (else p)
                   const float* half = nullptr);  // box half sizes (else the shape's own)
    bool showBones_ = true;
    char poseName_[64] = "pose1";
    void KinematicsPanel(PoseSettings& pose, const PanelData& data, PanelActions& act);
    void IkSection(PoseSettings& pose, PanelActions& act);
    void HandsPanel(const PanelData& data);
    int handSide_ = 0;
    void PosePanel(const PanelData& data, PanelActions& act);
    // selection (docs/STUDIO_PLAN.md "Interaction model"): one object, picked in the scene tree or the viewport.
    // Bone: selBone_ holds its name; Point: selPoint_ is a pointDrag_ id (0 look target, 1..4 IK, 5..8 elbow / knee)
    enum SelKind { SelNone, SelUma, SelBone, SelPoint };
    int selKind_ = SelNone, selPoint_ = -1;
    // multiple selection (Blender): the fields above are the ACTIVE item (the last picked, brighter); extra_ holds the
    // other selected ones. Click = only that; Shift+click adds it / makes it active / (on the active one) drops it.
    // Bones mix only with bones; the Uma, targets, cameras and lights with each other (Blender: pose vs object mode)
    struct SelItem { int kind = SelNone, point = -1; std::string bone;
        bool operator==(const SelItem& o) const { return kind == o.kind && point == o.point && bone == o.bone; } };
    std::vector<SelItem> extra_;
    SelItem Active() const { SelItem s; s.kind = selKind_; s.point = selPoint_; s.bone = selBone_; return s; }
    void SetActive(const SelItem& s) { selKind_ = s.kind; selPoint_ = s.point; selBone_ = s.bone; }
    void Pick(const SelItem& it);  // Shift-aware
    struct { bool on = false; float ax = 0, ay = 0; } box_;  // box select: started by a left press on nothing in the viewport
    std::vector<SelItem> boxAfterSwitch_;        // box select of other Umas only: the rest, after the first is made active
    void BoxSelect(PoseSettings& pose, const PanelData& data);
    bool FingerMastersShown(const PanelData& data, int hand) const;  // that hand's IK on (Vasya), or a master picked
    void DropActive();                           // the active leaves; another selected item (or Uma) takes over
    bool inTree_ = false;          // the scene tree is drawing: Ctrl+click adds / drops as Shift does
    void ClearSelection() { selKind_ = SelNone; selPoint_ = -1; selBone_.clear(); extra_.clear(); }
    bool IsSelected(const SelItem& it) const;
    bool IsSelectedPoint(int id) const { SelItem s; s.kind = SelPoint; s.point = id; return IsSelected(s); }
    bool IsSelectedBone(const std::string& b) const { SelItem s; s.kind = SelBone; s.bone = b; return IsSelected(s); }
    std::vector<SelItem> AllSelected() const;  // the active first
    // a bone item's point: -1 the bone (its dot), 1 its finger master (stick + square: S curls the finger)
    void SelectBone(const std::string& b, bool master = false) { SelItem s; s.kind = SelBone; s.bone = b; s.point = master ? 1 : -1; Pick(s); }
    // another scene Uma (index u, not the active one): Shift adds / drops her, a plain click makes her active
    void SelectOtherUma(int u) { SelItem s; s.kind = SelUma; s.point = u; Pick(s); }
    int pickedUma_ = -1;  // a plain click picked another Uma: she becomes the active one
    void SelectPoint(int id) { SelItem s; s.kind = SelPoint; s.point = id; Pick(s); }
    void SelectUma() { SelItem s; s.kind = SelUma; Pick(s); }
    void SelectUmaOnly() { ClearSelection(); selKind_ = SelUma; }  // another Uma made active: selections do not span Umas
    bool ActiveCarried() const;  // the active is her target and she is selected too: she carries it
    void Normalize();            // ...then she becomes the active one
    bool cursorToSel_ = false;
    // Transform Pivot Point (Blender's . menu): what R / S turn and size about with several selected
    enum Pivot { PivotBox, PivotCursor, PivotIndividual, PivotMedian, PivotActive };
    int pivot_ = PivotMedian;
    bool onlyLocations_ = false;   // Blender's "Only Locations": items orbit the pivot, keep their own turn / size
    float cursor_[3] = {}; bool cursorSet_ = false;  // the 3D cursor (Shift + RMB click on the ground)
    void PivotMenu();
    void DrawCursor(const PanelData& data);
    // a selected item's place: pos = what is written (pose.pos for her), at = its world point (her root for her);
    // rot = its turn rows or null (pole, look target, bones)
    struct XfRef { float* pos = nullptr; float at[3] = {}; float* rot = nullptr; float* yaw = nullptr; float* scale = nullptr; };
    bool Ref(PoseSettings& pose, const PanelData& data, const SelItem& it, XfRef& out);
    bool PivotPoint(PoseSettings& pose, const PanelData& data, float out[3]);  // per pivot_ (Individual: the median)
    // the gizmo's other items, captured at grab: their start places / turns; the transform is replayed onto them
    struct MultiStart { SelItem it; float pos[3], at[3], rot[9], scale[3]; bool hasRot; };
    std::vector<MultiStart> multi_;
    float multiPivot_[3] = {};
    float scratchRot_[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, scratchScale_[3] = {1, 1, 1};
    void MultiBegin(PoseSettings& pose, const PanelData& data, bool includeActive);
    void MultiMove(PoseSettings& pose, const PanelData& data, const float d[3], bool keepUmaZ = false);
    // M: the world turn (row-vector frame: new row = M row), s: size factors along the axes ax (rows)
    void MultiTurn(PoseSettings& pose, const PanelData& data, const float M[9], const float s[3], const float ax[3][3]);
    void MultiCancel(PoseSettings& pose, const PanelData& data);
    void PruneSelection(PoseSettings& pose, const PanelData& data);
    void SelectionKeys(PoseSettings& pose, const PanelData& data);  // A / Alt+A, Shift + RMB cursor
    bool slide_ = false;            // G G: the move slides along the ground (each moved Uma dropped onto the road)
    std::vector<int> snapReq_;      // Umas to drop onto the road this frame (PanelActions::snapUmas)
    std::vector<PoseSettings*> SelectedUmaPoses(PoseSettings& pose, const PanelData& data, std::vector<int>* idx = nullptr);
    const PanelData* data_ = nullptr;  // this frame's (Ref / Pick reach the other Umas through it)
    bool PointAlive(const PoseSettings& pose, int id) const;
    void SceneTree(PoseSettings& pose, const PanelData& data, float top);
    void DrawSelection(const PanelData& data);
    // move gizmo on the selected Uma / target (NFSMW MapEditor's EditorGizmo, Translate): world X / Y / Z arrows,
    // three plane squares, the centre moves in the view plane. Constant size on screen; a handle seen end-on is
    // refused. Everything captured at grab; Ctrl snaps the move to 0.1 m.
    struct Move {
        bool on = false; int handle = -1;  // 0..2 axis, 3..5 plane YZ / ZX / XY, 6 centre, 7 turn ring (Uma)
        float origin[3] = {}, start[3] = {}, grab[3] = {}, fwd[3] = {};
        float startYaw = 0, grabAngle = 0;  // turn ring: her yaw and the mouse angle on the ground at grab
        float startRot[9] = {}, startScale[3] = {}; ImVec2Lite grabScreen; float angle = 0, lastRaw = 0;
        float vr[3] = {}, vu[3] = {};  // trackball: the screen right / up in the world at its start
        bool modal = false;  // R / S key: follows the mouse with no button; LMB / Enter apply, Esc / RMB cancel
        bool flip = false;   // the axis key pressed twice (Blender): the other orientation than the bar's
    } move_;
    bool moveWant_ = false;   // the mouse is on / dragging the move gizmo
    void MoveGizmo(PoseSettings& pose, const PanelData& data);
    // the Uma's gizmo mode (MapEditor / Blender: G move, R rotate, S scale); targets only move
    int gizmoMode_ = 0;
    int tool_ = 0; long long toolSel_ = -1;  // the toolbar's (and G / R / S's) mode, kept across selections
    int pendingSelectUma_ = -1, pendingAddUma_ = -1, pendingOutfit_ = -1;
    bool pendingAddCam_ = false;  // phase 5: handed to PanelActions at the end of Frame
    char addFilter_[64] = {};
    bool addUmaOpen_ = false, addCarOpen_ = false, addFocus_ = false;
    std::string pendingAddCar_;  // Add menu: the Uma list shown inline
    char sceneName_[64] = {};
    int sceneNameSeen_ = 0;  // PanelData::sceneNameSerial last copied into sceneName_
    std::string scenePick_;  // the scene shown big in the Scene panel (CharaStudio's preview)
    int confirm_ = 0;        // Unsaved changes popup: 1 New scene, 2 close the studio, 3 quit the game
    void ConfirmPopup(PanelActions& act);
    char saveAs_[64] = {};             // the popup's Save name
    int afterSave_ = 0, afterSaveWait_ = 0;  // Save picked: the popup's action once the scene is saved (clean)
    bool dirtyNow_ = false;
    // render cameras: selected as points kCamPoint + index (the move / turn gizmo works on them as on targets)
    static constexpr int kCamPoint = 20;
    std::vector<RenderCam>* cams_ = nullptr;
    RenderCam* SelectedCam() const {
        if (selKind_ != SelPoint || selPoint_ < kCamPoint || selPoint_ >= 60 || !cams_) return nullptr;
        const int i = selPoint_ - kCamPoint;
        return i < int(cams_->size()) ? &(*cams_)[i] : nullptr;
    }
    void RenderCams(const PanelData& data, PanelActions& act);
    void CamPanel(const PanelData& data, PanelActions& act);
    void VideoPanel(const PanelData& data, PanelActions& act, RenderCam& cam, int idx);
    void CameraFrame(const PanelData& data);
    void ShotToast(const PanelData& data);       // corner popup: the picture saved as ...
    void PinnedPreview(const PanelData& data);  // the pinned camera's preview panel
    void Toolbar();                             // Blender's toolbar: Move / Rotate / Scale    // looking through: the video overlay, passepartout, frame, name
    int VideoCam(const PanelData& data) const;  // the camera whose video the timeline shows (-1 none)
    static constexpr int kLightPoint = 60;  // studio lights: points kLightPoint + index
    static constexpr int kCarPoint = 10;    // studio cars: points 10..19 (the player's car = 10)
    StudioCar* car_ = nullptr;              // the active car (cars[activeCar_]); points 10..16 are its
    int activeCar_ = 0;
    void UseCars(const PanelData& data) {
        if (activeCar_ < 0 || activeCar_ >= int(data.cars.size())) activeCar_ = 0;
        car_ = activeCar_ < int(data.cars.size()) ? data.cars[activeCar_] : nullptr;
    }
    void PickCar(const PanelData& data, int i) { activeCar_ = i; UseCars(data); SelectPoint(kCarPoint); eatClick_ = true; }
    StudioCar* SelectedCar() const { return selKind_ == SelPoint && selPoint_ == kCarPoint && car_ && car_->present ? car_ : nullptr; }
    void CarIcons(const PanelData& data);
    void CarPanel(const PanelData& data, PanelActions& act);
    struct { bool on = false; int wheel = -1; float startX = 0, startY = 0, start = 0; } wheelDrag_;  // a car controller dragged (0..3 ring, 4 steer, 5..8 height)
    std::vector<StudioLight>* lights_ = nullptr;
    StudioLight* SelectedLight() const {
        if (selKind_ != SelPoint || selPoint_ < kLightPoint || !lights_) return nullptr;
        const int i = selPoint_ - kLightPoint;
        return i < int(lights_->size()) ? &(*lights_)[i] : nullptr;
    }
    void LightIcons(const PanelData& data);
    void LightPanel(const PanelData& data, PanelActions& act);
    int lastLightSel_ = -1, pendingAddLight_ = -1;
    int lastCamSel_ = -1;
    int lastCam_ = -1;  // the camera looked through / selected last (V, Numpad 0, O with none selected)
    std::string sceneDelete_;  // the scene whose Delete was pressed once (a second press deletes)
    bool localAxes_ = false;  // gizmo orientation: false = Global (world X / Y / Z), true = Local (the selection's own)
    void OrientationBar(const PanelData& data, PanelActions& act);
    int HotCam(const PanelData& data);
    // Rigify's foot roll control: a yellow arc behind each IK foot's heel; dragged up / down = roll (heel up / toes up)
    struct RollDrag { bool on = false; int foot = 0; float startY = 0, start = 0; } roll_;
    void FootRollHandles(PoseSettings& pose, const PanelData& data);
    void LocalFrame(const PoseSettings& pose, float out[3][3], bool local) const;  // the selection's own axes (rows), else the world's
    bool modalStart_ = false;  // R / S pressed: RotScaleGizmo starts a modal drag
    void RotScaleGizmo(PoseSettings& pose, const PanelData& data);
    // S on a finger bone: Rigify's finger master (scale = curl the whole finger), driving Fk::curl like the Hands
    // sliders. Modal: closer to the bone = more curl; Ctrl snaps 5 deg; LMB / Enter apply, Esc / RMB cancel
    struct Curl { bool on = false; int hand = 0, finger = 0; float start = 0, grabDist = 1;
                  std::vector<std::pair<int, float>> others; } curl_;  // other selected masters: hand * 5 + finger, start
    bool fingerMaster_ = false;  // the selected bone was picked as its finger's master (stick + square)
    void FingerMasters(const PanelData& data);
    void FingerCurl(const PanelData& data);
    float* SelectedPoint(PoseSettings& pose);  // the position the move gizmo edits (null: nothing movable)
};

}  // namespace studio
