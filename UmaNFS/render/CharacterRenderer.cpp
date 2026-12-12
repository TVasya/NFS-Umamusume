#include "CharacterRenderer.h"
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }
#include <objidl.h>
#include <gdiplus.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")

namespace render {

// UG2's world.fx is prelit: colour = vertex colour * texture. BBFM's default grey (blackbox_filmmaker/mesh.py).
static constexpr uint32_t kVertexColor = 0xFF808080;

static double Ms() {
    LARGE_INTEGER f, n; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&n);
    return double(n.QuadPart) * 1000.0 / double(f.QuadPart);
}

// PNG -> BGRA with a full box-filtered mip chain (what D3DXCreateTextureFromFile made; it took ~90% of a model's
// load on the game thread, 225-350 ms per outfit, Vasya 2026-11-10). GDI+, so it runs on any thread.
static bool DecodeImage(const std::string& path, std::vector<std::vector<uint32_t>>& mips, UINT& w, UINT& h) {
    static ULONG_PTR token = [] {  // once; GDI+ (WIC clashes with the DX SDK headers): thread-safe for this use
        ULONG_PTR t = 0; Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&t, &in, nullptr); return t;
    }();
    (void)token;
    std::wstring wp(path.begin(), path.end());
    bool ok = false;
    {
        Gdiplus::Bitmap bmp(wp.c_str());
        if (bmp.GetLastStatus() == Gdiplus::Ok) {
            w = bmp.GetWidth(); h = bmp.GetHeight();
            Gdiplus::Rect r(0, 0, INT(w), INT(h));
            Gdiplus::BitmapData d;
            if (bmp.LockBits(&r, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &d) == Gdiplus::Ok) {  // BGRA bytes
                mips.assign(1, std::vector<uint32_t>(size_t(w) * h));
                for (UINT y = 0; y < h; ++y) memcpy(mips[0].data() + size_t(y) * w, (uint8_t*)d.Scan0 + y * d.Stride, w * 4);
                bmp.UnlockBits(&d);
                ok = true;
            }
        }
    }    if (!ok) return false;
    for (UINT lw = w, lh = h; lw > 1 || lh > 1;) {  // 2x2 box per channel
        UINT nw = std::max(1u, lw / 2), nh = std::max(1u, lh / 2);
        const auto& src = mips.back();
        std::vector<uint32_t> dst(size_t(nw) * nh);
        for (UINT y = 0; y < nh; ++y)
            for (UINT x = 0; x < nw; ++x) {
                UINT x0 = std::min(x * 2, lw - 1), x1 = std::min(x * 2 + 1, lw - 1);
                UINT y0 = std::min(y * 2, lh - 1), y1 = std::min(y * 2 + 1, lh - 1);
                uint32_t p[4] = {src[y0 * lw + x0], src[y0 * lw + x1], src[y1 * lw + x0], src[y1 * lw + x1]};
                uint32_t out = 0;
                for (int c = 0; c < 32; c += 8) {
                    uint32_t s = 2;
                    for (uint32_t q : p) s += (q >> c) & 0xFF;
                    out |= (s / 4) << c;
                }
                dst[y * nw + x] = out;
            }
        mips.push_back(std::move(dst));
        lw = nw; lh = nh;
    }
    return true;
}

bool CharacterRenderer::Load(IDirect3DDevice9* dev, const std::string& dir, const std::string& model, const std::string& clip) {
    return Prepare(dir, model, clip) && Upload(dev);
}

std::string CharacterRenderer::Find(const std::string& file) const {
    if (file.find(':') != std::string::npos) return file;  // a full path
    for (const auto& d : search_) {
        std::string p = d + "\\" + file;
        if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    }
    return "";
}

