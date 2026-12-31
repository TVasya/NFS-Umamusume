#pragma once
#include "Game.h"

namespace game {

// NFS Underground 2 1.2 (SPEED2.EXE, also with the 4GB patch). Addresses: re/ug2/NOTES.md and BBFM GameProfile UG2.
class Underground2 : public Game {
public:
    static constexpr uint32_t kEntryPoint = 0x75BCC7;
    const char* Name() const override { return "NFS Underground 2"; }
    bool Install(void (*drawCallback)(bool reflection)) override;
    IDirect3DDevice9* Device() override;
    bool CharacterToWorld(D3DXMATRIX& out) override;
    void DrawBatches(const DrawBatch* batches, int count, const D3DXMATRIX& modelToWorld,
                     RenderMode mode, bool reflection) override;
    void SetPlayerDrivingInput(bool enabled) override;
    bool PlayerTouchingDynamic() override;
    void DrawQuads(IDirect3DTexture9* tex, const float* corners, int quads, uint32_t color) override;
    void DrawDebugLines(const float* xyz, const uint32_t* colors, int segments) override;
    bool ViewProjection(D3DXMATRIX& vp, D3DVIEWPORT9& port) override;
    bool PlayerControls(DriverControls& out) override;
    void SetPlayerCarVisible(bool visible) override;
    bool StudioCarInfo(StudioCarData& out) override;
    void StudioCarSet(const StudioCarPose* pose) override;
    bool StudioCarParts(std::vector<DrawBatch>& batches, std::vector<D3DXMATRIX>& worlds) override;
    void SetStudioCarOutline(bool want) override;
    void SetStudioCarOutlineTarget(int handle) override;
    void StudioCarModels(std::vector<std::string>& names) override;
    int SetStudioCarRoom(int cars) override;
    int StudioCarRoom() override;
    int StudioCarAdd(const char* model) override;
    void StudioCarRemove(int handle) override;
    bool StudioCarInfoOf(int handle, StudioCarData& out, bool* failed) override;
    void StudioCarSetOf(int handle, const StudioCarPose& pose) override;
    void SetSpareTrafficCars(int n) override;
    void SetPlayerEngineMuted(bool muted) override;
    void SetPlayerHeadlightPatch(bool on) override;
    void SetFootOffset(float metres) override;
    void SetOutlineWidth(float w) override;
    void SetGroundLightStrength(float s) override;
    bool InstallOverlay(void (*overlay)()) override;
    void DrawShadow(const D3DXMATRIX& characterToWorld, const D3DXVECTOR3* feet) override;
    bool InstallSimTick(void (*simTick)(float dt)) override;
    bool GetPlayerMotion(PlayerMotion& out) override;
    void DrivePlayer(float yaw, float speed, bool keepTurn) override;
    void SetLaneChange(int dir) override;
    void SetPlayerRunnerRules(bool on) override;
    bool RaceIsDrag() override { return *(int*)0x00890108 || *(uint8_t*)0x0089E7D8; }  // g_tweakIsDragRace, byte_89E7D8
    bool InstallCarSlots(const CarSlot* slots, int count) override;
    void SetAiOpponents(int mode) override;
    int OtherUmas(OtherUma* out, int max) override;
    float PlayerRaceProgress() override;
    bool BlinkHidden(uintptr_t car) override;
    bool InstallFirstPerson(int povType) override;
    void SetFirstPersonEye(const float* eye, const float* at) override;
    bool FirstPersonActive() override;
    bool FirstPersonLookingBack() override;
    bool DriveOtherUma(uintptr_t id, float speed) override;
    void SetUmaTank(bool on) override;
    bool ReplayInput(uint8_t& inOut) override;
    bool ReplayPlaying() override;
    int ReplayGeneration() override;
    void ResetRaceSim() override;
    bool ReplayRecording() override;
    uint32_t WorldClock() override;
    std::vector<uint8_t> SaveRaceSim() override;
    void LoadRaceSim(const std::vector<uint8_t>& b) override;
    void SetWorldFrozen(bool on, float speed = 0) override;
    void SetInputBlocked(bool on) override;
    void SetDrawBeforeWorld(bool on) override;
    bool StepWorldForRender(bool on) override;
    void QueueWorldTime(float seconds) override;
    bool WorldTimePending() override;
    void SetHudHidden(bool on) override;
    void SetStudioCamera(const float* eye, const float* at, const float* up = nullptr, float fovDeg = 0, float nearClip = 0) override;
    float CameraFov() override;
    void* CameraPreview(const float* eye, const float* at, const float* up, float fovDeg, float nearClip = 0) override;
    void SetStreamingPoint(const float* p) override;
    bool GroundAt(float x, float y, float zAbove, float& z) override;
    int FrontEndOutfit() override;
    int PlayerOutfit() override;
    bool FrontEnd() override;
    bool InMenus() override;
    bool MenuUmaPlace(D3DXMATRIX& out) override;
    bool MenuFloor(float& z) override;
    bool FrontEndFirstCar() override;
    bool PlayerIsCarSlot() override;
    int FrontEndSlot() override;
    int PlayerSlot() override;
    bool CameraPosition(float out[3]) override;
    bool CameraForward(float out[3]) override;
    bool InstallTraining(const TrainingMenu& menu) override;
    bool InstallStatBars(const char* fngDir, const StatBars& bars) override;
    bool InstallHudGauge() override;
    void SetHudGauge(const HudGauge& g) override;
    bool NativeSubtitle(const char* speaker, const char* text, float alpha, float scale) override;
    bool InstallVoiceEvents(const VoiceEvents& ev) override;
    const char* ProfileName() override;
    void DropStaleSavedCars() override;
    uint32_t FrontEndTrainingId() override;
    void SetFrontEndTrainingId(uint32_t id) override;
    uint32_t PlayerTrainingId() override;

private:
    void DrawBatchesPass(const DrawBatch* batches, int count, const D3DXMATRIX& modelToWorld, RenderMode mode,
                         bool reflection);
    bool DrawToon(const DrawBatch* batches, int count, const D3DXMATRIX& modelToWorld, bool reflection, bool groundLit);
};

}  // namespace game
