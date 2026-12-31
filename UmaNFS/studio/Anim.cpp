#include "Anim.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace studio {
namespace {

float Lerp(float a, float b, float w) { return a + (b - a) * w; }

// Smooth keys like Blender's auto-clamped handles (Vasya session 39: with smoothstep every key stopped the motion -
// it sped up from a key, slowed into the next, sped up again: jerky through several keys). Still one weight per
// key pair (the channels blend whole), bent per key: a key moves through at the speed its neighbours give it
// (Catmull-Rom: (prev..next distance) / (prev..next time)), so both sides meet at the same speed; it stops (flat
// handle) at the first / last key, a hold (no change) and where the motion turns back. Slopes capped at 3, the
// monotone limit: no overshoot past a key. Values are the channel's floats (ChannelKey bytes / an object's numbers).
static bool Usable(float x) { return std::isfinite(x) && std::fabs(x) < 1e6f; }
static float KeyDist(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return -1;
    double s = 0;
    for (size_t i = 0; i < a.size(); ++i) if (Usable(a[i]) && Usable(b[i])) s += double(b[i] - a[i]) * (b[i] - a[i]);
    return float(std::sqrt(s));
}
static float KeyTurn(const std::vector<float>& p, const std::vector<float>& a, const std::vector<float>& b) {  // (a - p) . (b - a)
    if (p.size() != a.size() || a.size() != b.size()) return 0;
    double s = 0;
    for (size_t i = 0; i < a.size(); ++i)
        if (Usable(p[i]) && Usable(a[i]) && Usable(b[i])) s += double(a[i] - p[i]) * (b[i] - a[i]);
    return float(s);
}
// a channel's numbers: a fresh state with only that channel blended in (as ChannelKey), its float fields in a fixed
// order - every other field is a default, the same in every key. (ChannelKey's bytes could not be read as floats:
// the 1-byte flags between them put them off the 4-byte grid.)
static std::vector<float> ChannelNumbers(const UndoState& s, const std::string& ch) {
    UndoState t;
    t.bones.clear(); t.pose.keys.clear();
    ChannelBlend(t, s, s, 0, ch);
    const PoseSettings& p = t.pose;
    std::vector<float> f;
    auto add = [&](const float* v, int n) { f.insert(f.end(), v, v + n); };
    add(p.pos, 3); add(p.rot, 9); add(p.scale, 3); add(&p.yaw, 1); add(&p.tailSway, 1); add(&p.speed, 1);
    add(p.partWeight, 3); add(&p.comicSize, 1); add(&p.comicDepth, 1); add(&p.headWeight, 1); add(&p.neckShare, 1);
    add(p.lookTarget, 3); add(&p.ikTarget[0][0], 12); add(&p.ikRot[0][0], 36); add(&p.poleTarget[0][0], 12);
    add(p.hipsTarget, 3); add(p.hipsRot, 9); add(p.footRoll, 2);
    add(&t.curl[0][0], 10); add(t.handCurl, 2);
    for (const auto& kv : p.keys) f.push_back(kv.second);
    for (const auto& kv : t.bones) { add(kv.second.euler, 3); f.push_back(kv.second.base.x); f.push_back(kv.second.base.y); f.push_back(kv.second.base.z); f.push_back(kv.second.base.w); }
    return f;
}
// u 0..1 in a..b -> the blend weight; P / N: the keys before a / after b (nullptr: none)
float SmoothWeight(float u, const std::vector<float>* P, float tp, const std::vector<float>& A, float ta,
                   const std::vector<float>& B, float tb, const std::vector<float>* N, float tn) {
    const float L = KeyDist(A, B), D = tb - ta;
    float k0 = 0, k1 = 0;
    if (L > 1e-6f && D > 1e-6f) {
        if (P && ta - tp > 1e-6f) {
            const float lp = KeyDist(*P, A);
            if (lp > 1e-6f && KeyTurn(*P, A, B) > 0) k0 = (lp + L) / (tb - tp) * D / L;
        }
        if (N && tn - tb > 1e-6f) {
            const float ln = KeyDist(B, *N);
            if (ln > 1e-6f && KeyTurn(A, B, *N) > 0) k1 = (L + ln) / (tn - ta) * D / L;
        }
    }
    k0 = std::min(k0, 3.0f); k1 = std::min(k1, 3.0f);
    const float u2 = u * u, u3 = u2 * u;
    return (u3 - 2 * u2 + u) * k0 + (3 * u2 - 2 * u3) + (u3 - u2) * k1;  // Hermite, 0 -> 1
}
constexpr int kCurveReach = 4;  // keys looked at each side of a segment: further ones change it by < 0.01 %
// one channel's own numbers and turns (3x3), for the per-value curves; stepped ones (modes, presets) are not in it
void ChannelFields(UndoState& s, const std::string& ch, std::vector<float*>& num, std::vector<float*>& turn) {
    PoseSettings& p = s.pose;
    auto add = [&](float* v, int n) { for (int i = 0; i < n; ++i) num.push_back(v + i); };
    const int at = ch.empty() || !isdigit((unsigned char)ch.back()) ? -1 : ch.back() - '0';
    if (ch == "place") { add(p.pos, 3); add(p.scale, 3); add(&p.yaw, 1); turn.push_back(p.rot); }
    else if (ch == "face") { add(p.partWeight, 3); add(&p.comicSize, 1); add(&p.comicDepth, 1); }
    else if (ch == "look") { add(&p.headWeight, 1); add(&p.neckShare, 1); add(p.lookTarget, 3); }
    else if (ch == "tail") add(&p.tailSway, 1);
    else if (ch == "hips") { add(p.hipsTarget, 3); turn.push_back(p.hipsRot); }
    else if (ch.rfind("ik:", 0) == 0 && at >= 0 && at < 4) { add(p.ikTarget[at], 3); turn.push_back(p.ikRot[at]); }
    else if (ch.rfind("pole:", 0) == 0 && at >= 0 && at < 4) add(p.poleTarget[at], 3);
    else if (ch.rfind("roll:", 0) == 0 && at >= 0 && at < 2) add(&p.footRoll[at], 1);
    else if (ch.rfind("curl:", 0) == 0 && at >= 0 && at < 2) { add(s.curl[at], 5); add(&s.handCurl[at], 1); }
}
// does this key's channel hold numbers a curve may run through (a target that was never placed is 0 0 0)
bool ChannelSet(const UndoState& s, const std::string& ch) {
    const PoseSettings& p = s.pose;
    const int at = ch.empty() || !isdigit((unsigned char)ch.back()) ? -1 : ch.back() - '0';
    if (ch == "hips") return p.hipsSet;
    if (ch == "look") return p.lookTargetSet;
    if (ch == "tail") return p.tailSway >= 0;
    if (ch.rfind("ik:", 0) == 0) return at >= 0 && at < 4 && p.ikSet[at];
    if (ch.rfind("pole:", 0) == 0) return at >= 0 && at < 4 && p.poleSet[at];
    return true;
}
void LerpN(float* out, const float* a, const float* b, int n, float w) { for (int i = 0; i < n; ++i) out[i] = Lerp(a[i], b[i], w); }

uma::Quat Nlerp(uma::Quat a, uma::Quat b, float w) {
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0) b = {-b.x, -b.y, -b.z, -b.w};
    uma::Quat q{Lerp(a.x, b.x, w), Lerp(a.y, b.y, w), Lerp(a.z, b.z, w), Lerp(a.w, b.w, w)};
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-6f ? uma::Quat{q.x / l, q.y / l, q.z / l, q.w / l} : a;
}

