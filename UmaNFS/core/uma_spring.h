// Uma spring bones (CySpring: hair, ears, tail, skirt, ribbons). Port of the game's own native solver
// (CySpringPlugin.dll NativeClothUpdate, decompiled: re/uma/CYSPRING.md section 8). Data: <model>.umaspring written by
// tools/extractor/export_cloth.py. Game-agnostic: works on a Model's local pose in model space.
#pragma once
#include "uma_core.h"
#include <string>
#include <vector>

namespace uma {

class SpringSet {
public:
    bool Load(const char* path, const Model& m, std::string* err = nullptr);
    bool Empty() const { return chains_.empty(); }
    // Wind strength 0..1 = base + her speed (m/s) / fullSpeed (the game's windPowerRate; slow..fast parameters).
    void SetWind(float base, float fullSpeed) { windBase_ = base; windFullSpeed_ = fullSpeed; }
    // Skirt panels pushed open by the knees / ankles (on by default).
    void SetSkirtPush(bool on) { skirtPush_ = on; }
    // head part (hair, ears) against colliders: UmaViewer runs with every collider off (the native solver skips
    // IsEnable 0 and it never sets it), and Gold Ship's hair stuck out behind her with them on (Vasya 2026-11-21)
    void SetHairCollisions(bool on) { hairColl_ = on; }
    // hair colliders' radius x this (only where the head part's chains test them; tuning, Vasya 2026-11-21)
    void SetHairColliderScale(float s) { hairScale_ = s > 0 ? s : 1.0f; }
    // hair ignores colliders bigger than this (m, before the scale): the giant chest spheres (1.65 / 2.8 m, centred
    // metres in front of her) shoved leaning hair out behind her; the game likely keeps them off (IsEnable)
    void SetHairColliderMaxRadius(float r) { hairMaxR_ = r; }
    // capsules thicker than this are not for hair: Gold Ship's chest capsule (0.18 m, across her chest) reached past
    // her shoulders and shoved her side hair out in shrugs (2026-11-21); the arm / elbow ones (0.04-0.05 m) stay
    void SetHairCapsuleMaxRadius(float r) { hairCapR_ = r; }
    // Debug view: every collider in the last Apply's pose (model space), radius as the hair sees it when hair uses it
    struct DebugColl { int type; Vec3 a, b; float radius; bool hair, body, skipped, hairSkips; };
    void DebugColliders(std::vector<DebugColl>& out) const;
    // The next Apply starts from the animated pose (and settles it with a warm-up).
    void Reset() { started_ = false; speed_ = 0; acc_ = 0; }
    // Moves the chains' bones in pose (local rotations) by dt seconds of simulation (fixed 60 Hz steps).
    // motion (optional, 3x4 row-major, p' = R p + t): the previous frame's model space expressed in this frame's
    // (inv(world now) * world before); it carries her own movement into the springs as inertia.
    void Apply(const Model& m, std::vector<LocalPose>& pose, float dt, const float* motion = nullptr);

private:
    struct Coll { int bone, type, inner; float radius, distance; Vec3 a, b, normal; };
    struct Node {
        int bone;
        Vec3 axis; float length;  // tip in the bone's space: unit direction and length
        float stiffness, drag, gravity, radius;
        float windV[2], windH[2];  // vertical / horizontal wind rates, slow and fast
        bool limit; float minX, minY, maxX, maxY;  // degrees, deviation from the animated pose
        std::vector<int> colls;
        Vec3 cur, prev;  // tip particle, model space
    };
    struct Chain { std::vector<Node> nodes; float applyRate; int part = 1, panel = -1; float phase = 0; };
    // per CySpring part (0 head, 1 body, 2 tail): the container's wind (CySpring wind control, re/uma/CYSPRING.md 3.5)
    struct Wind { bool on = false, vertical = false, horizontal = false; float center[2], vCycle[2], hCycle[2], vWidth[2], hWidth[2]; };
    Wind wind_[3];
    float windBase_ = 0.0f, windFullSpeed_ = 20.0f, windTime_ = 0, speed_ = 0;
    bool skirtPush_ = true;
    bool hairColl_ = false;
    float hairScale_ = 1.0f, hairMaxR_ = 1.0f, hairCapR_ = 0.1f;
    bool HairIgnores(int type, float radius) const { return radius > hairMaxR_ || (type == 2 && radius > hairCapR_); }
    // skirt leg push (SkirtParamDataAsset + CySpringPlugin NativeSkirtUpdate): per panel a plane its chain stays in front of
    struct Skirt { int center = -1, knee[2] = {-1, -1}, ankle[2] = {-1, -1}; float kneeRadius = 0, ankleRadius = 0, influence = 0, maxInfluence = 0; };
    struct Panel { int root, child; bool checkR, checkL; bool active; Vec3 point, normal; };
    Skirt skirt_;
    std::vector<Panel> panels_;
    void UpdatePanels(const Model& m);
    std::vector<Coll> colls_;
    std::vector<Chain> chains_;
    bool started_ = false;
    float acc_ = 0;
    std::vector<Vec3> gpos_;  // animated model-space bone positions / rotations (scale ignored)
    std::vector<Quat> grot_;
    std::vector<LocalPose> anim_;  // the animated pose of this frame: every step starts from it
    void Solve(const Model& m, std::vector<LocalPose>& pose, bool integrate);
};

}  // namespace uma