std::vector<std::string> CharacterRenderer::ListClipFiles() const {
    std::vector<std::string> out;
    for (const auto& d : search_) {
        WIN32_FIND_DATAA f;
        HANDLE h = FindFirstFileA((d + "\\*.umaanim").c_str(), &f);
        if (h == INVALID_HANDLE_VALUE) continue;
        do if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(f.cFileName);
        while (FindNextFileA(h, &f));
        FindClose(h);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool CharacterRenderer::Prepare(const std::string& dir, const std::string& model, const std::string& clip,
                                const std::vector<std::string>& shared) {
    const double t0 = Ms();
    dir_ = dir;
    search_ = {dir};
    search_.insert(search_.end(), shared.begin(), shared.end());
    if (!model_.Load((dir + "\\" + model).c_str(), &error_)) return false;
    if (!clip.empty()) {
        clips_.emplace_back();
        if (!clips_.back().Load(Find(clip).c_str(), &error_)) return false;
        clips_.back().Bind(model_);
    }
    {
        // Uma layers a tail motion over the body motion; without it the tail is springs on the bind pose and hangs
        // straight down (Vasya 2026-11-21)
        std::string tf = Find("tail.umaanim"), e;
        hasTail_ = !tf.empty() && tail_.Load(tf.c_str(), &e);
        if (hasTail_) tail_.Bind(model_);
    }
    {
        std::string sp = dir + "\\" + model.substr(0, model.find_last_of('.')) + ".umaspring", e;
        if (GetFileAttributesA(sp.c_str()) != INVALID_FILE_ATTRIBUTES && !springs_.Load(sp.c_str(), model_, &e))
            printf("[Uma] springs not loaded: %s\n", e.c_str());
        std::string fc = Find(model.substr(0, model.find_last_of('.')) + ".umaface");
        if (fc.empty()) fc = Find("face.umaface");  // the Uma's head shared by her outfits (deploy.ps1)
        if (!fc.empty() && !face_.Load(fc.c_str(), model_, &e))
            printf("[Uma] face not loaded: %s\n", e.c_str());
    }
    {   // <model>.umamat (optional, make_umamat.py): per material line "name r g b power" = Uma's _SpecularColor and
        // _SpecularPower; materials not listed keep the defaults
        std::string mp = dir + "\\" + model.substr(0, model.find_last_of('.')) + ".umamat";
        if (FILE* f = fopen(mp.c_str(), "r")) {
            char name[128]; float r, g, b, p; int n = 0;
            while (fscanf(f, "%127s %f %f %f %f", name, &r, &g, &b, &p) == 5)
                for (auto& m : model_.materials)
                    if (m.name == name) { m.spec[0] = r; m.spec[1] = g; m.spec[2] = b; m.spec[3] = p; ++n; }
            fclose(f);
            printf("[Uma] %s: specular for %d materials\n", mp.c_str(), n);
        }
    }
    const double tModel = Ms();
    const size_t nm = model_.materials.size();
    images_.assign(nm * 4, Image{});  // per material: main, shad, base, ctrl
    // Decoded in parallel (session 15: the textures were ~2/3 of an outfit's load, one after another). Materials that
    // share a texture file decode it once.
    struct Job { std::string path; std::vector<size_t> slots; };
    std::vector<Job> jobs;
    for (size_t i = 0; i < nm; ++i) {
        const auto& m = model_.materials[i];
        const std::string* names[4] = {&m.mainTex, &m.shadTex, &m.baseTex, &m.ctrlTex};
        for (int k = 0; k < 4; ++k) {
            if (names[k]->empty()) continue;
            std::string p = Find("tex\\" + *names[k]);
            if (p.empty()) p = dir + "\\tex\\" + *names[k];  // not found: named in the message
            auto j = std::find_if(jobs.begin(), jobs.end(), [&](const Job& x) { return x.path == p; });
            if (j == jobs.end()) jobs.push_back({p, {i * 4 + k}});
            else j->slots.push_back(i * 4 + k);
        }
    }
    std::vector<Image> decoded(jobs.size());
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t j; (j = next++) < jobs.size();) {
            Image& im = decoded[j];
            if (!DecodeImage(jobs[j].path, im.mips, im.w, im.h)) {
                printf("[Uma] texture not loaded: %s\n", jobs[j].path.c_str());
                im = Image{};
            }
        }
    };
    const size_t threads = std::min<size_t>(jobs.size(), std::max(2u, std::min(6u, std::thread::hardware_concurrency())));
    std::vector<std::thread> pool;
    for (size_t t = 1; t < threads; ++t) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
    for (size_t j = 0; j < jobs.size(); ++j)
        for (size_t k = 0; k < jobs[j].slots.size(); ++k)
            images_[jobs[j].slots[k]] = k + 1 < jobs[j].slots.size() ? decoded[j] : std::move(decoded[j]);
    // "_Alpha" materials (glasses lenses): their see-through is the base mask's blue channel (Ikuno Dictus: clear in
    // the middle, a soft opaque rim; checked in Blender, session 19), not the colour texture's alpha (all 255). Copied
    // into this material's own copy of the colour image, so both the game's shaders and ours blend by it.
    for (size_t mi = 0; mi < model_.materials.size(); ++mi) {
        if (model_.materials[mi].name.find("_Alpha") == std::string::npos) continue;
        Image& main = images_[mi * 4];
        const Image& base = images_[mi * 4 + 2];
        if (main.mips.empty() || base.w != main.w || base.h != main.h || base.mips.size() != main.mips.size()) {
            printf("[Uma] %s: no matching base mask, lens alpha left as is\n", model_.materials[mi].name.c_str());
            continue;
        }
        for (size_t l = 0; l < main.mips.size(); ++l)
            for (size_t p = 0; p < main.mips[l].size() && p < base.mips[l].size(); ++p)  // A8R8G8B8: base B -> main A
                main.mips[l][p] = (main.mips[l][p] & 0x00FFFFFFu) | ((base.mips[l][p] & 0xFFu) << 24);
    }
    // eye atlas columns (PupilA / B / C = columns 1 / 2 / 3): which ones are drawn differently from the columns before
    // them (most Umas copy column 0 into 2 and 3: those keys would change nothing, session 25)
    pupilMask_ = 0;
    for (size_t mi = 0; mi < model_.materials.size(); ++mi) {
        if (!(model_.materials[mi].flags & 4)) continue;
        const Image& im = images_[mi * 4];
        if (im.mips.empty() || im.w < 4) continue;
        const UINT cw = im.w / 4;
        auto diff = [&](int a, int b) {  // mean absolute difference per channel of two columns
            double sum = 0;
            for (UINT y = 0; y < im.h; ++y)
                for (UINT x = 0; x < cw; ++x) {
                    const uint32_t p = im.mips[0][size_t(y) * im.w + a * cw + x], q = im.mips[0][size_t(y) * im.w + b * cw + x];
                    for (int c = 0; c < 24; c += 8) sum += std::abs(int(p >> c & 0xff) - int(q >> c & 0xff));
                }
            return sum / (double(im.h) * cw * 3);
        };
        for (int col = 1; col < 4; ++col) {
            bool distinct = true;
            for (int prev = 0; prev < col && distinct; ++prev) distinct = diff(col, prev) > 0.5;
            if (distinct) pupilMask_ |= 1u << (col - 1);
        }
        break;
    }
    printf("[Uma] prepared %s: model+clip %.0f ms, textures %.0f ms (%zu files, %zu threads)\n", model.c_str(),
           tModel - t0, Ms() - tModel, jobs.size(), threads);
    prepared_ = true;
    return true;
}