// 3x3 (row-major m[r*3+c]) <-> quaternion; only used as a round trip, so the convention just has to match itself.
// A scaled matrix (her rot rows carry no scale: scale is separate) is fine.
uma::Quat ToQuat(const float* m) {
    const float tr = m[0] + m[4] + m[8];
    uma::Quat q;
    if (tr > 0) { const float k = std::sqrt(tr + 1) * 2; q = {(m[7] - m[5]) / k, (m[2] - m[6]) / k, (m[3] - m[1]) / k, 0.25f * k}; }
    else if (m[0] > m[4] && m[0] > m[8]) { const float k = std::sqrt(1 + m[0] - m[4] - m[8]) * 2; q = {0.25f * k, (m[1] + m[3]) / k, (m[2] + m[6]) / k, (m[7] - m[5]) / k}; }
    else if (m[4] > m[8]) { const float k = std::sqrt(1 + m[4] - m[0] - m[8]) * 2; q = {(m[1] + m[3]) / k, 0.25f * k, (m[5] + m[7]) / k, (m[2] - m[6]) / k}; }
    else { const float k = std::sqrt(1 + m[8] - m[0] - m[4]) * 2; q = {(m[2] + m[6]) / k, (m[5] + m[7]) / k, 0.25f * k, (m[3] - m[1]) / k}; }
    return q;
}
void FromQuat(const uma::Quat& q, float* m) {
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - z * w);     m[2] = 2 * (x * z + y * w);
    m[3] = 2 * (x * y + z * w);     m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - x * w);
    m[6] = 2 * (x * z - y * w);     m[7] = 2 * (y * z + x * w);     m[8] = 1 - 2 * (x * x + y * y);
}
void BlendRot(float* out, const float* a, const float* b, float w) { FromQuat(Nlerp(ToQuat(a), ToQuat(b), w), out); }
// a turn through several keys: each quaternion component on its own curve, then unit length (Blender's quaternion
// curves). One weight for the whole turn made its speed jump at the keys
uma::Quat CurveQuat(const std::vector<float>& t, std::vector<uma::Quat> q, float at) {
    std::vector<float> c[4];
    for (size_t k = 0; k < q.size(); ++k) {
        if (k && q[k].x * q[k - 1].x + q[k].y * q[k - 1].y + q[k].z * q[k - 1].z + q[k].w * q[k - 1].w < 0) q[k] = {-q[k].x, -q[k].y, -q[k].z, -q[k].w};
        c[0].push_back(q[k].x); c[1].push_back(q[k].y); c[2].push_back(q[k].z); c[3].push_back(q[k].w);
    }
    float r[4], l = 0;
    for (int i = 0; i < 4; ++i) { r[i] = KeyCurve(t.data(), c[i].data(), int(t.size()), at); l += r[i] * r[i]; }
    l = std::sqrt(l);
    return l > 1e-6f ? uma::Quat{r[0] / l, r[1] / l, r[2] / l, r[3] / l} : q.front();
}

}  // namespace

// A cubic spline through the keys whose speed and acceleration run on through every key (a C2 spline), flat at the
// first / last key and where the value turns back or holds, and never steeper than 3x the segments beside a key (no
// overshoot). The same curve as Blender's default (Auto Clamped handles, Continuous Acceleration): checked against
// Blender 5.3.1 on Vasya's animation, worst 0.03 % of a movement's range; the slopes used before were up to 13 % off
// (session 41). The slopes: the spline's tridiagonal equations, solved by sweeps with each slope kept in its limits.
float KeyCurve(const float* t, const float* v, int n, float at) {
    if (n <= 0) return 0;
    if (n == 1 || at <= t[0]) return v[0];
    if (at >= t[n - 1]) return v[n - 1];
    constexpr int kMax = 32;
    if (n > kMax) {  // (callers pass a few keys round the segment)
        int i = 0;
        while (i + 2 < n && t[i + 1] <= at) ++i;
        const int a = std::max(0, std::min(i - kMax / 2 + 1, n - kMax));
        return KeyCurve(t + a, v + a, kMax, at);
    }
    double h[kMax], s[kMax], m[kMax] = {}, cap[kMax] = {};
    for (int i = 0; i + 1 < n; ++i) { h[i] = std::max(1e-6, double(t[i + 1]) - t[i]); s[i] = (double(v[i + 1]) - v[i]) / h[i]; }
    for (int i = 1; i + 1 < n; ++i)
        if (s[i - 1] * s[i] > 0) {  // else flat: turns back, or a hold
            cap[i] = 3 * std::min(std::fabs(s[i - 1]), std::fabs(s[i]));
            m[i] = std::max(-cap[i], std::min(cap[i], (s[i - 1] + s[i]) * 0.5));
        }
    for (int sweep = 0; sweep < 40; ++sweep) {
        double change = 0;
        for (int i = 1; i + 1 < n; ++i) {
            if (cap[i] <= 0) continue;
            const double a = 1 / h[i - 1], c = 1 / h[i];
            double x = (3 * (s[i - 1] * a + s[i] * c) - m[i - 1] * a - m[i + 1] * c) / (2 * (a + c));
            x = s[i] > 0 ? std::max(0.0, std::min(cap[i], x)) : std::min(0.0, std::max(-cap[i], x));
            change = std::max(change, std::fabs(x - m[i]) / cap[i]);
            m[i] = x;
        }
        if (change < 1e-5) break;
    }
    int i = 0;
    while (i + 2 < n && t[i + 1] <= at) ++i;
    const double D = h[i], u = (double(at) - t[i]) / D, d = double(v[i + 1]) - v[i];
    // from v[i]: world places are thousands of metres, the movement millimetres
    return float(v[i] + (u * u * (3 - 2 * u)) * d + u * (1 - u) * (1 - u) * D * m[i] - u * u * (1 - u) * D * m[i + 1]);
}

