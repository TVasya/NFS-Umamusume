// One interface for every supported NFS game (layout follows ArchieGoldmill/NFSC_CustomHud: GameApi + one class per
// game, picked in dllmain by the exe's entry point). Shared code (core, render, gameplay) only talks to this.
// Space contract: world = the game's own world space; Character model space = mirrored Unity (x left, y up, z forward,
// metres, docs/FORMAT.md). Each game converts in CharacterToWorld.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <d3d9.h>
#include <d3dx9.h>

namespace game {

// worldbone / world / our toon shader / toon tinted by the world's baked vertex colour under her feet (lamp pools)
enum class RenderMode { GameLit = 1, GameUnlit = 2, Custom = 3, GroundLit = 4 };

struct DrawBatch {                 // one draw of pre-skinned vertices (render/CharacterRenderer builds these)
    IDirect3DVertexBuffer9* vb; IDirect3DIndexBuffer9* ib;
    UINT stride, vertexCount, indexStart, triCount;
    IDirect3DTexture9* texture;
    IDirect3DTexture9 *texShad, *texBase, *texCtrl;  // toon maps for RenderMode::Custom (nullptr = defaults)
    bool flat;                     // eye: no toon shading in Custom
    bool face;                     // Uma face variant (no specular, softer threshold)
    float texST[4];                // scale.xy, offset.xy (eye atlas)
    bool blendOver;                // cheek: alpha blended over the face
    float spec[4];                 // Uma _SpecularColor rgb, _SpecularPower (Custom modes)
    bool alpha = false;            // see-through by texture alpha (Uma "_Alpha" materials: glasses lenses), drawn
                                   // after the opaque batches, blended, no outline (session 19)
};

class Game {
public:
    virtual ~Game() = default;
    virtual const char* Name() const = 0;
    // Install hooks. drawCallback runs inside the game's 3D scene, after world geometry, view/effects bound.
    virtual bool Install(void (*drawCallback)(bool reflection)) = 0;
    virtual IDirect3DDevice9* Device() = 0;

    // Player car: true + model->world matrix (D3DX row-vector convention) for a character standing at the car.
    virtual bool CharacterToWorld(D3DXMATRIX& out) = 0;

    // Draw pre-skinned, model-space batches with the game's shaders (modes 1, 2) or ours (mode 3).
    virtual void DrawBatches(const DrawBatch* batches, int count, const D3DXMATRIX& modelToWorld,
                             RenderMode mode, bool reflection) = 0;

    // Driving input of the player car (variant A, re/ug2/NOTES.md): off keeps all menus working.
    virtual void SetPlayerDrivingInput(bool enabled) = 0;
    // The player's driving controls as the game's own bindings give them (controls menu: keyboard, pad, wheel).
    // steer: +1 left .. -1 right; nitro = the game's nitrous button. False: this game has none (use our keys).
    struct DriverControls { float throttle = 0, brake = 0, steer = 0; bool nitro = false; };
    virtual bool PlayerControls(DriverControls& out) { (void)out; return false; }
    // Draw the player car or not (physics and collision stay: it is the character's proxy).
    virtual void SetPlayerCarVisible(bool visible) = 0;

