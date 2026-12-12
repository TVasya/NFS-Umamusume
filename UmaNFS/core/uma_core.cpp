#include "uma_core.h"
#include <map>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace uma {
namespace {

struct Reader {
    std::vector<uint8_t> buf; size_t at = 0; bool ok = true;
    bool Open(const char* path) {
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") || !f) return false;
        fseek(f, 0, SEEK_END); buf.resize(ftell(f)); fseek(f, 0, SEEK_SET);
        bool r = fread(buf.data(), 1, buf.size(), f) == buf.size();
        fclose(f); return r;
    }
    void Get(void* dst, size_t n) {
        if (at + n > buf.size()) { ok = false; memset(dst, 0, n); return; }
        memcpy(dst, buf.data() + at, n); at += n;
    }
    template <class T> T Get() { T v; Get(&v, sizeof v); return v; }
    std::string Name() { char s[64]; Get(s, 64); s[63] = 0; return s; }
};

bool Fail(std::string* err, const char* msg) { if (err) *err = msg; return false; }

Mat4 Mul(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            r.m[i * 4 + j] = a.m[i * 4] * b.m[j] + a.m[i * 4 + 1] * b.m[4 + j] + a.m[i * 4 + 2] * b.m[8 + j] + a.m[i * 4 + 3] * b.m[12 + j];
    return r;
}

// General 4x4 inverse (cofactors).
Mat4 Inverse(const Mat4& in) {
    const float* m = in.m; float inv[16];
    inv[0] = m[5]*m[10]*m[15]-m[5]*m[11]*m[14]-m[9]*m[6]*m[15]+m[9]*m[7]*m[14]+m[13]*m[6]*m[11]-m[13]*m[7]*m[10];
    inv[4] = -m[4]*m[10]*m[15]+m[4]*m[11]*m[14]+m[8]*m[6]*m[15]-m[8]*m[7]*m[14]-m[12]*m[6]*m[11]+m[12]*m[7]*m[10];
    inv[8] = m[4]*m[9]*m[15]-m[4]*m[11]*m[13]-m[8]*m[5]*m[15]+m[8]*m[7]*m[13]+m[12]*m[5]*m[11]-m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14]+m[4]*m[10]*m[13]+m[8]*m[5]*m[14]-m[8]*m[6]*m[13]-m[12]*m[5]*m[10]+m[12]*m[6]*m[9];
    inv[1] = -m[1]*m[10]*m[15]+m[1]*m[11]*m[14]+m[9]*m[2]*m[15]-m[9]*m[3]*m[14]-m[13]*m[2]*m[11]+m[13]*m[3]*m[10];
    inv[5] = m[0]*m[10]*m[15]-m[0]*m[11]*m[14]-m[8]*m[2]*m[15]+m[8]*m[3]*m[14]+m[12]*m[2]*m[11]-m[12]*m[3]*m[10];
    inv[9] = -m[0]*m[9]*m[15]+m[0]*m[11]*m[13]+m[8]*m[1]*m[15]-m[8]*m[3]*m[13]-m[12]*m[1]*m[11]+m[12]*m[3]*m[9];
    inv[13] = m[0]*m[9]*m[14]-m[0]*m[10]*m[13]-m[8]*m[1]*m[14]+m[8]*m[2]*m[13]+m[12]*m[1]*m[10]-m[12]*m[2]*m[9];
    inv[2] = m[1]*m[6]*m[15]-m[1]*m[7]*m[14]-m[5]*m[2]*m[15]+m[5]*m[3]*m[14]+m[13]*m[2]*m[7]-m[13]*m[3]*m[6];
    inv[6] = -m[0]*m[6]*m[15]+m[0]*m[7]*m[14]+m[4]*m[2]*m[15]-m[4]*m[3]*m[14]-m[12]*m[2]*m[7]+m[12]*m[3]*m[6];
    inv[10] = m[0]*m[5]*m[15]-m[0]*m[7]*m[13]-m[4]*m[1]*m[15]+m[4]*m[3]*m[13]+m[12]*m[1]*m[7]-m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14]+m[0]*m[6]*m[13]+m[4]*m[1]*m[14]-m[4]*m[2]*m[13]-m[12]*m[1]*m[6]+m[12]*m[2]*m[5];
    inv[3] = -m[1]*m[6]*m[11]+m[1]*m[7]*m[10]+m[5]*m[2]*m[11]-m[5]*m[3]*m[10]-m[9]*m[2]*m[7]+m[9]*m[3]*m[6];
    inv[7] = m[0]*m[6]*m[11]-m[0]*m[7]*m[10]-m[4]*m[2]*m[11]+m[4]*m[3]*m[10]+m[8]*m[2]*m[7]-m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11]+m[0]*m[7]*m[9]+m[4]*m[1]*m[11]-m[4]*m[3]*m[9]-m[8]*m[1]*m[7]+m[8]*m[3]*m[5];
    inv[15] = m[0]*m[5]*m[10]-m[0]*m[6]*m[9]-m[4]*m[1]*m[10]+m[4]*m[2]*m[9]+m[8]*m[1]*m[6]-m[8]*m[2]*m[5];
    float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    Mat4 r; float d = det != 0 ? 1.0f / det : 0;
    for (int i = 0; i < 16; ++i) r.m[i] = inv[i] * d;
    return r;
}