UndoState Blend(const UndoState& a, const UndoState& b, float w) {
    if (w <= 0) return a;
    if (w >= 1) return b;
    UndoState o = a;
    PoseSettings& p = o.pose;
    const PoseSettings &pa = a.pose, &pb = b.pose;
    // place, turn, size
    LerpN(p.pos, pa.pos, pb.pos, 3, w);
    LerpN(p.scale, pa.scale, pb.scale, 3, w);
    BlendRot(p.rot, pa.rot, pb.rot, w);
    p.yaw = Lerp(pa.yaw, pb.yaw, w);
    // IK, poles, hips, look target: only where both keys have them set (else a's holds)
    for (int l = 0; l < 4; ++l) {
        if (pa.ikSet[l] && pb.ikSet[l]) { LerpN(p.ikTarget[l], pa.ikTarget[l], pb.ikTarget[l], 3, w); BlendRot(p.ikRot[l], pa.ikRot[l], pb.ikRot[l], w); }
        if (pa.poleSet[l] && pb.poleSet[l]) LerpN(p.poleTarget[l], pa.poleTarget[l], pb.poleTarget[l], 3, w);
    }
    if (pa.hipsSet && pb.hipsSet) { LerpN(p.hipsTarget, pa.hipsTarget, pb.hipsTarget, 3, w); BlendRot(p.hipsRot, pa.hipsRot, pb.hipsRot, w); }
    if (pa.lookTargetSet && pb.lookTargetSet) LerpN(p.lookTarget, pa.lookTarget, pb.lookTarget, 3, w);
    LerpN(p.footRoll, pa.footRoll, pb.footRoll, 2, w);
    if (pa.tailSway >= 0 && pb.tailSway >= 0) p.tailSway = Lerp(pa.tailSway, pb.tailSway, w);
    // look-at strength, comic eye size / depth (the modes themselves step)
    p.headWeight = Lerp(pa.headWeight, pb.headWeight, w);
    p.neckShare = Lerp(pa.neckShare, pb.neckShare, w);
    if (pa.comicEye == pb.comicEye) { p.comicSize = Lerp(pa.comicSize, pb.comicSize, w); p.comicDepth = Lerp(pa.comicDepth, pb.comicDepth, w); }
    // FK: every bone either key touched (a missing one = no offset on the live base)
    o.bones.clear();
    auto both = a.bones;
    for (const auto& kv : b.bones) both.emplace(kv.first, FkBone{});
    for (const auto& kv : both) {
        const auto ia = a.bones.find(kv.first), ib = b.bones.find(kv.first);
        const FkBone ba = ia != a.bones.end() ? ia->second : FkBone{}, bb = ib != b.bones.end() ? ib->second : FkBone{};
        FkBone r = ba;
        if (ba.frozen && bb.frozen) r.base = Nlerp(ba.base, bb.base, w);
        else if (!ba.frozen && bb.frozen) { r = bb; }  // a follows the clip, b holds: b's base (no clip under keys in M1)
        LerpN(r.euler, ba.euler, bb.euler, 3, w);
        o.bones[kv.first] = r;
    }
    LerpN(&o.curl[0][0], &a.curl[0][0], &b.curl[0][0], 10, w);
    LerpN(o.handCurl, a.handCurl, b.handCurl, 2, w);
    return o;
}

void AnimTrack::Sort() {
    std::stable_sort(keys.begin(), keys.end(), [](const AnimKey& x, const AnimKey& y) { return x.t < y.t; });
}

int AnimTrack::Find(float t, float fps) const {
    for (int i = 0; i < int(keys.size()); ++i)
        if (std::fabs(keys[i].t - t) < 0.5f / std::max(fps, 1.0f)) return i;
    return -1;
}