    // Runner movement (Phase 2b). simTick runs once per world step, before the game moves cars (dt = world seconds;
    // not called while paused). The car keeps its physics (gravity, ground, collisions); the runner sets its
    // horizontal velocity and heading each step. Yaw = radians in the game's ground plane.
    virtual void SetPlayerEngineMuted(bool muted) = 0;  // she has no engine
    virtual void SetPlayerHeadlightPatch(bool on) { (void)on; }  // the lit patch on the road in front of the player
    virtual void SetFootOffset(float metres) = 0;  // fine-tune her height over the road (+ = up)
    virtual void SetOutlineWidth(float w) = 0;     // toon outline width (metres at 1 m), 0 = no outline
    virtual void SetGroundLightStrength(float s) = 0;  // RenderMode::GroundLit: 0 = like Custom .. 1 = full tint
    // overlay(): called once per frame after the game drew everything (HUD included), before EndScene, game thread.
    // false: the game has no such point (callers fall back to an EndScene hook)
    virtual bool InstallOverlay(void (*overlay)()) = 0;
    // ground shadow under the character, the way the game shadows its NIS people (main view only)
    // feet = her two ankles in world space (the shadow follows her stance), nullptr = around characterToWorld
    virtual void DrawShadow(const D3DXMATRIX& characterToWorld, const D3DXVECTOR3* feet) = 0;
    virtual bool InstallSimTick(void (*simTick)(float dt)) = 0;
    // what the proxy did after the last step; control = false while the game moves the car itself (NIS intros,
    // flyby / pre-race / 3-2-1 countdown): then the runner must not drive, she only animates to the car's motion
    // laneSteered: the game steers the car itself (UG2 drag: a lane rail); she then follows its heading and her
    // steering keys stay the game's (lane changes)
    struct PlayerMotion { float yaw, forwardSpeed, groundSpeed, pos[3]; bool control; bool laneSteered = false; };
    virtual bool GetPlayerMotion(PlayerMotion& out) = 0;
    // keepTurn: leave the car's turn rate to the game (laneSteered)
    virtual void DrivePlayer(float yaw, float speed, bool keepTurn = false) = 0;
    // laneSteered: her lane-change keys, held state (-1 left, +1 right, 0 none); the game moves her to the next lane
    virtual void SetLaneChange(int dir) { (void)dir; }
    // she is no engine: car-only failures (UG2 drag: engine heat / blown engine, "totalled" on a wall hit) are off for
    // the player's car while on = true. Call every runner step (also clears what built up since the last one).
    virtual void SetPlayerRunnerRules(bool on) { (void)on; }
    // the current race is a drag race (its own HUD), from countdown to results, unlike PlayerMotion.laneSteered
    virtual bool RaceIsDrag() { return false; }
    // Replays (session 15): the game re-runs a race from recorded input and stops at the first step whose world differs.
    // Her input is not the game's, so it travels in the recording too: once per runner step, inOut = this step's input
    // bits. Recording: stored, false. Playing back: replaced by the recorded ones, true. Neither: false.
    virtual bool ReplayInput(uint8_t& inOut) { (void)inOut; return false; }
    virtual bool ReplayPlaying() { return false; }
    // grows each time a recording or a playback starts, a replay restarted from its menu included (session 41: the
    // game stays in playback then, so watching for playback on / off missed it and the 2nd run diverged at once).
    // Everything of ours that steers the world starts over when it changes, as it did when the recording began
    virtual int ReplayGeneration() { return 0; }
    // our own race-step state kept in the game layer (drag lane smoothing, car contact) back to a race's first step
    virtual void ResetRaceSim() {}
    // replay snapshots (session 41): a replay opened mid-race starts from a point a few seconds back, the game's world
    // put back there. WorldClock = the game's own world time (put back with it); while recording, our state is kept
    // per clock value and restored when a playback (or the race after it) starts at that value
    virtual bool ReplayRecording() { return false; }
    virtual uint32_t WorldClock() { return 0; }
    virtual std::vector<uint8_t> SaveRaceSim() { return {}; }
    virtual void LoadRaceSim(const std::vector<uint8_t>& b) { (void)b; }
    // Studio (docs/STUDIO_PLAN.md): the world stops stepping (cars, AI, her animation clock), the HUD is not drawn,
    // and the player's camera is ours (eye / at, Z up; null = the game's)
    virtual void SetWorldFrozen(bool on, float speed = 0) { (void)on; (void)speed; }
    // studio: the game gets no pad / keyboard / mouse input (menus and world), paused or not
    virtual void SetInputBlocked(bool on) { (void)on; }
    // the Umas drawn before the world's transparent things (car glass) instead of after; shadows after the world
    virtual void SetDrawBeforeWorld(bool on) { (void)on; }
    // Render with the world running (animator): the world gets exactly the game time queued, nothing else (traffic,
    // the environment move at real speed in the video however slowly frames are made). False: not mapped here
    virtual bool StepWorldForRender(bool on) { (void)on; return false; }
    virtual void QueueWorldTime(float seconds) { (void)seconds; }
    virtual bool WorldTimePending() { return false; }
    virtual void SetHudHidden(bool on) { (void)on; }
    // up: nullptr = world Z (a roll otherwise); fovDeg: 0 = the game's own field of view
    // nearClip: metres, 0 = the game's own
    virtual void SetStudioCamera(const float* eye, const float* at, const float* up = nullptr, float fovDeg = 0, float nearClip = 0) { (void)eye; (void)at; (void)up; (void)fovDeg; (void)nearClip; }
    virtual float CameraFov() { return 0; }  // the game camera's field of view now (deg), 0 unknown
    // a live preview of another camera (studio render cameras): the world drawn from it into a small texture before
    // the next frame; call every frame it is wanted. Returns the last finished image (IDirect3DTexture9*) or null.
    // nearClip: this camera's own (m, 0 = the player camera's)
    virtual void* CameraPreview(const float* eye, const float* at, const float* up, float fovDeg, float nearClip = 0) { (void)eye; (void)at; (void)up; (void)fovDeg; (void)nearClip; return nullptr; }
    // Studio car (session 33, Vasya): the player's car as a studio object, only when it is a stock car (an Uma slot
    // car has no model). Its place is the ground under it (the car is lifted by its own wheel height); rows forward /
    // left / up (unit, world); steer = front wheels (deg, + left); spin = wheel roll (deg, all four); susp = each
    // wheel's offset (m, + up), wheels FL FR RR RL. Wheels: x forward, y left, z, radius (car space, m)
    struct StudioCarPose { float pos[3] = {}, rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; float steer = 0, spin = 0, susp[4] = {}, slide[4][2] = {}; };
    struct StudioCarData { StudioCarPose now; float wheel[4][4] = {}; float ground = 0; std::string type; };
    virtual bool StudioCarInfo(StudioCarData& out) { (void)out; return false; }
    // the car takes this pose from the next world step on (game input / AI, physics and collisions off for it);
    // nullptr = given back to the game where it was taken, with its physics
    virtual void StudioCarSet(const StudioCarPose* pose) { (void)pose; }
    // the studio car's parts as the game drew them this frame (main view): one batch + world matrix per mesh, for its
    // selection outline (positions FLOAT3 at offset 0). Call from the overlay; recording runs while want is set
    virtual bool StudioCarParts(std::vector<DrawBatch>& batches, std::vector<D3DXMATRIX>& worlds) { (void)batches; (void)worlds; return false; }
    virtual void SetStudioCarOutline(bool want) { (void)want; }
    // whose parts StudioCarParts returns: 0 = the player's car (world or menus), else an added car's handle (session 34)
    virtual void SetStudioCarOutlineTarget(int handle) { (void)handle; }
    // Studio cars by model (session 34, Vasya): render-only cars, no physics Car (UG2 makes Cars only at race setup).
    // The model is loaded with the game's car loader and drawn like the garage's car (a CarRenderInfo with no Car).
    // models: the stock car models (names); add -> handle > 0 (0 = unknown model); info false while it loads (failed =
    // it cannot load: the world went away, the loader refused); set: its pose for the next frames; remove: unloaded.
    virtual void StudioCarModels(std::vector<std::string>& names) { names.clear(); }
    virtual int StudioCarAdd(const char* model) { (void)model; return 0; }
    virtual void StudioCarRemove(int handle) { (void)handle; }
    virtual bool StudioCarInfoOf(int handle, StudioCarData& out, bool* failed = nullptr) { (void)handle; (void)out; if (failed) *failed = true; return false; }
    virtual void StudioCarSetOf(int handle, const StudioCarPose& pose) { (void)handle; (void)pose; }
    // at least n traffic cars at every session setup, traffic off too (studio cars borrow them; Vasya session 34)
    virtual void SetSpareTrafficCars(int n) { (void)n; }
    // room for this many studio cars (session 35): loader pools, car memory, own skin slots; at start, before the game
    // sets up its loader. Returns the cars that fit (StudioCarRoom later); 0 = no studio cars
    virtual int SetStudioCarRoom(int cars) { (void)cars; return 0; }
    virtual int StudioCarRoom() { return 0; }  // now: in the world added + free traffic cars (each needs one), at most the room
    // the world streams in around this point (x, y, z in the world) instead of the player's car; nullptr = the game's
    virtual void SetStreamingPoint(const float* p) { (void)p; }
    // the road height under (x, y), searched from zAbove down (studio: snap to ground). False = no road there
    virtual bool GroundAt(float x, float y, float zAbove, float& z) { (void)x; (void)y; (void)zAbove; (void)z; return false; }  // a replay is playing back (reads nothing from its stream)