CharacterRenderer::~CharacterRenderer() {
    for (IDirect3DTexture9* t : textures_) if (t) t->Release();
    if (vb_) vb_->Release();
    if (ib_) ib_->Release();
}

bool CharacterRenderer::Upload(IDirect3DDevice9* dev) {
    if (!prepared_) return false;
    const double t0 = Ms();
    textures_.assign(images_.size(), nullptr);
    for (size_t i = 0; i < images_.size(); ++i) {
        const Image& im = images_[i];
        if (im.mips.empty()) continue;
        IDirect3DTexture9* t = nullptr;
        if (FAILED(dev->CreateTexture(im.w, im.h, UINT(im.mips.size()), 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr))) {
            printf("[Uma] cannot create a %ux%u texture\n", im.w, im.h);
            continue;
        }
        for (UINT l = 0; l < UINT(im.mips.size()); ++l) {
            UINT lw = std::max(1u, im.w >> l), lh = std::max(1u, im.h >> l);
            D3DLOCKED_RECT r;
            if (FAILED(t->LockRect(l, &r, nullptr, 0))) continue;
            for (UINT y = 0; y < lh; ++y) memcpy((uint8_t*)r.pBits + y * r.Pitch, im.mips[l].data() + size_t(y) * lw, lw * 4);
            t->UnlockRect(l);
        }
        textures_[i] = t;
    }
    images_.clear(); images_.shrink_to_fit();  // the pixels live in the textures now
    const double tTex = Ms();

    UINT nv = 0, ni = 0;
    for (const auto& mesh : model_.meshes) {
        meshVertexStart_.push_back(nv);
        nv += UINT(mesh.verts.size());
        for (const auto& s : mesh.subs) ni += UINT(s.indices.size());
    }
    if (FAILED(dev->CreateVertexBuffer(nv * sizeof(Vtx), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &vb_, nullptr)) ||
        FAILED(dev->CreateIndexBuffer(ni * 4, D3DUSAGE_WRITEONLY, D3DFMT_INDEX32, D3DPOOL_MANAGED, &ib_, nullptr))) {
        error_ = "cannot create buffers"; return false;
    }
    uint32_t* idx = nullptr;
    ib_->Lock(0, 0, (void**)&idx, 0);
    UINT at = 0;
    for (size_t mi = 0; mi < model_.meshes.size(); ++mi) {
        for (const auto& s : model_.meshes[mi].subs) {
            const auto& mat = model_.materials[s.material];
            IDirect3DTexture9** t = &textures_[s.material * 4];
            game::DrawBatch b{vb_, ib_, sizeof(Vtx), nv, at, UINT(s.indices.size() / 3), t[0], t[1], t[2], t[3],
                              (mat.flags & 4) != 0, (mat.flags & 8) != 0, {mat.st[0], mat.st[1], mat.st[2], mat.st[3]}, (mat.flags & 2) != 0,
                              {mat.spec[0], mat.spec[1], mat.spec[2], mat.spec[3]}};
            b.alpha = mat.name.find("_Alpha") != std::string::npos;  // e.g. mtl_chr1063_00_hair_Alpha0 (her glasses)
            for (uint32_t i : s.indices) idx[at++] = i + meshVertexStart_[mi];
            batches_.push_back(b);
        }
    }
    ib_->Unlock();
    uma::RestPose(model_, pose_);
    ready_ = true;
    printf("[Uma] uploaded %s: textures %.0f ms, buffers %.0f ms\n", dir_.c_str(), tTex - t0, Ms() - tTex);
    printf("[Uma] character loaded: %zu bones, %u verts, %zu batches, clip %s\n", model_.bones.size(), nv,
           batches_.size(), clips_.empty() ? "-" : clips_[0].name.c_str());
    return true;
}