// ---- channels ----
namespace {
bool Starts(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
int Index(const std::string& ch, size_t at, int n) { const int i = std::atoi(ch.c_str() + at); return i >= 0 && i < n ? i : -1; }
}  // namespace

const char* ChannelGroupName(int g) {
    static const char* n[] = {"Place", "Body", "IK", "Face", "Look", "Tail", "Motion"};
    return g >= 0 && g < kChannelGroups ? n[g] : "?";
}
int ChannelGroupOf(const std::string& ch) {
    if (ch == "place") return GroupPlace;
    if (Starts(ch, "fk:") || Starts(ch, "curl:")) return GroupBody;
    if (Starts(ch, "ik:") || Starts(ch, "pole:") || ch == "hips" || Starts(ch, "roll:")) return GroupIk;
    if (ch == "face" || Starts(ch, "shape:")) return GroupFace;
    if (ch == "look") return GroupLook;
    if (ch == "tail") return GroupTail;
    return GroupMotion;
}
std::string ChannelLabel(const std::string& ch) {
    static const char* limb[] = {"Hand L", "Hand R", "Foot L", "Foot R"};
    static const char* pole[] = {"Elbow L", "Elbow R", "Knee L", "Knee R"};
    if (ch == "place") return "Place";
    if (ch == "motion") return "Motion";
    if (ch == "face") return "Face";
    if (ch == "look") return "Look";
    if (ch == "tail") return "Tail sway";
    if (ch == "hips") return "Hips";
    if (Starts(ch, "fk:")) return ch.substr(3);
    if (Starts(ch, "curl:")) return ch == "curl:0" ? "Fingers L" : "Fingers R";
    if (Starts(ch, "roll:")) return ch == "roll:0" ? "Foot roll L" : "Foot roll R";
    if (Starts(ch, "ik:")) { const int l = Index(ch, 3, 4); return l >= 0 ? limb[l] : ch; }
    if (Starts(ch, "pole:")) { const int l = Index(ch, 5, 4); return l >= 0 ? pole[l] : ch; }
    if (Starts(ch, "shape:")) {
        const uint32_t k = uint32_t(std::strtoul(ch.c_str() + 6, nullptr, 10));
        char b[48]; sprintf_s(b, "Shape %u.%u.%u", k >> 16, (k >> 8) & 0xff, k & 0xff);
        return b;
    }
    return ch;
}

std::vector<std::string> Channels(const UndoState& s) {
    std::vector<std::string> c = {"place", "motion", "face", "look", "tail", "hips", "curl:0", "curl:1", "roll:0", "roll:1"};
    for (int l = 0; l < 4; ++l) { c.push_back("ik:" + std::to_string(l)); c.push_back("pole:" + std::to_string(l)); }
    for (const auto& kv : s.bones) c.push_back("fk:" + kv.first);
    for (const auto& kv : s.pose.keys) c.push_back("shape:" + std::to_string(kv.first));
    std::sort(c.begin(), c.end());
    return c;
}

void ChannelBlend(UndoState& o, const UndoState& a, const UndoState& b, float w, const std::string& ch) {
    PoseSettings& p = o.pose;
    const PoseSettings &pa = a.pose, &pb = b.pose;
    const bool toB = w >= 1;                 // stepped values switch at the next key
    const PoseSettings& ps = toB ? pb : pa;  // the stepped source
    if (ch == "place") {
        LerpN(p.pos, pa.pos, pb.pos, 3, w);
        LerpN(p.scale, pa.scale, pb.scale, 3, w);
        BlendRot(p.rot, pa.rot, pb.rot, w);
        p.yaw = Lerp(pa.yaw, pb.yaw, w);
        p.stayOnGround = ps.stayOnGround;
    } else if (ch == "motion") {
        p.clipOn = ps.clipOn; p.tpose = ps.tpose; p.clipFile = ps.clipFile; p.speed = ps.speed;
    } else if (ch == "face") {
        for (int i = 0; i < 3; ++i) {
            p.partFace[i] = ps.partFace[i];
            p.partWeight[i] = pa.partFace[i] == pb.partFace[i] ? Lerp(pa.partWeight[i], pb.partWeight[i], w) : ps.partWeight[i];
        }
        p.blink = ps.blink; p.comicEye = ps.comicEye; p.comicHideEyes = ps.comicHideEyes;
        if (pa.comicEye == pb.comicEye) { p.comicSize = Lerp(pa.comicSize, pb.comicSize, w); p.comicDepth = Lerp(pa.comicDepth, pb.comicDepth, w); }
        else { p.comicSize = ps.comicSize; p.comicDepth = ps.comicDepth; }
    } else if (ch == "look") {
        p.gaze = ps.gaze; p.headLook = ps.headLook;
        p.headWeight = Lerp(pa.headWeight, pb.headWeight, w);
        p.neckShare = Lerp(pa.neckShare, pb.neckShare, w);
        p.lookTargetSet = ps.lookTargetSet;
        if (pa.lookTargetSet && pb.lookTargetSet) LerpN(p.lookTarget, pa.lookTarget, pb.lookTarget, 3, w);
        else memcpy(p.lookTarget, ps.lookTarget, sizeof p.lookTarget);
    } else if (ch == "tail") {
        p.tailSway = pa.tailSway >= 0 && pb.tailSway >= 0 ? Lerp(pa.tailSway, pb.tailSway, w) : ps.tailSway;
    } else if (ch == "hips") {
        p.hipsOn = ps.hipsOn; p.hipsSet = ps.hipsSet;
        if (pa.hipsSet && pb.hipsSet) { LerpN(p.hipsTarget, pa.hipsTarget, pb.hipsTarget, 3, w); BlendRot(p.hipsRot, pa.hipsRot, pb.hipsRot, w); }
        else { memcpy(p.hipsTarget, ps.hipsTarget, sizeof p.hipsTarget); memcpy(p.hipsRot, ps.hipsRot, sizeof p.hipsRot); }
    } else if (Starts(ch, "ik:")) {
        const int l = Index(ch, 3, 4); if (l < 0) return;
        p.ikOn[l] = ps.ikOn[l]; p.ikSet[l] = ps.ikSet[l];
        if (pa.ikSet[l] && pb.ikSet[l]) { LerpN(p.ikTarget[l], pa.ikTarget[l], pb.ikTarget[l], 3, w); BlendRot(p.ikRot[l], pa.ikRot[l], pb.ikRot[l], w); }
        else { memcpy(p.ikTarget[l], ps.ikTarget[l], sizeof p.ikTarget[l]); memcpy(p.ikRot[l], ps.ikRot[l], sizeof p.ikRot[l]); }
    } else if (Starts(ch, "pole:")) {
        const int l = Index(ch, 5, 4); if (l < 0) return;
        p.poleOn[l] = ps.poleOn[l]; p.poleSet[l] = ps.poleSet[l];
        if (pa.poleSet[l] && pb.poleSet[l]) LerpN(p.poleTarget[l], pa.poleTarget[l], pb.poleTarget[l], 3, w);
        else memcpy(p.poleTarget[l], ps.poleTarget[l], sizeof p.poleTarget[l]);
    } else if (Starts(ch, "roll:")) {
        const int f = Index(ch, 5, 2); if (f < 0) return;
        p.footRoll[f] = Lerp(pa.footRoll[f], pb.footRoll[f], w);
    } else if (Starts(ch, "curl:")) {
        const int h = Index(ch, 5, 2); if (h < 0) return;
        LerpN(o.curl[h], a.curl[h], b.curl[h], 5, w);
        o.handCurl[h] = Lerp(a.handCurl[h], b.handCurl[h], w);
    } else if (Starts(ch, "fk:")) {
        const std::string bone = ch.substr(3);
        const auto ia = a.bones.find(bone), ib = b.bones.find(bone);
        const UndoState& ss = toB ? b : a;
        o.fkOn = ss.fkOn;
        memcpy(o.groupOn, ss.groupOn, sizeof o.groupOn);
        if (ia == a.bones.end() && ib == b.bones.end()) { o.bones.erase(bone); return; }
        const FkBone ba = ia != a.bones.end() ? ia->second : FkBone{}, bb = ib != b.bones.end() ? ib->second : FkBone{};
        FkBone r = ba;
        if (ba.frozen && bb.frozen) r.base = Nlerp(ba.base, bb.base, w);
        else if (!ba.frozen && bb.frozen) r = bb;
        LerpN(r.euler, ba.euler, bb.euler, 3, w);
        o.bones[bone] = r;
    } else if (Starts(ch, "shape:")) {
        const uint32_t k = uint32_t(std::strtoul(ch.c_str() + 6, nullptr, 10));
        const auto ia = pa.keys.find(k), ib = pb.keys.find(k);
        if (ia == pa.keys.end() && ib == pb.keys.end()) { p.keys.erase(k); return; }
        p.keys[k] = Lerp(ia != pa.keys.end() ? ia->second : 0.0f, ib != pb.keys.end() ? ib->second : 0.0f, w);
    }
}

std::string ChannelKey(const UndoState& s, const std::string& ch) {
    UndoState t;
    t.bones.clear(); t.pose.keys.clear();
    ChannelBlend(t, s, s, 0, ch);
    if (Starts(ch, "fk:")) { t.fkOn = false; memset(t.groupOn, 0, sizeof t.groupOn); }  // switches are not the bone
    return t.Key();
}

std::vector<std::string> ChangedChannels(const UndoState& was, const UndoState& now) {
    std::vector<std::string> all = Channels(was), b = Channels(now), out;
    all.insert(all.end(), b.begin(), b.end());
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    for (const std::string& c : all) if (ChannelKey(was, c) != ChannelKey(now, c)) out.push_back(c);
    // FK switched on / off, or a group: its bones' channels (they carry the switches)
    if (was.fkOn != now.fkOn || memcmp(was.groupOn, now.groupOn, sizeof was.groupOn) != 0)
        for (const auto& kv : now.bones) out.push_back("fk:" + kv.first);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool AnimKey::Has(const std::string& c) const {
    if (ch.empty()) return true;  // a whole-pose key: every channel (a bone / shape key it lacks = none: zero)
    return std::binary_search(ch.begin(), ch.end(), c);
}
bool AnimKey::HasGroup(int g) const {
    if (ch.empty()) return true;
    for (const std::string& c : ch) if (ChannelGroupOf(c) == g) return true;
    return false;
}
bool AnimKey::Drop(const std::vector<std::string>& cs) {
    std::vector<std::string> keep;
    for (const std::string& c : Held()) if (std::find(cs.begin(), cs.end(), c) == cs.end()) keep.push_back(c);
    ch = keep;
    return !ch.empty();
}

int AnimTrack::Set(float t, const UndoState& s, float fps, int interp, const std::vector<std::string>& channels) {
    const int i = Find(t, fps);
    if (i >= 0) {
        AnimKey& k = keys[i];
        if (interp >= 0) k.interp = interp;
        if (channels.empty()) { k.s = s; k.ch.clear(); return i; }
        if (!k.ch.empty()) { k.ch.insert(k.ch.end(), channels.begin(), channels.end()); std::sort(k.ch.begin(), k.ch.end()); k.ch.erase(std::unique(k.ch.begin(), k.ch.end()), k.ch.end()); }
        // targets are world points made under s's place: into this key's place first, unless the place comes too
        // (Vasya: a hand key pasted after her root moved put its handle at her old place)
        UndoState in = s;
        if (std::find(channels.begin(), channels.end(), "place") == channels.end()) CarryTargets(in.pose, s.pose, k.s.pose);
        for (const std::string& c : channels) ChannelBlend(k.s, in, in, 0, c);
        return i;
    }
    AnimKey k; k.t = t; k.s = s; if (interp >= 0) k.interp = interp;
    k.ch = channels;
    std::sort(k.ch.begin(), k.ch.end());
    k.ch.erase(std::unique(k.ch.begin(), k.ch.end()), k.ch.end());
    keys.push_back(k);
    Sort();
    return Find(t, fps);
}

std::set<std::string> AnimTrack::Keyed() const {
    std::set<std::string> r;
    for (const AnimKey& k : keys) for (const std::string& c : k.Held()) r.insert(c);
    return r;
}
std::set<std::string> AnimTrack::KeyedAt(float t, float fps) const {
    std::set<std::string> r;
    const int i = Find(t, fps);
    if (i >= 0) for (const std::string& c : keys[i].Held()) r.insert(c);
    return r;
}

bool SameFace(const PoseSettings& a, const PoseSettings& b) {
    for (int p = 0; p < 3; ++p)
        if (a.partFace[p] != b.partFace[p] || a.partWeight[p] != b.partWeight[p]) return false;
    return a.keys == b.keys;
}

// her frame: rows of rot, then yaw about world Z on top (as the renderer builds her matrix; scale left out)
static void PlaceFrame(const PoseSettings& p, float* q) {
    const float a = p.yaw * 0.0174533f, c = std::cos(a), s = std::sin(a);
    const float rz[9] = {c, s, 0, -s, c, 0, 0, 0, 1};
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) q[r * 3 + k] = p.rot[r * 3] * rz[k] + p.rot[r * 3 + 1] * rz[3 + k] + p.rot[r * 3 + 2] * rz[6 + k];
}
void CarryTargets(PoseSettings& s, const PoseSettings& from, const PoseSettings& to) {
    float qa[9], qb[9], m[9];
    PlaceFrame(from, qa); PlaceFrame(to, qb);
    bool same = true;
    for (int i = 0; i < 3; ++i) same &= from.pos[i] == to.pos[i];
    for (int i = 0; i < 9; ++i) same &= qa[i] == qb[i];
    if (same) return;
    for (int r = 0; r < 3; ++r)  // m = qa^T * qb (row vectors: world -> her old local -> world under the new place)
        for (int k = 0; k < 3; ++k) m[r * 3 + k] = qa[r] * qb[k] + qa[3 + r] * qb[3 + k] + qa[6 + r] * qb[6 + k];
    float fp[3], tp[3];
    for (int i = 0; i < 3; ++i) { fp[i] = from.pos[i]; tp[i] = to.pos[i]; }  // copies: s may be from or to
    auto point = [&](float* w) {
        const float d[3] = {w[0] - fp[0], w[1] - fp[1], w[2] - fp[2]};
        for (int k = 0; k < 3; ++k) w[k] = d[0] * m[k] + d[1] * m[3 + k] + d[2] * m[6 + k] + tp[k];
    };
    auto turn = [&](float* R) {
        float o[9];
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k) o[r * 3 + k] = R[r * 3] * m[k] + R[r * 3 + 1] * m[3 + k] + R[r * 3 + 2] * m[6 + k];
        memcpy(R, o, sizeof o);
    };
    for (int l = 0; l < 4; ++l) { point(s.ikTarget[l]); turn(s.ikRot[l]); point(s.poleTarget[l]); }
    point(s.hipsTarget);  // hipsRot is a turn in her own frame (dllmain: M D M^T): it rides with her already
}