    // Phase 3: one extra car type per Uma, added at runtime (no files changed on disk). Must be called from DllMain,
    // before the game loads its car table. name = new type name (<= 27 chars), donor = the stock type it copies,
    // display = the name shown in menus (CAR_NAME_<name>), files = folder with the slot's own car files (GEOMETRY.BIN
    // ...); a file not there comes from the donor's folder. outfits = names shown in the customization Outfit list,
    // '|'-separated (one selectable part each, index = order).
    struct CarSlot { char name[32]; char donor[32]; char display[64]; char files[260]; char outfits[4096]; };
    virtual bool InstallCarSlots(const CarSlot* slots, int count) = 0;
    // AI opponents ([AI] Opponents): 0 = stock cars only, 1 = mixed (half Uma slots), 2 = Uma slots only,
    // 3 = match the player (Umas against an Uma, cars against a car)
    virtual void SetAiOpponents(int mode) { (void)mode; }
    // Uma slot cars in the world other than the player's (AI opponents, session 15): model->world matrix like
    // CharacterToWorld, slot index, ground speed (world m/s, signed along her forward), id = stable per car.
    // outfit: index in her slot's outfits from the car's fitted Outfit part (ghosts carry their player's), -1 unknown
    // aiThrottle / aiBrake: what the car's own AI driver asks for (0..1; -1 = no AI driver), so she slows where it
    // would. raceProgress: her share of the race done, 0..1 (-1 = no race running: free roam, countdown).
    struct OtherUma {
        D3DXMATRIX toWorld; int slot; float speed, groundSpeed; uintptr_t id; int outfit = -1;  // groundSpeed: planar |v| (sliding along a wall keeps it)
        float aiThrottle = -1, aiBrake = -1, raceProgress = -1;
    };
    virtual int OtherUmas(OtherUma* out, int max) { (void)out; (void)max; return 0; }
    // the player's share of the race done, 0..1 (-1 = no race running); AI Umas pace against it
    virtual float PlayerRaceProgress() { return -1; }
    // the car (OtherUma id, 0 = the player's) blinks after a reset and is not drawn this frame, as the game does
    virtual bool BlinkHidden(uintptr_t car) { (void)car; return false; }
    // First person: the game's view of type `povType` (the hood view) looks from `eye` toward `at` (world), nullptr
    // eye = not known now (game view kept). FirstPersonActive: that view was used for the player's last camera update.
    virtual bool InstallFirstPerson(int povType) { (void)povType; return false; }
    virtual void SetFirstPersonEye(const float* eye, const float* at) { (void)eye; (void)at; }
    virtual bool FirstPersonActive() { return false; }
    virtual bool FirstPersonLookingBack() { return false; }  // and looking back (she is not drawn then)
    // an AI Uma runs (session 17): her car's forward speed is set (world m/s), its AI keeps steering. false = not
    // now (countdown / NIS / not simulated with physics): the caller then holds her runner at rest.
    virtual bool DriveOtherUma(uintptr_t id, float speed) { (void)id; (void)speed; return false; }
    // TankMode (ini): false = in collisions an Uma weighs as a person (cars push her, she barely moves them); her
    // tyres / drag keep the car's mass. true = the car's mass everywhere (she shoves cars aside).
    virtual void SetUmaTank(bool on) { (void)on; }
    // TankMode off: the player's Uma touched another moving body (car, prop) in the last collision passes.
    virtual bool PlayerTouchingDynamic() { return false; }
    // Debug overlay: world-space line segments (xyz pairs, ARGB colour per segment), drawn on top of the frame by the
    // last main view's camera. Call from the overlay callback.
    virtual void DrawDebugLines(const float* xyz, const uint32_t* colors, int segments) { (void)xyz; (void)colors; (void)segments; }
    // Textured quads in the world (4 corners each, xyz; uv 0,0 / 1,0 / 1,1 / 0,1), alpha blended, depth tested
    // against the scene, no depth write (studio comic eyes)
    virtual void DrawQuads(IDirect3DTexture9* tex, const float* corners, int quads, uint32_t color) { (void)tex; (void)corners; (void)quads; (void)color; }
    // the main view's world -> clip matrix (D3DX row vectors) and viewport, as her last main draw used (studio bone dots)
    virtual bool ViewProjection(D3DXMATRIX& vp, D3DVIEWPORT9& port) { (void)vp; (void)port; return false; }
    // outfit index fitted to the Uma slot car shown in the menu, -1 = none fitted (or not an Uma slot)
    virtual int FrontEndOutfit() = 0;
    // true while drawing her on a menu car (no world: the world clock does not run, there is no runner)
    virtual bool FrontEnd() = 0;
    // a menu screen is up (front end, no world): the studio poses the menu Uma there
    virtual bool InMenus() { return false; }
    // the menu Uma car's place (any time while the menus are up, not only in her draw); the menu floor height
    virtual bool MenuUmaPlace(D3DXMATRIX& out) { (void)out; return false; }
    virtual bool MenuFloor(float& z) { (void)z; return false; }
    // drawing the first menu Uma (the car select turntable shows two while it turns; the studio drives the first)
    virtual bool FrontEndFirstCar() { return true; }
    // the player's car is an Uma slot (she is drawn and runs only then); true when no slots are configured
    virtual bool PlayerIsCarSlot() = 0;
    // which slot (index into InstallCarSlots' list) the menu's Uma car / the player's car is, -1 = none
    virtual int FrontEndSlot() = 0;
    virtual int PlayerSlot() = 0;
    // the Outfit part fitted to the player's car in the world (index in her slot's outfits), -1 unknown
    virtual int PlayerOutfit() { return -1; }
    // world position of the camera of the view being drawn (inside a draw callback); false if unknown
    virtual bool CameraPosition(float out[3]) = 0;
    // the main view's looking direction (unit), from its projection
    virtual bool CameraForward(float out[3]) { (void)out; return false; }

