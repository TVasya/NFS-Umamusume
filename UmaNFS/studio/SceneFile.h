#pragma once
// Uma Studio phase 5 (docs/STUDIO_PLAN.md): scene files <game>\UmaStudio\scenes\<name>.umascene, JSON. Every Uma
// (slot by its folder name, outfit by its folder: stable across slots.json edits), her whole studio pose (place,
// turn, size, clip / T-pose, face, IK / pole / hips targets, foot roll, look) and FK (bones, groups, curls), plus
// the viewport camera. Render cameras and lights join in M4 / M5. Shared code: no game, no D3D.
#include "StudioUi.h"
#include "Anim.h"
#include <string>
#include <vector>

namespace studio {

struct SceneUmaFile {
    std::string slot;    // the slot's folder name (NFSUmaData\<slot>), "" = her own car slot's
    std::string outfit;  // the outfit folder ("" = the slot's default model)
    PoseSettings pose;
    bool fkOn = false;
    std::map<std::string, FkBone> bones;
    bool groupOn[kFkGroups] = {true, true, true, true, true, true, true, true, true};
    float curl[2][5] = {}, handCurl[2] = {};
    std::vector<AnimKey> keys;  // animator keys (M1)
};

struct SceneFile {
    static constexpr int kVersion = 1;
    std::vector<SceneUmaFile> umas;  // [0] = the player's Uma
    bool haveView = false; float eye[3] = {}, yaw = 0, pitch = 0;  // the viewport camera
    std::vector<RenderCam> cams;     // render cameras (M4)
    std::vector<StudioLight> lights; float ambient = 1;  // studio lights (M5)
    Timeline timeline;               // animator settings + markers (playhead not saved)
    int mode = -1;                   // the studio mode it was saved in: 0 Image, 1 Video (-1: older file, unchanged)
    bool haveCar = false; StudioCar car;  // the studio car (session 33): place, wheels, keys, its model's name
    std::vector<StudioCar> addedCars;  // cars added by model (session 34): "cars", each with its "model"
    // who the player was when saved (session 33): "uma" (name = her slot) or "car" (name = the car model); "" older
    std::string playerKind, playerName;
    // an autosave: the scene it was made from (session 41: loading Autosave put "Autosave" in the name box, and the
    // next Overwrite went there instead of the scene being worked on); "" none
    std::string origin;
};

bool SaveSceneFile(const std::string& file, const SceneFile& s);
bool LoadSceneFile(const std::string& file, SceneFile& s, std::string* error = nullptr);

}  // namespace studio