// every keyed channel on its own: the two keys around t that hold it (Blender's F-curves); unkeyed channels keep base
bool AnimTrack::Evaluate(float t, UndoState& out, FaceBlend* face, const UndoState* base) const {
    if (face) *face = FaceBlend();
    if (keys.empty()) return false;
    out = base ? *base : keys.front().s;
    const PoseSettings from = out.pose;  // the place the unkeyed targets were made under
    std::vector<const AnimKey*> on;
    std::set<std::string> chans = Keyed();
    // her place first: IK / pole / hips targets ride with it (Blender: the controls are parented to the rig), so a
    // keyed walk carries the limbs instead of the targets pinning them where they were
    std::vector<std::string> order;
    if (chans.count("place")) order.push_back("place");
    for (const std::string& c : chans) if (c != "place") order.push_back(c);
    bool carried = false;
    UndoState ta, tb;  // a target channel's two keys, their targets carried to her evaluated place
    for (const std::string& c : order) {
        const bool target = Starts(c, "ik:") || Starts(c, "pole:") || c == "hips";
        if (c != "place" && !carried) { CarryTargets(out.pose, from, out.pose); carried = true; }
        on.clear();
        for (const AnimKey& k : keys) if (k.Has(c)) on.push_back(&k);
        if (on.empty()) continue;
        auto src = [&](const AnimKey& k, UndoState& tmp) -> const UndoState& {
            if (!target) return k.s;
            tmp.pose = k.s.pose;
            CarryTargets(tmp.pose, k.s.pose, out.pose);
            return tmp;
        };
        if (t <= on.front()->t) { const UndoState& s = src(*on.front(), ta); ChannelBlend(out, s, s, 0, c); continue; }
        if (t >= on.back()->t) { const UndoState& s = src(*on.back(), ta); ChannelBlend(out, s, s, 0, c); continue; }
        for (size_t i = 0; i + 1 < on.size(); ++i) {
            const AnimKey &a = *on[i], &b = *on[i + 1];
            if (t < a.t || t > b.t) continue;
            const float span = b.t - a.t;
            float u = span > 1e-6f ? (t - a.t) / span : 1;
            if (a.interp == InterpConstant) u = 0;
            else if (a.interp == InterpSmooth) {  // Blender's auto-clamped handles (SmoothWeight)
                const std::vector<float> A = ChannelNumbers(a.s, c), B = ChannelNumbers(b.s, c);
                std::vector<float> P, N;
                if (i > 0) P = ChannelNumbers(on[i - 1]->s, c);
                if (i + 2 < on.size()) N = ChannelNumbers(on[i + 2]->s, c);
                u = SmoothWeight(u, i > 0 ? &P : nullptr, i > 0 ? on[i - 1]->t : 0, A, a.t, B, b.t,
                                 i + 2 < on.size() ? &N : nullptr, i + 2 < on.size() ? on[i + 2]->t : 0);
            }
            ChannelBlend(out, src(a, ta), src(b, tb), u, c);
            if (a.interp == InterpSmooth && ChannelSet(a.s, c) && ChannelSet(b.s, c)) {
                // per value (Blender's F-curves): every number and turn of this channel on its own curve through the
                // keys round this segment (KeyCurve)
                size_t lo = i, hi = i + 1;
                while (lo > 0 && i - lo < size_t(kCurveReach) && ChannelSet(on[lo - 1]->s, c)) --lo;
                while (hi + 1 < on.size() && hi - i - 1 < size_t(kCurveReach) && ChannelSet(on[hi + 1]->s, c)) ++hi;
                const int n = int(hi - lo + 1);
                std::vector<float> kt, kv(n);
                std::vector<UndoState> carried(target ? n : 0);  // targets: each key's carried to her place now
                std::vector<std::vector<float*>> num(n), turn(n);
                for (int k = 0; k < n; ++k) {
                    const AnimKey& ke = *on[lo + k];
                    kt.push_back(ke.t);
                    if (target) src(ke, carried[k]);
                    ChannelFields(target ? carried[k] : const_cast<UndoState&>(ke.s), c, num[k], turn[k]);  // (read only)
                }
                std::vector<float*> on1, ot;
                ChannelFields(out, c, on1, ot);
                const PoseSettings &pa = a.s.pose, &pb = b.s.pose;
                for (size_t j = 0; j < on1.size(); ++j) {
                    if (c == "face" && (j < 3 ? pa.partFace[j] != pb.partFace[j] : pa.comicEye != pb.comicEye)) continue;  // stepped
                    for (int k = 0; k < n; ++k) kv[k] = *num[k][j];
                    *on1[j] = KeyCurve(kt.data(), kv.data(), n, t);
                }
                for (size_t j = 0; j < ot.size(); ++j) {
                    std::vector<uma::Quat> q;
                    for (int k = 0; k < n; ++k) q.push_back(ToQuat(turn[k][j]));
                    FromQuat(CurveQuat(kt, q, t), ot[j]);
                }
                if (Starts(c, "fk:")) {  // each Euler axis on its own; a key without the bone: no offset
                    const std::string bone = c.substr(3);
                    const auto io = out.bones.find(bone);
                    if (io != out.bones.end()) {
                        bool frozen = true;
                        std::vector<FkBone> kb;
                        for (int k = 0; k < n; ++k) {
                            const auto it = on[lo + k]->s.bones.find(bone);
                            kb.push_back(it != on[lo + k]->s.bones.end() ? it->second : FkBone{});
                            frozen &= kb.back().frozen;
                        }
                        for (int x = 0; x < 3; ++x) {
                            for (int k = 0; k < n; ++k) kv[k] = kb[k].euler[x];
                            io->second.euler[x] = KeyCurve(kt.data(), kv.data(), n, t);
                        }
                        if (frozen) {
                            std::vector<uma::Quat> q;
                            for (const FkBone& f : kb) q.push_back(f.base);
                            io->second.base = CurveQuat(kt, q, t);
                        }
                    }
                } else if (Starts(c, "shape:")) {
                    const uint32_t id = uint32_t(std::strtoul(c.c_str() + 6, nullptr, 10));
                    if (pa.keys.count(id) || pb.keys.count(id)) {
                        for (int k = 0; k < n; ++k) {
                            const auto it = on[lo + k]->s.pose.keys.find(id);
                            kv[k] = it != on[lo + k]->s.pose.keys.end() ? it->second : 0.0f;
                        }
                        out.pose.keys[id] = KeyCurve(kt.data(), kv.data(), n, t);
                    }
                }
            }
            // face presets cannot be lerped as numbers: the next key's presets are mixed in at u
            if (face && c == "face" && u > 0 && u < 1) {
                bool same = true;
                for (int p = 0; p < 3; ++p) same &= a.s.pose.partFace[p] == b.s.pose.partFace[p];
                if (!same) {
                    face->on = true; face->w = u;
                    for (int p = 0; p < 3; ++p) { face->partFace[p] = b.s.pose.partFace[p]; face->partWeight[p] = b.s.pose.partWeight[p]; }
                }
            }
            break;
        }
    }
    if (!carried) CarryTargets(out.pose, from, out.pose);  // only her place keyed
    return true;
}

