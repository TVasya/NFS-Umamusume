#include "Fk.h"
#include <cmath>
#include <cstdio>

namespace studio {

const std::vector<FkGroup>& FkGroups() {
    static const std::vector<FkGroup> g = {
        {"Body", {"Hip", "Waist", "Spine", "Chest"}},
        {"Head", {"Neck", "Head"}},
        {"Arm L", {"Shoulder_L", "Arm_L", "Elbow_L", "Wrist_L"}},
        {"Arm R", {"Shoulder_R", "Arm_R", "Elbow_R", "Wrist_R"}},
        {"Hand L", {"Thumb_01_L", "Thumb_02_L", "Thumb_03_L", "Index_01_L", "Index_02_L", "Index_03_L",
                    "Middle_01_L", "Middle_02_L", "Middle_03_L", "Ring_01_L", "Ring_02_L", "Ring_03_L",
                    "Pinky_01_L", "Pinky_02_L", "Pinky_03_L"}},
        {"Hand R", {"Thumb_01_R", "Thumb_02_R", "Thumb_03_R", "Index_01_R", "Index_02_R", "Index_03_R",
                    "Middle_01_R", "Middle_02_R", "Middle_03_R", "Ring_01_R", "Ring_02_R", "Ring_03_R",
                    "Pinky_01_R", "Pinky_02_R", "Pinky_03_R"}},
        {"Leg L", {"Thigh_L", "Knee_L", "Ankle_L", "Toe_L"}},
        {"Leg R", {"Thigh_R", "Knee_R", "Ankle_R", "Toe_R"}},
        {"Tail", {"Sp_Hi_Tail0_B_00", "Sp_Hi_Tail0_B_01", "Sp_Hi_Tail0_B_02", "Sp_Hi_Tail0_B_03", "Sp_Hi_Tail0_B_04"}},
    };
    return g;
}

uma::Quat Mul(const uma::Quat& a, const uma::Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

uma::Quat EulerDeg(const float e[3]) {
    const float k = 3.14159265f / 360.0f;  // half angle
    const uma::Quat x{std::sin(e[0] * k), 0, 0, std::cos(e[0] * k)};
    const uma::Quat y{0, std::sin(e[1] * k), 0, std::cos(e[1] * k)};
    const uma::Quat z{0, 0, std::sin(e[2] * k), std::cos(e[2] * k)};
    return Mul(Mul(x, y), z);
}

// The bend axis of every finger joint, from the bind pose (session 25, Special Week: fingers point out along +-X,
// palms down, the thumb 2.7 cm below the index knuckle): palm normal n = (index -> pinky) x (finger direction),
// turned to the thumb's side; joint axis = direction x n (a positive turn moves the finger toward the palm); stored
// in the bone's own frame so it holds in any pose.
void Fk::CacheCurl(const uma::Model& m) {
    static const char* const fingers[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
    auto find = [&](const std::string& n) {
        for (int i = 0; i < int(m.bones.size()); ++i) if (m.bones[i].name == n) return i;
        return -1;
    };
    auto pos = [&](int i, float p[3]) { const float* w = m.bones[i].bindWorld.m; p[0] = w[3]; p[1] = w[7]; p[2] = w[11]; };
    auto sub = [](const float* a, const float* b, float* o) { for (int k = 0; k < 3; ++k) o[k] = a[k] - b[k]; };
    auto cross = [](const float* a, const float* b, float* o) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; };
    auto norm = [](float* a) { const float l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); if (l > 1e-8f) for (int k = 0; k < 3; ++k) a[k] /= l; return l; };
    for (int h = 0; h < 2; ++h) {
        const std::string s = h ? "_R" : "_L";
        for (auto& f : curlJoint_[h]) for (auto& j : f) j = CurlJoint{};
        const int i1 = find("Index_01" + s), p1 = find("Pinky_01" + s), m1 = find("Middle_01" + s), m2 = find("Middle_02" + s);
        const int t2 = find("Thumb_02" + s);
        if (i1 < 0 || p1 < 0 || m1 < 0 || m2 < 0) continue;
        float a[3], b[3], c[3], d[3], w[3], n[3];
        pos(i1, a); pos(p1, b); sub(b, a, w);
        pos(m1, a); pos(m2, b); sub(b, a, d);
        cross(w, d, n);
        if (norm(n) < 1e-8f) continue;
        if (t2 >= 0) {  // the palm is on the thumb's side
            pos(t2, b); pos(i1, a); sub(b, a, c);
            if (n[0] * c[0] + n[1] * c[1] + n[2] * c[2] < 0) for (float& x : n) x = -x;
        }
        for (int f = 0; f < 5; ++f)
            for (int j = 0; j < 3; ++j) {
                if (f == 0 && j == 0) continue;  // the thumb's first bone (at the wrist) stays: it barely moves in a curl (Vasya)
                char nm[32];
                sprintf_s(nm, "%s_%02d%s", fingers[f], j + 1, s.c_str());
                const int bi = find(nm);
                if (bi < 0) continue;
                // the joint's direction: to its child joint (the last one: from its parent joint)
                char nx[32];
                sprintf_s(nx, "%s_%02d%s", fingers[f], j < 2 ? j + 2 : j, s.c_str());
                const int other = find(nx);
                if (other < 0) continue;
                float p0[3], p1v[3], dir[3], ax[3];
                pos(bi, p0); pos(other, p1v);
                if (j < 2) sub(p1v, p0, dir); else sub(p0, p1v, dir);
                if (f == 0) {  // the thumb bends across the palm, toward the pinky's base (Vasya: not the fingers' axis)
                    float t[3], pk[3];
                    pos(p1, pk); sub(pk, p0, t);
                    float dl[3] = {dir[0], dir[1], dir[2]}; norm(dl);
                    const float k = t[0] * dl[0] + t[1] * dl[1] + t[2] * dl[2];
                    for (int q = 0; q < 3; ++q) t[q] -= dl[q] * k;  // across the thumb
                    cross(dir, t, ax);
                } else cross(dir, n, ax);
                if (norm(ax) < 1e-8f) continue;
                // into the bone's frame: R^T * ax (R = bindWorld rotation, columns normalised)
                const float* R = m.bones[bi].bindWorld.m;
                float local[3];
                for (int k = 0; k < 3; ++k) {
                    float col[3] = {R[k], R[4 + k], R[8 + k]};
                    norm(col);
                    local[k] = col[0] * ax[0] + col[1] * ax[1] + col[2] * ax[2];
                }
                norm(local);
                curlJoint_[h][f][j].bone = bi;
                for (int k = 0; k < 3; ++k) curlJoint_[h][f][j].axis[k] = local[k];
            }
    }
}

bool Fk::BoneOn(const std::string& bone) const {
    const auto& g = FkGroups();
    for (int i = 0; i < int(g.size()) && i < kFkGroups; ++i)
        for (const char* b : g[i].bones) if (bone == b) return groupOn[i];
    return true;
}

void Fk::Apply(const uma::Model& m, std::vector<uma::LocalPose>& pose) {
    if (cached_ != &m) {
        cached_ = &m;
        index_.clear();
        for (size_t i = 0; i < m.bones.size(); ++i) index_[m.bones[i].name] = int(i);
        CacheCurl(m);
    }
    if (on)
        for (const auto& [name, b] : bones) {
            auto it = index_.find(name);
            if (it == index_.end() || it->second >= int(pose.size()) || !BoneOn(name)) continue;
            uma::Quat q = Mul(b.frozen ? b.base : pose[it->second].rot, EulerDeg(b.euler));
            const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            if (l > 1e-6f) q = {q.x / l, q.y / l, q.z / l, q.w / l};
            pose[it->second].rot = q;
        }
    // finger curl on top, FK on or off (session 33, Vasya: the finger masters must not switch FK on); in the bone's
    // own frame: rot * turn
    for (int h = 0; h < 2; ++h) {
        for (int f = 0; f < 5; ++f) {
            const float deg = curl[h][f] + handCurl[h];
            if (deg == 0) continue;
            const float half = deg * 0.5f * 0.0174533f, sn = std::sin(half), cs = std::cos(half);
            for (const CurlJoint& j : curlJoint_[h][f]) {
                if (j.bone < 0 || j.bone >= int(pose.size())) continue;
                const uma::Quat t{j.axis[0] * sn, j.axis[1] * sn, j.axis[2] * sn, cs};
                uma::Quat q = Mul(pose[j.bone].rot, t);
                const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
                pose[j.bone].rot = {q.x / l, q.y / l, q.z / l, q.w / l};
            }
        }
    }
    // what Save writes: every FK bone as shown now (a clip frame saves as a pose too)
    last_.clear();
    for (const auto& g : FkGroups())
        for (const char* n : g.bones) {
            auto it = index_.find(n);
            if (it != index_.end() && it->second < int(pose.size())) last_[n] = pose[it->second].rot;
        }
}

void Fk::CopyFrom(const uma::Model& m, const std::vector<uma::LocalPose>& pose) {
    bones.clear();
    for (const auto& g : FkGroups())
        for (const char* n : g.bones)
            for (size_t i = 0; i < m.bones.size() && i < pose.size(); ++i)
                if (m.bones[i].name == n) { FkBone& b = bones[n]; b.frozen = true; b.base = pose[i].rot; break; }
    on = true;
}

bool Fk::Save(const std::string& file) const {
    FILE* f = nullptr;
    if (fopen_s(&f, file.c_str(), "w") || !f) return false;
    fprintf(f, "# Uma Studio pose: bone x y z w (local rotation)\n");
    for (const auto& [n, q] : last_) fprintf(f, "%s %.6f %.6f %.6f %.6f\n", n.c_str(), q.x, q.y, q.z, q.w);
    fclose(f);
    return !last_.empty();
}

bool Fk::Load(const std::string& file) {
    FILE* f = nullptr;
    if (fopen_s(&f, file.c_str(), "r") || !f) return false;
    std::map<std::string, FkBone> got;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char name[96]; uma::Quat q;
        if (line[0] == '#' || sscanf_s(line, "%95s %f %f %f %f", name, (unsigned)sizeof name, &q.x, &q.y, &q.z, &q.w) != 5) continue;
        FkBone& b = got[name]; b.frozen = true; b.base = q;
    }
    fclose(f);
    if (got.empty()) return false;
    bones.swap(got);
    on = true;
    return true;
}

}  // namespace studio

