#include "uma_spring.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace uma {
namespace {

Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Len(Vec3 a) { return std::sqrt(Dot(a, a)); }
Vec3 Norm(Vec3 a) { float l = Len(a); return l > 1e-12f ? a * (1.0f / l) : Vec3{0, 1, 0}; }

Quat Mul(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
Quat Conj(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }
Quat QNorm(Quat q) {
    float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-12f ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{0, 0, 0, 1};
}
Vec3 Rot(Quat q, Vec3 v) {
    Vec3 u{q.x, q.y, q.z};
    Vec3 t = Cross(u, v) * 2.0f;
    return v + t * q.w + Cross(u, t);
}
// shortest rotation taking unit a to unit b (the solver's FromToRotation)
Quat FromTo(Vec3 a, Vec3 b) {
    float d = Dot(a, b);
    if (d < -0.99999f) {  // opposite: any perpendicular axis
        Vec3 ax = Norm(std::fabs(a.x) < 0.9f ? Cross(a, {1, 0, 0}) : Cross(a, {0, 1, 0}));
        return {ax.x, ax.y, ax.z, 0};
    }
    float s = std::sqrt((1 + d) * 2);
    Vec3 c = Cross(a, b);
    return {c.x / s, c.y / s, c.z / s, s * 0.5f};
}
// rotation vector (axis * angle in degrees) <-> quaternion: the angle limit clamps per axis on it
Vec3 ToRotVec(Quat q) {
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
    float s = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-8f) return {0, 0, 0};
    float a = 2 * std::atan2(s, q.w) * 57.29578f;
    return Vec3{q.x, q.y, q.z} * (a / s);
}
Quat FromRotVec(Vec3 v) {
    float a = Len(v);
    if (a < 1e-6f) return {0, 0, 0, 1};
    float h = a * 0.5f / 57.29578f, s = std::sin(h) / a;
    return {v.x * s, v.y * s, v.z * s, std::cos(h)};
}
float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

}  // namespace