std::string AnimSnap::Key() const {
    std::string k;
    auto raw = [&](const void* d, size_t n) { k.append(static_cast<const char*>(d), n); };
    for (const Marker& m : markers) { raw(&m.t, sizeof m.t); raw(&m.cam, sizeof m.cam); raw(&m.uma, sizeof m.uma); k += m.name; k += '>'; k += m.outfit; k += '|'; }
    k += '#';
    for (const auto* objs : {&camKeys, &lightKeys}) {
        for (const auto& keys : *objs) {
            for (const ObjKey& o : keys) { raw(&o.t, sizeof o.t); raw(&o.interp, sizeof o.interp); raw(o.v.data(), o.v.size() * 4); }
            k += '/';
        }
        k += '#';
    }
    for (const auto& t : tracks) {
        for (const AnimKey& a : t) { raw(&a.t, sizeof a.t); raw(&a.interp, sizeof a.interp); k += a.s.Key(); for (const auto& c : a.ch) { k += c; k += ','; } }
        k += '#';
    }
    return k;
}

bool AnimUndo::Track(const AnimSnap& now, bool busy) {
    if (!have_) { cur_ = now; curKey_ = now.Key(); have_ = true; return false; }
    if (busy) return false;
    std::string key = now.Key();
    if (key == curKey_) return false;
    undo_.push_back(std::move(cur_));
    if (undo_.size() > 200) undo_.erase(undo_.begin());
    redo_.clear();
    cur_ = now; curKey_ = std::move(key);
    return true;
}
bool AnimUndo::StepBack(AnimSnap& out) {
    if (undo_.empty()) return false;
    redo_.push_back(std::move(cur_));
    cur_ = std::move(undo_.back()); undo_.pop_back();
    curKey_ = cur_.Key(); out = cur_;
    return true;
}
bool AnimUndo::StepForward(AnimSnap& out) {
    if (redo_.empty()) return false;
    undo_.push_back(std::move(cur_));
    cur_ = std::move(redo_.back()); redo_.pop_back();
    curKey_ = cur_.Key(); out = cur_;
    return true;
}

