// Animator M1 checks (studio/Anim.*): key placement on frames, interpolation modes, turn blending, camera markers.
#include "../../studio/Anim.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <string>

using namespace studio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)
static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }

static UndoState At(float x, float yawDeg) {
    UndoState s;
    s.pose.pos[0] = x;
    const float c = std::cos(yawDeg * 0.0174533f), n = std::sin(yawDeg * 0.0174533f);
    const float r[9] = {c, n, 0, -n, c, 0, 0, 0, 1};
    for (int i = 0; i < 9; ++i) s.pose.rot[i] = r[i];
    return s;
}

int main() {
    Timeline tl;
    AnimTrack t;
    t.Set(tl.Snap(0.0f), At(0, 0), tl.fps);
    t.Set(tl.Snap(1.0f), At(10, 90), tl.fps);
    CHECK(t.keys.size() == 2);
    t.Set(tl.Snap(1.01f), At(20, 90), tl.fps);  // same frame (30 fps): replaced, not added
    CHECK(t.keys.size() == 2 && Near(t.keys[1].s.pose.pos[0], 20));
    t.keys[1].s = At(10, 90);

    UndoState o;
    CHECK(t.Evaluate(0.5f, o) && Near(o.pose.pos[0], 5));           // smooth: symmetric ease, half way at the middle
    CHECK(t.Evaluate(0.25f, o) && o.pose.pos[0] < 2.5f);              // ...and slower at the start than linear
    t.keys[0].interp = InterpLinear;
    CHECK(t.Evaluate(0.25f, o) && Near(o.pose.pos[0], 2.5f));
    // the turn: half way between 0 and 90 deg is 45 deg
    CHECK(Near(o.pose.rot[0], std::cos(22.5f * 0.0174533f), 1e-2f));
    t.Evaluate(0.5f, o);
    CHECK(Near(o.pose.rot[0], std::cos(45 * 0.0174533f), 1e-3f) && Near(o.pose.rot[1], std::sin(45 * 0.0174533f), 1e-3f));
    t.keys[0].interp = InterpConstant;
    CHECK(t.Evaluate(0.99f, o) && Near(o.pose.pos[0], 0));
    CHECK(t.Evaluate(-1, o) && Near(o.pose.pos[0], 0));               // before the first / after the last: held
    CHECK(t.Evaluate(5, o) && Near(o.pose.pos[0], 10));

    // fps change keeps times: a key at 1 s is frame 30 at 30 fps, frame 60 at 60
    CHECK(tl.Frame(t.keys[1].t) == 30);
    tl.fps = 60;
    CHECK(tl.Frame(t.keys[1].t) == 60);

    // FK: a bone only one key has blends from no offset
    UndoState a, b;
    b.bones["Arm_L"].euler[0] = 40;
    UndoState m = Blend(a, b, 0.5f);
    CHECK(m.bones.count("Arm_L") && Near(m.bones["Arm_L"].euler[0], 20));

    // camera markers: the last one at or before the playhead
    tl.markers = {{0.5f, "a", 1}, {2.0f, "b", 0}, {1.0f, "plain", -1}};
    CHECK(tl.CameraAt(0.2f) == -1 && tl.CameraAt(1.5f) == 1 && tl.CameraAt(2.0f) == 0);

    // M2: different faces cross-fade (the next key's face and its share), equal faces do not
    {
        AnimTrack f;
        UndoState x = At(0, 0), y = At(0, 0);
        y.pose.partFace[2] = 3; y.pose.keys[0x020501] = 0.8f;
        f.Set(0, x, 30, InterpLinear); f.Set(1, y, 30);
        FaceBlend fb; UndoState o2;
        CHECK(f.Evaluate(0.25f, o2, &fb) && fb.on && Near(fb.w, 0.25f) && fb.partFace[2] == 3 && fb.keys.empty());
        CHECK(o2.pose.partFace[2] == -1);              // the pose keeps the first key's face, scaled 1 - w by the mixer
        CHECK(Near(o2.pose.keys[0x020501], 0.2f));     // shape keys lerp per channel (from none = 0)
        f.keys[1].s.pose.partFace[2] = -1; f.keys[1].s.pose.keys.clear();
        CHECK(f.Evaluate(0.25f, o2, &fb) && !fb.on);
    }
    // keying rework: per-channel keys. Face keyed only: the body is not pinned (Vasya's lip sync in the T-pose)
    {
        AnimTrack k;
        UndoState x = At(0, 0), y = At(0, 0);
        x.pose.keys[0x020501] = 0; y.pose.keys[0x020501] = 1;
        x.pose.pos[0] = 99; y.pose.pos[0] = 99;          // place not keyed: ignored
        k.Set(0, x, 30, InterpLinear, {"shape:" + std::to_string(0x020501)});
        k.Set(1, y, 30, InterpLinear, {"shape:" + std::to_string(0x020501)});
        UndoState live = At(5, 0); live.bones["Arm_L"].euler[1] = 30; live.pose.tpose = true;
        UndoState o;
        CHECK(k.Evaluate(0.5f, o, nullptr, &live));
        CHECK(Near(o.pose.keys[0x020501], 0.5f) && Near(o.pose.pos[0], 5) && Near(o.bones["Arm_L"].euler[1], 30) && o.pose.tpose);
        CHECK(k.Keyed().size() == 1 && k.KeyedAt(1, 30).size() == 1 && k.KeyedAt(0.5f, 30).empty());
        // a second channel on the same frame joins the key; another frame of place makes its own curve
        UndoState pz = At(2, 0);
        k.Set(0, pz, 30, InterpLinear, {"place"});
        CHECK(k.keys.size() == 2 && k.keys[0].ch.size() == 2 && Near(k.keys[0].s.pose.keys[0x020501], 0));
        UndoState pz2 = At(4, 0);
        k.Set(2, pz2, 30, InterpLinear, {"place"});
        CHECK(k.Evaluate(1.0f, o, nullptr, &live) && Near(o.pose.pos[0], 3) && Near(o.pose.keys[0x020501], 1));
        // an old whole-pose key (no channel list) counts for every channel
        AnimTrack w; w.Set(0, At(1, 0), 30); w.Set(1, At(3, 0), 30, InterpLinear);
        CHECK(w.keys[0].ch.empty() && w.keys[0].Has("place") && w.keys[0].Has("ik:2") && w.keys[0].Has("fk:Arm_L"));
        // auto-key: the changed channels only
        UndoState c1 = At(0, 0), c2 = c1;
        c2.bones["Arm_L"].euler[0] = 10; c2.pose.footRoll[1] = 5;
        const std::vector<std::string> ch = ChangedChannels(c1, c2);
        CHECK(ch.size() == 2 && ch[0] == "fk:Arm_L" && ch[1] == "roll:1");
        // a sub-row delete drops channels; the key goes when none are left
        AnimKey dk = k.keys[0];
        CHECK(dk.Drop({"place"}) && dk.ch.size() == 1 && !dk.Drop(dk.ch));
        CHECK(ChannelGroupOf("fk:Arm_L") == GroupBody && ChannelGroupOf("shape:5") == GroupFace && ChannelGroupOf("roll:0") == GroupIk);
    }
    // IK targets ride with her keyed place (the walk is not pinned by world targets)
    {
        AnimTrack k;
        UndoState p0 = At(0, 0), p1 = At(10, 90);
        k.Set(0, p0, 30, InterpLinear, {"place"}); k.Set(1, p1, 30, InterpLinear, {"place"});
        UndoState live = p0; live.pose.ikOn[2] = live.pose.ikSet[2] = true;
        live.pose.ikTarget[2][0] = 1; live.pose.ikTarget[2][1] = 0; live.pose.ikTarget[2][2] = 0;  // 1 m along her X
        UndoState o;
        CHECK(k.Evaluate(1.0f, o, nullptr, &live));
        // at the end she is at x 10, turned 90 deg: her X is world Y, so the foot is at (10, 1, 0)
        CHECK(Near(o.pose.ikTarget[2][0], 10) && Near(o.pose.ikTarget[2][1], 1) && Near(o.pose.ikTarget[2][2], 0));
        // a keyed foot target, made at place p0, follows to the evaluated place too
        UndoState f0 = p0; f0.pose.ikSet[2] = true; f0.pose.ikTarget[2][0] = 1;
        k.Set(0, f0, 30, InterpLinear, {"ik:2"});
        CHECK(k.Evaluate(1.0f, o, nullptr, &p0) && Near(o.pose.ikTarget[2][0], 10) && Near(o.pose.ikTarget[2][1], 1));
        // a foot key made at another place (her root moved, then pasted) merged into the frame-0 key: its target is
        // carried into that key's place, so it keeps its spot on her body (Vasya)
        UndoState f2 = At(5, 0); f2.pose.ikSet[2] = true; f2.pose.ikTarget[2][0] = 5 + 2;  // 2 m along her X, at x 5
        k.Set(0, f2, 30, InterpLinear, {"ik:2"});
        CHECK(Near(k.keys[0].s.pose.ikTarget[2][0], 2) && Near(k.keys[0].s.pose.ikTarget[2][1], 0));
    }
    // M2: an exported clip loads back (UANM v2, bones by name)
    {
        uma::Clip c; c.name = "test"; c.rate = 24; c.frames = 2;
        uma::Track t; t.boneName = "Arm_L"; t.bone = 0; t.mask = 3; t.stride = 7;
        t.data = {1, 2, 3, 0, 0, 0, 1, 4, 5, 6, 0, 0.7071f, 0, 0.7071f};
        c.tracks.push_back(t);
        const char* file = "animtest_clip.umaanim";
        CHECK(c.Save(file));
        uma::Clip r;
        CHECK(r.Load(file) && r.name == "test" && Near(r.rate, 24) && r.frames == 2 && r.tracks.size() == 1);
        CHECK(r.tracks.size() == 1 && r.tracks[0].boneName == "Arm_L" && r.tracks[0].data.size() == 14 && Near(r.tracks[0].data[7], 4));
        remove(file);
    }
    // M3: a camera's keys: place / FOV lerp, its turn blends as a rotation, round trip through Pack / Unpack
    {
        RenderCam c0, c1;
        c1.eye[0] = 10; c1.fov = 75;
        const float q = 0.70710678f;
        const float r90[9] = {0, 1, 0, -1, 0, 0, 0, 0, 1};
        for (int i = 0; i < 9; ++i) c1.rot[i] = r90[i];
        std::vector<ObjKey> keys;
        ObjSet(keys, 1, PackCam(c1), 30, InterpLinear);
        ObjSet(keys, 0, PackCam(c0), 30, InterpLinear);  // out of order: sorted
        CHECK(keys.size() == 2 && Near(keys[0].t, 0));
        std::vector<float> v;
        CHECK(ObjEvaluate(keys, 0.5f, v));
        RenderCam m; UnpackCam(v, m);
        CHECK(Near(m.eye[0], 5) && Near(m.fov, 65) && Near(m.rot[0], q, 1e-3f) && Near(m.rot[1], q, 1e-3f));
        CHECK(SameValues(PackCam(c1), PackCam(c1)) && !SameValues(PackCam(c0), PackCam(c1)));
    }
    {   // smooth keys like Blender's auto-clamped handles (session 39: smoothstep stopped the motion at every key)
        auto track = [](float x0, float x1, float x2) {
            AnimTrack k;
            k.Set(0, At(x0, 0), 30); k.Set(1, At(x1, 0), 30); k.Set(2, At(x2, 0), 30);
            return k;
        };
        auto x = [](AnimTrack& k, float t) { UndoState o; k.Evaluate(t, o); return o.pose.pos[0]; };
        AnimTrack line = track(0, 10, 20);  // straight on: the middle key is passed at speed, not stopped at (15 / s: Blender's own curve, flat at both ends)
        const float v = (x(line, 1.02f) - x(line, 0.98f)) / 0.04f;
        printf("animtest: through-key speed %.2f\n", v);
        CHECK(v > 14.5f && v < 15.5f);
        CHECK(Near(x(line, 1), 10) && Near(x(line, 0), 0) && Near(x(line, 2), 20));
        const float in = (x(line, 1.0f) - x(line, 0.99f)) / 0.01f, out = (x(line, 1.01f) - x(line, 1.0f)) / 0.01f;
        CHECK(std::fabs(in - out) < 1.0f);  // the same speed into and out of the key
        CHECK((x(line, 0.02f) - x(line, 0)) / 0.02f < 2);  // the first key still eases out of rest
        AnimTrack hold = track(0, 10, 10);  // a hold after a move: nothing goes past 10
        bool over = false;
        for (float t = 0; t <= 2; t += 0.01f) over |= x(hold, t) > 10.001f;
        CHECK(!over);
        AnimTrack back = track(0, 10, 0);   // turning back: it stops at 10 and never goes beyond
        over = false;
        for (float t = 0; t <= 2; t += 0.01f) over |= x(back, t) > 10.001f;
        CHECK(!over && std::fabs((x(back, 1.01f) - x(back, 0.99f)) / 0.02f) < 1);
        {   // per axis (Blender's F-curves): X turns back at the middle key, Y keeps going - Y must not stop there
            AnimTrack k;
            UndoState s0 = At(0, 0), s1 = At(10, 0), s2 = At(0, 0);
            s0.pose.pos[1] = 0; s1.pose.pos[1] = 10; s2.pose.pos[1] = 20;
            k.Set(0, s0, 30); k.Set(1, s1, 30); k.Set(2, s2, 30);
            UndoState o1, o2;
            k.Evaluate(0.98f, o1); k.Evaluate(1.02f, o2);
            const float vy = (o2.pose.pos[1] - o1.pose.pos[1]) / 0.04f, vx = (o2.pose.pos[0] - o1.pose.pos[0]) / 0.04f;
            printf("animtest: per axis through the key: x %.2f (turns back), y %.2f (goes on)\n", vx, vy);
            CHECK(vy > 8 && std::fabs(vx) < 1);
        }
        std::vector<ObjKey> ok;  // cameras / lights / cars: the same through their numbers
        ObjSet(ok, 0, {0.0f}, 30); ObjSet(ok, 1, {10.0f}, 30); ObjSet(ok, 2, {20.0f}, 30);
        std::vector<float> a, b;
        ObjEvaluate(ok, 0.98f, a); ObjEvaluate(ok, 1.02f, b);
        CHECK((b[0] - a[0]) / 0.04f > 8);
    }
    {   // a heavy pose track (30 whole-pose keys, 60 bones, every target on): one evaluation must stay far under a frame
        AnimTrack t;
        for (int k = 0; k < 30; ++k) {
            UndoState x = At(float(k * k % 7), float(k * 20));
            for (int b = 0; b < 60; ++b) x.bones["Bone_" + std::to_string(b)].euler[0] = float(k * b % 40);
            for (int l = 0; l < 4; ++l) x.pose.ikSet[l] = x.pose.poleSet[l] = true;
            t.Set(k * 0.1f, x, 30);
        }
        UndoState o;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i) t.Evaluate(i * 0.029f, o);
        printf("animtest: one evaluation %.2f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 100);
    }
    {   // the curve through several keys against Blender 5.3.1's F-curve (Auto Clamped, Continuous Acceleration;
        // tests/animtest/blender_curves.py wrote the numbers)
#include "blender_curves.inc"
        float worst = 0;
        for (const auto& c : kBlenderCurves) {
            float lo = 1e30f, hi = -1e30f;
            for (int i = 0; i < c.n; ++i) { lo = std::min(lo, c.v[i]); hi = std::max(hi, c.v[i]); }
            for (int i = 0; i < kBlenderSamples; ++i) {
                const float at = c.t[0] + (c.t[c.n - 1] - c.t[0]) * i / (kBlenderSamples - 1);
                worst = std::max(worst, std::fabs(KeyCurve(c.t, c.v, c.n, at) - c.y[i]) / (hi - lo));
            }
        }
        printf("animtest: against Blender's curves: worst %.3f %% of the range\n", worst * 100);
        CHECK(worst < 0.002f);
    }
    printf(g_fail ? "animtest: %d FAILED\n" : "animtest: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