namespace studio {
namespace {
// rotation (unit, column vectors: m * p) and translation of a row-major Mat4; scale divided out of the columns
void Decompose(const uma::Mat4& a, uma::Quat& q, uma::Vec3& t, uma::Vec3& s) {
    const float* m = a.m;
    t = {m[3], m[7], m[11]};
    float c[3][3];  // c[col][row]
    for (int col = 0; col < 3; ++col) for (int row = 0; row < 3; ++row) c[col][row] = m[row * 4 + col];
    float sc[3];
    for (int col = 0; col < 3; ++col) {
        sc[col] = std::sqrt(c[col][0] * c[col][0] + c[col][1] * c[col][1] + c[col][2] * c[col][2]);
        if (sc[col] > 1e-8f) for (int row = 0; row < 3; ++row) c[col][row] /= sc[col];
    }
    s = {sc[0], sc[1], sc[2]};
    // r(row, col) = c[col][row]
    const float r00 = c[0][0], r11 = c[1][1], r22 = c[2][2], tr = r00 + r11 + r22;
    if (tr > 0) {
        const float k = std::sqrt(tr + 1) * 2;
        q = {(c[1][2] - c[2][1]) / k, (c[2][0] - c[0][2]) / k, (c[0][1] - c[1][0]) / k, 0.25f * k};
    } else if (r00 > r11 && r00 > r22) {
        const float k = std::sqrt(1 + r00 - r11 - r22) * 2;
        q = {0.25f * k, (c[1][0] + c[0][1]) / k, (c[2][0] + c[0][2]) / k, (c[1][2] - c[2][1]) / k};
    } else if (r11 > r22) {
        const float k = std::sqrt(1 + r11 - r00 - r22) * 2;
        q = {(c[1][0] + c[0][1]) / k, 0.25f * k, (c[2][1] + c[1][2]) / k, (c[2][0] - c[0][2]) / k};
    } else {
        const float k = std::sqrt(1 + r22 - r00 - r11) * 2;
        q = {(c[2][0] + c[0][2]) / k, (c[2][1] + c[1][2]) / k, 0.25f * k, (c[0][1] - c[1][0]) / k};
    }
}
uma::Quat Conj(const uma::Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
uma::Vec3 Rotate(const uma::Quat& q, const uma::Vec3& v) {  // q * v * q^-1
    const uma::Quat p{v.x, v.y, v.z, 0};
    const uma::Quat r = Mul(Mul(q, p), Conj(q));
    return {r.x, r.y, r.z};
}
}  // namespace

void BindPose(const uma::Model& m, std::vector<uma::LocalPose>& pose) {
    static const uma::Model* cached = nullptr;
    static std::vector<uma::LocalPose> local;
    if (cached != &m || local.size() != m.bones.size()) {
        const size_t n = m.bones.size();
        std::vector<uma::Quat> wq(n); std::vector<uma::Vec3> wt(n), ws(n);
        for (size_t i = 0; i < n; ++i) Decompose(m.bones[i].bindWorld, wq[i], wt[i], ws[i]);
        local.assign(n, uma::LocalPose{});
        for (size_t i = 0; i < n; ++i) {
            const int p = m.bones[i].parent;
            uma::LocalPose& l = local[i];
            if (p < 0 || p >= int(n)) { l.pos = wt[i]; l.rot = wq[i]; l.scale = ws[i]; continue; }
            const uma::Quat ip = Conj(wq[p]);
            uma::Vec3 d = Rotate(ip, {wt[i].x - wt[p].x, wt[i].y - wt[p].y, wt[i].z - wt[p].z});
            d = {d.x / (ws[p].x > 1e-6f ? ws[p].x : 1), d.y / (ws[p].y > 1e-6f ? ws[p].y : 1), d.z / (ws[p].z > 1e-6f ? ws[p].z : 1)};
            l.pos = d; l.rot = Mul(ip, wq[i]);
            l.scale = {ws[i].x / (ws[p].x > 1e-6f ? ws[p].x : 1), ws[i].y / (ws[p].y > 1e-6f ? ws[p].y : 1), ws[i].z / (ws[p].z > 1e-6f ? ws[p].z : 1)};
        }
        cached = &m;
    }
    if (pose.size() == local.size()) pose = local;
}

}  // namespace studio