int CharacterRenderer::AddClip(const std::string& file) {
    uma::Clip c;
    std::string err, path = Find(file);
    if (path.empty() || !c.Load(path.c_str(), &err)) {
        printf("[Uma] clip not loaded: %s (%s)\n", file.c_str(), path.empty() ? "not found" : err.c_str());
        return -1;
    }
    c.Bind(model_);
    printf("[Uma] clip %s: %u frames, loop %u @ %.0f fps\n", c.name.c_str(), c.frames, c.loopFrames, c.rate);
    clips_.push_back(std::move(c));
    return int(clips_.size()) - 1;
}

void CharacterRenderer::SetSpringInput(float dt, const float* motion, bool reset, bool enabled) {
    springsOn_ = enabled;
    springDt_ = dt;
    springMotion_ = motion != nullptr;
    if (motion) memcpy(springM_, motion, sizeof springM_);
    if (reset) springs_.Reset();
}

const std::vector<game::DrawBatch>& CharacterRenderer::Update(float t, const float r[9]) {
    Layer l{0, t, 1};
    return Update(&l, clips_.empty() ? 0 : 1, r);
}

// Weighted average of the layers: positions / scales linear, rotations sign-aligned and normalised (nlerp).
const std::vector<game::DrawBatch>& CharacterRenderer::Update(const Layer* layers, int count, const float r[9]) {
    uma::RestPose(model_, pose_);
    float total = 0;
    for (int i = 0; i < count; ++i)
        if (layers[i].weight > 1e-4f && GetClip(layers[i].clip)) total += layers[i].weight;
    if (total > 0) {
        const size_t n = pose_.size();
        std::vector<uma::LocalPose> acc(n, uma::LocalPose{{0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0}});
        bool first = true;
        for (int i = 0; i < count; ++i) {
            const uma::Clip* c = GetClip(layers[i].clip);
            if (!c || layers[i].weight <= 1e-4f) continue;
            float w = layers[i].weight / total;
            uma::RestPose(model_, layerPose_);
            uma::SampleClip(*c, layers[i].time, layerPose_);
            for (size_t b = 0; b < n; ++b) {
                const auto& p = layerPose_[b];
                auto& a = acc[b];
                a.pos = {a.pos.x + p.pos.x * w, a.pos.y + p.pos.y * w, a.pos.z + p.pos.z * w};
                a.scale = {a.scale.x + p.scale.x * w, a.scale.y + p.scale.y * w, a.scale.z + p.scale.z * w};
                float d = first ? 1.f : a.rot.x * p.rot.x + a.rot.y * p.rot.y + a.rot.z * p.rot.z + a.rot.w * p.rot.w;
                float s = d < 0 ? -w : w;
                a.rot = {a.rot.x + p.rot.x * s, a.rot.y + p.rot.y * s, a.rot.z + p.rot.z * s, a.rot.w + p.rot.w * s};
            }
            first = false;
        }
        for (size_t b = 0; b < n; ++b) {
            auto& q = acc[b].rot;
            float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
            if (l > 1e-6f) { q = {q.x / l, q.y / l, q.z / l, q.w / l}; pose_[b] = acc[b]; }
        }
    }
    if (hasTail_ && tail_.frames > 1) {  // the tail sway, unless a clip of this update keys the tail itself
        bool keyed = false;
        for (int i = 0; i < count && !keyed; ++i) {
            const uma::Clip* c = GetClip(layers[i].clip);
            if (!c || layers[i].weight <= 1e-4f) continue;
            for (const auto& tr : c->tracks)
                for (const auto& tt : tail_.tracks)
                    if (tr.bone == tt.bone && tr.bone < pose_.size()) { keyed = true; break; }
        }
        tailTime_ = std::fmod(tailTime_ + springDt_, tail_.Length());
        // Vasya 2026-11-21: at full strength all the time it is too lively. Only while she stands (her own movement
        // under 0.5 m/s), eased in and out over ~0.5 s, at TailSway strength (rotations nlerped from her pose)
        float speed = 0;
        if (springMotion_ && springDt_ > 1e-4f)
            speed = std::sqrt(springM_[3] * springM_[3] + springM_[7] * springM_[7] + springM_[11] * springM_[11]) / springDt_;
        const float want = speed < 0.5f ? tailSway_ : 0.0f;
        tailW_ += (want - tailW_) * std::fmin(springDt_ * 4.0f, 1.0f);
        if (!keyed && tailW_ > 1e-3f) {
            tailPose_ = pose_;
            uma::SampleClip(tail_, tailTime_, tailPose_);
            for (const auto& tt : tail_.tracks) {
                if (tt.bone >= pose_.size()) continue;
                uma::Quat& a = pose_[tt.bone].rot; const uma::Quat& b = tailPose_[tt.bone].rot;
                const float w = tailW_, s2 = (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) < 0 ? -w : w;
                uma::Quat q{a.x * (1 - w) + b.x * s2, a.y * (1 - w) + b.y * s2, a.z * (1 - w) + b.z * s2, a.w * (1 - w) + b.w * s2};
                const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
                if (l > 1e-6f) a = {q.x / l, q.y / l, q.z / l, q.w / l};
            }
        }
    }
    if (poseHook_) { animPose_ = pose_; poseHook_(poseHookUser_, model_, pose_); }
    if (capturePose) { capturedPose = pose_; captured = true; capturePose = false; }
    if (!face_.Empty()) {  // after the clips (they do not key the eye bones), before the springs (hair)
        float g[2] = {0, 0};
        if (look_) face_.Gaze(world_, lookAt_, g[0], g[1]);  // last frame's head: one frame behind, unnoticeable
        for (int i = 0; i < 2; ++i) gaze_[i] += (g[i] - gaze_[i]) * 0.25f;
        face_.Apply(pose_, blink_, gaze_[0], gaze_[1], expr_, exprWeight_, eyes_);
    }
    if (springsOn_) springs_.Apply(model_, pose_, springDt_, springMotion_ ? springM_ : nullptr);
    springDt_ = 0;  // consumed: an Update without new input does not simulate again
    if (hideHead_)  // after the springs: the hair keeps its motion for when the head comes back
        for (size_t i = 0; i < model_.bones.size() && i < pose_.size(); ++i)
            if (model_.bones[i].name == "Head") { pose_[i].scale = {0.001f, 0.001f, 0.001f}; break; }
    return Skin(r);
}

