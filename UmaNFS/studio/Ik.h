#pragma once
// Uma Studio phase 4 (docs/STUDIO_PLAN.md): IK. First piece: head look-at (CharaStudio's Neck / LookAt): Neck and
// Head turn toward a model-space point, after FK, before face and springs. Shared code: no game, no D3D.
#include "../core/uma_core.h"
#include <vector>

namespace studio {

// CharaStudio's IK limbs (hand / foot targets): analytic two-bone IK per limb, the elbow / knee bending in the plane
// it already bends in (straight: knees forward, elbows back). Targets in model space.
enum IkLimb { HandL, HandR, FootL, FootR, IkLimbCount };
const char* IkLimbName(int limb);
const char* IkEndBone(int limb);  // Wrist_L / Wrist_R / Ankle_L / Ankle_R
const char* IkMidBone(int limb);
const char* IkRootBone(int limb); // Arm_L / Arm_R / Thigh_L / Thigh_R  // Elbow_L / Elbow_R / Knee_L / Knee_R
const char* IkPoleName(int limb); // "Elbow L" ...
// where an elbow / knee target goes when it is switched on: dist out from the middle joint b along the limb's bend
// (a, b, c = its root, middle and end joints, model space); a (nearly) straight limb: knees forward, elbows back
void PlacePole(int limb, const float a[3], const float b[3], const float c[3], float dist, float out[3]);

class TwoBoneIk {
public:
    bool on[IkLimbCount] = {};
    float target[IkLimbCount][3] = {};
    // elbow / knee targets (CharaStudio's IK elbows / knees, a pole): the limb turns about root -> end until the
    // middle joint points at it
    // the end bone's orientation (model space, row-major, column vectors: its axes as columns); applied after the solve
    bool endOn[IkLimbCount] = {};
    float endRot[IkLimbCount][9] = {};
    // foot roll (deg, feet only, needs endOn): + pivots on the ball of the foot (heel up, the toe bone stays flat),
    // - on the heel (toes up); the target is the ankle's place with no roll
    float roll[IkLimbCount] = {};
    bool poleOn[IkLimbCount] = {};
    float pole[IkLimbCount][3] = {};
    // the body target (model space): the Hip bone is moved there before the limbs solve
    bool hipsOn = false;
    float hips[3] = {};
    float hipsTurn[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // model space, row-major, column vectors: applied to the hip's turn
    void Apply(const uma::Model& m, std::vector<uma::LocalPose>& pose);

private:
    const uma::Model* cached_ = nullptr;
    int chain_[IkLimbCount][3] = {};
    int hip_ = -1;
    int toe_[IkLimbCount] = {-1, -1, -1, -1};
    std::vector<uma::Mat4> world_, skin_;
};

class LookAt {
public:
    float weight = 1;        // 0..1 of the full turn
    float neckShare = 0.4f;  // the neck's part of the turn, the head takes the rest
    float maxDeg = 70;       // per bone, clamped
    // turn Neck then Head of the pose so the face (her bind forward +Z, turned with the head) points at target
    // (model space). No-op if the bones are missing.
    void Apply(const uma::Model& m, std::vector<uma::LocalPose>& pose, const float target[3]);

private:
    const uma::Model* cached_ = nullptr;
    int neck_ = -1, head_ = -1;
    std::vector<uma::Mat4> world_, skin_;
};

}  // namespace studio