bool SpringSet::Load(const char* path, const Model& m, std::string* err) {
    chains_.clear(); colls_.clear(); started_ = false;
    std::ifstream f(path);
    if (!f) { if (err) *err = std::string("cannot open ") + path; return false; }
    std::string line, tag;
    int nb = int(m.bones.size()), version = 1;
    for (auto& w : wind_) w.on = false;
    skirt_ = Skirt{}; panels_.clear();
    auto bone = [nb](int b) { return b >= 0 && b < nb ? b : -1; };
    while (std::getline(f, line)) {
        std::istringstream s(line);
        s >> tag;
        if (tag == "umaspring") {
            s >> version;
        } else if (tag == "wind") {
            int part, v, h; Wind w;
            s >> part >> v >> h >> w.center[0] >> w.center[1] >> w.vCycle[0] >> w.hCycle[0] >> w.vWidth[0] >> w.hWidth[0] >>
                w.vCycle[1] >> w.hCycle[1] >> w.vWidth[1] >> w.hWidth[1];
            if (s && part >= 0 && part < 3) { w.vertical = v != 0; w.horizontal = h != 0; w.on = w.vertical || w.horizontal; wind_[part] = w; }
        } else if (tag == "skirt") {
            Skirt k;
            s >> k.center >> k.knee[0] >> k.knee[1] >> k.ankle[0] >> k.ankle[1] >> k.kneeRadius >> k.ankleRadius >> k.influence >>
                k.maxInfluence;
            if (s) {
                k.center = bone(k.center);
                for (int i = 0; i < 2; ++i) { k.knee[i] = bone(k.knee[i]); k.ankle[i] = bone(k.ankle[i]); }
                skirt_ = k;
            }
        } else if (tag == "panel") {
            Panel pn{}; int r, l;
            s >> pn.root >> pn.child >> r >> l;
            pn.checkR = r != 0; pn.checkL = l != 0;
            if (s && bone(pn.root) >= 0 && bone(pn.child) >= 0) panels_.push_back(pn);
        } else if (tag == "coll") {
            Coll c; int i;
            s >> i >> c.bone >> c.type >> c.inner >> c.radius >> c.distance >> c.a.x >> c.a.y >> c.a.z >> c.b.x >> c.b.y >>
                c.b.z >> c.normal.x >> c.normal.y >> c.normal.z;
            if (!s || c.bone < 0 || c.bone >= nb) c.type = -1;  // kept so indices stay valid, never hits
            colls_.push_back(c);
        } else if (tag == "chain") {
            int n; Chain c;
            s >> n >> c.applyRate;
            if (version >= 2) s >> c.part;
            if (c.part < 0 || c.part > 2) c.part = 1;
            c.phase = float(chains_.size()) * 0.37f;  // strands out of step (stands in for the per-root WindPhaseShift)
            chains_.push_back(c);
        } else if (tag == "node" && !chains_.empty()) {
            Node n{}; Vec3 tip; int nc, lim;
            s >> n.bone >> tip.x >> tip.y >> tip.z >> n.stiffness >> n.drag >> n.gravity >> n.radius >> lim >> n.minX >>
                n.minY >> n.maxX >> n.maxY;
            if (version >= 2) s >> n.windV[0] >> n.windV[1] >> n.windH[0] >> n.windH[1];
            s >> nc;
            for (int k = 0, c; k < nc && s >> c; ++k) if (c >= 0 && c < int(colls_.size())) n.colls.push_back(c);
            n.limit = lim != 0;
            n.length = Len(tip);
            if (!s && !s.eof()) continue;
            if (n.bone < 0 || n.bone >= nb || n.length < 1e-5f) continue;
            n.axis = tip * (1.0f / n.length);
            chains_.back().nodes.push_back(n);
        }
    }
    size_t k = 0;
    for (auto& c : chains_) if (!c.nodes.empty()) chains_[k++] = c;
    chains_.resize(k);
    for (auto& c : chains_)  // a skirt panel pushes the chain that starts at its root bone
        for (size_t i = 0; i < panels_.size(); ++i)
            if (panels_[i].root == c.nodes[0].bone) c.panel = int(i);
    return true;
}

