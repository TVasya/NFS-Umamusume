// Game-independent D3D9 side of a character: textures, CPU-skinned vertex/index buffers, draw batches.
// The game layer (game::Game::DrawBatches) decides which shader draws them.
#pragma once
#include "../core/uma_core.h"
#include "../core/uma_spring.h"
#include "../core/uma_face.h"
#include "../game/Game.h"
#include <string>
#include <vector>

namespace render {

class CharacterRenderer {
public:
    CharacterRenderer() = default;
    CharacterRenderer(const CharacterRenderer&) = delete;
    CharacterRenderer& operator=(const CharacterRenderer&) = delete;
    ~CharacterRenderer();  // releases the D3D objects: destroy on the game's thread
    bool Load(IDirect3DDevice9* dev, const std::string& dir, const std::string& model, const std::string& clip);
    // Load split in two: Prepare reads the model, the clip and decodes every texture with its mips (no device: any
    // thread, before the game shows a menu); Upload creates the D3D objects from that on the game's thread (fast).
    // Files are looked up in dir, then in each of shared (in order: the Uma's shared folder, GENERIC): clips,
    // tex\<texture>, and the face (<model>.umaface, else face.umaface). The model itself is in dir.
    bool Prepare(const std::string& dir, const std::string& model, const std::string& clip,
                 const std::vector<std::string>& shared = {});
    bool Upload(IDirect3DDevice9* dev);
    bool Prepared() const { return prepared_; }
    // Sample the clip at time t, skin, rotate into world axes (rot = 3x3 of modelToWorld, D3DX row vectors) and
    // upload. Draw the batches with a translation-only matrix: normals are then true world normals (game lighting).
    const std::vector<game::DrawBatch>& Update(float t, const float rot[9]);
    // Extra clips for blending (0 = the clip given to Load), a file name found like Prepare's files (or a full path).
    // Returns the index, -1 if it failed to load.
    int AddClip(const std::string& file);
    // the first of dir, shared... holding that relative file ("" = none)
    std::string Find(const std::string& file) const;
    // every *.umaanim in dir and the shared folders (file names, sorted, no duplicates): the studio's clip list
    std::vector<std::string> ListClipFiles() const;
    const uma::Clip* GetClip(int i) const { return i >= 0 && i < int(clips_.size()) ? &clips_[i] : nullptr; }
    void SetOnce(int i) { if (i >= 0 && i < int(clips_.size())) clips_[i].once = true; }  // see uma::Clip::once
    struct Layer { int clip; float time, weight; };
    // Weighted blend of clips (weights need not sum to 1; bones a clip lacks stay at rest in that clip).
    const std::vector<game::DrawBatch>& Update(const Layer* layers, int count, const float rot[9]);
    bool Ready() const { return ready_; }
    // Spring bones (hair, ears, tail, skirt: <model>.umaspring next to the model, if any) for the next Update:
    // dt seconds to simulate, motion = the previous frame's model space in this frame's (uma::SpringSet::Apply),
    // nullptr when unknown. reset: start again from the animated pose (outfit shown again, teleport).
    void SetSpringInput(float dt, const float* motion, bool reset, bool enabled = true);
    bool HasSprings() const { return !springs_.Empty(); }
    void SetSpringOptions(float windBase, float windFullSpeed, bool skirtPush, bool hairCollisions = false) {
        springs_.SetWind(windBase, windFullSpeed);
        springs_.SetSkirtPush(skirtPush);
        springs_.SetHairCollisions(hairCollisions);
    }
    void SetHairColliderScale(float s, float maxRadius) { springs_.SetHairColliderScale(s); springs_.SetHairColliderMaxRadius(maxRadius); }
    void SetHairCapsuleMaxRadius(float r) { springs_.SetHairCapsuleMaxRadius(r); }
    void DebugColliders(std::vector<uma::SpringSet::DebugColl>& out) const { springs_.DebugColliders(out); }
    // Eyes (<model>.umaface next to the model, if any) for the next Update: blink weight 0..1, and a model-space
    // point to look at (nullptr = straight ahead of the head), an expression (morph weights, kept by the caller)
    // blended in by exprWeight. The gaze eases toward the target.
    void SetFace(float blink, const float* lookAt, const std::vector<uma::FaceWeight>* expression = nullptr,
                 float exprWeight = 0);
    bool HasFace() const { return !face_.Empty(); }
    const uma::FaceRig& Face() const { return face_; }
    // eye atlas: bit k = PupilA / B / C (column k + 1) is drawn differently from every column before it
    unsigned PupilMask() const { return pupilMask_; }
    // the game's idle tail sway: strength 0..1 while she stands; it fades out once she walks
    void SetTailSway(float s) { tailSway_ = s < 0 ? 0 : s > 1 ? 1 : s; }
    // First person: the Head bone (face, hair, ears with it) scaled to nothing from the next Update on
    void SetHeadHidden(bool hidden) { hideHead_ = hidden; }
    // Model-space position of a bone in the last Update's pose (e.g. "Ankle_L"). false if there is no such bone.
    bool BonePosition(const char* name, float out[3]) const;
    // Studio FK: called in every Update after the clips (and the tail sway), before face and springs; nullptr = none.
    // The hook may change the local pose in place.
    using PoseHook = void (*)(void* user, const uma::Model& m, std::vector<uma::LocalPose>& pose);
    void SetPoseHook(PoseHook h, void* user) { poseHook_ = h; poseHookUser_ = user; }
    // clip export (studio animator): the next Update keeps its pose after the pose hook (before face / springs)
    bool capturePose = false, captured = false;
    std::vector<uma::LocalPose> capturedPose;
    const uma::Model& Skeleton() const { return model_; }
    // the clip pose of the last Update before the hook (CharaStudio's "copy to FK")
    const std::vector<uma::LocalPose>& AnimatedPose() const { return animPose_; }
    const uma::Mat4* BoneMatrixAt(int i) const { return i >= 0 && i < int(world_.size()) ? &world_[i] : nullptr; }
    // model-space position of bone i in the last Update's pose
    bool BonePositionAt(int i, float out[3]) const {
        if (i < 0 || i >= int(world_.size())) return false;
        const float* m = world_[i].m; out[0] = m[3]; out[1] = m[7]; out[2] = m[11];
        return true;
    }
    const std::string& Error() const { return error_; }

private:
    // 56 bytes: world decl reads the first 36; worldbone adds BLENDWEIGHT float4 + BLENDINDICES ubyte4 (bone 0, w 1)
    // + outline: Uma vertex colour r (toon outline width mask), TEXCOORD1 at 56
    struct Vtx { float pos[3], normal[3]; uint32_t color; float uv[2]; float weight[4]; uint8_t index[4]; float outline; };
    uma::Model model_;
    uma::SpringSet springs_;
    uma::FaceRig face_;
    uma::FaceRig::EyeShader eyes_[2];
    unsigned pupilMask_ = 7;  // pupil column / highlights from the last face Apply
    float blink_ = 0, gaze_[2] = {0, 0}; bool look_ = false; uma::Vec3 lookAt_{0, 0, 0};
    const std::vector<uma::FaceWeight>* expr_ = nullptr; float exprWeight_ = 0;
    float springDt_ = 0; bool springMotion_ = false, springsOn_ = true; float springM_[12];
    std::vector<uma::Clip> clips_;
    // tail layer (tail.umaanim, tools/extractor/make_tail.py): the game's idle tail sway under every clip that does
    // not key the tail itself; own clock (spring dt)
    uma::Clip tail_; bool hasTail_ = false; float tailTime_ = 0, tailSway_ = 0.3f, tailW_ = 0;
    std::vector<uma::LocalPose> tailPose_;
    bool ready_ = false, prepared_ = false;
    bool hideHead_ = false;
    struct Image { UINT w = 0, h = 0; std::vector<std::vector<uint32_t>> mips; };  // BGRA (A8R8G8B8), level 0 first
    std::vector<Image> images_;  // per material x 4 (main, shad, base, ctrl); empty = none; freed by Upload
    std::string dir_;
    std::vector<std::string> search_;  // dir_, then the shared folders
    std::vector<uma::LocalPose> layerPose_;
    const std::vector<game::DrawBatch>& Skin(const float rot[9]);
    std::string error_;
    IDirect3DVertexBuffer9* vb_ = nullptr;
    IDirect3DIndexBuffer9* ib_ = nullptr;
    std::vector<IDirect3DTexture9*> textures_;  // per material
    std::vector<game::DrawBatch> batches_;
    std::vector<uint32_t> meshVertexStart_;
    std::vector<uma::LocalPose> pose_, animPose_;
    PoseHook poseHook_ = nullptr; void* poseHookUser_ = nullptr;
    std::vector<uma::Mat4> world_, skin_;
    std::vector<uma::SkinnedVertex> skinned_;
};

}  // namespace render
