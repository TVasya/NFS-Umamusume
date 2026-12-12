// Uma face: eyes, eyebrows and mouth as the game drives them (Gallop.FaceDrivenKeyTarget, read from UmaViewer,
// re/uma/FACE.md). Bone-driven morphs: each part's bones are set to its Base morph (absolute local TRS), then every
// morph adds weight * its delta; rotations are summed as Maya euler degrees and converted at the end
// (RotationConvert.fromMaya). Blink = eye CloseA, gaze = eye XRange / YRange, expressions = face_type_data presets
// (lists of morph weights, tools/extractor/make_idles.py).
// Data: <model>.umaface (tools/extractor/export_face.py), in Unity space; the pose is mirrored X like the packs.
#pragma once
#include "uma_core.h"

#include <map>

namespace uma {

struct FaceWeight { uint8_t part, id, side; float weight; };  // part 0 eye, 1 eyebrow, 2 mouth; side 0 R, 1 L

// "part.id.side*weight ..." (comma or space separated; clips.txt variant=file;...) -> weights, bad items skipped
std::vector<FaceWeight> ParseFace(const std::string& s);

struct FaceRig {
    enum Part { Eye, Eyebrow, Mouth, PartCount };
    enum { EyeClose = 2, EyeXRange = 20, EyeYRange = 21 };
    struct Entry { int bone; Vec3 pos, rot, scale; };
    std::map<uint32_t, std::vector<Entry>> morphs;  // key = part << 16 | id << 8 | side
    // Eye_base_info / Eye_big_info / Eye_small_info: not mesh bones but values for the game's eye shader (umaface data,
    // session 25): base position x * 100 = the eye atlas column (_MainTex is 4 columns: PupilA / B / C = 1 / 2 / 3),
    // big / small scale x = their highlight on / off. Kept by key like morphs; which 0 base, 1 big, 2 small.
    struct Info { int which; float posX, scaleX; };
    std::map<uint32_t, std::vector<Info>> info;
    struct EyeShader { float column = 0, high[2] = {1, 1}; };  // per side (0 R, 1 L)
    float eyeHeight = 0;  // gaze origin over the head bone (head_center_offset_y)
    // XRange moves the eyes unevenly (Special Week: R 8.6 mm, L 4.8 mm for +1, both the same way): right for one
    // direction only. Looking the other way the shares are swapped (our mirror, session 25): |XRange| per side.
    float eyeXMag[2] = {1, 1};
    int head = -1;        // the Head bone

    bool Load(const char* path, const Model& m, std::string* err = nullptr);
    bool Empty() const { return morphs.empty(); }
    // the morph ids this rig has for a part (either side), ascending
    std::vector<int> Ids(int part) const {
        std::vector<int> out;
        for (const auto& kv : morphs) {
            if (int(kv.first >> 16) != part) continue;
            const int id = int(kv.first >> 8 & 0xff);
            if (out.empty() || out.back() != id) out.push_back(id);
        }
        return out;
    }
    // close = blink 0..1, gaze = XRange / YRange -1..1 (SetEyeTrack: the right eye's Y negated), expression =
    // morph weights scaled by exprWeight (0..1, its blend). Overwrites the face bones' local pose.
    void Apply(std::vector<LocalPose>& pose, float close, float gazeX, float gazeY,
               const std::vector<FaceWeight>* expression, float exprWeight, EyeShader* eyes = nullptr) const;
    // GetEyeTrackRotation: gaze weights toward a model-space point, from the head bone's model-space matrix
    // (yaw / 35 degrees, pitch / 25 degrees, clamped to -1..1).
    void Gaze(const std::vector<Mat4>& world, const Vec3& target, float& x, float& y) const;

private:
    static uint32_t Key(int part, int id, int side) { return uint32_t(part) << 16 | uint32_t(id) << 8 | uint32_t(side); }
};

}  // namespace uma