    // Phase 4 Training: on an Uma slot the game's performance shop lists her trainings (rows 0..4) instead of parts;
    // accepting one asks with the game's own dialog, takes the cash (career; free elsewhere, like stock upgrades) and
    // calls train. Texts are read when shown. Called from DllMain-time setup, after InstallCarSlots.
    struct TrainingMenu {
        const char* (*rowLabel)(int slot, int row);
        const char* (*confirmText)(int slot, int row);
        const char* (*noCashText)(int slot, int row);
        const char* (*maxedText)(int slot, int row);  // the row's stat at its cap: an OK dialog instead (session 36)
        bool (*maxed)(int slot, int row);
        int (*price)(int slot, int row);
        void (*train)(int slot, int row);
        bool (*unsaved)();  // training since the last save: the game's "save changes?" check says yes too
        void (*saved)(const char* profile);  // the game just saved this profile: write ours next to it
        void (*deleted)(const char* profile);  // the game deleted this profile: drop ours too
    };
    // the player's profile name ("" = none yet); loading / creating / switching a profile changes it
    virtual const char* ProfileName() = 0;
    // Called every frame: saved cars naming a car type this install no longer has are dropped from the lists (a
    // profile saved with more Uma slots installed than now crashed the car select, 2026-12-04)
    virtual void DropStaleSavedCars() {}
    // Training belongs to a car (gameplay::Training): each car keeps a training id in its own data, saved and copied
    // with it by the game. 0 = untrained. FrontEnd = the car being customized; Player = the car driven now.
    virtual uint32_t FrontEndTrainingId() = 0;
    virtual void SetFrontEndTrainingId(uint32_t id) = 0;
    virtual uint32_t PlayerTrainingId() = 0;
    virtual bool InstallTraining(const TrainingMenu& menu) = 0;

