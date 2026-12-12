#include "uma_face.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <map>

namespace uma {

namespace {

// RotationConvert.fromMaya (UmaViewer): euler degrees -> Unity quaternion.
Quat FromMaya(const Vec3& e) {
    const float k = 3.14159265f / 360.0f;  // degrees -> half radians
    float c = std::cos(e.x * k), d = std::cos(e.y * k), f = std::cos(e.z * k);
    float s = std::sin(e.x * k), g = std::sin(e.y * k), h = std::sin(e.z * k);
    return {s * d * f - c * g * h, c * g * f + s * d * h, c * d * h - s * g * f, c * d * f + s * g * h};
}

}  // namespace

std::vector<FaceWeight> ParseFace(const std::string& s) {
    std::vector<FaceWeight> out;
    size_t a = 0;
    while (a < s.size()) {
        size_t b = s.find_first_of(", ", a);
        if (b == std::string::npos) b = s.size();
        unsigned part, id, side; float w;
        if (sscanf_s(s.substr(a, b - a).c_str(), " %u.%u.%u*%f", &part, &id, &side, &w) == 4 && part < 3)
            out.push_back({uint8_t(part), uint8_t(id), uint8_t(side), w});
        a = b + 1;
    }
    return out;
}

bool FaceRig::Load(const char* path, const Model& m, std::string* err) {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") || !f) { if (err) *err = "cannot open"; return false; }
    auto rd = [&](void* p, size_t n) { return fread(p, 1, n, f) == n; };
    char magic[4];
    uint32_t groups = 0;
    bool ok = rd(magic, 4) && rd(&eyeHeight, 4) && rd(&groups, 4);
    const bool v2 = ok && !memcmp(magic, "UFC2", 4);
    ok = ok && (v2 || !memcmp(magic, "UFC1", 4));  // v1: eyes only, no part byte
    std::map<std::string, int> bones;
    for (size_t i = 0; i < m.bones.size(); ++i) bones[m.bones[i].name] = int(i);
    for (uint32_t g = 0; ok && g < groups; ++g) {
        uint8_t part = 0, id, side; uint32_t n;
        ok = (!v2 || rd(&part, 1)) && rd(&id, 1) && rd(&side, 1) && rd(&n, 4);
        auto& list = morphs[Key(part, id, side)];
        for (uint32_t i = 0; ok && i < n; ++i) {
            uint8_t len; char name[256] = {};
            float v[9];
            ok = rd(&len, 1) && rd(name, len) && rd(v, sizeof v);
            auto b = bones.find(name);
            if (ok && b == bones.end() && part == 0) {  // the eye shader's info values (not in the mesh's bones)
                const std::string nm = name;
                const int which = nm.rfind("Eye_base_info", 0) == 0 ? 0 : nm.rfind("Eye_big_info", 0) == 0 ? 1
                                : nm.rfind("Eye_small_info", 0) == 0 ? 2 : -1;
                if (which >= 0) info[Key(part, id, side)].push_back({which, v[0], v[6]});
            }
            if (ok && b != bones.end())
                list.push_back({b->second, {v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}});
        }
    }
    fclose(f);
    if (auto h = bones.find("Head"); h != bones.end()) head = h->second;
    for (int side = 0; side < 2; ++side) {  // the eyes' XRange travel (largest position delta)
        float best = 0;
        auto it = morphs.find(Key(Eye, EyeXRange, side));
        if (it != morphs.end())
            for (const auto& e : it->second) best = std::max(best, std::sqrt(e.pos.x * e.pos.x + e.pos.y * e.pos.y + e.pos.z * e.pos.z));
        eyeXMag[side] = best > 1e-6f ? best : 1;
    }
    if (!ok) { morphs.clear(); if (err) *err = "bad .umaface"; }
    return ok;
}

void FaceRig::Apply(std::vector<LocalPose>& pose, float close, float gazeX, float gazeY,
                    const std::vector<FaceWeight>* expression, float exprWeight, EyeShader* eyes) const {
    if (eyes)
        for (int side = 0; side < 2; ++side) {  // Base values, then every weighted morph's delta (as the bones)
            float v[3][2] = {{0, 0}, {0, 1}, {0, 1}};  // which -> posX, scaleX
            // the column is a code (0.01 per column), not something to blend: summed, PupilB at half weight read as
            // 0.01 = PupilA's column (its shine gone, Vasya 2026-11-22). The strongest pupil morph at >= 0.5 picks it.
            float colW = 0, colPick = -1;
            auto addInfo = [&](int id, float w) {
                auto it = info.find(Key(Eye, id, side));
                if (it == info.end()) return;
                for (const Info& e : it->second) {
                    if (e.which == 0) {
                        if (e.posX != 0 && w >= 0.5f && w > colW) { colW = w; colPick = e.posX; }
                        continue;
                    }
                    v[e.which][1] += e.scaleX * w;
                }
            };
            auto base = info.find(Key(Eye, 0, side));
            if (base != info.end()) {
                v[1][1] = v[2][1] = 0;  // Base holds absolute values
                for (const Info& e : base->second) { v[e.which][0] = e.posX; v[e.which][1] = e.scaleX; }
            }
            if (expression && exprWeight > 0)
                for (const auto& x : *expression) if (x.part == Eye && x.side == side && x.id) addInfo(x.id, x.weight * exprWeight);
            EyeShader& o = eyes[side];
            o.column = std::floor((colPick >= 0 ? colPick : v[0][0]) * 100 + 0.5f);
            o.column = o.column < 0 ? 0 : o.column > 3 ? 3 : o.column;
            for (int k = 0; k < 2; ++k) o.high[k] = v[1 + k][1] < 0 ? 0 : v[1 + k][1] > 1 ? 1 : v[1 + k][1];
        }
    struct Acc { Vec3 pos, rot, scale; };
    for (int part = 0; part < PartCount; ++part) {
        for (int side = 0; side < 2; ++side) {
            auto base = morphs.find(Key(part, 0, side));
            if (base == morphs.end()) continue;
            std::map<int, Acc> acc;  // only the Base morph's bones (every morph's bones are among them)
            for (const auto& e : base->second) acc[e.bone] = {e.pos, e.rot, e.scale};
            auto add = [&](int id, float w) {
                if (w == 0) return;
                auto mo = morphs.find(Key(part, id, side));
                if (mo == morphs.end()) return;
                for (const auto& e : mo->second) {
                    auto a = acc.find(e.bone);
                    if (a == acc.end()) continue;
                    Acc& t = a->second;
                    t.pos = {t.pos.x + e.pos.x * w, t.pos.y + e.pos.y * w, t.pos.z + e.pos.z * w};
                    t.rot = {t.rot.x + e.rot.x * w, t.rot.y + e.rot.y * w, t.rot.z + e.rot.z * w};
                    t.scale = {t.scale.x + e.scale.x * w, t.scale.y + e.scale.y * w, t.scale.z + e.scale.z * w};
                }
            };
            if (expression && exprWeight > 0)
                for (const auto& x : *expression)
                    if (x.part == part && x.side == side) add(x.id, x.weight * exprWeight);
            if (part == Eye) {
                add(EyeClose, close);
                // negative X: the shares mirrored (this side moves as much as the other one does for +X)
                add(EyeXRange, gazeX >= 0 ? gazeX : gazeX * eyeXMag[1 - side] / eyeXMag[side]);
                add(EyeYRange, side == 0 ? -gazeY : gazeY);
            }
            for (const auto& [b, t] : acc) {
                if (b >= int(pose.size())) continue;
                Quat q = FromMaya(t.rot);
                pose[b].pos = {-t.pos.x, t.pos.y, t.pos.z};  // Unity -> pack space (mirror X), as pack_uma.py
                pose[b].rot = {q.x, -q.y, -q.z, q.w};
                pose[b].scale = t.scale;
            }
        }
    }
}

void FaceRig::Gaze(const std::vector<Mat4>& world, const Vec3& target, float& x, float& y) const {
    x = y = 0;
    if (head < 0 || head >= int(world.size())) return;
    const float* m = world[head].m;  // row-major, column vectors: axis i = column i
    Vec3 ax[3];
    for (int i = 0; i < 3; ++i) {
        Vec3 a = {m[i], m[4 + i], m[8 + i]};
        float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
        ax[i] = l > 1e-6f ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 0, 0};
    }
    // target - head.up * eyeHeight, in the head's frame
    Vec3 p = {target.x - m[3] - ax[1].x * eyeHeight, target.y - m[7] - ax[1].y * eyeHeight,
              target.z - m[11] - ax[1].z * eyeHeight};
    float lx = -(p.x * ax[0].x + p.y * ax[0].y + p.z * ax[0].z);  // back to Unity's X
    float ly = p.x * ax[1].x + p.y * ax[1].y + p.z * ax[1].z;
    float lz = p.x * ax[2].x + p.y * ax[2].y + p.z * ax[2].z;
    float l = std::sqrt(lx * lx + ly * ly + lz * lz);
    if (l < 1e-4f) return;
    const float deg = 57.2957795f;
    float yaw = std::atan2(lx, lz) * deg;            // LookRotation euler y
    float pitch = std::asin(ly / l) * deg;           // -euler x
    auto clamp = [](float v) { return v < -1 ? -1.0f : v > 1 ? 1.0f : v; };
    x = clamp(yaw / 35.0f);
    y = clamp(pitch / 25.0f);
}

}  // namespace uma
