#include "Ik.h"
#include <cstring>
#include "Fk.h"
#include <algorithm>
#include <cmath>

namespace studio {

namespace {
// rotation part of a row-major, column-vector matrix (columns normalised: bones may carry scale) as a quaternion
uma::Quat QuatOf(const uma::Mat4& M) {
    float r[3][3];
    for (int j = 0; j < 3; ++j) {
        const float l = std::sqrt(M.m[j] * M.m[j] + M.m[4 + j] * M.m[4 + j] + M.m[8 + j] * M.m[8 + j]);
        for (int i = 0; i < 3; ++i) r[i][j] = l > 1e-8f ? M.m[i * 4 + j] / l : 0;
    }
    uma::Quat q;
    const float t = r[0][0] + r[1][1] + r[2][2];
    if (t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q = {(r[2][1] - r[1][2]) / s, (r[0][2] - r[2][0]) / s, (r[1][0] - r[0][1]) / s, s / 4};
    } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
        const float s = std::sqrt(1 + r[0][0] - r[1][1] - r[2][2]) * 2;
        q = {s / 4, (r[0][1] + r[1][0]) / s, (r[0][2] + r[2][0]) / s, (r[2][1] - r[1][2]) / s};
    } else if (r[1][1] > r[2][2]) {
        const float s = std::sqrt(1 + r[1][1] - r[0][0] - r[2][2]) * 2;
        q = {(r[0][1] + r[1][0]) / s, s / 4, (r[1][2] + r[2][1]) / s, (r[0][2] - r[2][0]) / s};
    } else {
        const float s = std::sqrt(1 + r[2][2] - r[0][0] - r[1][1]) * 2;
        q = {(r[0][2] + r[2][0]) / s, (r[1][2] + r[2][1]) / s, s / 4, (r[1][0] - r[0][1]) / s};
    }
    return q;
}
uma::Quat Conj(const uma::Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
void Norm(float* v) { const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l > 1e-8f) for (int i = 0; i < 3; ++i) v[i] /= l; }
// (rotation part of A * B) applied to v, A and B row-major column-vector
void MulDir(const uma::Mat4& A, const uma::Mat4& B, const float v[3], float out[3]) {
    float t[3];
    for (int i = 0; i < 3; ++i) t[i] = B.m[i * 4] * v[0] + B.m[i * 4 + 1] * v[1] + B.m[i * 4 + 2] * v[2];
    for (int i = 0; i < 3; ++i) out[i] = A.m[i * 4] * t[0] + A.m[i * 4 + 1] * t[1] + A.m[i * 4 + 2] * t[2];
}
// the shortest turn from unit a to unit b, scaled to frac of its angle and clamped to maxRad
uma::Quat FromTo(const float a[3], const float b[3], float frac, float maxRad) {
    float ax[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    const float s = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    const float c = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    if (s < 1e-6f) return {0, 0, 0, 1};
    for (float& x : ax) x /= s;
    const float ang = std::min(std::atan2(s, c) * frac, maxRad);
    const float h = std::sin(ang * 0.5f);
    return {ax[0] * h, ax[1] * h, ax[2] * h, std::cos(ang * 0.5f)};
}
}  // namespace

namespace {
const char* const kLimbs[IkLimbCount][4] = {{"Hand L", "Arm_L", "Elbow_L", "Wrist_L"},
                                            {"Hand R", "Arm_R", "Elbow_R", "Wrist_R"},
                                            {"Foot L", "Thigh_L", "Knee_L", "Ankle_L"},
                                            {"Foot R", "Thigh_R", "Knee_R", "Ankle_R"}};
void Pos(const uma::Mat4& M, float p[3]) { p[0] = M.m[3]; p[1] = M.m[7]; p[2] = M.m[11]; }
float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void Cross(const float* a, const float* b, float* o) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
float Len(const float* a) { return std::sqrt(Dot(a, a)); }
uma::Quat AxisAngle(const float ax[3], float rad) { const float h = std::sin(rad * 0.5f); return {ax[0] * h, ax[1] * h, ax[2] * h, std::cos(rad * 0.5f)}; }
float SafeAcos(float c) { return std::acos(std::max(-1.0f, std::min(1.0f, c))); }
// the shortest turn taking unit a onto unit b (opposite: half a turn about any axis across a)
uma::Quat Shortest(const float a[3], const float b[3]) {
    const float c = Dot(a, b);
    if (c < -0.99999f) {
        float ax[3], side[3] = {1, 0, 0};
        if (std::fabs(a[0]) > 0.9f) side[0] = 0, side[1] = 1;
        Cross(a, side, ax); Norm(ax);
        return {ax[0], ax[1], ax[2], 0};
    }
    return FromTo(a, b, 1, 4.0f);
}
// a world turn on bone b: local' = parent^-1 * turn * parent * local
void TurnBone(const uma::Model& m, const std::vector<uma::Mat4>& world, std::vector<uma::LocalPose>& pose, int b, const uma::Quat& turn) {
    const int p = m.bones[b].parent;
    const uma::Quat P = p >= 0 ? QuatOf(world[p]) : uma::Quat{0, 0, 0, 1};
    uma::Quat q = Mul(Mul(Mul(Conj(P), turn), P), pose[b].rot);
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    pose[b].rot = {q.x / l, q.y / l, q.z / l, q.w / l};
}
}  // namespace

const char* IkLimbName(int limb) { return limb >= 0 && limb < IkLimbCount ? kLimbs[limb][0] : ""; }
const char* IkEndBone(int limb) { return limb >= 0 && limb < IkLimbCount ? kLimbs[limb][3] : ""; }
const char* IkRootBone(int limb) { return limb >= 0 && limb < IkLimbCount ? kLimbs[limb][1] : ""; }
const char* IkMidBone(int limb) { return limb >= 0 && limb < IkLimbCount ? kLimbs[limb][2] : ""; }
const char* IkPoleName(int limb) {
    static const char* const n[IkLimbCount] = {"Elbow L", "Elbow R", "Knee L", "Knee R"};
    return limb >= 0 && limb < IkLimbCount ? n[limb] : "";
}
void PlacePole(int limb, const float a[3], const float b[3], const float c[3], float dist, float out[3]) {
    // the bend = b's offset from the line a -> c, square to it. It was b minus the middle of a and c: elbows and knees
    // are not halfway, so on a straight limb that ran along it (elbow targets on her other side, knee targets up the
    // thigh; Vasya session 41)
    float ax[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]}, v[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const float reach = Len(ax);
    Norm(ax);
    auto square = [&](float* x) { const float d = Dot(x, ax); for (int i = 0; i < 3; ++i) x[i] -= ax[i] * d; };
    square(v);
    if (Len(v) < 0.02f * reach) {  // straight, or a rest pose's millimetres: no bend to follow
        const bool leg = limb >= FootL;
        v[0] = 0; v[1] = 0; v[2] = leg ? 1.0f : -1.0f;
        square(v);
        if (Len(v) < 0.3f) {  // the limb points that way itself (an arm held out in front): knee up, elbow down
            v[0] = 0; v[1] = leg ? 1.0f : -1.0f; v[2] = 0;
            square(v);
        }
    }
    Norm(v);
    for (int i = 0; i < 3; ++i) out[i] = b[i] + v[i] * dist;
}

// Analytic two-bone IK (law of cosines; the method in Ryan Juckett's / Daniel Holden's write-ups): bend the middle
// joint so the chain's reach equals the target distance, then swing the root so the end lands on the target.
namespace {
// a bone's model-space orientation N (column vectors, unit columns) into its local rotation: parent^T * N
void SetModelRot(const uma::Model& m, std::vector<uma::LocalPose>& pose, std::vector<uma::Mat4>& world,
                 std::vector<uma::Mat4>& skin, int bone, const float N[9]) {
    if (bone < 0 || bone >= int(pose.size())) return;
    float P[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const int p = m.bones[bone].parent;
    if (p >= 0) {
        uma::ComputeSkin(m, pose, world, skin);
        for (int c = 0; c < 3; ++c) {
            float col[3] = {world[p].m[c], world[p].m[4 + c], world[p].m[8 + c]};
            const float l = std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]);
            for (int r = 0; r < 3; ++r) P[r * 3 + c] = l > 1e-8f ? col[r] / l : 0;
        }
    }
    float L[9];
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) L[r * 3 + c] = P[r] * N[c] + P[3 + r] * N[3 + c] + P[6 + r] * N[6 + c];
    uma::Quat q;
    const float tr = L[0] + L[4] + L[8];
    if (tr > 0) { const float k = std::sqrt(tr + 1) * 2; q = {(L[7] - L[5]) / k, (L[2] - L[6]) / k, (L[3] - L[1]) / k, 0.25f * k}; }
    else if (L[0] > L[4] && L[0] > L[8]) { const float k = std::sqrt(1 + L[0] - L[4] - L[8]) * 2; q = {0.25f * k, (L[1] + L[3]) / k, (L[2] + L[6]) / k, (L[7] - L[5]) / k}; }
    else if (L[4] > L[8]) { const float k = std::sqrt(1 + L[4] - L[0] - L[8]) * 2; q = {(L[1] + L[3]) / k, 0.25f * k, (L[5] + L[7]) / k, (L[2] - L[6]) / k}; }
    else { const float k = std::sqrt(1 + L[8] - L[0] - L[4]) * 2; q = {(L[2] + L[6]) / k, (L[5] + L[7]) / k, 0.25f * k, (L[3] - L[1]) / k}; }
    const float ql = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (ql > 1e-8f) { q.x /= ql; q.y /= ql; q.z /= ql; q.w /= ql; pose[bone].rot = q; }
}
}  // namespace