    // Stat bars (session 10): screens showing a car's stock rating bars show an Uma car's 5 stats instead (our edited
    // menu packages from fngDir, game-specific files). get: the 5 bar fills 0..1 and rank texts of slot's car `id`.
    struct StatBars {
        bool (*get)(int slot, uint32_t id, float fill[5], const char* rank[5]);
        // the bar fills 0..1 after training `row` once (the training screen's preview of the highlighted row)
        bool (*after)(int slot, uint32_t id, int row, float fill[5]);
    };
    virtual bool InstallStatBars(const char* fngDir, const StatBars& bars) = 0;

    // Uma gauge (session 11, Vasya): the game's own tachometer while she runs. needle = her stride rate, 1 = the
    // dial's redline (last-spurt cadence); hp 0..1 on the NOS gauge; no gear or shift light. on = false: stock.
    // redline: strides/s where the red arc starts (her cruise cadence; 0 = unknown), on a 0..4 dial
    // arc: red arc image scale x, y and centre offset x, y (HUD units, + = right / down) on top of the fitted frame
    struct HudGauge { bool on = false; float needle = 0, hp = 1, redline = 0; float arc[4] = {1, 1, 0, 0}; bool arcRef = false; };
    // arcRef: show the full reference circle (UMA_REDLINE_REF) instead of her arc, for tuning
    virtual bool InstallHudGauge() = 0;
    virtual void SetHudGauge(const HudGauge& g) = 0;

    // Native subtitles (session 13): the line drawn by the game's own front end engine (our package UMA_HUD.fng from
    // fngDir of InstallStatBars, loaded next to the game's own popup package). Once per frame from the overlay point.
    // alpha 0..1 (fade), scale as [Voice] SubtitleSize. false: not available now, the caller draws it itself.
    virtual bool NativeSubtitle(const char* speaker, const char* text, float alpha, float scale) = 0;

    // Game events for voice lines (session 13), called on the game thread, once per event, races only (not free
    // roam). nis: 0 the race intro cinematic starts, 1 the ending one. go: the player gets control. finish: the player
    // crossed the line, place 1 = won. message: a new career message (SMS / voice mail) arrived.
    struct VoiceEvents { void (*nis)(int which); void (*go)(); void (*finish)(int place); void (*message)(); };
    virtual bool InstallVoiceEvents(const VoiceEvents& ev) = 0;
};

Game* Detect();   // nullptr if the exe isn't a supported game
extern Game* Current;

}  // namespace game