void SpringSet::Apply(const Model& m, std::vector<LocalPose>& pose, float dt, const float* motion) {
    if (chains_.empty()) return;
    anim_ = pose;
    const float kStep = 1.0f / 60.0f;  // the game runs the solver per 60 fps frame (is60FPS, no delta time)
    if (!started_) {
        Solve(m, pose, false);  // seeds the particles at the animated pose (started_ is set there)
        for (int i = 0; i < 60; ++i) Solve(m, pose, true);  // warm-up, as the game after loading
        acc_ = 0;
        return;
    }
    if (dt <= 0) {
        // paused (world clock stopped): draw the springs as they are and change nothing. Projecting every paused
        // frame moved cur but not prev, and her matrix's small paused drift went into both: after a long pause the
        // first steps released it as a hard push (Vasya 2026-11-13).
        std::vector<Vec3> keep;
        for (auto& c : chains_) for (auto& n : c.nodes) keep.push_back(n.cur);
        Solve(m, pose, false);
        size_t i = 0;
        for (auto& c : chains_) for (auto& n : c.nodes) n.cur = keep[i++];
        return;
    }
    if (motion) {  // her own movement since the last frame
        // The game lets body movement reach the cloth only up to HipMoveInfluenceMaxDistance (~5 cm per 60 fps frame,
        // every cloth container): a race speed would otherwise blow the skirt flat. Translation capped the same.
        float mv[12];
        memcpy(mv, motion, sizeof mv);
        const float cap = 0.05f * std::fmax(dt * 60.0f, 1.0f);
        float t = std::sqrt(mv[3] * mv[3] + mv[7] * mv[7] + mv[11] * mv[11]);
        // eased: wind strength follows it. Capped at 150 m/s and kept finite: a big jump over a tiny frame (G with the
        // screen frozen by the snipping tool, Vasya session 32) made it inf, then NaN for good: hair pushed flat, rigid
        if (dt > 1e-4f) speed_ += (std::fmin(t / dt, 150.0f) - speed_) * std::fmin(dt * 4.0f, 1.0f);
        if (!std::isfinite(speed_)) speed_ = 0;
        if (t > cap) { mv[3] *= cap / t; mv[7] *= cap / t; mv[11] *= cap / t; }
        motion = mv;
    }
    acc_ = std::fmin(acc_ + std::fmax(dt, 0.0f), 4 * kStep);  // a long frame runs at most 4 steps
    const int steps = int(acc_ / kStep);
    // her movement in even parts, one before each step (all of it before the first jerked the cloth back and let it
    // spring forward on every long frame - a render's video frame, Vasya): part = I + (M - I) / steps
    float part[12];
    if (motion) {
        const int n = std::max(steps, 1);
        static const float id[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        for (int i = 0; i < 12; ++i) part[i] = id[i] + (motion[i] - id[i]) / float(n);
    }
    auto move = [&]() {
        for (auto& c : chains_)
            for (auto& n : c.nodes)
                for (Vec3* p : {&n.cur, &n.prev}) {
                    Vec3 v = *p;
                    *p = {part[0] * v.x + part[1] * v.y + part[2] * v.z + part[3],
                          part[4] * v.x + part[5] * v.y + part[6] * v.z + part[7],
                          part[8] * v.x + part[9] * v.y + part[10] * v.z + part[11]};
                }
    };
    for (int s = 0; s < steps; ++s) { acc_ -= kStep; if (motion) move(); Solve(m, pose, true); }
    if (!steps) { if (motion) move(); Solve(m, pose, false); }  // no step due: the bones still follow the animation
    // a particle gone non-finite never recovers: start the springs over from the pose next frame
    for (const auto& c : chains_)
        for (const auto& n : c.nodes)
            if (!std::isfinite(n.cur.x + n.cur.y + n.cur.z + n.prev.x + n.prev.y + n.prev.z)) { Reset(); return; }
}

void SpringSet::Solve(const Model& m, std::vector<LocalPose>& pose, bool integrate) {
    pose = anim_;
    const size_t nb = m.bones.size();
    gpos_.resize(nb); grot_.resize(nb);
    for (size_t b = 0; b < nb; ++b) {  // parents come before children in the pack
        int p = m.bones[b].parent;
        if (p < 0) { gpos_[b] = pose[b].pos; grot_[b] = pose[b].rot; continue; }
        gpos_[b] = gpos_[p] + Rot(grot_[p], pose[b].pos);
        grot_[b] = QNorm(Mul(grot_[p], pose[b].rot));
    }
    const bool seed = !started_;
    started_ = true;
    if (integrate) windTime_ += 1.0f / 60.0f;
    const float strength = Clamp(windBase_ + (windFullSpeed_ > 0 ? speed_ / windFullSpeed_ : 0), 0, 1);
    UpdatePanels(m);
    int chainIndex = -1;
    for (auto& c : chains_) {
        ++chainIndex;
        // wind of the chain's part (CySpring wind control): sways between up / down and left / right of the wind
        // direction on sine cycles; blows toward her back (headwind), stronger with her speed
        Vec3 windDir{0, 0, 0};
        const Wind& w = wind_[c.part];
        if (w.on && integrate) {
            auto lerp = [strength](const float* v) { return v[0] + (v[1] - v[0]) * strength; };
            const Vec3 dir{0, 0, -1}, up{0, 1, 0}, right = Norm(Cross(up, dir));
            const float center = -lerp(w.center), vHalf = lerp(w.vWidth) * 0.5f, hHalf = lerp(w.hWidth) * 0.5f;
            Vec3 raw{0, 0, 0};
            if (w.vertical) {
                float cyc = lerp(w.vCycle);
                float t = cyc > 1e-4f ? Clamp(std::sin(windTime_ * 6.2831853f / cyc + c.phase) * 0.5f + 0.5f, 0, 1) : 0.5f;
                Vec3 u = Rot(FromRotVec(right * (center + vHalf)), dir), d = Rot(FromRotVec(right * (center - vHalf)), dir);
                raw = raw + u + (d - u) * t;
            }
            if (w.horizontal) {
                float cyc = lerp(w.hCycle);
                float t = cyc > 1e-4f ? Clamp(std::sin(windTime_ * 6.2831853f / cyc + c.phase) * 0.5f + 0.5f, 0, 1) : 0.5f;
                Vec3 r = Rot(FromRotVec(up * hHalf), dir), l = Rot(FromRotVec(up * -hHalf), dir);
                raw = raw + r + (l - r) * t;
            }
            if (Len(raw) > 1e-6f) {
                Vec3 n = Norm(raw), h = Norm(Vec3{n.x, 0, n.z});
                windDir = {h.x * 0.005f, n.y * 0.015f, h.z * 0.005f};  // HORIZONTAL / VERTICAL_WIND_RATE, power scale 1
            }
        }
        const Panel* panel = c.panel >= 0 && panels_[c.panel].active ? &panels_[c.panel] : nullptr;
        int p0 = m.bones[c.nodes[0].bone].parent;
        Quat parentRot = p0 >= 0 ? grot_[p0] : Quat{0, 0, 0, 1};
        Vec3 head = gpos_[c.nodes[0].bone];
        const float k = std::sqrt(Clamp(c.applyRate, 0.0f, 1.0f));  // MoveSpringApplyRate at 60 fps
        for (auto& n : c.nodes) {
            Quat aimRot = QNorm(Mul(parentRot, pose[n.bone].rot));
            Vec3 aim = Rot(aimRot, n.axis);
            Vec3 rest = head + aim * n.length;
            if (seed) n.cur = n.prev = rest;
            Vec3 p = n.cur;
            if (integrate) {
                Vec3 diff = n.prev - n.cur;
                n.prev = n.cur;
                Vec3 force = aim * (n.stiffness / 1000.0f / 30.0f) + diff * (n.drag / 100.0f / 30.0f);
                force.y -= n.gravity / 10000.0f / 30.0f;
                const float wh = n.windH[0] + (n.windH[1] - n.windH[0]) * strength;
                const float wv = n.windV[0] + (n.windV[1] - n.windV[0]) * strength;
                // the game only has wind in races (full force, strength picks slow..fast); here it grows with her speed
                force = force + Vec3{windDir.x * wh, windDir.y * wv, windDir.z * wh} * strength;
                p = n.cur - diff + force * 1.5f;
                if (k < 1) p = rest + (p - rest) * k;
            }
            p = head + Norm(p - head) * n.length;
            static const char* skipColl = getenv("UMA_SPRING_SKIPCOLL");  // offline: "16,15" or "all"
            for (int ci : n.colls) {
                if (c.part == 0 && !hairColl_) break;
                const Coll& cl = colls_[ci];
                if (cl.type < 0) continue;
                if (skipColl && (!strcmp(skipColl, "all") || strstr(("," + std::string(skipColl) + ",").c_str(), ("," + std::to_string(ci) + ",").c_str()))) continue;
                if (c.part == 0 && HairIgnores(cl.type, cl.radius)) continue;  // giant special-purpose colliders: not for hair
                Vec3 a = gpos_[cl.bone] + Rot(grot_[cl.bone], cl.a);
                const float rs = c.part == 0 ? hairScale_ : 1.0f;  // hair collider scale (tuning)
                bool hit = false;
                if (cl.type == 0) {  // sphere; inner keeps the particle inside
                    Vec3 d = p - a; float l = Len(d);
                    if (cl.inner) {
                        float r = cl.radius * rs - n.radius;
                        if (l >= r && l > 1e-6f) { p = a + d * (r / l); hit = true; }
                    } else {
                        float r = cl.radius * rs + n.radius;
                        if (l <= r && l > 1e-6f) { p = a + d * (r / l); hit = true; }
                    }
                } else if (cl.type == 2) {  // capsule a..b
                    Vec3 b = gpos_[cl.bone] + Rot(grot_[cl.bone], cl.b);
                    Vec3 ab = b - a; float len = Len(ab);
                    float r = cl.radius * rs + n.radius;
                    Vec3 u = len > 1e-6f ? ab * (1.0f / len) : Vec3{0, 1, 0};
                    float t = Dot(p - a, u);
                    if (t >= 0 && t < len) {
                        Vec3 q = a + u * t, d = p - q; float l = Len(d);
                        if (l < r && l > 1e-6f) { p = q + d * (r / l); hit = true; }
                    } else {
                        Vec3 e = t < 0 ? a : b, d = p - e; float l = Len(d);
                        if (l < r && l > 1e-6f) { p = e + d * (r / l); hit = true; }
                    }
                } else if (cl.type == 3) {  // plane through the bone: normal in its space
                    Vec3 nrm = Norm(Rot(grot_[cl.bone], cl.normal));
                    float d = Dot(p - gpos_[cl.bone], nrm) - cl.distance;
                    if (d <= n.radius) { p = p + nrm * (n.radius - d); hit = true; }
                }
                if (hit) p = head + Norm(p - head) * n.length;
            }
            if (panel) {  // skirt: stay in front of the panel's plane, opened by the legs (the solver's knee plane)
                float d = Dot(p - panel->point, panel->normal);
                if (n.radius > d) p = head + Norm(p + panel->normal * (n.radius - d) - head) * n.length;
            }
            Quat final_ = QNorm(Mul(FromTo(aim, Norm(p - head)), aimRot));
            if (n.limit) {  // deviation from the animated pose, per axis in the bone's own frame
                Vec3 v = ToRotVec(QNorm(Mul(Conj(aimRot), final_)));
                Vec3 c2{Clamp(v.x, -n.minX, n.maxX), Clamp(v.y, -n.minY, n.maxY), v.z};
                if (c2.x != v.x || c2.y != v.y) {
                    final_ = QNorm(Mul(aimRot, FromRotVec(c2)));
                    p = head + Rot(final_, n.axis) * n.length;
                }
            }
            n.cur = p;
            pose[n.bone].rot = QNorm(Mul(Conj(parentRot), final_));
            parentRot = final_;
            head = p;
        }
    }
}

namespace {
// One leg point against one skirt panel (CySpringPlugin sub_18000B670, re/uma/CYSPRING.md 9): the angle the panel must
// open about its axis so its plane clears a sphere (radius rad) at the leg point, faded by how far around the body
// the leg is from the panel; the largest over the leg points wins.
void EvaluateLeg(Vec3 r, Vec3 c, Vec3 N, Vec3 A, Vec3 L, float rad, float infl, float maxInfl, Vec3 center, float& ev) {
    Vec3 d = L - r;
    float dl = Len(d);
    if (dl < 1e-6f) return;
    float s = Dot(L - c, N) + rad;
    float t2 = dl * dl - rad * rad, t = t2 > 0 ? std::sqrt(t2) : 0;
    float side = rad / dl * t, along = t * t / dl;
    Vec3 k = Cross(A, d);
    float kl = Len(k);
    Vec3 e = c - r;
    float el = Len(e);
    if (el < 1.192e-7f) return;
    Vec3 u = e * (1.0f / el);
    Vec3 tangent = d * (along / dl) + (kl > 1e-8f ? k * (side / kl) : Vec3{0, 0, 0});
    Vec3 w = u * Dot(tangent, u) + N * s;
    float wl = Len(w), ang = 0;
    if (wl >= 1.192e-7f) ang = std::acos(Clamp(Dot(u, w) / wl, -1, 1)) * 57.29578f;
    if (s < 0) { if (-ang > ev) ev = -ang; return; }
    Vec3 opened = r + Rot(FromRotVec(A * ang), e) - center, leg = L - center;
    float lo = Len(opened), ll = Len(leg);
    if (lo < 1e-6f || ll < 1e-6f) return;
    float around = std::acos(Clamp(Dot(opened, leg) / (lo * ll), -1, 1)) * 57.29578f;
    if (around <= maxInfl) {
        float fade = around <= infl ? 1.0f : 1.0f - (around - infl) / (maxInfl - infl);
        if (ang * fade > ev) ev = ang * fade;
    } else if (ev < 0) {
        ev = 0;
    }
}
}  // namespace

// Skirt panels from the animated pose: the panel's rest frame under its parent (normal = up, hinge = left in Unity,
// both kept by the X mirror), opened by the legs' angle; inactive when no leg point applies.
void SpringSet::UpdatePanels(const Model& m) {
    for (auto& pn : panels_) {
        pn.active = false;
        if (skirt_.center < 0 || !skirtPush_) continue;
        int parent = m.bones[pn.root].parent;
        Quat init = QNorm(Mul(parent >= 0 ? grot_[parent] : Quat{0, 0, 0, 1}, m.bones[pn.root].restRot));
        Vec3 r = gpos_[pn.root], c = r + Rot(init, m.bones[pn.child].restPos);
        Vec3 N = Norm(Rot(init, {0, 1, 0})), A = Norm(Rot(init, {-1, 0, 0}));
        float ev = -360.0f;
        const Vec3 center = gpos_[skirt_.center];
        for (int side = 0; side < 2; ++side) {  // 0 left, 1 right
            if (!(side ? pn.checkR : pn.checkL)) continue;
            if (skirt_.knee[side] >= 0)
                EvaluateLeg(r, c, N, A, gpos_[skirt_.knee[side]], skirt_.kneeRadius, skirt_.influence, skirt_.maxInfluence, center, ev);
            if (skirt_.ankle[side] >= 0)
                EvaluateLeg(r, c, N, A, gpos_[skirt_.ankle[side]], skirt_.ankleRadius, skirt_.influence, skirt_.maxInfluence, center, ev);
        }
        static const bool debug = getenv("UMA_SPRING_DEBUG") != nullptr;  // offline: coretest prints the panels
        if (debug) {
            Vec3 out = Norm(Vec3{r.x - center.x, 0, r.z - center.z}), dirc = Norm(c - r);
            printf("panel %s ev %.1f  N.out %.2f  A.out %.2f  child dir (%.2f %.2f %.2f) N (%.2f %.2f %.2f)\n",
                   m.bones[pn.root].name.c_str(), ev, Dot(N, out), Dot(A, out), dirc.x, dirc.y, dirc.z, N.x, N.y, N.z);
        }
        if (ev > -360.0f) {
            pn.active = true;
            pn.point = r;
            pn.normal = Norm(Rot(FromRotVec(A * ev), N));
        }
    }
}

void SpringSet::DebugColliders(std::vector<DebugColl>& out) const {
    out.clear();
    if (gpos_.empty()) return;
    std::vector<char> hair(colls_.size(), 0), body(colls_.size(), 0);
    for (const auto& c : chains_)
        for (const auto& n : c.nodes)
            for (int ci : n.colls) (c.part == 0 ? hair : body)[ci] = 1;
    for (size_t i = 0; i < colls_.size(); ++i) {
        const Coll& cl = colls_[i];
        if (cl.type < 0 || (!hair[i] && !body[i]) || cl.bone >= int(gpos_.size())) continue;
        DebugColl d{};
        d.type = cl.type;
        d.a = gpos_[cl.bone] + Rot(grot_[cl.bone], cl.a);
        d.b = cl.type == 2 ? gpos_[cl.bone] + Rot(grot_[cl.bone], cl.b) : d.a;
        if (cl.type == 3) d.b = Norm(Rot(grot_[cl.bone], cl.normal));  // plane: a = bone point, b = normal
        if (cl.type == 3) d.a = gpos_[cl.bone] + d.b * cl.distance;
        d.hair = hair[i] != 0; d.body = body[i] != 0;
        d.skipped = d.hair && !d.body && HairIgnores(cl.type, cl.radius);
        d.hairSkips = d.hair && HairIgnores(cl.type, cl.radius);
        d.radius = cl.radius * (d.hair ? hairScale_ : 1.0f);  // as the hair tests it
        out.push_back(d);
    }
}

}  // namespace uma