Mat4 Trs(const LocalPose& p) {
    float x = p.rot.x, y = p.rot.y, z = p.rot.z, w = p.rot.w;
    float n = std::sqrt(x * x + y * y + z * z + w * w); if (n > 0) { x /= n; y /= n; z /= n; w /= n; }
    Mat4 r = {{
        (1 - 2 * (y * y + z * z)) * p.scale.x, (2 * (x * y - z * w)) * p.scale.y, (2 * (x * z + y * w)) * p.scale.z, p.pos.x,
        (2 * (x * y + z * w)) * p.scale.x, (1 - 2 * (x * x + z * z)) * p.scale.y, (2 * (y * z - x * w)) * p.scale.z, p.pos.y,
        (2 * (x * z - y * w)) * p.scale.x, (2 * (y * z + x * w)) * p.scale.y, (1 - 2 * (x * x + y * y)) * p.scale.z, p.pos.z,
        0, 0, 0, 1}};
    return r;
}

}  // namespace

bool Model::Load(const char* path, std::string* err) {
    Reader r;
    if (!r.Open(path)) return Fail(err, "cannot open model");
    char magic[4]; r.Get(magic, 4);
    uint32_t version = 0;
    if (memcmp(magic, "UMDL", 4) || (version = r.Get<uint32_t>()) < 1 || version > 3) return Fail(err, "not a UMDL v1-v3 file");
    bones.resize(r.Get<uint32_t>());
    for (auto& b : bones) {
        b.name = r.Name(); b.parent = r.Get<int32_t>();
        r.Get(b.bindWorld.m, 64); b.invBind = Inverse(b.bindWorld);
        r.Get(&b.restPos, 12); r.Get(&b.restRot, 16); r.Get(&b.restScale, 12);
    }
    materials.resize(r.Get<uint32_t>());
    for (auto& m : materials) {
        m.name = r.Name(); m.mainTex = r.Name(); r.Get(m.st, 16); m.flags = r.Get<uint32_t>();
        if (version >= 2) { m.shadTex = r.Name(); m.baseTex = r.Name(); m.ctrlTex = r.Name(); }
    }
    meshes.resize(r.Get<uint32_t>());
    for (auto& m : meshes) {
        m.name = r.Name();
        uint32_t nv = r.Get<uint32_t>(), ns = r.Get<uint32_t>();
        m.verts.resize(nv);
        const size_t onDisk = version >= 3 ? sizeof(Vertex) : sizeof(Vertex) - 4;  // v3 added u8[4] colour
        for (auto& v : m.verts) {
            r.Get(&v, onDisk);
            if (version < 3) v.color[0] = v.color[1] = v.color[2] = v.color[3] = 255;
        }
        m.subs.resize(ns);
        for (auto& s : m.subs) {
            s.material = r.Get<uint32_t>();
            s.indices.resize(r.Get<uint32_t>());
            for (auto& i : s.indices) i = nv > 65535 ? r.Get<uint32_t>() : r.Get<uint16_t>();
        }
    }
    return r.ok ? true : Fail(err, "model file truncated");
}

