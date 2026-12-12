// Game-agnostic Uma core: loads .umamdl / .umaanim (docs/FORMAT.md), samples clips, CPU-skins meshes.
// No game or D3D code here; the per-game layer uploads Skinned vertices and draws them.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace uma {

struct Vec3 { float x, y, z; };
struct Quat { float x, y, z, w; };
struct Mat4 { float m[16]; };  // row-major, column vectors: p' = M * p

struct Bone {
    std::string name;
    int parent;
    Mat4 bindWorld, invBind;
    Vec3 restPos; Quat restRot; Vec3 restScale;
};

struct Material {
    std::string name, mainTex, shadTex, baseTex, ctrlTex;  // shad/base/ctrl: toon maps (v2), may be empty
    float st[4];      // scale.xy, offset.xy
    uint32_t flags;   // 1 cutout, 2 blend over, 4 eye
    float spec[4] = {0.5f, 0.5f, 0.5f, 0.15f};  // _SpecularColor rgb, _SpecularPower (<model>.umamat; typical values)
};

struct Vertex { Vec3 pos, normal; float uv[2]; uint16_t bone[4]; float weight[4]; uint8_t color[4]; };

struct SubMesh { uint32_t material; std::vector<uint32_t> indices; };

struct Mesh { std::string name; std::vector<Vertex> verts; std::vector<SubMesh> subs; };

struct Model {
    std::vector<Bone> bones;
    std::vector<Material> materials;
    std::vector<Mesh> meshes;
    bool Load(const char* path, std::string* err = nullptr);
};

struct Track { uint16_t bone, mask; std::vector<float> data; int stride; std::string boneName; };  // name: v2

struct Clip {
    std::string name;
    float rate = 30; uint32_t frames = 0;
    uint32_t loopFrames = 0;  // frames in one loop (trailing copies of frame 0 dropped)
    bool once = false;        // played once (an idle's start / end): all frames, no wrap, held on the last one
    std::vector<Track> tracks;
    bool Load(const char* path, std::string* err = nullptr);
    // UANM v2 (tracks by boneName; data frame-major: pos xyz if mask 1, rot xyzw if mask 2, scale xyz if mask 4)
    bool Save(const char* path) const;
    // v2 clips name their bones: resolve them in this model, dropping tracks of bones it lacks (v1: nothing to do)
    void Bind(const Model& m);
    float Length() const {
        return once ? (frames > 1 ? frames - 1 : 1) / rate : (loopFrames ? loopFrames : frames) / rate;
    }
};

struct LocalPose { Vec3 pos; Quat rot; Vec3 scale; };

// Rest pose, then the clip sampled at time t (looped, linear / nlerp).
void RestPose(const Model& m, std::vector<LocalPose>& out);
void SampleClip(const Clip& c, float t, std::vector<LocalPose>& pose);
// Model-space bone matrices and skinning matrices (boneWorld * invBind).
void ComputeSkin(const Model& m, const std::vector<LocalPose>& pose, std::vector<Mat4>& world, std::vector<Mat4>& skin);

struct SkinnedVertex { Vec3 pos, normal; float uv[2]; float outline; };
void SkinMesh(const Mesh& mesh, const std::vector<Mat4>& skin, std::vector<SkinnedVertex>& out);

}  // namespace uma