void TwoBoneIk::Apply(const uma::Model& m, std::vector<uma::LocalPose>& pose) {
    if (cached_ != &m) {
        cached_ = &m;
        for (int l = 0; l < IkLimbCount; ++l)
            for (int k = 0; k < 3; ++k) {
                chain_[l][k] = -1;
                for (int i = 0; i < int(m.bones.size()); ++i) if (m.bones[i].name == kLimbs[l][k + 1]) { chain_[l][k] = i; break; }
            }
        hip_ = -1;
        for (int i = 0; i < int(m.bones.size()); ++i) if (m.bones[i].name == "Hip") { hip_ = i; break; }
        for (int l = 0; l < IkLimbCount; ++l) {
            toe_[l] = -1;
            if (l < FootL) continue;
            const char* tn = l == FootL ? "Toe_L" : "Toe_R";
            for (int i = 0; i < int(m.bones.size()); ++i) if (m.bones[i].name == tn) { toe_[l] = i; break; }
        }
    }
    // hips: its local position = the parent's world inverse applied to the target (rotation / scale of the parent
    // undone column by column; the parent frame is orthogonal)
    if (hipsOn && hip_ >= 0 && hip_ < int(pose.size())) {
        const int p = m.bones[hip_].parent;
        if (p < 0) {
            pose[hip_].pos = {hips[0], hips[1], hips[2]};
        } else {
            uma::ComputeSkin(m, pose, world_, skin_);
            const float* W = world_[p].m;
            const float d[3] = {hips[0] - W[3], hips[1] - W[7], hips[2] - W[11]};
            float l[3];
            for (int c = 0; c < 3; ++c) {
                const float col[3] = {W[c], W[4 + c], W[8 + c]};
                const float s2 = col[0] * col[0] + col[1] * col[1] + col[2] * col[2];
                l[c] = s2 > 1e-12f ? (d[0] * col[0] + d[1] * col[1] + d[2] * col[2]) / s2 : 0;
            }
            pose[hip_].pos = {l[0], l[1], l[2]};
        }
        // the turn: new hip world rotation = hipsTurn * its world rotation now; back into the parent's frame
        const float* T = hipsTurn;
        if (!(T[0] == 1 && T[4] == 1 && T[8] == 1 && T[1] == 0 && T[2] == 0 && T[3] == 0 && T[5] == 0 && T[6] == 0 && T[7] == 0)) {
            uma::ComputeSkin(m, pose, world_, skin_);
            float H[9], P[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            auto rot3 = [](const uma::Mat4& M, float o[9]) {  // its rotation, columns normalised
                for (int c = 0; c < 3; ++c) {
                    float col[3] = {M.m[c], M.m[4 + c], M.m[8 + c]};
                    const float l = std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]);
                    for (int r = 0; r < 3; ++r) o[r * 3 + c] = l > 1e-8f ? col[r] / l : 0;
                }
            };
            rot3(world_[hip_], H);
            if (p >= 0) rot3(world_[p], P);
            float N[9], L[9];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c)
                N[r * 3 + c] = T[r * 3] * H[c] + T[r * 3 + 1] * H[3 + c] + T[r * 3 + 2] * H[6 + c];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c)  // P^T * N
                L[r * 3 + c] = P[r] * N[c] + P[3 + r] * N[3 + c] + P[6 + r] * N[6 + c];
            // matrix -> quaternion (column vectors)
            uma::Quat q;
            const float tr = L[0] + L[4] + L[8];
            if (tr > 0) { const float k = std::sqrt(tr + 1) * 2; q = {(L[7] - L[5]) / k, (L[2] - L[6]) / k, (L[3] - L[1]) / k, 0.25f * k}; }
            else if (L[0] > L[4] && L[0] > L[8]) { const float k = std::sqrt(1 + L[0] - L[4] - L[8]) * 2; q = {0.25f * k, (L[1] + L[3]) / k, (L[2] + L[6]) / k, (L[7] - L[5]) / k}; }
            else if (L[4] > L[8]) { const float k = std::sqrt(1 + L[4] - L[0] - L[8]) * 2; q = {(L[1] + L[3]) / k, 0.25f * k, (L[5] + L[7]) / k, (L[2] - L[6]) / k}; }
            else { const float k = std::sqrt(1 + L[8] - L[0] - L[4]) * 2; q = {(L[2] + L[6]) / k, (L[5] + L[7]) / k, 0.25f * k, (L[3] - L[1]) / k}; }
            pose[hip_].rot = q;
        }
    }
    for (int l = 0; l < IkLimbCount; ++l) {
        if (!on[l]) continue;
        const int a = chain_[l][0], b = chain_[l][1], c = chain_[l][2];
        if (a < 0 || b < 0 || c < 0 || c >= int(pose.size())) continue;
        // foot roll (Rigify): the ankle's target and turn swung about the ball of the foot (+) or the heel (-),
        // about the foot's side axis
        float rolledT[3] = {target[l][0], target[l][1], target[l][2]}, rolledE[9], rollR[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        memcpy(rolledE, endRot[l], sizeof rolledE);
        bool rolling = false;
        if (l >= FootL && endOn[l] && roll[l] != 0 && toe_[l] >= 0) {
            // the foot's turn from bind to held: Q = E * Eb^T (columns unit)
            const float* Wb = m.bones[c].bindWorld.m;
            const float* Tb = m.bones[toe_[l]].bindWorld.m;
            float Eb[9];
            for (int cc = 0; cc < 3; ++cc) {
                const float l2 = std::sqrt(Wb[cc] * Wb[cc] + Wb[4 + cc] * Wb[4 + cc] + Wb[8 + cc] * Wb[8 + cc]);
                for (int r = 0; r < 3; ++r) Eb[r * 3 + cc] = l2 > 1e-8f ? Wb[r * 4 + cc] / l2 : 0;
            }
            float Q[9];
            for (int r = 0; r < 3; ++r) for (int cc = 0; cc < 3; ++cc)
                Q[r * 3 + cc] = endRot[l][r * 3] * Eb[cc * 3] + endRot[l][r * 3 + 1] * Eb[cc * 3 + 1] + endRot[l][r * 3 + 2] * Eb[cc * 3 + 2];
            auto byQ = [&](const float v[3], float o[3]) {
                for (int r = 0; r < 3; ++r) o[r] = Q[r * 3] * v[0] + Q[r * 3 + 1] * v[1] + Q[r * 3 + 2] * v[2];
            };
            // bind: +Y up, she stands on y = 0; forward = ankle -> toe made level
            const float toeB[3] = {Tb[3] - Wb[3], Tb[7] - Wb[7], Tb[11] - Wb[11]};
            float fw[3] = {toeB[0], 0, toeB[2]};
            const float fl = std::sqrt(fw[0] * fw[0] + fw[2] * fw[2]);
            if (fl > 1e-4f) {
                fw[0] /= fl; fw[2] /= fl;
                const float sideB[3] = {fw[2], 0, -fw[0]};                           // up x forward
                const float heelB[3] = {-fw[0] * 0.03f, -Wb[7], -fw[2] * 0.03f};    // under the ankle, a bit back
                float piv[3], ax[3];
                byQ(roll[l] > 0 ? toeB : heelB, piv);
                byQ(sideB, ax);
                const float ang = roll[l] * 0.0174533f, cs = std::cos(ang), sn = std::sin(ang);
                // R = rotation about ax by ang (+: up tips forward, so the heel rises)
                const float x = ax[0], y = ax[1], z = ax[2], t1 = 1 - cs;
                const float R[9] = {cs + x * x * t1, x * y * t1 - z * sn, x * z * t1 + y * sn,
                                    y * x * t1 + z * sn, cs + y * y * t1, y * z * t1 - x * sn,
                                    z * x * t1 - y * sn, z * y * t1 + x * sn, cs + z * z * t1};
                memcpy(rollR, R, sizeof rollR);
                // ankle: P + R (T - P), with P = T + piv
                for (int r = 0; r < 3; ++r)
                    rolledT[r] = target[l][r] + piv[r] - (R[r * 3] * piv[0] + R[r * 3 + 1] * piv[1] + R[r * 3 + 2] * piv[2]);
                for (int r = 0; r < 3; ++r) for (int cc = 0; cc < 3; ++cc)
                    rolledE[r * 3 + cc] = R[r * 3] * endRot[l][cc] + R[r * 3 + 1] * endRot[l][3 + cc] + R[r * 3 + 2] * endRot[l][6 + cc];
                rolling = true;
            }
        }
        uma::ComputeSkin(m, pose, world_, skin_);
        float A[3], B[3], C[3];
        Pos(world_[a], A); Pos(world_[b], B); Pos(world_[c], C);
        const uma::LocalPose inA = pose[a], inB = pose[b];  // the incoming pose: the roll rebuild below starts from it
        const float* T = rolledT;
        float ab[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, cb[3] = {C[0] - B[0], C[1] - B[1], C[2] - B[2]};
        float ac[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]}, at[3] = {T[0] - A[0], T[1] - A[1], T[2] - A[2]};
        const float lab = Len(ab), lcb = Len(cb), eps = 1e-3f;
        if (lab < eps || lcb < eps) continue;
        const float lat = std::max(eps, std::min(Len(at), lab + lcb - eps));
        // the bend axis: the plane the limb bends in now; straight: knees forward (+Z), elbows back (-Z)
        float axis[3];
        Cross(ac, ab, axis);
        if (Len(axis) < 1e-5f * lab * lcb) {
            const float hint[3] = {0, 0, l >= FootL ? 1.0f : -1.0f};
            float bendDir[3];
            Cross(ac, hint, bendDir);
            Cross(bendDir, ac, axis);  // a vector toward the hint, perpendicular to ac ...
            float t[3]; Cross(ac, axis, t);  // ... and the axis perpendicular to both
            axis[0] = t[0]; axis[1] = t[1]; axis[2] = t[2];
            if (Len(axis) < 1e-8f) continue;
        }
        const float al = Len(axis);
        for (float& x : axis) x /= al;
        const float lac = std::max(eps, Len(ac));
        // angles now and wanted: at A between ac and ab; at B between ba and bc
        const float acab0 = SafeAcos(Dot(ac, ab) / (lac * lab));
        const float babc0 = SafeAcos(-Dot(ab, cb) / (lab * lcb));
        const float acab1 = SafeAcos((lcb * lcb - lab * lab - lat * lat) / (-2 * lab * lat));
        const float babc1 = SafeAcos((lat * lat - lab * lab - lcb * lcb) / (-2 * lab * lcb));
        TurnBone(m, world_, pose, a, AxisAngle(axis, acab1 - acab0));
        uma::ComputeSkin(m, pose, world_, skin_);
        TurnBone(m, world_, pose, b, AxisAngle(axis, babc1 - babc0));
        // swing A so C points at T
        uma::ComputeSkin(m, pose, world_, skin_);
        Pos(world_[a], A); Pos(world_[c], C);
        float ac2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
        float sw[3];
        Cross(ac2, at, sw);
        const float sl = Len(sw);
        if (sl > 1e-8f) {
            for (float& x : sw) x /= sl;
            TurnBone(m, world_, pose, a, AxisAngle(sw, SafeAcos(Dot(ac2, at) / std::max(eps, Len(ac2) * Len(at)))));
        }
        // pole: turn the whole limb about A -> C (now on the target) so the middle joint points at the pole
        if (poleOn[l]) {
            uma::ComputeSkin(m, pose, world_, skin_);
            Pos(world_[a], A); Pos(world_[b], B); Pos(world_[c], C);
            float ax[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
            const float axl = Len(ax);
            if (axl > eps) {
                for (float& x : ax) x /= axl;
                // B and the pole, projected on the plane across the axis
                float vb[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, vp[3] = {pole[l][0] - A[0], pole[l][1] - A[1], pole[l][2] - A[2]};
                const float db = Dot(vb, ax), dp = Dot(vp, ax);
                for (int i = 0; i < 3; ++i) { vb[i] -= ax[i] * db; vp[i] -= ax[i] * dp; }
                if (Len(vb) > 1e-5f && Len(vp) > 1e-5f) {
                    float cr[3];
                    Cross(vb, vp, cr);
                    const float ang = std::atan2(Dot(cr, ax), Dot(vb, vp));
                    // a pole near the root -> end line hardly says which way to bend: a small move of it swung the
                    // bend round (Vasya session 39: an elbow target 18 cm from the hand). Within 15 % of the limb's
                    // reach from that line its pull fades out instead
                    const float fade = std::min(1.0f, Len(vp) / (0.15f * axl));
                    TurnBone(m, world_, pose, a, AxisAngle(ax, ang * fade));
                }
            }
        }
        // the roll: the steps above turned the upper bone as a whole, rolling it about its own length (the shoulder
        // twisted, the armpit wrung; Vasya session 39). Keep the joints where they ended up, but rebuild both bones
        // from their incoming pose with the shortest turns to their new directions: no roll beyond the incoming one
        {
            uma::ComputeSkin(m, pose, world_, skin_);
            float Bn[3], Cn[3];
            Pos(world_[b], Bn); Pos(world_[c], Cn);
            pose[a] = inA; pose[b] = inB;
            uma::ComputeSkin(m, pose, world_, skin_);
            Pos(world_[a], A); Pos(world_[b], B);
            float d0[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, d1[3] = {Bn[0] - A[0], Bn[1] - A[1], Bn[2] - A[2]};
            Norm(d0); Norm(d1);
            TurnBone(m, world_, pose, a, Shortest(d0, d1));
            uma::ComputeSkin(m, pose, world_, skin_);
            Pos(world_[b], B); Pos(world_[c], C);
            float e0[3] = {C[0] - B[0], C[1] - B[1], C[2] - B[2]}, e1[3] = {Cn[0] - B[0], Cn[1] - B[1], Cn[2] - B[2]};
            Norm(e0); Norm(e1);
            TurnBone(m, world_, pose, b, Shortest(e0, e1));
        }
        if (endOn[l]) SetModelRot(m, pose, world_, skin_, c, rolling ? rolledE : endRot[l]);  // the hand / foot keeps its target's turn
        if (rolling && roll[l] > 0) {
            // heel up on the ball: the toes stay as the unrolled foot holds them, so the roll is taken back off the
            // toe: toe = R^T * (its turn under the rolled ankle)
            uma::ComputeSkin(m, pose, world_, skin_);
            const float* W = world_[toe_[l]].m;
            float Tn[9], N[9];
            for (int cc = 0; cc < 3; ++cc) {
                const float l2 = std::sqrt(W[cc] * W[cc] + W[4 + cc] * W[4 + cc] + W[8 + cc] * W[8 + cc]);
                for (int r = 0; r < 3; ++r) Tn[r * 3 + cc] = l2 > 1e-8f ? W[r * 4 + cc] / l2 : 0;
            }
            for (int r = 0; r < 3; ++r) for (int cc = 0; cc < 3; ++cc)
                N[r * 3 + cc] = rollR[r] * Tn[cc] + rollR[3 + r] * Tn[3 + cc] + rollR[6 + r] * Tn[6 + cc];
            SetModelRot(m, pose, world_, skin_, toe_[l], N);
        }
    }
}

void LookAt::Apply(const uma::Model& m, std::vector<uma::LocalPose>& pose, const float target[3]) {
    if (cached_ != &m) {
        cached_ = &m;
        neck_ = head_ = -1;
        for (int i = 0; i < int(m.bones.size()); ++i) {
            if (m.bones[i].name == "Neck") neck_ = i;
            else if (m.bones[i].name == "Head") head_ = i;
        }
    }
    if (head_ < 0 || weight <= 0 || head_ >= int(pose.size())) return;
    const float maxRad = maxDeg * 0.0174533f;
    const int chain[2] = {neck_, head_};
    const float share[2] = {neckShare, 1.0f};  // the head takes all that is left after the neck
    for (int k = 0; k < 2; ++k) {
        const int b = chain[k];
        if (b < 0) continue;
        uma::ComputeSkin(m, pose, world_, skin_);
        // the face's forward now: her bind forward (+Z) turned by the head's turn since the bind pose
        const float fwd0[3] = {0, 0, 1};
        float fwd[3];
        MulDir(world_[head_], m.bones[head_].invBind, fwd0, fwd);
        Norm(fwd);
        const uma::Mat4& H = world_[head_];
        float to[3] = {target[0] - H.m[3], target[1] - H.m[7], target[2] - H.m[11]};
        Norm(to);
        const uma::Quat turn = FromTo(fwd, to, weight * share[k], maxRad);
        // a world turn on this bone: local' = parent^-1 * turn * parent * local
        const int p = m.bones[b].parent;
        const uma::Quat P = p >= 0 ? QuatOf(world_[p]) : uma::Quat{0, 0, 0, 1};
        uma::Quat q = Mul(Mul(Mul(Conj(P), turn), P), pose[b].rot);
        const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        pose[b].rot = {q.x / l, q.y / l, q.z / l, q.w / l};
    }
}

}  // namespace studio
