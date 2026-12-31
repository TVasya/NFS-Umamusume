// IK checks (studio/Ik.*) on a hand-built arm: shoulder -> Arm_L -> Elbow_L -> Wrist_L, starting in a T-pose (along +X)
// as the studio does. Session 39 (Vasya): raised arms twisted at the shoulder (the upper arm rolled about its own
// length) and an elbow target near the arm's line swung the bend round.
#include "../../studio/Ik.h"
#include <cmath>
#include <cstdio>
#include <vector>

using namespace studio;
static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

static uma::Model Arm() {
    uma::Model m;
    auto add = [&](const char* n, int parent, float x) {
        uma::Bone b;
        b.name = n; b.parent = parent;
        b.restPos = {x, 0, 0}; b.restRot = {0, 0, 0, 1}; b.restScale = {1, 1, 1};
        for (int i = 0; i < 16; ++i) b.bindWorld.m[i] = b.invBind.m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
        m.bones.push_back(b);
    };
    add("Shoulder_L", -1, 0); add("Arm_L", 0, 0.1f); add("Elbow_L", 1, 0.3f); add("Wrist_L", 2, 0.25f);
    return m;
}
static void P(const std::vector<uma::Mat4>& w, int i, float* p) { p[0] = w[i].m[3]; p[1] = w[i].m[7]; p[2] = w[i].m[11]; }
static float Len3(const float* a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// solve with the arm in its T-pose; returns the world matrices
static std::vector<uma::Mat4> Solve(const uma::Model& m, const float* target, const float* pole) {
    std::vector<uma::LocalPose> pose;
    uma::RestPose(m, pose);
    TwoBoneIk ik;
    ik.on[HandL] = true;
    for (int i = 0; i < 3; ++i) ik.target[HandL][i] = target[i];
    if (pole) { ik.poleOn[HandL] = true; for (int i = 0; i < 3; ++i) ik.pole[HandL][i] = pole[i]; }
    ik.Apply(m, pose);
    std::vector<uma::Mat4> w, s;
    uma::ComputeSkin(m, pose, w, s);
    return w;
}

// default elbow / knee targets (PlacePole): square out from the joint, never along the limb
static void Poles() {
    float o[3];
    {   // T-pose arm, the elbow nearer the wrist: behind the elbow, not across her body
        const float a[3] = {0.1f, 1.2f, 0}, b[3] = {0.4f, 1.2f, 0}, c[3] = {0.65f, 1.2f, 0};
        PlacePole(HandL, a, b, c, 0.4f, o);
        CHECK(std::fabs(o[0] - 0.4f) < 1e-3f && std::fabs(o[1] - 1.2f) < 1e-3f && std::fabs(o[2] + 0.4f) < 1e-3f);
        const float a2[3] = {-0.1f, 1.2f, 0}, b2[3] = {-0.4f, 1.2f, 0.002f}, c2[3] = {-0.65f, 1.2f, 0};  // 2 mm of rest bend
        PlacePole(HandR, a2, b2, c2, 0.4f, o);
        CHECK(std::fabs(o[0] + 0.4f) < 1e-3f && o[2] < -0.3f);
    }
    {   // a standing leg, thigh and shin of different lengths: in front of the knee, at its height
        const float a[3] = {0.1f, 0.85f, 0}, b[3] = {0.1f, 0.50f, 0.005f}, c[3] = {0.1f, 0.08f, 0};
        PlacePole(FootL, a, b, c, 0.4f, o);
        CHECK(std::fabs(o[1] - 0.50f) < 0.02f && o[2] > 0.35f);
    }
    {   // a real bend is followed: an elbow bent down stays down
        const float a[3] = {0.1f, 1.2f, 0}, b[3] = {0.3f, 1.0f, 0}, c[3] = {0.5f, 1.2f, 0};
        PlacePole(HandL, a, b, c, 0.4f, o);
        CHECK(std::fabs(o[0] - 0.3f) < 1e-3f && std::fabs(o[1] - 0.6f) < 1e-3f);
    }
    {   // an arm straight out in front: down, not along the arm
        const float a[3] = {0.1f, 1.2f, 0}, b[3] = {0.1f, 1.2f, 0.3f}, c[3] = {0.1f, 1.2f, 0.55f};
        PlacePole(HandL, a, b, c, 0.4f, o);
        CHECK(std::fabs(o[1] - 0.8f) < 1e-3f && std::fabs(o[2] - 0.3f) < 1e-3f);
    }
}
// iktest <model.umamdl>: a real Uma's rest pose, the joints and where the targets go (was: the old placing)
static void Real(const char* path) {
    uma::Model m;
    std::string err;
    if (!m.Load(path, &err)) { printf("iktest: %s\n", err.c_str()); ++g_fail; return; }
    for (int l = 0; l < IkLimbCount; ++l) {
        float p[3][3] = {};
        const char* n[3] = {IkRootBone(l), IkMidBone(l), IkEndBone(l)};
        for (int k = 0; k < 3; ++k) for (const uma::Bone& b : m.bones) if (b.name == n[k]) for (int i = 0; i < 3; ++i) p[k][i] = b.bindWorld.m[i * 4 + 3];
        float o[3], w[3];
        PlacePole(l, p[0], p[1], p[2], 0.4f, o);
        for (int i = 0; i < 3; ++i) w[i] = p[1][i] - (p[0][i] + p[2][i]) * 0.5f;
        const float wl = Len3(w);
        for (int i = 0; i < 3; ++i) w[i] = p[1][i] + (wl > 1e-3f ? w[i] / wl : 0) * 0.4f;
        printf("%-8s joint %6.3f %6.3f %6.3f  target %6.3f %6.3f %6.3f  (was %6.3f %6.3f %6.3f)\n", IkPoleName(l),
               p[1][0], p[1][1], p[1][2], o[0], o[1], o[2], w[0], w[1], w[2]);
    }
}

int main(int argc, char** argv) {
    const uma::Model m = Arm();
    Poles();
    if (argc > 1) Real(argv[1]);
    {   // a raised arm: on target, and the upper arm rolled no more than the shortest swing from the T-pose gives
        const float T[3] = {0.15f, -0.2f, 0.45f}, pole[3] = {0.4f, 0.3f, 0.2f};
        const std::vector<uma::Mat4> w = Solve(m, T, pole);
        float A[3], B[3], C[3];
        P(w, 1, A); P(w, 2, B); P(w, 3, C);
        const float miss[3] = {C[0] - T[0], C[1] - T[1], C[2] - T[2]};
        printf("iktest: hand %.4f m off its target\n", Len3(miss));
        CHECK(Len3(miss) < 0.002f);
        // the upper arm's side axis (its local Y, column 1) against the rest Y swung the shortest way to its direction
        float d[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]};
        const float dl = Len3(d); for (float& x : d) x /= dl;
        const float rest[3] = {1, 0, 0}, ry[3] = {0, 1, 0};
        float ax[3] = {rest[1] * d[2] - rest[2] * d[1], rest[2] * d[0] - rest[0] * d[2], rest[0] * d[1] - rest[1] * d[0]};
        const float s = Len3(ax), c = rest[0] * d[0] + rest[1] * d[1] + rest[2] * d[2];
        float want[3] = {ry[0], ry[1], ry[2]};
        if (s > 1e-6f) {  // Rodrigues: rotate ry about ax by atan2(s, c)
            for (float& x : ax) x /= s;
            const float ang = std::atan2(s, c), cs = std::cos(ang), sn = std::sin(ang);
            const float kd = ax[0] * ry[0] + ax[1] * ry[1] + ax[2] * ry[2];
            const float kx[3] = {ax[1] * ry[2] - ax[2] * ry[1], ax[2] * ry[0] - ax[0] * ry[2], ax[0] * ry[1] - ax[1] * ry[0]};
            for (int i = 0; i < 3; ++i) want[i] = ry[i] * cs + kx[i] * sn + ax[i] * kd * (1 - cs);
        }
        const float got[3] = {w[1].m[1], w[1].m[5], w[1].m[9]};
        const float roll = std::acos(std::max(-1.0f, std::min(1.0f, got[0] * want[0] + got[1] * want[1] + got[2] * want[2]))) * 57.2958f;
        printf("iktest: upper arm roll beyond the shortest swing %.1f deg\n", roll);
        CHECK(roll < 2.0f);
    }
    {   // an elbow target 1 cm to one side of the arm's line, then 1 cm to the other: the elbow must not jump sides
        const float T[3] = {0.55f, 0, 0}, p1[3] = {0.35f, 0.01f, 0}, p2[3] = {0.35f, -0.01f, 0};
        const std::vector<uma::Mat4> w1 = Solve(m, T, p1), w2 = Solve(m, T, p2);
        float B1[3], B2[3];
        P(w1, 2, B1); P(w2, 2, B2);
        const float dd[3] = {B1[0] - B2[0], B1[1] - B2[1], B1[2] - B2[2]};
        printf("iktest: elbow moved %.3f m between the two near-line targets\n", Len3(dd));
        CHECK(Len3(dd) < 0.12f);
    }
    printf(g_fail ? "iktest: %d FAILED\n" : "iktest: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