std::vector<float> PackCam(const RenderCam& c) {
    std::vector<float> v(c.eye, c.eye + 3);
    v.insert(v.end(), c.rot, c.rot + 9);
    v.push_back(c.fov);
    return v;
}
void UnpackCam(const std::vector<float>& v, RenderCam& c) {
    if (v.size() < 13) return;
    for (int i = 0; i < 3; ++i) c.eye[i] = v[i];
    for (int i = 0; i < 9; ++i) c.rot[i] = v[3 + i];
    c.fov = v[12];
}
std::vector<float> PackLight(const StudioLight& l) {
    std::vector<float> v(l.pos, l.pos + 3);
    v.insert(v.end(), l.rot, l.rot + 9);
    v.insert(v.end(), l.color, l.color + 3);
    v.push_back(l.strength);
    return v;
}
std::vector<float> PackCar(const StudioCar& c) {
    std::vector<float> v(c.pos, c.pos + 3);
    v.insert(v.end(), c.rot, c.rot + 9);
    v.push_back(c.steer); v.push_back(c.spin);
    v.insert(v.end(), c.susp, c.susp + 4);
    v.insert(v.end(), &c.slide[0][0], &c.slide[0][0] + 8);
    v.insert(v.end(), c.body, c.body + 3);
    return v;
}
void UnpackCar(const std::vector<float>& v, StudioCar& c) {
    if (v.size() < 18) return;
    for (int i = 0; i < 3; ++i) c.pos[i] = v[i];
    for (int i = 0; i < 9; ++i) c.rot[i] = v[3 + i];
    c.steer = v[12]; c.spin = v[13];
    for (int i = 0; i < 4; ++i) c.susp[i] = v[14 + i];
    if (v.size() >= 29) {  // (session 33 later: wheel slides, body)
        for (int i = 0; i < 8; ++i) (&c.slide[0][0])[i] = v[18 + i];
        for (int i = 0; i < 3; ++i) c.body[i] = v[26 + i];
    }
}
std::vector<float> PackCarGroup(const StudioCar& c, int g) {
    switch (g) {
    case 0: { std::vector<float> v(c.pos, c.pos + 3); v.insert(v.end(), c.rot, c.rot + 9); return v; }  // 12: BlendRot turns [3..11]
    case 1: return {c.steer};
    case 2: return {c.spin};
    case 3: return std::vector<float>(c.susp, c.susp + 4);
    case 4: return std::vector<float>(&c.slide[0][0], &c.slide[0][0] + 8);
    default: return std::vector<float>(c.body, c.body + 3);
    }
}
void UnpackCarGroup(const std::vector<float>& v, int g, StudioCar& c) {
    const size_t need[6] = {12, 1, 1, 4, 8, 3};
    if (g < 0 || g > 5 || v.size() < need[g]) return;
    switch (g) {
    case 0: for (int i = 0; i < 3; ++i) c.pos[i] = v[i]; for (int i = 0; i < 9; ++i) c.rot[i] = v[3 + i]; break;
    case 1: c.steer = v[0]; break;
    case 2: c.spin = v[0]; break;
    case 3: for (int i = 0; i < 4; ++i) c.susp[i] = v[i]; break;
    case 4: for (int i = 0; i < 8; ++i) (&c.slide[0][0])[i] = v[i]; break;
    default: for (int i = 0; i < 3; ++i) c.body[i] = v[i]; break;
    }
}
const char* CarGroupName(int g) {
    static const char* const n[6] = {"Place", "Steer", "Roll", "Heights", "Slides", "Body"};
    return g >= 0 && g < 6 ? n[g] : "";
}
void UnpackLight(const std::vector<float>& v, StudioLight& l) {
    if (v.size() < 16) return;
    for (int i = 0; i < 3; ++i) l.pos[i] = v[i];
    for (int i = 0; i < 9; ++i) l.rot[i] = v[3 + i];
    for (int i = 0; i < 3; ++i) l.color[i] = v[12 + i];
    l.strength = v[15];
}
int ObjFind(const std::vector<ObjKey>& keys, float t, float fps) {
    for (int i = 0; i < int(keys.size()); ++i)
        if (std::fabs(keys[i].t - t) < 0.5f / std::max(fps, 1.0f)) return i;
    return -1;
}
int ObjSet(std::vector<ObjKey>& keys, float t, const std::vector<float>& v, float fps, int interp) {
    const int i = ObjFind(keys, t, fps);
    if (i >= 0) { keys[i].v = v; if (interp >= 0) keys[i].interp = interp; return i; }
    ObjKey k; k.t = t; k.v = v; if (interp >= 0) k.interp = interp;
    keys.push_back(k);
    std::stable_sort(keys.begin(), keys.end(), [](const ObjKey& a, const ObjKey& b) { return a.t < b.t; });
    return ObjFind(keys, t, fps);
}
bool ObjEvaluate(const std::vector<ObjKey>& keys, float t, std::vector<float>& out) {
    if (keys.empty()) return false;
    if (t <= keys.front().t) { out = keys.front().v; return true; }
    if (t >= keys.back().t) { out = keys.back().v; return true; }
    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        const ObjKey &a = keys[i], &b = keys[i + 1];
        if (t < a.t || t > b.t) continue;
        const float span = b.t - a.t;
        float u = span > 1e-6f ? (t - a.t) / span : 1;
        if (a.interp == InterpConstant) u = 0;
        out = a.v;
        if (a.v.size() != b.v.size()) return true;
        for (size_t j = 0; j < out.size(); ++j) out[j] = Lerp(a.v[j], b.v[j], u);
        if (out.size() >= 12) BlendRot(&out[3], &a.v[3], &b.v[3], u);  // the turn
        if (a.interp == InterpSmooth) {  // every number and the turn on their own curves (KeyCurve, Blender's F-curves)
            size_t lo = i, hi = i + 1;
            while (lo > 0 && i - lo < size_t(kCurveReach) && keys[lo - 1].v.size() == out.size()) --lo;
            while (hi + 1 < keys.size() && hi - i - 1 < size_t(kCurveReach) && keys[hi + 1].v.size() == out.size()) ++hi;
            const int n = int(hi - lo + 1);
            std::vector<float> kt, kv(n);
            for (int k = 0; k < n; ++k) kt.push_back(keys[lo + k].t);
            for (size_t j = 0; j < out.size(); ++j) {
                if (out.size() >= 12 && j >= 3 && j < 12) continue;
                for (int k = 0; k < n; ++k) kv[k] = keys[lo + k].v[j];
                out[j] = KeyCurve(kt.data(), kv.data(), n, t);
            }
            if (out.size() == 13) {  // a render camera: yaw, pitch and roll each on their own (Blender's camera Euler), so
                                     // a pan between level shots stays level
                std::vector<float> e[3];
                RenderCam c;
                for (int k = 0; k < n; ++k) {
                    UnpackCam(keys[lo + k].v, c);
                    float y, p;
                    CamYawPitch(c, y, p);
                    float r = CamRoll(c);
                    if (k) {  // the short way round from the key before
                        y = e[0].back() + std::remainder(y - e[0].back(), 6.2831853f);
                        r = e[2].back() + std::remainder(r - e[2].back(), 360.0f);
                    }
                    e[0].push_back(y); e[1].push_back(p); e[2].push_back(r);
                }
                CamSet(c, KeyCurve(kt.data(), e[0].data(), n, t), KeyCurve(kt.data(), e[1].data(), n, t), KeyCurve(kt.data(), e[2].data(), n, t));
                for (int k = 0; k < 9; ++k) out[3 + k] = c.rot[k];
            } else if (out.size() >= 12) {
                std::vector<uma::Quat> q;
                for (int k = 0; k < n; ++k) q.push_back(ToQuat(&keys[lo + k].v[3]));
                FromQuat(CurveQuat(kt, q, t), &out[3]);
            }
        }
        return true;
    }
    out = keys.back().v;
    return true;
}
bool SameValues(const std::vector<float>& a, const std::vector<float>& b, float eps) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (std::fabs(a[i] - b[i]) > eps) return false;
    return true;
}

int Timeline::CameraAt(float t) const {
    int cam = -1; float best = -1e30f;
    for (const Marker& m : markers)
        if (m.cam >= 0 && m.t <= t + 1e-4f && m.t > best) { best = m.t; cam = m.cam; }
    return cam;
}
const std::string* Timeline::UmaOutfitAt(int uma, float t) const {
    const std::string* o = nullptr; float best = -1e30f;
    for (const Marker& m : markers)
        if (m.uma == uma && !m.outfit.empty() && m.t <= t + 1e-4f && m.t > best) { best = m.t; o = &m.outfit; }
    return o;
}

}  // namespace studio
