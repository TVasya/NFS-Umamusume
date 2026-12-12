// Offline check of the core: load model + clip, skin at time t, write an OBJ (mirrored Unity space, Y up).
// coretest <model.umamdl> <clip.umaanim|-> <t seconds> <out.obj> [<springs.umaspring> <forward speed m/s>]
// With springs: simulated from 0 to t at 60 fps while she moves forward (+Z) at the given speed.
#include "../../core/uma_core.h"
#include "../../core/uma_spring.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <array>

int main(int argc, char** argv) {
    if (argc < 5) { printf("usage: coretest model clip|- t out.obj\n"); return 1; }
    uma::Model m; uma::Clip c; std::string err;
    if (!m.Load(argv[1], &err)) { printf("model: %s\n", err.c_str()); return 1; }
    bool hasClip = argv[2][0] != '-';
    if (hasClip && !c.Load(argv[2], &err)) { printf("clip: %s\n", err.c_str()); return 1; }
    if (hasClip) c.Bind(m);  // v2 clips are bound by bone name
    std::vector<uma::LocalPose> pose; uma::RestPose(m, pose);
    if (argc >= 7) {
        uma::SpringSet springs;
        if (!springs.Load(argv[5], m, &err)) { printf("springs: %s\n", err.c_str()); return 1; }
        springs.SetHairCollisions(getenv("UMA_HAIRCOLL") != nullptr);  // offline: hair against colliders
        const float t = float(atof(argv[3])), speed = float(atof(argv[6])), dt = 1.0f / 60.0f;
        const float motion[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -speed * dt};
        for (float tt = 0; tt <= t + 1e-4f; tt += dt) {
            uma::RestPose(m, pose);
            if (hasClip) uma::SampleClip(c, tt, pose);
            springs.Apply(m, pose, dt, tt > 0 ? motion : nullptr);
        }
    } else if (hasClip) uma::SampleClip(c, float(atof(argv[3])), pose);
    std::vector<uma::Mat4> world, skin; uma::ComputeSkin(m, pose, world, skin);
    if (const char* list = getenv("UMA_SPRINGDIAG")) {  // "b1,b2,..": per bone, angle of its child direction
        // (world X axis) from the animation's, and from straight down (-Y)
        std::vector<uma::LocalPose> anim; uma::RestPose(m, anim);
        if (hasClip) uma::SampleClip(c, float(atof(argv[3])), anim);
        std::vector<uma::Mat4> aw, as; uma::ComputeSkin(m, anim, aw, as);
        for (const char* q = list; *q;) {
            int b = atoi(q);
            if (b >= 0 && b < int(world.size())) {
                const float* w = world[b].m; const float* a = aw[b].m;
                // child direction: the bone's tip axis is unknown here, use the vector to the child bone's origin
                int ch = -1;
                for (size_t k = 0; k < m.bones.size(); ++k) if (m.bones[k].parent == b) { ch = int(k); break; }
                if (ch >= 0) {
                    auto dir = [&](const std::vector<uma::Mat4>& W) {
                        float d[3] = {W[ch].m[3] - W[b].m[3], W[ch].m[7] - W[b].m[7], W[ch].m[11] - W[b].m[11]};
                        float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 1e-9f;
                        return std::array<float, 3>{d[0] / l, d[1] / l, d[2] / l};
                    };
                    auto s1 = dir(world), a1 = dir(aw);
                    float dev = acosf(fminf(1.0f, s1[0] * a1[0] + s1[1] * a1[1] + s1[2] * a1[2])) * 57.3f;
                    printf("bone %3d %-20s sim vs anim %5.1f deg, sim from down %5.1f, anim from down %5.1f\n", b,
                           m.bones[b].name.c_str(), dev, acosf(fmaxf(-1.0f, -s1[1])) * 57.3f, acosf(fmaxf(-1.0f, -a1[1])) * 57.3f);
                }
                (void)w; (void)a;
            }
            while (*q && *q != ',') ++q;
            if (*q) ++q;
        }
    }
    FILE* f = nullptr; fopen_s(&f, argv[4], "w");
    size_t base = 1;
    for (const auto& mesh : m.meshes) {
        std::vector<uma::SkinnedVertex> sv; uma::SkinMesh(mesh, skin, sv);
        fprintf(f, "o %s\n", mesh.name.c_str());
        for (auto& v : sv) fprintf(f, "v %f %f %f\n", v.pos.x, v.pos.y, v.pos.z);
        for (auto& v : sv) fprintf(f, "vt %f %f\n", v.uv[0], v.uv[1]);
        for (auto& s : mesh.subs) {
            fprintf(f, "usemtl %s\n", m.materials[s.material].name.c_str());
            for (size_t i = 0; i + 2 < s.indices.size(); i += 3) {
                size_t a = base + s.indices[i], b = base + s.indices[i + 1], c = base + s.indices[i + 2];
                fprintf(f, "f %zu/%zu %zu/%zu %zu/%zu\n", a, a, b, b, c, c);
            }
        }
        base += sv.size();
    }
    fclose(f);
    printf("%zu bones, %zu meshes, clip %s (%u frames) -> %s\n", m.bones.size(), m.meshes.size(),
           hasClip ? c.name.c_str() : "-", c.frames, argv[4]);
    return 0;
}