const std::vector<game::DrawBatch>& CharacterRenderer::Skin(const float r[9]) {
    uma::ComputeSkin(model_, pose_, world_, skin_);
    Vtx* out = nullptr;
    if (FAILED(vb_->Lock(0, 0, (void**)&out, 0))) return batches_;
    for (size_t mi = 0; mi < model_.meshes.size(); ++mi) {
        const auto& mesh = model_.meshes[mi];
        uma::SkinMesh(mesh, skin_, skinned_);
        // UV scale/offset baked per vertex (the world effect has no texture transform): take it from the vertex's
        // first submesh material (eye atlas = 1/4 width).
        std::vector<const float*> st(mesh.verts.size(), nullptr);
        for (const auto& s : mesh.subs)
            for (uint32_t i : s.indices) if (!st[i]) st[i] = model_.materials[s.material].st;
        Vtx* o = out + meshVertexStart_[mi];
        for (size_t v = 0; v < skinned_.size(); ++v) {
            const auto& s = skinned_[v];
            const float* k = st[v];
            float u = s.uv[0], w = s.uv[1];
            if (k) { u = u * k[0] + k[2]; w = w * k[1] + k[3]; }
            // eye atlas (scale 0.25 = 4 columns): the pupil column from the face's info values (PupilA / B / C);
            // R and L share it (the game sets both sides alike)
            if (k && k[0] > 0.24f && k[0] < 0.26f) u += eyes_[0].column * 0.25f;
            const uma::Vec3 &P = s.pos, &N = s.normal;  // row vector * rot
            o[v] = {{P.x * r[0] + P.y * r[3] + P.z * r[6], P.x * r[1] + P.y * r[4] + P.z * r[7], P.x * r[2] + P.y * r[5] + P.z * r[8]},
                    {N.x * r[0] + N.y * r[3] + N.z * r[6], N.x * r[1] + N.y * r[4] + N.z * r[7], N.x * r[2] + N.y * r[5] + N.z * r[8]},
                    kVertexColor, {u, 1.0f - w}, {1, 0, 0, 0}, {0, 0, 0, 0}, s.outline};
        }
    }
    vb_->Unlock();
    for (auto& b : batches_)  // eye batches: highlight strengths for the toon shader (spec is unused on eyes)
        if (b.flat && b.texShad) { b.spec[0] = eyes_[0].high[0]; b.spec[1] = eyes_[0].high[1]; }
    return batches_;
}

void CharacterRenderer::SetFace(float blink, const float* lookAt, const std::vector<uma::FaceWeight>* expression,
                                float exprWeight) {
    blink_ = blink;
    expr_ = expression;
    exprWeight_ = exprWeight;
    look_ = lookAt != nullptr;
    if (lookAt) lookAt_ = {lookAt[0], lookAt[1], lookAt[2]};
}

bool CharacterRenderer::BonePosition(const char* name, float out[3]) const {
    for (size_t i = 0; i < model_.bones.size() && i < world_.size(); ++i) {
        if (model_.bones[i].name != name) continue;
        const float* m = world_[i].m;  // row-major, column vectors: translation in the last column
        out[0] = m[3]; out[1] = m[7]; out[2] = m[11];
        return true;
    }
    return false;
}

}  // namespace render
