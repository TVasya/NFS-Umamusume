#pragma once
// Uma Studio FK (docs/STUDIO_PLAN.md, phase 3): per-bone rotations by bone NAME, so a pose made on one Uma loads on
// any other. Applied after the clip is sampled, before face and springs (hair / skirt then settle around it).
// Shared code: no game, no D3D.
#include "../core/uma_core.h"
#include <map>
#include <string>
#include <vector>

namespace studio {

struct FkBone {
    bool frozen = false;          // base holds a copied / loaded rotation; else the clip's live rotation is the base
    uma::Quat base{0, 0, 0, 1};
    float euler[3] = {0, 0, 0};   // degrees, the bone's own X / Y / Z, on top of the base
};

// CharaStudio's FK groups (hair, skirt, ears, tail are springs: not posed by hand here)
struct FkGroup { const char* name; std::vector<const char*> bones; };
constexpr int kFkGroups = 9;  // Body .. Leg R, Tail (Vasya: tail FK in posing too; the sway stays on top)
const std::vector<FkGroup>& FkGroups();

class Fk {
public:
    bool on = false;
    std::map<std::string, FkBone> bones;  // only touched bones
    // CharaStudio's FKInfo group toggles (toggleBody, toggleNeck, ...): a group off follows the motion, its bones
    // keep their FK values for when it comes back on
    bool groupOn[kFkGroups] = {true, true, true, true, true, true, true, true, true};
    bool BoneOn(const std::string& bone) const;
    // finger curl (Rigify super_finger: every joint of a finger bends by the same angle; Auto-Rig Pro's Grasp: one
    // value for the whole hand on top). Degrees per joint, toward the palm; [hand 0 L, 1 R][Thumb Index Middle Ring
    // Pinky]. Applied after the FK bones, only with the hand's FK group on (docs/navyki/rigging_controls.md).
    float curl[2][5] = {};
    float handCurl[2] = {};

    // the pose of the model, in place (bones by name, cached per model)
    void Apply(const uma::Model& m, std::vector<uma::LocalPose>& pose);
    // CharaStudio's "copy to FK": every FK group bone takes the current (clip) rotation, offsets cleared
    void CopyFrom(const uma::Model& m, const std::vector<uma::LocalPose>& pose);
    void Reset() { bones.clear(); }
    // the final rotations (base * offset) of the last Apply, written as "bone x y z w" lines
    bool Save(const std::string& file) const;
    bool Load(const std::string& file);  // frozen bases, offsets 0; on = true

private:
    const uma::Model* cached_ = nullptr;
    std::map<std::string, int> index_;
    std::map<std::string, uma::Quat> last_;  // final rotations of the last Apply (for Save)
    // per hand, finger, joint: the bone index and its bend axis in the bone's own frame (from the bind pose)
    struct CurlJoint { int bone = -1; float axis[3] = {}; };
    CurlJoint curlJoint_[2][5][3];
    void CacheCurl(const uma::Model& m);
};

uma::Quat EulerDeg(const float e[3]);
uma::Quat Mul(const uma::Quat& a, const uma::Quat& b);  // a then b in a's frame (column vectors: a * b)

}  // namespace studio

namespace studio {
// The bind pose (the model's skinning pose: Uma's T-pose) as local poses: each bone's bindWorld relative to its
// parent's. Cached per model. The studio's default base (Motion "T-pose"), so FK / finger curl start from the rest.
void BindPose(const uma::Model& m, std::vector<uma::LocalPose>& pose);
}  // namespace studio