bool Clip::Load(const char* path, std::string* err) {
    Reader r;
    if (!r.Open(path)) return Fail(err, "cannot open clip");
    char magic[4]; r.Get(magic, 4);
    const uint32_t version = r.Get<uint32_t>();
    if (memcmp(magic, "UANM", 4) || version < 1 || version > 2) return Fail(err, "not a UANM v1 / v2 file");
    name = r.Name(); rate = r.Get<float>(); frames = r.Get<uint32_t>();
    tracks.resize(r.Get<uint32_t>());
    for (auto& t : tracks) {
        if (version >= 2) { t.boneName = r.Name(); t.bone = 0xFFFF; }  // bound by name (Bind)
        else t.bone = r.Get<uint16_t>();
        t.mask = r.Get<uint16_t>();
        if (version >= 2) r.Get<uint16_t>();  // padding
        t.stride = (t.mask & 1 ? 3 : 0) + (t.mask & 2 ? 4 : 0) + (t.mask & 4 ? 3 : 0);
        t.data.resize(size_t(t.stride) * frames); r.Get(t.data.data(), t.data.size() * 4);
    }
    if (!r.ok) return Fail(err, "clip file truncated");
    // Uma loops end on (near) copies of frame 0 or of the frame before (run02_base: frames 18, 19 == 0; run05: 25 ==
    // 24 ~= 0): each one is a hold at every wrap (Vasya 2026-11-09). Drop end frames that barely move compared with
    // the clip's typical frame step. Rotations only (the hip may carry root motion).
    auto dist = [&](uint32_t a, uint32_t b) {
        float s = 0;
        for (const auto& t : tracks) {
            if (!(t.mask & 2)) continue;
            int o = t.mask & 1 ? 3 : 0;
            for (int i = 0; i < 4; ++i) {
                float d = t.data[size_t(a) * t.stride + o + i] - t.data[size_t(b) * t.stride + o + i];
                s += d * d;
            }
        }
        return std::sqrt(s);
    };
    loopFrames = frames;
    if (frames > 3) {
        std::vector<float> steps;
        for (uint32_t f = 0; f + 1 < frames; ++f) steps.push_back(dist(f, f + 1));
        std::nth_element(steps.begin(), steps.begin() + steps.size() / 2, steps.end());
        const float tiny = 0.15f * steps[steps.size() / 2];
        while (loopFrames > 2 && (dist(loopFrames - 1, 0) < tiny || dist(loopFrames - 1, loopFrames - 2) < tiny))
            --loopFrames;
    }
    return true;
}

bool Clip::Save(const char* path) const {
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") || !f) return false;
    auto put = [&](const void* d, size_t n) { fwrite(d, 1, n, f); };
    auto name64 = [&](const std::string& s) { char b[64] = {}; strncpy_s(b, s.c_str(), _TRUNCATE); put(b, 64); };
    const uint32_t version = 2, count = uint32_t(tracks.size());
    put("UANM", 4); put(&version, 4); name64(name); put(&rate, 4); put(&frames, 4); put(&count, 4);
    for (const auto& t : tracks) {
        name64(t.boneName);
        const uint16_t mask = t.mask, pad = 0;
        put(&mask, 2); put(&pad, 2);
        put(t.data.data(), t.data.size() * 4);
    }
    const bool ok = ferror(f) == 0;
    fclose(f);
    return ok;
}

void Clip::Bind(const Model& m) {
    std::map<std::string, uint16_t> index;
    for (size_t i = 0; i < m.bones.size(); ++i) index.emplace(m.bones[i].name, uint16_t(i));
    std::vector<Track> kept;
    for (auto& t : tracks) {
        if (t.boneName.empty()) { kept.push_back(std::move(t)); continue; }
        auto it = index.find(t.boneName);
        if (it == index.end()) continue;
        t.bone = it->second;
        kept.push_back(std::move(t));
    }
    tracks = std::move(kept);
}

void RestPose(const Model& m, std::vector<LocalPose>& out) {
    out.resize(m.bones.size());
    for (size_t i = 0; i < m.bones.size(); ++i) out[i] = {m.bones[i].restPos, m.bones[i].restRot, m.bones[i].restScale};
}

void SampleClip(const Clip& c, float t, std::vector<LocalPose>& pose) {
    if (!c.frames) return;
    const uint32_t n = c.once ? c.frames : c.loopFrames ? c.loopFrames : c.frames;
    float f;
    uint32_t a, b;
    if (c.once) {  // clamped to the last frame, never back to frame 0
        f = std::clamp(t * c.rate, 0.0f, float(n - 1));
        a = uint32_t(f); b = std::min(a + 1, n - 1);
    } else {
        f = std::fmod(t * c.rate, float(n));
        if (f < 0) f += n;
        a = uint32_t(f) % n; b = (a + 1) % n;
    }
    float k = f - std::floor(f);
    for (const auto& tr : c.tracks) {
        if (tr.bone >= pose.size()) continue;
        const float* pa = &tr.data[size_t(a) * tr.stride];
        const float* pb = &tr.data[size_t(b) * tr.stride];
        LocalPose& p = pose[tr.bone];
        int o = 0;
        if (tr.mask & 1) { p.pos = {pa[0] + (pb[0] - pa[0]) * k, pa[1] + (pb[1] - pa[1]) * k, pa[2] + (pb[2] - pa[2]) * k}; o = 3; }
        if (tr.mask & 2) {
            float s = (pa[o] * pb[o] + pa[o + 1] * pb[o + 1] + pa[o + 2] * pb[o + 2] + pa[o + 3] * pb[o + 3]) < 0 ? -1.f : 1.f;
            Quat q = {pa[o] + (s * pb[o] - pa[o]) * k, pa[o + 1] + (s * pb[o + 1] - pa[o + 1]) * k,
                      pa[o + 2] + (s * pb[o + 2] - pa[o + 2]) * k, pa[o + 3] + (s * pb[o + 3] - pa[o + 3]) * k};
            float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            p.rot = {q.x / n, q.y / n, q.z / n, q.w / n}; o += 4;
        }
        if (tr.mask & 4) p.scale = {pa[o] + (pb[o] - pa[o]) * k, pa[o + 1] + (pb[o + 1] - pa[o + 1]) * k, pa[o + 2] + (pb[o + 2] - pa[o + 2]) * k};
    }
}

void ComputeSkin(const Model& m, const std::vector<LocalPose>& pose, std::vector<Mat4>& world, std::vector<Mat4>& skin) {
    world.resize(m.bones.size()); skin.resize(m.bones.size());
    for (size_t i = 0; i < m.bones.size(); ++i) {  // parents come first (packer guarantees it)
        Mat4 local = Trs(pose[i]);
        world[i] = m.bones[i].parent >= 0 ? Mul(world[m.bones[i].parent], local) : local;
        skin[i] = Mul(world[i], m.bones[i].invBind);
    }
}

void SkinMesh(const Mesh& mesh, const std::vector<Mat4>& skin, std::vector<SkinnedVertex>& out) {
    out.resize(mesh.verts.size());
    for (size_t v = 0; v < mesh.verts.size(); ++v) {
        const Vertex& in = mesh.verts[v];
        float p[3] = {}, n[3] = {};
        for (int j = 0; j < 4; ++j) {
            float w = in.weight[j];
            if (w <= 0) continue;
            const float* s = skin[in.bone[j]].m;
            for (int r = 0; r < 3; ++r) {
                p[r] += w * (s[r * 4] * in.pos.x + s[r * 4 + 1] * in.pos.y + s[r * 4 + 2] * in.pos.z + s[r * 4 + 3]);
                n[r] += w * (s[r * 4] * in.normal.x + s[r * 4 + 1] * in.normal.y + s[r * 4 + 2] * in.normal.z);
            }
        }
        float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); if (l > 0) { n[0] /= l; n[1] /= l; n[2] /= l; }
        out[v] = {{p[0], p[1], p[2]}, {n[0], n[1], n[2]}, {in.uv[0], in.uv[1]}, in.color[0] / 255.0f};
    }
}

}  // namespace uma
