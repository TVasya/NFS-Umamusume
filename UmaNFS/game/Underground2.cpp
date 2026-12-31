// NFS Underground 2: hooks, player car, drawing through the game's own effects.
// Engine draw path ported from BBFM (L:\IDAAI\NFSMWBlenderRenderer, DrawEffectPass / GameProfile UG2).
#include "Underground2.h"
#include "Underground2Skins.h"
#include "Underground2Dbm.h"
#include "../render/ToonShader.h"
#include <memory>
#include <algorithm>
#include <map>
#include <set>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <malloc.h>
#include <utility>
#include <intrin.h>
#include <string>
#include <vector>

namespace game {
uintptr_t FrontEndSlotCar();  // front end (Phase 3), below
int FrontEndSlotCars(uintptr_t* out, int max);
extern uintptr_t g_feCar;
extern bool g_feFrame;
int SlotOfType(int t);  // car slots (outside the anonymous namespace), defined below
namespace {

// --- addresses (SPEED2.EXE 1.2) ---
constexpr uintptr_t kPlayersByIndex = 0x008900B4, kNumPlayers = 0x008900BC;
constexpr uintptr_t kD3DDevice = 0x00870974;
constexpr uintptr_t kEffectTable = 0x0086EB28;      // eEffect*[]; 0 = world, 4 = worldbone
constexpr uintptr_t kCurEffect = 0x00870910, kCurRenderTarget = 0x00870848;
constexpr uintptr_t kSetObjectParams = 0x005BDDE0;  // cdecl (const D3DXMATRIX* localToWorld, int viewId)
constexpr uintptr_t kObjParamsCache = 0x00876850;
constexpr uintptr_t kPostWorldFlushCall = 0x005CB2A0;  // E8 -> render-list flush after main-view scenery
constexpr uintptr_t kRenderFlush = 0x005CF420;
constexpr uintptr_t kReflectFlushCall = 0x005CAC2E;    // E8 -> same flush, ends the road-reflection pass (RT/view bound)
// eEffect: vtbl[1] Start, vtbl[2] End, +28 param handle table, +32 ID3DXEffect*
constexpr int kFxParams = 28, kFxEffect = 32;
// ID3DXEffect vtable byte offsets in UG2's D3DX
constexpr int kVtBegin = 260, kVtBeginPass = 264, kVtCommit = 268, kVtEndPass = 272, kVtEnd = 276, kVtSetTexture = 208,
              kVtSetVector = 136;
constexpr int kHDiffuseMap = 316, kHTextureOffset = 2236;
// worldbone (eEffect 4): colour = (DiffuseMin + N.V*DiffuseRange) * SH(normal; HarmonicCoeff[10]); BBFM SetSkinnedParams
constexpr int kBoneEffect = 4, kHBlendMatrices = 276, kHWorldViewProj = 2396, kHHarmonic = 1276, kHDiffuseMin = 356,
              kHDiffuseRange = 396;
constexpr int kVtSetMatrix = 152, kVtSetVectorArray = 144, kVtSetMatrixArray = 160;
constexpr uintptr_t kEViews = 0x00832DE0, kEViewStride = 0x70;  // *(eView) -> matrix block, +0x80 world->clip
int g_mainViewId = -1;  // view of her last main (not reflection) draw: the debug overlay projects with it
// Game lights the crowd way: setup(lc, rig, objMatrix, *(eView+64), &camPos, eView), apply(lc, objMatrix)
constexpr uintptr_t kSetupLightContext = 0x0048F600, kApplyLightContext = 0x005BD140, kLightRig = 0x007F3F78;
// Car: input object +0x30 (vtable +20 enable, +24 disable), pos +0x60, fwd +0x90, up +0xB0, CarTypeInfo* +0x0C
constexpr int kPlayerCar = 0x04, kCarInput = 0x30, kCarPos = 0x60, kCarFwd = 0x90, kCarUp = 0xB0, kCarTypeInfo = 0x0C;
constexpr int kCarRendering = 0x550;  // byte: drawn or not (Ug2Online game.h, BBFM GameProfile)
constexpr int kTiWheels = 0x120, kTiWheelStride = 0x30;
constexpr int kCarSuspension = 0x380;
float g_footOffset = 0;  // NFSUma.ini [Render] FootOffset: metres, + = higher
float g_outlineWidth = 0.0008f;  // NFSUma.ini [Render] OutlineWidth
// MainLoop 0x581407: E8 -> World::DoTimestep 0x609CE0 (thiscall World*, float dt), once per frame, skipped on pause.
// Inside: controllers, car input (car+0x30 vtable+4), Car::BeginMovement, DoTimestepMove, collisions, FinishMovement.
constexpr uintptr_t kWorldStepCall = 0x00581407, kWorldStep = 0x00609CE0;
// CarState rows (BBFM GameProfile UG2, Ug2Online ghost.cpp): velocity, side row, angular velocity
constexpr int kCarVel = 0x70, kCarSide = 0xA0, kCarAngVel = 0x110;
// Car::SetMovementMode 0x5F46A0: car+0x28 mode (1 = PhysicsMover), car+0x34 mover; PhysicsMover+0x20 RigidBody*.
// RigidBody::SetState 0x59B9B0 thiscall (pos, bMatrix4* (car+0x90, rows fwd/side/up), vel, angVel, out = 0)
constexpr int kCarMoveMode = 0x28, kCarMover = 0x34, kMoverRigidBody = 0x20;
constexpr uintptr_t kRigidBodySetState = 0x0059B9B0;
constexpr uintptr_t kCurrentRace = 0x00890118;  // Race*
// Player engine sound: CARSFX_PlayerEngine::SetEngineParams 0x474310 scales every engine volume by vtable+56
// SFX_Base::GetQ15Output (thiscall (int channel), retn 4); returning 0 silences the engine. Only the player engine
// class: turbo / shift SFX classes are shared with AI cars.
constexpr uintptr_t kPlayerEngineVtQ15 = 0x0078AF30 + 56, kGetQ15Output = 0x0045E390;
bool g_engineMuted;
int __fastcall Hook_EngineQ15(void* self, void*, int channel) {
    if (g_engineMuted) return 0;
    return reinterpret_cast<int(__thiscall*)(void*, int)>(kGetQ15Output)(self, channel);
}
constexpr float kMaxRiseSpeed = 3.0f;  // m/s up: enough for kerbs and ramps' suspension, not a launch

void (*g_draw)(bool reflection);
bool g_previewPass = false;  // the camera preview's draw: reflection's last pose, not mirrored
uintptr_t g_flushTarget;   // chained: whoever hooked the flush before us (BBFM), else kRenderFlush
uintptr_t g_reflectTarget;
uintptr_t g_stepTarget;
void (*g_simTick)(float dt);
IDirect3DVertexDeclaration9* g_worldDecl;
IDirect3DVertexDeclaration9* g_boneDecl;

void EnsureDecls(IDirect3DDevice9* dev) {
    if (!g_worldDecl) {
        D3DVERTEXELEMENT9 el[] = {
            {0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
            {0, 12, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_NORMAL, 0},
            {0, 24, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
            {0, 28, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0},
            {0, 36, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_BLENDWEIGHT, 0},
            {0, 52, D3DDECLTYPE_UBYTE4, 0, D3DDECLUSAGE_BLENDINDICES, 0},
            D3DDECL_END()};
        dev->CreateVertexDeclaration(el, &g_boneDecl);
        el[4] = D3DDECL_END();
        dev->CreateVertexDeclaration(el, &g_worldDecl);
    }
}

// Lights sampled at `at` (world point, object centre), uploaded into the current effect by the engine.
alignas(16) static uint8_t g_lightCtx[448];  // the last light context built
bool ApplyGameLight(const D3DXVECTOR3& at, int viewId) {
    uint8_t* lc = g_lightCtx;
    static D3DXMATRIX m;
    D3DXMatrixTranslation(&m, at.x, at.y, at.z);
    uint8_t* view = (uint8_t*)(kEViews + uintptr_t(viewId) * kEViewStride);
    uint8_t* camBlock = *(uint8_t**)(view + 64);
    if (!camBlock) return false;
    const float* c = (const float*)camBlock;
    float camPos[4] = {c[16], c[17], c[18], 1.0f};
    auto setup = (int(__cdecl*)(void*, const void*, const D3DXMATRIX*, void*, float*, void*))kSetupLightContext;
    auto apply = (int(__cdecl*)(void*, const D3DXMATRIX*))kApplyLightContext;
    if (!setup(lc, (const void*)kLightRig, &m, camBlock, camPos, view)) return false;
    apply(lc, &m);
    return true;
}

template <class R, class... A> R FxCall(void* effect, int off, A... args) {
    return (*(R(__stdcall**)(void*, A...))(*(uint8_t**)effect + off))(effect, args...);
}

// The game's vertex input around our drawing: stream 0, indices, declaration. The shadow's DrawPrimitiveUP leaves
// stream 0 unbound and her draws bind our buffers; the front end's BACKDROP, drawn after our hook, kept drawing from
// whatever stream was bound (half its vertices in the wrong place, Vasya 2026-11-09).
struct KeepVertexInput {
    IDirect3DDevice9* dev = *(IDirect3DDevice9**)kD3DDevice;
    IDirect3DVertexBuffer9* vb = nullptr; UINT offset = 0, stride = 0;
    IDirect3DIndexBuffer9* ib = nullptr;
    IDirect3DVertexDeclaration9* decl = nullptr;
    KeepVertexInput() {
        if (!dev) return;
        dev->GetStreamSource(0, &vb, &offset, &stride);
        dev->GetIndices(&ib);
        dev->GetVertexDeclaration(&decl);
    }
    ~KeepVertexInput() {
        if (!dev) return;
        dev->SetStreamSource(0, vb, offset, stride);
        dev->SetIndices(ib);
        dev->SetVertexDeclaration(decl);
        if (vb) vb->Release();
        if (ib) ib->Release();
        if (decl) decl->Release();
    }
};

// --- RenderMode::GroundLit: the world's baked vertex colour under her feet (lamp pools, IDA 2026-11-12) ---
// The render-list flush 0x5CF420 walks lists at 0x870D30 (16 buckets x 23 effects, 8-byte circular list heads, effect
// i = eEffect kEffectTable[i]) and empties them as it draws, so they are read before the original runs. Per list
// item (+0x18: circular list of draws); per draw: +0x08 strip (+0x0C index count, +0x34 index pointer), +0x10 ->
// mesh pointer, +0x24 object matrix (handed to SetObjectParams). Mesh: +0x18 index base (u16, CPU), +0x28 vertices
// (CPU copy, uploaded into the vertex buffer on first use), +0x34 vertex count. Stride = eEffect +8; world vertices
// are 24 bytes: float3 position, D3DCOLOR (BGRA) at +0x0C. World colour = 2 * tex * vc, so 2 * vc is the light the
// ground got (NFSMW MapEditor docs/ug2-shaders).
constexpr uintptr_t kRenderLists = 0x00870D30, kRenderListsEnd = 0x008718B0;
constexpr int kEffects = 23, kWorldStride = 24;
float g_groundStrength = 1.0f;          // NFSUma.ini [Render] GroundLightStrength
bool g_groundWanted = false;            // GroundLit drew last frame
struct GroundHit { float z; float rgb[3]; };
// One per Uma drawn (her, AI Umas, the turntable's two): her feet, her eased game light and ground tint. A draw takes
// the nearest point of the last frames (cars move < 2 m a frame), so each keeps her own light (session 15: everyone
// got the player's).
struct LightPoint {
    D3DXVECTOR3 at{0, 0, 0}, tint{1, 1, 1};
    render::ToonLight light; bool haveLight = false;
    GroundHit best{-1e30f, {0, 0, 0}};
    uint32_t seen = 0;   // frame last drawn (0 = free)
    bool claimed = false, wanted = false, feWanted = false;  // sample at the next world / menu scan
};
constexpr int kLightPoints = 40;  // her, up to 32 other Umas ([AI] DrawUmas), the turntable's two, spare
LightPoint g_lightPoints[kLightPoints];
uint32_t g_lightFrame = 1;  // counts frames (Hook_Hud)
LightPoint& ClaimLightPoint(const D3DXVECTOR3& at, bool reflection) {
    LightPoint* best = nullptr; float bestD = 6.0f * 6.0f;
    for (auto& p : g_lightPoints) {  // nearest, recently used, not yet taken this frame
        if (!p.seen || p.seen + 30 < g_lightFrame || (!reflection && p.claimed && p.seen == g_lightFrame)) continue;
        const D3DXVECTOR3 d = p.at - at;
        const float dd = D3DXVec3LengthSq(&d);
        if (dd < bestD) { bestD = dd; best = &p; }
    }
    if (!best) {  // a new one: the oldest, starting from the light of the one drawn last (a fresh menu capture
        // came out in the UI's green and eased from there, Vasya session 15)
        const LightPoint* last = nullptr;
        for (const auto& p : g_lightPoints) if (p.seen && p.haveLight && (!last || p.seen > last->seen)) last = &p;
        best = &g_lightPoints[0];
        for (auto& p : g_lightPoints) if (p.seen < best->seen) best = &p;
        LightPoint fresh;
        if (last && last != best) { fresh.light = last->light; fresh.haveLight = true; fresh.tint = last->tint; }
        *best = fresh;
    }
    if (!reflection) { best->at = at; best->seen = g_lightFrame; best->claimed = true; }
    return *best;
}

// best (highest under her, at most 0.6 m above her feet, down to 4 m below) triangle of one draw; SEH-guarded: game
// memory, read as it is about to be drawn
bool SampleDraw(const uint8_t* draw, const float* at, GroundHit& best, bool skipBlack) {
    __try {
        const uint8_t* strip = *(const uint8_t* const*)(draw + 0x08);
        const uint8_t* const* meshPtr = *(const uint8_t* const* const*)(draw + 0x10);
        const float* m = *(const float* const*)(draw + 0x24);
        if (!strip || !meshPtr || !*meshPtr) return false;
        const uint8_t* mesh = *meshPtr;
        const uint8_t* verts = *(const uint8_t* const*)(mesh + 0x28);
        const uint32_t nVerts = *(const uint32_t*)(mesh + 0x34);
        const uint16_t* idx = *(const uint16_t* const*)(strip + 0x34);
        const uint32_t nIdx = *(const uint32_t*)(strip + 0x0C);
        if (!verts || !idx || !nVerts || nVerts >= 0xFFFF || nIdx < 3 || nIdx > 600000) return false;
        auto P = [&](uint16_t i, float out[3]) {
            const float* v = (const float*)(verts + size_t(i) * kWorldStride);
            if (!m) { out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; return; }
            for (int k = 0; k < 3; ++k) out[k] = v[0] * m[k] + v[1] * m[4 + k] + v[2] * m[8 + k] + m[12 + k];
        };
        bool hit = false;
        for (uint32_t t = 0; t + 2 < nIdx; t += 3) {
            const uint16_t i0 = idx[t], i1 = idx[t + 1], i2 = idx[t + 2];
            if (i0 >= nVerts || i1 >= nVerts || i2 >= nVerts) continue;
            float a[3], b[3], c[3];
            P(i0, a); P(i1, b); P(i2, c);
            // quick reject on x / y
            if ((a[0] < at[0] && b[0] < at[0] && c[0] < at[0]) || (a[0] > at[0] && b[0] > at[0] && c[0] > at[0]) ||
                (a[1] < at[1] && b[1] < at[1] && c[1] < at[1]) || (a[1] > at[1] && b[1] > at[1] && c[1] > at[1])) continue;
            const float d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
            if (fabsf(d) < 1e-6f) continue;  // vertical (walls) or degenerate
            const float w0 = ((b[1] - c[1]) * (at[0] - c[0]) + (c[0] - b[0]) * (at[1] - c[1])) / d;
            const float w1 = ((c[1] - a[1]) * (at[0] - c[0]) + (a[0] - c[0]) * (at[1] - c[1])) / d;
            const float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            const float z = w0 * a[2] + w1 * b[2] + w2 * c[2];
            if (z > at[2] + 0.6f || z < at[2] - 4.0f || z <= best.z) continue;
            const uint8_t* c0 = verts + size_t(i0) * kWorldStride + 0x0C;
            const uint8_t* c1 = verts + size_t(i1) * kWorldStride + 0x0C;
            const uint8_t* c2 = verts + size_t(i2) * kWorldStride + 0x0C;
            // menus only: all-black vertex colour = the showroom disc's shadow mesh (SHD texture, vc 0,0,0), not a
            // floor: it tinted menu Umas dark (Vasya 2026-11-14). The world keeps it (a custom map may bake black).
            if (skipBlack && !(c0[0] | c0[1] | c0[2] | c1[0] | c1[1] | c1[2] | c2[0] | c2[1] | c2[2])) continue;
            best.z = z;
            for (int k = 0; k < 3; ++k)  // BGRA bytes: rgb k -> byte 2 - k
                best.rgb[k] = (w0 * c0[2 - k] + w1 * c1[2 - k] + w2 * c2[2 - k]) / 255.0f;
            hit = true;
        }
        return hit;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// One scan of the render lists as they are now: best ground hit under her, draws seen. site = the flush call (log).
void ScanLists(int& draws, uintptr_t site, bool menu) {
    auto want = [menu](const LightPoint& p) { return menu ? p.feWanted : p.wanted; };
    static int listed = 0;
    int per[kEffects] = {};
    for (uintptr_t bucket = kRenderLists; bucket < kRenderListsEnd; bucket += kEffects * 8) {
        for (int e = 0; e < kEffects; ++e) {
            const uint8_t* fx = *(const uint8_t* const*)(kEffectTable + 4 * e);
            const uintptr_t head = bucket + e * 8;
            int guard = 0;
            for (uintptr_t item = *(const uintptr_t*)head; item && item != head && guard < 20000; item = *(const uintptr_t*)item, ++guard) {
                ++per[e];
                if (!fx || e == kBoneEffect || *(const int*)(fx + 8) != kWorldStride) continue;
                const uintptr_t drawsHead = item + 0x18;
                for (uintptr_t d = *(const uintptr_t*)drawsHead; d && d != drawsHead && guard < 20000; d = *(const uintptr_t*)d, ++guard) {
                    for (auto& p : g_lightPoints) {
                        if (!want(p)) continue;
                        const float at[3] = {p.at.x, p.at.y, p.at.z};
                        SampleDraw((const uint8_t*)d, at, p.best, menu);
                    }
                    ++draws;
                }
            }
        }
    }
    // which effects hold draws at which flush (first frames only): finds where a scene's floor goes
    if (listed < 40) {
        bool any = false;
        for (int e = 0; e < kEffects; ++e) any |= per[e] != 0;
        if (any) {
            ++listed;
            printf("[Uma] render lists at %06X:", unsigned(site));
            for (int e = 0; e < kEffects; ++e) {
                const uint8_t* fx = *(const uint8_t* const*)(kEffectTable + 4 * e);
                if (per[e]) printf(" fx%d=%d(stride %d)", e, per[e], fx ? *(const int*)(fx + 8) : -1);
            }
            printf("\n");
        }
    }
}

void UseGroundHit(LightPoint& p, int draws, bool frontEnd) {
    const GroundHit& best = p.best;
    static int logged[2] = {0, 0};
    if (logged[frontEnd] < 12) {
        ++logged[frontEnd];
        printf("[Uma] ground light (%s) point %d at %.1f %.1f: %d world draws, %s (%.2f %.2f %.2f) at z %.2f (feet %.2f)\n",
               frontEnd ? "menu" : "world", int(&p - g_lightPoints), p.at.x, p.at.y, draws,
               best.z > -1e29f ? "hit" : "nothing under her", best.rgb[0], best.rgb[1], best.rgb[2], best.z, p.at.z);
    }
    if (best.z < -1e29f) return;  // keep the last colour (between pieces, bridges' undersides)
    if (!std::isfinite(best.rgb[0]) || !std::isfinite(best.rgb[1]) || !std::isfinite(best.rgb[2])) return;
    D3DXVECTOR3 target(2 * best.rgb[0], 2 * best.rgb[1], 2 * best.rgb[2]);
    // a strongly coloured or bright floor (shop lights on blue / yellow / green paint) gave 2x per channel: the
    // shader's clamp turned that white (Vasya 2026-11-13). Keep the hue, cap the strongest channel.
    const float top = std::max(target.x, std::max(target.y, target.z));
    if (top > 1.2f) target *= 1.2f / top;
    p.tint += (target - p.tint) * 0.25f;
}

// World: the ground is in the post-scenery flush's lists, sampled there every 3rd frame.
void SampleGroundLight() {
    static int frame = 0;
    if (!g_groundWanted || (frame++ % 3)) return;
    g_groundWanted = false;
    int draws = 0;
    for (auto& p : g_lightPoints) if (p.wanted) p.best = GroundHit{-1e30f, {0, 0, 0}};
    ScanLists(draws, kPostWorldFlushCall, false);
    for (auto& p : g_lightPoints) if (p.wanted) { UseGroundHit(p, draws, false); p.wanted = false; }
}

// Menus: the showroom floor (FELoader's backdrop, eViewPlatInterface::Render) was in neither the post-scenery nor
// the menu-car flush (0 draws, Vasya 2026-11-13), so every eDisplayFrame flush is scanned while she is drawn in a
// menu, merged, and used once per frame at the menu-car flush.
// Keyed to her being drawn as a menu car, not to the game flow: a race intro NIS is not "racing" yet, the menu-car
// flush never ran there to stop the scan, and every flush of every frame walked the world's triangles (NIS froze to
// a 2-frame slideshow, Vasya 2026-11-13). One frame in 3 is scanned, armed and resolved at the menu-car flush.
int g_feDraws = 0;
bool g_feGroundWanted = false;  // GroundLit drew her as a menu car last frame
bool g_feScanning = false;      // this frame's flushes are scanned
int g_feScans = 0;              // flushes scanned since armed: a frame has ~13, more = no resolve (left the menu)
void FeScan(uintptr_t site) {
    if (!g_feScanning) return;
    if (++g_feScans > 16) { g_feScanning = false; return; }
    ScanLists(g_feDraws, site, true);
}
void FeResolve() {  // at the menu-car flush, once per menu frame
    static int frame = 0;
    if (g_feScanning) {
        g_feScanning = false;
        for (auto& p : g_lightPoints) if (p.feWanted) { UseGroundHit(p, g_feDraws, true); p.feWanted = false; }
        g_feDraws = 0;
    }
    for (auto& p : g_lightPoints) if (p.feWanted) p.best = GroundHit{-1e30f, {0, 0, 0}};  // a new scan
    // menus only (session 33): a world frame never scans for the menu floor
    if (g_feGroundWanted && *(int*)0x008654A4 == 3 && !(frame++ % 3)) { g_feScanning = true; g_feScans = 0; }
    else { g_feDraws = 0; for (auto& p : g_lightPoints) p.feWanted = false; }
    g_feGroundWanted = false;
}

// the other flush calls of eDisplayFrame (IDA xrefs to 0x5CF420), chained like the three hooked by name
constexpr uintptr_t kOtherFlushCalls[] = {0x005CAD6C, 0x005CAD89, 0x005CAE12, 0x005CAE76, 0x005CAFF1,
                                          0x005CB18F, 0x005CB22F, 0x005CB30A, 0x005CBA1C};
constexpr int kOtherFlushes = int(sizeof kOtherFlushCalls / sizeof kOtherFlushCalls[0]);
uintptr_t g_otherFlushTarget[kOtherFlushes];
template <int I> void __cdecl Hook_OtherFlush() {
    FeScan(kOtherFlushCalls[I]);
    reinterpret_cast<void(__cdecl*)()>(g_otherFlushTarget[I])();
}
using FlushHookFn = void(__cdecl*)();
const FlushHookFn kOtherFlushHooks[kOtherFlushes] = {Hook_OtherFlush<0>, Hook_OtherFlush<1>, Hook_OtherFlush<2>,
                                                     Hook_OtherFlush<3>, Hook_OtherFlush<4>, Hook_OtherFlush<5>,
                                                     Hook_OtherFlush<6>, Hook_OtherFlush<7>, Hook_OtherFlush<8>};

// Session 32 (studio first, then everywhere: [Render] DrawBeforeWorld, default 1): her draw BEFORE this flush. Vasya: an Uma behind a parked car's window was
// drawn over the glass (the glass blends but writes no depth: drawn first, she covered it). Opaque order does not
// matter with the depth buffer; transparent glass must come after her. On while the studio is open.
bool g_drawBeforeWorld = false;
struct PendingShadow { D3DXMATRIX m; D3DXVECTOR3 feet[2]; bool haveFeet; bool fe; };  // fe: asked in a menu pass
std::vector<PendingShadow> g_pendingShadows;
bool g_queueShadows = false;
void FlushPendingShadows();  // below, with DrawShadow
void DrawMenuUmas();         // below, with the front end
void __cdecl Hook_PostWorldFlush() {
    // in the world the ground is in this flush's lists; menus (showroom, garage) flush theirs with the front-end
    // cars (Hook_FeFlush): here they were empty, 0 draws (mode 4 untinted in the showroom, Vasya 2026-11-13)
    SampleGroundLight();
    FeScan(kPostWorldFlushCall);
    const bool before = g_drawBeforeWorld;
    // the menus run this flush too, before the menu cars (drawn at once, glass included, by RenderFrontEndCars
    // 0x5CB36B): the menu Umas go here while the studio is open, their shadows after the menu cars' flush
    const bool menus = *(int*)0x008654A4 == 3;
    if (before && g_draw) {
        KeepVertexInput keep;
        g_queueShadows = true;
        if (menus) DrawMenuUmas(); else g_draw(false);
        g_queueShadows = false;
    }
    reinterpret_cast<void(__cdecl*)()>(g_flushTarget)();
    KeepVertexInput keep;
    if (!before && g_draw) g_draw(false);
    if (!menus) FlushPendingShadows();
}

// Also the front end's floor reflection: RenderFrontEndCars(view, 1) at 0x5CABAE is flushed by this same call.
void __cdecl Hook_ReflectFlush() {
    FeScan(kReflectFlushCall);
    reinterpret_cast<void(__cdecl*)()>(g_reflectTarget)();
    if (!g_draw) return;
    KeepVertexInput keep;
    uintptr_t cars[8];
    const int n = FrontEndSlotCars(cars, 8);
    if (!n) {  // menus with a stock car: still a menu pass (the studio's added Umas reflect there, session 32)
        const bool menus = *(int*)0x008654A4 == 3;  // TheGameFlowManager: front end
        g_feFrame = menus; g_feCar = 0;
        g_draw(true);
        g_feFrame = false;
        return;
    }
    g_feFrame = true;
    for (int i = 0; i < n; ++i) { g_feCar = cars[i]; g_draw(true); }
    g_feCar = 0;
    g_feFrame = false;
}

// thiscall (World*, float) as fastcall: ecx = world, edx unused, dt on the stack (callee pops it either way)
void HideSlotCars(uintptr_t world);  // below, with the car slots

// Debug (Scripts\NFSUma.showslots): TopologyCoordinate::SetSectionPosition 0x5E68D0 -> VisibleSectionCoordinate::
// FullUpdate 0x5DFEB0 (thiscall coord, bVector2*, VisibleSectionManager&, float; call 0x5E690C). A point in no
// section makes it scan every section polygon (sub_5DB770). Log the points and the rate.
uintptr_t g_lightLookup = 0;
uintptr_t g_lastWorld = 0;  // the World* of the last world step (+0x10 car count, +0x1C Car* array)
DWORD g_lastWorldTick = 0;   // when it stepped (a stale World after leaving the race is not read)
// the World of the last step only while it is still the game's current one (pCurrentWorld 0x890080): a second free-roam
// entry (normal with Ug2Online) made a new World, and the old one was read freed before the first step (crash 2026-11-16)
inline uintptr_t LiveWorld() { return g_lastWorld && g_lastWorld == *(uintptr_t*)0x00890080 ? g_lastWorld : 0; }
// AI engines (session 15): CARSFX_AIEngine (vtable 0x78AEE0, GetQ15Output at +56 = 0x78AF18, the same function as
// the player engine's) are silenced for Uma slot cars. Its sound state (+156, CSTATE) holds its Car* at an offset
// found at runtime: the first dword of the state equal to a car of the last world step (logged).
constexpr uintptr_t kAiEngineVtQ15 = 0x0078AEE0 + 56;
bool IsSlotType(int t);
// Any CARSFX (base field +156 = sound state): is it an Uma slot car's sound? Shared by the AI engine hook and, since
// session 19, the tyre / suspension / scrape sounds (Hook_UmaSfxQ15).
bool SfxOfUmaCar(void* self) {
    const uintptr_t state = *(uintptr_t*)((char*)self + 156);
    if (state && LiveWorld()) {
        const int n = std::min(*(int*)(LiveWorld() + 0x10), 128);
        const uintptr_t* cars = (const uintptr_t*)(LiveWorld() + 0x1C);
        auto carOf = [&](uintptr_t v) {
            for (int i = 0; i < n; ++i) if (cars[i] && cars[i] == v) return v;
            return uintptr_t(0);
        };
        // the Car* offset in the sound state, found once per sound class (vtable)
        static uintptr_t vts[8] = {};
        static int offs[8] = {};
        const uintptr_t vt = *(uintptr_t*)self;
        int k = 0;
        while (k < 8 && vts[k] && vts[k] != vt) ++k;
        if (k == 8) return false;
        uintptr_t car = 0;
        if (!vts[k]) {
            __try {
                for (int o = 0; o < 0x400 && !car; o += 4)
                    if ((car = carOf(*(const uintptr_t*)(state + o)))) {
                        vts[k] = vt;
                        offs[k] = o;
                        printf("[Uma] sound %08X: its Car* is at sound state +0x%X\n", unsigned(vt), o);
                    }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        } else {
            car = carOf(*(const uintptr_t*)(state + offs[k]));
        }
        const uintptr_t ti = car ? *(uintptr_t*)(car + 0x0C) : 0;
        if (ti && IsSlotType(*(int*)(ti + 0x840))) return true;
    }
    return false;
}
int __fastcall Hook_AiEngineQ15(void* self, void*, int channel) {
    if (SfxOfUmaCar(self)) return 0;
    return reinterpret_cast<int(__thiscall*)(void*, int)>(kGetQ15Output)(self, channel);
}
// Session 19 (Vasya): a running Uma makes no tyre or suspension noise. Each class's GetQ15Output slot (+56, the
// engine's same SFX_Base function) returns 0 for an Uma slot car's sound: CARSFX_Skids 0x78AE48 (tyre squeal),
// CARSFX_RoadNoise 0x78ACF8 (tyres rolling), CARSFX_BottomOut 0x78B4E8 (suspension), CARSFX_SparkChatter 0x78ACB0
// (scraping; its sparks are dropped too, Hook_Spark0). Vtables from the factories in the CARSFX table 0x7ED3C0.
constexpr uintptr_t kUmaSilentSfxVt[] = {0x0078AE48, 0x0078ACF8, 0x0078B4E8, 0x0078ACB0};
constexpr const char* kUmaSilentSfxName[] = {"skids", "road noise", "bottom out", "spark chatter"};
int __fastcall Hook_UmaSfxQ15(void* self, void*, int channel) {
    if (SfxOfUmaCar(self)) return 0;
    return reinterpret_cast<int(__thiscall*)(void*, int)>(kGetQ15Output)(self, channel);
}
void InstallUmaSilentSfx() {
    for (int i = 0; i < 4; ++i) {
        auto* slot = (uintptr_t*)(kUmaSilentSfxVt[i] + 56);
        if (*slot != kGetQ15Output) {
            printf("[Uma] %s sound slot holds %08X, not patched\n", kUmaSilentSfxName[i], unsigned(*slot));
            continue;
        }
        DWORD old; VirtualProtect(slot, 4, PAGE_READWRITE, &old);
        *slot = uintptr_t(&Hook_UmaSfxQ15);
        VirtualProtect(slot, 4, old, &old);
    }
    printf("[Uma] tyre / suspension / scrape sounds: silent for Uma slot cars\n");
}
bool g_showSlots = false;   // debug: Scripts\NFSUma.showslots = slot cars drawn (not hidden), lookups logged

// Debug: who writes a CarRenderInfo's box (+0x10 min, +0x20 max; empty = +-inf -> the shadow grid goes NaN).
// Car::InitRenderInfo calls the ctor at 0x63A5DE (thiscall cri, RideInfo*, Car*). After it: log the box, then
// hardware write watches on min.x / max.x (DR0 / DR1, set from a helper thread on the suspended game thread).
uintptr_t g_criCtor = 0;
volatile uintptr_t g_watchBox = 0;
volatile DWORD g_watchThread = 0;
LONG CALLBACK BoxWatchHandler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !g_watchBox) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD dr6 = e->ContextRecord->Dr6;
    if (!(dr6 & 3)) return EXCEPTION_CONTINUE_SEARCH;
    static int n = 0;
    if (n++ < 60) {
        const float* b = (const float*)g_watchBox;
        printf("[Uma] BOXW eip %08X dr6 %X box min %g %g %g max %g %g %g ret %08X\n", unsigned(e->ContextRecord->Eip),
               unsigned(dr6), b[0], b[1], b[2], b[4], b[5], b[6], *(const uint32_t*)e->ContextRecord->Esp);
    }
    e->ContextRecord->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}
DWORD WINAPI ArmBoxWatch(LPVOID) {
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, g_watchThread);
    if (!th) return 0;
    SuspendThread(th);
    CONTEXT c{}; c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    GetThreadContext(th, &c);
    c.Dr0 = g_watchBox; c.Dr1 = g_watchBox + 0x10;
    c.Dr7 = (c.Dr7 & ~0xFF000Fu) | 1 | 4 | (0x1u << 16) | (0x3u << 18) | (0x1u << 20) | (0x3u << 22);  // write, 4 bytes
    SetThreadContext(th, &c);
    ResumeThread(th);
    CloseHandle(th);
    return 0;
}
bool IsSlotType(int t);

// The fix (always on): CarRenderInfo's ctor starts its box (+0x10 min, +0x20 max, car space) at +-FLT_MAX and grows it
// from the part models loaded at that moment. A slot car has no models of its own (only the shared customized rims,
// when they happen to be streamed in already), so the box often stays empty; the shadow grid in Render (0x6222CD..)
// then spans inf - inf = NaN, and each of its 16 GetElevation calls per frame (0x622587) scans every visible-section
// polygon of the map (sub_5DB770): a huge fps drop near such a car. An empty box gets one of her size.
// CarRenderInfos of slot cars (recorded at construction; a later non-slot one at the same address takes it out).
std::set<const void*> g_slotRenderInfos;
bool IsStudioCri(const void* cri);  // a car the studio holds (its own or borrowed): no tyre smoke (below)

// Slot cars are drawn by NFSUma, never by the game: CarRenderInfo::Render 0x620AE0 (thiscall cri + 12 stack args:
// view, light rig, pos, matrices...) is skipped for them at its callers RenderCars (0x631881) and
// RenderCarReflections (0x63169E). That leaves out the base box, rims, spoilers and the shadow grid, while the car
// keeps its drawn flag (car+0x550) and so its minimap icon. Debug: Scripts\NFSUma.showslots draws them.
uintptr_t g_carRender = 0, g_carReflRender = 0, g_carFastRender = 0;  // RenderFast: AI / traffic cars (cardebug timing)
// the render info whose CarRenderInfo::Render is running now (not in reflections): the studio car outline keeps the
// parts queued meanwhile (session 34: by name they missed menu cars and two cars of one model)
const void* g_drawCri = nullptr;
template <uintptr_t* Target>
void __fastcall Hook_CarRender(void* cri, void*, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6, void* a7,
                               int a8, int a9, int a10, int a11, int a12) {
    if (!g_showSlots && g_slotRenderInfos.count(cri)) {
        if (Target == &g_carFastRender) {  // (session 39: was not skipped; see the cardebug note below)
            static int said = 0;
            if (said < 3) { ++said; const float* p = (const float*)a3; printf("[Uma] slot car %p via RenderFast skipped (at %.1f %.1f %.1f)\n", cri, p ? p[0] : 0.f, p ? p[1] : 0.f, p ? p[2] : 0.f); }
        }
        return;
    }
    {   // a car at NaN (session 39: a traffic-type car, source not found yet) is in no road section: its parts culling
        // measured it against every section polygon, ~185 ms a frame = the studio's 4 fps. Nothing to draw there.
        const float* p = (const float*)a3;
        if (p && !(std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]))) {
            static int said = 0;
            if (said < 3) { ++said; printf("[Uma] car render skipped: cri %p is at NaN (%s)\n", cri, Target == &g_carFastRender ? "RenderFast" : "Render"); }
            return;
        }
    }
    if (Target == &g_carRender) g_drawCri = cri;
    // debug (session 39, studio lag at one spot: RenderCars -> SetSectionPosition storm): Scripts\NFSUma.cardebug logs
    // every car whose render takes over 2 ms, with its render box (an empty / NaN box = the known lookup storm)
    static DWORD checked = 0; static bool dbg = false;
    if (GetTickCount() - checked > 1000) { checked = GetTickCount(); dbg = GetFileAttributesA("scripts\\NFSUma.cardebug") != INVALID_FILE_ATTRIBUTES; }
    LARGE_INTEGER t0 = {}, t1 = {}, fq = {};
    if (dbg) QueryPerformanceCounter(&t0);
    reinterpret_cast<void(__thiscall*)(void*, void*, void*, void*, void*, void*, void*, void*, int, int, int, int, int)>(
        *Target)(cri, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
    if (dbg) {
        QueryPerformanceCounter(&t1); QueryPerformanceFrequency(&fq);
        const double ms = double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(fq.QuadPart);
        static std::map<const void*, DWORD> said;
        if (ms > 2.0 && GetTickCount() - said[cri] > 1000) {
            said[cri] = GetTickCount();
            const float* b = (const float*)((const char*)cri + 0x10);
            const float* pos = (const float*)a3;  // the car position Render / RenderFast get
            printf("[Uma] cardebug: slow car %s %.1f ms cri %p at %.1f %.1f %.1f%s%s box %g %g %g .. %g %g %g\n",
                   Target == &g_carFastRender ? "RenderFast" : "Render", ms, cri, pos ? pos[0] : 0.f, pos ? pos[1] : 0.f,
                   pos ? pos[2] : 0.f, g_slotRenderInfos.count(cri) ? " (Uma slot car)" : "", IsStudioCri(cri) ? " (studio car)" : "",
                   b[0], b[1], b[2], b[4], b[5], b[6]);
        }
    }
    g_drawCri = nullptr;
}

// Car effects (tyre smoke, sparks...): Car::TriggerEffect 0x61FB00 calls CarRenderInfo::TriggerEffect 0x615CC0
// (thiscall cri, effect, intensity, int, int, bVector3*, int, bVector3*) at 0x61FB92. Slot cars spawn none: AI Umas
// left burnout smoke at the start (Vasya, session 15).
uintptr_t g_carEffect = 0;
void __fastcall Hook_CarEffect(void* cri, void*, int effect, float amount, int a3, int a4, void* a5, int a6, void* a7) {
    if (!g_showSlots && g_slotRenderInfos.count(cri)) return;
    if (IsStudioCri(cri)) return;  // session 34: posed cars spin their wheels standing still -> burnout smoke
    reinterpret_cast<void(__thiscall*)(void*, int, float, int, int, void*, int, void*)>(g_carEffect)(
        cri, effect, amount, a3, a4, a5, a6, a7);
}

// Menu cars (garage, car lots, quick race car select): RenderFrontEndCars 0x630DE0 calls the same Render at
// 0x631229. An Uma slot's menu car showed its BASE box around her (Vasya, session 15): skipped too; UmaNFS draws her
// there. The type comes from the render info itself (ctor 0x638190: +0 Car*, +4 RideInfo*, RideInfo +0 = car type):
// the menu node's ride changes before its render info does when switching cars, so the node is not asked (the box
// showed now and then while switching, Vasya).
uintptr_t g_feCarRender = 0;
// a menu car the studio holds (session 34): its pose, the side sign of its rows, its node and car type (below)
bool FeStudioPose(const void* cri, Game::StudioCarPose& p, float& sideSign, uintptr_t& node, int& type);
extern uintptr_t g_scFe;
void CarWheelMats(uintptr_t ti, const Game::StudioCarPose& c, float wheels[64], float brakes[64]);
float CtiGround(uintptr_t ti);
void __fastcall Hook_FeCarRender(void* cri, void*, void* a1, void* a2, void* a3, void* a4, void* a5, void* a6, void* a7,
                                 int a8, int a9, int a10, int a11, int a12) {
    {   // the studio's pose instead of the garage's, for this draw only (RenderFrontEndCars 0x630DE0: a3 position, a4 body
        // matrix, a5 / a6 the node's wheel / brake matrices (+0x960 / +0xA60), a7 the spun copy, a10 the floor reflection:
        // there the matrix's z column is negated and z = 2 CarElevationFE - z)
        Game::StudioCarPose p; float sg = 1; uintptr_t node = 0; int type = -1;
        if (FeStudioPose(cri, p, sg, node, type)) {
            const uintptr_t ti = *(uintptr_t*)0x008A1CCC + uintptr_t(type) * 0x890;
            const float* f = p.rot; const float* l = p.rot + 3; const float* u = p.rot + 6;
            const float g = CtiGround(ti);
            alignas(16) float pos[4] = {p.pos[0] + u[0] * g, p.pos[1] + u[1] * g, p.pos[2] + u[2] * g, 1};
            alignas(16) float body[16] = {f[0], f[1], f[2], 0, l[0] * sg, l[1] * sg, l[2] * sg, 0, u[0], u[1], u[2], 0, 0, 0, 0, 1};
            const float* gm = (const float*)a4;
            if (gm && (gm[12] != 0 || gm[13] != 0 || gm[14] != 0)) { body[12] = pos[0]; body[13] = pos[1]; body[14] = pos[2]; }
            // our own menu cars (not the garage's, whose node gives the garage pose): the node holds the pose too -
            // RenderFEFlares 0x61ACE0 draws lights and neon from node +0x910 / +0x920 (neon stayed at 0 0 0, Vasya)
            if (!a10 && node != g_scFe) { memcpy((void*)(node + 0x910), pos, 16); memcpy((void*)(node + 0x920), body, 64); }
            if (a10) {
                const float e2 = ((const float*)a3)[2] + ((const float*)(node + 0x910))[2];  // 2 CarElevationFE
                pos[2] = e2 - pos[2]; body[2] = -body[2]; body[6] = -body[6]; body[10] = -body[10];
                if (body[15] == 1 && body[14] != 0) body[14] = pos[2];
            }
            alignas(16) float wheels[64], brakes[64];
            CarWheelMats(ti, p, wheels, brakes);
            if (!a10) g_drawCri = cri;
            reinterpret_cast<void(__thiscall*)(void*, void*, void*, void*, void*, void*, void*, void*, int, int, int, int, int)>(
                g_feCarRender)(cri, a1, a2, pos, body, wheels, brakes, wheels, a8, a9, a10, a11, a12);
            g_drawCri = nullptr;
            return;
        }
    }
    const int* ride = cri ? *(const int* const*)((const char*)cri + 4) : nullptr;
    if (!g_showSlots && ride && IsSlotType(*ride)) {  // never the box in menus, even while she loads (Vasya)
        static bool told = false;
        if (!told) { told = true; printf("[Uma] menu car of type %d: its box is not drawn\n", *ride); }
        return;
    }
    if (!a10) g_drawCri = cri;
    reinterpret_cast<void(__thiscall*)(void*, void*, void*, void*, void*, void*, void*, void*, int, int, int, int, int)>(
        g_feCarRender)(cri, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
    g_drawCri = nullptr;
}

void* __fastcall Hook_CriCtor(void* cri, void*, void* ride, void* car) {
    void* r = reinterpret_cast<void*(__thiscall*)(void*, void*, void*)>(g_criCtor)(cri, ride, car);
    float* b = (float*)((char*)cri + 0x10);
    const uintptr_t ti = car ? *(uintptr_t*)((char*)car + 0x0C) : 0;
    const int type = ti ? *(int*)(ti + 0x840) : -1;
    if (IsSlotType(type)) g_slotRenderInfos.insert(cri);
    else g_slotRenderInfos.erase(cri);
    if (IsSlotType(type) && !(b[0] <= b[4] && b[1] <= b[5] && b[2] <= b[6])) {
        const float lo[3] = {-0.6f, -0.4f, 0.0f}, hi[3] = {0.6f, 0.4f, 1.6f};  // her footprint, car space (m)
        for (int i = 0; i < 3; ++i) { b[i] = lo[i]; b[4 + i] = hi[i]; }
        printf("[Uma] slot car %p (type %d): empty render box set to her size\n", car, type);
    }
    if (!g_showSlots) return r;
    {   // debug: is the slot's own texture known to the game (GetTextureInfo 0x4901D0, cdecl hash, 0, 0)?
        auto tex = [](const char* n) {
            uint32_t h = 0xFFFFFFFFu;
            for (; *n; ++n) h = h * 33 + uint8_t(*n);
            return reinterpret_cast<void*(__cdecl*)(uint32_t, int, int)>(0x004901D0)(h, 0, 0);
        };
        printf("[Uma] TEX UWEEK_MISC %p COROLLA_ENGINE %p COROLLA_BADGING %p DEFAULTTEXTURE %p\n", tex("UWEEK_MISC"),
               tex("COROLLA_ENGINE"), tex("COROLLA_BADGING"), tex("DEFAULTTEXTURE"));
    }
    printf("[Uma] BOX ctor cri %p car %p type %d: min %g %g %g max %g %g %g\n", cri, car, type, b[0], b[1], b[2], b[4],
           b[5], b[6]);
    static bool armed = false;
    if (!armed && type == 46) {  // the first AI Uma (test switch NFSUma.aiuma): watch its box from now on
        armed = true;
        static bool veh = (AddVectoredExceptionHandler(1, BoxWatchHandler), true);
        (void)veh;
        g_watchBox = uintptr_t(b);
        g_watchThread = GetCurrentThreadId();
        if (HANDLE t = CreateThread(nullptr, 0, ArmBoxWatch, nullptr, 0, nullptr)) { WaitForSingleObject(t, 2000); CloseHandle(t); }
        printf("[Uma] BOX watching %p\n", b);
    }
    return r;
}

// Debug: the shadow grid's ground lookups in CarRenderInfo::Render (call 0x622587, GetElevation 0x5E7E70: thiscall
// coord, bVector3* pos, TerrainType*, bVector3* normal, bool*). The 16 points sit at Render's esp+0xDE0 + 16*k, k in
// call order: on k == 0 Render's esp = pos - 0xDE0, dump the grid's inputs from its frame.
uintptr_t g_gridElev = 0;
float __fastcall Hook_GridElevation(void* coord, void*, float* pos, void* terrain, float* normal, bool* ok) {
    static int k = 0;
    static DWORD last = 0;
    const bool nan = pos[0] != pos[0];
    if (k == 0 && nan && GetTickCount() - last > 1000) {
        last = GetTickCount();
        const char* f = (const char*)pos - 0xDE0;
        auto F = [&](int o) { return *(const float*)(f + o); };
        auto U = [&](int o) { return *(const uint32_t*)(f + o); };
        printf("[Uma] GRID nan: x0 %g y0 %g x1 %g y1 %g dx %g dy %g scale %g | e4 %08X ec %08X e0 %08X | 0x16c %g 0x170 %g 0x200 %g 0x204 %g\n",
               F(0x160), F(0x164), F(0x1F0), F(0x1F4), F(0x5C), F(0x190), F(0xE0), U(0xE4), U(0xEC), U(0xE0), F(0x16C),
               F(0x170), F(0x200), F(0x204));
        // whose box: the cars, their CarRenderInfo (car+0x554) and type info, against the min pointer
        const uintptr_t box = *(const uint32_t*)(f + 0xEC);
        for (int i = 0; i < 16; ++i) {
            uintptr_t world = LiveWorld(); if (!world) break;
            if (i >= *(int*)(world + 0x10)) break;
            uintptr_t car = ((uintptr_t*)(world + 0x1C))[i];
            uintptr_t cri = *(uintptr_t*)(car + 0x554), ti = *(uintptr_t*)(car + kCarTypeInfo);
            printf("[Uma] GRID car %d %08X cri %08X (box %+lld) ti %08X (box %+lld) type %d\n", i, unsigned(car),
                   unsigned(cri), (long long)box - (long long)cri, unsigned(ti), (long long)box - (long long)ti,
                   ti ? *(int*)(ti + 0x840) : -1);
        }
    }
    k = (k + 1) & 15;
    return reinterpret_cast<float(__thiscall*)(void*, float*, void*, float*, bool*)>(g_gridElev)(coord, pos, terrain, normal, ok);
}
char __fastcall Hook_LightLookup(void* coord, void*, float* pos, void* mgr, float r) {
    static DWORD last = 0;
    static int calls = 0;
    ++calls;
    char res = reinterpret_cast<char(__thiscall*)(void*, float*, void*, float)>(g_lightLookup)(coord, pos, mgr, r);
    const void* section = *(void**)((char*)coord + 8);
    if (GetTickCount() - last > 250) {
        last = GetTickCount();
        // SetSectionPosition's frame above our return address: our 3 args, its pushed edi / esi, its return address
        const uintptr_t from = *(const uintptr_t*)((const char*)_AddressOfReturnAddress() + 4 + 12 + 8);
        printf("[Uma] SECTION pos %.1f %.1f r %.1f coord %p section %p from %08X (calls %d) stack", pos[0], pos[1], r,
               coord, section, unsigned(from), calls);
        const uintptr_t* s = (const uintptr_t*)_AddressOfReturnAddress();
        for (int i = 0, n = 0; i < 400 && n < 10; ++i)
            if (s[i] > 0x401005 && s[i] < 0x790000 && *(const uint8_t*)(s[i] - 5) == 0xE8) { printf(" %08X", unsigned(s[i])); ++n; }
        printf("\n");
    }
    return res;
}

DWORD g_worldMs = 0;  // world milliseconds (replays: the same steps give the same times, unlike GetTickCount)
bool g_worldFrozen = false;  // studio: the world paused the game's way (SetWorldFrozen)
// Render with the world running (as NFSMWBlenderRenderer's frame freeze, its GameProfile UG2 / re/ug2/NOTES.md):
// MainLoop's time step 0x57EAD0 (E8 at 0x5812ED, cdecl int (float realDt)) sets this loop's ticks 0x865140 (1/1800 s)
// and RealTimeElapsed 0x865198; we hand out only the queued render time (at most 1/60 s a loop, as normal play) and
// skip World::DoTimestep while none is left (the game's own pause skips it too).
bool g_renderStep = false, g_renderHold = false;
int g_renderTicks = 0; double g_renderTickRest = 0;
uintptr_t g_timeStepTarget = 0;
int __cdecl Hook_TimeStep(float realDt) {
    const int r = reinterpret_cast<int(__cdecl*)(float)>(g_timeStepTarget)(realDt);
    g_renderHold = false;
    if (g_renderStep) {
        const int n = std::min(g_renderTicks, 1800 / 60);
        g_renderTicks -= n;
        *(int*)0x00865140 = n;
        *(float*)0x00865198 = float(n) / 1800.0f;
        g_renderHold = n == 0;
    }
    return r;
}

void ApplyStudioCar();
void ServiceSpawnedCars();
void ClearStudioCarParts();
void __fastcall Hook_WorldStep(void* world, void*, float dt) {
    if (g_renderHold) { ApplyStudioCar(); ServiceSpawnedCars(); return; }  // render: no queued time this loop
    g_worldMs += DWORD(dt * 1000.0f + 0.5f);
    if (g_simTick) g_simTick(dt);
    reinterpret_cast<void(__thiscall*)(void*, float)>(g_stepTarget)(world, dt);
    ApplyStudioCar();  // after the game's step: the studio car's pose is what is drawn
    ServiceSpawnedCars();  // studio cars by model: loading
    g_lastWorld = uintptr_t(world);
    g_lastWorldTick = GetTickCount();
    HideSlotCars(uintptr_t(world));
    static DWORD lastTex = 0;
    if (g_showSlots && GetTickCount() - lastTex > 3000) {  // debug: the slot's car texture during the race
        lastTex = GetTickCount();
        auto tex = [](const char* n) {
            uint32_t h = 0xFFFFFFFFu;
            for (; *n; ++n) h = h * 33 + uint8_t(*n);
            return reinterpret_cast<void*(__cdecl*)(uint32_t, int, int)>(0x004901D0)(h, 0, 0);
        };
        printf("[Uma] TEXRACE UWEEK_MISC %p DEFAULTTEXTURE %p\n", tex("UWEEK_MISC"), tex("DEFAULTTEXTURE"));
    }
}

// Redirect an E8 call, chaining to its current target. Returns that target, 0 if the site is not an E8.
uintptr_t HookCall(uintptr_t site, void* hook, const char* what, uintptr_t stock = kRenderFlush) {
    auto* call = (uint8_t*)site;
    if (call[0] != 0xE8) { printf("[Uma] UG2 %s call %08X is not E8, not hooked\n", what, (unsigned)site); return 0; }
    uintptr_t target = site + 5 + *(int32_t*)(call + 1);
    DWORD old; VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old);
    *(int32_t*)(call + 1) = int32_t(uintptr_t(hook) - (site + 5));
    VirtualProtect(call, 5, old, &old);
    printf("[Uma] UG2 %s hook at %08X, chained to %08X%s\n", what, (unsigned)site, (unsigned)target,
           target == stock ? "" : " (another mod hooked it first)");
    return target;
}

// The frame (sub_5D2850, OverGround UG2-FINAL-FRAME-PIPELINE.md + IDA 2026-11-12): BeginScene, sub_5CBF40(1) (FE
// background), eDisplayFrame 0x5CAAD0 (world, post, DOF, into the back buffer), sub_5BC180 (no drawing), E8 at
// 0x5D2B60 -> sub_5CBF40(0) = HUD / menus (letterbox + cFEng render, Z off), EndScene, Present. Overlays (subtitles)
// are drawn right after that call: over everything, HUD included.
constexpr uintptr_t kHudCall = 0x005D2B60, kHud = 0x005CBF40;
uintptr_t g_hudTarget = 0;
void (*g_overlay)() = nullptr;

bool g_hudHidden = false;  // studio: no HUD / menus in the frame (clean screenshots)
void __cdecl Hook_Hud(int background) {
    reinterpret_cast<void(__cdecl*)(int)>(g_hudTarget)(background);
    if (g_overlay) g_overlay();
    ClearStudioCarParts();  // the studio car's parts: recorded again next frame
    ++g_lightFrame;  // once per frame, menus included (LightPoint)
}

uintptr_t PlayerCar() {
    if (*(int*)kNumPlayers <= 0) return 0;
    uintptr_t p = *(uintptr_t*)kPlayersByIndex;
    return p ? *(uintptr_t*)(p + kPlayerCar) : 0;
}

// Origin height above the ground: wheel radius - wheel z, averaged (BBFM CarGroundOffset).
float CarGroundOffset(uintptr_t car) {
    uintptr_t ti = *(uintptr_t*)(car + kCarTypeInfo);
    if (!ti) return 0;
    // + live suspension travel (car+0x380 float[4], + = wheel up, BBFM GameProfile): a loaded car sits lower than
    // its rest wheel heights, which left her floating (Vasya 2026-11-09)
    const float* susp = (const float*)(car + kCarSuspension);
    float g = 0;
    for (int w = 0; w < 4; ++w) {
        const float* e = (const float*)(ti + kTiWheels + kTiWheelStride * w);
        float s = susp[w];
        if (!(s > -1.0f && s < 1.0f)) s = 0;  // garbage guard
        g += e[4] - e[2] - s;
    }
    return g * 0.25f;
}

}  // namespace

void __cdecl Hook_FeFlush();  // front end, below
extern uintptr_t g_feFlushTarget;
constexpr uintptr_t kFeFlushCall = 0x005CB3F8;

// 4GB (Large Address Aware) bug, session 16 (re/ug2/NOTES.md "UnloadMemoryFile"): UnloadMemoryFile 0x440540 finds a
// block's override pool with SIGNED compares (cmp edi, ecx / jl 0x44055E; cmp edi, esi / jl 0x440567). The track
// streaming pool (TrackStreamer::InitMemoryPool, ~117 MB) can be handed memory across 0x80000000 (all three crash dumps:
// 0x7FFFE080..0x8752E080); a block above the line then looks outside it, its header is read as the main heap's and the
// game stops on its int 3 at 0x4405A9 (crash when a race unloads track sections). jl -> jb makes both unsigned.
static void FixPoolRangeCompares() {
    const uintptr_t at[2] = {0x0044055E, 0x00440567};
    const uint8_t want[2][2] = {{0x7C, 0x09}, {0x7C, 0x44}};
    for (int i = 0; i < 2; ++i) {
        uint8_t* p = (uint8_t*)at[i];
        if (p[0] == 0x72 && p[1] == want[i][1]) continue;  // already unsigned (another mod)
        if (p[0] != want[i][0] || p[1] != want[i][1]) {
            printf("[Uma] pool range fix: %08X has unknown bytes %02X %02X, left alone\n", unsigned(at[i]), p[0], p[1]);
            return;
        }
    }
    for (uintptr_t a : at) {
        DWORD old; VirtualProtect((void*)a, 1, PAGE_EXECUTE_READWRITE, &old);
        *(uint8_t*)a = 0x72;  // jb
        VirtualProtect((void*)a, 1, old, &old);
    }
    printf("[Uma] pool range fix: UnloadMemoryFile compares unsigned (4GB)\n");
}

// First person (Vasya 2026-11-19): CubicCameraMover::Update 0x453570 builds the view (eCreateLookAtMatrix 0x5BA9A0,
// cdecl out, eye, target, up) and ends with Camera::SetCameraMatrix 0x447280 (thiscall camera, bMatrix4* view, float
// dt) called at 0x453BF3 with esi = the mover (+0x2C target car, +0x4C view index). Car::GetPov 0x5ECCA0 (thiscall
// car, index; retn 4) -> view record, first short = view type (3 = in car: near clip NearClipInCar). For the player's
// car in the chosen view type the view is rebuilt from her eyes before it is set.
constexpr uintptr_t kCamSetCall = 0x00453BF3, kCamSet = 0x00447280, kGetPov = 0x005ECCA0, kLookAt = 0x005BA9A0;
uintptr_t g_camSetTarget;
int g_fpType = -1, g_fpLogged = -99999;
bool g_fpHave = false, g_fpActive = false, g_fpBack = false;
float g_fpEye[4], g_fpAt[4];  // from her car's position
unsigned g_fpFrame = 0, g_fpActiveFrame = 0;  // eyes set / first person last used  // eFrameCounter when they were set
bool g_studioCam = false;
float g_studioEye[4], g_studioAt[4];
float g_studioUp[3] = {0, 0, 1}, g_studioFov = 0, g_studioNear = 0;  // + near clip (m, 0 = the game's)
float g_gameNear = -1;  // the game's near clip (Camera +188) while ours is set, put back after  // studio camera roll (up) and field of view (0 = the game's)
void __stdcall FirstPersonCam(uint8_t* mover, float* view) {
    g_fpBack = false;
    bool act = false;
    const uintptr_t car = *(const uintptr_t*)(mover + 0x2C);
    if (g_studioCam && car && car == PlayerCar()) {  // studio free camera: the player's view is ours
        float up[4] = {0, 0, 1, 0};
        reinterpret_cast<void(__cdecl*)(float*, float*, float*, float*)>(kLookAt)(view, g_studioEye, g_studioAt, up);
        g_fpActive = false;
        return;
    }
    if (car && car == PlayerCar()) {
        const int idx = *(const int*)(mover + 0x4C);
        const int16_t* pov = reinterpret_cast<const int16_t*(__thiscall*)(uintptr_t, int)>(kGetPov)(car, idx);
        const int type = pov ? *pov : -1;
        // eyes set this frame or the last (her car, drawn as her): else a normal car keeps the game's view
        act = type == g_fpType && g_fpHave && *(const unsigned*)0x00870818 - g_fpFrame <= 2;
        if (idx * 1000 + type != g_fpLogged) {
            g_fpLogged = idx * 1000 + type;
            printf("[Uma] camera view %d, type %d%s\n", idx, type, type == g_fpType ? " (first person)" : "");
        }
        if (act) {
            // her eyes come from the last drawn pose (a frame behind: at speed the camera fell behind her head):
            // kept as offsets from her car, put on where the car is now (Car +0x60 position)
            const float* pos = (const float*)(car + 0x60);
            float eye[4] = {pos[0] + g_fpEye[0], pos[1] + g_fpEye[1], pos[2] + g_fpEye[2], 0};
            float at[4] = {pos[0] + g_fpAt[0], pos[1] + g_fpAt[1], pos[2] + g_fpAt[2], 0};
            // look back as the mover does (its sign -1: +0x30 zero and byte +0x51 set): turn the view around, same tilt
            g_fpBack = !*(const int*)(mover + 0x30) && mover[0x51];
            if (g_fpBack)
                for (int i = 0; i < 2; ++i) at[i] = 2 * eye[i] - at[i];
            float up[4] = {0, 0, 1, 0};
            reinterpret_cast<void(__cdecl*)(float*, float*, float*, float*)>(kLookAt)(view, eye, at, up);
        }
    }
    g_fpActive = act;
    if (act) g_fpActiveFrame = *(const unsigned*)0x00870818;
}
// Camera::SetCameraMatrix(camera, matrix, dt) works out the camera's velocity from dt. The chase mover passes
// WorldTimeElapsed: 0 while the studio has the world paused, so our moving camera got a velocity of x / 0 and the
// frame smeared copies of everything (Vasya 2026-11-21). DebugWorldCameraMover::Update 0x44D420 passes
// RealTimeElapsed 0x865198: so do we for the studio camera.
__declspec(naked) void Hook_CamSet() {
    __asm {
        pushad
        push dword ptr [esp + 36]
        push esi
        call FirstPersonCam
        popad
        cmp byte ptr [g_studioCam], 0
        je keep
        mov eax, dword ptr ds:[0x00865198]
        mov dword ptr [esp + 8], eax
    keep:
        jmp dword ptr [g_camSetTarget]
    }
}

// Alt+Tab crash (Vasya session 39, CrashDumps 2026-12-07 18:01): on a device reset the game frees its render surfaces
// in sub_5BA610; every one is null-checked except dword_87097C (0x5BA6C2: mov eax,[87097C]; mov edx,[eax]; push eax;
// call [edx+8]) - null there after the game sat in the background, read at 0x5BA6C7. The 11 bytes jump here instead:
// the same Release when it is set, then back to 0x5BA6CD (the next instruction; it stores 0 into 87097C anyway).
__declspec(naked) void Hook_SafeRelease87097C() {
    __asm {
        mov eax, dword ptr ds:[0x0087097C]
        test eax, eax
        jz skip
        mov edx, dword ptr [eax]
        push eax
        call dword ptr [edx + 8]
    skip:
        push 0x005BA6CD
        ret
    }
}
void InstallResetCrashGuard() {
    uint8_t* at = (uint8_t*)0x005BA6C2;
    static const uint8_t expect[11] = {0xA1, 0x7C, 0x09, 0x87, 0x00, 0x8B, 0x10, 0x50, 0xFF, 0x52, 0x08};
    if (memcmp(at, expect, sizeof expect) != 0) { printf("[Uma] device reset guard: unexpected bytes at 005BA6C2, not patched\n"); return; }
    DWORD old;
    if (!VirtualProtect(at, 11, PAGE_EXECUTE_READWRITE, &old)) return;
    at[0] = 0xE9;
    *(int32_t*)(at + 1) = int32_t(uintptr_t(&Hook_SafeRelease87097C) - (uintptr_t(at) + 5));
    for (int i = 5; i < 11; ++i) at[i] = 0x90;
    VirtualProtect(at, 11, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 11);
    printf("[Uma] device reset guard: render surface 87097C released only when set (Alt+Tab crash 005BA6C7)\n");
}

void Hook_TexHeadlight();  // headlight patch, with OtherUmas
void InstallDynLightHook();
void InstallFlaresHook();
extern uintptr_t g_texHeadlightTarget;
bool Underground2::Install(void (*drawCallback)(bool)) {
    g_draw = drawCallback;
    FixPoolRangeCompares();
    InstallResetCrashGuard();
    g_flushTarget = HookCall(kPostWorldFlushCall, (void*)&Hook_PostWorldFlush, "draw");
    g_texHeadlightTarget = HookCall(0x00615616, (void*)&Hook_TexHeadlight, "headlight patch", 0x0060D5D0);
    InstallDynLightHook();
    InstallFlaresHook();
    g_reflectTarget = HookCall(kReflectFlushCall, (void*)&Hook_ReflectFlush, "reflection");
    g_feFlushTarget = HookCall(kFeFlushCall, (void*)&Hook_FeFlush, "front-end draw");
    for (int i = 0; i < kOtherFlushes; ++i)  // mode 4 in menus only: a miss costs nothing else
        g_otherFlushTarget[i] = HookCall(kOtherFlushCalls[i], (void*)kOtherFlushHooks[i], "menu floor flush");
    return g_flushTarget != 0;
}

IDirect3DDevice9* Underground2::Device() { return *(IDirect3DDevice9**)kD3DDevice; }

// Road height under (x, y): TopologyCoordinate::GetElevation 0x5E7E70 on a scratch TopologyCoordinate (ctor 0x5E0B40,
// dtor 0x5E0BF0, 0x31C bytes), as CBasicCharacterAnimEntity::RenderEffects does for its shadow corners.
constexpr uintptr_t kTopoCtor = 0x005E0B40, kTopoDtor = 0x005E0BF0, kTopoGetElevation = 0x005E7E70;
bool GroundHeight(float x, float y, float zAbove, float& out) {
    // built and destroyed per call, as the game does: one kept for the session (static, in our data) still pointed into
    // the previous track's freed section data when a track section loaded, and the loader read it (crash 0x5E69AA,
    // ecx = NFSUma.asi data, third free-roam entry 2026-11-16; also the unexplained crash of 2026-11-15)
    alignas(16) uint8_t topo[0x400];
    reinterpret_cast<void(__thiscall*)(void*)>(kTopoCtor)(topo);
    const float at[4] = {x, y, zAbove, 0};
    float h = reinterpret_cast<float(__thiscall*)(void*, const float*, void*, float*, bool*)>(kTopoGetElevation)(
        topo, at, nullptr, nullptr, nullptr);
    reinterpret_cast<void(__thiscall*)(void*)>(kTopoDtor)(topo);
    if (!(h > zAbove - 20.0f && h < zAbove + 2.0f)) return false;  // no road found / garbage
    out = h;
    return true;
}

// --- Front end (Phase 3): the menu car ---------------------------------------------------------------------------
// RenderFrontEndCars 0x630DE0 (eDisplayFrame 0x5CB36B, skipped when TheGameFlowManager 0x8654A4 == 6 = racing) walks
// FrontEndRenderingCarList 0x8A30F0 (bList: node +0 next, the head is the end). FrontEndRenderingCar: +0x08
// CarRenderInfo* and +0xB64 must be set to draw, +0x10 RideInfo copy (+0 car type), +0x910 position, +0x920 body
// bMatrix4 (rows forward / side / up like the Car's; 0x8A44F8 only spins the 4 wheel matrices). The flush right after
// the front-end cars, 0x5CB3F8 (E8 -> 0x5CF420), runs with the main view still bound: we draw there in menus.
constexpr uintptr_t kGameFlowManager = 0x008654A4, kFeCarList = 0x008A30F0;  // kFeFlushCall above Install
constexpr int kFlowRacing = 6, kFeRender = 0x08, kFeReady = 0xB64, kFeRide = 0x10, kFePos = 0x910, kFeMatrix = 0x920;
constexpr uintptr_t kCarTypeInfoArray = 0x008A1CCC;
uintptr_t g_feFlushTarget;
namespace { bool IsSlotType(int t); }  // car slots, below
bool g_feFrame;  // inside the front-end draw: CharacterToWorld places her at the menu car

// The first drawn front-end car whose type is an Uma slot, 0 if none.
// Every Uma slot car shown in the menus (the car select turntable shows two while it turns), first = front of the list.
int FrontEndSlotCars(uintptr_t* out, int max) {
    if (*(int*)kGameFlowManager == kFlowRacing) return 0;
    int k = 0;
    for (uintptr_t n = *(uintptr_t*)kFeCarList; n && n != kFeCarList && k < max; n = *(uintptr_t*)n) {
        if (!*(uintptr_t*)(n + kFeRender) || !*(uint32_t*)(n + kFeReady)) continue;
        if (IsSlotType(*(int*)(n + kFeRide))) out[k++] = n;
    }
    return k;
}

uintptr_t g_feCar;  // the menu car being drawn (set around each draw call), 0 = the first one

uintptr_t FrontEndSlotCar() {
    if (g_feCar) return g_feCar;
    uintptr_t n;
    return FrontEndSlotCars(&n, 1) ? n : 0;
}

// Front-end textures of the mod (manufacturer logo ...): one plain texture pack, NFSUmaData\UmaUG2_FE.BIN
// (tools/extractor/make_fe_textures.py). LoadResourceFile 0x57CFB0 at boot reported it loaded but the logo never
// showed (Vasya 2026-11-10); as Ug2Online's server icons (browser.cpp LoadIconPack, confirmed there): the file read
// into memory that is kept, LoadChunks 0x577AB0 (buf, size) on the game thread from the menu, checked with
// GetTextureInfo 0x4901D0 (hash, 0, 0).
constexpr uintptr_t kLoadChunks = 0x00577AB0, kFeGetTextureInfo = 0x004901D0;
std::string g_feTexturesPath;  // set by InstallCarSlots

void LoadFeTextures() {
    static bool done;
    if (done || g_feTexturesPath.empty()) return;
    done = true;
    FILE* f = nullptr;
    if (fopen_s(&f, g_feTexturesPath.c_str(), "rb") || !f) { printf("[Uma] %s missing, no logo\n", g_feTexturesPath.c_str()); return; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    void* buf = VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);  // kept: the pack points into it
    bool ok = buf && fread(buf, 1, n, f) == size_t(n) && *(uint32_t*)buf == 0xB3300000;
    fclose(f);
    if (!ok) { printf("[Uma] %s is not a texture pack\n", g_feTexturesPath.c_str()); return; }
    reinterpret_cast<char(__cdecl*)(void*, int)>(kLoadChunks)(buf, int(n));
    uint32_t h = 0xFFFFFFFF;
    for (const char* s = "CARSELECT_MANUFACTURER_UMA"; *s; ++s) h = h * 33 + uint8_t(*s);
    uintptr_t ti = reinterpret_cast<uintptr_t(__cdecl*)(uint32_t, int, int)>(kFeGetTextureInfo)(h, 0, 0);
    printf("[Uma] front-end textures loaded (%ld bytes), CARSELECT_MANUFACTURER_UMA %s\n", n, ti ? "found" : "MISSING");
}

// The menu Umas (and the studio's added ones), at their menu cars
namespace {  // (declared in the namespace above Hook_PostWorldFlush)
void DrawMenuUmas() {
    uintptr_t cars[8];
    const int n = g_draw ? FrontEndSlotCars(cars, 8) : 0;
    if (!g_draw) return;
    KeepVertexInput keep;
    g_feFrame = true;
    if (!n) { g_feCar = 0; g_draw(false); }
    for (int i = 0; i < n; ++i) { g_feCar = cars[i]; g_draw(false); }
    g_feCar = 0;
    g_feFrame = false;
}
}  // namespace
void __cdecl Hook_FeFlush() {
    if (*(int*)kGameFlowManager == 3) ServiceSpawnedCars();  // studio cars in the menus (session 34)
    LoadFeTextures();
    FeScan(kFeFlushCall);
    FeResolve();
    reinterpret_cast<void(__cdecl*)()>(g_feFlushTarget)();
    // studio in the menus: drawn already at the world flush, before the menu cars and their glass (session 32)
    if (g_drawBeforeWorld && *(int*)kGameFlowManager == 3) { FlushPendingShadows(); return; }
    uintptr_t cars[8];
    const int n = g_draw ? FrontEndSlotCars(cars, 8) : 0;
    KeepVertexInput keep;
    if (n && *(int*)kGameFlowManager != 3) {
        // the world with menu cars still listed (session 33: Pootis Engage loaded in the world after the menus, 2 frames
        // in 1.7 s for good, NIS heartbeat). Drawn as menu cars she armed the menu floor scan, which then walked the
        // world's triangles on every flush (the 2026-11-13 NIS slideshow). Menus only.
        static bool logged = false;
        if (!logged) { logged = true; printf("[Uma] menu cars listed in the world (%d): not drawn as menu Umas\n", n); }
        return;
    }
    if (!n) {  // no Uma on the menu car: still called (the studio's added Umas are drawn there; she is not)
        // menus only: this flush also runs in the world (after RenderCars 0x5CB32A), where it drew the added Umas a
        // second time over the cars' glass (free-roam z-fighting, Uma seen through windows; Vasya session 32)
        if (g_draw && *(int*)kGameFlowManager == 3) { g_feFrame = true; g_feCar = 0; g_draw(false); g_feFrame = false; }
        return;
    }
    g_feFrame = true;
    for (int i = 0; i < n; ++i) { g_feCar = cars[i]; g_draw(false); }  // car select turntable: two at once
    g_feCar = 0;
    g_feFrame = false;
}

bool FrontEndCharacterToWorld(D3DXMATRIX& out) {
    uintptr_t n = FrontEndSlotCar();
    if (!n) return false;
    const float* m = (const float*)(n + kFeMatrix);
    const float* p = (const float*)(n + kFePos);
    const float *f = m, *u = m + 8;
    float l[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]};
    // feet: origin height over the floor from the type's rest wheels (no suspension in menus)
    const uint8_t* ti = *(const uint8_t**)kCarTypeInfoArray + *(int*)(n + kFeRide) * 0x890;  // CarTypeInfo size
    float g = 0;
    for (int w = 0; w < 4; ++w) {
        const float* e = (const float*)(ti + kTiWheels + kTiWheelStride * w);
        g += e[4] - e[2];
    }
    g *= 0.25f;
    static int logged;
    if (logged++ < 3)
        printf("[Uma] front-end car %08X type %d pos %.2f %.2f %.2f fwd %.2f %.2f %.2f up %.2f %.2f %.2f ground %.2f\n",
               unsigned(n), *(int*)(n + kFeRide), p[0], p[1], p[2], f[0], f[1], f[2], u[0], u[1], u[2], g);
    out = D3DXMATRIX(l[0], l[1], l[2], 0,
                     u[0], u[1], u[2], 0,
                     f[0], f[1], f[2], 0,
                     p[0] - u[0] * g, p[1] - u[1] * g, p[2] - u[2] * g + g_footOffset, 1);
    return true;
}

bool Underground2::FrontEnd() { return g_feFrame; }
bool Underground2::MenuUmaPlace(D3DXMATRIX& out) { return *(int*)kGameFlowManager == 3 && FrontEndCharacterToWorld(out); }
// the menu floor: any shown menu car's height (the turntables share it), less its rest ground offset is not needed
// for a spawn spot (the snap finds no road in the menus)
bool Underground2::MenuFloor(float& z) { return false; }  // (menus: GroundAt knows the floor now, session 32)
// TheGameFlowManager 3 = front end (SummonChyron 0x4AC950 picks Chyron_FE by it), 6 = racing
bool Underground2::InMenus() { return *(int*)kGameFlowManager == 3; }
bool Underground2::FrontEndFirstCar() {
    uintptr_t n;
    return !g_feCar || (FrontEndSlotCars(&n, 1) && n == g_feCar);
}

namespace { extern int g_slotTypeCount; }
bool Underground2::PlayerIsCarSlot() {
    if (g_slotTypeCount <= 0) return true;  // no slots: she replaces every car (Phase 2b setup)
    uintptr_t car = PlayerCar();
    uintptr_t ti = car ? *(uintptr_t*)(car + kCarTypeInfo) : 0;
    return ti && IsSlotType(*(int*)(ti + 0x840));  // CarTypeInfo +0x840 = its own index
}

bool Underground2::CharacterToWorld(D3DXMATRIX& out) {
    // only inside her menu draw: the menus also run the world flush, and placing her at the menu car there too drew her
    // twice with the world's light (z-fighting, Vasya session 32)
    if (g_feFrame) return FrontEndCharacterToWorld(out);
    if (*(int*)kGameFlowManager == 3) return false;
    uintptr_t car = PlayerCar();
    if (!car) return false;
    const float* p = (const float*)(car + kCarPos);
    const float* f = (const float*)(car + kCarFwd);
    const float* u = (const float*)(car + kCarUp);
    // model x = left, y = up, z = forward; world is right-handed Z-up, so left = up x forward
    float l[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]};
    // Feet on the road the game reports under her (Vasya 2026-11-09: wheel heights + suspension still left her
    // floating, the body's clearance over the floor is per car). Wheel-based offset only to tell airborne (jumps).
    // Not a hard switch to the road height (snapped her down when leaving a ramp, Vasya 2026-11-09): learn this
    // car's clearance (body height over the road) while it is grounded and not moving vertically, and always place
    // her at car height - clearance: on the road that is the road, in the air she follows the car smoothly.
    float g = CarGroundOffset(car);
    float x = p[0] - u[0] * g, y = p[1] - u[1] * g;
    // The wheel guess is ~0.02 m against a real ~0.26 m, and during a NIS the road lookup fails: she floated 25 cm
    // until the first learning and then dropped (log 2026-11-13). Every Uma slot is the COROLLA template, measured
    // 0.245..0.270 (suspension load): she starts at that from the first frame, learning then only follows the
    // suspension (Vasya: the first impression must have no jump). Kept per car type across races / NIS.
    constexpr float kUmaClearance = 0.265f;
    static std::map<int, float> learned;
    static float clearance = -1;
    static uintptr_t clearanceCar = 0;
    const int carType = *(int*)(*(uintptr_t*)(car + kCarTypeInfo) + 0x840);
    if (car != clearanceCar) {  // car swap / new race
        clearanceCar = car;
        auto it = learned.find(carType);
        clearance = it != learned.end() ? it->second : IsSlotType(carType) ? kUmaClearance : -1;
    }
    float ground;
    const float vz = ((const float*)(car + kCarVel))[2];
    // Until a clearance is learned (NIS: the game moves the car, its velocity isn't the physics'; car swap), her
    // feet go on the road measured this frame instead of the wheel guess: the guess differed from the learned value
    // and she snapped when it arrived (Vasya 2026-11-13). Only if no road is found does the wheel guess remain.
    float now = -1;
    if (GroundHeight(p[0], p[1], p[2], ground)) {
        float c = p[2] - ground;
        if (c > 0 && c < g + 0.5f) {
            now = c;
            if (fabsf(vz) < 1.0f) {
                if (!learned.count(carType))
                    printf("[Uma] clearance learned: %.3f m (started from %.3f, wheel guess %.3f)\n", c, clearance, u[2] * g);
                clearance = clearance < 0 ? c : clearance + (c - clearance) * 0.05f;
                learned[carType] = clearance;
            }
        }
    }
    float z = p[2] - (clearance >= 0 ? clearance : now >= 0 ? now : u[2] * g) + g_footOffset;
    out = D3DXMATRIX(l[0], l[1], l[2], 0,
                     u[0], u[1], u[2], 0,
                     f[0], f[1], f[2], 0,
                     x, y, z, 1);
    return true;
}

// Replays: World::VerifyDebugChecksums 0x5FA770 stores a world checksum byte per step (ReplayManager::AddData
// 0x579130, thiscall (value, 8 bits, channel 2)) while recording and compares it on playback (GetData 0x5790E0,
// thiscall (8, 2)); a difference aborts the replay (RCPostMessage 12, ReplayMenu::StartExiting): it "teleported
// everyone to the start and went back to the menu" (Vasya, session 15). pReplayManager [0x8650B8]: +4 recording,
// +0 playing back. Her runner input rides in the same stream, at the same point each step.
bool Underground2::ReplayInput(uint8_t& inOut) {
    const uintptr_t mgr = *(uintptr_t*)0x008650B8;
    if (!mgr) return false;
    if (*(int*)(mgr + 4)) {
        reinterpret_cast<int(__thiscall*)(uintptr_t, int, int, int)>(0x00579130)(mgr, inOut, 8, 2);
        return false;
    }
    if (*(int*)mgr) {
        inOut = uint8_t(reinterpret_cast<int(__thiscall*)(uintptr_t, int, int)>(0x005790E0)(mgr, 8, 2));
        return true;
    }
    return false;
}

// Motion blur 0x5CC460 (no args, called at 0x5CB31F in the main view, UG2-FINAL-FRAME-PIPELINE.md): its strength is
// the view's velocity (view +0x1E0), which a camera moved in a frozen world makes huge: smeared frames (Vasya
// 2026-11-21). Skipped while the studio has the world frozen.
uintptr_t g_motionBlurTarget = 0;
void __cdecl Hook_MotionBlur() {
    if (!g_worldFrozen) reinterpret_cast<void(__cdecl*)()>(g_motionBlurTarget)();
}
// The freeze is a near stop, as Archie's CameraToolkit pauses (its PauseGame key): game speed 0x7A5730 = 0.01. A real
// pause (DoTimestep skipped, or TweakerPauseWorld 0x890084 / the pause menu's path) left render state that assumes a
// still camera: copies of the Umas and trees trailed our moving camera (Vasya 2026-11-21).
// Studio: no game input. GenerateJoyEvents 0x5809C0 gathers the frame's joy events (DirectInput drained as usual),
// then hands them to the port handlers in one loop starting at 0x580D20 `mov eax, [0x865980]` (event count; A1 80 59
// 86 00). That instruction becomes a call to JoyCount: 0 events while the studio is open (R no longer resets her,
// Esc no longer opens the pause menu; Vasya 2026-11-21). Key state bytes (byte_865658) are not updated meanwhile.
bool g_inputBlocked = false;  // the studio is open (paused or not, session 32)
extern "C" uint32_t __cdecl JoyCount() { return g_inputBlocked ? 0u : *(uint32_t*)0x00865980; }
// Menus read the mouse on their own (session 32, Vasya: dragging the studio camera turned the car select turntable):
// sub_5BF860 (thiscall mouse, called once a frame at 0x5D2C97) polls the DirectInput mouse: +0x04 / +0x08 cursor,
// +0x14 / +0x18 deltas (sub_5BF750 via GetCursorPos), +0x1C wheel, +0x21..+0x29 button held / pressed / released.
// While the studio is open it still polls (the device stays drained) and then reports no motion, wheel or buttons.
uintptr_t g_mousePoll = 0;
int __fastcall Hook_MousePoll(uint8_t* mouse, void*) {
    const int r = reinterpret_cast<int(__fastcall*)(uint8_t*, void*)>(g_mousePoll)(mouse, nullptr);
    if (g_inputBlocked && mouse) {
        *(int*)(mouse + 0x14) = 0; *(int*)(mouse + 0x18) = 0; *(int*)(mouse + 0x1C) = 0;
        memset(mouse + 0x21, 0, 9);
    }
    return r;
}
void InstallJoyBlock() {
    static bool done = false;
    if (done) return;
    done = true;
    g_mousePoll = HookCall(0x005D2C97, (void*)&Hook_MousePoll, "studio mouse block", 0x005BF860);
    auto* p = (uint8_t*)0x00580D20;
    const uint8_t want[5] = {0xA1, 0x80, 0x59, 0x86, 0x00};
    if (memcmp(p, want, 5) != 0) { printf("[Uma] UG2 studio input block: 0x580D20 changed by another mod, not patched\n"); return; }
    DWORD o; VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &o);
    p[0] = 0xE8;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&JoyCount) - (0x00580D20 + 5));
    VirtualProtect(p, 5, o, &o);
    printf("[Uma] UG2 studio input block installed at 00580D20\n");
}
// Studio: sound paused the pause menu's way. sub_481210 (thiscall g_pEAXSound 0x82B884, one arg, retn 4) is the
// game's sound-state switch (RCStatePauseCallback calls it): 3 = pause music (stream sub_739030(.., 1)) and speech,
// -1 = resume. EAXSound +0x13 (byte) set = the sound managers update with dt 0 (EAXSound::Update 0x483B40).
void StudioSound(bool paused) {
    const uintptr_t snd = *(uintptr_t*)0x0082B884;
    if (!snd) return;
    reinterpret_cast<void(__thiscall*)(uintptr_t, int)>(0x00481210)(snd, paused ? 3 : -1);
    *(uint8_t*)(snd + 0x13) = paused ? 1 : 0;
}
bool Underground2::StepWorldForRender(bool on) {
    static float speedBefore = 1;
    float& speed = *(float*)0x007A5730;
    if (on && !g_timeStepTarget) {
        const uint8_t* c = (const uint8_t*)0x005812ED;
        if (c[0] != 0xE8) { printf("[Uma] UG2 time step call 005812ED is not E8: render without the world\n"); return false; }
        g_timeStepTarget = HookCall(0x005812ED, (void*)&Hook_TimeStep, "time step", 0x0057EAD0);
        if (!g_timeStepTarget) return false;
    }
    if (on && !g_renderStep) { speedBefore = speed; speed = 1; g_renderTicks = 0; g_renderTickRest = 0; }  // the studio's freeze off: we meter the time
    if (!on && g_renderStep) speed = speedBefore;
    g_renderStep = on;
    if (!on) g_renderHold = false;
    return true;
}
void Underground2::QueueWorldTime(float seconds) {
    const double t = double(seconds) * 1800 + g_renderTickRest;
    const int whole = int(t);
    g_renderTickRest = t - whole;
    g_renderTicks += whole;
}
bool Underground2::WorldTimePending() { return g_renderStep && g_renderTicks > 0; }

void Underground2::SetDrawBeforeWorld(bool on) { g_drawBeforeWorld = on; }
void Underground2::SetInputBlocked(bool on) {
    InstallJoyBlock();
    g_inputBlocked = on;
    (void)on;  // the draw order is set by SetDrawBeforeWorld now ([Render] DrawBeforeWorld)
}
// Pause world in the menus (session 32): the menus run on the real clock, not the world's. MainLoop 0x5811C0 sets
// RealTimeElapsed 0x865198 at the frame's start in sub_57EAD0 (float frame seconds; call at 0x5812ED); the menus copy
// it into WorldTimeElapsed (0x58145F), the camera movers (turntable orbit, idle zooms), garage hydraulics, cFEng and
// AdvanceRealTime (end of frame) read it. While paused in the menus it is 0 right after it is set (the first try
// zeroed it in AdvanceRealTime, after the frame had used it). Our studio runs on its own clock.
uintptr_t g_realTimeCall = 0;
bool g_menuClockStopped = false;
void __cdecl Hook_RealTime(float seconds) {
    reinterpret_cast<void(__cdecl*)(float)>(g_realTimeCall)(seconds);
    if (g_menuClockStopped && *(int*)kGameFlowManager == 3) *(float*)0x00865198 = 0;
}
void Underground2::SetWorldFrozen(bool on, float frozenSpeed) {
    static float before = 1.0f;
    float& speed = *(float*)0x007A5730;
    if (!g_realTimeCall) g_realTimeCall = HookCall(0x005812ED, (void*)&Hook_RealTime, "menu clock (real time)", 0x0057EAD0);
    g_menuClockStopped = on;
    if (on && !g_worldFrozen) { before = speed; speed = frozenSpeed; StudioSound(true); }
    else if (!on && g_worldFrozen) { speed = before; StudioSound(false); }
    g_worldFrozen = on;
    if (on && !g_motionBlurTarget) g_motionBlurTarget = HookCall(0x005CB31F, (void*)&Hook_MotionBlur, "motion blur", 0x005CC460);
}
// HUD and menus off the game's way: dword 0x7FEE40, read in the HUD / FE draw sub_5CBF40 at 0x5CC0CA - 0 skips its
// HUD / FE part (sub_5CBDC0 + the FE render sub_5378C0), the rest of the call runs (Vasya's NFSU2HeadlightController
// toggles the same dword). Was DrawFEng 0x7F91C4 (the operand at 0x5378C1, which CameraToolkit points at its own
// flag): sub_566400 also reads DrawFEng and broadcasts the garage's render messages 0x32C72D8F / 0xFC946BFA only
// with it, so the studio in the garage had no garage room (Vasya 2026-12-12; IDA). Skipping the whole call 0x5CBF40
// instead left the previous frames on screen: copies trailed the camera (Vasya 2026-11-21).
void Underground2::SetHudHidden(bool on) {
    int& flag = *(int*)0x007FEE40;
    static int before = 1;
    if (on && !g_hudHidden) { before = flag; flag = 0; }
    else if (!on && g_hudHidden) flag = before;
    g_hudHidden = on;
}

// Studio camera at Camera::SetCameraMatrix 0x447280's entry, for the player camera 0x8760E0 only (as Archie's
// CameraToolkit does): every path that sets that camera gets our matrix, not only the chase mover's call (that
// left copies of the scene trailing the camera, Vasya 2026-11-21). thiscall (camera, const bMatrix4*, float dt),
// retn 8; entry push ebp; mov ebp, esp; and esp, -16 (6 bytes).
bool g_studioCamFresh = false;  // the studio camera just came on: StudioCamArgs takes the FOV to hold
void __stdcall StudioCamArgs(uintptr_t camera, uint32_t* args) {
    static float view[16];
    if (!g_studioCam || camera != 0x008760E0) return;
    float up[4] = {g_studioUp[0], g_studioUp[1], g_studioUp[2], 0};
    reinterpret_cast<void(__cdecl*)(float*, float*, float*, float*)>(kLookAt)(view, g_studioEye, g_studioAt, up);
    // a render camera's field of view: Camera +0xC4, a 16-bit angle (65536 = 360 deg), read by the projection
    // else the FOV it had when the studio camera came on: the menus' idle camera zooms by FOV (Vasya, session 32)
    static uint16_t heldFov = 0;
    if (g_studioCamFresh) { g_studioCamFresh = false; heldFov = *(uint16_t*)(camera + 0xC4); }
    if (g_studioFov > 0) *(uint16_t*)(camera + 0xC4) = uint16_t(g_studioFov / 360.0f * 65536.0f);
    else if (heldFov) *(uint16_t*)(camera + 0xC4) = heldFov;
    // near clip: Camera +188 (+192 far), read by the projection (re/ug2/NOTES.md env-cube views)
    if (g_studioNear > 0) {
        if (g_gameNear < 0) { g_gameNear = *(float*)(camera + 188); printf("[Uma] studio near clip %.3f (game %.3f)\n", g_studioNear, g_gameNear); }
        *(float*)(camera + 188) = g_studioNear;
    }
    args[0] = uint32_t(uintptr_t(view));
    // RealTimeElapsed (0 while the menus' clock is stopped: a frame's worth instead, the camera divides by it)
    const float rte = *(const float*)0x00865198;
    const float dt = rte > 0 ? rte : 1.0f / 60;
    memcpy(&args[1], &dt, 4);
}
uintptr_t g_camEntryBack = 0x00447286;
uintptr_t g_camEntryChain = 0;  // another mod's jump at the entry (CameraToolkit, MinHook): we run first, then it
__declspec(naked) void Hook_CamEntry() {
    __asm {
        pushad
        lea eax, [esp + 36]
        push eax
        push ecx
        call StudioCamArgs
        popad
        cmp dword ptr [g_camEntryChain], 0
        jne chain
        push ebp
        mov ebp, esp
        and esp, 0FFFFFFF0h
        jmp dword ptr [g_camEntryBack]
    chain:
        jmp dword ptr [g_camEntryChain]
    }
}
// Horizon fog with our near clip (Vasya: the fog came much closer near an Uma). The horizon fog pass 0x5C7470 draws a
// 10 x 10 screen grid at FIXED depth-buffer values, row z = c - row * k (fsubr [0x7A3C5C] c = 0.9995, fmul
// [0x7843EC] k = 1e-4 at 0x5C7651 / 0x5C7657), depth tested against the world. A smaller near pushes the world's
// depth values toward 1, so the grid covered nearer geometry. With D3D's z = A (1 - n / D), A = f / (f - n), the
// same distance at another near n1 is z1 = A1 (1 - r) + (A1 r / A0) z, r = n1 / n0: linear, so new c / k do it.
// 0x7843EC is shared (21 users): the two operands point at our own floats instead.
float g_fogC = 0, g_fogK = 0, g_fogC0 = 0, g_fogK0 = 0;
void InstallHorizonFogRemap() {
    static bool done = false;
    if (done) return;
    done = true;
    uint8_t* mul = (uint8_t*)0x005C7651;  // d8 0d <addr>  fmul dword ptr
    uint8_t* sub = (uint8_t*)0x005C7657;  // d8 2d <addr>  fsubr dword ptr
    if (mul[0] != 0xD8 || mul[1] != 0x0D || *(uint32_t*)(mul + 2) != 0x007843EC ||
        sub[0] != 0xD8 || sub[1] != 0x2D || *(uint32_t*)(sub + 2) != 0x007A3C5C) {
        printf("[Uma] horizon fog 005C7651 has unknown bytes: fog not matched to the studio near clip\n");
        return;
    }
    g_fogK0 = g_fogK = *(const float*)0x007843EC;
    g_fogC0 = g_fogC = *(const float*)0x007A3C5C;
    DWORD o;
    VirtualProtect(mul, 12, PAGE_EXECUTE_READWRITE, &o);
    *(float**)(mul + 2) = &g_fogK;
    *(float**)(sub + 2) = &g_fogC;
    VirtualProtect(mul, 12, o, &o);
    printf("[Uma] horizon fog depth remapped for the studio near clip (c %.5f k %.6f)\n", g_fogC0, g_fogK0);
}
void UpdateHorizonFog(float n1) {
    if (g_fogK0 == 0) return;
    const float n0 = g_gameNear, f = *(const float*)(0x008760E0 + 192);
    if (n1 <= 0 || n0 <= 0 || f <= n0 || f <= n1) { g_fogC = g_fogC0; g_fogK = g_fogK0; return; }
    const float a0 = f / (f - n0), a1 = f / (f - n1), r = n1 / n0, b = a1 * r / a0;
    g_fogC = a1 * (1 - r) + b * g_fogC0;
    g_fogK = b * g_fogK0;
}

void InstallStudioCam() {
    static bool done = false;
    if (done) return;
    done = true;
    static const uint8_t expect[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};
    auto* p = (uint8_t*)0x00447280;
    if (p[0] == 0xE9) g_camEntryChain = uintptr_t(p) + 5 + *(const int32_t*)(p + 1);
    else if (memcmp(p, expect, 6)) { printf("[Uma] SetCameraMatrix 00447280 has unknown bytes: studio camera off\n"); return; }
    DWORD o; VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &o);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&Hook_CamEntry) - (uintptr_t(p) + 5));
    if (!g_camEntryChain) p[5] = 0x90;
    VirtualProtect(p, 6, o, &o);
    printf("[Uma] studio camera hooked at SetCameraMatrix%s\n", g_camEntryChain ? " (before another mod's hook)" : "");
}
// Menus: no road to probe (Snap to ground and new Umas stayed in the air, Vasya session 32). The garage floor is at 0;
// the turntables are raised: on one (within 2.7 m of a menu car) the floor is that car's feet height (its place less
// its rest wheel drop, as FrontEndCharacterToWorld puts her)
bool Underground2::GroundAt(float x, float y, float zAbove, float& z) {
    if (*(int*)kGameFlowManager != 3) return GroundHeight(x, y, zAbove, z);
    // the menus' floor away from the cars' turntables (Vasya session 41, measured in the garage: 0.16 m; at 0 an added
    // Uma stood 16 cm into it and her shadow was hidden under it)
    constexpr float kMenuFloorZ = 0.16f;
    z = kMenuFloorZ;
    for (uintptr_t n = *(uintptr_t*)kFeCarList; n && n != kFeCarList; n = *(uintptr_t*)n) {
        if (!*(uintptr_t*)(n + kFeRender) || !*(uint32_t*)(n + kFeReady)) continue;
        const float* p = (const float*)(n + kFePos);
        const float dx = x - p[0], dy = y - p[1];
        if (dx * dx + dy * dy > 2.7f * 2.7f) continue;
        const uint8_t* ti = *(const uint8_t**)kCarTypeInfoArray + *(int*)(n + kFeRide) * 0x890;
        float g = 0;
        for (int w = 0; w < 4; ++w) { const float* e = (const float*)(ti + kTiWheels + kTiWheelStride * w); g += e[4] - e[2]; }
        z = std::max(z, p[2] - g * 0.25f);
    }
    return z <= zAbove;
}

// Live camera preview (studio render cameras). The game already draws the world twice (the rear-view mirror); this
// is the same idea on view 2 (player 2's view, idle in single player: a Camera 0x872F20, no render target, inactive),
// after OverGround's single-view pass (og_shadows.h). Before eDisplayFrame (its call 0x5D2B55), every 2nd frame:
//  camera: SetCameraMatrix(cam, lookAt) + near / far from the player camera, FOV +0xC4 (as the env-cube views do)
//  view 2 +88 = our render target record (28 bytes: type 0 = main look, view id 2, colour, depth, on, w, h)
//  view matrices + frustum: sub_5C7EC0 (thiscall, ecx = *view: the 288-byte block; view, 0.0f, 0.0f, 0)
//  sub_5BA3C0(rt, 1) sets / clears it; oRenderWorldGeo 0x61D4B0, one view context (0x4888A0 + 0x5E9A30),
//  eRenderCtx 0x5D6AD0, eFlushBuckets 0x5CF420; then everything back (D3D target / depth / viewport, the current
//  RT 0x870848 / 0x870910, the frame buffer pos 0x82DA5C, DOF 0x8707CD, view 2 +88). The flush picks each draw's
//  matrices by RT[1] = view id. Not in it (yet): cars, our Umas (drawn by our own hook), sky, particles.
namespace {
struct PreviewReq { bool want = false; float eye[3], at[3], up[3], fov = 55, nearClip = 0; } g_prev;
IDirect3DTexture9* g_prevTex = nullptr;
IDirect3DSurface9 *g_prevSurf = nullptr, *g_prevDepth = nullptr;
int g_prevRT[7] = {};
bool g_prevReady = false;
uintptr_t g_displayFrame = 0;
int g_prevW = 480, g_prevH = 270;  // the screen's aspect (view 2's projection assumes it, Vasya: it looked squished)
constexpr int kPrevView = 2;

// The menu garage (session 32, after Vasya's FE Expander, NFSUg2_FELOADER): GarageMainScreen::HandleRender 0x4A7330
// (thiscall screen, msg, reflection; retn 8) queues the BACKDROP / floor / discs for eGetView(screen +0x88 = +136),
// on the FEng render message 0x32C72D8F (call at 0x4D8DFA). We keep the screen and call it once more for view 2.
uintptr_t g_garageScreen = 0; DWORD g_garageSeen = 0;
uintptr_t g_garageRenderCall = 0;
int __fastcall Hook_GarageRender(uintptr_t screen, void*, unsigned msg, int reflection) {
    g_garageScreen = screen; g_garageSeen = GetTickCount();
    return reinterpret_cast<int(__fastcall*)(uintptr_t, void*, unsigned, int)>(g_garageRenderCall)(screen, nullptr, msg, reflection);
}
void PreviewGarage() {
    if (!g_garageRenderCall || !g_garageScreen || GetTickCount() - g_garageSeen > 500) return;
    int& viewId = *(int*)(g_garageScreen + 136);
    const int was = viewId;
    viewId = kPrevView;
    reinterpret_cast<int(__fastcall*)(uintptr_t, void*, unsigned, int)>(0x004A7330)(g_garageScreen, nullptr, 0x32C72D8Fu, 0);
    viewId = was;
}
void PreviewPass() {
    // in the world (6) and the menus (3, session 32: the menu cars are drawn below)
    const int flow = *(const int*)0x008654A4;
    if (!g_prev.want || (flow != 6 && flow != 3)) return;
    g_prev.want = false;
    static unsigned frame = 0;
    if ((++frame & 1) && g_prevReady) return;  // every 2nd frame
    auto* dev = *(IDirect3DDevice9**)0x00870974;
    if (!dev) return;
    if (!g_prevTex) {
        IDirect3DSurface9* bb = nullptr;
        if (SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
            D3DSURFACE_DESC bd; bb->GetDesc(&bd); bb->Release();
            if (bd.Width > 0) g_prevH = std::max(120, int(480.0f * bd.Height / bd.Width));
        }
        if (FAILED(dev->CreateTexture(g_prevW, g_prevH, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_prevTex, nullptr)) ||
            FAILED(g_prevTex->GetSurfaceLevel(0, &g_prevSurf)) ||
            FAILED(dev->CreateDepthStencilSurface(g_prevW, g_prevH, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &g_prevDepth, nullptr))) {
            printf("[Uma] camera preview: no render target\n");
            if (g_prevSurf) g_prevSurf->Release(), g_prevSurf = nullptr;
            if (g_prevTex) g_prevTex->Release(), g_prevTex = nullptr;
            g_prev.want = false;
            return;
        }
    }
    const uintptr_t view = 0x00832DE0 + 112 * kPrevView;
    const uintptr_t cam = *(uintptr_t*)(view + 64);
    if (!cam || *(uint8_t*)(view + 8) || *(uintptr_t*)(view + 88)) return;  // not the idle view we expect
    // the camera: a look-at view matrix, near / far as the player camera's, its FOV
    static float m[16];
    float eye[4] = {g_prev.eye[0], g_prev.eye[1], g_prev.eye[2], 0}, at[4] = {g_prev.at[0], g_prev.at[1], g_prev.at[2], 0};
    float up[4] = {g_prev.up[0], g_prev.up[1], g_prev.up[2], 0};
    reinterpret_cast<void(__cdecl*)(float*, float*, float*, float*)>(kLookAt)(m, eye, at, up);
    reinterpret_cast<void(__fastcall*)(uintptr_t, void*, float*, float)>(0x00447280)(cam, nullptr, m, 0.0f);
    // its own near clip (Vasya: with the viewport far away the preview took its 0.5 m and cut into her)
    *(float*)(cam + 188) = g_prev.nearClip > 0 ? g_prev.nearClip : *(const float*)(0x008760E0 + 188);
    *(float*)(cam + 192) = *(const float*)(0x008760E0 + 192);
    *(uint16_t*)(cam + 196) = uint16_t(g_prev.fov / 360.0f * 65536.0f);
    *(float*)(cam + 180) = 0; *(uint32_t*)(cam + 644) = 0;
    // save
    IDirect3DSurface9 *oldRT = nullptr, *oldDS = nullptr;
    D3DVIEWPORT9 oldVp; dev->GetViewport(&oldVp);
    dev->GetRenderTarget(0, &oldRT); dev->GetDepthStencilSurface(&oldDS);
    DWORD scissor = 0; dev->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissor);
    const int curRT = *(int*)0x00870848, cur910 = *(int*)0x00870910;
    uint8_t* const bufPos = *(uint8_t**)0x0082DA5C;
    const uint8_t dof = *(uint8_t*)0x008707CD;
    const int roadRefl = *(int*)0x00870CD4;  // g_RoadReflectionEnable: its texture is the main view's, so off here
    // our target as the view's
    g_prevRT[0] = 0; g_prevRT[1] = kPrevView; g_prevRT[2] = int(uintptr_t(g_prevSurf)); g_prevRT[3] = int(uintptr_t(g_prevDepth));
    g_prevRT[4] = 1; g_prevRT[5] = g_prevW; g_prevRT[6] = g_prevH;
    *(int**)(view + 88) = g_prevRT;
    *(uint8_t*)0x008707CD = 0;
    *(int*)0x00870CD4 = 0;
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    {
        const int* rt0 = (const int*)0x0086E768;  // the main view's record: its width / height are what the main projection used
        if (rt0[5] > 0 && rt0[6] > 0) { g_prevRT[5] = rt0[5]; g_prevRT[6] = rt0[6]; }
        static bool logged = false;
        if (!logged) { logged = true; printf("[Uma] camera preview: main target %dx%d, ours %dx%d\n", rt0[5], rt0[6], g_prevW, g_prevH); }
    }
    reinterpret_cast<void(__fastcall*)(uintptr_t, void*, uintptr_t, float, float, int)>(0x005C7EC0)(*(uintptr_t*)view, nullptr, view, 0.0f, 0.0f, 0);
    g_prevRT[5] = g_prevW; g_prevRT[6] = g_prevH;  // the viewport: our surface
    {   // view 2 is a split-screen player view: its projection gets its own widescreen factor (squished, Vasya).
        // Match the main view's x / y scale ratio: scale the y column of its projection (+64) and view-projection (+128)
        float* b2 = *(float**)view;
        const float* b1 = *(const float**)(0x00832DE0 + 112 * 1);
        if (b1 && b2 && b2[64 / 4] != 0 && b1[64 / 4] != 0 && b2[64 / 4 + 5] != 0) {
            // x too (Vasya session 39: the preview's FOV was slightly off the looked-through view, useless for posing
            // by frame): view 2's x scale has its own factor as well. Take the main view's x scale, changed only by
            // the two FOVs (x scale ~ 1 / tan(fov / 2); the same camera looked through = exactly the main view)
            const float mainFov = g_studioFov > 0 ? g_studioFov : *(const uint16_t*)(0x008760E0 + 0xC4) * 360.0f / 65536.0f;  // as CameraFov()
            float kx = 1;
            if (mainFov > 1 && g_prev.fov > 1) {
                const float d = 0.00872665f;  // degrees -> half angle in radians
                const float wantX = b1[64 / 4] * std::tan(mainFov * d) / std::tan(g_prev.fov * d);
                kx = wantX / b2[64 / 4];
                for (int base : {64 / 4, 128 / 4}) for (int r = 0; r < 4; ++r) b2[base + r * 4 + 0] *= kx;
            }
            const float want = b1[64 / 4 + 5] / b1[64 / 4], have = b2[64 / 4 + 5] / b2[64 / 4];
            const float k = want / have;
            for (int base : {64 / 4, 128 / 4}) for (int r = 0; r < 4; ++r) b2[base + r * 4 + 1] *= k;
            static int said = 0;
            if (said < 3 && std::fabs(kx - 1) > 1e-4f) { ++said; printf("[Uma] camera preview: x scale x%.4f to match the main view (FOV %.1f / %.1f)\n", kx, g_prev.fov, mainFov); }
        }
    }
    reinterpret_cast<int(__cdecl*)(int*, int)>(0x005BA3C0)(g_prevRT, 1);
    reinterpret_cast<float*(__cdecl*)(uintptr_t)>(0x0060F880)(view);  // the sky (views 1..3), as eDisplayFrame does
    reinterpret_cast<int(__cdecl*)()>(0x005CF420)();
    reinterpret_cast<int(__cdecl*)(uintptr_t, int)>(0x0061D4B0)(view, 0);
    static uint8_t ctx[0x6D0];
    memset(ctx, 0, sizeof ctx);
    *(int*)(ctx + 0x6C0) = 1;
    reinterpret_cast<int(__cdecl*)(uintptr_t, void*, int)>(0x004888A0)(view, ctx, *(const int*)0x008707A4 ? 0x1000 : 0x6000);
    reinterpret_cast<int(__fastcall*)(void*, void*)>(0x005E9A30)(ctx, nullptr);
    reinterpret_cast<unsigned(__fastcall*)(void*, void*, uintptr_t, int)>(0x005D6AD0)(ctx, nullptr, view, 0x20);
    reinterpret_cast<int(__cdecl*)()>(0x005CF420)();
    // menus (session 32: the preview showed no menu cars / Umas): the menu cars as eDisplayFrame draws them, 0x5CB33B..
    // 0x5CB3F2: the car effect 0x86EB28 begun (vtbl +4, current effect 0x870910, its declaration +0x24 set on the
    // device 0x870974, ID3DXEffect +0x20 Begin), RenderFrontEndCars(view, 0) 0x630DE0, ended (vtbl +8, End), flushed
    const bool menus = *(int*)kGameFlowManager == 3;
    if (menus) {
        PreviewGarage();  // the garage room into view 2's lists (flushed below with the menu cars)
        const uintptr_t eff = *(uintptr_t*)0x0086EB28;
        if (eff) {
            *(uintptr_t*)0x00870910 = eff;
            reinterpret_cast<void(__thiscall*)(uintptr_t)>((*(uintptr_t**)eff)[1])(eff);
            if (IDirect3DDevice9* d9 = *(IDirect3DDevice9**)0x00870974) d9->SetVertexDeclaration(*(IDirect3DVertexDeclaration9**)(eff + 0x24));
            // UG2's D3DX effect: Begin at vtable +0x104 (fx, UINT* passes, flags), End at +0x114 (as called at 0x5CB363 / 0x5CB386)
            const uintptr_t fx = *(uintptr_t*)(eff + 0x20);
            UINT passes = 0;
            if (fx) reinterpret_cast<HRESULT(__stdcall*)(uintptr_t, UINT*, DWORD)>(*(uintptr_t*)(*(uintptr_t*)fx + 0x104))(fx, &passes, 0);
            reinterpret_cast<void(__cdecl*)(uintptr_t, int)>(0x00630DE0)(view, 0);
            reinterpret_cast<void(__thiscall*)(uintptr_t)>((*(uintptr_t**)eff)[2])(eff);
            if (fx) reinterpret_cast<HRESULT(__stdcall*)(uintptr_t)>(*(uintptr_t*)(*(uintptr_t*)fx + 0x114))(fx);
            *(uintptr_t*)0x00870910 = 0;
        }
        reinterpret_cast<int(__cdecl*)()>(0x005CF420)();
    }
    if (g_draw) {  // our Umas, as in the reflection pass (last pose; matrices by RT[1])
        KeepVertexInput keep; g_previewPass = true;
        uintptr_t cars[8];
        const int n = menus ? FrontEndSlotCars(cars, 8) : 0;
        if (menus) {  // the menu Umas at their cars (or only the studio's added ones)
            g_feFrame = true;
            if (!n) { g_feCar = 0; g_draw(true); }
            for (int i = 0; i < n; ++i) { g_feCar = cars[i]; g_draw(true); }
            g_feCar = 0; g_feFrame = false;
        } else g_draw(true);
        g_previewPass = false;
    }
    // restore
    *(uintptr_t*)(view + 88) = 0;
    *(uint8_t*)0x008707CD = dof;
    *(int*)0x00870CD4 = roadRefl;
    *(uint8_t**)0x0082DA5C = bufPos;
    *(int*)0x00870848 = curRT; *(int*)0x00870910 = cur910;
    dev->SetRenderTarget(0, oldRT); dev->SetDepthStencilSurface(oldDS);
    dev->SetViewport(&oldVp);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, scissor);
    if (oldRT) oldRT->Release();
    if (oldDS) oldDS->Release();
    g_prevReady = true;
}
void __cdecl Hook_DisplayFrame() {
    PreviewPass();
    reinterpret_cast<void(__cdecl*)()>(g_displayFrame)();
}
}  // namespace
void* Underground2::CameraPreview(const float* eye, const float* at, const float* up, float fovDeg, float nearClip) {
    g_prev.nearClip = nearClip;
    if (!g_displayFrame) {
        static bool tried = false;
        if (tried) return nullptr;
        tried = true;
        g_displayFrame = HookCall(0x005D2B55, (void*)&Hook_DisplayFrame, "camera preview (eDisplayFrame)", 0x005CAAD0);
        g_garageRenderCall = HookCall(0x004D8DFA, (void*)&Hook_GarageRender, "menu garage render (preview)", 0x004A7330);
        if (!g_displayFrame) return nullptr;
    }
    g_prev.want = true;
    for (int i = 0; i < 3; ++i) { g_prev.eye[i] = eye[i]; g_prev.at[i] = at[i]; g_prev.up[i] = up ? up[i] : (i == 2 ? 1.0f : 0.0f); }
    g_prev.fov = fovDeg > 1 ? fovDeg : 55;
    return g_prevReady ? g_prevTex : nullptr;
}

float Underground2::CameraFov() { return *(const uint16_t*)(0x008760E0 + 0xC4) * 360.0f / 65536.0f; }
void Underground2::SetStudioCamera(const float* eye, const float* at, const float* up, float fovDeg, float nearClip) {
    if (eye && at && !g_studioCam) g_studioCamFresh = true;
    g_studioCam = eye && at;
    g_studioNear = g_studioCam ? nearClip : 0;
    if (g_studioNear <= 0 && g_gameNear >= 0) { *(float*)(0x008760E0 + 188) = g_gameNear; g_gameNear = -1; }  // the game's back
    InstallHorizonFogRemap();
    UpdateHorizonFog(g_studioNear);  // the game's c / k when ours is off
    if (!g_studioCam) return;
    InstallStudioCam();
    for (int i = 0; i < 3; ++i) { g_studioEye[i] = eye[i]; g_studioAt[i] = at[i]; g_studioUp[i] = up ? up[i] : (i == 2 ? 1.0f : 0.0f); }
    g_studioFov = fovDeg;
    g_studioEye[3] = g_studioAt[3] = 0;
}

// Streaming around the studio camera (Vasya: a scene far from her car loaded no map). UpdateCameraMovers 0x44EFE0
// sets each player view's streaming position: TrackStreamer (0x88EB00) entry i (+176 + 92 * i): a car to follow
// (sub_5D6020, its mover has a target) or a point + velocity (sub_5D6040(i, xy, vxy), thiscall). Both calls
// (0x44F168, 0x44F17B) go through these hooks; with a point set every view streams around it.
uintptr_t g_streamCarCall = 0, g_streamPointCall = 0;
bool g_streamOn = false; float g_streamPos[4] = {}, g_streamVel[4] = {};
int __fastcall Hook_StreamCar(void* self, void*, int view, int car) {
    if (g_streamOn) return reinterpret_cast<int(__fastcall*)(void*, void*, int, const float*, const float*)>(0x005D6040)(self, nullptr, view, g_streamPos, g_streamVel);
    return reinterpret_cast<int(__fastcall*)(void*, void*, int, int)>(g_streamCarCall)(self, nullptr, view, car);
}
int __fastcall Hook_StreamPoint(void* self, void*, int view, const float* pos, const float* vel) {
    if (g_streamOn) { pos = g_streamPos; vel = g_streamVel; }
    return reinterpret_cast<int(__fastcall*)(void*, void*, int, const float*, const float*)>(g_streamPointCall)(self, nullptr, view, pos, vel);
}
void Underground2::SetStreamingPoint(const float* p) {
    g_streamOn = p != nullptr;
    if (!p) return;
    if (!g_streamCarCall) {
        g_streamCarCall = HookCall(0x0044F168, (void*)&Hook_StreamCar, "streaming car", 0x005D6020);
        g_streamPointCall = HookCall(0x0044F17B, (void*)&Hook_StreamPoint, "streaming point", 0x005D6040);
        if (!g_streamCarCall || !g_streamPointCall) { g_streamOn = false; return; }
    }
    for (int i = 0; i < 3; ++i) g_streamPos[i] = p[i];
}

bool Underground2::ReplayPlaying() {
    const uintptr_t mgr = *(uintptr_t*)0x008650B8;
    return mgr && *(int*)mgr;
}
// pReplayManager: +0 playing back, +4 recording, +0x8C its stream (sub_575270 reads: +0x24 items read so far, +0x20
// items in all, +0x10 bit position). A replay restarted from its menu stays in playback; its read count goes back
int Underground2::ReplayGeneration() {
    static int gen = 0, lastMode = 0, lastCount = 0;
    const uintptr_t mgr = *(uintptr_t*)0x008650B8;
    const int mode = !mgr ? 0 : *(int*)mgr ? 2 : *(int*)(mgr + 4) ? 1 : 0;
    const uintptr_t stream = mode ? *(uintptr_t*)(mgr + 0x8C) : 0;
    const int count = stream ? *(int*)(stream + 0x24) : 0;
    if (mode && (mode != lastMode || count < lastCount)) {
        ++gen;
        printf("[Uma] replay %s (read %d, was %d): race state starts over\n", mode == 2 ? "playback starts" : "recording starts", count, lastCount);
    }
    lastMode = mode; lastCount = count;
    return gen;
}

int SlotOfType(int t);  // car slots, below
// drivers of the AI Uma cars (OtherUmas, each step): SetThrottle gives them none (Hook_SetThrottle, below)
uintptr_t g_umaAiDrv[128];
int g_umaAiDrvCount = 0;
uintptr_t g_umaAiCar[128];  // every AI-driven Uma car (control 3), any mover: kept on physics (Hook_RaceMoveMode)
int g_umaAiCarCount = 0;
// AI Uma slot cars (session 15): every car of the last world step (World +0x10 count, +0x1C Car*[]) whose type is a
// slot, the player's excepted. Her feet: the road under the car if found, else the template's clearance.
int CarOutfit(uintptr_t car);  // outfits, below
// A car's share of the race done, 0..1 (-1 = no race running). Racer (car +0x1C, racer +0 = car) +0x14 = laps
// done as a float, or the 0..1 share in a sprint (TheRaceParameters +0x14 0x89E7B4 set: LapCounter::Update shows it
// as %); laps = Race +0xBE8 (HUD "/%2d"). re/ug2/NOTES.md "AI tactic".
float RaceProgressOf(uintptr_t car) {
    const int* race = *(const int**)kCurrentRace;
    const uintptr_t racer = car ? *(uintptr_t*)(car + 0x1C) : 0;
    if (!race || race[0] != 4 || !racer || *(uintptr_t*)racer != car) return -1;
    const float done = *(float*)(racer + 0x14);
    const int laps = *(const int*)((const uint8_t*)race + 0xBE8);
    float p = -1;
    if (*(int*)0x0089E7B4 != 0) p = done;
    else if (laps > 0 && laps < 100) p = done / laps;
    return p >= 0 ? std::min(p, 1.0f) : -1;
}

float Underground2::PlayerRaceProgress() { return RaceProgressOf(PlayerCar()); }

bool Underground2::InstallFirstPerson(int povType) {
    g_fpType = povType;
    if (!g_camSetTarget) g_camSetTarget = HookCall(kCamSetCall, (void*)&Hook_CamSet, "first person camera", kCamSet);
    return g_camSetTarget != 0;
}
void Underground2::SetFirstPersonEye(const float* eye, const float* at) {
    const uintptr_t car = PlayerCar();
    g_fpHave = eye && at && car;
    if (!g_fpHave) return;
    const float* pos = (const float*)(car + 0x60);
    for (int i = 0; i < 3; ++i) { g_fpEye[i] = eye[i] - pos[i]; g_fpAt[i] = at[i] - pos[i]; }
    g_fpFrame = *(const unsigned*)0x00870818;
}
// only while this mover still sets the camera (replays, NIS and other movers take over without telling it)
bool Underground2::FirstPersonLookingBack() { return g_fpBack && FirstPersonActive(); }
bool Underground2::FirstPersonActive() { return g_fpActive && *(const unsigned*)0x00870818 - g_fpActiveFrame <= 2; }

// Reset blink (ShouldCarBeRendered 0x60D4F0, Car::IsBlinkingInView 0x5EBFF0): Car +0x974 blink start (WorldTimer
// ticks, 0 / 0x7FFFFFFF = none), +0x978 its length in seconds (ticks x flt 0x784268); while it runs and the world
// clock moves (|WorldTimeElapsed| > flt 0x78435C) the car is drawn only on odd frames (eFrameCounter 0x870818).
bool Underground2::BlinkHidden(uintptr_t car) {
    if (!car) car = PlayerCar();
    if (!car) return false;
    const int start = *(const int*)(car + 0x974);
    if (!start || start == 0x7FFFFFFF) return false;
    const float age = float(*(const int*)0x0086518C - start) * *(const float*)0x00784268;
    if (age >= *(const float*)(car + 0x978)) return false;
    if (std::fabs(*(const float*)0x00865154) <= *(const float*)0x0078435C) return false;
    return (*(const unsigned*)0x00870818 & 1) == 0;
}

// Headlight patch on the road (Vasya 2026-11-19): RenderCarsTexturedHeadlights 0x615490 walks the World's cars and,
// headlights on (Car +0x93D), calls CarRenderInfo::RenderTextureHeadlights 0x60D5D0 (thiscall render info, view,
// matrix, texture; retn 0Ch) at 0x615616 with edi = the car. An Uma runs without lamps: skipped for Uma slot cars.
constexpr uintptr_t kTexHeadlightCall = 0x00615616;
uintptr_t g_texHeadlightTarget;
int __stdcall IsUmaCar(uintptr_t car) {
    const uintptr_t ti = car ? *(uintptr_t*)(car + kCarTypeInfo) : 0;
    return ti && SlotOfType(*(int*)(ti + 0x840)) >= 0;
}
__declspec(naked) void Hook_TexHeadlight() {
    __asm {
        pushad
        push edi
        call IsUmaCar
        test eax, eax
        popad
        jnz skip
        jmp dword ptr [g_texHeadlightTarget]
    skip:
        ret 0x0C
    }
}

// The headlight's world light (what lit the road in front of her): CarRenderInfo::UpdateCarDynamicLights 0x60F550
// (ebp = the car) gives light 0 the render info's colour (+0x380) and zeroes it when the headlights are off:
// 0x60F59F cmp byte [ebp+93Dh], bl (6 bytes) / jne 0x60F5AA (keep) / 0x60F5A7 zero. An Uma car counts as lamps off.
constexpr uintptr_t kDynLightCheck = 0x0060F59F, kDynLightOff = 0x0060F5A7, kDynLightKeep = 0x0060F5AA;
uintptr_t g_dynLightOff = kDynLightOff, g_dynLightKeep = kDynLightKeep;
__declspec(naked) void Hook_DynLight() {
    __asm {
        pushad
        push ebp
        call IsUmaCar
        test eax, eax
        popad
        jnz off
        cmp byte ptr [ebp + 0x93D], bl
        jne keep
    off:
        jmp dword ptr [g_dynLightOff]
    keep:
        jmp dword ptr [g_dynLightKeep]
    }
}
void InstallDynLightHook() {
    auto* p = (uint8_t*)kDynLightCheck;
    static const uint8_t expect[8] = {0x38, 0x9D, 0x3D, 0x09, 0x00, 0x00, 0x75, 0x03};
    if (memcmp(p, expect, 8)) { printf("[Uma] UG2 headlight light %08X has unknown bytes, not hooked\n", unsigned(kDynLightCheck)); return; }
    DWORD old; VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&Hook_DynLight) - (kDynLightCheck + 5));
    p[5] = 0x90;
    VirtualProtect(p, 6, old, &old);
    printf("[Uma] UG2 headlight light off for Uma cars (%08X)\n", unsigned(kDynLightCheck));
}

// The patch on the road is the headlight flare: CarRenderInfo::RenderFlaresOnCar 0x615630 (thiscall render info,
// 6 args, retn 18h; render info +0 = the car) draws headlight flares with the render info's texture (+0x380).
// ExtraOptions' key 6 zeroes the 1.0 clamp at 0x615950 to kill them. Her car is not drawn: no flares at all for it.
constexpr uintptr_t kFlares = 0x00615630, kFlaresBack = 0x00615636;
uintptr_t g_flaresBack = kFlaresBack;
__declspec(naked) void Hook_Flares() {
    __asm {
        pushad
        push dword ptr [ecx]
        call IsUmaCar
        test eax, eax
        popad
        jnz skip
        push ebp
        mov ebp, esp
        and esp, 0xFFFFFFF0
        jmp dword ptr [g_flaresBack]
    skip:
        ret 0x18
    }
}
void InstallFlaresHook() {
    auto* p = (uint8_t*)kFlares;
    static const uint8_t expect[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};
    if (memcmp(p, expect, 6)) { printf("[Uma] UG2 car flares %08X has unknown bytes, not hooked\n", unsigned(kFlares)); return; }
    DWORD old; VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&Hook_Flares) - (kFlares + 5));
    p[5] = 0x90;
    VirtualProtect(p, 6, old, &old);
    printf("[Uma] UG2 car flares off for Uma cars (%08X)\n", unsigned(kFlares));
}

int Underground2::OtherUmas(OtherUma* out, int max) {
    // the race's World stays while paused (no steps then): valid while the game flow is gameplay (6, FRSFastTest notes)
    if (g_feFrame || !LiveWorld() || *(int*)kGameFlowManager != 6 || g_slotTypeCount <= 0) return 0;
    const uintptr_t player = PlayerCar();
    // the whole car table (25 cars; up to 69 with Ug2Online's World fields moved, up to 40 players), nearest to the
    // camera first: `max` may be smaller than the Umas there
    const int n = std::min(*(int*)(LiveWorld() + 0x10), 128);
    float eye[3] = {0, 0, 0};
    CameraPosition(eye);
    struct Cand { uintptr_t car; int slot; float d2; };
    Cand cand[128];
    int c = 0, drvN = 0, carN = 0;
    for (int i = 0; i < n; ++i) {
        const uintptr_t car = ((uintptr_t*)(LiveWorld() + 0x1C))[i];
        if (!car || car == player) continue;
        const uintptr_t ti = *(uintptr_t*)(car + kCarTypeInfo);
        const int type = ti ? *(int*)(ti + 0x840) : -1;
        const int slot = SlotOfType(type);
        if (slot < 0) continue;
        const float* p = (const float*)(car + kCarPos);
        // parked out of the world (z -123456: Ug2Online's spare car slots, 2026-11-16): not drawn; seven of them took
        // every light point, hers was rebuilt each frame
        if (p[2] < -10000.0f) continue;
        const float dx = p[0] - eye[0], dy = p[1] - eye[1], dz = p[2] - eye[2];
        cand[c++] = {car, slot, dx * dx + dy * dy + dz * dz};
        // throttle cut only while we move her (physics mover, kCarMoveMode 1): far from the player the game switches
        // the car to its simple mover, which we don't drive; with no throttle there she stopped (AIDIAG, session 20)
        if (*(int*)(car + 0x24) == 3 && carN < 128) g_umaAiCar[carN++] = car;
        if (*(int*)(car + 0x24) == 3 && *(int*)(car + kCarMoveMode) == 1 && *(uintptr_t*)(car + 0x30))
            g_umaAiDrv[drvN++] = *(uintptr_t*)(car + 0x30);
    }
    g_umaAiDrvCount = drvN;
    g_umaAiCarCount = carN;
    const int k = std::min(c, max);
    std::partial_sort(cand, cand + k, cand + c, [](const Cand& a, const Cand& b) { return a.d2 < b.d2; });
    for (int j = 0; j < k; ++j) {
        const uintptr_t car = cand[j].car;
        const int slot = cand[j].slot;
        const float* p = (const float*)(car + kCarPos);
        const float* f = (const float*)(car + kCarFwd);
        const float* u = (const float*)(car + kCarUp);
        const float* v = (const float*)(car + kCarVel);
        const float l[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]};
        float z = p[2] - 0.265f, ground;  // kUmaClearance (CharacterToWorld)
        if (GroundHeight(p[0], p[1], p[2], ground) && p[2] - ground > 0 && p[2] - ground < 0.8f) z = ground;
        OtherUma& o = out[j];
        o.toWorld = D3DXMATRIX(l[0], l[1], l[2], 0, u[0], u[1], u[2], 0, f[0], f[1], f[2], 0, p[0], p[1], z + g_footOffset, 1);
        o.slot = slot;
        o.speed = v[0] * f[0] + v[1] * f[1];
        o.groundSpeed = std::sqrt(v[0] * v[0] + v[1] * v[1]);
        o.id = car;
        o.outfit = CarOutfit(car);
        // AI tactic (session 20, re/ug2/NOTES.md "AI tactic"): the race-car AI's (control mode 3) own throttle /
        // brake, CarDriver +0x20C / +0x214 (setters 0x5EB910 / 0x5EB8F0; driver = car +0x30), from its last step
        if (*(int*)(car + 0x24) == 3)
            if (const uintptr_t drv = *(uintptr_t*)(car + 0x30)) {
                o.aiThrottle = std::min(std::max(*(float*)(drv + 0x20C), 0.0f), 1.0f);
                o.aiBrake = std::min(std::max(*(float*)(drv + 0x214), 0.0f), 1.0f);
            }
        o.raceProgress = RaceProgressOf(car);
    }
    return k;
}

// The game's light at `at` as the 10 worldbone HarmonicCoeff vectors: run the worldbone light setup without drawing
// and read back c64..c73 (BBFM's dump: c64-73 HarmonicCoeff, c74-77 WVP).
bool CaptureGameLight(IDirect3DDevice9* dev, const D3DXVECTOR3& at, int viewId, render::ToonLight& out) {
    uint8_t* fx = *(uint8_t**)(kEffectTable + 4 * kBoneEffect);
    if (!fx) return false;
    void* e = *(void**)(fx + kFxEffect);
    if (!e) return false;
    void** vtbl = *(void***)fx;
    void* prevEffect = *(void**)kCurEffect;
    *(void**)kCurEffect = fx;
    ((void(__thiscall*)(void*))vtbl[1])(fx);
    UINT passes = 0;
    bool ok = false;
    if (SUCCEEDED(FxCall<HRESULT>(e, kVtBegin, &passes, (DWORD)0)) && passes > 0) {
        FxCall<HRESULT>(e, kVtBeginPass, (UINT)0);
        if (ApplyGameLight(at, viewId)) {
            FxCall<HRESULT>(e, kVtCommit);
            // the 10 coefficients straight from the light context (+0x120): reading c64..73 back from the device lost
            // single colour channels with Ug2Online loaded (2026-11-16 log: context grey, device (0, .31, .31))
            memcpy(out.sh, g_lightCtx + 0x120, sizeof out.sh);
            ok = true;
        }
        FxCall<HRESULT>(e, kVtEndPass);
    }
    ((void(__thiscall*)(void*))vtbl[2])(fx);
    FxCall<HRESULT>(e, kVtEnd);
    *(void**)kCurEffect = prevEffect;
    *(uintptr_t*)kObjParamsCache = 0;
    return ok;
}

// UG2 ordinary fog from the WORLD effect's FOGCOLOR / FOGON / FOGVALUE value slots (+0x45C / +0x484 / +0x4AC,
// NFS_SDK UG2_PC_RETAIL_FOG_CONTRACT_20260906). The contract doesn't name the base, so both the eEffect and its
// param table are tried; the one whose FogValue.x is 250 wins.
render::ToonFog ReadGameFog() {
    render::ToonFog fog;
    uint8_t* fx = *(uint8_t**)(kEffectTable + 4 * 0);
    if (!fx) return fog;
    uint8_t* bases[2] = {fx, *(uint8_t**)(fx + kFxParams)};
    static int chosen = -1;
    for (int i = 0; i < 2; ++i) {
        uint8_t* b = bases[i];
        if (!b || (chosen >= 0 && chosen != i)) continue;
        const float* v = (const float*)(b + 0x4AC);
        if (std::fabs(v[0] - 250.0f) > 0.01f) continue;
        if (chosen < 0) {
            chosen = i;
            printf("[Uma] fog slots found on %s: on=%08X color=%08X (%.3f %.3f %.3f) value=%.2f %.5f %.3f\n",
                   i ? "param table" : "eEffect", *(uint32_t*)(b + 0x484), *(uint32_t*)(b + 0x45C),
                   ((float*)(b + 0x45C))[0], ((float*)(b + 0x45C))[1], ((float*)(b + 0x45C))[2], v[0], v[1], v[2]);
        }
        fog.on = *(uint32_t*)(b + 0x484) != 0;
        fog.value = D3DXVECTOR4(v[0], v[1], v[2], 0);
        // FOGCOLOR may be a float4 or a packed D3DCOLOR: a float in 0..1 has a recognisable exponent
        const float* cf = (const float*)(b + 0x45C);
        if (cf[0] >= 0 && cf[0] <= 1.0f && cf[1] >= 0 && cf[1] <= 1.0f && cf[2] >= 0 && cf[2] <= 1.0f)
            fog.color = D3DXVECTOR4(cf[0], cf[1], cf[2], 1);
        else {
            uint32_t c = *(uint32_t*)(b + 0x45C);
            fog.color = D3DXVECTOR4(((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, 1);
        }
        return fog;
    }
    static bool warned = false;
    if (!warned) { warned = true; printf("[Uma] fog slots not found (FogValue.x != 250 on both bases): no fog\n"); }
    return fog;
}

bool Underground2::CameraPosition(float out[3]) {
    uintptr_t rt = *(uintptr_t*)kCurRenderTarget;
    if (!rt) return false;
    const int viewId = *(int*)(rt + 4);
    const uint8_t* view = (const uint8_t*)(kEViews + uintptr_t(viewId) * kEViewStride);
    const float* cam = *(const float**)(view + 64);  // camera block: [16..18] position (DrawToon)
    if (!cam) return false;
    out[0] = cam[16]; out[1] = cam[17]; out[2] = cam[18];
    return true;
}

// Forward from the view's view-projection (block at view +0, +128): its w column is the view depth, growing ahead.
// Row-vector (D3DX) w = x m03 + y m13 + z m23 + m33; the column-vector reading is tried too and the one where the
// eye sits at depth ~0 is taken.
bool Underground2::CameraForward(float out[3]) {
    uintptr_t rt = *(uintptr_t*)kCurRenderTarget;
    float eye[3];
    if (!rt || !CameraPosition(eye)) return false;
    const uint8_t* view = (const uint8_t*)(kEViews + uintptr_t(*(int*)(rt + 4)) * kEViewStride);
    const float* blk = *(const float**)view;
    if (!blk) return false;
    const float* vp = blk + 128 / 4;
    const float a[4] = {vp[3], vp[7], vp[11], vp[15]}, b[4] = {vp[12], vp[13], vp[14], vp[15]};
    const float wa = std::fabs(a[0] * eye[0] + a[1] * eye[1] + a[2] * eye[2] + a[3]);
    const float wb = std::fabs(b[0] * eye[0] + b[1] * eye[1] + b[2] * eye[2] + b[3]);
    const float* f = wa <= wb ? a : b;
    const float l = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (l < 1e-6f) return false;
    for (int i = 0; i < 3; ++i) out[i] = f[i] / l;
    return true;
}

bool Underground2::DrawToon(const DrawBatch* batches, int count, const D3DXMATRIX& modelToWorld, bool reflection,
                            bool groundLit) {
    static render::ToonShader toon;
    IDirect3DDevice9* dev = Device();
    uintptr_t rt = *(uintptr_t*)kCurRenderTarget;
    if (!dev || !rt || !toon.Init(dev)) return false;
    const int viewId = *(int*)(rt + 4);
    if (!reflection) g_mainViewId = viewId;  // the debug overlay projects with this view
    uint8_t* view = (uint8_t*)(kEViews + uintptr_t(viewId) * kEViewStride);
    const float* block = *(const float**)view;     // matrix block: +0x80 world->clip
    const float* cam = *(const float**)(view + 64);  // camera block: [16..18] position
    if (!block || !cam) return false;
    D3DXMATRIX toWorld = modelToWorld;
    if (reflection && !g_previewPass) {
        D3DXMATRIX mirror; D3DXMatrixScaling(&mirror, 1, 1, -1);
        mirror._43 = 2.0f * modelToWorld._43;
        toWorld = modelToWorld * mirror;
    }
    // light once per frame (main view); the reflection reuses it
    LightPoint& lp = ClaimLightPoint(D3DXVECTOR3(modelToWorld._41, modelToWorld._42, modelToWorld._43), reflection);
    render::ToonLight& light = lp.light;
    static render::ToonLight captured;
    bool& haveLight = lp.haveLight;
    if (!reflection || !haveLight) {
        D3DXVECTOR3 at(modelToWorld._41, modelToWorld._42, modelToWorld._43 + 1.0f);
        bool ok = CaptureGameLight(dev, at, viewId, captured);
        // a NaN / inf (seen once after quick debug camera switches, Vasya 2026-11-12: modes 3 and 4 went black and
        // stayed so) would poison the eased light for good: skip such a capture, keep the last light
        bool bad = false;
        for (int i = 0; ok && !bad && i < 10; ++i) {
            const D3DXVECTOR4& v = captured.sh[i];
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(v.w)) {
                static int told = 0;
                if (told++ < 5) printf("[Uma] Custom: game light not finite (sh[%d]), last light kept\n", i);
                bad = true;
            }
        }
        if (bad && haveLight) captured = light;  // eases to itself: no change this frame
        else if (bad) ok = false;                // nothing yet: the grey fallback below
        static int logged = 0;
        if (!logged++) printf("[Uma] Custom: game light capture %s, c0=(%.2f %.2f %.2f)\n", ok ? "ok" : "FAILED",
                              light.sh[0].x, light.sh[0].y, light.sh[0].z);
        if (!ok) {  // fallback: grey ambient + sun from above
            memset(captured.sh, 0, sizeof captured.sh);
            captured.sh[0] = D3DXVECTOR4(0.7f, 0.7f, 0.7f, 1); captured.sh[9] = D3DXVECTOR4(0.3f, 0.3f, 0.3f, 0);
        }
        // the light context swaps its nearest point lights as she moves: fade instead of popping
        const float k = haveLight ? 0.08f : 1.0f;
        // a first light is taken as is: x + (c - x) * 1 with garbage x ~1e21 came out 0 in single channels (green /
        // blue Uma with Ug2Online loaded, 2026-11-16)
        if (!haveLight) light = captured;
        else for (int i = 0; i < 10; ++i) light.sh[i] += (captured.sh[i] - light.sh[i]) * k;
        haveLight = true;
    }
    render::ToonLight used = light;
    if (groundLit) {  // the colour the world's baked vertex colour gives the ground under her (SampleGroundLight)
        if (!reflection) { (g_feFrame ? lp.feWanted : lp.wanted) = true; (g_feFrame ? g_feGroundWanted : g_groundWanted) = true; }
        const float s = std::max(0.0f, std::min(1.0f, g_groundStrength));
        const D3DXVECTOR3& gt = lp.tint;
        const float tint[3] = {1 + (gt.x - 1) * s, 1 + (gt.y - 1) * s, 1 + (gt.z - 1) * s};
        for (auto& v : used.sh) { v.x *= tint[0]; v.y *= tint[1]; v.z *= tint[2]; }
    }
    if (!reflection) {  // the light she is drawn with, every 10 s (the green / blue Uma hunt, 2026-11-16)
        static DWORD lastLog = 0;
        const DWORD now = GetTickCount();
        if (now - lastLog > 10000) {
            lastLog = now;
            const render::ToonFog f = ReadGameFog();
            printf("[Uma] light check: sh0=(%.2f %.2f %.2f) sh9=(%.2f %.2f %.2f) ground tint=(%.2f %.2f %.2f)%s fog %s\n",
                   used.sh[0].x, used.sh[0].y, used.sh[0].z, used.sh[9].x, used.sh[9].y, used.sh[9].z,
                   lp.tint.x, lp.tint.y, lp.tint.z, groundLit ? "" : " (off)", f.on ? "on" : "off");
        }
    }
    toon.Draw(dev, batches, count, toWorld, *(const D3DXMATRIX*)(block + 32), D3DXVECTOR3(cam[16], cam[17], cam[18]),
              D3DXVECTOR3(0, 0, 1) /* UG2 world is Z up */, used, g_outlineWidth,
              // hull front faces: CCW in the main view (confirmed in game), the mirror flips the winding
              reflection && !g_previewPass ? D3DCULL_CW : D3DCULL_CCW, ReadGameFog());
    return true;
}

// Depth of field (NIS): the game blends sharp/blurred by back-buffer alpha = focus factor, written by pass 1 of the
// world / worldbone / car effects, which the flush (sub_5CF420) runs only when DOF is on (byte_8707CD) in the main
// view (current render target's first field 0). Our draws run pass 0 (toon: none of the game's), leaving alpha 1 =
// fully blurred (Vasya 2026-11-09). After drawing her, run the WORLD effect's pass 1 over her opaque batches.
constexpr uintptr_t kDofOn = 0x008707CD;
bool g_dofAlphaPass;

// The alpha pass can't rely on matching her depth: the game's vertex shader and ours round it differently, so a
// depth-tested pass reached only part of her pixels -> blotches of blur that moved with the camera (Vasya
// 2026-11-09). Instead the main draw marks her pixels in stencil (bit 0x80), the alpha pass ignores depth and writes
// only on marked pixels, zeroing the mark as it goes (nothing left for the game).
bool g_dofStencil, g_dofMark;

void Underground2::DrawBatches(const DrawBatch* batches, int count, const D3DXMATRIX& modelToWorld,
                               RenderMode mode, bool reflection) {
    IDirect3DDevice9* dev = Device();
    uintptr_t rt = *(uintptr_t*)kCurRenderTarget;
    const bool dof = dev && !reflection && *(uint8_t*)kDofOn && rt && *(int*)rt == 0;
    bool stencil = false;
    if (dof) {
        IDirect3DSurface9* ds = nullptr;
        D3DSURFACE_DESC d{};
        if (SUCCEEDED(dev->GetDepthStencilSurface(&ds)) && ds) {
            ds->GetDesc(&d);
            ds->Release();
            stencil = d.Format == D3DFMT_D24S8 || d.Format == D3DFMT_D24X4S4 || d.Format == D3DFMT_D24FS8 ||
                      d.Format == D3DFMT_D15S1;
        }
        static int told = -1;
        if (told != int(stencil)) { told = stencil; printf("[Uma] DOF: depth format %d, stencil %s\n", int(d.Format), stencil ? "yes" : "no (depth-tested fallback)"); }
    }
    DWORD sEn = 0, sFunc = 0, sRef = 0, sMask = 0, sWMask = 0, sPass = 0, sFail = 0, sZFail = 0;
    if (stencil) {
        dev->GetRenderState(D3DRS_STENCILENABLE, &sEn); dev->GetRenderState(D3DRS_STENCILFUNC, &sFunc);
        dev->GetRenderState(D3DRS_STENCILREF, &sRef); dev->GetRenderState(D3DRS_STENCILMASK, &sMask);
        dev->GetRenderState(D3DRS_STENCILWRITEMASK, &sWMask); dev->GetRenderState(D3DRS_STENCILPASS, &sPass);
        dev->GetRenderState(D3DRS_STENCILFAIL, &sFail); dev->GetRenderState(D3DRS_STENCILZFAIL, &sZFail);
        dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
        dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
        dev->SetRenderState(D3DRS_STENCILREF, 0x80);
        dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0x80);
        dev->SetRenderState(D3DRS_STENCILMASK, 0x80);
        dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
        dev->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
        dev->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
    }
    g_dofMark = stencil;
    DrawBatchesPass(batches, count, modelToWorld, mode, reflection);
    g_dofMark = false;
    if (dof) {
        if (stencil) {
            dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);  // the toon shader / effect may have changed it
            dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
            dev->SetRenderState(D3DRS_STENCILREF, 0x80);
            dev->SetRenderState(D3DRS_STENCILMASK, 0x80);
            dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0x80);
            dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_ZERO);
        }
        g_dofAlphaPass = true;
        g_dofStencil = stencil;
        DrawBatchesPass(batches, count, modelToWorld, RenderMode::GameUnlit, false);
        g_dofAlphaPass = g_dofStencil = false;
    }
    if (stencil) {
        dev->SetRenderState(D3DRS_STENCILENABLE, sEn); dev->SetRenderState(D3DRS_STENCILFUNC, sFunc);
        dev->SetRenderState(D3DRS_STENCILREF, sRef); dev->SetRenderState(D3DRS_STENCILMASK, sMask);
        dev->SetRenderState(D3DRS_STENCILWRITEMASK, sWMask); dev->SetRenderState(D3DRS_STENCILPASS, sPass);
        dev->SetRenderState(D3DRS_STENCILFAIL, sFail); dev->SetRenderState(D3DRS_STENCILZFAIL, sZFail);
    }
}


void Underground2::DrawBatchesPass(const DrawBatch* batches, int count, const D3DXMATRIX& modelToWorld,
                                   RenderMode mode, bool reflection) {
    if ((mode == RenderMode::Custom || mode == RenderMode::GroundLit) &&
        DrawToon(batches, count, modelToWorld, reflection, mode == RenderMode::GroundLit)) return;
    const bool lit = mode == RenderMode::GameLit;
    IDirect3DDevice9* dev = Device();
    uint8_t* fx = *(uint8_t**)(kEffectTable + 4 * (lit ? kBoneEffect : 0));
    uintptr_t rt = *(uintptr_t*)kCurRenderTarget;
    if (!dev || !fx || !rt) return;
    void* e = *(void**)(fx + kFxEffect);
    uint8_t* params = *(uint8_t**)(fx + kFxParams);
    if (!e || !params) return;
    EnsureDecls(dev);
    void** vtbl = *(void***)fx;
    auto fxStart = (void(__thiscall*)(void*))vtbl[1];
    auto fxEnd = (void(__thiscall*)(void*))vtbl[2];
    auto setObjectParams = (void(__cdecl*)(const D3DXMATRIX*, int))kSetObjectParams;
    const int viewId = *(int*)(rt + 4);
    if (!reflection) g_mainViewId = viewId;  // the debug overlay projects with this view

    DWORD sZE, sZF, sZW, sCull, sAB, sSrc, sDst;
    dev->GetRenderState(D3DRS_ZENABLE, &sZE); dev->GetRenderState(D3DRS_ZFUNC, &sZF);
    dev->GetRenderState(D3DRS_ZWRITEENABLE, &sZW); dev->GetRenderState(D3DRS_CULLMODE, &sCull);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &sAB); dev->GetRenderState(D3DRS_SRCBLEND, &sSrc);
    dev->GetRenderState(D3DRS_DESTBLEND, &sDst);
    IDirect3DVertexDeclaration9* savedDecl = nullptr; dev->GetVertexDeclaration(&savedDecl);

    void* prevEffect = *(void**)kCurEffect;
    *(void**)kCurEffect = fx;
    fxStart(fx);
    dev->SetVertexDeclaration(lit ? g_boneDecl : g_worldDecl);
    UINT passes = 0;
    const UINT pass = g_dofAlphaPass ? 1 : 0;
    if (SUCCEEDED(FxCall<HRESULT>(e, kVtBegin, &passes, (DWORD)0)) && passes > pass) {
        static bool told = false;
        if (g_dofAlphaPass && !told) { told = true; printf("[Uma] DOF focus alpha pass (world effect has %u passes)\n", passes); }
        FxCall<HRESULT>(e, kVtBeginPass, pass);
        // The reflection view is the normal camera looking at geometry mirrored below the road (BBFM):
        // mirror across the horizontal plane at the character's feet.
        D3DXMATRIX toWorld = modelToWorld;
        if (reflection && !g_previewPass) {
            D3DXMATRIX mirror; D3DXMatrixScaling(&mirror, 1, 1, -1);
            mirror._43 = 2.0f * modelToWorld._43;
            toWorld = modelToWorld * mirror;
        }
        *(uintptr_t*)kObjParamsCache = 0;
        setObjectParams(&toWorld, viewId);
        if (D3DXHANDLE h = *(D3DXHANDLE*)(params + kHTextureOffset)) {
            static const D3DXVECTOR4 zero(0, 0, 0, 0);
            FxCall<HRESULT>(e, kVtSetVector, h, &zero);
        }
        if (lit) {
            auto H = [&](int off) { return *(D3DXHANDLE*)(params + off); };
            static D3DXMATRIX palette[16];
            static bool init = false;
            if (!init) { for (auto& p : palette) D3DXMatrixIdentity(&p); init = true; }
            if (H(kHBlendMatrices)) FxCall<HRESULT>(e, kVtSetMatrixArray, H(kHBlendMatrices), (const D3DXMATRIX*)palette, (UINT)16);
            uintptr_t block = *(uintptr_t*)(kEViews + uintptr_t(viewId) * kEViewStride);
            if (block && H(kHWorldViewProj)) {  // setObjectParams sets WVP only for some effects
                D3DXMATRIX wvp = toWorld * *(const D3DXMATRIX*)(block + 0x80);
                FxCall<HRESULT>(e, kVtSetMatrix, H(kHWorldViewProj), &wvp);
            }
            static const D3DXVECTOR4 one(1, 1, 1, 1), zero(0, 0, 0, 0);
            if (H(kHDiffuseMin)) FxCall<HRESULT>(e, kVtSetVector, H(kHDiffuseMin), &one);
            if (H(kHDiffuseRange)) FxCall<HRESULT>(e, kVtSetVector, H(kHDiffuseRange), &zero);
            // lights at her chest; the reflection is lit like the original
            D3DXVECTOR3 at(modelToWorld._41, modelToWorld._42, modelToWorld._43 + 1.0f);
            static int logged = 0;
            bool ok = ApplyGameLight(at, viewId);
            if (!logged++) printf("[Uma] GameLit: game light context %s\n", ok ? "ok" : "FAILED");
        }
        D3DXHANDLE hDiffuse = *(D3DXHANDLE*)(params + kHDiffuseMap);
        dev->SetRenderState(D3DRS_ZENABLE, TRUE);
        dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);  // TODO: pick the right winding once seen in game
        for (int pass = 0; pass < 2; ++pass) {               // opaque first, then blended overlays (cheek)
            for (int i = 0; i < count; ++i) {
                const DrawBatch& b = batches[i];
                if ((b.blendOver || b.alpha) != (pass == 1)) continue;
                if ((b.blendOver || b.alpha) && g_dofAlphaPass) continue;  // the face under the blush already wrote its alpha
                if (g_dofAlphaPass) {
                    // focus alpha only: with colour on, this second copy of her z-fought the toon draw (different
                    // vertex shaders round depth differently), "a blurry and a sharp model" growing with distance
                    // (Vasya 2026-11-09)
                    dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALPHA);
                    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
                    dev->SetRenderState(D3DRS_ZFUNC, g_dofStencil ? D3DCMP_ALWAYS : D3DCMP_LESSEQUAL);
                    if (g_dofStencil) {
                        dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
                        dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
                        dev->SetRenderState(D3DRS_STENCILREF, 0x80);
                        dev->SetRenderState(D3DRS_STENCILMASK, 0x80);
                        dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0x80);
                        dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_ZERO);
                    }
                } else if (g_dofMark) {  // game effects (modes 1, 2) may reset stencil at BeginPass: mark again
                    dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
                    dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
                    dev->SetRenderState(D3DRS_STENCILREF, 0x80);
                    dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0x80);
                    dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
                    const float bias = -0.00002f;  // toward the camera: lands on her own toon depth despite rounding
                    dev->SetRenderState(D3DRS_DEPTHBIAS, *(const DWORD*)&bias);
                }
                if (b.blendOver && lit) continue;  // worldbone lights the blush grey -> dark patches; drawn unlit below
                dev->SetRenderState(D3DRS_ALPHABLENDENABLE, b.blendOver || b.alpha);
                dev->SetRenderState(D3DRS_ZWRITEENABLE, !b.blendOver && !b.alpha && !g_dofAlphaPass);
                if (b.alpha) {  // glasses lenses: blended by the texture's alpha (session 19)
                    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
                    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
                }
                if (b.blendOver) {
                    // cheek blush: opaque near-white tint multiplied over the face (white = no change)
                    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
                    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
                }
                if (hDiffuse) FxCall<HRESULT>(e, kVtSetTexture, hDiffuse, (IDirect3DBaseTexture9*)b.texture);
                FxCall<HRESULT>(e, kVtCommit);
                dev->SetStreamSource(0, b.vb, 0, b.stride);
                dev->SetIndices(b.ib);
                dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, b.vertexCount, b.indexStart, b.triCount);
            }
        }
        FxCall<HRESULT>(e, kVtEndPass);
        if (g_dofAlphaPass) { dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF); dev->SetRenderState(D3DRS_DEPTHBIAS, 0); }
    }
    fxEnd(fx);
    FxCall<HRESULT>(e, kVtEnd);
    *(void**)kCurEffect = prevEffect;
    *(uintptr_t*)kObjParamsCache = 0;

    dev->SetVertexDeclaration(savedDecl); if (savedDecl) savedDecl->Release();
    dev->SetRenderState(D3DRS_ZENABLE, sZE); dev->SetRenderState(D3DRS_ZFUNC, sZF);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, sZW); dev->SetRenderState(D3DRS_CULLMODE, sCull);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, sAB); dev->SetRenderState(D3DRS_SRCBLEND, sSrc);
    dev->SetRenderState(D3DRS_DESTBLEND, sDst);

    // multiplied overlays (cheek blush) are never lit: in GameLit draw them through the unlit world effect
    if (lit) {
        DrawBatch overlays[8]; int n = 0;
        for (int i = 0; i < count && n < 8; ++i) if (batches[i].blendOver) overlays[n++] = batches[i];
        if (n) DrawBatchesPass(overlays, n, modelToWorld, RenderMode::GameUnlit, reflection);
    }
}

// The player's controls from the game's own joy events (session 19, IDA): RealDriver::AddJoyHandlers 0x41E060
// registers 143/144 steer (byte, 0x80 centre, steer = (v - 128) * -1/128), 145-147 throttle, 148-150 brake,
// 151/152 reverse (bytes, x 1/255); Player::SetInputMode 0x605C70 registers 163/164 nitrous. Each port keeps a list
// of nodes (head 0x8655A0 + 456 * port; node +0 next, +4 prev, +8 event, +0x10 fn, +0x14 ctx); AddJoyHandler 0x579410
// appends, RemoveJoyHandler 0x57C330 frees the FIRST node of that event. With the car's input off we add our own
// nodes. Ours must stay behind the game's: the game removes the first node of an event when it takes its handler
// away, so a node of ours in front would be freed instead and the game's left behind (duplicates fill the pool).
namespace {
constexpr uintptr_t kJoyPorts = 0x008655A0, kAddJoyHandler = 0x00579410, kRemoveJoyHandler = 0x0057C330;
constexpr int kJoyPortSize = 456, kPlayerPort = 0x08;  // Player +0x08 joystick port
const int kOurEvents[] = {143, 144, 145, 146, 147, 148, 149, 150, 151, 152, 163, 164};
volatile uint8_t g_joy[32];  // value per event - 140
void __cdecl OurJoyHandler(int, int event, uint8_t value, void*) {
    if (event < 140 || event >= 172) return;
    g_joy[event - 140] = value;
    if (event == 143) g_joy[144 - 140] = 0x80;  // as JoyHandler_Steer 0x407750: the other steer source centres
    if (event == 144) g_joy[143 - 140] = 0x80;
}
using JoyFn = void(__cdecl*)(int, int, uint8_t, void*);
// Our node for `event` behind the game's (or none of ours): move a node of ours in front to the list head and let
// RemoveJoyHandler free it, then append a fresh one.
void KeepOurJoyHandlers(int port) {
    if (port < 0 || port > 3) return;
    auto* head = (uintptr_t*)(kJoyPorts + kJoyPortSize * port);
    for (int e : kOurEvents) {
        uintptr_t ours = 0;
        bool gameAfter = false;
        for (uintptr_t n = head[0]; n && n != (uintptr_t)head; n = *(uintptr_t*)n) {
            if (*(int*)(n + 8) != e) continue;
            if (*(uintptr_t*)(n + 0x10) == (uintptr_t)&OurJoyHandler) ours = n;
            else if (ours) gameAfter = true;
        }
        if (ours && gameAfter) {
            auto* node = (uintptr_t*)ours;  // unlink, put first, free through the game
            *(uintptr_t*)node[1] = node[0];
            ((uintptr_t*)node[0])[1] = node[1];
            node[0] = head[0];
            node[1] = (uintptr_t)head;
            ((uintptr_t*)head[0])[1] = ours;
            head[0] = ours;
            ((void(__cdecl*)(int, int))kRemoveJoyHandler)(port, e);
            ours = 0;
        }
        if (!ours) {
            g_joy[e - 140] = e == 143 || e == 144 ? 0x80 : 0;
            ((void(__cdecl*)(int, int, JoyFn, void*))kAddJoyHandler)(port, e, &OurJoyHandler, nullptr);
        }
    }
}
int g_joyPort = -1;
}  // namespace

bool Underground2::PlayerControls(DriverControls& out) {
    if (g_joyPort < 0) return false;
    auto v = [](int e) { return g_joy[e - 140]; };
    out.throttle = std::max({v(145), v(146), v(147)}) / 255.0f;
    out.brake = std::max({v(148), v(149), v(150), v(151), v(152)}) / 255.0f;
    const uint8_t s = v(143) != 0x80 ? v(143) : v(144);
    out.steer = s == 0xFF ? -1.0f : (s - 128) * -(1.0f / 128);
    out.nitro = v(163) || v(164);  // any non-zero = pressed (RacingJoyHandler 0x602BD0)
    return true;
}

void Underground2::SetPlayerDrivingInput(bool enabled) {
    uintptr_t car = PlayerCar();
    uintptr_t in = car ? *(uintptr_t*)(car + kCarInput) : 0;
    if (!in) return;
    if (!enabled) {  // before the game's handlers go: ours must be behind them first
        g_joyPort = *(int*)(*(uintptr_t*)kPlayersByIndex + kPlayerPort);
        KeepOurJoyHandlers(g_joyPort);
    }
    auto fn = *(void(__thiscall**)(uintptr_t))(*(uintptr_t*)in + (enabled ? 20 : 24));
    fn(in);
}

void Underground2::SetPlayerCarVisible(bool visible) {
    if (uintptr_t car = PlayerCar()) *(uint8_t*)(car + kCarRendering) = visible ? 1 : 0;
}

// ---- Studio car (session 33): the player's stock car as a studio object ----
// The way NFSMWBlenderRenderer drives UG2's player car (its HANDOFF.md "Player car", proven in game): control mode 0
// (Car::SetControlMode 0x5EBA30: no input / AI), collisions off (collision body car+0x3C, +0x17 = 1), null mover
// (SetMovementMode 0x5F46A0 (0)), Car::ResetToPosition 0x5FBD60 when taken, then every world step (paused too) the
// place / rows / heading / front steer (int16 BAM, + left) / wheel angles written and the drawn matrices rebuilt
// (CarState = car+0x40: CalculateGeometryPosition 0x592400 (0), CalculateGeometryMatrix 0x592460). Wheels in the
// CarTypeInfo (car+0x0C) at +0x120, stride 0x30: x forward, y left, z, radius +0x10. Suspension float[4] car+0x380.
namespace {
constexpr int kScPos = 0x60, kScVel = 0x70, kScFwd = 0x90, kScSide = 0xA0, kScUp = 0xB0, kScAngVel = 0x110;
constexpr int kScSpinRate = 0x330, kScSpin = 0x340, kScHeading = 0x40C, kScSteer = 0x40E, kScSusp = 0x380;
constexpr int kScControl = 0x24, kScMoveMode = 0x28, kScCollision = 0x3C, kScState = 0x40, kScType = 0x0C;
struct StudioCarState {
    bool want = false; Game::StudioCarPose pose;     // what the studio asks for
    uintptr_t car = 0;                               // the car taken (0 = none)
    float sideSign = 1;
    float homePos[3] = {}; uint16_t homeHeading = 0;  // where it was taken: it goes back there
} g_sc;
float ScGround(uintptr_t car) {  // the car's origin over the ground: mean (radius - wheel z)
    const uintptr_t ti = *(uintptr_t*)(car + kScType);
    if (!ti) return 0;
    float g = 0;
    for (int w = 0; w < 4; ++w) { const float* e = (const float*)(ti + 0x120 + 0x30 * w); g += e[4] - e[2]; }
    return g * 0.25f;
}
// The drawn model's origin is not the physics position: CarState::CalculateGeometryPosition 0x592400 (this = car+0x40)
// sets geometry pos (car+0x50) = pos (car+0x60) - rows (car+0x90) x the vector *(float**)(car+0x40) (row vector:
// v.x * fwd + v.y * side + v.z * up; the centre of mass, presumably). The wheels and the ground offset are the model's.
// Session 33, Vasya: the studio's handles sat ahead of / above the wheels by exactly that.
void ScCmOffset(uintptr_t car, const float fwd[3], const float side[3], const float up[3], float out[3]) {
    out[0] = out[1] = out[2] = 0;
    const float* v = *(const float**)(car + kScState);
    if (!v) return;
    for (int k = 0; k < 3; ++k) out[k] = v[0] * fwd[k] + v[1] * side[k] + v[2] * up[k];
}
bool ScIsStock(uintptr_t car) {
    const uintptr_t ti = car ? *(uintptr_t*)(car + kScType) : 0;
    return ti && !IsSlotType(*(int*)(ti + 0x840));
}
void ScSetMode(uintptr_t fn, uintptr_t car, int mode) { reinterpret_cast<void(__thiscall*)(uintptr_t, int)>(fn)(car, mode); }
void ScRelease() {
    const uintptr_t car = g_sc.car;
    g_sc.car = 0;
    if (!car || car != PlayerCar()) return;  // a new race freed the old car: not touched
    if (uintptr_t body = *(uintptr_t*)(car + kScCollision)) *(uint8_t*)(body + 0x17) = 0;
    *(int16_t*)(car + kScSteer) = 0;
    memset((void*)(car + kScSusp), 0, 16);
    float p[3] = {g_sc.homePos[0], g_sc.homePos[1], g_sc.homePos[2]};
    reinterpret_cast<void(__thiscall*)(uintptr_t, float*, float, unsigned, bool)>(0x005FBD60)(car, p, 0.0f, g_sc.homeHeading, false);
    ScSetMode(0x005EBA30, car, 1);  // the player's input
    ScSetMode(0x005F46A0, car, 1);  // physics
    printf("[Uma] studio car given back to the game\n");
}
// once per world step (paused: dt 0), after the game's own: what is drawn is the studio's pose
// the pose written into a taken car (control 0, collisions off, null mover); at = the model origin (ground point +
// ground height along up). Every world step, paused too. Shared by the player's car and borrowed traffic cars
void PoseCar(uintptr_t car, const Game::StudioCarPose& c, float sideSign, float at[3]) {
    const float* f = c.rot; const float* up = c.rot + 6;
    const uint16_t heading = uint16_t(int(std::atan2(f[1], f[0]) * (32768.0f / 3.14159265f)));
    float* pos = (float*)(car + kScPos);
    if (uintptr_t body = *(uintptr_t*)(car + kScCollision)) *(uint8_t*)(body + 0x17) = 1;
    if (*(int*)(car + kScMoveMode) != 0) ScSetMode(0x005F46A0, car, 0);
    {   // at = where the model's origin goes; the physics position is that + the rows x the centre-of-mass vector
        const float sd[3] = {c.rot[3] * sideSign, c.rot[4] * sideSign, c.rot[5] * sideSign};
        float cm[3]; ScCmOffset(car, f, sd, up, cm);
        for (int k = 0; k < 3; ++k) at[k] += cm[k];
    }
    memcpy(pos, at, 12);
    memset((void*)(car + kScVel), 0, 12); memset((void*)(car + kScAngVel), 0, 12);
    const float left[3] = {c.rot[3], c.rot[4], c.rot[5]};
    const float side[3] = {left[0] * sideSign, left[1] * sideSign, left[2] * sideSign};
    // (the game's side row = sideSign * (up x fwd), and up x fwd = left)
    memcpy((void*)(car + kScFwd), f, 12); memcpy((void*)(car + kScSide), side, 12); memcpy((void*)(car + kScUp), up, 12);
    *(uint16_t*)(car + kScHeading) = heading;
    *(int16_t*)(car + kScSteer) = int16_t(int(std::max(-60.0f, std::min(60.0f, c.steer)) * (32768.0f / 180.0f)));
    for (int w = 0; w < 4; ++w) { ((float*)(car + kScSpinRate))[w] = 0; ((float*)(car + kScSpin))[w] = c.spin * 0.0174533f; }
    memcpy((void*)(car + kScSusp), c.susp, 16);
    const uintptr_t state = car + kScState;
    reinterpret_cast<void(__thiscall*)(uintptr_t, int)>(0x00592400)(state, 0);
    reinterpret_cast<void(__thiscall*)(uintptr_t)>(0x00592460)(state);
    // free wheel moves (session 33): CarState::CalculateWheelMatrices 0x5923E0 (thiscall state) builds wheel i's two
    // matrices from its CarTypeInfo place + height (+832), roll (+768) and front steer (+974): state +240 + 64 i (rolling)
    // and +496 + 64 i (not rolling, e.g. the brake), car space, row vectors (translation at [12..14]). Rebuilt here, then
    // each wheel slid forward / left by the studio's offset
    reinterpret_cast<void(__thiscall*)(uintptr_t)>(0x005923E0)(state);
    for (int w = 0; w < 4; ++w)
        for (int m : {240, 496}) {
            float* M = (float*)(state + m + 64 * w);
            M[12] += c.slide[w][0]; M[13] += c.slide[w][1];
        }
    *(uint8_t*)(car + kCarRendering) = 1;
}
void ApplyStudioCar() {
    if (!g_sc.want) { if (g_sc.car) ScRelease(); return; }
    const uintptr_t car = PlayerCar();
    if (g_sc.car && g_sc.car != car) g_sc.car = 0;  // another car now (a new race): the old one is gone
    if (!car || !ScIsStock(car)) return;
    const Game::StudioCarPose& c = g_sc.pose;
    float* pos = (float*)(car + kScPos);
    const float* f = c.rot; const float* up = c.rot + 6;
    const uint16_t heading = uint16_t(int(std::atan2(f[1], f[0]) * (32768.0f / 3.14159265f)));
    const float ground = ScGround(car);
    float at[3] = {c.pos[0] + up[0] * ground, c.pos[1] + up[1] * ground, c.pos[2] + up[2] * ground};
    if (!g_sc.car) {  // taken now
        const float* gu = (const float*)(car + kScUp); const float* gf = (const float*)(car + kScFwd); const float* gs = (const float*)(car + kScSide);
        const float cr[3] = {gu[1] * gf[2] - gu[2] * gf[1], gu[2] * gf[0] - gu[0] * gf[2], gu[0] * gf[1] - gu[1] * gf[0]};
        g_sc.sideSign = cr[0] * gs[0] + cr[1] * gs[1] + cr[2] * gs[2] < 0 ? -1.0f : 1.0f;
        memcpy(g_sc.homePos, pos, 12); g_sc.homeHeading = *(uint16_t*)(car + kScHeading);
        ScSetMode(0x005EBA30, car, 0);
        reinterpret_cast<void(__thiscall*)(uintptr_t, float*, float, unsigned, bool)>(0x005FBD60)(car, at, 0.0f, heading, false);
        g_sc.car = car;
        printf("[Uma] studio car %08X taken (%s)\n", unsigned(car), (const char*)*(uintptr_t*)(car + kScType));
    }
    PoseCar(car, c, g_sc.sideSign, at);
}
}  // namespace

// ---- the studio car's outline (session 33, after Ug2 New Ctk livelink_stream/asi/ll_select.h) ----
// eViewPlatInterface::Render 0x5C5930 (thiscall view, model, matrix, 3 more; prologue 83 EC 20 53 55: 5 bytes) queues
// every part the game draws; model +12 = its eSolid (name at +164, "<CAR>_..."). For the main view (eGetView(1) =
// 0x832E50) the parts named after the studio car's model are kept with their world matrices; the outline draws them
// again from their own buffers (eSolid -> S: meshes +0x10 count / +0x14 records of 60 bytes (+12 index count, +52 index
// pointer), +0x18 index base, +0x20 IB, +0x2C VB, +0x30 vertex bytes, +0x34 vertex count).
namespace {
uint8_t* Detour(uintptr_t at, const uint8_t* expect, int n, void* hook, const char* what);  // (below)
uint8_t* g_renderTramp = nullptr;
bool g_carOutline = false;
const void* g_outlineCri = nullptr;  // the outlined car's render info (SetStudioCarOutline, from the target)
int g_outlineTarget = 0;             // 0 = the player's car, else an added car's handle
struct CarPart { uintptr_t es; float m[16]; };
std::vector<CarPart> g_carParts;
char g_carPrefix[32] = {};
int __fastcall Hook_ViewRender(void* view, void*, uintptr_t model, float* mat, int a4, int a5, int a6) {
    // the parts queued while the outlined car's Render runs (main view in the world; the menus draw theirs once)
    if (g_carOutline && g_outlineCri && g_drawCri == g_outlineCri && model && mat && g_carParts.size() < 256 &&
        (uintptr_t(view) == 0x00832E50 || *(int*)0x008654A4 == 3)) {
        __try {
            const uintptr_t es = *(uintptr_t*)(model + 12);
            if (es) {
                CarPart cp; cp.es = es; memcpy(cp.m, mat, 64);
                g_carParts.push_back(cp);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return reinterpret_cast<int(__thiscall*)(void*, uintptr_t, float*, int, int, int)>(g_renderTramp)(view, model, mat, a4, a5, a6);
}
void ClearStudioCarParts() { g_carParts.clear(); }
}  // namespace
namespace { const void* StudioCarCri(int handle); }  // (below, with the studio cars by model)
void Underground2::SetStudioCarOutlineTarget(int handle) { g_outlineTarget = handle; }
void Underground2::SetStudioCarOutline(bool want) {
    g_carOutline = want;
    g_outlineCri = want ? StudioCarCri(g_outlineTarget) : nullptr;
    if (!want) { g_carParts.clear(); return; }
    static bool tried = false;
    if (tried) return;
    tried = true;
    static const uint8_t pro[5] = {0x83, 0xEC, 0x20, 0x53, 0x55};
    g_renderTramp = Detour(0x005C5930, pro, 5, (void*)&Hook_ViewRender, "view render (car outline)");
    printf("[Uma] studio car outline: view render hook %s\n", g_renderTramp ? "on" : "NOT hooked (another mod?)");
    if (!g_renderTramp) g_carOutline = false;
}
bool Underground2::StudioCarParts(std::vector<DrawBatch>& batches, std::vector<D3DXMATRIX>& worlds) {
    batches.clear(); worlds.clear();
    if (!g_carOutline || !g_renderTramp) return false;
    for (const CarPart& cp : g_carParts) {
        __try {
            const uint8_t* S = *(const uint8_t* const*)cp.es;
            if (!S) continue;
            const uint32_t nmesh = *(const uint32_t*)(S + 0x10), nv = *(const uint32_t*)(S + 0x34), vbytes = *(const uint32_t*)(S + 0x30);
            const uint8_t* meshes = *(const uint8_t* const*)(S + 0x14);
            const uintptr_t idx = *(const uintptr_t*)(S + 0x18);
            auto* ib = *(IDirect3DIndexBuffer9* const*)(S + 0x20);
            auto* vb = *(IDirect3DVertexBuffer9* const*)(S + 0x2C);
            if (!nmesh || nmesh > 4096 || !nv || !vb || !ib || !meshes) continue;
            for (uint32_t m = 0; m < nmesh; ++m) {
                const uint8_t* r = meshes + 60 * m;
                const uint32_t cnt = *(const uint32_t*)(r + 12); const uintptr_t p = *(const uintptr_t*)(r + 52);
                if (cnt < 3 || p < idx) continue;
                DrawBatch b{};
                b.vb = vb; b.ib = ib; b.stride = vbytes / nv; b.vertexCount = nv; b.indexStart = UINT((p - idx) >> 1); b.triCount = cnt / 3;
                batches.push_back(b);
                worlds.push_back(D3DXMATRIX(cp.m));
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return !batches.empty();
}
namespace { bool FeStudioCarInfo(Game::StudioCarData& out); }  // (below, with the studio cars by model)
bool Underground2::StudioCarInfo(StudioCarData& out) {
    if (*(int*)kGameFlowManager == 3) return FeStudioCarInfo(out);  // the menus: the garage's car (session 34)
    const uintptr_t car = PlayerCar();
    if (!ScIsStock(car)) return false;
    const uintptr_t ti = *(uintptr_t*)(car + kScType);
    out.type = (const char*)ti;  // the record starts with its name
    strncpy_s(g_carPrefix, out.type.c_str(), _TRUNCATE);
    for (int w = 0; w < 4; ++w) {
        const float* e = (const float*)(ti + 0x120 + 0x30 * w);
        out.wheel[w][0] = e[0]; out.wheel[w][1] = e[1]; out.wheel[w][2] = e[2]; out.wheel[w][3] = e[4];
    }
    out.ground = ScGround(car);
    StudioCarPose& p = out.now;
    const float* pos = (const float*)(car + kScPos); const float* up = (const float*)(car + kScUp); const float* f = (const float*)(car + kScFwd);
    float cm[3]; ScCmOffset(car, f, (const float*)(car + kScSide), up, cm);  // the model's origin = pos - this
    for (int i = 0; i < 3; ++i) { p.pos[i] = pos[i] - cm[i] - up[i] * out.ground; p.rot[i] = f[i]; p.rot[6 + i] = up[i]; }
    p.rot[3] = up[1] * f[2] - up[2] * f[1]; p.rot[4] = up[2] * f[0] - up[0] * f[2]; p.rot[5] = up[0] * f[1] - up[1] * f[0];  // left = up x fwd
    p.steer = *(const int16_t*)(car + kScSteer) * (180.0f / 32768.0f);
    p.spin = ((const float*)(car + kScSpin))[0] * 57.29578f;
    memcpy(p.susp, (const void*)(car + kScSusp), 16);
    return true;
}
void Underground2::StudioCarSet(const StudioCarPose* pose) {
    g_sc.want = pose != nullptr;
    if (pose) g_sc.pose = *pose;
}

// ---- Studio cars by model (session 34): borrowed traffic cars ----
// UG2 makes Car objects only at race setup (RaceCoordinator::InitCars 0x6065B0 -> CreateRaceCar 0x606480). Drawing a car
// with no Car (the garage's CarRenderInfo, car = 0) loaded but faulted in CarRenderInfo::Render (Unlimiter hooks much of
// it; Vasya: too much to redo - skin slots, light textures). So a studio car is a traffic Car of the world (DriverInfo
// type 3), taken like the player's car (PoseCar: control 0, collisions off, null mover) and switched to the chosen
// model the way Ug2Online's ghosts are (ghost.cpp): stock RideInfo (RidePhysicsInfo ctor 0x40C910, RideInfo::Init
// 0x610270 (type, -1, 0, 0), SetStockParts 0x637040 (0) - what StreamingTrafficCarManager::Init makes for traffic),
// CarLoader::Load 0x63BC70 (TheCarLoader 0x8A3288; ride, 0, 0) -> handle into RideInfo+0x8E8, BeginLoading 0x63BCD0,
// IsLoaded 0x61CA10 + the loader idle 0.5 s (+0x14 == 0), then Car::ChangeCarType 0x601110 (car, ride) and
// DriverInfo+0x8F8 = the handle. The shared part pack headers are open around the load (sub_57F030 modes 1, 4 / 3, 2)
// unless the game has them open. Given back: ChangeCarType to a copy of its own RideInfo (RideInfo::operator= 0x413440),
// its handle, control and mover back; ours unloaded (0x63AE00). The traffic teleporter must not take it meanwhile:
// TrafficTeleporter::DoTimestep's call 0x42FA8D of CanWeTeleportThisCar 0x417BB0 says no for it (Ug2Online traffic.cpp).
namespace {
constexpr uintptr_t kTheCarLoader = 0x008A3288, kSharedPackNames = 0x0086658C, kSolidPackLoader = 0x0082DBC8;
constexpr uintptr_t kWorldPtr = 0x00890080;  // World*: +0x10 car count, +0x1C Car* [count] (inline)
constexpr int kRideBytes = 0x900, kRideLoadHandle = 0x8E8, kDiLoadHandle = 0x8F8, kCarRideInfo = 0x10, kCarDriverInfo = 0x14;
struct SpawnedCar {
    int handle = 0, type = -1;
    int skin = 5;                              // its own composite skin slot (session 35)
    uint32_t record = 0; int recFilter = 0;     // a player car record (session 35): its handle, filter (2 / 4 / 8); 0 = stock model
    alignas(16) uint8_t ride[kRideBytes];      // the chosen model's RideInfo (the car points at it while borrowed)
    alignas(16) uint8_t home[kRideBytes];      // the traffic car's own, given back
    int load = 0;                              // our CarLoader handle (0 = not asked yet)
    bool failed = false, posed = false, saidNoCar = false;
    DWORD asked = 0, idleSince = 0;
    uintptr_t car = 0, world = 0;              // the borrowed traffic car (0 = none yet) and its world
    int homeLoad = 0, homeControl = 1, homeMove = 1, homeType = 3;  // homeType: its driver type (3 traffic, 2 a wandering racer)
    float homePos[3] = {}; uint16_t homeHeading = 0;  // where it was borrowed: it goes back there (Vasya: undo left it)
    float sideSign = 1;
    Game::StudioCarPose pose;
    uintptr_t node = 0;                        // in the menus: our own FrontEndRenderingCar (0 = none)
};
std::vector<std::unique_ptr<SpawnedCar>> g_spawned;
std::vector<int> g_studioSkins;  // composite skin slots for added cars, one each (SetStudioCarRoom, session 35)
int g_spawnNext = 1;
bool g_spawnPacksOurs = false;
uintptr_t g_canTeleport = 0;

int CarTypeCount() { const int n = *(const int*)0x00636C24 / 0x890; return n > 0 && n <= 255 ? n : 0; }
const char* CarTypeName(int t) { return (const char*)(*(uintptr_t*)kCarTypeInfoArray + uintptr_t(t) * 0x890); }
bool SpawnCopyName(int t, char s[32]) { __try { memcpy(s, CarTypeName(t), 31); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool SpawnPacksPresent() {
    const char* first = *(const char* const*)kSharedPackNames;
    if (!first || first == (const char*)-1) return false;
    return reinterpret_cast<uintptr_t(__thiscall*)(void*, const char*)>(0x0048CE80)((void*)kSolidPackLoader, first) != 0;
}
// Rim brand packs (session 35): wheel models (render info slots 29 / 30) come from CARS\WHEELS\GEOMETRY_<brand>.BIN
// and resolve only while that pack's stream header is open. In free roam the first shared pack is open but no rim brand
// pack is (log: 0 of 25, NAVIGATOR / HUMMER / IS300 had no wheels), so the check above skipped them. Each one without a
// header gets the game's per-name steps (sub_57F030): open 0x4941C0 (path, 0, 0, 0) + wait 0x48D9D0 (0) + restore
// 0x48DC60 (path); on close stash 0x48DAE0 (path) + delete 0x4941F0 (path, 0, 0) - only the ones we opened (Ug2Online's
// OpenExtraPacksRaw does the same for received brands)
std::vector<std::string> g_rimPacksOurs;
bool RimPackOpenRaw(const char* path) {
    __try {
        if (reinterpret_cast<uintptr_t(__thiscall*)(void*, const char*)>(0x0048CE80)((void*)kSolidPackLoader, path)) return false;
        reinterpret_cast<void(__cdecl*)(const char*, int, int, int)>(0x004941C0)(path, 0, 0, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void RimPackStepRaw(const char* path, int mode) {
    __try {
        if (mode == 4) reinterpret_cast<void(__cdecl*)(const char*)>(0x0048DC60)(path);
        else if (mode == 3) reinterpret_cast<void(__cdecl*)(const char*)>(0x0048DAE0)(path);
        else if (mode == 2) reinterpret_cast<void(__cdecl*)(const char*, int, int)>(0x004941F0)(path, 0, 0);
        else if (mode == 0) reinterpret_cast<int(__cdecl*)(const char*)>(0x0048D9D0)(nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void RimPacksOpen() {
    std::vector<std::string> fresh;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("CARS\\WHEELS\\GEOMETRY_*.BIN", &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::string path = std::string("CARS\\WHEELS\\") + fd.cFileName;
        if (std::find(g_rimPacksOurs.begin(), g_rimPacksOurs.end(), path) != g_rimPacksOurs.end()) continue;
        uint32_t head[2] = {}; DWORD got = 0;  // a geometry file (a pack the game cannot read makes the wait spin)
        HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) { ReadFile(f, head, sizeof head, &got, nullptr); CloseHandle(f); }
        if (got != sizeof head || head[0] != 0x80134000u) continue;
        if (RimPackOpenRaw(path.c_str())) fresh.push_back(path);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    if (fresh.empty()) return;
    RimPackStepRaw(nullptr, 0);
    for (const auto& p : fresh) { RimPackStepRaw(p.c_str(), 4); g_rimPacksOurs.push_back(p); }
    printf("[Uma] studio cars: %d rim brand pack(s) opened\n", int(fresh.size()));
}
void RimPacksClose() {
    for (const auto& p : g_rimPacksOurs) { RimPackStepRaw(p.c_str(), 3); RimPackStepRaw(p.c_str(), 2); }
    g_rimPacksOurs.clear();
}
void SpawnPacksOpen() {
    if (!g_spawnPacksOurs && !SpawnPacksPresent()) {
        reinterpret_cast<void(__cdecl*)(int)>(0x0057F030)(1);
        reinterpret_cast<void(__cdecl*)(int)>(0x0057F030)(4);
        g_spawnPacksOurs = true;
    }
    RimPacksOpen();
}
void SpawnPacksClose() {
    RimPacksClose();
    if (!g_spawnPacksOurs) return;
    g_spawnPacksOurs = false;
    reinterpret_cast<void(__cdecl*)(int)>(0x0057F030)(3);
    reinterpret_cast<void(__cdecl*)(int)>(0x0057F030)(2);
}
bool CarInWorld(uintptr_t car) {
    const uintptr_t w = *(uintptr_t*)kWorldPtr;
    if (!w || !car) return false;
    const int n = *(int*)(w + 0x10);
    const uintptr_t* cars = (const uintptr_t*)(w + 0x1C);  // inline array (Ug2Online: w + 0x1C + 4 i)
    for (int i = 0; cars && i < n; ++i) if (cars[i] == car) return true;
    return false;
}
// Menu cars (session 34): our own FrontEndRenderingCar - ctor 0x63B850 (this, RideInfo*, int: +0x900, the garage's
// car index; 7 = none of its own) copies the RideInfo, builds the render info (car = 0, Unlimiter's wrapper) and links
// itself into FrontEndRenderingCarList 0x8A30F0, so RenderFrontEndCars draws it (+8 render info, +0xB64 set by the ctor).
// Dtor sub_6380E0 (this): frees the render info and the platform model (+0xB60), unlinks; the memory is ours.
constexpr int kNodeBytes = 0xC00;
void SpawnFreeNode(SpawnedCar& s) {
    if (!s.node) return;
    __try { reinterpret_cast<void(__thiscall*)(uintptr_t)>(0x006380E0)(s.node); }
    __except (EXCEPTION_EXECUTE_HANDLER) { printf("[Uma] studio car %d: exception freeing its menu car\n", s.handle); }
    _aligned_free((void*)s.node);
    s.node = 0;
}
uintptr_t SpawnMakeNodeRaw(void* ride) {
    void* mem = _aligned_malloc(kNodeBytes, 16);
    if (!mem) return 0;
    memset(mem, 0, kNodeBytes);
    __try { reinterpret_cast<void(__thiscall*)(void*, void*, int)>(0x0063B850)(mem, ride, 7); }
    __except (EXCEPTION_EXECUTE_HANDLER) { _aligned_free(mem); return 0; }
    return uintptr_t(mem);
}
bool IsBorrowed(uintptr_t car) { for (auto& s : g_spawned) if (s->car == car) return true; return false; }
bool __fastcall Hook_CanTeleport(void* tt, void*, uintptr_t car) {
    if (IsBorrowed(car)) return false;  // a studio car stays where the studio put it
    return reinterpret_cast<bool(__thiscall*)(void*, uintptr_t)>(g_canTeleport)(tt, car);
}
std::vector<int> g_unloadLater;  // handles to unload once the loader is idle
void SpawnUnloadNow(int load) {
    const bool had = g_spawnPacksOurs;
    __try {
        SpawnPacksOpen();
        reinterpret_cast<void(__thiscall*)(void*, int)>(0x0063AE00)((void*)kTheCarLoader, load);
        if (!had) SpawnPacksClose();
    } __except (EXCEPTION_EXECUTE_HANDLER) { printf("[Uma] studio car: exception unloading %08X\n", unsigned(load)); }
}
// unloading while the loader still streams (rims, textures after the car) left it stuck: every later load timed out
void SpawnUnload(SpawnedCar& s) {
    if (!s.load) return;
    if (*(const int*)(kTheCarLoader + 0x14) != 0) { g_unloadLater.push_back(s.load); s.load = 0; return; }
    if (true) { SpawnUnloadNow(s.load); s.load = 0; return; }
    const bool had = g_spawnPacksOurs;
    __try {
        SpawnPacksOpen();
        reinterpret_cast<void(__thiscall*)(void*, int)>(0x0063AE00)((void*)kTheCarLoader, s.load);
        if (!had) SpawnPacksClose();
    } __except (EXCEPTION_EXECUTE_HANDLER) { printf("[Uma] studio car %d: exception unloading\n", s.handle); }
    s.load = 0;
}
// the traffic car back to traffic, as it was (only while it is still in the same world)
void SpawnGiveBack(SpawnedCar& s) {
    const uintptr_t car = s.car;
    s.car = 0;
    if (!car || !CarInWorld(car) || *(uintptr_t*)kWorldPtr != s.world) return;
    __try {
        reinterpret_cast<void(__thiscall*)(uintptr_t, void*)>(0x00601110)(car, s.home);
        if (uintptr_t di = *(uintptr_t*)(car + kCarDriverInfo)) { *(int*)(di + kDiLoadHandle) = s.homeLoad; *(int*)(di + 4) = s.homeType; }
        if (uintptr_t body = *(uintptr_t*)(car + kScCollision)) *(uint8_t*)(body + 0x17) = 0;
        *(int16_t*)(car + kScSteer) = 0;
        memset((void*)(car + kScSusp), 0, 16);
        reinterpret_cast<void(__thiscall*)(uintptr_t, float*, float, unsigned, bool)>(0x005FBD60)(car, s.homePos, 0.0f, s.homeHeading, false);
        ScSetMode(0x005EBA30, car, s.homeControl);
        // the new controller has no goal yet (+0x6FC): the traffic reset (sub_42CDC0 -> sub_413590 -> sub_41E790) asks it
        // for its lane and read 0 (crash after closing the studio, CrashDumps 2026-12-04 13:58). A goal the way that reset
        // gives one (sub_42AA20(controller, 11))
        if (const uintptr_t ctl = *(uintptr_t*)(car + 44); ctl && s.homeControl == 4 && !*(uintptr_t*)(ctl + 0x6FC))
            reinterpret_cast<int(__thiscall*)(uintptr_t, int)>(0x0042AA20)(ctl, 11);
        ScSetMode(0x005F46A0, car, s.homeMove);
        printf("[Uma] studio car %d: traffic car %08X given back where it was borrowed\n", s.handle, unsigned(car));
    } __except (EXCEPTION_EXECUTE_HANDLER) { printf("[Uma] studio car %d: exception giving the traffic car back\n", s.handle); }
}
bool SpawnStockRide(SpawnedCar& s) {
    __try {
        memset(s.ride, 0, sizeof s.ride);
        reinterpret_cast<void(__thiscall*)(void*)>(0x0040C910)(s.ride);
        reinterpret_cast<void(__thiscall*)(void*, int, int, int, int)>(0x00610270)(s.ride, s.type, -1, 0, 0);
        reinterpret_cast<void(__thiscall*)(void*, int)>(0x00637040)(s.ride, 0);
        // its own paint slot (Init leaves -1; Ug2Online sets one for every car it loads): one of g_studioSkins
        // (session 35; was 5 / 6 shared, Vasya: cars took the skin of a newly added one). SetCompositeNameHash 0x61C280
        reinterpret_cast<void(__thiscall*)(void*, int)>(0x0061C280)(s.ride, s.skin);
        return *(const int*)s.ride == s.type;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Car sources (session 35): the player's car records (FEPlayerCarDB in ThePlayerCareer 0x83AD90: FECarRecord*[91] at
// +39896; record +8 handle, +12 key, +0x10 in use, +0x14 filter bits 1 stock, 2 customized, 4 career, 8 preset, 16
// online; vtable[1] car type; career +2037 owned). The ride is built the way the car select builds it
// (UIQRCarSelect::BuildCarList 0x4E22E0, UICareerCribCarSelect::BuildCarList 0x4E0160): SelectableCar ctor 0x511DB0
// (this, CarTypeInfo*, key, handle, player, stock 1 / 0), career: record vtable[3] (rec, player, ride, 0) fits its parts;
// SelectableCar::GetRide 0x511E00.
constexpr uintptr_t kPlayerCareer = 0x0083AD90;
uintptr_t CarRecordAt(int i) { return *(uintptr_t*)(kPlayerCareer + 39896 + 4 * i); }
int CarRecordType(uintptr_t rec) { return reinterpret_cast<int(__thiscall*)(uintptr_t)>((*(uintptr_t**)rec)[1])(rec); }
bool CarRecordUsable(uintptr_t rec, int filter) {
    if (!rec || !*(int*)(rec + 0x10) || !(*(int*)(rec + 0x14) & filter)) return false;
    if (filter == 4 && !*(uint8_t*)(rec + 2037)) return false;  // a career slot with no car in it
    const int t = CarRecordType(rec);
    return t >= 0 && t < CarTypeCount() && !IsSlotType(t);
}
uintptr_t CarRecordByHandle(uint32_t h) { return reinterpret_cast<uintptr_t(__thiscall*)(uintptr_t, uint32_t)>(0x00503510)(kPlayerCareer, h); }
bool CarRecordInfo(int i, int filter, int& t, uint32_t& h) {  // (no C++ objects here: __try)
    __try {
        const uintptr_t rec = CarRecordAt(i);
        if (!CarRecordUsable(rec, filter)) return false;
        t = CarRecordType(rec); h = *(uint32_t*)(rec + 8);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CarRecordLive(uint32_t h, int filter) {
    __try { const uintptr_t rec = CarRecordByHandle(h); return rec && CarRecordUsable(rec, filter); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SpawnRecordRide(SpawnedCar& s) {
    alignas(16) static uint8_t sel[0x940];
    __try {
        const uintptr_t rec = CarRecordByHandle(s.record);
        if (!rec || !CarRecordUsable(rec, s.recFilter)) return false;
        s.type = CarRecordType(rec);
        const uintptr_t cti = *(uintptr_t*)kCarTypeInfoArray + uintptr_t(s.type) * 0x890;
        const bool career = s.recFilter == 4;
        memset(sel, 0, sizeof sel);
        reinterpret_cast<void(__thiscall*)(void*, uintptr_t, uint32_t, uint32_t, int, int)>(0x00511DB0)(sel, cti, *(uint32_t*)(rec + 12), *(uint32_t*)(rec + 8), 0, career ? 0 : 1);
        void* ride = reinterpret_cast<void*(__thiscall*)(void*)>(0x00511E00)(sel);
        if (!ride) return false;
        if (career) reinterpret_cast<void(__thiscall*)(uintptr_t, int, void*, int)>((*(uintptr_t**)rec)[3])(rec, 0, ride, 0);
        memset(s.ride, 0, sizeof s.ride);
        reinterpret_cast<void(__thiscall*)(void*)>(0x0040C910)(s.ride);
        reinterpret_cast<void*(__thiscall*)(void*, void*)>(0x00413440)(s.ride, ride);
        *(int*)(s.ride + kRideLoadHandle) = 0;
        reinterpret_cast<void(__thiscall*)(void*, int)>(0x0061C280)(s.ride, s.skin);
        return *(const int*)s.ride == s.type;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// a traffic car of this world nobody borrowed: the one farthest from the player (least likely seen leaving traffic)
uintptr_t FreeTrafficCarRaw() {
    const uintptr_t w = *(uintptr_t*)kWorldPtr;
    if (!w) return 0;
    const int n = *(int*)(w + 0x10);
    const uintptr_t* cars = (const uintptr_t*)(w + 0x1C);  // inline array (Ug2Online: w + 0x1C + 4 i)
    const uintptr_t me = PlayerCar();
    const float* mp = me ? (const float*)(me + kScPos) : nullptr;
    uintptr_t best = 0; float bestD = -1;
    // traffic only (session 35): a borrowed wandering racer crashed the game - RandomEncounterManager (0x42EDF0 case 3 ->
    // sub_42A860 -> sub_428630 -> sub_41C100) steers its 3 racers toward the player every frame through their
    // AICarController (car +44), which our control switch had left with a bad road pointer (+1760; read 0x88DF2600 at
    // 0x41C113, CrashDumps 2026-12-04 13:37)
    for (int i = 0; cars && i < n; ++i) {
        const uintptr_t car = cars[i];
        if (!car || car == me || IsBorrowed(car)) continue;
        const uintptr_t di = *(uintptr_t*)(car + kCarDriverInfo);
        if (!di) continue;
        if (*(int*)(di + 4) != 3) continue;  // traffic
        const float* p = (const float*)(car + kScPos);
        const float d = mp ? (p[0] - mp[0]) * (p[0] - mp[0]) + (p[1] - mp[1]) * (p[1] - mp[1]) : 0;
        if (d > bestD) { bestD = d; best = car; }
    }
    return best;
}
uintptr_t FreeTrafficCar() { __try { return FreeTrafficCarRaw(); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; } }
bool SpawnBorrow(SpawnedCar& s, uintptr_t car) {
    __try {
        const uintptr_t di = *(uintptr_t*)(car + kCarDriverInfo);
        const uintptr_t ri = *(uintptr_t*)(car + kCarRideInfo);
        if (!di || !ri) return false;
        memset(s.home, 0, sizeof s.home);
        reinterpret_cast<void(__thiscall*)(void*)>(0x0040C910)(s.home);
        reinterpret_cast<void*(__thiscall*)(void*, void*)>(0x00413440)(s.home, (void*)ri);
        s.homeLoad = *(int*)(di + kDiLoadHandle);
        s.homeControl = *(int*)(car + kScControl); s.homeMove = *(int*)(car + kScMoveMode); s.homeType = *(int*)(di + 4);
        memcpy(s.homePos, (const void*)(car + kScPos), 12); s.homeHeading = *(uint16_t*)(car + kScHeading);
        ScSetMode(0x005EBA30, car, 0);
        // RenderCars (0x631808) draws driver type 3 (traffic) with RenderFast, the low-detail path (session 34 test: body
        // parts missing, black skin): drawn as an AI car (2) while borrowed, traffic again when given back
        *(int*)(di + 4) = 2;
        reinterpret_cast<void(__thiscall*)(uintptr_t, void*)>(0x00601110)(car, s.ride);
        *(int*)(di + kDiLoadHandle) = s.load;
        const float* gu = (const float*)(car + kScUp); const float* gf = (const float*)(car + kScFwd); const float* gs = (const float*)(car + kScSide);
        const float cr[3] = {gu[1] * gf[2] - gu[2] * gf[1], gu[2] * gf[0] - gu[0] * gf[2], gu[0] * gf[1] - gu[1] * gf[0]};
        s.sideSign = cr[0] * gs[0] + cr[1] * gs[1] + cr[2] * gs[2] < 0 ? -1.0f : 1.0f;
        s.car = car; s.world = *(uintptr_t*)kWorldPtr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { printf("[Uma] studio car %d: exception borrowing %08X\n", s.handle, unsigned(car)); return false; }
}
// once per world step (paused too): loads go on, loaded models take a traffic car, borrowed cars take their pose
void ServiceSpawnedCars() {
    if (!g_unloadLater.empty() && *(const int*)(kTheCarLoader + 0x14) == 0) {
        for (int h : g_unloadLater) SpawnUnloadNow(h);
        g_unloadLater.clear();
    }
    if (g_spawned.empty()) { if (g_unloadLater.empty()) SpawnPacksClose(); return; }
    const uintptr_t world = *(uintptr_t*)kWorldPtr;
    const bool inWorld = *(int*)kGameFlowManager == kFlowRacing && world && PlayerCar();
    const bool inMenus = *(int*)kGameFlowManager == 3;
    void* loader = (void*)kTheCarLoader;
    bool pending = false;
    for (auto& sp : g_spawned) {
        SpawnedCar& s = *sp;
        if (s.node && !inMenus) {  // left the menus: the menu car goes, loaded again where we are now
            SpawnFreeNode(s); SpawnUnload(s); s.failed = false;
            printf("[Uma] studio car %d: menus left\n", s.handle);
        }
        if (inMenus) {
            if (s.car) { s.car = 0; s.load = 0; s.failed = false; }  // (the world went with its cars)
            // the garage's lights (FrontEndRenderingCar +0x904, the shaper light rig CarViewer::SetShaperLights sets; ours
            // kept the ctor's ShaperLightsDefault: darker, Vasya)
            if (s.node) for (uintptr_t n = *(uintptr_t*)kFeCarList; n && n != kFeCarList; n = *(uintptr_t*)n) {
                bool ours = false;
                for (auto& o : g_spawned) ours |= o->node == n;
                if (!ours && *(uintptr_t*)(n + kFeRender)) { *(uint32_t*)(s.node + 0x904) = *(uint32_t*)(n + 0x904); break; }
            }
            if (s.failed || s.node) continue;
        }
        if (s.car && (!inWorld || s.world != world || !CarInWorld(s.car))) {  // its world is gone: loaded again in the next
            s.car = 0; s.load = 0; s.failed = false;
            printf("[Uma] studio car %d: its world is gone\n", s.handle);
        }
        if ((!inWorld && !inMenus) || s.failed) continue;
        if (s.car) {
            if (!s.posed) continue;
            const float ground = ScGround(s.car);
            const float* up = s.pose.rot + 6;
            float at[3] = {s.pose.pos[0] + up[0] * ground, s.pose.pos[1] + up[1] * ground, s.pose.pos[2] + up[2] * ground};
            __try { PoseCar(s.car, s.pose, s.sideSign, at); } __except (EXCEPTION_EXECUTE_HANDLER) {}
            continue;
        }
        if (!s.load) {
            if (!(s.record ? SpawnRecordRide(s) : SpawnStockRide(s))) { s.failed = true; printf("[Uma] studio car %d: no RideInfo (type %d, record %u)\n", s.handle, s.type, s.record); continue; }
            __try {
                SpawnPacksOpen();
                s.load = reinterpret_cast<int(__thiscall*)(void*, void*, int, int)>(0x0063BC70)(loader, s.ride, 0, 0);
                *(int*)(s.ride + kRideLoadHandle) = s.load;
                reinterpret_cast<void(__thiscall*)(void*, void*, unsigned)>(0x0063BCD0)(loader, nullptr, 0);
            } __except (EXCEPTION_EXECUTE_HANDLER) { s.load = 0; }
            if (!s.load) { s.failed = true; printf("[Uma] studio car %d: the car loader refused %s\n", s.handle, CarTypeName(s.type)); continue; }
            s.asked = GetTickCount(); s.idleSince = 0;
            printf("[Uma] studio car %d: loading %s (loader handle %08X)\n", s.handle, CarTypeName(s.type), unsigned(s.load));
        }
        const bool loaded = reinterpret_cast<int(__thiscall*)(void*, int)>(0x0061CA10)(loader, s.load) != 0;
        const bool idle = *(const int*)(kTheCarLoader + 0x14) == 0;
        if (loaded && idle) { if (!s.idleSince) s.idleSince = GetTickCount(); } else s.idleSince = 0;
        const DWORD now = GetTickCount();
        if (loaded && ((s.idleSince && now - s.idleSince >= 500 && now - s.asked >= 1000) || now - s.asked > 8000) && inMenus) {
            s.node = SpawnMakeNodeRaw(s.ride);
            if (!s.node) { s.failed = true; SpawnUnload(s); printf("[Uma] studio car %d: no menu car\n", s.handle); continue; }
            printf("[Uma] studio car %d: %s as a menu car after %.1f s\n", s.handle, CarTypeName(s.type), (now - s.asked) / 1000.0f);
            continue;
        }
        if (loaded && ((s.idleSince && now - s.idleSince >= 500 && now - s.asked >= 1000) || now - s.asked > 8000)) {
            const uintptr_t car = FreeTrafficCar();
            if (!car) {
                if (!s.saidNoCar) {
                    s.saidNoCar = true;
                    int n = 0, types[4] = {};
                    __try {
                        n = *(int*)(world + 0x10);
                        for (int i = 0; i < n; ++i) {
                            const uintptr_t c = *(uintptr_t*)(world + 0x1C + 4 * i);
                            const uintptr_t di = c ? *(uintptr_t*)(c + kCarDriverInfo) : 0;
                            const int t = di ? *(int*)(di + 4) : 0;
                            ++types[t >= 0 && t < 4 ? t : 0];
                        }
                    } __except (EXCEPTION_EXECUTE_HANDLER) {}
                    printf("[Uma] studio car %d: %s loaded, waiting for a free traffic car (world cars %d: humans %d, AI %d, traffic %d, other %d)\n",
                           s.handle, CarTypeName(s.type), n, types[1], types[2], types[3], types[0]);
                }
                pending = true;
                continue;
            }
            if (!SpawnBorrow(s, car)) { s.failed = true; SpawnUnload(s); continue; }
            s.saidNoCar = false;
            printf("[Uma] studio car %d: %s on traffic car %08X after %.1f s\n", s.handle, CarTypeName(s.type), unsigned(car), (now - s.asked) / 1000.0f);
        } else if (!loaded && now - s.asked > 20000) {
            s.failed = true; SpawnUnload(s);
            printf("[Uma] studio car %d: %s did not load in 20 s\n", s.handle, CarTypeName(s.type));
        } else pending = true;
    }
    if (!pending) SpawnPacksClose();
}
void HookSpawnTraffic() {
    static bool done = false;
    if (done) return;
    done = true;
    g_canTeleport = HookCall(0x0042FA8D, (void*)&Hook_CanTeleport, "traffic teleport (studio cars)", 0x00417BB0);
}
bool IsStudioCri(const void* cri) {
    if (!cri) return false;
    if (g_sc.car && *(const void* const*)(g_sc.car + 0x554) == cri) return true;
    for (auto& sp : g_spawned) if (sp->car && *(const void* const*)(sp->car + 0x554) == cri) return true;
    return false;
}
// the menu car shown first that is not ours (the garage's / car lot's car), 0 if none
uintptr_t FeShownCar() {
    for (uintptr_t n = *(uintptr_t*)kFeCarList; n && n != kFeCarList; n = *(uintptr_t*)n) {
        if (!*(uintptr_t*)(n + kFeRender) || !*(uint32_t*)(n + kFeReady)) continue;
        bool ours = false;
        for (auto& sp : g_spawned) ours |= sp->node == n;
        if (!ours) return n;
    }
    return 0;
}
uintptr_t g_scFe = 0;      // the menu car the studio holds (the player's), set by StudioCarInfo in the menus
float g_scFeSide = 1;
const void* StudioCarCri(int handle) {
    __try {
        if (!handle) {
            if (*(int*)kGameFlowManager == 3) return g_scFe ? *(const void* const*)(g_scFe + kFeRender) : nullptr;
            return g_sc.car ? *(const void* const*)(g_sc.car + 0x554) : nullptr;
        }
        for (auto& sp : g_spawned)
            if (sp->handle == handle) {
                if (sp->car) return *(const void* const*)(sp->car + 0x554);
                if (sp->node) return *(const void* const*)(sp->node + kFeRender);
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return nullptr;
}
SpawnedCar* SpawnFind(int h) { for (auto& s : g_spawned) if (s->handle == h) return s.get(); return nullptr; }
float CtiGround(uintptr_t ti) {
    float g = 0;
    for (int w = 0; w < 4; ++w) { const float* e = (const float*)(ti + 0x120 + 0x30 * w); g += (e[4] - e[2]) * 0.25f; }
    return g;
}
// the four wheels' matrices for a pose: CarState::CalculateWheelMatrices 0x5923E0 on a scratch CarState (+0 = CarTypeInfo
// + 0x110: centre of mass, wheels at +16 stride 48; +948 + w on, +768 roll (rad), +974 front steer (BAM), +832 height ->
// +240 / +496 + 64 w), then each wheel slid by the studio's offset
void CarWheelMats(uintptr_t ti, const Game::StudioCarPose& c, float wheels[64], float brakes[64]) {
    alignas(16) uint8_t st[1024] = {};
    *(uintptr_t*)st = ti + 0x110;
    for (int w = 0; w < 4; ++w) { st[948 + w] = 1; ((float*)(st + 768))[w] = c.spin * 0.0174533f; ((float*)(st + 832))[w] = c.susp[w]; }
    *(int16_t*)(st + 974) = int16_t(int(std::max(-60.0f, std::min(60.0f, c.steer)) * (32768.0f / 180.0f)));
    reinterpret_cast<void(__thiscall*)(void*)>(0x005923E0)(st);
    memcpy(wheels, st + 240, 256); memcpy(brakes, st + 496, 256);
    for (int w = 0; w < 4; ++w) for (float* M : {wheels + 16 * w, brakes + 16 * w}) { M[12] += c.slide[w][0]; M[13] += c.slide[w][1]; }
}
bool FeStudioPose(const void* cri, Game::StudioCarPose& p, float& sideSign, uintptr_t& node, int& type) {
    if (!cri) return false;
    if (g_sc.want && g_scFe && *(const void* const*)(g_scFe + kFeRender) == cri) {
        p = g_sc.pose; sideSign = g_scFeSide; node = g_scFe; type = *(int*)(g_scFe + kFeRide);
        return !IsSlotType(type);
    }
    for (auto& sp : g_spawned)
        if (sp->node && sp->posed && *(const void* const*)(sp->node + kFeRender) == cri) {
            p = sp->pose; sideSign = sp->sideSign; node = sp->node; type = sp->type;
            return true;
        }
    return false;
}
bool FeStudioCarInfo(Game::StudioCarData& out) {
    const uintptr_t n = FeShownCar();
    if (n != g_scFe) g_scFe = 0;
    if (!n) return false;
    const int type = *(int*)(n + kFeRide);
    if (type < 0 || IsSlotType(type)) return false;
    const uintptr_t ti = *(uintptr_t*)kCarTypeInfoArray + uintptr_t(type) * 0x890;
    out.type = (const char*)ti;
    for (int w = 0; w < 4; ++w) {
        const float* e = (const float*)(ti + 0x120 + 0x30 * w);
        out.wheel[w][0] = e[0]; out.wheel[w][1] = e[1]; out.wheel[w][2] = e[2]; out.wheel[w][3] = e[4];
    }
    out.ground = CtiGround(ti);
    const float* pos = (const float*)(n + kFePos); const float* m = (const float*)(n + kFeMatrix);
    const float* f = m; const float* sd = m + 4; const float* up = m + 8;
    Game::StudioCarPose& p = out.now;
    for (int i = 0; i < 3; ++i) { p.pos[i] = pos[i] - up[i] * out.ground; p.rot[i] = f[i]; p.rot[6 + i] = up[i]; }
    p.rot[3] = up[1] * f[2] - up[2] * f[1]; p.rot[4] = up[2] * f[0] - up[0] * f[2]; p.rot[5] = up[0] * f[1] - up[1] * f[0];
    if (!g_scFe) {  // taken now: the side sign of the garage's rows
        g_scFeSide = p.rot[3] * sd[0] + p.rot[4] * sd[1] + p.rot[5] * sd[2] < 0 ? -1.0f : 1.0f;
        printf("[Uma] studio car: the menu car %s taken (side %+.0f)\n", out.type.c_str(), g_scFeSide);
    }
    g_scFe = n;
    return true;
}
}  // namespace
void Underground2::StudioCarModels(std::vector<std::string>& names) {
    names.clear();
    for (int t = 0, n = CarTypeCount(); t < n; ++t) {
        if (IsSlotType(t)) continue;
        char s[32] = {};
        if (!SpawnCopyName(t, s)) break;
        if (s[0]) names.push_back(s);
    }
    // the player's cars (session 35): "custom:<handle>:MODEL", "career:...", "preset:..."
    static const struct { int filter; const char* key; } kinds[] = {{2, "custom"}, {4, "career"}, {8, "preset"}};
    for (const auto& k : kinds)
        for (int i = 0; i < 91; ++i) {
            int t = -1; uint32_t h = 0;
            if (!CarRecordInfo(i, k.filter, t, h)) continue;
            char s[32] = {};
            if (!SpawnCopyName(t, s) || !s[0]) continue;
            names.push_back(std::string(k.key) + ":" + std::to_string(h) + ":" + s);
        }
}
int Underground2::StudioCarAdd(const char* model) {
    int type = -1;
    uint32_t record = 0; int recFilter = 0;
    if (const char* c = strchr(model, ':')) {  // a player car record (session 35): kind:handle:MODEL
        const std::string kind(model, c);
        recFilter = kind == "custom" ? 2 : kind == "career" ? 4 : kind == "preset" ? 8 : 0;
        record = uint32_t(strtoul(c + 1, nullptr, 10));
        const char* m = strchr(c + 1, ':');
        if (!recFilter || !CarRecordLive(record, recFilter)) {  // gone (another profile, sold): its stock model instead
            printf("[Uma] studio car: no car record %s - stock model\n", model);
            record = 0; recFilter = 0;
            if (!m) return 0;
        }
        if (m) model = m + 1;
    }
    for (int t = 0, n = CarTypeCount(); t < n && type < 0; ++t) if (!IsSlotType(t) && !_stricmp(CarTypeName(t), model)) type = t;
    if (type < 0) { printf("[Uma] studio car: no model %s\n", model); return 0; }
    HookSpawnTraffic();
    if (!g_canTeleport) { printf("[Uma] studio car: traffic teleport not hooked - no studio cars\n"); return 0; }
    int skin = -1;  // the first skin slot no other added car has (session 35); none = no room
    for (int k : g_studioSkins) {
        bool used = false;
        for (auto& o : g_spawned) used |= o->skin == k;
        if (!used) { skin = k; break; }
    }
    if (skin < 0) { printf("[Uma] studio car: no room (%d cars, %d skin slots)\n", int(g_spawned.size()), int(g_studioSkins.size())); return 0; }
    auto s = std::make_unique<SpawnedCar>();
    s->skin = skin;
    s->handle = g_spawnNext++; s->type = type; s->record = record; s->recFilter = recFilter;
    g_spawned.push_back(std::move(s));
    return g_spawned.back()->handle;
}
void Underground2::StudioCarRemove(int handle) {
    for (size_t i = 0; i < g_spawned.size(); ++i)
        if (g_spawned[i]->handle == handle) {
            SpawnGiveBack(*g_spawned[i]);  // its own model first, then ours can go
            SpawnFreeNode(*g_spawned[i]);
            SpawnUnload(*g_spawned[i]);
            g_spawned.erase(g_spawned.begin() + i);
            break;
        }
    if (g_spawned.empty()) SpawnPacksClose();
}
bool Underground2::StudioCarInfoOf(int handle, StudioCarData& out, bool* failed) {
    SpawnedCar* s = SpawnFind(handle);
    if (failed) *failed = !s || s->failed;
    if (!s || (!s->car && !s->node)) return false;
    const uintptr_t ti = s->car ? *(uintptr_t*)(s->car + kScType) : *(uintptr_t*)kCarTypeInfoArray + uintptr_t(s->type) * 0x890;
    if (!ti) return false;
    out.type = (const char*)ti;
    for (int w = 0; w < 4; ++w) {
        const float* e = (const float*)(ti + 0x120 + 0x30 * w);
        out.wheel[w][0] = e[0]; out.wheel[w][1] = e[1]; out.wheel[w][2] = e[2]; out.wheel[w][3] = e[4];
    }
    out.ground = CtiGround(ti);
    out.now = s->pose;
    return true;
}
// Spare traffic cars (Vasya: traffic off / Fast Test loads had none to borrow). RaceStarter::AddTrafficCars 0x4FE9F0 makes
// none when QRSelectedTrafficDensity (0x89E7A8) is 0, else the track's count for that density (max 16). (Patching its
// count at 0x4FEA5B failed: another mod had changed those bytes.) Its 11 calls are wrapped: with traffic off the density
// is 1 for the call only, so the cars (and their models) are made; back at 0 the teleporter (gated by the density) never
// moves them, so they stand where they are made until the studio borrows them.
namespace {
int g_spareTraffic = 0;
uintptr_t g_addTraffic[11] = {};
template <int I>
void __cdecl Hook_AddTrafficCars() {
    int& density = *(int*)0x0089E7A8;
    const int was = density;
    if (g_spareTraffic > 0 && was == 0) density = 1;
    reinterpret_cast<void(__cdecl*)()>(g_addTraffic[I])();
    if (density != was) {
        density = was;
        printf("[Uma] spare traffic cars: traffic off, %d made for the studio (drivers now %d)\n", g_spareTraffic, *(int*)0x0089E814);
    }
}
}  // namespace
void Underground2::SetSpareTrafficCars(int n) {
    g_spareTraffic = n < 0 ? 0 : n;
    static bool done = false;
    if (done || !g_spareTraffic) return;
    done = true;
    static const uintptr_t sites[11] = {0x526956, 0x5324FA, 0x53F352, 0x53F361, 0x53F574, 0x53F67D, 0x53F828, 0x53FA2D, 0x540424, 0x540718, 0x540975};
    void* hooks[11] = {(void*)&Hook_AddTrafficCars<0>, (void*)&Hook_AddTrafficCars<1>, (void*)&Hook_AddTrafficCars<2>, (void*)&Hook_AddTrafficCars<3>,
                       (void*)&Hook_AddTrafficCars<4>, (void*)&Hook_AddTrafficCars<5>, (void*)&Hook_AddTrafficCars<6>, (void*)&Hook_AddTrafficCars<7>,
                       (void*)&Hook_AddTrafficCars<8>, (void*)&Hook_AddTrafficCars<9>, (void*)&Hook_AddTrafficCars<10>};
    int ok = 0;
    for (int i = 0; i < 11; ++i) {
        if (*(const uint8_t*)sites[i] != 0xE8) continue;  // (a jmp: left alone)
        g_addTraffic[i] = HookCall(sites[i], hooks[i], "add traffic cars (studio spares)", 0x004FE9F0);
        ok += g_addTraffic[i] != 0;
    }
    printf("[Uma] spare traffic cars: %d of 11 AddTrafficCars calls wrapped (traffic off still makes traffic cars)\n", ok);
}
void Underground2::StudioCarSetOf(int handle, const StudioCarPose& pose) {
    if (SpawnedCar* s = SpawnFind(handle)) { s->pose = pose; s->posed = true; }
}

void Underground2::SetFootOffset(float metres) { g_footOffset = metres; }
void Underground2::SetOutlineWidth(float w) { g_outlineWidth = w; }
void Underground2::SetGroundLightStrength(float s) { g_groundStrength = s; }

bool Underground2::InstallOverlay(void (*overlay)()) {
    g_overlay = overlay;
    if (!g_hudTarget) g_hudTarget = HookCall(kHudCall, (void*)&Hook_Hud, "overlay (after HUD)", kHud);
    return g_hudTarget != 0;
}

// Ground shadow the way NIS people get theirs (CBasicCharacterAnimEntity::RenderEffects 0x433220): a quad between two
// points of the character, pushed out 0.25 m along the line and 0.35 m to each side (flt_785C2C / flt_785C28 x
// flt_784260), 0.05 m over the road (flt_785C24), texture CHARACTERSHADOW (dword_827B24, InitCharacterEffects),
// colour 0xFF808080, UV (0,0)(1,0)(1,1)(0,1). eViewPlatInterface::Render -> sub_5C5580 draws it at once through the
// current effect after sub_5BCC30(texinfo) (binds DiffuseMap, sets blend / z-write from the texture's flags).
// We do the same inside the WORLD effect. The two points: her feet line along her heading, +-0.15 m.
constexpr uintptr_t kCharShadowTex = 0x00827B24, kBStringHash = 0x0043DB50, kGetTextureInfo = 0x004901D0,
                    kSetTextureInfo = 0x005BCC30;
namespace {  // (declared in the namespace above Hook_PostWorldFlush)
void FlushPendingShadows() {
    if (g_pendingShadows.empty()) return;
    std::vector<PendingShadow> q;
    q.swap(g_pendingShadows);
    // each as it was asked: the menus' flush (Hook_FeFlush) runs with g_feFrame off, so a menu Uma's shadow probed the
    // world's road under the garage and jumped between her floor and whatever it hit (Vasya session 41)
    const bool fe = g_feFrame;
    if (game::Current) for (const auto& p : q) { g_feFrame = p.fe; game::Current->DrawShadow(p.m, p.haveFeet ? p.feet : nullptr); }
    g_feFrame = fe;
}
}  // namespace
// shadows asked for while the Umas draw before the world's flush (studio, Hook_PostWorldFlush): the road drawn after
// covered them (Vasya session 32), so they wait and are drawn after the flush

void Underground2::DrawShadow(const D3DXMATRIX& m, const D3DXVECTOR3* feet) {
    if (g_queueShadows) {
        PendingShadow p{m, {}, feet != nullptr, g_feFrame};
        if (feet) { p.feet[0] = feet[0]; p.feet[1] = feet[1]; }
        g_pendingShadows.push_back(p);
        return;
    }
    IDirect3DDevice9* dev = Device();
    uint8_t* fx = *(uint8_t**)(kEffectTable + 0);
    uintptr_t rt = *(uintptr_t*)kCurRenderTarget;
    if (!dev || !fx || !rt) return;
    EnsureDecls(dev);
    void* e = *(void**)(fx + kFxEffect);
    if (!e || !g_worldDecl) return;
    uintptr_t tex = *(uintptr_t*)kCharShadowTex;
    static DWORD nextLook = 0;
    static uintptr_t own = 0;
    if (!tex && !own && GetTickCount() >= nextLook) {  // not set up / not loaded yet: ask again every 2 s
        nextLook = GetTickCount() + 2000;
        unsigned h = reinterpret_cast<unsigned(__cdecl*)(const char*)>(kBStringHash)("CHARACTERSHADOW");
        own = reinterpret_cast<uintptr_t(__cdecl*)(unsigned, int, int)>(kGetTextureInfo)(h, 0, 0);
        static int said = -1;  // log changes only
        if (said != int(own != 0)) {
            said = int(own != 0);
            // shipped in our UmaUG2_FE.BIN (the game has it only in the NIS bundles; tools/extractor/find_texture.py)
            printf("[Uma] shadow texture CHARACTERSHADOW: %s\n", own ? "found" : "not loaded yet (UmaUG2_FE.BIN)");
        }
    }
    if (!tex) tex = own;
    if (!tex) return;
    // lift: was the game's 5 cm (a car's shadow over the road); on her it cut through her shoes (Vasya session 32).
    // 1 cm now; the floor is beaten by a depth bias instead (below), and her feet, drawn first, still hide it
    const float pushed = 0.5f * 0.5f, half = 0.7f * 0.5f, lift = 0.01f;
    float fx2 = m._31, fy2 = m._32;  // model z = her forward
    float l = sqrtf(fx2 * fx2 + fy2 * fy2);
    if (l < 1e-4f) return;
    fx2 /= l; fy2 /= l;
    // centred between her ankles when known: idles and turns move her feet off the root (Vasya 2026-11-09)
    const float cx = feet ? 0.5f * (feet[0].x + feet[1].x) : m._41, cy = feet ? 0.5f * (feet[0].y + feet[1].y) : m._42,
                z = m._43 + lift;
    const float ax = cx + fx2 * 0.15f, ay = cy + fy2 * 0.15f, bx = cx - fx2 * 0.15f, by = cy - fy2 * 0.15f;
    const float dx = fx2 * pushed, dy = fy2 * pushed, sx = -fy2 * half, sy = fx2 * half;
    struct V { float p[3], n[3]; uint32_t c; float uv[2]; };
    const uint32_t col = 0xFF808080;
    V v[4] = {{{ax + dx - sx, ay + dy - sy, z}, {0, 0, 1}, col, {0, 0}},
              {{ax + dx + sx, ay + dy + sy, z}, {0, 0, 1}, col, {1, 0}},
              {{bx - dx + sx, by - dy + sy, z}, {0, 0, 1}, col, {1, 1}},
              {{bx - dx - sx, by - dy - sy, z}, {0, 0, 1}, col, {0, 1}}};
    for (auto& c : v) {  // each corner on the road under it, like the game (slopes, kerbs)
        float h;
        if (g_feFrame) c.p[2] = m._43 + lift;  // menus: no road, a flat floor at her feet
        else if (GroundHeight(c.p[0], c.p[1], m._43 + 1.0f, h) && fabsf(h - m._43) < 1.0f) c.p[2] = h + lift;
    }
    DWORD sZW, sAB, sSrc, sDst, sCull, sBias, sSlope;
    dev->GetRenderState(D3DRS_DEPTHBIAS, &sBias); dev->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &sSlope);
    dev->GetRenderState(D3DRS_ZWRITEENABLE, &sZW); dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &sAB);
    dev->GetRenderState(D3DRS_SRCBLEND, &sSrc); dev->GetRenderState(D3DRS_DESTBLEND, &sDst);
    dev->GetRenderState(D3DRS_CULLMODE, &sCull);
    IDirect3DVertexDeclaration9* savedDecl = nullptr; dev->GetVertexDeclaration(&savedDecl);
    void** vtbl = *(void***)fx;
    void* prevEffect = *(void**)kCurEffect;
    *(void**)kCurEffect = fx;
    ((void(__thiscall*)(void*))vtbl[1])(fx);
    UINT passes = 0;
    if (SUCCEEDED(FxCall<HRESULT>(e, kVtBegin, &passes, (DWORD)0)) && passes > 0) {
        reinterpret_cast<void(__cdecl*)(uintptr_t)>(kSetTextureInfo)(tex);
        *(uintptr_t*)kObjParamsCache = 0;
        reinterpret_cast<void(__cdecl*)(const D3DXMATRIX*, int)>(kSetObjectParams)(
            (const D3DXMATRIX*)0x00872E90 /* eMathIdentityMatrix */, *(int*)(rt + 4));
        FxCall<HRESULT>(e, kVtBeginPass, (UINT)0);
        dev->SetVertexDeclaration(g_worldDecl);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        {   // pulled toward the camera a little: wins over the floor it lies on (slopes between the probed corners)
            const float bias = -0.00001f, slope = -1.0f;
            dev->SetRenderState(D3DRS_DEPTHBIAS, *(const DWORD*)&bias);
            dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, *(const DWORD*)&slope);
        }
        FxCall<HRESULT>(e, kVtCommit);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, v, sizeof(V));
        dev->SetRenderState(D3DRS_DEPTHBIAS, sBias); dev->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, sSlope);
        FxCall<HRESULT>(e, kVtEndPass);
    }
    ((void(__thiscall*)(void*))vtbl[2])(fx);
    FxCall<HRESULT>(e, kVtEnd);  // same order as DrawBatchesPass
    *(void**)kCurEffect = prevEffect;
    // The game may still have WORLD started here (front end: BACKDROP draws with it after our hook and broke,
    // Vasya 2026-11-09): our End closed it, so start it again for the game.
    if (prevEffect == fx) {
        static bool told;
        if (!told) { told = true; printf("[Uma] shadow: WORLD effect was current, restarted for the game\n"); }
        ((void(__thiscall*)(void*))vtbl[1])(fx);
    }
    *(uintptr_t*)kObjParamsCache = 0;
    *(uintptr_t*)0x00870940 = 0;  // sub_5BCC30's "texture already bound" cache: let the game rebind its own
    dev->SetVertexDeclaration(savedDecl); if (savedDecl) savedDecl->Release();
    dev->SetRenderState(D3DRS_ZWRITEENABLE, sZW); dev->SetRenderState(D3DRS_ALPHABLENDENABLE, sAB);
    dev->SetRenderState(D3DRS_SRCBLEND, sSrc); dev->SetRenderState(D3DRS_DESTBLEND, sDst);
    dev->SetRenderState(D3DRS_CULLMODE, sCull);
}

// The patch on the road in front of the player: the road shader setup (0x5BC890 / 0x5BC6F0) projects the texture
// named "HEADLIGHTS" (string at 0x7A3658). ExtraOptions' headlights-off blanks its first letter; so do we while the
// player is an Uma, and put the 'H' back only if we blanked it (ExtraOptions may have it off on its own).
void Underground2::SetPlayerHeadlightPatch(bool on) {
    static bool blanked = false;
    auto* c = (char*)0x007A3658;
    if (on == !blanked) return;
    if (!on && *c != 'H') return;  // already off (ExtraOptions) or not the string we know
    DWORD old; VirtualProtect(c, 1, PAGE_EXECUTE_READWRITE, &old);
    *c = on ? 'H' : 0;
    VirtualProtect(c, 1, old, &old);
    blanked = !on;
    printf("[Uma] player headlight patch %s\n", on ? "back" : "off");
}

void Underground2::SetPlayerEngineMuted(bool muted) {
    static bool patched = false;
    g_engineMuted = muted;
    if (patched || !muted) return;
    auto* slot = (uintptr_t*)kPlayerEngineVtQ15;
    if (*slot != kGetQ15Output) { printf("[Uma] engine vtable slot is %08X, not patched\n", (unsigned)*slot); return; }
    DWORD old; VirtualProtect(slot, 4, PAGE_READWRITE, &old);
    *slot = uintptr_t(&Hook_EngineQ15);
    VirtualProtect(slot, 4, old, &old);
    patched = true;
    printf("[Uma] player engine sound muted\n");
}

void Hook_Collisions();  // TankMode off: Umas light in collisions (below, by DriveOtherUma)
void InstallUmaMassInverse();
extern uintptr_t g_collisionsTarget;
// per contact (World::DoTimestepCollisions 0x5FFA50 calls Contact::Resolve, ecx = Contact: +0xC / +0x10 bodies,
// body +0x12 = dynamic): light only between two moving bodies, walls see her real mass (a wall hit with the whole
// collision pass light stopped her dead, sideways speed too: no sliding, 2026-11-16)
constexpr uintptr_t kCollisionsCall = 0x005FFBA4, kContactResolve = 0x005B2610;

// Sparks (session 19): Collision::AddImpulse 0x5A9620 fires TerrainEffectEmitters::TriggerEffect 0x5DC4C0 (stdcall,
// ret 14h: effect, terrain, intensity, const bVector3* pos, const bVector3* vel): 6 = scrape sparks (call 0x5A97F6,
// sized by the sliding speed), 5 = impact sparks (0x5A989A). A person scraping a wall or bumping a car makes no sparks:
// dropped when the effect lands within kNoSparkRadius of any Uma slot car.
constexpr uintptr_t kScrapeSparkCall = 0x005A97F6, kImpactSparkCall = 0x005A989A, kTriggerEffect = 0x005DC4C0;
constexpr float kNoSparkRadius = 4.0f;
uintptr_t g_sparkTarget[2] = {};
bool __cdecl SparkNearUma(const float* pos) {
    if (!pos || !LiveWorld() || g_slotTypeCount <= 0) return false;
    const int n = std::min(*(int*)(LiveWorld() + 0x10), 128);
    for (int i = 0; i < n; ++i) {
        const uintptr_t car = ((uintptr_t*)(LiveWorld() + 0x1C))[i];
        if (!car) continue;
        const uintptr_t ti = *(uintptr_t*)(car + kCarTypeInfo);
        if (SlotOfType(ti ? *(int*)(ti + 0x840) : -1) < 0) continue;
        const float* c = (const float*)(car + kCarPos);
        const float dx = c[0] - pos[0], dy = c[1] - pos[1], dz = c[2] - pos[2];
        if (dx * dx + dy * dy + dz * dz < kNoSparkRadius * kNoSparkRadius) return true;
    }
    return false;
}
#define UMA_SPARK_HOOK(N)                                                                                 \
    __declspec(naked) void Hook_Spark##N() {                                                              \
        __asm { pushad }                                                                                  \
        __asm { push dword ptr [esp + 32 + 16] }  /* pos: 4th arg (after pushad + return address) */     \
        __asm { call SparkNearUma }                                                                       \
        __asm { add esp, 4 }                                                                              \
        __asm { test al, al }                                                                             \
        __asm { popad }                                                                                   \
        __asm { jz go##N }                                                                                \
        __asm { ret 14h }                                                                                 \
        __asm { go##N: jmp dword ptr [g_sparkTarget + N * 4] }                                            \
    }
UMA_SPARK_HOOK(0)
UMA_SPARK_HOOK(1)
#undef UMA_SPARK_HOOK

// AI Uma cars get no engine throttle (session 20): their speed is set by the runner, and the AI's own full throttle
// spun the wheels into burnouts when a spurt sped her up. CarDriver::SetThrottle 0x5EB910 (13 bytes: mov eax,
// [esp+4]; mov [ecx+20Ch], eax; retn 4) is replaced whole; drivers of AI Uma cars (OtherUmas, each step) get 0.

void __stdcall UmaSetThrottle(uintptr_t drv, float v) {
    for (int i = 0; i < g_umaAiDrvCount; ++i)
        if (g_umaAiDrv[i] == drv) { v = 0; break; }
    *(float*)(drv + 0x20C) = v;
}

__declspec(naked) void Hook_SetThrottle() {
    __asm {
        mov eax, [esp + 4]
        pushad
        push eax
        push ecx
        call UmaSetThrottle
        popad
        retn 4
    }
}

void InstallUmaThrottle() {
    static const uint8_t expect[13] = {0x8B, 0x44, 0x24, 0x04, 0x89, 0x81, 0x0C, 0x02, 0x00, 0x00, 0xC2, 0x04, 0x00};
    auto* p = (uint8_t*)0x005EB910;
    if (memcmp(p, expect, 13)) { printf("[Uma] SetThrottle 005EB910 has unknown bytes: AI Umas keep their throttle\n"); return; }
    DWORD o; VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &o);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&Hook_SetThrottle) - (uintptr_t(p) + 5));
    VirtualProtect(p, 5, o, &o);
    printf("[Uma] AI Uma cars: no engine throttle (SetThrottle hooked)\n");
}

// AI Umas stay on physics (session 20, AIDIAG): away from the player the race AI moves a car off the PhysicsMover
// (Car::SetMovementMode 0x5F46A0; RaceCarController::Think 0x42C2DE and other AICarController paths) onto a simple
// mover we can't drive; there she ran the car's own 22-26 m/s instead of her runner's 32 (easy to leave behind) and
// jumped on the minimap. SetMovementMode's entry (push -1; push 779BA2h, 7 bytes) is hooked: during a race (stage 4) a
// switch of an AI Uma car from mode 1 to a simple mover (2 traffic, 3 mellow, 4 belt) is dropped; mode 0 (deactivate),
// NIS and everything outside the race pass.
bool __stdcall UmaKeepPhysics(uintptr_t car, int mode) {
    if (mode < 2 || mode > 4 || *(int*)(car + kCarMoveMode) != 1) return false;
    const int* race = *(const int**)kCurrentRace;
    if (!race || race[0] != 4) return false;
    for (int i = 0; i < g_umaAiCarCount; ++i)
        if (g_umaAiCar[i] == car) return true;
    return false;
}

uintptr_t g_moveModeBack = 0x005F46A7;
__declspec(naked) void Hook_SetMovementMode() {
    __asm {
        mov eax, [esp + 4]
        pushad
        push eax
        push ecx
        call UmaKeepPhysics
        test al, al
        popad
        jz pass
        retn 4
    pass:
        push -1
        push 0x00779BA2
        jmp dword ptr [g_moveModeBack]
    }
}

void InstallUmaKeepPhysics() {
    static const uint8_t expect[7] = {0x6A, 0xFF, 0x68, 0xA2, 0x9B, 0x77, 0x00};
    auto* p = (uint8_t*)0x005F46A0;
    if (memcmp(p, expect, 7)) { printf("[Uma] SetMovementMode 005F46A0 has unknown bytes: AI Umas may leave physics\n"); return; }
    DWORD o; VirtualProtect(p, 7, PAGE_EXECUTE_READWRITE, &o);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&Hook_SetMovementMode) - (uintptr_t(p) + 5));
    p[5] = 0x90; p[6] = 0x90;
    VirtualProtect(p, 7, o, &o);
    printf("[Uma] AI Uma cars kept on physics in races (SetMovementMode hooked)\n");
}

// Player reset in a race (session 20, Vasya: after going through a barrier the game's reset put her on the road on the
// wrong side of it). Every second while the race is on and her progress grows (she runs the track) her position is
// kept; Car::ResetCore 0x5F52C0 (thiscall car, bVector3* pos, float speed, u16 heading) for her car in a race gets the
// position from >= 3 s back instead. Entry hooked: push ebp; mov ebp, esp; and esp, -16 (6 bytes).
struct ResetSample { float p[4]; DWORD t; };
ResetSample g_resetRing[8];
int g_resetHead = 0, g_resetCount = 0;
float g_resetLastProgress = -1;
DWORD g_resetLastT = 0;

void SamplePlayerTrack(uintptr_t car) {
    const float prog = RaceProgressOf(car);
    if (prog < 0) { g_resetCount = 0; g_resetLastProgress = -1; return; }
    const DWORD now = g_worldMs;
    if (now - g_resetLastT < 1000) return;
    g_resetLastT = now;
    const bool runs = g_resetLastProgress >= 0 && prog > g_resetLastProgress;
    g_resetLastProgress = prog;
    if (!runs) return;
    ResetSample& r = g_resetRing[g_resetHead];
    memcpy(r.p, (const void*)(car + kCarPos), 12); r.p[3] = 0; r.t = now;
    g_resetHead = (g_resetHead + 1) % 8;
    g_resetCount = std::min(g_resetCount + 1, 8);
}

void __stdcall UmaResetPos(uintptr_t car, float** slot) {
    static float pos[4];
    if (!g_resetCount || car != PlayerCar() || RaceProgressOf(car) < 0) return;
    const DWORD now = g_worldMs;
    for (int k = 1; k <= g_resetCount; ++k) {
        const ResetSample& r = g_resetRing[(g_resetHead - k + 8) % 8];
        if (now - r.t >= 3000 || k == g_resetCount) {
            memcpy(pos, r.p, 16);
            *slot = pos;
            printf("[Uma] player reset to her track position from %.1f s ago\n", (now - r.t) / 1000.0f);
            g_resetCount = 0;  // a second reset right away goes where the game puts her
            return;
        }
    }
}

uintptr_t g_resetCoreBack = 0x005F52C6;
__declspec(naked) void Hook_ResetCore() {
    __asm {
        pushad
        lea eax, [esp + 36]
        push eax
        push ecx
        call UmaResetPos
        popad
        push ebp
        mov ebp, esp
        and esp, 0FFFFFFF0h
        jmp dword ptr [g_resetCoreBack]
    }
}

void InstallUmaReset() {
    static const uint8_t expect[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};
    auto* p = (uint8_t*)0x005F52C0;
    if (memcmp(p, expect, 6)) { printf("[Uma] ResetCore 005F52C0 has unknown bytes: game reset kept\n"); return; }
    DWORD o; VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &o);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&Hook_ResetCore) - (uintptr_t(p) + 5));
    p[5] = 0x90;
    VirtualProtect(p, 6, o, &o);
    printf("[Uma] player reset in races goes back along her track (ResetCore hooked)\n");
}

bool Underground2::InstallSimTick(void (*simTick)(float)) {    g_simTick = simTick;
    g_stepTarget = HookCall(kWorldStepCall, (void*)&Hook_WorldStep, "world step", kWorldStep);
    g_collisionsTarget = HookCall(kCollisionsCall, (void*)&Hook_Collisions, "contact resolve", kContactResolve);
    InstallUmaMassInverse();
    InstallUmaSilentSfx();
    InstallUmaThrottle();
    InstallUmaKeepPhysics();
    InstallUmaReset();
    g_sparkTarget[0] = HookCall(kScrapeSparkCall, (void*)&Hook_Spark0, "scrape sparks", kTriggerEffect);
    g_sparkTarget[1] = HookCall(kImpactSparkCall, (void*)&Hook_Spark1, "impact sparks", kTriggerEffect);
    char asi[MAX_PATH] = {};
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&Hook_LightLookup, &self);
    GetModuleFileNameA(self, asi, MAX_PATH);
    std::string flag = asi;
    flag = flag.substr(0, flag.find_last_of('.')) + ".showslots";  // Scripts\NFSUma.showslots (debug)
    g_showSlots = GetFileAttributesA(flag.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (g_showSlots)
    {
        g_lightLookup = HookCall(0x005E690C, (void*)&Hook_LightLookup, "section update", 0x005DFEB0);
        g_gridElev = HookCall(0x00622587, (void*)&Hook_GridElevation, "shadow grid elevation", 0x005E7E70);
    }
    g_carEffect = HookCall(0x0061FB92, (void*)&Hook_CarEffect, "car effect", 0x00615CC0);  // no smoke from slot cars
    g_feCarRender = HookCall(0x00631229, (void*)&Hook_FeCarRender, "menu car render", 0x00620AE0);  // no box in menus
    g_criCtor = HookCall(0x0063A5DE, (void*)&Hook_CriCtor, "car render info ctor", 0x00638190);  // slot render box
    g_carRender = HookCall(0x00631881, (void*)&Hook_CarRender<&g_carRender>, "car render", 0x00620AE0);
    g_carReflRender = HookCall(0x0063169E, (void*)&Hook_CarRender<&g_carReflRender>, "car reflection render", 0x00620AE0);
    // AI / traffic cars go through RenderFast 0x6162E0 at 0x6318E5 (RenderCars): hooked for the cardebug timing (session 39)
    g_carFastRender = HookCall(0x006318E5, (void*)&Hook_CarRender<&g_carFastRender>, "car render fast", 0x006162E0);
    return g_stepTarget != 0;
}

// --- Phase 3: Uma car slots ---------------------------------------------------------------------------------------
// LoadChunks 0x577AB0 calls CallChunkLoader 0x570D70 (cdecl bChunk*) once per chunk, from this one site. The car type
// chunk 0x34600 goes to LoaderCarInfo 0x636BE0 (via LoaderTable 0x7FA898, which Unlimiter replaces with its own hook):
// CarTypeInfoArray = (chunk + 23) & ~15, 0x890 bytes per type; Unlimiter counts types as (chunk size - 8) / 0x890 and
// patches every count from that. So the chunk is handed on enlarged, with our types after the stock ones; the game
// and Unlimiter take them as ordinary types. Without Unlimiter the game's own count (0x636C24) would ignore them.
namespace {
constexpr uintptr_t kChunkLoaderCall = 0x00577AC7, kCallChunkLoader = 0x00570D70;
constexpr uint32_t kChunkCarTypes = 0x34600, kCtiSize = 0x890;
constexpr int kCtiName = 0x00, kCtiBaseModel = 0x20, kCtiGeometry = 0x40, kCtiGeometryLzc = 0x60, kCtiManufacturer = 0xC0,
              kCtiNameHash = 0xD0,
              kCtiIndex = 0x840;
std::vector<Game::CarSlot> g_slots;
uintptr_t g_chunkLoaderTarget;
int g_firstSlotType = -1, g_slotTypeCount = 0;  // our types: indices first .. first + count - 1
std::vector<std::string> g_slotDonors;          // donor type name of each added type
std::vector<std::string> g_slotOutfits;         // its outfit names, '|'-separated
std::vector<std::string> g_slotDirs;            // its UG2 folder (DBM.bin, GEOMETRY.BIN)
std::vector<int> g_slotIndex;                   // its index in g_slots (slots with a missing donor are skipped)
uint8_t* g_bigChunk;  // never freed: CarTypeInfoArray points into it for the life of the game

uint32_t StringHash(const char* s) {  // bStringHash
    uint32_t h = 0xFFFFFFFF;
    while (*s) h = h * 33 + uint8_t(*s++);
    return h;
}

constexpr uint32_t kMaxCarTypes = 254;  // see EnlargeCarTypes

uint8_t* EnlargeCarTypes(uint8_t* chunk) {
    uint32_t size = *(uint32_t*)(chunk + 4);
    const uint8_t* types = (const uint8_t*)((uintptr_t(chunk) + 23) & ~uintptr_t(15));
    uint32_t count = (size - 8) / kCtiSize;
    std::vector<std::pair<const Game::CarSlot*, int>> donors;  // slot, donor type
    for (const auto& s : g_slots) {
        int d = -1;
        for (uint32_t t = 0; t < count; ++t)
            if (!_stricmp((const char*)(types + t * kCtiSize + kCtiName), s.donor)) d = int(t);
        if (d < 0) { printf("[Uma] car slot %s: donor %s not found, skipped\n", s.name, s.donor); continue; }
        // CTI geometry paths are char[32]: "CARS\" + name + "\GEOMETRY.BIN" leaves 13 characters for the name
        if (strlen(s.name) > 13) { printf("[Uma] car slot %s: name longer than 13 characters, skipped\n", s.name); continue; }
        // Unlimiter keeps the count in bytes (QuantCarType 0x89D2E0 = count + 1); its imm8 compares are widened
        // after it ran (WidenCarCountCompares)
        if (count + donors.size() >= kMaxCarTypes) { printf("[Uma] car slot %s: car type limit %d reached, skipped\n", s.name, kMaxCarTypes); continue; }
        donors.push_back({&s, d});
    }
    if (donors.empty()) return chunk;
    uint32_t newSize = size + uint32_t(donors.size()) * kCtiSize;
    // chunk 16-aligned -> the array starts at chunk + 16, right after the header and 8 bytes of padding
    g_bigChunk = (uint8_t*)_aligned_malloc(8 + newSize, 16);
    *(uint32_t*)g_bigChunk = kChunkCarTypes;
    *(uint32_t*)(g_bigChunk + 4) = newSize;
    memset(g_bigChunk + 8, 0, 8);
    uint8_t* out = g_bigChunk + 16;
    memcpy(out, types, count * kCtiSize);
    g_firstSlotType = int(count);
    g_slotTypeCount = int(donors.size());
    for (size_t k = 0; k < donors.size(); ++k) {
        const auto& [s, donor] = donors[k];
        uint8_t* cti = out + (count + k) * kCtiSize;
        memcpy(cti, types + donor * kCtiSize, kCtiSize);
        // the type's own names: its car files are asked for as CARS\<name>\..., which RedirectCarPath serves
        char path[32];
        memset(cti + kCtiName, 0, 32);
        strncpy_s((char*)cti + kCtiName, 32, s->name, _TRUNCATE);
        memset(cti + kCtiBaseModel, 0, 32);
        strncpy_s((char*)cti + kCtiBaseModel, 32, s->name, _TRUNCATE);
        snprintf(path, sizeof path, "CARS\\%s\\GEOMETRY.BIN", s->name);
        memcpy(cti + kCtiGeometry, path, 32);
        snprintf(path, sizeof path, "CARS\\%s\\GEOMETRY.LZC", s->name);
        memcpy(cti + kCtiGeometryLzc, path, 32);
        *(uint32_t*)(cti + kCtiNameHash) = StringHash((const char*)cti + kCtiName);
        // car select logo: Unlimiter shows CARSELECT_MANUFACTURER_<this> (texture in NFSUmaData\UmaUG2_FE.BIN)
        memset(cti + kCtiManufacturer, 0, 16);
        strcpy_s((char*)cti + kCtiManufacturer, 16, "UMA");
        *(int*)(cti + kCtiIndex) = int(count + k);
        g_slotDonors.push_back(s->donor);
        g_slotOutfits.push_back(s->outfits);
        g_slotDirs.push_back(s->files);
        g_slotIndex.push_back(int(s - g_slots.data()));
        printf("[Uma] car slot %s = type %d (copy of %s)\n", s->name, int(count + k), s->donor);
    }
    return g_bigChunk;
}

// Quick race cars unlocked at boot: two int lists (North America / rest of world), start and end pointers as
// immediates. Unlimiter rebuilds them inside its car type loader and adds an added car only if its
// UnlimiterData\<NAME>.ini says InitiallyUnlocked = 1, so after it ran we add our types ourselves.
constexpr uintptr_t kUnlockNaStart = 0x00529D22, kUnlockNaEnd = 0x00529D2E, kUnlockRowStart = 0x00529D3B,
                    kUnlockRowEnd = 0x00529D48;

std::vector<int> g_unlockNa, g_unlockRow;  // never freed: the game reads them

void Patch32(uintptr_t at, uint32_t v) {
    DWORD old; VirtualProtect((void*)at, 4, PAGE_EXECUTE_READWRITE, &old);
    *(uint32_t*)at = v;
    VirtualProtect((void*)at, 4, old, &old);
}

void UnlockList(uintptr_t startImm, uintptr_t endImm, std::vector<int>& list) {
    const int* b = *(const int**)startImm; const int* e = *(const int**)endImm;
    list.assign(b, e);
    for (int t = g_firstSlotType; t < g_firstSlotType + g_slotTypeCount; ++t)
        if (std::find(list.begin(), list.end(), t) == list.end()) list.push_back(t);
    Patch32(startImm, uint32_t(uintptr_t(list.data())));
    Patch32(endImm, uint32_t(uintptr_t(list.data() + list.size())));
}

// Parts. Part DB = bList of packs (head 0x8A2B68); pack node: +0x24 car type name hash table, +0x28 its size, +0x34
// CarPart[14 B], +0x38 count. A part belongs to the type types[part+7], and car-specific model names are built from
// that type's name. Our type gets a copy of the donor's parts with +7 = a new type table entry hash(our name), in an
// extra pack at the end of the list, so no existing part index moves (Ug2Online upload.cpp LinkPack, tested there).
// Their models (UMA_..._KIT00_BODY_A ...) are found in no geometry: the slot draws nothing of its own.
constexpr uint32_t kChunkCarParts = 0x80034602;
constexpr uintptr_t kCarPartDB = 0x008A2B68, kMasterPack = 0x008A1CC8, kTypeHashTable = 0x008A1CB8,
                    kTypeHashTableSize = 0x008A1CBC;
constexpr uint32_t kPackTypes = 0x24, kPackTypeCount = 0x28, kPackParts = 0x34, kPackCount = 0x38, kPackSize = 0x48,
                   kPartSize = 14;
bool g_partsBuilt;

// Outfits (customization Outfit = Unlimiter attachment 0 = slot DAMAGE_FRONT 47, listed by Unlimiter's GetPartsList
// for any part of the type with that slot's part id). One part per outfit, appended after the type's clones (the
// pack stays sorted by type index). Upgrade level 0 = unlocked everywhere (QuickRaceUnlocker 0x529D60). An empty
// attribute list (copied from any master part that has one): no CARBONFIBRE, no slot-disabling attributes. No model
// is found for it, so nothing is drawn; the name in the list comes from Hook_GetPartName.
constexpr int kSlotDamageFront = 47;
constexpr uintptr_t kCarPartSlotMap = 0x00802960;
struct OutfitPart { int type; int index; size_t offset; const uint8_t* part; std::string name; };
std::vector<OutfitPart> g_outfits;

void AddOutfitParts(std::vector<uint8_t>& clones, int k, uint8_t typeIndex, const char* typeName, const uint8_t* parts,
                    uint32_t partCount, uintptr_t master) {
    std::string list = g_slotOutfits[k];
    if (list.empty()) return;
    // No stock part has an empty list (Vasya test 2026-11-10): take the shortest one without the attributes that
    // matter for a selectable part: CARBONFIBRE (lists it apart), 0xE80A3B62 (slots it disables), 0x4732DA07 (name).
    const uint8_t* lists = *(const uint8_t**)(master + 0x14);  // attribute lists: i16 count + u16 attribute indices
    const uint32_t* attrs = *(const uint32_t**)(master + 0x1C);  // attributes: {u32 key, u32 value}
    const uint32_t avoid[] = {StringHash("CARBONFIBRE"), 0xE80A3B62, 0x4732DA07};
    int emptyList = -1, best = 1 << 30;
    for (uint32_t i = 0; i < partCount; ++i) {
        uint16_t off = *(const uint16_t*)(parts + i * kPartSize + 10);
        const int16_t* l = (const int16_t*)(lists + off * 2);
        if (l[0] < 0 || l[0] >= best) continue;
        bool ok = true;
        for (int a = 0; a < l[0] && ok; ++a)
            for (uint32_t key : avoid) if (attrs[uint16_t(l[1 + a]) * 2] == key) ok = false;
        if (ok) { emptyList = off; best = l[0]; }
    }
    if (emptyList < 0 || clones.empty()) { printf("[Uma] car slot %s: no usable attribute list, outfits skipped\n", typeName); return; }
    {
        const int16_t* l = (const int16_t*)(lists + emptyList * 2);
        printf("[Uma] outfit parts use attribute list %d (%d attributes:", emptyList, l[0]);
        for (int a = 0; a < l[0]; ++a) printf(" %08X=%08X", attrs[uint16_t(l[1 + a]) * 2], attrs[uint16_t(l[1 + a]) * 2 + 1]);
        printf(")\n");
    }
    uint8_t template_[kPartSize];
    memcpy(template_, &clones[clones.size() - kPartSize], kPartSize);  // one of this type's clones
    int partId = ((const int*)kCarPartSlotMap)[kSlotDamageFront];
    int idx = 0;
    for (size_t a = 0; a <= list.size();) {
        size_t b = list.find('|', a);
        if (b == std::string::npos) b = list.size();
        std::string name = list.substr(a, b - a);
        a = b + 1;
        if (name.empty()) continue;
        char hashName[64];
        snprintf(hashName, sizeof hashName, "%s_OUTFIT_%02d", typeName, idx);
        uint8_t p[kPartSize];
        memcpy(p, template_, kPartSize);
        *(uint32_t*)(p + 0) = StringHash(hashName);
        p[4] = uint8_t(partId);
        p[5] = 0;
        p[7] = typeIndex;
        *(uint16_t*)(p + 10) = uint16_t(emptyList);
        g_outfits.push_back({g_firstSlotType + k, idx, clones.size(), nullptr, name});
        clones.insert(clones.end(), p, p + kPartSize);
        printf("[Uma] car slot %s: outfit %d %s (part id %d)\n", typeName, idx, name.c_str(), partId);
        ++idx;
    }
}

// Parts from a slot's DBM.bin (NFSUmaData\<SLOT>\UG2\, Binary export, Underground2Dbm.h). Parts refer to the MASTER
// pack's tables by 16-bit offsets, and GetNextAppliedAttribute 0x60FEF0 / GetModelNameHash 0x60FF80 read only those
// (Ug2Online RE_NOTES "Part lists"), so our strings, attribute lists, attributes and model entries are appended to
// COPIES of the master tables (Ug2Online upload.cpp BuildFromList, confirmed there); the parts themselves go into our
// own pack like the clones. Game layout as Binary assembles it (DBModelPartManager / CPStruct.Assemble):
//   part: +0 bStringHash(PartLabel), +4 CarPartGroupID, +5 u16 UpgradeGroupID, +7 type index, +8 debug name (string
//         offset / 4), +10 attribute list (u16 units) or 0xFFFF = none, +12 model entry or 0xFFFF = none
//   attribute {key, value}: Bool 0/1, Int, Float bits, Key bStringHash(name) (-1 if empty), String string offset / 4
//   model entry (36 B): templated {u16 1, u16 concatenator string or 0xFFFF, 8 x name string -> pointer at load},
//         plain {u16 0, u16 0xFFFF, 8 x bStringHash(name) or -1}
constexpr uint32_t kPackStrings = 0x0C, kPackStringBytes = 0x10, kPackLists = 0x14, kPackAttrs = 0x1C,
                   kPackAttrCount = 0x20, kPackModels = 0x2C, kPackModelCount = 0x30, kModelSize = 36;
constexpr uintptr_t kStringTable = 0x008A1CB0, kStringTableSize = 0x008A1CB4, kModelsTable = 0x008A1CC4;

struct TableAdds {
    uintptr_t master;
    const uint8_t* strings; uint32_t stringBytes, base;
    std::vector<uint8_t> addStr; std::map<std::string, uint32_t> strAt;
    const uint16_t* lists; uint32_t listUnits;
    std::vector<uint16_t> addLists; std::map<std::vector<uint16_t>, uint32_t> listAt;
    const uint32_t* attrs; uint32_t attrCount;
    std::vector<uint32_t> addAttrs; std::map<uint64_t, uint32_t> attrAt;
    const uint8_t* models; uint32_t modelCount;
    struct Model { uint8_t e[kModelSize]; uint32_t nameStr[8]; };
    std::vector<Model> addModels;

    bool Begin(uintptr_t m) {
        master = m;
        strings = *(const uint8_t**)(m + kPackStrings); stringBytes = *(uint32_t*)kStringTableSize;
        base = (stringBytes + 3) & ~3u;
        lists = *(const uint16_t**)(m + kPackLists);
        attrs = *(const uint32_t**)(m + kPackAttrs); attrCount = *(uint32_t*)(m + kPackAttrCount);
        models = *(const uint8_t**)(m + kPackModels); modelCount = *(uint32_t*)(m + kPackModelCount);
        // the lists' size is not stored: the loaded chunk (0x3460C) has its header right before the data
        if (!strings || !lists || !attrs || !models || ((const uint32_t*)lists)[-2] != 0x3460C) return false;
        listUnits = ((const uint32_t*)lists)[-1] / 2;
        for (uint32_t i = attrCount; i-- > 0;) attrAt[(uint64_t(attrs[2 * i]) << 32) | attrs[2 * i + 1]] = i;
        return true;
    }
    uint32_t Str(const std::string& s) {
        auto it = strAt.find(s);
        if (it != strAt.end()) return it->second;
        uint32_t off = (base + uint32_t(addStr.size())) / 4;
        addStr.insert(addStr.end(), s.begin(), s.end());
        do addStr.push_back(0); while (addStr.size() % 4);
        return strAt[s] = off;
    }
    uint32_t Attr(uint32_t k, uint32_t v) {
        uint64_t key = (uint64_t(k) << 32) | v;
        auto it = attrAt.find(key);
        if (it != attrAt.end()) return it->second;
        uint32_t i = attrCount + uint32_t(addAttrs.size()) / 2;
        addAttrs.push_back(k); addAttrs.push_back(v);
        return attrAt[key] = i;
    }
    uint32_t List(const std::vector<uint16_t>& l) {
        auto it = listAt.find(l);
        if (it != listAt.end()) return it->second;
        uint32_t off = listUnits + uint32_t(addLists.size());
        addLists.insert(addLists.end(), l.begin(), l.end());
        return listAt[l] = off;
    }
    bool Fits() const {
        return (base + addStr.size()) / 4 < 0xFFFF && listUnits + addLists.size() < 0xFFFF &&
               attrCount + addAttrs.size() / 2 < 0xFFFF && modelCount + addModels.size() < 0xFFFF;
    }
    // new tables (never freed: parts point into them by offset); the old content first, so stock offsets stay
    void Commit() {
        if (addStr.empty() && addLists.empty() && addAttrs.empty() && addModels.empty()) return;
        uint32_t strTotal = base + uint32_t(addStr.size());
        auto* ns = new uint8_t[strTotal];
        memcpy(ns, strings, stringBytes); memset(ns + stringBytes, 0, base - stringBytes);
        if (!addStr.empty()) memcpy(ns + base, addStr.data(), addStr.size());
        // lists: keep a chunk-like header in front, so the size can be read the same way again (other mods)
        auto* nlRaw = new uint32_t[2 + (listUnits + addLists.size() + 1) / 2];
        nlRaw[0] = 0x3460C; nlRaw[1] = uint32_t((listUnits + addLists.size()) * 2);
        auto* nl = (uint16_t*)(nlRaw + 2);
        memcpy(nl, lists, listUnits * 2);
        if (!addLists.empty()) memcpy(nl + listUnits, addLists.data(), addLists.size() * 2);
        auto* na = new uint32_t[2 * attrCount + addAttrs.size()];
        memcpy(na, attrs, attrCount * 8);
        if (!addAttrs.empty()) memcpy(na + 2 * attrCount, addAttrs.data(), addAttrs.size() * 4);
        auto* nm = new uint8_t[(modelCount + addModels.size()) * kModelSize];
        memcpy(nm, models, modelCount * kModelSize);
        for (size_t i = 0; i < addModels.size(); ++i) {
            Model m = addModels[i];
            if (m.e[0])  // templated: string pointers, as the loader fixes them up
                for (int k = 0; k < 8; ++k) {
                    uint32_t p = m.nameStr[k] == 0xFFFFFFFFu ? 0xFFFFFFFFu : uint32_t(uintptr_t(ns + 4 * m.nameStr[k]));
                    memcpy(m.e + 4 + 4 * k, &p, 4);
                }
            memcpy(nm + (modelCount + i) * kModelSize, m.e, kModelSize);
        }
        *(uint8_t**)(master + kPackStrings) = ns; *(uint32_t*)(master + kPackStringBytes) = strTotal;
        *(uint8_t**)kStringTable = ns; *(uint32_t*)kStringTableSize = strTotal;
        *(uint16_t**)(master + kPackLists) = nl;
        *(uint32_t**)(master + kPackAttrs) = na; *(uint32_t*)(master + kPackAttrCount) = attrCount + uint32_t(addAttrs.size()) / 2;
        *(uint8_t**)(master + kPackModels) = nm; *(uint32_t*)(master + kPackModelCount) = modelCount + uint32_t(addModels.size());
        *(uint8_t**)kModelsTable = nm;
        printf("[Uma] part tables extended: +%zu string bytes, +%zu list units, +%zu attributes, +%zu model entries\n",
               addStr.size(), addLists.size(), addAttrs.size() / 2, addModels.size());
    }
};

// Appends one slot's DBM parts (type table entry typeIndex); false = no usable DBM.bin (the donor's parts are used).
bool AddDbmParts(TableAdds& t, std::vector<uint8_t>& out, int k, uint8_t typeIndex, const char* typeName) {
    std::string path = g_slotDirs[k] + "DBM.bin", err;
    Dbm dbm;
    if (!dbm.Read(path, err)) {
        if (err != "missing") printf("[Uma] %s: %s - the donor's parts are used\n", path.c_str(), err.c_str());
        return false;
    }
    const int outfitId = ((const int*)kCarPartSlotMap)[kSlotDamageFront];
    int outfit = 0;
    for (const auto& p : dbm.parts) {
        uint8_t c[kPartSize];
        *(uint32_t*)(c + 0) = StringHash(p.label.c_str());
        c[4] = p.group;
        memcpy(c + 5, &p.upgrade, 2);
        c[7] = typeIndex;
        uint16_t name = uint16_t(t.Str(p.debug)), list = 0xFFFF, model = 0xFFFF;
        if (!p.attrs.empty()) {
            std::vector<uint16_t> l{uint16_t(p.attrs.size())};
            for (const auto& a : p.attrs) {
                uint32_t v = a.value;
                if (a.type == Dbm::Key) v = a.text.empty() ? 0xFFFFFFFFu : StringHash(a.text.c_str());
                else if (a.type == Dbm::String) v = a.hasText ? t.Str(a.text) : 0xFFFFFFFFu;
                l.push_back(uint16_t(t.Attr(a.key, v)));
            }
            list = uint16_t(t.List(l));
        }
        if (p.hasLod) {
            TableAdds::Model m{};
            uint16_t concat = 0xFFFF;
            if (p.lod.templated) {
                m.e[0] = 1;
                if (p.lod.hasConcat) concat = uint16_t(t.Str(p.lod.concat));
            }
            memcpy(m.e + 2, &concat, 2);
            for (int g = 0; g < 8; ++g) {
                m.nameStr[g] = 0xFFFFFFFFu;
                uint32_t v = 0xFFFFFFFFu;
                if (p.lod.has[g]) {
                    if (p.lod.templated) { m.nameStr[g] = t.Str(p.lod.geom[g]); v = 0; }
                    else v = StringHash(p.lod.geom[g].c_str());
                }
                memcpy(m.e + 4 + 4 * g, &v, 4);
            }
            model = uint16_t(t.modelCount + t.addModels.size());
            t.addModels.push_back(m);
        }
        memcpy(c + 8, &name, 2); memcpy(c + 10, &list, 2); memcpy(c + 12, &model, 2);
        if (p.group == outfitId) {  // an outfit: the customization Outfit list, in file order
            g_outfits.push_back({g_firstSlotType + k, outfit, out.size(), nullptr, p.debug});
            printf("[Uma] car slot %s: outfit %d %s\n", typeName, outfit++, p.debug.c_str());
        }
        out.insert(out.end(), c, c + kPartSize);
    }
    printf("[Uma] car slot %s: %zu parts from %s\n", typeName, dbm.parts.size(), path.c_str());
    return true;
}

const OutfitPart* FindOutfit(const void* part) {
    for (const auto& o : g_outfits)
        if (o.part == part) return &o;
    return nullptr;
}

void BuildSlotParts() {
    uintptr_t master = *(uintptr_t*)kMasterPack;
    if (g_partsBuilt || !master || g_slotTypeCount <= 0) return;
    g_partsBuilt = true;
    const uint8_t* cti = *(const uint8_t**)0x008A1CCC;  // CarTypeInfoArray
    const uint32_t* types = *(const uint32_t**)(master + kPackTypes);
    uint32_t typeCount = *(uint32_t*)(master + kPackTypeCount);
    const uint8_t* parts = *(const uint8_t**)(master + kPackParts);
    uint32_t partCount = *(uint32_t*)(master + kPackCount);
    if (typeCount + g_slotTypeCount > 255) { printf("[Uma] car slots: part type table full (%u)\n", typeCount); return; }
    // the type table + our names (never freed; the game and every part refer to it)
    auto* newTypes = new uint32_t[typeCount + g_slotTypeCount];
    memcpy(newTypes, types, typeCount * 4);
    std::vector<uint8_t> clones;
    TableAdds tables;
    const bool tablesOk = tables.Begin(master);
    if (tablesOk && g_showSlots) {  // debug: how the donor's BASE (0) and BODY (5) parts are filled
        const char* strs = (const char*)tables.strings;
        const uint32_t donorHash = StringHash(g_slotDonors.empty() ? "COROLLA" : g_slotDonors[0].c_str());
        for (uint32_t i = 0; i < partCount; ++i) {
            const uint8_t* p = parts + i * kPartSize;
            if (p[7] >= typeCount || types[p[7]] != donorHash || (p[4] != 0 && p[4] != 5)) continue;
            const uint16_t nm = *(const uint16_t*)(p + 8), list = *(const uint16_t*)(p + 10), model = *(const uint16_t*)(p + 12);
            printf("[Uma] DONOR part group %d label %08X upgrade %04X lvl %d name '%s' list %04X model %04X\n", p[4],
                   *(const uint32_t*)p, *(const uint16_t*)(p + 5), p[5] >> 5, nm != 0xFFFF ? strs + nm * 4 : "-", list, model);
            if (list != 0xFFFF)
                for (uint16_t a = 0, n = tables.lists[list]; a < n; ++a) {
                    const uint32_t* at = tables.attrs + 2 * tables.lists[list + 1 + a];
                    printf("[Uma]     attr key %08X value %08X\n", at[0], at[1]);
                }
            if (model != 0xFFFF) {
                const uint8_t* m = tables.models + model * kModelSize;
                const uint16_t cc = *(const uint16_t*)(m + 2);
                printf("[Uma]     model templated %d concat %04X '%s':", *(const uint16_t*)m, cc, cc != 0xFFFF ? strs + cc * 4 : "-");
                for (int g = 0; g < 8; ++g) {
                    const uint32_t v = *(const uint32_t*)(m + 4 + 4 * g);
                    if (*(const uint16_t*)m && v != 0xFFFFFFFFu) printf(" [%d]'%s'", g, (const char*)uintptr_t(v));
                    else printf(" [%d]%08X", g, v);
                }
                printf("\n");
            }
        }
    }
    if (!tablesOk) printf("[Uma] car slots: master part tables not as expected, DBM.bin files not used\n");
    for (int k = 0; k < g_slotTypeCount; ++k) {
        const char* donor = g_slotDonors[k].c_str();
        const uint8_t* our = cti + (g_firstSlotType + k) * kCtiSize;
        uint32_t donorHash = StringHash(donor);
        uint8_t index = uint8_t(typeCount + k);
        newTypes[index] = *(const uint32_t*)(our + kCtiNameHash);
        if (tablesOk && AddDbmParts(tables, clones, k, index, (const char*)our)) continue;
        // only what SetStockParts 0x637040 takes: FindPartWithLevel 0x61BC80 = the first part of the slot with
        // upgrade level (CarPart+5 >> 5) 0. Per part id (CarPart+4) the first level-0 part; kits, styles and
        // upgrades are left out. Debug name: CarPart+8 u16, x4 into CarPartStringTable 0x8A1CB0.
        const char* strings = *(const char**)0x008A1CB0;
        bool seen[256] = {};
        int n = 0;
        for (uint32_t i = 0; i < partCount; ++i) {
            const uint8_t* p = parts + i * kPartSize;
            if (p[7] >= typeCount || types[p[7]] != donorHash) continue;
            if ((p[5] >> 5) != 0 || seen[p[4]]) continue;
            seen[p[4]] = true;
            uint16_t nameOff = *(const uint16_t*)(p + 8);
            printf("[Uma]   part id %3d %s\n", int(int8_t(p[4])), strings && nameOff != 0xFFFF ? strings + nameOff * 4 : "?");
            clones.insert(clones.end(), p, p + kPartSize);
            clones[clones.size() - kPartSize + 7] = index;
            ++n;
        }
        printf("[Uma] car slot %s: %d parts copied from %s (type table entry %u)\n", (const char*)our, n, donor, index);
        AddOutfitParts(clones, k, index, (const char*)our, parts, partCount, master);
    }
    if (tablesOk) {
        if (!tables.Fits()) { printf("[Uma] car slots: part tables would overflow 16-bit offsets, slots without parts\n"); return; }
        tables.Commit();
    }
    *(uint32_t**)kTypeHashTable = newTypes;
    *(uint32_t*)kTypeHashTableSize = typeCount + g_slotTypeCount;
    *(uint32_t**)(master + kPackTypes) = newTypes;
    *(uint32_t*)(master + kPackTypeCount) = typeCount + g_slotTypeCount;
    if (clones.empty()) return;
    auto* cloneParts = new uint8_t[clones.size()];
    memcpy(cloneParts, clones.data(), clones.size());
    for (auto& o : g_outfits) o.part = cloneParts + o.offset;
    auto* pack = (uint8_t*)_aligned_malloc(kPackSize, 16);  // master's tables, our parts; linked at the list's end
    memcpy(pack, (void*)master, kPackSize);
    *(uint8_t**)(pack + kPackParts) = cloneParts;
    *(uint32_t*)(pack + kPackCount) = uint32_t(clones.size() / kPartSize);
    uintptr_t tail = *(uintptr_t*)(kCarPartDB + 4);
    *(uintptr_t*)(pack + 0) = kCarPartDB;
    *(uintptr_t*)(pack + 4) = tail;
    *(uintptr_t*)tail = uintptr_t(pack);
    *(uintptr_t*)(kCarPartDB + 4) = uintptr_t(pack);
}

// AI opponents pick random car types from byte lists (pointers / counts as immediates in 0x4FEB9D..0x4FEBE0);
// Unlimiter adds every added racer type there (CanBeDrivenByAI defaults to 1). AI Umas are not drawn as Umas yet
// and an AI car of our type with no models costs huge fps (Vasya test), so ours are taken out again.
constexpr uintptr_t kAiCarCount = 0x004FEB9D, kAiCarsNa = 0x004FEBA2, kAiCarsRow = 0x004FEBA9,
                    kAiSuvCount = 0x004FEBDB, kAiSuvs = 0x004FEBE0;

bool IsSlotType(int t) { return t >= g_firstSlotType && t < g_firstSlotType + g_slotTypeCount; }

// Slot cars used to be hidden here by their drawn flag (car+0x550), which also took their minimap icons away. They
// stay "drawn" now; their CarRenderInfo::Render is skipped instead (Hook_CarRender: box, rims, spoilers, shadow).
void HideSlotCars(uintptr_t) {}

void RemoveSlotsFromAi() {
    int n = *(int*)kAiCarCount, kept = 0;
    uint8_t* na = *(uint8_t**)kAiCarsNa; uint8_t* row = *(uint8_t**)kAiCarsRow;
    DWORD old;
    for (int i = 0; i < n; ++i) {
        if (IsSlotType(na[i]) || IsSlotType(row[i])) continue;
        // the stock lists live in .rdata until Unlimiter copies them: make the bytes writable first
        VirtualProtect(na + kept, 1, PAGE_READWRITE, &old); na[kept] = na[i];
        VirtualProtect(row + kept, 1, PAGE_READWRITE, &old); row[kept] = row[i];
        ++kept;
    }
    Patch32(kAiCarCount, uint32_t(kept));
    int ns = *(int*)kAiSuvCount, keptSuv = 0;
    uint8_t* suv = *(uint8_t**)kAiSuvs;
    for (int i = 0; i < ns; ++i) {
        if (IsSlotType(suv[i])) continue;
        VirtualProtect(suv + keptSuv, 1, PAGE_READWRITE, &old); suv[keptSuv++] = suv[i];
    }
    Patch32(kAiSuvCount, uint32_t(keptSuv));
    printf("[Uma] car slots kept out of AI opponents (%d of %d cars, %d of %d SUVs)\n", kept, n, keptSuv, ns);
}


// [AI] Opponents (session 15). PickRandomCarsOfSomeSort 0x4FEAF0 (RideInfo* out, int slot, int nameHash, bool
// allowPlayersType, RideInfo* player, CareerEventData*, float perf) shuffles the stock lists and takes the first car
// rated <= the player's; a ForceAllAICarsToBeThisType 0x7FAA78 != -1 skips that and inits the forced type. Our hook
// at the race starter's calls sets it to a random Uma slot (umas: always, mixed: half) for that one call. Slots stay
// out of the stock lists (RemoveSlotsFromAi), so "cars" is the stock picker.
constexpr uintptr_t kForceAllAiType = 0x007FAA78;
constexpr uintptr_t kPickCalls[] = {0x005261C2, 0x0053EF39, 0x0053F081};  // career event, quick race, encounters
int g_aiOpponents = 0;
uintptr_t g_pickTarget[3];
using PickFn = int(__cdecl*)(void*, int, int, bool, int*, void*, float);

template <int I>
int __cdecl Hook_PickAiCar(void* ride, int slot, int hash, bool allowPlayers, int* player, void* event, float perf) {
    int& force = *(int*)kForceAllAiType;
    int saved = force;
    printf("[Uma] AI car picker %d: opponent %d, forced type %d\n", I, slot, saved);
    // [AI] Opponents (s16): 0 cars, 1 mixed, 2 umas, 3 match (Umas when she drives an Uma, cars otherwise)
    const int playerType = player ? *player : -1;
    const bool playerUma = IsSlotType(playerType);
    const bool uma = g_slotTypeCount > 0 && (g_aiOpponents == 2 || (g_aiOpponents == 1 && (rand() & 1)) ||
                                             (g_aiOpponents == 3 && playerUma));
    if (saved == -1 && uma) {
        for (int tries = 0; tries < 8; ++tries) {
            force = g_firstSlotType + rand() % g_slotTypeCount;
            if (allowPlayers || force != playerType || g_slotTypeCount == 1) break;
        }
        printf("[Uma] AI opponent %d = Uma slot type %d\n", slot, force);
    } else if (playerUma) {
        // stock cars against an Uma: the picker takes cars rated <= the player's, and a slot is a Corolla copy, so
        // every opponent was a Corolla (Vasya s16); no limit = random stock cars
        perf = 1e9f;
    }
    int r = reinterpret_cast<PickFn>(g_pickTarget[I])(ride, slot, hash, allowPlayers, player, event, perf);
    force = saved;
    return r;
}
}  // namespace

void Underground2::SetAiOpponents(int mode) {
    g_aiOpponents = mode;
    static bool hooked = false;
    if (hooked) return;  // every mode goes through the picker (cars against an Uma too)
    hooked = true;
    void* hooks[] = {(void*)&Hook_PickAiCar<0>, (void*)&Hook_PickAiCar<1>, (void*)&Hook_PickAiCar<2>};
    for (int i = 0; i < 3; ++i) g_pickTarget[i] = HookCall(kPickCalls[i], hooks[i], "AI car picker", 0x004FEAF0);
    printf("[Uma] AI opponents: %s\n", mode == 2 ? "Uma slots" : "mixed");
    auto* vq = (uintptr_t*)kAiEngineVtQ15;  // Uma slot AI cars have no engine sound
    if (*vq == kGetQ15Output) {
        DWORD old; VirtualProtect(vq, 4, PAGE_READWRITE, &old);
        *vq = uintptr_t(&Hook_AiEngineQ15);
        VirtualProtect(vq, 4, old, &old);
        printf("[Uma] AI engine sound: silent for Uma slot cars\n");
    } else printf("[Uma] AI engine vtable slot is %08X, not patched\n", unsigned(*vq));
}

namespace {

// Unlimiter writes the car type count into 6 imm8 operands (NFSU2Unlimiter Game.h), sign-extended by the CPU: past
// 127 types the lookups fail (GetCarTypeInfoFromHash -> null -> crash after profile select). After its loader ran,
// each site jumps to a cave doing the same with an imm32: cmp reg, imm8; jcc rel8 -> cmp reg, imm32; jcc; jmp back.
struct CountCompare { uintptr_t at; uint8_t reg; uint8_t jcc; };  // jcc: 0x7C jl, 0x76 jbe
constexpr CountCompare kCountCompares[] = {
    {0x005596C9, 7, 0x76},  // IceSelectionScreen::Setup    cmp edi; jbe
    {0x0061014E, 0, 0x7C},  // GetCarTypeInfoFromHash      cmp eax; jl
    {0x0061C66F, 0, 0x7C},  // CarLoader::LoadAllPartsAnims cmp eax; jl
    {0x006372B2, 1, 0x7C},  // RideInfo::FillWithPreset     cmp ecx; jl
    {0x00513D1B, 6, 0x7C},  // BuildUnlockedCareerCarList   cmp esi; jl
};
constexpr uintptr_t kCountPush = 0x005EFC59;  // sub_5EFAC0: push imm8; push 0; push imm32 (9 bytes)

void WriteCode(uintptr_t at, const uint8_t* bytes, size_t n) {
    DWORD old; VirtualProtect((void*)at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void*)at, bytes, n);
    VirtualProtect((void*)at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, n);
}

void PutRel32(uint8_t* p, uintptr_t from, uintptr_t to) { *(int32_t*)p = int32_t(to - (from + 4)); }

void WidenCarCountCompares(uint32_t count) {
    static uint8_t* cave = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!cave) return;
    uint8_t* c = cave;
    int done = 0;
    for (const auto& s : kCountCompares) {
        const uint8_t* p = (const uint8_t*)s.at;
        if (p[0] == 0xE9) { ++done; continue; }  // already widened (chunk loaded again)
        if (p[0] != 0x83 || p[1] != 0xF8 + s.reg || p[3] != s.jcc) {
            printf("[Uma] car count compare at %08X: unexpected bytes %02X %02X %02X %02X, left as is\n",
                   unsigned(s.at), p[0], p[1], p[2], p[3]);
            continue;
        }
        uintptr_t target = s.at + 5 + int8_t(p[4]), back = s.at + 5, cs = uintptr_t(c);
        c[0] = 0x81; c[1] = uint8_t(0xF8 + s.reg); *(uint32_t*)(c + 2) = count;            // cmp reg, imm32
        c[6] = 0x0F; c[7] = uint8_t(s.jcc + 0x10); PutRel32(c + 8, uintptr_t(c + 8), target);  // jcc rel32
        c[12] = 0xE9; PutRel32(c + 13, uintptr_t(c + 13), back);                          // jmp back
        c += 17;
        uint8_t jmp[5] = {0xE9};
        PutRel32(jmp + 1, s.at + 1, cs);
        WriteCode(s.at, jmp, 5);
        ++done;
    }
    const uint8_t* p = (const uint8_t*)kCountPush;
    if (p[0] == 0x6A && p[2] == 0x6A && p[3] == 0x00 && p[4] == 0x68) {
        uintptr_t cs = uintptr_t(c);
        c[0] = 0x68; *(uint32_t*)(c + 1) = count;                     // push imm32
        c[5] = 0x6A; c[6] = 0x00;                                      // push 0
        c[7] = 0x68; *(uint32_t*)(c + 8) = *(const uint32_t*)(p + 5);  // push imm32 (as it was)
        c[12] = 0xE9; PutRel32(c + 13, uintptr_t(c + 13), kCountPush + 9);
        c += 17;
        uint8_t jmp[9] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90};
        PutRel32(jmp + 1, kCountPush + 1, cs);
        WriteCode(kCountPush, jmp, 9);
        ++done;
    } else if (p[0] == 0xE9) ++done;
    printf("[Uma] car count compares widened: %d of 6, count %u\n", done, count);
}

int __cdecl Hook_CallChunkLoader(uint8_t* chunk) {
    bool carTypes = chunk && *(uint32_t*)chunk == kChunkCarTypes && !g_bigChunk;
    bool carParts = chunk && *(uint32_t*)chunk == kChunkCarParts;
    if (carTypes) chunk = EnlargeCarTypes(chunk);
    int r = reinterpret_cast<int(__cdecl*)(uint8_t*)>(g_chunkLoaderTarget)(chunk);
    if ((carTypes || carParts) && *(uintptr_t*)kMasterPack && g_slotTypeCount > 0) BuildSlotParts();
    if (carTypes && g_slotTypeCount > 0) {
        // debug switch: Scripts\NFSUma.nowiden leaves Unlimiter's compares as they are
        if (GetFileAttributesA("scripts\\NFSUma.nowiden") == INVALID_FILE_ATTRIBUTES) WidenCarCountCompares(uint32_t(g_firstSlotType + g_slotTypeCount));
        UnlockList(kUnlockNaStart, kUnlockNaEnd, g_unlockNa);
        UnlockList(kUnlockRowStart, kUnlockRowEnd, g_unlockRow);
        RemoveSlotsFromAi();
        // fps test switch: Scripts\NFSUma.aiuma = every AI car is our first slot (ForceAllAICarsToBeThisType 0x7FAA78,
        // read by PickRandomCarsOfSomeSort 0x4FEAF0)
        if (GetFileAttributesA("scripts\\NFSUma.aiuma") != INVALID_FILE_ATTRIBUTES) {
            *(int*)0x007FAA78 = g_firstSlotType;
            printf("[Uma] TEST: every AI car is type %d\n", g_firstSlotType);
        }
        // Scripts\NFSUma.aitest: the dev (SkipFE) race gets 3 opponents (SkipFENumAICars 0x864FB0)
        if (GetFileAttributesA("scripts\\NFSUma.aitest") != INVALID_FILE_ATTRIBUTES) *(int*)0x00864FB0 = 3;
        printf("[Uma] car slots unlocked in quick race (%d + %d listed)\n", int(g_unlockNa.size()), int(g_unlockRow.size()));
    }
    return r;
}
}  // namespace

// Car files. The game asks for CARS\<type name>\PARTS_ANIMATIONS.BIN (LoadAllPartsAnims 0x61C600, by name, and the
// car loader waits for it forever if it is missing) and for GEOMETRY / TEXTURES / VINYLS by the type's paths. Paths
// in CARS\<our slot>\ are redirected at the game's own imports, CreateFileA 0x7831D0 and FindFirstFileA 0x783128.
// To the slot's own file in Scripts\NFSUmaData\<slot>\UG2\ if there (tools/extractor/make_slot_geometry.py),
// else to the donor's folder.
namespace {
constexpr uintptr_t kImpCreateFileA = 0x007831D0, kImpFindFirstFileA = 0x00783128;
decltype(&CreateFileA) g_createFileA;
decltype(&FindFirstFileA) g_findFirstFileA;

// true + out = the redirected path when `path` is inside CARS\<slot>\.
bool RedirectCarPath(const char* path, std::string& out) {
    if (!path) return false;
    for (const auto& s : g_slots) {
        std::string key = std::string("CARS\\") + s.name + "\\";
        for (const char* p = path; *p; ++p) {
            if (_strnicmp(p, key.c_str(), key.size())) continue;
            const char* file = p + key.size();
            out = std::string(s.files) + file;  // our own file first
            if (GetFileAttributesA(out.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
            out.assign(path, p);
            out += std::string("CARS\\") + s.donor + "\\" + file;
            return true;
        }
    }
    return false;
}

HANDLE WINAPI Hook_CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp,
                               DWORD flags, HANDLE tmpl) {
    std::string r;
    if (RedirectCarPath(path, r)) {
        printf("[Uma] car file %s -> %s\n", path, r.c_str());
        path = r.c_str();
    }
    return g_createFileA(path, access, share, sa, disp, flags, tmpl);
}

HANDLE WINAPI Hook_FindFirstFileA(LPCSTR path, LPWIN32_FIND_DATAA data) {
    std::string r;
    if (RedirectCarPath(path, r)) path = r.c_str();
    return g_findFirstFileA(path, data);
}

template <class F> F HookImport(uintptr_t slot, F hook) {
    F prev = *(F*)slot;
    DWORD old; VirtualProtect((void*)slot, 4, PAGE_READWRITE, &old);
    *(F*)slot = hook;
    VirtualProtect((void*)slot, 4, old, &old);
    return prev;
}
}  // namespace

// Car names. Menus show FEngSetLanguageHash(hash("CAR_NAME_<type name>")); every language string is found by
// SearchForString 0x4FF9D0 (hash in edx, returns const char* or 0; binary search over the loaded language file).
// A jump at its start answers our CAR_NAME_ hashes, anything else runs the original 7 bytes
// (push ebx; mov ebx, [records]) and continues at +7. If another mod already jumps from there, we chain to it.
namespace {
constexpr uintptr_t kSearchForString = 0x004FF9D0;
std::vector<std::pair<uint32_t, std::string>> g_slotNames;  // CAR_NAME_ / UMA_ hash -> text
uint8_t* g_searchTrampoline;  // original prologue + jmp back (or the other mod's jmp)

const char* TrainingString(uint32_t hash);  // Phase 4 training texts (below)

const char* __fastcall SlotName(uint32_t, uint32_t hash) {  // ecx unused, edx = hash
    for (const auto& n : g_slotNames)
        if (n.first == hash) return n.second.c_str();
    return TrainingString(hash);
}

__declspec(naked) void Hook_SearchForString() {
    __asm {
        push ecx
        push edx
        call SlotName  // fastcall: ecx (garbage), edx = hash
        pop edx
        pop ecx
        test eax, eax
        jz original
        ret
    original:
        jmp [g_searchTrampoline]
    }
}

bool HookSearchForString() {
    auto* at = (uint8_t*)kSearchForString;
    g_searchTrampoline = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (at[0] == 0xE9) {  // another mod's jump: ours goes first, then theirs
        uintptr_t target = kSearchForString + 5 + *(int32_t*)(at + 1);
        g_searchTrampoline[0] = 0xE9;
        *(int32_t*)(g_searchTrampoline + 1) = int32_t(target - (uintptr_t(g_searchTrampoline) + 5));
    } else if (at[0] == 0x53 && at[1] == 0x8B && at[2] == 0x1D) {  // push ebx; mov ebx, [imm32]
        memcpy(g_searchTrampoline, at, 7);
        g_searchTrampoline[7] = 0xE9;
        *(int32_t*)(g_searchTrampoline + 8) = int32_t(kSearchForString + 7 - (uintptr_t(g_searchTrampoline) + 12));
    } else {
        printf("[Uma] SearchForString %08X has unknown bytes, car names not added\n", unsigned(kSearchForString));
        return false;
    }
    DWORD old; VirtualProtect(at, 7, PAGE_EXECUTE_READWRITE, &old);
    at[0] = 0xE9;
    *(int32_t*)(at + 1) = int32_t(uintptr_t(&Hook_SearchForString) - (kSearchForString + 5));
    at[5] = 0x90; at[6] = 0x90;
    VirtualProtect(at, 7, old, &old);
    return true;
}

}  // namespace

// Part names in the customization lists: PartSelectionScreen::GetPartName 0x50E530 (thiscall, CarPart*; attribute
// 0x4732DA07 -> language string, else the debug name). Outfit parts answer their configured name; anything else runs
// the original 5 bytes (push esi; mov esi, [esp+8]) and continues at +5, or chains to another mod's jump.
namespace {
constexpr uintptr_t kGetPartName = 0x0050E530;
uint8_t* g_partNameTrampoline;

const char* __fastcall OutfitName(uint32_t, uint32_t, const void* part) {
    const OutfitPart* o = FindOutfit(part);
    return o ? o->name.c_str() : nullptr;
}

__declspec(naked) void Hook_GetPartName() {
    __asm {
        push ecx
        push dword ptr [esp + 8]  // part
        call OutfitName           // fastcall, 1 stack arg (callee pops)
        pop ecx
        test eax, eax
        jz original
        ret 4
    original:
        jmp [g_partNameTrampoline]
    }
}

bool HookGetPartName() {
    auto* at = (uint8_t*)kGetPartName;
    g_partNameTrampoline = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    static const uint8_t prologue[5] = {0x56, 0x8B, 0x74, 0x24, 0x08};
    if (at[0] == 0xE9) {
        uintptr_t target = kGetPartName + 5 + *(int32_t*)(at + 1);
        g_partNameTrampoline[0] = 0xE9;
        *(int32_t*)(g_partNameTrampoline + 1) = int32_t(target - (uintptr_t(g_partNameTrampoline) + 5));
    } else if (!memcmp(at, prologue, 5)) {
        memcpy(g_partNameTrampoline, at, 5);
        g_partNameTrampoline[5] = 0xE9;
        *(int32_t*)(g_partNameTrampoline + 6) = int32_t(kGetPartName + 5 - (uintptr_t(g_partNameTrampoline) + 10));
    } else {
        printf("[Uma] GetPartName %08X has unknown bytes, outfit names not shown\n", unsigned(kGetPartName));
        return false;
    }
    DWORD old; VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    at[0] = 0xE9;
    *(int32_t*)(at + 1) = int32_t(uintptr_t(&Hook_GetPartName) - (kGetPartName + 5));
    VirtualProtect(at, 5, old, &old);
    return true;
}
}  // namespace

// Phase 4 Training on the stock performance category screen (re/ug2/NOTES.md "Category screen"), Uma slots only:
// - ChoosePerfCategory::Setup (vtable 0x79CD80 slot 5) resets; AddCategory 0x530400 (detoured at its 6-byte
//   prologue) adds our 5 rows on its first call and drops the 9 stock ones. Row = option +0x48 "type" (we pass the
//   row's own stock type, so its stock icon shows); its name hash answers our label through SearchForString.
// - PerfCategoryThing::React (vtable 0x79B5AC slot 1) would start the switch to the packages screen: swallowed.
// - ChoosePerfCategory::NotificationMessage (slot 2): accept shows DialogInterface::ShowTwoButtons (the screen's own
//   dim + busy flag +0x150, like its back dialog); our yes message trains, then the stock "no" 0x1FAB5998 undims.
namespace {
constexpr uintptr_t kAddCategory = 0x00530400, kCategoryVtbl = 0x0079CD80, kCategoryThingVtbl = 0x0079B5AC;
constexpr uintptr_t kShowTwoButtons = 0x00558790, kShowOk = 0x00558430, kStartDim = 0x00538C00;
constexpr uintptr_t kRefreshHeader = 0x0050DA50;     // IconScrollerMenu::RefreshHeader (thiscall): option name again
// RefreshHeader = FEngSetLanguageHash(screen[77] / [78], option +44 / +48); FEngSetLanguageHash 0x50C900 marks the
// string dirty (FEString +28 |= 0x400000) only when the hash differs from its current one (+96). A training keeps the
// row's hash, so the title kept its old "Lv" until another row was highlighted (Vasya session 41): the current hash
// is cleared first, so the same hash counts as new and the text is fetched again (TrainingString)
void RefreshHeaderForced(void* screen) {
    auto* s = (uint8_t*)screen;
    for (int k : {77, 78})
        if (uint8_t* str = *(uint8_t**)(s + k * 4)) *(uint32_t*)(str + 96) = 0;
    ((void(__fastcall*)(void*, void*))kRefreshHeader)(screen, nullptr);
}
constexpr uintptr_t kDialogPkg = 0x00783FE5;          // the dialog package the perf shop passes to ShowTwoButtons
constexpr uintptr_t kDialogSmallPkg = 0x0078FA24;     // "GenericDialog_SMALL.fng" (its not-enough-cash ShowOk)
constexpr uintptr_t kPlayerCash = 0x00861E74, kFeGameMode = 0x00850078;  // int; 1 = career
constexpr uint32_t kMsgAccept = 0x0C407210, kMsgDialogNo = 0x1FAB5998, kMsgTrainYes = 0x5A6D0001;  // ours: unused
constexpr uint32_t kYes = 0xF770, kNo = 0x61C;        // button text hashes as the perf shop passes them
const int kRowType[5] = {3, 2, 4, 5, 7};              // Speed engine, Stamina nitrous, Power turbo, Guts susp., Wit ECU
// their stock icons; a row with Vasya's own icon (UMA_TRAIN_<NAME> in UmaUG2_FE.BIN) gets its hash in InstallTraining
uint32_t kRowIcon[5] = {0xC15C94E6, 0x9701BDE4, 0x06EF789C, 0x178475E7, 0x502ABEED};

void ShowStatBars(const char* pkg, int slot, uint32_t id, int previewRow);  // stat bars, below
void CategoryStatBars(void* screen);                                        // stat bars, below
Game::TrainingMenu g_menu{};
// the car's training id the row title was last written for: the screen's Setup writes the title before the shop car's
// id is in (Vasya session 36: "Speed 82 Lv1" over a trained 1200), so a changed id writes it again
uint32_t g_labelId = 0xFFFFFFFF;
bool g_trainingOn = false, g_rowsAdded = false;
void* g_rowsFor = nullptr;  // the screen our rows were added to
int g_pendingSlot = -1, g_pendingRow = -1;
uint32_t g_rowHash[5], g_confirmHash, g_noCashHash, g_maxedHash;
uint8_t* g_addCategoryTrampoline;
// Our rows are never locked: AddCategory asks UnlockSystem::IsPerfPackageUnlocked (call at 0x530457, cdecl filter,
// type, level, car) and shows a lock when no level is; in career "change parts" (part storage) nothing bought is
// unlocked (Vasya 2026-11-13). While our rows are added the call answers yes.
constexpr uintptr_t kUnlockedCall = 0x00530457;
uintptr_t g_unlockedTarget = 0;
bool g_addingOurRows = false;
bool __cdecl Hook_PerfUnlocked(int filter, int type, int level, int car) {
    if (g_addingOurRows) return true;
    return ((bool(__cdecl*)(int, int, int, int))g_unlockedTarget)(filter, type, level, car);
}
// DialogInterface::ShowOk 0x558390 sends its parent 0x34DC1BEC on OK, 0xB4EDEB6D on cancel; the category screen
// reads the first as "to the dyno" (Vasya 2026-11-13: OK on our not-enough-cash dialog opened the dyno): swallowed.
constexpr uint32_t kMsgOkPressed = 0x34DC1BEC, kMsgOkCancelled = 0xB4EDEB6D;
bool g_noCashUp = false;
using AddCategoryFn = void(__fastcall*)(void* self, void*, int type, uint32_t icon, uint32_t name);
using SetupFn = int(__fastcall*)(void* self, void*);
using NotifyFn = void(__fastcall*)(void* self, void*, uint32_t msg, void* obj, uint32_t a, uint32_t b);
using ReactFn = int(__fastcall*)(void* self, void*, const char* pkg, uint32_t msg, void* obj, uint32_t a, uint32_t b);
SetupFn g_origSetup;
NotifyFn g_origNotify;
ReactFn g_origReact;

// the Uma slot of the menu car (not FrontEnd(): that is true only while her menu model draws, and the screen's
// Setup / messages run outside it; first try 2026-11-12 showed the stock rows)
// In the career shop the screen's Setup runs before the menu car is marked ready (+0xB64): the slot lookup missed it
// and the stock rows (tires, brakes...) stayed (Vasya 2026-11-13). Any listed menu car with a ride counts here.
}  // namespace
int SlotOfType(int t);  // car slots, below (outside the anonymous namespace)
namespace {
int g_lastMenuSlot = -1;  // the last Uma seen as the menu car (FrontEndSlot)
// Any listed menu car of an Uma slot; cars = how many menu cars are listed at all.
int AnyFrontEndSlot(int& cars) {
    cars = 0;
    if (*(int*)kGameFlowManager == kFlowRacing) return -1;
    for (uintptr_t n = *(uintptr_t*)kFeCarList; n && n != kFeCarList && cars < 8; n = *(uintptr_t*)n) {
        ++cars;
        const int t = *(int*)(n + kFeRide);
        if (IsSlotType(t)) return SlotOfType(t);
    }
    return -1;
}
// The career shop runs the screen's Setup before its menu car is listed (stock rows stayed, Vasya 2026-11-13 x2):
// with no menu car at all, the Uma last shown as the menu car (the car taken into the shop) counts.
// Session 16 (Vasya: stock cars got her training screen; log "slot 79 (menu car -1, listed 79 of 1 cars, ride type
// 10)"): an Uma can still be listed as a menu car while a stock car is in the shop. So the ride the customize screens
// work on decides first; the menu car lookups are only a fallback for a ride without a valid type.
int TrainingSlot() {
    if (!g_trainingOn || !Current) return -1;
    if (*(int*)kGameFlowManager == kFlowRacing) return -1;
    const int rideType = *(int*)0x008392C0;  // gTheRideInfo +0 car type
    if (rideType >= 0 && rideType < 254) {
        const int s = SlotOfType(rideType);
        if (s >= 0) g_lastMenuSlot = s;
        return s;
    }
    const int s = Current->FrontEndSlot();
    if (s >= 0) return g_lastMenuSlot = s;
    int cars = 0;
    const int any = AnyFrontEndSlot(cars);
    if (any >= 0) return g_lastMenuSlot = any;
    // the career shop listed 2 menu cars, neither ours yet (log 2026-11-13): the ride the customize screens work on,
    // gTheRideInfo 0x8392C0 (+0 car type), is the car in the shop
    if (*(int*)kGameFlowManager == kFlowRacing) return -1;
    return SlotOfType(*(int*)0x008392C0);
}
int RowOfType(int type) {
    for (int r = 0; r < 5; ++r) if (kRowType[r] == type) return r;
    return -1;
}

void __fastcall Hook_AddCategory(void* self, void* edx, int type, uint32_t icon, uint32_t name) {
    auto orig = (AddCategoryFn)g_addCategoryTrampoline;
    const int slot = TrainingSlot();
    if (type == 3) {  // once per Setup: what the slot lookup saw (career shop rows, Vasya 2026-11-13)
        int cars = 0;
        const int any = AnyFrontEndSlot(cars);
        printf("[Uma] training rows: slot %d (menu car %d, listed %d of %d cars, last %d, ride type %d)\n", slot,
               Current ? Current->FrontEndSlot() : -1, any, cars, g_lastMenuSlot, *(int*)0x008392C0);
    }
    if (slot < 0) return orig(self, edx, type, icon, name);
    // Setup always adds Engine (type 3) first: our rows go in then, every other stock row is dropped. (Per screen
    // object failed on the 3rd return: the game reused the address; Vasya 2026-11-12, empty "Option title" menu.)
    if (type != 3) return;
    g_addingOurRows = g_unlockedTarget != 0;
    for (int r = 0; r < 5; ++r) orig(self, edx, kRowType[r], kRowIcon[r], g_rowHash[r]);
    g_addingOurRows = false;
}

int __fastcall Hook_CategorySetup(void* self, void* edx) {
    g_rowsAdded = false;
    const int r = g_origSetup(self, edx);
    CategoryStatBars(self);
    return r;
}

int __fastcall Hook_CategoryThingReact(void* self, void* edx, const char* pkg, uint32_t msg, void* obj, uint32_t a,
                                       uint32_t b) {
    if (msg == kMsgAccept && TrainingSlot() >= 0) return 0;  // no switch to the packages screen
    return g_origReact(self, edx, pkg, msg, obj, a, b);
}

void __fastcall Hook_CategoryNotify(void* self, void* edx, uint32_t msg, void* obj, uint32_t a, uint32_t b) {
    const int slot = TrainingSlot();
    auto* s = (uint8_t*)self;
    if (slot >= 0 && msg == kMsgAccept) {
        if (s[0x150]) return;  // a dialog / transition is up
        const uint8_t* option = *(uint8_t**)(s + 0x58);
        const int row = option ? RowOfType(*(int*)(option + 0x48)) : -1;
        if (row < 0) return g_origNotify(self, edx, msg, obj, a, b);  // e.g. career "start tuning"
        const char* pkg = *(const char**)(s + 4);
        const bool career = *(int*)kFeGameMode == 1;
        const int price = career ? g_menu.price(slot, row) : 0;
        g_pendingSlot = slot; g_pendingRow = row;
        if (g_menu.maxed && g_menu.maxed(slot, row)) {  // nothing to gain: an OK dialog, no charge (session 36)
            ((int(__cdecl*)(const char*, const char*, uint32_t))kShowOk)(pkg, (const char*)kDialogSmallPkg, g_maxedHash);
            g_noCashUp = true;
            return;
        }
        if (career && *(int*)kPlayerCash < price) {
            ((int(__cdecl*)(const char*, const char*, uint32_t))kShowOk)(pkg, (const char*)kDialogSmallPkg, g_noCashHash);
            g_noCashUp = true;
            return;
        }
        ((int(__cdecl*)(const char*, const char*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, int, uint32_t))
             kShowTwoButtons)(pkg, (const char*)kDialogPkg, kYes, kNo, kMsgTrainYes, kMsgDialogNo, kMsgDialogNo, 1,
                              g_confirmHash);
        ((void(__fastcall*)(void*, void*))kStartDim)(self, nullptr);
        s[0x150] = 1;
        return;
    }
    if (g_noCashUp && (msg == kMsgOkPressed || msg == kMsgOkCancelled)) {
        g_noCashUp = false;
        RefreshHeaderForced(self);  // the row title from the stats now (session 36)
        CategoryStatBars(self);
        return;
    }
    if (slot >= 0 && msg == kMsgTrainYes) {
        if (g_pendingSlot == slot && g_pendingRow >= 0) {
            if (g_menu.maxed && g_menu.maxed(slot, g_pendingRow)) {
                // never charged for a stat at its cap
            } else if (*(int*)kFeGameMode == 1) {
                const int price = g_menu.price(slot, g_pendingRow);
                if (*(int*)kPlayerCash >= price) { *(int*)kPlayerCash -= price; g_menu.train(slot, g_pendingRow); }
            } else {
                g_menu.train(slot, g_pendingRow);
            }
        }
        g_pendingRow = -1;
        g_origNotify(self, edx, kMsgDialogNo, obj, a, b);  // undim, not busy
        // the title under the icons keeps the text it was given: set it again (IconScrollerMenu::RefreshHeader)
        RefreshHeaderForced(self);
        CategoryStatBars(self);
        return;
    }
    g_origNotify(self, edx, msg, obj, a, b);
    CategoryStatBars(self);  // highlight moved, dialog closed ...: bars and the highlighted row's preview
}

// cFrontendDatabase::IsDirty 0x52A4C0 (fastcall db -> bool; compares the profile save buffer with a backup made
// on entering the garage). Training is not in the game's save (re/ug2/NOTES.md "Profile save"), so the "save
// changes?" prompt never came after one (Vasya 2026-11-12): unsaved training answers yes too. Detoured at its
// 6-byte prologue (sub esp,0Ch; push esi; mov esi,ecx).
constexpr uintptr_t kIsDirty = 0x0052A4C0;
uint8_t* g_isDirtyTrampoline;
bool __fastcall Hook_IsDirty(void* db, void* edx) {
    const bool dirty = ((bool(__fastcall*)(void*, void*))g_isDirtyTrampoline)(db, edx);  // also frees the backup
    return dirty || (g_menu.unsaved && g_menu.unsaved());
}

// Profile save (re/ug2/NOTES.md "Profile save"): sub_4D9B80 (thiscall memcard screen, profile name) builds the save
// buffer and starts writing it. Detoured at 5 bytes (push ebx; push esi; mov esi,ecx; push edi); after it runs the
// mod writes its own file. Active profile name: 0x83A9E0 (32 chars), byte +0x20 = it has one.
constexpr uintptr_t kSaveProfile = 0x004D9B80, kProfileName = 0x0083A9E0;
uint8_t* g_saveTrampoline;
int __fastcall Hook_SaveProfile(void* self, void* edx, const char* name) {
    const int r = ((int(__fastcall*)(void*, void*, const char*))g_saveTrampoline)(self, edx, name);
    if (g_menu.saved && name && *name) g_menu.saved(name);
    return r;
}

// Profile delete: MemoryCard::Delete 0x4C5FD0 (thiscall card, profile name; retn 4). Our training file goes with it,
// or a new profile of the same name would load the old training (Vasya 2026-11-19). Detoured at 7 bytes
// (push ebx; push esi; push edi; mov edi,[esp+10h]).
constexpr uintptr_t kDeleteProfile = 0x004C5FD0;
uint8_t* g_deleteTrampoline;
int __fastcall Hook_DeleteProfile(void* self, void* edx, const char* name) {
    if (g_menu.deleted && name && *name) g_menu.deleted(name);
    return ((int(__fastcall*)(void*, void*, const char*))g_deleteTrampoline)(self, edx, name);
}

// Leaving the garage, MaybeCommitChangesToCarStable 0x521100 keeps a tuned car made from a stock one only if
// AreRideInfosDifferent (call at 0x5211DC; register args: ebx = stock ride, edi = the new car's ride; result al)
// says so; it compares physics and parts, not our training id, so a car only trained was wiped. Wrapped: a different
// training id (ride +0x2F0 spec +0x3C) is a difference too.
constexpr uintptr_t kRideDiffCall = 0x005211DC;
uintptr_t g_rideDiffTarget;
__declspec(naked) void Hook_RideDiff() {
    __asm {
        call [g_rideDiffTarget]
        test al, al
        jnz done
        mov ecx, [ebx + 0x32C]
        cmp ecx, [edi + 0x32C]
        setne al
    done:
        ret
    }
}

template <class F> F PatchVtbl(uintptr_t slot, F hook) {
    F prev = *(F*)slot;
    DWORD old; VirtualProtect((void*)slot, 4, PAGE_READWRITE, &old);
    *(F*)slot = hook;
    VirtualProtect((void*)slot, 4, old, &old);
    return prev;
}
// declared with SlotName (same unnamed namespace)
const char* TrainingString(uint32_t hash) {
    const int slot = TrainingSlot();
    if (slot < 0 || !hash) return nullptr;
    for (int r = 0; r < 5; ++r)
        if (hash == g_rowHash[r]) { g_labelId = Current->FrontEndTrainingId(); return g_menu.rowLabel(slot, r); }
    if (g_pendingRow >= 0 && hash == g_confirmHash) return g_menu.confirmText(slot, g_pendingRow);
    if (g_pendingRow >= 0 && hash == g_noCashHash) return g_menu.noCashText(slot, g_pendingRow);
    if (g_pendingRow >= 0 && hash == g_maxedHash && g_menu.maxedText) return g_menu.maxedText(slot, g_pendingRow);
    return nullptr;
}
}  // namespace

bool Underground2::InstallTraining(const TrainingMenu& menu) {
    auto* at = (uint8_t*)kAddCategory;
    static const uint8_t prologue[6] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08};  // push ebp; mov ebp,esp; sub esp,8
    if (memcmp(at, prologue, 6)) {
        printf("[Uma] training: AddCategory %08X has unknown bytes, training menu off\n", unsigned(kAddCategory));
        return false;
    }
    g_menu = menu;
    for (int r = 0; r < 5; ++r) g_rowHash[r] = StringHash(("UMA_TRAIN_ROW_" + std::to_string(r)).c_str());
    g_confirmHash = StringHash("UMA_TRAIN_CONFIRM");
    kRowIcon[0] = StringHash("UMA_TRAIN_SPEED");    // own icons: tools/fng/make_train_icons.py
    kRowIcon[1] = StringHash("UMA_TRAIN_STAMINA");
    kRowIcon[2] = StringHash("UMA_TRAIN_POWER");
    kRowIcon[3] = StringHash("UMA_TRAIN_GUTS");
    kRowIcon[4] = StringHash("UMA_TRAIN_WIT");
    g_noCashHash = StringHash("UMA_TRAIN_NOCASH");
    g_maxedHash = StringHash("UMA_TRAIN_MAXED");
    g_addCategoryTrampoline = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    memcpy(g_addCategoryTrampoline, at, 6);
    g_addCategoryTrampoline[6] = 0xE9;
    *(int32_t*)(g_addCategoryTrampoline + 7) = int32_t(kAddCategory + 6 - (uintptr_t(g_addCategoryTrampoline) + 11));
    DWORD old; VirtualProtect(at, 6, PAGE_EXECUTE_READWRITE, &old);
    at[0] = 0xE9;
    *(int32_t*)(at + 1) = int32_t(uintptr_t(&Hook_AddCategory) - (kAddCategory + 5));
    at[5] = 0x90;
    VirtualProtect(at, 6, old, &old);
    static const uint8_t dirtyPrologue[6] = {0x83, 0xEC, 0x0C, 0x56, 0x8B, 0xF1};
    if (auto* d = (uint8_t*)kIsDirty; !memcmp(d, dirtyPrologue, 6)) {
        g_isDirtyTrampoline = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        memcpy(g_isDirtyTrampoline, d, 6);
        g_isDirtyTrampoline[6] = 0xE9;
        *(int32_t*)(g_isDirtyTrampoline + 7) = int32_t(kIsDirty + 6 - (uintptr_t(g_isDirtyTrampoline) + 11));
        DWORD o; VirtualProtect(d, 6, PAGE_EXECUTE_READWRITE, &o);
        d[0] = 0xE9;
        *(int32_t*)(d + 1) = int32_t(uintptr_t(&Hook_IsDirty) - (kIsDirty + 5));
        d[5] = 0x90;
        VirtualProtect(d, 6, o, &o);
    } else {
        printf("[Uma] training: IsDirty %08X has unknown bytes, no save prompt after training\n", unsigned(kIsDirty));
    }
    static const uint8_t savePrologue[5] = {0x53, 0x56, 0x8B, 0xF1, 0x57};
    if (auto* d = (uint8_t*)kSaveProfile; !memcmp(d, savePrologue, 5)) {
        g_saveTrampoline = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        memcpy(g_saveTrampoline, d, 5);
        g_saveTrampoline[5] = 0xE9;
        *(int32_t*)(g_saveTrampoline + 6) = int32_t(kSaveProfile + 5 - (uintptr_t(g_saveTrampoline) + 10));
        DWORD o; VirtualProtect(d, 5, PAGE_EXECUTE_READWRITE, &o);
        d[0] = 0xE9;
        *(int32_t*)(d + 1) = int32_t(uintptr_t(&Hook_SaveProfile) - (kSaveProfile + 5));
        VirtualProtect(d, 5, o, &o);
    } else {
        printf("[Uma] training: profile save %08X has unknown bytes, training is not saved\n", unsigned(kSaveProfile));
    }
    static const uint8_t deletePrologue[7] = {0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10};
    if (auto* d = (uint8_t*)kDeleteProfile; !memcmp(d, deletePrologue, 7)) {
        g_deleteTrampoline = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        memcpy(g_deleteTrampoline, d, 7);
        g_deleteTrampoline[7] = 0xE9;
        *(int32_t*)(g_deleteTrampoline + 8) = int32_t(kDeleteProfile + 7 - (uintptr_t(g_deleteTrampoline) + 12));
        DWORD o; VirtualProtect(d, 7, PAGE_EXECUTE_READWRITE, &o);
        d[0] = 0xE9;
        *(int32_t*)(d + 1) = int32_t(uintptr_t(&Hook_DeleteProfile) - (kDeleteProfile + 5));
        d[5] = d[6] = 0x90;
        VirtualProtect(d, 7, o, &o);
    } else {
        printf("[Uma] training: profile delete %08X has unknown bytes, training files stay after a delete\n", unsigned(kDeleteProfile));
    }
    g_rideDiffTarget = HookCall(kRideDiffCall, (void*)&Hook_RideDiff, "car changed check", 0x0050E900);
    g_origSetup = PatchVtbl(kCategoryVtbl + 5 * 4, (SetupFn)&Hook_CategorySetup);
    g_origNotify = PatchVtbl(kCategoryVtbl + 2 * 4, (NotifyFn)&Hook_CategoryNotify);
    g_origReact = PatchVtbl(kCategoryThingVtbl + 1 * 4, (ReactFn)&Hook_CategoryThingReact);
    g_unlockedTarget = HookCall(kUnlockedCall, (void*)&Hook_PerfUnlocked, "training rows unlocked", 0);
    g_trainingOn = true;
    printf("[Uma] training menu hooks installed\n");
    return true;
}

// Training id per car (re/ug2/NOTES.md "Per-car storage"): PhysicsUpgradeSpecification junkman dword 15 (spec +0x3C),
// never read by Apply/RemoveJunkmanUpgrades. The spec is copied verbatim ride <-> tuned / career slot (FillWithRide
// 0x503950, FillRideWith 0x503880) and saved in the profile; the race ride is a copy. FE: the working ride
// gTheRideInfo 0x8392C0 (spec 0x8395B0) and its slot *(0x8389AC) (spec slot +0x2CC). Race: PlayerCarUpgradeSpecs
// 0x8900E8 -> spec (set by Car::ChangeCarType for the player).
namespace {
constexpr uintptr_t kFeSpecId = 0x008395B0 + 0x3C, kFeSlotPtr = 0x008389AC, kSlotSpecId = 0x2CC + 0x3C;
constexpr uintptr_t kPlayerSpecPtr = 0x008900E8, kSpecId = 0x3C;
}  // namespace

uint32_t Underground2::FrontEndTrainingId() { return *(uint32_t*)kFeSpecId; }

void Underground2::SetFrontEndTrainingId(uint32_t id) {
    *(uint32_t*)kFeSpecId = id;
    if (auto* slot = *(uint8_t**)kFeSlotPtr) *(uint32_t*)(slot + kSlotSpecId) = id;  // the stored car, at once
}

uint32_t Underground2::PlayerTrainingId() {
    const auto* spec = *(const uint8_t**)kPlayerSpecPtr;
    return spec ? *(const uint32_t*)(spec + kSpecId) : 0;
}

const char* Underground2::ProfileName() {
    const auto* p = (const char*)kProfileName;
    return p[0x20] && p[0] ? p : "";
}

// Stale saved cars (2026-12-04, CrashDumps 17:03 / 17:04 of the Map Testing copy): the profile keeps 48 FEStockCar
// records (vtable 0x79AADC, GetCarType 0x503A30 = the raw type index at +0x18; tuned / career cars name their type
// by hash instead, FECarConfig::GetCarType 0x503AE0, and survive). A profile saved while more Uma slots were installed
// keeps indices past the table now: UIQRCarSelect::BuildCarList 0x4E2368 read CarTypeInfoArray + 0x890 * type past
// its end, RideInfo::Init (0x6102DE -> RidePhysicsInfo::Init) opened a garbage car file. Such a record gets type -1
// and is put out of use (+0x10), which every list already skips. Checked every frame: 91 pointers, nothing else.
void Underground2::DropStaleSavedCars() {
    const int count = CarTypeCount();
    if (count <= 0) return;
    __try {
        for (int i = 0; i < 91; ++i) {
            const uintptr_t rec = CarRecordAt(i);
            if (!rec || *(const uintptr_t*)rec != 0x0079AADC) continue;
            int& type = *(int*)(rec + 0x18);
            if (type == -1 || (type >= 0 && type < count)) continue;
            printf("[Uma] saved stock car %d: car type %d is not installed now (%d types), dropped\n", i, type, count);
            type = -1;
            *(int*)(rec + 0x10) = 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

// RideInfo parts: CarPart* per slot at +0x590 (dword 356 + slot, as Unlimiter reads them).
// slot of an added car type, -1 = not one of ours
int SlotOfType(int t) { return IsSlotType(t) ? g_slotIndex[t - g_firstSlotType] : -1; }

int Underground2::FrontEndSlot() {
    uintptr_t n = FrontEndSlotCar();
    return n ? SlotOfType(*(int*)(n + kFeRide)) : -1;
}

int Underground2::PlayerSlot() {
    uintptr_t car = PlayerCar();
    uintptr_t ti = car ? *(uintptr_t*)(car + kCarTypeInfo) : 0;
    return ti ? SlotOfType(*(int*)(ti + 0x840)) : -1;
}

// The Outfit part fitted to a car in the world: Car+0x10 RideInfo*, parts at +(356 + slot) * 4 (the menu car's
// RideInfo copy has the same layout). Ug2Online ghosts carry their player's parts (2026-11-17: slot 47 "Shooting Star
// Revue" arrived on the ghost), AI cars the ones the game fitted.
int CarOutfit(uintptr_t car) {
    const uintptr_t ride = car ? *(uintptr_t*)(car + 0x10) : 0;
    if (!ride) return -1;
    const OutfitPart* o = FindOutfit(*(const void**)(ride + (356 + kSlotDamageFront) * 4));
    return o ? o->index : -1;
}

int Underground2::PlayerOutfit() { return CarOutfit(PlayerCar()); }

int Underground2::FrontEndOutfit() {
    uintptr_t n = FrontEndSlotCar();
    if (!n) return -1;
    const void* part = *(const void**)(n + kFeRide + (356 + kSlotDamageFront) * 4);
    const OutfitPart* o = FindOutfit(part);
    return o ? o->index : -1;
}

bool Underground2::InstallCarSlots(const CarSlot* slots, int count) {
    if (count <= 0) return true;
    g_slots.assign(slots, slots + count);
    std::string files = g_slots[0].files;  // ...\Scripts\NFSUmaData\<slot>\UG2\ -> ...\Scripts\NFSUmaData\UmaUG2_FE.BIN
    if (size_t at = files.find("NFSUmaData\\"); at != std::string::npos)
        g_feTexturesPath = files.substr(0, at) + "NFSUmaData\\UmaUG2_FE.BIN";
    for (const auto& s : g_slots)
        g_slotNames.push_back({StringHash((std::string("CAR_NAME_") + s.name).c_str()), s.display});
    // customization category names used by the shipped Scripts\UnlimiterData\<slot>.ini (package/)
    g_slotNames.push_back({StringHash("UMA_CUST_TRAINING"), "Training"});
    g_slotNames.push_back({StringHash("UMA_CUST_OUTFIT"), "Outfit"});
    g_slotNames.push_back({StringHash("UMA_CUST_VISUALS"), "Visuals"});  // the category (Body Shop) around Outfit
    HookSearchForString();
    HookGetPartName();
    g_createFileA = HookImport(kImpCreateFileA, &Hook_CreateFileA);
    g_findFirstFileA = HookImport(kImpFindFirstFileA, &Hook_FindFirstFileA);
    g_chunkLoaderTarget = HookCall(kChunkLoaderCall, (void*)&Hook_CallChunkLoader, "chunk loader", kCallChunkLoader);
    if (!GetModuleHandleA("NFSU2Unlimiter.asi"))
        printf("[Uma] car slots: NFSU2Unlimiter.asi not loaded (yet?) - without it the game ignores added car types\n");
    return g_chunkLoaderTarget != 0;
}

namespace {
float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void Cross(const float* a, const float* b, float* o) {
    o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0];
}
bool Normalize(float* v) {
    float l = sqrtf(Dot(v, v));
    if (l < 1e-5f) return false;
    v[0] /= l; v[1] /= l; v[2] /= l;
    return true;
}
}  // namespace

// World is Z-up: yaw = atan2(fwd.y, fwd.x) of the forward row.
bool Underground2::GetPlayerMotion(PlayerMotion& out) {
    uintptr_t car = PlayerCar();
    if (!car) return false;
    const float* f = (const float*)(car + kCarFwd);
    const float* v = (const float*)(car + kCarVel);
    if (f[0] * f[0] + f[1] * f[1] < 1e-6f) return false;  // pointing straight up/down: no heading
    out.yaw = atan2f(f[1], f[0]);
    out.forwardSpeed = Dot(v, f);
    out.groundSpeed = std::sqrt(v[0] * v[0] + v[1] * v[1]);
    const float* p = (const float*)(car + kCarPos);
    out.pos[0] = p[0]; out.pos[1] = p[1]; out.pos[2] = p[2];
    // Race stage = first field of *pCurrentRace: 0 none, 1 flyby, 2 pre-race, 3 countdown, 4 racing (string table
    // 0x802264 RACE_STAGE_*; Car::FinishMovement counts race distance only at 4). Mode 5 = NISMover (intros).
    const int* race = *(const int**)kCurrentRace;
    int stage = race ? race[0] : 0;
    out.control = *(int*)(car + kCarMoveMode) == 1 && !(stage >= 1 && stage <= 3);
    // drag: Car::SetControlMode 2 (Player::DragPilotOn 0x5F3010) = DragController, whose DragDriver (a PsychoDriver,
    // DragDriver::Drive 0x4220A0) steers along the lane; the player only gives throttle and lane changes
    out.laneSteered = *(int*)(car + 0x24) == 2;
    // drag: her heading = the lane rail, i.e. the road node the DragController holds (+0xC; direction int16 x/y at +24 /
    // +26, the same the game's lane finder sub_40F4A0 uses), smoothed across node changes. The car's own nose swings
    // during a lane change (2.51 -> 2.39 -> 2.52, s16 log): following it pushed her ~8 m sideways and back.
    if (out.laneSteered) {
        static float rail = 0.0f;
        static uintptr_t railCar = 0;
        uintptr_t ctl = *(uintptr_t*)(car + 0x2C);
        uintptr_t node = ctl ? *(uintptr_t*)(ctl + 0xC) : 0;
        if (node) {
            const float dx = *(int16_t*)(node + 24), dy = *(int16_t*)(node + 26);
            if (dx * dx + dy * dy > 1.0f) {
                float target = atan2f(dy, dx);
                if (std::fabs(std::remainder(target - out.yaw, 6.2831853f)) > 1.5707963f) target += 3.1415927f;  // node against the race
                if (railCar != car || std::fabs(std::remainder(target - rail, 6.2831853f)) > 0.5f) rail = target;
                else rail += std::remainder(target - rail, 6.2831853f) * 0.1f;
                railCar = car;
                out.yaw = rail;
            }
        }
    }
    return true;
}

// Forward row = heading laid on the car's ground plane (up row kept: suspension, slopes); velocity: in-plane part
// replaced by speed * forward (+ in drag the steering's sideways speed), the part along up kept (gravity, bumps); yaw
// spin removed. Drag: m/s of sideways speed per unit of the drag driver's steering (+-650 at a lane change start),
// cap, per-step blend. Auto-test s16: a lane change (~4.2 m) takes ~1.25 s and settles without swinging back.
constexpr float kDragLateralPerSteer = 0.008f, kDragMaxLateral = 5.0f, kDragLateralBlend = 0.2f;

// Wall sweep (2026-11-20, Vasya: at speed she went through walls, some with nothing behind them). Her box is 1.2 m
// long; a trained spurt is ~105 m/s, ~1.75 m per physics step, so the game's overlap test can miss the wall. Before
// each step the stretch ahead of her is tested against the world's polygons with the game's own segment test, as
// Player::HandleReset does: a temporary TopologyCoordinate (ctor 0x5E0B40, 0x31C bytes, dtor 0x5E0BF0) gets the
// car's loaded topology groups (sub_401680 copies car +0x5C4 +0x2F0 count, +0x2F4 list), then
// SegmentIntersectsPossiblyLong 0x5E7ED0 (thiscall p0, p1, normal out (poly +0x70), hit point out, both sides 1;
// first hit; retn 14h. First try passed 0, normal: the normal slot got the hit point).
// The car's own TopologyCoordinate is not touched (the test moves its interest box).
constexpr uintptr_t kTopoCopyGroups = 0x00401680,  // (kTopoCtor / kTopoDtor above)
                    kTopoSegment = 0x005E7ED0;
constexpr int kCarTopology = 0x5C4, kTopoGroupCount = 0x2F0;
bool WallHit(uintptr_t car, const float* from, const float* to, float normal[4]) {
    const int groups = *(int*)(car + kCarTopology + kTopoGroupCount);
    if (groups <= 0 || groups > 64) return false;
    alignas(16) uint8_t tc[0x400];
    reinterpret_cast<void(__thiscall*)(void*)>(kTopoCtor)(tc);
    reinterpret_cast<void(__thiscall*)(void*, uintptr_t)>(kTopoCopyGroups)(tc, car + kCarTopology);
    alignas(16) float a[4] = {from[0], from[1], from[2], 0}, b[4] = {to[0], to[1], to[2], 0};
    alignas(16) float at[4] = {};
    const bool hit = reinterpret_cast<char(__thiscall*)(void*, const float*, const float*, float*, float*, int)>(
                         kTopoSegment)(tc, a, b, normal, at, 1) != 0;
    reinterpret_cast<void(__thiscall*)(void*)>(kTopoDtor)(tc);
    return hit;
}
// a wall ahead within this step's reach (and her half-length): take off the part of her speed going into it, so
// she slides along it like a scrape. Only above kSweepFrom (slower she never got through); ground-like polygons
// (ramps, the road rising ahead: |normal z| > 0.7) are not walls.
constexpr float kSweepFrom = 25.0f, kSweepSteps = 2.0f / 60.0f, kSweepHalf = 0.8f, kSweepWaist = 0.8f;
void SweepWalls(uintptr_t car, float* v) {
    const float sp = sqrtf(v[0] * v[0] + v[1] * v[1]);
    if (sp < kSweepFrom) return;
    const float* pos = (const float*)(car + kCarPos);
    const float reach = sp * kSweepSteps + kSweepHalf;
    const float from[3] = {pos[0], pos[1], pos[2] + kSweepWaist};
    const float to[3] = {from[0] + v[0] / sp * reach, from[1] + v[1] / sp * reach, from[2]};
    alignas(16) float n[4] = {};
    const bool hit = WallHit(car, from, to, n);
    if (!hit || fabsf(n[2]) > 0.7f) return;
    float h[2] = {n[0], n[1]};
    const float hl = sqrtf(h[0] * h[0] + h[1] * h[1]);
    if (hl < 1e-3f) return;
    h[0] /= hl; h[1] /= hl;
    float into = v[0] * h[0] + v[1] * h[1];
    if (into < 0) { h[0] = -h[0]; h[1] = -h[1]; into = -into; }  // either side: the part along her motion
    v[0] -= h[0] * into; v[1] -= h[1] * into;
    static DWORD lastLog = 0;
    if (GetTickCount() - lastLog > 1000) {
        lastLog = GetTickCount();
        printf("[Uma] wall ahead at %.0f m/s: %.0f m/s into it taken off\n", sp, into);
    }
}

float g_dragLateral = 0;  // drag: her smoothed sideways speed (reset with the race state: replays, ResetRaceSim)
void Underground2::DrivePlayer(float yaw, float speed, bool keepTurn) {
    uintptr_t car = PlayerCar();
    if (!car) return;
    SamplePlayerTrack(car);
    float* fwd = (float*)(car + kCarFwd);
    float* side = (float*)(car + kCarSide);
    // A person stays upright (Vasya 2026-11-09: with the car's own up row a wall hit tilted her and running then drove
    // her into the air): up = world Z, forward = heading, no spin. Horizontal velocity is ours, vertical is gravity's,
    // capped upwards so collision kicks can't launch her.
    float* up = (float*)(car + kCarUp);
    const float u[3] = {0, 0, 1};
    float f[3] = {cosf(yaw), sinf(yaw), 0};
    float uf[3]; Cross(up, fwd, uf);  // keep the game's handedness of the side row
    float sign = Dot(side, uf) >= 0 ? 1.0f : -1.0f;
    float s[3]; Cross(u, f, s);
    for (int i = 0; i < 3; ++i) { fwd[i] = f[i]; side[i] = s[i] * sign; up[i] = u[i]; }
    float* v = (float*)(car + kCarVel);
    float vz = std::min(v[2], kMaxRiseSpeed + 0.3f * fabsf(speed));  // + room for uphill roads (~17 deg)
    // drag (keepTurn): the tyres' sideways velocity stays, so a lane change slides her over like the cars. Without it
    // the drag driver had to turn her nose to get across: a slow change, overshoot, scraping the wall (Vasya, s16).
    // Second try (log, s16): the tyres gave only 0.1-0.9 m/s sideways while the driver steered hard (-650..+340), so
    // in drag her sideways speed comes straight from the drag driver's steering (DragDriver +0x1E0, int16, + = left):
    // k m/s per unit, smoothed, capped. The driver steers less as she reaches the lane: its own loop stops her there.
    float lateral = 0.0f;
    if (keepTurn) {
        float& smooth = g_dragLateral;
        uintptr_t ctl = *(uintptr_t*)(car + 0x2C);
        uintptr_t drv = ctl ? *(uintptr_t*)(ctl + 8) : 0;
        const float cmd = drv ? std::clamp(*(int16_t*)(drv + 0x1E0) * kDragLateralPerSteer, -kDragMaxLateral, kDragMaxLateral) : 0.0f;
        smooth += (cmd - smooth) * kDragLateralBlend;  // per runner step
        lateral = smooth;
    }
    // Walls and cars (session 19, Vasya): she presses straight along her heading every step and the game's collision
    // pass takes off whatever goes into the obstacle, so she slides along it in constant contact. The session 17 /
    // early session 19 tries to lift the push-in after a hit made her leave the wall and come back: a rubber bounce.
    // The constant scrape's sparks are dropped near Umas instead (Hook_Spark0 / 1).
    const float cmd[2] = {f[0] * speed + s[0] * lateral, f[1] * speed + s[1] * lateral};
    v[0] = cmd[0]; v[1] = cmd[1]; v[2] = vz;
    SweepWalls(car, v);
    float* w = (float*)(car + kCarAngVel);
    w[0] = w[1] = 0;
    w[2] = 0;  // drag too: her heading is the lane rail (GetPlayerMotion), sideways motion comes from the steering
    // The CarState rows are only the physics output: push them into the PhysicsMover's rigid body, as
    // PhysicsMover::InitializeStateFromCar does (minus its wheel / engine resets). Test 2026-11-09: without this
    // the car never moved or turned.
    static int lastMode = -1;
    if (*(int*)(car + kCarMoveMode) != lastMode)
        printf("[Uma] player car movement mode %d\n", lastMode = *(int*)(car + kCarMoveMode));
    if (lastMode != 1) return;  // only the PhysicsMover has a rigid body
    uintptr_t mover = *(uintptr_t*)(car + kCarMover);
    uintptr_t body = mover ? *(uintptr_t*)(mover + kMoverRigidBody) : 0;
    if (!body) return;
    reinterpret_cast<void(__thiscall*)(uintptr_t, float*, float*, float*, float*, float*)>(kRigidBodySetState)(
        body, (float*)(car + kCarPos), fwd, v, w, nullptr);
}

// TankMode off: she is light only to what hits her. Session 17 made her rigid body light (mass +0x164) around the
// collision pass and scaled her momentum to match; session 19 (IDA) showed impulses never saw that mass:
// CollisionImpulse 0x5AF0E0 asks each body vt+92, for a car CarCollisionBody::GetMassInverse 0x593A00 = rigid body
// (+104) +0x168, capped at 1 / 1.85 t (flt_7A1884). The momentum scaling alone made her look nearly at rest inside the
// pass, and barrels resolved against that hung in the air. Now CarCollisionBody vt+92 (vtable 0x7A2470 + 92) answers
// a person's inverse mass for an Uma's body, only between Hook_Collisions' before / after of a dynamic contact. Her
// rigid body keeps its real mass, so tyre forces sized for a car still move her (a light body everywhere: 4 km/h, s17).
constexpr float kUmaCollisionMass = 0.05f;  // t: 50 kg, an Uma's size as a person (Vasya, s19)
constexpr uintptr_t kCarCollisionBodyVt = 0x007A2470, kGetMassInverseSlot = kCarCollisionBodyVt + 92,
                    kCarGetMassInverse = 0x00593A00;
bool g_umaTank = false;
uintptr_t g_collisionsTarget = 0, g_collisionsRet = 0;
uintptr_t g_umaRigid[64];
int g_umaRigidCount = 0;  // > 0 only inside a dynamic contact's resolve
// world ms (g_worldMs) of the player Uma's last contact with a moving body, -1 none (was GetTickCount: real time made
// replays differ from their recording, session 41)
long long g_playerDynamicTouch = -1;

float __fastcall UmaGetMassInverse(uintptr_t body, uintptr_t) {
    if (g_umaRigidCount > 0) {
        const uintptr_t rigid = *(uintptr_t*)(body + 104);
        for (int i = 0; i < g_umaRigidCount; ++i)
            if (g_umaRigid[i] == rigid) return 1.0f / kUmaCollisionMass;
    }
    return (float)reinterpret_cast<double(__thiscall*)(uintptr_t)>(kCarGetMassInverse)(body);
}

void InstallUmaMassInverse() {
    auto* slot = (uintptr_t*)kGetMassInverseSlot;
    if (*slot != kCarGetMassInverse) {
        printf("[Uma] CarCollisionBody GetMassInverse slot %08X holds %08X, not hooked\n", unsigned(kGetMassInverseSlot),
               unsigned(*slot));
        return;
    }
    DWORD old; VirtualProtect(slot, 4, PAGE_READWRITE, &old);
    *slot = (uintptr_t)&UmaGetMassInverse;
    VirtualProtect(slot, 4, old, &old);
    printf("[Uma] CarCollisionBody GetMassInverse hooked (Uma %.2f t in collisions, TankMode 0)\n", kUmaCollisionMass);
}

void __cdecl UmaLightBefore(uintptr_t contact) {
    g_umaRigidCount = 0;
    if (!contact) return;
    const uintptr_t a = *(uintptr_t*)(contact + 0xC), b2 = *(uintptr_t*)(contact + 0x10);
    if (!a || !b2 || !*(uint8_t*)(a + 0x12) || !*(uint8_t*)(b2 + 0x12)) return;  // a wall / the track: real mass
    if (g_umaTank || !LiveWorld() || g_slotTypeCount <= 0) return;
    const int n = std::min(*(int*)(LiveWorld() + 0x10), 128);
    int count = 0;
    for (int i = 0; i < n && count < 64; ++i) {
        const uintptr_t car = ((uintptr_t*)(LiveWorld() + 0x1C))[i];
        if (!car || *(int*)(car + kCarMoveMode) != 1) continue;
        const uintptr_t ti = *(uintptr_t*)(car + kCarTypeInfo);
        if (SlotOfType(ti ? *(int*)(ti + 0x840) : -1) < 0) continue;
        const uintptr_t mover = *(uintptr_t*)(car + kCarMover);
        if (const uintptr_t rigid = mover ? *(uintptr_t*)(mover + kMoverRigidBody) : 0) g_umaRigid[count++] = rigid;
    }
    g_umaRigidCount = count;
    // the player's own body in this contact (collision body +104 = rigid body): the runner stops gaining on it
    if (const uintptr_t pc = PlayerCar()) {
        const uintptr_t mover = *(uintptr_t*)(pc + kCarMover);
        const uintptr_t rigid = mover ? *(uintptr_t*)(mover + kMoverRigidBody) : 0;
        const uintptr_t ra = *(uintptr_t*)(a + 104), rb = *(uintptr_t*)(b2 + 104);
        // not against another Uma (Vasya session 41: an AI Uma rubbing her side cost her ~18 m/s a second while the AI
        // Umas, who never get this check, ran on): two runners, both light, neither shoves the other
        const uintptr_t other = ra == rigid ? rb : rb == rigid ? ra : 0;
        bool otherUma = false;
        for (int i = 0; i < count && !otherUma; ++i) otherUma = g_umaRigid[i] == other;
        if (rigid && other && !otherUma) g_playerDynamicTouch = g_worldMs;
    }
}

void __cdecl UmaLightAfter() { g_umaRigidCount = 0; }

// the call's own return address is set aside so the original sees its arguments where it expects them
__declspec(naked) void Hook_Collisions() {
    __asm {
        pop g_collisionsRet
        pushad
        push ecx
        call UmaLightBefore
        add esp, 4
        popad
        call dword ptr [g_collisionsTarget]
        pushad
        call UmaLightAfter
        popad
        push g_collisionsRet
        ret
    }
}

void Underground2::SetUmaTank(bool on) { g_umaTank = on; }
bool Underground2::PlayerTouchingDynamic() { return g_playerDynamicTouch >= 0 && (long long)g_worldMs - g_playerDynamicTouch < 150; }

// AI Uma (session 17): the car's AI steers (nose, turn rate kept); its forward speed is the runner's. Sideways and
// vertical velocity kept (the tyres' grip in a turn, gravity). Only in free roam or once the race is on.
void SweepWalls(uintptr_t car, float* v);  // below, with DrivePlayer
void Underground2::ResetRaceSim() { g_dragLateral = 0; g_playerDynamicTouch = -1; }
bool Underground2::ReplayRecording() {
    const uintptr_t mgr = *(uintptr_t*)0x008650B8;
    return mgr && !*(int*)mgr && *(int*)(mgr + 4);
}
uint32_t Underground2::WorldClock() { return *(uint32_t*)0x0086518C; }  // WorldTimer (re/ug2/NOTES.md, Reset blink)
namespace { struct RaceSimBytes { float dragLateral; long long touch; DWORD worldMs; }; }
std::vector<uint8_t> Underground2::SaveRaceSim() {
    const RaceSimBytes r{g_dragLateral, g_playerDynamicTouch, g_worldMs};
    return std::vector<uint8_t>((const uint8_t*)&r, (const uint8_t*)&r + sizeof r);
}
void Underground2::LoadRaceSim(const std::vector<uint8_t>& b) {
    if (b.size() != sizeof(RaceSimBytes)) return;
    RaceSimBytes r; memcpy(&r, b.data(), sizeof r);
    g_dragLateral = r.dragLateral; g_playerDynamicTouch = r.touch; g_worldMs = r.worldMs;
}
bool Underground2::DriveOtherUma(uintptr_t car, float speed) {
    if (!car) return false;
    const int* race = *(const int**)kCurrentRace;
    const int stage = race ? race[0] : 0;
    // back on physics in a race (session 20): a crash reset (Car::ResetCore) puts her on a simple mover again, which
    // Hook_SetMovementMode can't stop (the switch doesn't start from mode 1)
    const int mode = *(int*)(car + kCarMoveMode);
    if (stage == 4 && mode >= 2 && mode <= 4 && *(int*)(car + 0x24) == 3)
        reinterpret_cast<void(__thiscall*)(uintptr_t, int)>(0x005F46A0)(car, 1);
    if (*(int*)(car + kCarMoveMode) != 1) return false;
    if (stage >= 1 && stage <= 3) return false;
    uintptr_t mover = *(uintptr_t*)(car + kCarMover);
    uintptr_t body = mover ? *(uintptr_t*)(mover + kMoverRigidBody) : 0;
    if (!body) return false;
    float* fwd = (float*)(car + kCarFwd);
    float* v = (float*)(car + kCarVel);
    float f[3] = {fwd[0], fwd[1], 0};
    if (!Normalize(f)) return false;
    // Own steering (session 20, Vasya: "own controller"): the race AI's route ahead of her (controller car+0x2C ->
    // +0x8 object, +0x20: up to 15 world points x, y, z, w every 16 bytes, ~8-12 m apart, starting at the car; found by
    // a memory search in races) is followed by pure pursuit: aim at the first point a look-ahead away, turn at most
    // kTurn per step. Corner speed: the turn the route makes over the next stretch gives a radius, v <= sqrt(a * r).
    // Backing out (speed < 0) keeps the heading.
    {
        constexpr float kTurn = 0.05f, kGain = 0.12f, kGrip = 60.0f;  // max rad per step, share of the error per step (smooth, Vasya: snappy at 0.06 flat), world m/s^2
        const uintptr_t ctl = *(uintptr_t*)(car + 0x2C);
        const uintptr_t route = ctl ? *(uintptr_t*)(ctl + 0x8) : 0;
        const float* pos = (const float*)(car + kCarPos);
        float pts[15][2]; int np = 0;
        if (route && !IsBadReadPtr((void*)(route + 0x20), 15 * 16)) {
            for (int i = 0; i < 15; ++i) {
                const float* q = (const float*)(route + 0x20 + 16 * i);
                // consecutive points only (v3: the first one checked against her position too, so once she was
                // 40 m off the route she had none and ran straight off the map at spurt speed)
                const float d = np ? sqrtf((q[0] - pts[np - 1][0]) * (q[0] - pts[np - 1][0]) +
                                           (q[1] - pts[np - 1][1]) * (q[1] - pts[np - 1][1])) : 0.0f;
                if (!(d < 40.0f) || !(fabsf(q[0]) < 1e5f) || !(fabsf(q[1]) < 1e5f)) break;  // end of the list / junk
                pts[np][0] = q[0]; pts[np][1] = q[1]; ++np;
            }
        }
        if (np >= 2 && speed > 0) {
            const float look = std::max(8.0f, speed * 0.6f);
            int t = np - 1;
            for (int i = 0; i < np; ++i) {
                const float dx = pts[i][0] - pos[0], dy = pts[i][1] - pos[1];
                if (dx * f[0] + dy * f[1] > 0 && dx * dx + dy * dy >= look * look) { t = i; break; }
            }
            // off the route (nearest point > 25 m away): head for the point after the nearest one, slowly
            int nearI = 0; float nd2 = 1e18f;
            for (int i = 0; i < np; ++i) {
                const float dx = pts[i][0] - pos[0], dy = pts[i][1] - pos[1];
                if (dx * dx + dy * dy < nd2) { nd2 = dx * dx + dy * dy; nearI = i; }
            }
            const bool off = nd2 > 25.0f * 25.0f;
            if (off) t = std::min(nearI + 1, np - 1);
            const float want[2] = {pts[t][0] - pos[0], pts[t][1] - pos[1]};
            if (want[0] * want[0] + want[1] * want[1] > 0.25f) {
                const float err = atan2f(f[0] * want[1] - f[1] * want[0], f[0] * want[0] + f[1] * want[1]);
                const float turn = std::clamp(err * (off ? 1.0f : kGain), -kTurn, kTurn);
                // a big heading error (overshot a turn, off the route) slows her right down: turn, don't fly on
                if (off || fabsf(err) > 0.6f) speed = std::min(speed, 30.0f);
                const float c = cosf(turn), sn = sinf(turn);
                const float nf0 = f[0] * c - f[1] * sn, nf1 = f[0] * sn + f[1] * c;
                f[0] = nf0; f[1] = nf1;
            }
            // corner speed (session 20 v2: per-segment angles of 8-12 m steps were noisy and held her at 9-18 m/s):
            // the route's net heading change from her nose to the point ~1.5 s ahead over that distance = 1 / radius
            const float reach = std::max(25.0f, speed * 1.5f);
            int k = np - 1; float dist = 0;
            for (int i = 0; i + 1 < np; ++i) {
                dist += sqrtf((pts[i + 1][0] - pts[i][0]) * (pts[i + 1][0] - pts[i][0]) +
                              (pts[i + 1][1] - pts[i][1]) * (pts[i + 1][1] - pts[i][1]));
                if (dist >= reach) { k = i + 1; break; }
            }
            const float ex = pts[k][0] - pts[k - 1][0], ey = pts[k][1] - pts[k - 1][1];
            const float net = fabsf(atan2f(f[0] * ey - f[1] * ex, f[0] * ex + f[1] * ey));
            const float bend = dist > 5.0f ? net / dist : 0.0f;
            if (bend > 1e-3f) speed = std::min(speed, std::max(sqrtf(kGrip / bend), 15.0f));        }
    }
    const float along = v[0] * f[0] + v[1] * f[1];
    // sideways slide mostly removed (session 20): at her pace the car slid wide in corners and through the barriers;
    // a runner goes where her nose points (half the slide kept per step: still pushed by hits)
    const float side[2] = {v[0] - f[0] * along, v[1] - f[1] * along};
    v[0] = f[0] * speed + side[0] * 0.5f; v[1] = f[1] * speed + side[1] * 0.5f;
    SweepWalls(car, v);  // through walls at speed like the player (2026-11-20)
    // upright like the player (session 20, Vasya: AI Umas tipped over, then ran backwards): up = world Z, forward =
    // her flat heading, only the yaw spin kept; vertical speed capped upwards (kicks can't launch her)
    float* sideRow = (float*)(car + kCarSide);
    float* up = (float*)(car + kCarUp);
    const float u[3] = {0, 0, 1};
    float uf[3]; Cross(up, fwd, uf);
    const float sign = Dot(sideRow, uf) >= 0 ? 1.0f : -1.0f;
    float s[3]; Cross(u, f, s);
    for (int i = 0; i < 3; ++i) { fwd[i] = f[i]; sideRow[i] = s[i] * sign; up[i] = u[i]; }
    v[2] = std::min(v[2], kMaxRiseSpeed + 0.3f * fabsf(speed));
    float* w = (float*)(car + kCarAngVel);
    w[0] = w[1] = w[2] = 0;  // her heading is ours (own steering), no spin from the physics
    reinterpret_cast<void(__thiscall*)(uintptr_t, float*, float*, float*, float*, float*)>(kRigidBodySetState)(
        body, (float*)(car + kCarPos), fwd, v, w, nullptr);
    return true;
}


// Drag lane changes (session 16, re/ug2/NOTES.md "Drag"): the game's drag joy handler 0x4102B0 (events 184/186 left,
// 185/187 right; ctx = DragDriver, its car +0x2C = DragController) writes the controller's request +0x7B4: 0 left /
// 1 right while held (and clears the lane range +0x7B8 / +0x7BC = 255 and the "changing" byte +0x7C0), 2 on release
// (+ byte +0x774 = 1). DragController::Think 0x42DF10 turns a request into a lane range; the DragDriver steers to it.
// Her keys are not the game's bound drag keys, so we write the request the same way on each change of her keys.
void Underground2::SetLaneChange(int dir) {
    static int last = 0;
    uintptr_t car = PlayerCar();
    if (!car || *(int*)(car + 0x24) != 2) { last = 0; return; }
    uintptr_t ctl = *(uintptr_t*)(car + 0x2C);
    if (!ctl || dir == last) return;
    last = dir;
    if (dir) {
        *(int*)(ctl + 0x7B4) = dir < 0 ? 0 : 1;
        *(int*)(ctl + 0x7B8) = 255;
        *(int*)(ctl + 0x7BC) = 255;
    } else {
        *(uint8_t*)(ctl + 0x774) = 1;
        *(int*)(ctl + 0x7B4) = 2;
    }
    *(uint8_t*)(ctl + 0x7C0) = 0;
    printf("[Uma] drag lane change %s\n", dir < 0 ? "left" : dir > 0 ? "right" : "released");
}

// Drag failures (session 16, re/ug2/NOTES.md "Drag"): Race::Update 0x6079E2 finishes a drag racer as
// RACING_CAR_DRAG_TOTALLED (9) when car+0x964 is set, and as RACING_CAR_DRAG_BLOWNENGINE (8) when sub_5942C0 says the
// engine's heat (mover car+0x34 -> +0x48 -> +0x8C) == 2.0. Heat: outside drag the game parks it at -1 (no heat,
// TuneBoostAndDampers); we do the same every runner step, so it never climbs to 2 within one step. Totalled:
// Collision::CheckForWildCollision sets car+0x964 = 1 on a hit >= 30 or a flip (0x59FC53..0x59FC68); a jump there skips
// it for her car (AI cars keep the rule).
namespace {
bool g_runnerRules = false;
uintptr_t g_totalBack = 0x0059FC59, g_totalSkip = 0x0059FC71;

int __stdcall SkipTotalled(uintptr_t car) { return g_runnerRules && car && car == PlayerCar(); }

__declspec(naked) void Hook_Totalled() {
    __asm {
        mov eax, [esi + 0x130]  // the original instruction: the hit car
        push eax
        push ecx
        push edx
        push eax
        call SkipTotalled
        test eax, eax
        pop edx                 // pops keep the flags
        pop ecx
        pop eax
        jnz skip
        jmp dword ptr [g_totalBack]
    skip:
        jmp dword ptr [g_totalSkip]
    }
}

void InstallTotalledHook() {
    static bool done = false;
    if (done) return;
    done = true;
    auto* p = (uint8_t*)0x0059FC53;
    const uint8_t want[6] = {0x8B, 0x86, 0x30, 0x01, 0x00, 0x00};
    if (memcmp(p, want, 6)) {
        printf("[Uma] drag totalled hook: unknown bytes at 0059FC53, left alone\n");
        return;
    }
    DWORD old; VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(&Hook_Totalled) - (0x0059FC53 + 5));
    p[5] = 0x90;
    VirtualProtect(p, 6, old, &old);
    printf("[Uma] drag totalled hook installed\n");
}
}  // namespace

void Underground2::SetPlayerRunnerRules(bool on) {
    InstallTotalledHook();
    g_runnerRules = on;
    uintptr_t car = PlayerCar();
    // writes only in a drag race (control mode 2, physics mover): elsewhere heat is already -1 and the flag never set,
    // and the player's car pointer may be stale for a moment while a race unloads (s16 crash check)
    if (!on || !car || *(int*)(car + 0x24) != 2 || *(int*)(car + kCarMoveMode) != 1) return;
    uintptr_t mover = *(uintptr_t*)(car + kCarMover);
    uintptr_t engine = mover ? *(uintptr_t*)(mover + 0x48) : 0;
    if (engine) *(float*)(engine + 0x8C) = -1.0f;  // no heat (the game's own value outside drag)
    *(uint8_t*)(car + 0x964) = 0;
}

// Stat bars (session 10, re/ug2/NOTES.md "Stat bars / packages for the Training UI"). Our edited packages
// (tools/fng/make_stat_fng.py) replace the stock ones by name when the game loads them: the FEng package chunk loader
// 0x51BD30 is detoured at its entry (not its pointer 0x7FA8BC, which the UG2 Online client swaps and checks).
// Unloader 0x5425A0 frees our copy. Screens:
// - UI_QRCarSelect / UI_OLCarSelect: UIQRCarSelect::UpdateSliders 0x497CD0 (thiscall, this +4 package name, +0x58
//   SelectableCar; GetRide 0x511E00 -> RideInfo: +0 car type, +0x2F0 spec, spec +0x3C our training id). After the
//   game's bars: an Uma car hides STOCK_STATS and fills UMA_STATS with five game cSliders (ctor 0x4FF430, Init
//   0x540C10, SetCurValue 0x4FF550, draw = vtable slot 6), rank texts and icons (texture UMA_STAT_<NAME>).
namespace {
constexpr uintptr_t kFEngLoad = 0x0051BD30, kFEngUnload = 0x005425A0, kQrUpdateSliders = 0x00497CD0;
constexpr uintptr_t kGetRide = 0x00511E00, kFEngFindObject = 0x005379C0, kFEngSetVisibleFn = 0x00495520,
                    kFEngSetInvisibleFn = 0x004954E0, kFEngPrintfFn = 0x00537BE0, kFEngSetTextureHashFn = 0x00495430,
                    kSliderCtor = 0x004FF430, kSliderInit = 0x00540C10, kSliderSetValue = 0x004FF550;
constexpr uint32_t kChunkFEPackage = 0x30203;
Game::StatBars g_bars{};
std::map<std::string, std::vector<uint8_t>> g_fngFiles;  // upper-case package name -> chunk bytes
std::map<uint32_t*, uint32_t*> g_fngLive;                // stock chunk -> our live copy
uint8_t* g_loadTramp = nullptr;
uint8_t* g_unloadTramp = nullptr;
uint8_t* g_qrTramp = nullptr;

uint8_t* Detour(uintptr_t at, const uint8_t* expect, int n, void* hook, const char* what) {
    auto* p = (uint8_t*)at;
    if (memcmp(p, expect, n)) {
        printf("[Uma] stat bars: %s %08X has unknown bytes\n", what, unsigned(at));
        return nullptr;
    }
    auto* t = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    memcpy(t, p, n);
    t[n] = 0xE9;
    *(int32_t*)(t + n + 1) = int32_t(at + n - (uintptr_t(t) + n + 5));
    DWORD o; VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &o);
    p[0] = 0xE9;
    *(int32_t*)(p + 1) = int32_t(uintptr_t(hook) - (at + 5));
    for (int i = 5; i < n; ++i) p[i] = 0x90;
    VirtualProtect(p, n, o, &o);
    return t;
}

const char* ChunkPackageName(const uint32_t* chunk) {  // FEPackage data: magic, ..., name at +40
    __try {
        const uint8_t* d = (const uint8_t*)(chunk + 2);
        if (chunk[0] != kChunkFEPackage || chunk[1] < 64 || *(const uint32_t*)d != 0xE76E4546u) return nullptr;
        return (const char*)d + 40;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

std::string UpperName(const char* s) {
    std::string r = s;
    for (char& c : r) c = (char)toupper((uint8_t)c);
    if (r.size() > 4 && r.compare(r.size() - 4, 4, ".FNG") == 0) r.resize(r.size() - 4);
    return r;
}

// Our own in-game package UMA_HUD.fng (native subtitles, session 13) has no stock chunk to stand in for: it is
// loaded right after the game's song popup package (Chyron_IG in game, Chyron_FE in menus) and unloaded with it.
uint32_t* g_umaHud = nullptr;        // our live chunk, nullptr = not loaded
uint32_t* g_umaHudWith = nullptr;    // the stock chunk it rides on

int __cdecl Hook_FEngLoad(uint32_t* chunk) {
    auto orig = (int(__cdecl*)(uint32_t*))g_loadTramp;
    const char* name = chunk ? ChunkPackageName(chunk) : nullptr;
    if (name && !g_umaHud) {
        const std::string up = UpperName(name);
        auto hud = g_fngFiles.find("UMA_HUD");
        if ((up == "CHYRON_IG" || up == "CHYRON_FE") && hud != g_fngFiles.end()) {
            const int r = orig(chunk);
            auto* copy = (uint32_t*)VirtualAlloc(nullptr, hud->second.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (copy) {
                memcpy(copy, hud->second.data(), hud->second.size());
                orig(copy);
                g_umaHud = copy; g_umaHudWith = chunk;
                printf("[Uma] subtitles: UMA_HUD.fng loaded with %s\n", name);
            }
            return r;
        }
    }
    auto it = name ? g_fngFiles.find(UpperName(name)) : g_fngFiles.end();
    if (it == g_fngFiles.end()) return orig(chunk);
    auto* copy = (uint32_t*)VirtualAlloc(nullptr, it->second.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!copy) return orig(chunk);
    memcpy(copy, it->second.data(), it->second.size());
    g_fngLive[chunk] = copy;
    printf("[Uma] stat bars: %s replaced (%u bytes)\n", name, unsigned(it->second.size()));
    return orig(copy);
}

int __cdecl Hook_FEngUnload(uint32_t* chunk) {
    auto orig = (int(__cdecl*)(uint32_t*))g_unloadTramp;
    if (chunk && chunk == g_umaHudWith && g_umaHud) {
        orig(g_umaHud);
        VirtualFree(g_umaHud, 0, MEM_RELEASE);
        g_umaHud = g_umaHudWith = nullptr;
        printf("[Uma] subtitles: UMA_HUD.fng unloaded\n");
    }
    auto it = g_fngLive.find(chunk);
    if (it == g_fngLive.end()) return orig(chunk);
    int r = orig(it->second);
    VirtualFree(it->second, 0, MEM_RELEASE);
    g_fngLive.erase(it);
    return r;
}

void* FindObj(const char* pkg, const char* name) {
    return ((void*(__cdecl*)(const char*, uint32_t))kFEngFindObject)(pkg, StringHash(name));
}
// FEngSetVisible 0x495520 / FEngSetInvisible 0x4954E0 (cdecl package name, object name hash)
void SetVisible(const char* pkg, const char* name, bool on) {
    if (FindObj(pkg, name))
        ((void(__cdecl*)(const char*, uint32_t))(on ? kFEngSetVisibleFn : kFEngSetInvisibleFn))(pkg, StringHash(name));
}

// cSlider::Init argument (0x540C10): package, image / string names (nullptr = none), min, max, value, step, margin
struct SliderNames {
    const char* pkg; const char* backing; const char* handle; const char* text; const char* cur;
    const char* left; const char* right; float min, max, value, step, margin, pad[2];
};

// fill the UMA_STATS block of package pkg, or hide it (not an Uma car / no data)
void ShowStatBars(const char* pkg, int slot, uint32_t id, int previewRow) {
    float fill[5]{}; const char* rank[5]{};
    const bool uma = slot >= 0 && g_bars.get && g_bars.get(slot, id, fill, rank);
    if (!FindObj(pkg, "UMA_STATS")) return;  // not our package
    // FEng does not hide a group's children with it: every object is shown / hidden by name
    static const char* kStock[] = {"ACCEL", "TOP_SPEED", "HANDLING"};
    static const char* kParts[] = {"_BACKING", "_CUR", "_HANDLE", "_END_CAP"};
    char nm[40];
    for (int k = 0; k < 3; ++k) {
        for (const char* part : kParts) {
            sprintf_s(nm, "%s%s", kStock[k], part);
            SetVisible(pkg, nm, !uma);
        }
        sprintf_s(nm, "STOCK_LABEL_%d", k);
        SetVisible(pkg, nm, !uma);
    }
    static const char* kUma[] = {"UMA_BACKING_%d", "UMA_CUR_%d", "UMA_HANDLE_%d", "UMA_END_%d", "UMA_LABEL_%d",
                                 "UMA_RANK_%d"};
    for (int i = 0; i < 5; ++i)
        for (const char* f : kUma) {
            sprintf_s(nm, f, i);
            SetVisible(pkg, nm, uma);
        }
    for (int k = 0; k < 7; ++k) {  // the backdrop's pieces
        sprintf_s(nm, "UMA_PANEL_%d", k);
        SetVisible(pkg, nm, uma);
    }
    // training screen: the gain of the highlighted row as an orange fill behind the current one (UMA_PREV_i)
    // slider end margin = 46/256 of the backing's width (stock); the training corner layout's bars are 281 wide
    const float margin = FindObj(pkg, "UMA_CORNER") ? 50.5f : 25.0f;
    float after[5];
    const bool preview = uma && previewRow >= 0 && g_bars.after && g_bars.after(slot, id, previewRow, after);
    for (int i = 0; i < 5; ++i) {
        sprintf_s(nm, "UMA_PREV_%d", i);
        if (!FindObj(pkg, nm)) break;  // car select has none
        const bool on = preview && after[i] > fill[i] + 0.0005f;
        SetVisible(pkg, nm, on);
        if (!on) continue;
        // one training is 1-2% of the bar, hidden under the handle: at least 0.06 of the track (11 of the corner
        // layout's 180 units, just past the 16-wide handle's half; Vasya 2026-11-13)
        after[i] = std::min(1.0f, std::max(after[i], fill[i] + 0.06f));
        char b[32], h[32];
        sprintf_s(b, "UMA_BACKING_%d", i); sprintf_s(h, "UMA_PHANDLE_%d", i);
        alignas(4) uint8_t slider[0x44];
        ((void(__thiscall*)(void*))kSliderCtor)(slider);
        SliderNames n{pkg, b, h, nullptr, nm, nullptr, nullptr, 0.0f, 1.0f, 0.0f, 0.2f, margin, {0, 0}};
        ((void(__thiscall*)(void*, SliderNames*, char))kSliderInit)(slider, &n, 0);
        ((void(__thiscall*)(void*, float))kSliderSetValue)(slider, after[i]);
        if (*(void**)(slider + 12) && *(void**)(slider + 16) && *(void**)(slider + 24))
            (*(void(__thiscall**)(void*))(*(uintptr_t*)slider + 24))(slider);
    }
    if (!uma) return;
    for (int i = 0; i < 5; ++i) {
        char b[32], h[32], c[32], e[32], r[32];
        sprintf_s(b, "UMA_BACKING_%d", i); sprintf_s(h, "UMA_HANDLE_%d", i); sprintf_s(c, "UMA_CUR_%d", i);
        sprintf_s(e, "UMA_END_%d", i); sprintf_s(r, "UMA_RANK_%d", i);
        alignas(4) uint8_t slider[0x44];
        ((void(__thiscall*)(void*))kSliderCtor)(slider);
        SliderNames n{pkg, b, h, nullptr, c, e, nullptr, 0.0f, 1.0f, 0.0f, 0.2f, margin, {0, 0}};
        ((void(__thiscall*)(void*, SliderNames*, char))kSliderInit)(slider, &n, 0);
        ((void(__thiscall*)(void*, float))kSliderSetValue)(slider, fill[i]);
        if (*(void**)(slider + 12) && *(void**)(slider + 16) && *(void**)(slider + 24))  // backing, handle, cur found
            (*(void(__thiscall**)(void*))(*(uintptr_t*)slider + 24))(slider);
        if (void* t = FindObj(pkg, r))
            ((void(__cdecl*)(void*, const char*, ...))kFEngPrintfFn)(t, "%s", rank[i] ? rank[i] : "");
    }
}

int __fastcall Hook_QrUpdateSliders(uint8_t* self, void*) {
    int ret = ((int(__thiscall*)(void*))g_qrTramp)(self);
    __try {
        const char* pkg = *(const char**)(self + 4);
        uint8_t* ride = (uint8_t*)((uintptr_t(__thiscall*)(void*))kGetRide)(*(void**)(self + 0x58));
        const int type = *(int*)ride;
        const uint32_t id = *(uint32_t*)(ride + 0x2F0 + 0x3C);
        static int lastType = -2;
        if (type != lastType)
            printf("[Uma] stat bars: %s car type %d slot %d id %08X\n", pkg, lastType = type, SlotOfType(type), id);
        ShowStatBars(pkg, SlotOfType(type), id, -1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        printf("[Uma] stat bars: fault in the car select update\n");
    }
    return ret;
}
// Career car lot / crib car select: their RefreshHeader (thiscall) sets the stock bars at its end; after it, the same
// Uma bars. UICareerCarLot::RefreshHeader 0x4AFE00 (SelectableCar at this +0x58), UICareerCribCarSelect::
// RefreshHeader 0x4B0140 (SelectableCar at this +0x54; locked / empty slots skip the bars and hide BOTTOM_GROUP).
constexpr uintptr_t kCarLotRefresh = 0x004AFE00, kCribRefresh = 0x004B0140;
uint8_t* g_carLotTramp = nullptr;
uint8_t* g_cribTramp = nullptr;

void CarScreenBars(uint8_t* self, int carOffset) {
    __try {
        const char* pkg = *(const char**)(self + 4);
        void* car = *(void**)(self + carOffset);
        if (!pkg || !car) return;
        uint8_t* ride = (uint8_t*)((uintptr_t(__thiscall*)(void*))kGetRide)(car);
        const int type = *(int*)ride;
        ShowStatBars(pkg, SlotOfType(type), *(uint32_t*)(ride + 0x2F0 + 0x3C), -1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        printf("[Uma] stat bars: fault on a career car screen\n");
    }
}
int __fastcall Hook_CarLotRefresh(uint8_t* self, void*) {
    const int r = ((int(__thiscall*)(void*))g_carLotTramp)(self);
    CarScreenBars(self, 0x58);
    return r;
}
int __fastcall Hook_CribRefresh(uint8_t* self, void*) {
    const int r = ((int(__thiscall*)(void*))g_cribTramp)(self);
    CarScreenBars(self, 0x54);
    return r;
}

// training screen (ChoosePerfCategory, this +4 package name, +0x58 highlighted option, option +0x48 its type)
void CategoryStatBars(void* screen) {
    __try {
        auto* s = (uint8_t*)screen;
        const char* pkg = *(const char**)(s + 4);
        if (!pkg || !FindObj(pkg, "UMA_STATS")) return;
        const int slot = TrainingSlot();
        const uint8_t* option = *(uint8_t**)(s + 0x58);
        const int row = slot >= 0 && option ? RowOfType(*(int*)(option + 0x48)) : -1;
        ShowStatBars(pkg, slot, slot >= 0 ? Current->FrontEndTrainingId() : 0, row);
        if (slot >= 0 && g_labelId != Current->FrontEndTrainingId()) {
            g_labelId = Current->FrontEndTrainingId();
            RefreshHeaderForced(screen);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        printf("[Uma] stat bars: fault on the training screen\n");
    }
}
}  // namespace

bool Underground2::InstallStatBars(const char* fngDir, const StatBars& bars) {
    g_bars = bars;
    WIN32_FIND_DATAA fd;
    const std::string dir = fngDir;
    HANDLE f = FindFirstFileA((dir + "\\*.fng").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            FILE* fp = nullptr;
            if (fopen_s(&fp, (dir + "\\" + fd.cFileName).c_str(), "rb") || !fp) continue;
            std::vector<uint8_t> v(fd.nFileSizeLow);
            fread(v.data(), 1, v.size(), fp);
            fclose(fp);
            const char* name = v.size() > 64 ? ChunkPackageName((const uint32_t*)v.data()) : nullptr;
            if (!name) {
                printf("[Uma] stat bars: %s is not a package\n", fd.cFileName);
                continue;
            }
            printf("[Uma] stat bars: package %s from %s\n", name, fd.cFileName);
            g_fngFiles[UpperName(name)] = std::move(v);
        } while (FindNextFileA(f, &fd));
        FindClose(f);
    }
    // push esi; mov esi,[esp+8]; mov eax,[esi]  (loader and unloader start alike)
    static const uint8_t loadPro[7] = {0x56, 0x8B, 0x74, 0x24, 0x08, 0x8B, 0x06};
    // push esi; mov esi,ecx; mov ecx,[esi+58h]; push edi
    static const uint8_t qrPro[7] = {0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x58, 0x57};
    if (!g_fngFiles.empty()) {
        g_loadTramp = Detour(kFEngLoad, loadPro, 7, (void*)&Hook_FEngLoad, "package loader");
        if (g_loadTramp) g_unloadTramp = Detour(kFEngUnload, loadPro, 7, (void*)&Hook_FEngUnload, "package unloader");
    }
    g_qrTramp = Detour(kQrUpdateSliders, qrPro, 7, (void*)&Hook_QrUpdateSliders, "car select bars");
    static const uint8_t lotPro[6] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x58};         // push esi; mov esi,ecx; mov eax,[esi+58h]
    static const uint8_t cribPro[7] = {0x53, 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x5C};  // push ebx; push esi; mov esi,ecx; mov eax,[esi+5Ch]
    g_carLotTramp = Detour(kCarLotRefresh, lotPro, 6, (void*)&Hook_CarLotRefresh, "car lot bars");
    g_cribTramp = Detour(kCribRefresh, cribPro, 7, (void*)&Hook_CribRefresh, "crib car select bars");
    printf("[Uma] stat bars: %d packages, car select %s\n", int(g_fngFiles.size()), g_qrTramp ? "on" : "off");
    return g_qrTramp != nullptr;
}

// --- Native subtitles (session 13, re/ug2/NOTES.md "Native subtitles"): UMA_HUD.fng (tools/hud/make_subtitle_fng.py)
// in the self-drawn look. Pushed like the song popup (FEngPushPackageSpecial 0xE), objects placed every new line:
// 9 box slices (texture UMA_SUBBOX), name + up to 4 lines wrapped here with the font's own GetLineWidth.
// FEObject: +0x18 type (1 image, 2 string), +0x1C flags (|= 0x400000 = changed), +0x24 texture / font hash,
// +0x2C data: +0x1C position xyz, +0x38 size xyz (text: scale). FE space 640 x 480, origin at the centre, y down.
namespace {
constexpr uintptr_t kFEngPushSpecial = 0x00555F50, kFEngIsPushed = 0x0052CF60,
                    kFEngSetColor = 0x0051D7F0, kSubSetSize = 0x0050CB00, kFEngSetTexHash = 0x0050C990,
                    kFindFont = 0x0051BD70, kFontLineWidth = 0x0050BCE0;
const char kHudPkg[] = "UMA_HUD.fng";
constexpr int kLines = 4;
std::string g_subShown;      // speaker + text laid out now

float LineWidth(void* font, const std::wstring& w, uint32_t flags) {
    bool wrapped = false;
    return ((float(__thiscall*)(void*, const wchar_t*, uint32_t, int, bool*))kFontLineWidth)(font, w.c_str(), flags, 0,
                                                                                             &wrapped);
}

std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

void PlaceObj(void* o, float x, float y, float w, float h) {
    auto* d = *(uint8_t**)((uint8_t*)o + 0x2C);
    *(float*)(d + 0x1C) = x; *(float*)(d + 0x20) = y;
    ((void(__cdecl*)(void*, float, float))kSubSetSize)(o, w, h);
    *(uint32_t*)((uint8_t*)o + 0x1C) |= 0x400000u;
}
void Tint(void* o, uint32_t rgb, float a) {
    ((void(__cdecl*)(void*, uint32_t))kFEngSetColor)(o, (rgb & 0xFFFFFF) | (uint32_t(a * 255.0f + 0.5f) << 24));
}
bool g_subBroken = false;     // a fault: drawn by us for the rest of the run

int g_subStep = 0;           // last step reached (log on a fault)
bool SubtitleFrame(const char* speaker, const char* text, float alpha, float scale) {
    {
        g_subStep = 1;
        const bool pushed = ((int(__cdecl*)(const char*))kFEngIsPushed)(kHudPkg) != 0;
        if (!pushed) {
            g_subShown.clear();
            if (alpha <= 0) return true;
            g_subStep = 2;
            ((int(__cdecl*)(int, const char*, int, int, int))kFEngPushSpecial)(0xE, kHudPkg, 0, 0, 0);
            return true;  // objects from the next frame
        }
        g_subStep = 3;
        void* box[9]; void* name = FindObj(kHudPkg, "UMA_SUB_NAME"); void* line[kLines];
        char nm[24];
        for (int k = 0; k < 9; ++k) { sprintf_s(nm, "UMA_SUB_BOX_%d", k); box[k] = FindObj(kHudPkg, nm); if (!box[k]) return false; }
        for (int i = 0; i < kLines; ++i) { sprintf_s(nm, "UMA_SUB_LINE_%d", i); line[i] = FindObj(kHudPkg, nm); if (!line[i]) return false; }
        if (!name) return false;
        static int visLines = 0;
        static bool hasName = false;
        const std::string key = std::string(speaker) + '\x01' + text;
        if (alpha > 0 && key != g_subShown) {
            g_subShown = key;
            g_subStep = 4;
            void* font = ((void*(__cdecl*)(uint32_t))kFindFont)(*(uint32_t*)((uint8_t*)line[0] + 0x24));
            if (!font) return false;
            const uint32_t flags = *(uint32_t*)((uint8_t*)line[0] + 0x1C);
            const float fontH = *(float*)((uint8_t*)font + 0x24) > 1 ? *(float*)((uint8_t*)font + 0x24) : 21.0f;
            // sizes as Subtitles.cpp: text 3.2% of the screen height x SubtitleSize, margins 0.6 x that, corners 0.55,
            // lines wrapped at 60% of the width, box bottom at 86% of the height
            const float px = 480.0f * 0.032f * scale, s = px * 1.3f / fontH, lineH = fontH * s * 1.05f;
            const float pad = px * 0.6f, corner = px * 0.55f, maxW = 640.0f * 0.6f;
            // word wrap with the game's own measure
            g_subStep = 5;
            std::vector<std::string> rows;
            std::string cur, word;
            auto fits = [&](const std::string& t) { return LineWidth(font, Wide(t), flags) * s <= maxW; };
            std::string all = text;
            all += ' ';
            for (char c : all) {
                if (c != ' ' && c != '\n') { word += c; continue; }
                if (!word.empty()) {
                    const std::string tryLine = cur.empty() ? word : cur + ' ' + word;
                    if (cur.empty() || fits(tryLine)) cur = tryLine;
                    else { rows.push_back(cur); cur = word; }
                    word.clear();
                }
                if (c == '\n' && !cur.empty()) { rows.push_back(cur); cur.clear(); }
            }
            if (!cur.empty()) rows.push_back(cur);
            if (int(rows.size()) > kLines) {  // voice lines are short; past 4 lines the rest joins the last one
                for (size_t i = kLines; i < rows.size(); ++i) rows[kLines - 1] += ' ' + rows[i];
                rows.resize(kLines);
            }
            g_subStep = 6;
            hasName = speaker && *speaker;
            float w = hasName ? LineWidth(font, Wide(speaker), flags) * s : 0;
            for (auto& r : rows) w = std::max(w, LineWidth(font, Wide(r), flags) * s);
            visLines = int(rows.size());
            const float nameGap = hasName ? lineH * 0.2f : 0;
            const float bw = w + 2 * pad, bh = 2 * pad + (hasName ? lineH + nameGap : 0) + visLines * lineH - (lineH - fontH * s);
            const float x0 = -bw / 2, y1 = 480.0f * 0.36f, y0 = y1 - bh;
            const float cw[3] = {corner, std::max(0.0f, bw - 2 * corner), corner};
            const float ch[3] = {corner, std::max(0.0f, bh - 2 * corner), corner};
            g_subStep = 7;
            const uint32_t tex = StringHash("UMA_SUBBOX");
            for (int k = 0; k < 9; ++k) {
                const int cx = k % 3, cy = k / 3;
                const float x = x0 + (cx > 0 ? cw[0] : 0) + (cx > 1 ? cw[1] : 0);
                const float y = y0 + (cy > 0 ? ch[0] : 0) + (cy > 1 ? ch[1] : 0);
                ((void(__cdecl*)(void*, uint32_t))kFEngSetTexHash)(box[k], tex);
                PlaceObj(box[k], x + cw[cx] / 2, y + ch[cy] / 2, cw[cx], ch[cy]);
            }
            g_subStep = 8;
            float ty = y0 + pad;
            if (hasName) {
                ((void(__cdecl*)(void*, const char*, ...))kFEngPrintfFn)(name, "%s", speaker);
                PlaceObj(name, x0 + pad, ty, s, s);
                ty += lineH + nameGap;
            }
            for (int i = 0; i < kLines; ++i) {
                ((void(__cdecl*)(void*, const char*, ...))kFEngPrintfFn)(line[i], "%s", i < visLines ? rows[i].c_str() : "");
                PlaceObj(line[i], x0 + pad, ty, s, s);
                ty += lineH;
            }
        }
        g_subStep = 9;
        for (int k = 0; k < 9; ++k) Tint(box[k], 0xFFFFFF, alpha);
        Tint(name, 0xCAF48A, hasName ? alpha : 0);  // lime (202, 244, 138)
        for (int i = 0; i < kLines; ++i) Tint(line[i], 0xFFFFFF, i < visLines ? alpha : 0);
        return true;
    }
}
}  // namespace

static EXCEPTION_RECORD g_subFault;
bool Underground2::NativeSubtitle(const char* speaker, const char* text, float alpha, float scale) {
    if (!g_umaHud || !g_loadTramp || g_subBroken) return false;
    __try {
        return SubtitleFrame(speaker, text, alpha, scale);
    } __except (g_subFault = *(GetExceptionInformation())->ExceptionRecord, EXCEPTION_EXECUTE_HANDLER) {
        g_subBroken = true;
        printf("[Uma] subtitles: fault in the native subtitle (step %d) at %p (%08X, address %p), drawing them ourselves\n",
               g_subStep, g_subFault.ExceptionAddress, unsigned(g_subFault.ExceptionCode),
               (void*)g_subFault.ExceptionInformation[1]);
        return false;
    }
}

// --- Voice events (session 13, re/ug2/NOTES.md "Voice events"): race intro / ending NIS, GO, the finish, new SMS ---
// Races only: dword_89E7B0 = race type, 0 = free roam (PlayerCareerState::IsCareerFreeRoam); free roam also runs
// the countdown stages.
// NIS start 0x43B8E0 (stdcall, 4 args, returns the scene or 0), once per NIS; which one by its return address:
// 0x43B998 the race intro (sub_43B930 from RCStatePreRace), 0x43BB08 the ending (CAnimManager::EndNIS_SafeUpdate).
// Race::SetRaceStage 0x5FC900 (thiscall Race*, stage; 4 racing = GO, set once per race).
// Race::FinishCar 0x606CB0 (thiscall Race*, racer index, place override, bool, reason; once per racer): racer
// r = Race +0xBD0 [index]; after it: place byte r+12 (1 = won), reason word r+16 (0 = finish refused); r+0 car,
// player car when [[car+20]+4] == 1.
// New SMS: SMSMessageQueue::AddMessage 0x5295F0 (thiscall mailbox, SMSMessageData*; retn 4) for story mails, world
// pickups and scheduled ones; sub_529670 (thiscall mailbox, msg, body, subject, extra) for magazine / generic ones.
// Both return the new entry, 0 = duplicate or full.
namespace {
constexpr uintptr_t kSetRaceStage = 0x005FC900, kFinishCar = 0x00606CB0, kMailAdd = 0x00529670,
                    kMailAddMessage = 0x005295F0, kNisStart = 0x0043B8E0, kRaceType = 0x0089E7B0;
constexpr uintptr_t kNisIntroRet = 0x0043B998, kNisEndRet = 0x0043BB08;
Game::VoiceEvents g_voiceEv{};
uint8_t* g_stageTramp = nullptr;
uint8_t* g_finishTramp = nullptr;
uint8_t* g_mailTramp = nullptr;
uint8_t* g_mailAddTramp = nullptr;
uint8_t* g_nisTramp = nullptr;

bool InRace() { return *(int*)kRaceType != 0; }

int __stdcall Hook_NisStart(int a, int b, int c, int d) {
    const uintptr_t from = uintptr_t(_ReturnAddress());
    const int scene = ((int(__stdcall*)(int, int, int, int))g_nisTramp)(a, b, c, d);
    if (scene && InRace() && g_voiceEv.nis && (from == kNisIntroRet || from == kNisEndRet)) {
        printf("[Uma] voice event: %s NIS\n", from == kNisIntroRet ? "intro" : "ending");
        g_voiceEv.nis(from == kNisIntroRet ? 0 : 1);
    }
    return scene;
}

int __fastcall Hook_SetRaceStage(void* race, void*, int stage) {
    const int r = ((int(__thiscall*)(void*, int))g_stageTramp)(race, stage);
    if (stage == 4 && InRace() && g_voiceEv.go) {
        printf("[Uma] voice event: GO\n");
        g_voiceEv.go();
    }
    return r;
}

int __fastcall Hook_FinishCar(uint8_t* race, void*, int idx, int place, int flag, int reason) {
    const int r = ((int(__thiscall*)(void*, int, int, int, int))g_finishTramp)(race, idx, place, flag, reason);
    __try {
        const uint8_t* racer = *(uint8_t**)(race + 0xBD0 + 4 * idx);
        const uint8_t* car = racer ? *(uint8_t**)racer : nullptr;
        if (car && *(uint32_t*)(*(uint8_t**)(car + 20) + 4) == 1 && *(uint16_t*)(racer + 16) != 0) {
            printf("[Uma] voice event: player finished, place %d, reason %d\n", racer[12], *(uint16_t*)(racer + 16));
            if (g_voiceEv.finish) g_voiceEv.finish(racer[12]);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        printf("[Uma] voice event: fault reading the finish\n");
    }
    return r;
}

void NewMessage(const char* how) {
    printf("[Uma] voice event: new message (%s)\n", how);
    if (g_voiceEv.message && !strcmp(how, "notice")) g_voiceEv.message();  // the adds only log
}
void* __fastcall Hook_MailAdd(void* box, void*, void* msg, uint32_t body, uint32_t subject, uint32_t extra) {
    void* e = ((void*(__thiscall*)(void*, void*, uint32_t, uint32_t, uint32_t))g_mailTramp)(box, msg, body, subject, extra);
    if (e) NewMessage("generic");
    return e;
}
// SMSMessageManager::Update 0x4DB8C0 calls EventIndicator::AddEvent 0x4C9170 (thiscall indicator, type 0x13, new
// count) at 0x4DB8F6 only when the mailbox's unread count (mailbox +0x1404) rises: the HUD's new-message notice. Ug2Online's
// messages reach neither add function above (Vasya 2026-11-14: no event for voice mails or pickups), so this is the
// one that counts.
uintptr_t g_smsNoticeTarget = 0;
int __fastcall Hook_SmsNotice(void* indicator, void*, int type, int count) {
    NewMessage("notice");
    return ((int(__thiscall*)(void*, int, int))g_smsNoticeTarget)(indicator, type, count);
}
void* __fastcall Hook_MailAddMessage(void* box, void*, void* msg) {
    void* e = ((void*(__thiscall*)(void*, void*))g_mailAddTramp)(box, msg);
    if (e) NewMessage("queue");
    return e;
}
}  // namespace

bool Underground2::InstallVoiceEvents(const VoiceEvents& ev) {
    g_voiceEv = ev;
    static const uint8_t stagePro[5] = {0x55, 0x8B, 0x6C, 0x24, 0x08};               // push ebp; mov ebp,[esp+8]
    static const uint8_t finishPro[5] = {0x51, 0x8B, 0x44, 0x24, 0x08};              // push ecx; mov eax,[esp+8]
    static const uint8_t mailPro[7] = {0x55, 0x8B, 0xEC, 0x53, 0x8B, 0x5D, 0x08};    // push ebp; mov ebp,esp; push ebx; mov ebx,[ebp+8]
    static const uint8_t nisPro[5] = {0x8B, 0x44, 0x24, 0x04, 0x56};                 // mov eax,[esp+4]; push esi
    g_nisTramp = Detour(kNisStart, nisPro, 5, (void*)&Hook_NisStart, "NIS start");
    g_stageTramp = Detour(kSetRaceStage, stagePro, 5, (void*)&Hook_SetRaceStage, "race stage");
    g_finishTramp = Detour(kFinishCar, finishPro, 5, (void*)&Hook_FinishCar, "race finish");
    g_mailTramp = Detour(kMailAdd, mailPro, 7, (void*)&Hook_MailAdd, "new message");
    g_mailAddTramp = Detour(kMailAddMessage, mailPro, 7, (void*)&Hook_MailAddMessage, "new message (queue)");
    g_smsNoticeTarget = HookCall(0x004DB8F6, (void*)&Hook_SmsNotice, "new message notice", 0x004C9170);
    printf("[Uma] voice events: NIS %s, GO %s, finish %s, messages %s / %s\n", g_nisTramp ? "on" : "off",
           g_stageTramp ? "on" : "off", g_finishTramp ? "on" : "off", g_mailAddTramp ? "on" : "off",
           g_mailTramp ? "on" : "off");
    return g_nisTramp || g_stageTramp || g_finishTramp || g_mailTramp || g_mailAddTramp;
}

// --- Uma gauge on the stock tachometer (session 11, IDA 2026-11-13; re/ug2/NOTES.md "In-game HUD packages") ---
// Player::UpdateHud 0x600590 -> DetermineHudFeatures (E8 at 0x600595, thiscall -> u64 feature bits; 6 tachometer,
// 50 NOS, ArchieGoldmill's NFSC_CustomHud) -> FEngHud::Update -> Tachometer::Update 0x4C68D0 /
// NitrousGauge::Update 0x4C7B20. Redirected calls, all chained like the others (HookCall):
// - 0x4C69DB CalcAngleForRPM 0x4AA0E0 (rpm, sweep, EngineInfo*, ...) cdecl -> st0: angle = clamp(rpm / EngineInfo
//   +8, 0, 1) x sweep, so +8 is the dial's full scale (+4 is far lower: her sprint stopped at "3.5", Vasya
//   2026-11-13). The red zone starts at ~7 of the dial's 8: needle 1 = 7/8 of full scale = her last-spurt cadence.
// - 0x4C6A9E FEngPrintf(gear string, "%c", letter): a blank. 0x4C6B3A FEngSetVisible(shift light): invisible.
// - 0x4C7B45 CarState::GetNosPercentageLeft (thiscall -> st0) inside NitrousGauge::Update only: her HP 0..1 (the car's
//   own NOS logic still reads its real value). The gauge shows only with the NOS bit, forced on for her.
// Nothing edits HUD_SingleRace.fng: Ug2Online ships its own (40 minimap icons).
namespace {
constexpr uintptr_t kHudFeaturesCall = 0x00600595, kRpmAngleCall = 0x004C69DB, kGearPrintCall = 0x004C6A9E,
                    kShiftShowCall = 0x004C6B3A, kNosLeftCall = 0x004C7B45;
constexpr uintptr_t kFEngSetInvisible = 0x0050CA00;
Game::HudGauge g_gauge;
uintptr_t g_hudFeaturesTarget, g_rpmAngleTarget, g_gearPrintTarget, g_shiftShowTarget, g_nosLeftTarget;

unsigned long long __fastcall Hook_HudFeatures(void* self, void*) {
    unsigned long long bits = reinterpret_cast<unsigned long long(__thiscall*)(void*)>(g_hudFeaturesTarget)(self);
    if (g_gauge.on && (bits & (1ull << 6))) bits |= 1ull << 50;  // her HP on the NOS gauge, wherever the tach shows
    return bits;
}
// Dial numbers (session 12): ChooseLoadableTextures 0x5ED9B0 (cdecl: car type, EngineInfo*, units, out[8], hud
// index) fills out[0] = "3RDPERSON_<L>LINES_CUSTOM_<hud>" (dial numbers, Tachometer+80), out[1] = REDLINE_<r>
// (+124). Each lines texture spans 0..L rpm over 235 deg (flt_798510); the ctor sets the needle sweep +196 =
// F / L x 235 (F = EngineInfo+8). For an Uma type the call at 0x4F571F (Tachometer ctor only; the drag tach and
// TrackLoader::LoadHudTextures keep theirs) gets our UMA_STRIDELINES (UmaUG2_FE.BIN, tools/hud/make_stride_dial.py)
// and a red arc starting at her cruise cadence (differs per Uma and with training): our UMA_REDLINE_<nn> (stock
// format, drawn and tinted the stock way; frame fitted on the stock arcs), else the stock 3RDPERSON_REDLINE_6500
// (InGameCommon, always loaded): its frame is the same on every dial, so it starts at 6500/8500 x 235 = 3.06 on 0..4.
constexpr uintptr_t kChooseHudTexCall = 0x004F571F;
uintptr_t g_chooseHudTexTarget;
// The tach is created before her first runner tick, so her cruise cadence is not known yet: the ctor's redline
// FEngSetTextureHash (0x4F57C3, FEImage* = Tachometer+124) is caught for an Uma tach, and RedArcTick (needle hook,
// every frame of that tach) sets UMA_REDLINE_<nn> = first arc at or above her cadence; again if it changes (training).
constexpr uintptr_t kRedlineTexCall = 0x004F57C3, kFEngSetTextureHash = 0x0050C990;
uintptr_t g_redlineTexTarget;
bool g_redArcWanted;
void* g_redArcObj;
int g_redArcFor;
// Our arcs are 128x128 (the stock 128x32 frame is their top quarter) so arcs starting below ~1.95 strides/s fit:
// the image is made 4x taller downwards. FEObject+0x2C = data: +0x1C/+0x20 position = the CENTRE (FEngSetTopLeft
// 0x51D380 adds size x 0.5), +0x38/+0x3C size; FEngSetSize 0x50CB00 also sets the dirty bit obj+0x1C |= 0x400000.
constexpr uintptr_t kFEngSetSize = 0x0050CB00;
bool g_redArcTall;
float g_arcBase[4];             // tall image: w, h, centre x, y (before the [Hud] RedArc* tuning)
float g_arcApplied[4] = {1, 1, 0, 0};
void ApplyRedArcTuning(void* img, const float* t) {
    uint8_t* d = *(uint8_t**)((uint8_t*)img + 0x2C);
    if (!d) return;
    // scale about the top edge's centre (the stock frame = our top quarter), then offset
    const float w = g_arcBase[0] * t[0], h = g_arcBase[1] * t[1];
    *(float*)(d + 0x1C) = g_arcBase[2] + t[2];
    *(float*)(d + 0x20) = g_arcBase[3] - g_arcBase[1] * 0.5f + h * 0.5f + t[3];
    reinterpret_cast<void(__cdecl*)(void*, float, float)>(kFEngSetSize)(img, w, h);
    for (int i = 0; i < 4; ++i) g_arcApplied[i] = t[i];
    printf("[Uma] tach: red arc tuning scale %.3f x %.3f, offset %.2f, %.2f (size %.1f x %.1f)\n", t[0], t[1], t[2], t[3], w, h);
}
void MakeRedArcTall(void* img) {
    uint8_t* d = *(uint8_t**)((uint8_t*)img + 0x2C);
    if (!d) return;
    const float w = *(float*)(d + 0x38), h = *(float*)(d + 0x3C);
    g_arcBase[0] = w; g_arcBase[1] = 4 * h;
    g_arcBase[2] = *(float*)(d + 0x1C); g_arcBase[3] = *(float*)(d + 0x20) + 1.5f * h;  // centre down: top edge stays
    g_redArcTall = true;
    const float one[4] = {1, 1, 0, 0};
    ApplyRedArcTuning(img, g_gauge.arc[0] > 0 ? g_gauge.arc : one);
}
void __cdecl Hook_RedlineTex(void* img, uint32_t hash) {
    reinterpret_cast<void(__cdecl*)(void*, uint32_t)>(g_redlineTexTarget)(img, hash);
    if (g_redArcWanted) { g_redArcObj = img; g_redArcTall = false; }
    g_redArcWanted = false;
}
void RedArcTick() {
    if (!g_redArcObj || g_gauge.redline <= 0) return;
    const int nn = std::min(39, std::max(10, int(std::ceil(g_gauge.redline * 10.0f - 0.05f))));
    if (g_redArcTall && g_gauge.arc[0] > 0 && g_gauge.arc[1] > 0 && memcmp(g_gauge.arc, g_arcApplied, sizeof g_arcApplied))
        ApplyRedArcTuning(g_redArcObj, g_gauge.arc);
    const int want = g_gauge.arcRef ? 1000 : nn;  // 1000 = the reference circle
    if (want == g_redArcFor) return;
    g_redArcFor = want;
    char name[32];
    if (g_gauge.arcRef) strcpy_s(name, "UMA_REDLINE_REF");
    else sprintf_s(name, "UMA_REDLINE_%d", nn);
    uint32_t h = 0xFFFFFFFF;
    for (const char* s = name; *s; ++s) h = h * 33 + uint8_t(*s);
    const bool ok = reinterpret_cast<uintptr_t(__cdecl*)(uint32_t, int, int)>(kFeGetTextureInfo)(h, 0, 0) != 0;
    if (ok) {
        if (!g_redArcTall) MakeRedArcTall(g_redArcObj);  // only with our (tall) arc, never the stock one
        reinterpret_cast<void(__cdecl*)(void*, uint32_t)>(kFEngSetTextureHash)(g_redArcObj, h);
    }
    printf("[Uma] tach: cruise cadence %.2f strides/s -> red arc %s%s\n", g_gauge.redline, name, ok ? "" : " MISSING (stock arc kept)");
}

void __cdecl Hook_ChooseHudTex(int carType, void* engine, int units, uint32_t* out, int hudIndex) {
    reinterpret_cast<void(__cdecl*)(int, void*, int, uint32_t*, int)>(g_chooseHudTexTarget)(carType, engine, units, out, hudIndex);
    g_redArcObj = 0;  // any new tach: the old one's image is gone with its HUD
    g_redArcWanted = false;
    if (!IsSlotType(carType)) return;
    LoadFeTextures();  // once; normally done in the menus, but a boot straight into the world (FastTest) skips them
    uint32_t h = 0xFFFFFFFF;  // bStringHash
    for (const char* s = "UMA_STRIDELINES"; *s; ++s) h = h * 33 + uint8_t(*s);
    // red arc: set per frame from the needle hook once her cruise cadence is known (RedArcTick); stock REDLINE_6500
    // (3.06 on our dial) until then or if our arcs are missing
    g_redArcFor = 0;
    g_redArcWanted = true;
    uint32_t b = 0xFFFFFFFF;
    for (const char* s = "3RDPERSON_REDLINE_6500"; *s; ++s) b = b * 33 + uint8_t(*s);
    auto loaded = [](uint32_t t) { return reinterpret_cast<uintptr_t(__cdecl*)(uint32_t, int, int)>(kFeGetTextureInfo)(t, 0, 0) != 0; };
    if (loaded(h)) {
        out[0] = h;
        out[1] = b;
    } else printf("[Uma] UMA_STRIDELINES not loaded: stock tach numbers\n");
}

float __cdecl Hook_RpmAngle(float rpm, float a, const uint8_t* engine, void* hud) {
    if (g_gauge.on) RedArcTick();
    // needle = fraction of our dial (0..1 = the whole 235 deg). The stock sweep F / L x 235 stops the needle at the
    // car's full scale F, short of our dial's end (Vasya 2026-11-13), so pass the full 235 and rpm = needle x F.
    if (g_gauge.on && engine) { a = 235.0f; rpm = std::max(0.0f, g_gauge.needle) * *(const float*)(engine + 8); }
    return reinterpret_cast<float(__cdecl*)(float, float, const uint8_t*, void*)>(g_rpmAngleTarget)(rpm, a, engine, hud);
}
int __cdecl Hook_GearPrint(void* str, const char* fmt, int letter) {
    if (g_gauge.on) return reinterpret_cast<int(__cdecl*)(void*, const char*, ...)>(g_gearPrintTarget)(str, "%s", "");
    return reinterpret_cast<int(__cdecl*)(void*, const char*, ...)>(g_gearPrintTarget)(str, fmt, letter);
}
void __cdecl Hook_ShiftShow(void* obj) {
    if (g_gauge.on) reinterpret_cast<void(__cdecl*)(void*)>(kFEngSetInvisible)(obj);
    else reinterpret_cast<void(__cdecl*)(void*)>(g_shiftShowTarget)(obj);
}
// Stamina bar (Vasya 2026-11-14): the NOS gauge in red. NitrousGauge ctor 0x4F6A90 (called once from FEngHud ctor at
// 0x4F8E6C, thiscall(pkg name, int)): +0x20 NOS_LINE, +0x24 NOS_GAMEBREAKER (the bar shown, tinted each frame by
// FEngSetColor with +0x2C, or +0x30 above 100%), +0x28 NOS_MASK (rotated to the level). Colours are ARGB.
constexpr uintptr_t kNosGaugeCtorCall = 0x004F8E6C, kNosGaugeCtor = 0x004F6A90,
                    kFEHashUpper = 0x00505450, kFEngFindImage = 0x00537A60;
constexpr uint32_t kStaminaColor = 0x96E02020;
uintptr_t g_nosCtorTarget;
uint8_t* g_nosGauge;
uint32_t g_nosColors[2];
// The "N2O" logo is cut into the textures (FrontB.lzc): NOS_FILL = TACH_NOS_BACKING (dark track), NOS_LINE =
// TACH_NOS_ALPHA (white bar), NOS_GAMEBREAKER = TACH_NOS (GLOBAL/InGameRace.bun; blend 6 = cut by the rotating NOS_MASK, so ours copies it). Ours without the logo
// (tools/hud/make_stamina_bar.py) replace them while the gauge is hers; FEngSetTextureHash keeps it per image.
void* g_nosImg[3];
uint32_t g_nosTex[3];
bool g_nosOurs;
uint32_t BinHash(const char* s) { uint32_t h = 0xFFFFFFFF; for (; *s; ++s) h = h * 33 + uint8_t(*s); return h; }
void* __fastcall Hook_NosGaugeCtor(uint8_t* self, void*, const char* pkg, int a3) {
    reinterpret_cast<void*(__thiscall*)(void*, const char*, int)>(g_nosCtorTarget)(self, pkg, a3);
    g_nosGauge = self;
    g_nosColors[0] = *(uint32_t*)(self + 0x2C);
    g_nosColors[1] = *(uint32_t*)(self + 0x30);
    const char* names[3] = {"NOS_FILL", "NOS_LINE", "NOS_GAMEBREAKER"};
    for (int i = 0; i < 3; ++i) {
        const int h = reinterpret_cast<int(__cdecl*)(const char*)>(kFEHashUpper)(names[i]);
        g_nosImg[i] = reinterpret_cast<void*(__cdecl*)(const char*, int)>(kFEngFindImage)(pkg, h);
        g_nosTex[i] = g_nosImg[i] ? *(uint32_t*)((uint8_t*)g_nosImg[i] + 0x24) : 0;
    }
    g_nosOurs = false;
    return self;
}
void NosTextures(bool ours) {
    if (ours == g_nosOurs) return;
    const uint32_t back = BinHash("UMA_NOS_BACKING"), bar = BinHash("UMA_NOS_ALPHA"), shown = BinHash("UMA_NOS");
    if (ours && !reinterpret_cast<uintptr_t(__cdecl*)(uint32_t, int, int)>(kFeGetTextureInfo)(bar, 0, 0)) return;
    g_nosOurs = ours;
    const uint32_t mine[3] = {back, bar, shown};
    // drag package: its images show DRAG_NOS_BACKING / DRAG_NOS_FILL (another shape): ours are those with "HP"
    const uint32_t dragBack = BinHash("DRAG_NOS_BACKING"), dragFill = BinHash("DRAG_NOS_FILL");
    for (int i = 0; i < 3; ++i) {
        if (!g_nosImg[i]) continue;
        uint32_t t = ours ? mine[i] : g_nosTex[i];
        if (ours && g_nosTex[i] == dragBack) t = BinHash("UMA_DRAG_NOS_BACKING");
        if (ours && g_nosTex[i] == dragFill) t = BinHash("UMA_DRAG_NOS_FILL");
        if (ours && !reinterpret_cast<uintptr_t(__cdecl*)(uint32_t, int, int)>(kFeGetTextureInfo)(t, 0, 0)) t = g_nosTex[i];
        reinterpret_cast<void(__cdecl*)(void*, uint32_t)>(kFEngSetTextureHash)(g_nosImg[i], t);
    }
    printf("[Uma] NOS gauge: %s textures\n", ours ? "stamina (no N2O logo)" : "stock");
}
double __fastcall Hook_NosLeft(void* carState, void*) {
    if (g_nosGauge) {  // the colour FEngSetColor copies right after this call
        *(uint32_t*)(g_nosGauge + 0x2C) = g_gauge.on ? kStaminaColor : g_nosColors[0];
        *(uint32_t*)(g_nosGauge + 0x30) = g_gauge.on ? kStaminaColor : g_nosColors[1];
        NosTextures(g_gauge.on);
    }
    // drag: the gauge shows its +0x20 bar (NOS_LINE) as an arc and never colours it (stock blue): hers is stamina red
    if (g_gauge.on && g_nosGauge && (*(int*)0x00890108 || *(uint8_t*)0x0089E7D8))
        if (void* bar = *(void**)(g_nosGauge + 0x20)) reinterpret_cast<void(__cdecl*)(void*, uint32_t)>(0x0051D7F0)(bar, kStaminaColor);
    if (g_gauge.on) return std::min(1.0f, std::max(0.001f, g_gauge.hp));  // 0 would hide the gauge
    return reinterpret_cast<double(__thiscall*)(void*)>(g_nosLeftTarget)(carState);
}

// --- Drag HUD (session 16, IDA; re/ug2/NOTES.md "Drag HUD") ---
// FEngHud ctor 0x4F8BF0 builds a DragTachometer (ctor 0x4F6500, Update 0x4C7090) instead of the Tachometer in a drag
// race; NitrousGauge and EngineTempGauge (Update 0x4C7AA0) are shared. The drag tach has its own textures
// (GLOBAL/InGameDrag.bun): ChooseLoadableTextures at 0x4F68DF gives DRAG_RPM_<L>_LINES (L = 7000..10000 by tach style;
// -> lines image tach+0x2C) and DRAG_RPM_REDLINES_<r> (-> RPM_REDLINE tach+0x28). All four lines textures put 0 and
// L on the same arc, so ours (tools/hud/make_drag_hud.py) is one UMA_DRAG_LINES. Her red arc: UMA_DRAG_REDLINE_<nn>
// (or _REF, the full dial, while fitting) in the same 256x512 frame, on the RPM_REDLINE image laid over the dial and
// tuned live with [Hud] DragRedArc* (scale about the dial's pivot, then move). Needle: sub_4AB210
// (stdcall rpm, EngineInfo*, angle table; ecx = the tach) at 0x4C7216 = start + clamp(rpm / F) x (end - start),
// F = EngineInfo+8, degrees; hers = start + needle x (end - start) x L / F, so her dial top lands on the stock "L".
// Hidden for her: the gear letter (FEngPrintf "%c" 0x4C737E), the over-rev blink (FEngSetScript 0x4C72FF), the
// needle's shift colours (FEngSetColor 0x4C789A red / 0x4C78F8 green / 0x4C7A57 pulse), the shift light
// (FEngSetVisible 0x4C7A63) and the heat bar (SetVerticalBarValue thiscall 0x4C66F0 at 0x4C7AE7 / 0x4C7B15).
constexpr uintptr_t kDragTexCall = 0x004F68DF, kDragNeedleCall = 0x004C7216,
                    kDragGearCall = 0x004C737E, kDragBlinkCall = 0x004C72FF, kDragShiftLightCall = 0x004C7A63,
                    kHeatBarCalls[2] = {0x004C7AE7, 0x004C7B15}, kDragNeedleColorCalls[3] = {0x004C789A, 0x004C78F8, 0x004C7A57};
uintptr_t g_dragTexTarget, g_dragNeedleTarget, g_dragGearTarget, g_dragBlinkTarget,
          g_dragShiftLightTarget, g_heatBarTarget[2], g_dragNeedleColorTarget[3];
float g_dragLinesMax = 8000.0f;  // L of the stock lines texture the drag tach asked for
int g_dragArcFor = -1;           // red arc texture on the drag tach now (nn, 1000 = REF; 0 = none yet, -1 = not hers)
float g_dragArcApplied[4];
bool FeTexLoaded(uint32_t h) { return reinterpret_cast<uintptr_t(__cdecl*)(uint32_t, int, int)>(kFeGetTextureInfo)(h, 0, 0) != 0; }

void __cdecl Hook_DragHudTex(int carType, void* engine, int units, uint32_t* out, int hudIndex) {
    reinterpret_cast<void(__cdecl*)(int, void*, int, uint32_t*, int)>(g_dragTexTarget)(carType, engine, units, out, hudIndex);
    g_dragArcFor = -1;
    if (!IsSlotType(carType)) return;
    LoadFeTextures();
    char name[32];
    for (int l = 7000; l <= 10000; l += 1000) {
        sprintf_s(name, "DRAG_RPM_%d_LINES", l);
        if (out[0] == BinHash(name)) g_dragLinesMax = float(l);
    }
    g_dragArcFor = 0;
    if (FeTexLoaded(BinHash("UMA_DRAG_LINES"))) out[0] = BinHash("UMA_DRAG_LINES");
    else printf("[Uma] UMA_DRAG_LINES not loaded: stock drag dial numbers\n");
    printf("[Uma] drag tach: stock dial top %.0f\n", g_dragLinesMax);
}
// The red arc image over the dial: the lines image's box (FEObject+0x2C data: +0x1C/+0x20 centre, +0x38/+0x3C size),
// scaled by t[0], t[1] about the dial's pivot (texture point 358.9, 213.5 of 256x512), then moved by t[2], t[3]. The
// two images hang off different parents (log s16: dial 256x512 at 40, 23; stock red arc 128x128 at -135, -136), so the
// frames are matched once per tach from the stock arc, which is drawn on the dial: its circle (fit on
// DRAG_RPM_REDLINES_*: centre 257.4, 201.4 of 128x128, r ~227) has the dial's pivot as centre.
float g_dragFrame[2];  // dial-frame point minus red-frame point of the same screen point
void PlaceDragArc(void* red, void* lines, const float* t, bool first) {
    uint8_t* r = *(uint8_t**)((uint8_t*)red + 0x2C);
    uint8_t* l = *(uint8_t**)((uint8_t*)lines + 0x2C);
    if (!r || !l) return;
    const float cx = *(float*)(l + 0x1C), cy = *(float*)(l + 0x20), w = *(float*)(l + 0x38), h = *(float*)(l + 0x3C);
    const float px = cx + (358.9f / 256.0f - 0.5f) * w, py = cy + (213.5f / 512.0f - 0.5f) * h;  // pivot, dial frame
    if (first) {  // the red image still has its stock box
        const float rx = *(float*)(r + 0x1C), ry = *(float*)(r + 0x20), rw = *(float*)(r + 0x38), rh = *(float*)(r + 0x3C);
        g_dragFrame[0] = px - (rx + (257.4f / 128.0f - 0.5f) * rw);
        g_dragFrame[1] = py - (ry + (201.4f / 128.0f - 0.5f) * rh);
        printf("[Uma] drag red arc: stock box %.1f x %.1f at %.1f, %.1f; frames differ by %.1f, %.1f\n", rw, rh, rx, ry,
               g_dragFrame[0], g_dragFrame[1]);
    }
    *(float*)(r + 0x1C) = px + (cx - px) * t[0] + t[2] - g_dragFrame[0];
    *(float*)(r + 0x20) = py + (cy - py) * t[1] + t[3] - g_dragFrame[1];
    reinterpret_cast<void(__cdecl*)(void*, float, float)>(kFEngSetSize)(red, w * t[0], h * t[1]);
    for (int i = 0; i < 4; ++i) g_dragArcApplied[i] = t[i];
    printf("[Uma] drag red arc: scale %.3f x %.3f, offset %.2f, %.2f\n", t[0], t[1], t[2], t[3]);
}
float __fastcall Hook_DragNeedle(uint8_t* tach, void*, float rpm, const uint8_t* engine, const float* angles) {
    auto stock = reinterpret_cast<float(__stdcall*)(float, const uint8_t*, const float*)>(g_dragNeedleTarget);
    if (!g_gauge.on || !angles || !engine) return stock(rpm, engine, angles);
    void* red = tach ? *(void**)(tach + 0x28) : nullptr;
    void* lines = tach ? *(void**)(tach + 0x2C) : nullptr;
    if (red && lines && g_dragArcFor >= 0) {
        // her arc from her cruise cadence (again when training changes it), the full dial while fitting
        const int nn = g_gauge.arcRef ? 1000
                     : g_gauge.redline > 0 ? std::min(39, std::max(10, int(std::ceil(g_gauge.redline * 10.0f - 0.05f)))) : 0;
        const float one[4] = {1, 1, 0, 0};
        const float* t = g_gauge.arc[0] > 0 && g_gauge.arc[1] > 0 ? g_gauge.arc : one;
        if (nn && nn != g_dragArcFor) {
            char name[32];
            if (nn == 1000) strcpy_s(name, "UMA_DRAG_REDLINE_REF");
            else sprintf_s(name, "UMA_DRAG_REDLINE_%d", nn);
            if (FeTexLoaded(BinHash(name))) {
                if (!g_dragArcFor) PlaceDragArc(red, lines, t, true);  // first time on this tach
                reinterpret_cast<void(__cdecl*)(void*, uint32_t)>(kFEngSetTextureHash)(red, BinHash(name));
                printf("[Uma] drag tach: cruise cadence %.2f strides/s -> %s\n", g_gauge.redline, name);
            } else printf("[Uma] drag tach: %s MISSING (stock red arc kept)\n", name);
            g_dragArcFor = nn;
        } else if (g_dragArcFor > 0 && memcmp(t, g_dragArcApplied, sizeof g_dragArcApplied)) {
            PlaceDragArc(red, lines, t, false);
        }
    }
    const float start = angles[3], end = angles[4];  // analog dial (dword_89E7C0 == 1)
    const float span = end > start ? end - start : end + 360.0f - start;
    const float full = *(const float*)(engine + 8);
    float a = start + std::min(1.0f, std::max(0.0f, g_gauge.needle)) * span * (full > 0 ? g_dragLinesMax / full : 1.0f);
    if (a > 360.0f) a -= 360.0f;
    return a;
}
int __cdecl Hook_DragGear(void* str, const char* fmt, int letter) {
    auto print = reinterpret_cast<int(__cdecl*)(void*, const char*, ...)>(g_dragGearTarget);
    return g_gauge.on ? print(str, "%s", "") : print(str, fmt, letter);
}
int __cdecl Hook_DragBlink(void* obj, const char* script, int a3) {
    if (g_gauge.on) return 0;
    return reinterpret_cast<int(__cdecl*)(void*, const char*, int)>(g_dragBlinkTarget)(obj, script, a3);
}
template <int I> void __cdecl Hook_DragNeedleColor(void* obj, uint32_t color) {
    if (!g_gauge.on) reinterpret_cast<void(__cdecl*)(void*, uint32_t)>(g_dragNeedleColorTarget[I])(obj, color);
}
void __cdecl Hook_DragShiftLight(void* obj) {
    if (g_gauge.on) reinterpret_cast<void(__cdecl*)(void*)>(kFEngSetInvisible)(obj);
    else reinterpret_cast<void(__cdecl*)(void*)>(g_dragShiftLightTarget)(obj);
}
// the shift message (tach+0x74: "SHORT SHIFT", "OVER REV", ...; Vasya s16) is shown by FEngSetVisible at four places
constexpr uintptr_t kDragShiftMsgCalls[4] = {0x004C7486, 0x004C74D7, 0x004C764B, 0x004C7695};
uintptr_t g_dragShiftMsgTarget[4];
template <int I> void __cdecl Hook_DragShiftMsg(void* obj) {
    if (g_gauge.on) reinterpret_cast<void(__cdecl*)(void*)>(kFEngSetInvisible)(obj);
    else reinterpret_cast<void(__cdecl*)(void*)>(g_dragShiftMsgTarget[I])(obj);
}
// HudElement::SetVerticalBarValue: thiscall, 6 stack args (ret 0x18): obj, value, max, two angles, flag
template <int I> int __fastcall Hook_HeatBar(void* self, void*, void* obj, float v, float max, float a, float b, int flag) {
    if (g_gauge.on) {  // she has no engine: no heat gauge
        if (obj) reinterpret_cast<void(__cdecl*)(void*)>(kFEngSetInvisible)(obj);
        return 0;
    }
    return reinterpret_cast<int(__thiscall*)(void*, void*, float, float, float, float, int)>(g_heatBarTarget[I])(self, obj, v, max, a, b, flag);
}
}  // namespace

bool Underground2::InstallHudGauge() {
    g_hudFeaturesTarget = HookCall(kHudFeaturesCall, (void*)&Hook_HudFeatures, "HUD features", 0x00600090);
    g_rpmAngleTarget = HookCall(kRpmAngleCall, (void*)&Hook_RpmAngle, "tach needle", 0x004AA0E0);
    g_gearPrintTarget = HookCall(kGearPrintCall, (void*)&Hook_GearPrint, "tach gear", 0x00537BE0);
    g_shiftShowTarget = HookCall(kShiftShowCall, (void*)&Hook_ShiftShow, "tach shift light", 0x0050CA50);
    g_nosLeftTarget = HookCall(kNosLeftCall, (void*)&Hook_NosLeft, "NOS gauge", 0x005925B0);
    g_chooseHudTexTarget = HookCall(kChooseHudTexCall, (void*)&Hook_ChooseHudTex, "tach numbers", 0x005ED9B0);
    g_redlineTexTarget = HookCall(kRedlineTexCall, (void*)&Hook_RedlineTex, "tach red arc", kFEngSetTextureHash);
    g_nosCtorTarget = HookCall(kNosGaugeCtorCall, (void*)&Hook_NosGaugeCtor, "NOS gauge colour", kNosGaugeCtor);
    // drag HUD
    g_dragTexTarget = HookCall(kDragTexCall, (void*)&Hook_DragHudTex, "drag tach numbers", 0x005ED9B0);
    g_dragNeedleTarget = HookCall(kDragNeedleCall, (void*)&Hook_DragNeedle, "drag tach needle", 0x004AB210);
    g_dragGearTarget = HookCall(kDragGearCall, (void*)&Hook_DragGear, "drag tach gear", 0x00537BE0);
    g_dragBlinkTarget = HookCall(kDragBlinkCall, (void*)&Hook_DragBlink, "drag tach over-rev blink", 0x0051CF70);
    g_dragShiftLightTarget = HookCall(kDragShiftLightCall, (void*)&Hook_DragShiftLight, "drag shift light", 0x0050CA50);
    g_dragNeedleColorTarget[0] = HookCall(kDragNeedleColorCalls[0], (void*)&Hook_DragNeedleColor<0>, "drag needle colour", 0x0051D7F0);
    g_dragNeedleColorTarget[1] = HookCall(kDragNeedleColorCalls[1], (void*)&Hook_DragNeedleColor<1>, "drag needle colour", 0x0051D7F0);
    g_dragNeedleColorTarget[2] = HookCall(kDragNeedleColorCalls[2], (void*)&Hook_DragNeedleColor<2>, "drag needle colour", 0x0051D7F0);
    g_heatBarTarget[0] = HookCall(kHeatBarCalls[0], (void*)&Hook_HeatBar<0>, "heat gauge", 0x004C66F0);
    g_heatBarTarget[1] = HookCall(kHeatBarCalls[1], (void*)&Hook_HeatBar<1>, "heat gauge", 0x004C66F0);
    g_dragShiftMsgTarget[0] = HookCall(kDragShiftMsgCalls[0], (void*)&Hook_DragShiftMsg<0>, "drag shift message", 0x0050CA50);
    g_dragShiftMsgTarget[1] = HookCall(kDragShiftMsgCalls[1], (void*)&Hook_DragShiftMsg<1>, "drag shift message", 0x0050CA50);
    g_dragShiftMsgTarget[2] = HookCall(kDragShiftMsgCalls[2], (void*)&Hook_DragShiftMsg<2>, "drag shift message", 0x0050CA50);
    g_dragShiftMsgTarget[3] = HookCall(kDragShiftMsgCalls[3], (void*)&Hook_DragShiftMsg<3>, "drag shift message", 0x0050CA50);
    const bool dragOk = g_dragShiftMsgTarget[0] && g_dragShiftMsgTarget[1] && g_dragShiftMsgTarget[2] && g_dragShiftMsgTarget[3] &&
                        g_dragTexTarget && g_dragNeedleTarget && g_dragGearTarget && g_dragBlinkTarget &&
                        g_dragShiftLightTarget && g_dragNeedleColorTarget[0] && g_dragNeedleColorTarget[1] &&
                        g_dragNeedleColorTarget[2] && g_heatBarTarget[0] && g_heatBarTarget[1];
    printf("[Uma] drag HUD %s\n", dragOk ? "on" : "partly off (a call site differs)");
    const bool ok = g_nosCtorTarget && g_chooseHudTexTarget &&g_redlineTexTarget && g_hudFeaturesTarget && g_rpmAngleTarget && g_gearPrintTarget && g_shiftShowTarget && g_nosLeftTarget;
    printf("[Uma] HUD gauge %s\n", ok ? "on" : "partly off (a call site differs)");
    return ok;
}

void Underground2::SetHudGauge(const HudGauge& g) { g_gauge = g; }

}  // namespace game

namespace game {
// Debug overlay lines (collider view): projected on the CPU with the main view's world->clip (view block +0x80, as
// DrawToon's WVP) and drawn pre-transformed (XYZRHW, no shaders, no depth) over the frame.
bool Underground2::ViewProjection(D3DXMATRIX& vp, D3DVIEWPORT9& port) {
    IDirect3DDevice9* dev = Device();
    // her last main draw's view, else view 1 (the player camera's, world and menus: re/ug2/NOTES.md "Studio in the
    // front end"). Was -1 until an Uma was drawn: a car could not be picked in a studio opened before one (Vasya 2026-12-12)
    const int viewId = g_mainViewId >= 0 ? g_mainViewId : 1;
    if (!dev) return false;
    const uintptr_t block = *(uintptr_t*)(kEViews + uintptr_t(viewId) * kEViewStride);
    if (!block) return false;
    vp = *(const D3DXMATRIX*)(block + 0x80);  // as DrawDebugLines
    return SUCCEEDED(dev->GetViewport(&port));
}

// Projected on the CPU like the debug lines, but kept in depth (z / w, rhw 1 / w): hair in front of her eyes
// still covers them
void Underground2::DrawQuads(IDirect3DTexture9* tex, const float* corners, int quads, uint32_t color) {
    IDirect3DDevice9* dev = Device();
    if (!dev || !tex || quads <= 0 || g_mainViewId < 0) return;
    const uintptr_t block = *(uintptr_t*)(kEViews + uintptr_t(g_mainViewId) * kEViewStride);
    if (!block) return;
    const D3DXMATRIX& vp = *(const D3DXMATRIX*)(block + 0x80);
    D3DVIEWPORT9 port; dev->GetViewport(&port);
    struct V { float x, y, z, rhw; uint32_t c; float u, v; };
    static const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    std::vector<V> v;
    for (int q = 0; q < quads; ++q) {
        V t[4];
        bool ok = true;
        for (int k = 0; k < 4 && ok; ++k) {
            const float* p = corners + (q * 4 + k) * 3;
            D3DXVECTOR4 c; D3DXVec3Transform(&c, &D3DXVECTOR3(p[0], p[1], p[2]), &vp);
            if (c.w < 0.05f) { ok = false; break; }
            t[k] = {port.X + (c.x / c.w * 0.5f + 0.5f) * port.Width, port.Y + (0.5f - c.y / c.w * 0.5f) * port.Height,
                    c.z / c.w, 1.0f / c.w, color, uv[k][0], uv[k][1]};
        }
        if (!ok) continue;
        const int order[6] = {0, 1, 2, 0, 2, 3};
        for (int i : order) v.push_back(t[i]);
    }
    if (v.empty()) return;
    IDirect3DStateBlock9* sb = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &sb))) return;
    dev->SetVertexShader(nullptr); dev->SetPixelShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    dev->SetTexture(0, tex);
    dev->SetRenderState(D3DRS_ZENABLE, TRUE); dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA); dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE); dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE); dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE); dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP); dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, UINT(v.size() / 3), v.data(), sizeof(V));
    sb->Apply(); sb->Release();
}

void Underground2::DrawDebugLines(const float* xyz, const uint32_t* colors, int segments) {
    IDirect3DDevice9* dev = Device();
    if (!dev || segments <= 0 || g_mainViewId < 0) return;
    const uintptr_t block = *(uintptr_t*)(kEViews + uintptr_t(g_mainViewId) * kEViewStride);
    if (!block) return;
    const D3DXMATRIX& vp = *(const D3DXMATRIX*)(block + 0x80);
    D3DVIEWPORT9 port; dev->GetViewport(&port);
    struct V { float x, y, z, rhw; uint32_t c; };
    std::vector<V> v; v.reserve(size_t(segments) * 2);
    for (int i = 0; i < segments; ++i) {
        D3DXVECTOR4 p[2];
        bool ok = true;
        for (int k = 0; k < 2; ++k) {
            const float* q = xyz + (i * 2 + k) * 3;
            D3DXVec3Transform(&p[k], &D3DXVECTOR3(q[0], q[1], q[2]), &vp);
            if (p[k].w < 0.05f) ok = false;  // behind the camera: dropped (no clipping)
        }
        if (!ok) continue;
        for (int k = 0; k < 2; ++k)
            v.push_back({port.X + (p[k].x / p[k].w * 0.5f + 0.5f) * port.Width,
                         port.Y + (0.5f - p[k].y / p[k].w * 0.5f) * port.Height, 0.0f, 1.0f, colors[i]});
    }
    if (v.empty()) return;
    IDirect3DStateBlock9* sb = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &sb))) return;
    dev->SetVertexShader(nullptr); dev->SetPixelShader(nullptr);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    dev->SetTexture(0, nullptr);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE); dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE); dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE); dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    dev->DrawPrimitiveUP(D3DPT_LINELIST, UINT(v.size() / 2), v.data(), sizeof(V));
    sb->Apply(); sb->Release();
}
// ---- Room for studio cars (session 35, ported from Ug2Online; Vasya: past 15 added cars skins went missing, and
// added cars shared paint slots 5 / 6 so one took another's skin) ----
// 1) InitCarLoader 0x61C700 makes the loader's pools with fixed counts: texture packs 44 (push 2Ch at 0x61C709), solid
//    packs 44 (0x61C718), skin layers 528 (push 210h at 0x61C72C), LoadedRideInfo 22 (push 16h at 0x61C743) -> 127 /
//    127 / 1536 / 127. 2) The car memory pool (CarLoaderPoolSizesR 0x7FA9D4, KB) + 7000 KB a car, and its
//    CreateExpandedPool call (0x57A62C) made to fit the address space with the track streaming pool (0x79DC54; its
//    InitMemoryPool call 0x57A63A). 3) Every added car its own composite skin slot: CARS\TEXTURES.BIN copied with
//    slots up to 1 + 20 + cars (UMACACHE\TEXTURES.BIN; the game's name at 0x7A0054 is in the table 0x7FA9B0 and
//    pushed at 0x63B1A2). All of it is skipped when Ug2Online.asi is loaded (it does the same for its ghosts); then
//    the studio takes the top slots of its file.
namespace {
constexpr uintptr_t kCarPoolKB = 0x007FA9D4, kTrackPoolKB = 0x0079DC54;
constexpr uintptr_t kCallCreatePool = 0x0057A62C, kFnCreatePool = 0x00610750, kCallTrackPool = 0x0057A63A, kFnTrackPool = 0x005E4E70;
constexpr int kVanillaTrackKB[3] = {60000, 43000, 36000};
constexpr int kFirstStudioSkin = 21;   // Unlimiter's file has 1..20 (1 player, 2..4 encounters)
char g_skinFile[] = "UMACACHE\\TEXTURES.BIN";
size_t g_trackBytes = 0;
int g_room = 0;

bool CallIs(uintptr_t at, uintptr_t fn) { return *(const uint8_t*)at == 0xE8 && at + 5 + *(const int32_t*)(at + 1) == fn; }
void PatchCall(uintptr_t at, const void* to) { uint8_t c[5] = {0xE8}; PutRel32(c + 1, at + 1, uintptr_t(to)); WriteCode(at, c, 5); }

void __fastcall Hook_TrackPool(void* streamer, void*, int bytes) {
    if (g_trackBytes && g_trackBytes < size_t(bytes)) {
        printf("[Uma] memory: track streaming pool %u KB instead of %u KB (to fit)\n", unsigned(g_trackBytes >> 10), unsigned(bytes >> 10));
        bytes = int(g_trackBytes);
    }
    g_trackBytes = 0;
    reinterpret_cast<void(__thiscall*)(void*, int)>(kFnTrackPool)(streamer, bytes);
}
// the car pool and the track pool are each ONE malloc: smaller, 16 MB at a time, until both fit (Ug2Online, a friend's crash)
void __fastcall Hook_CreatePool(void* loader, void*, int bytes) {
    const int* car = (const int*)kCarPoolKB; const int* track = (const int*)kTrackPoolKB;
    int idx = 0;
    for (int i = 0; i < 3; ++i) if (car[i] << 10 == bytes) { idx = i; break; }
    size_t trackAsked = size_t(track[idx]) << 10, trackBytes = trackAsked, want = size_t(bytes), minBytes = 22000u << 10;
    size_t minTrack = std::min(size_t(kVanillaTrackKB[idx]) << 10, trackAsked);
    constexpr size_t kStep = 16u << 20, kMargin = 48u << 20;
    for (;;) {
        void* a = malloc(want);
        void* b = a ? malloc(trackBytes + kMargin) : nullptr;
        free(b); free(a);
        if (a && b) break;
        if (want > minBytes) want = want > minBytes + kStep ? want - kStep : minBytes;
        else if (trackBytes > minTrack) trackBytes = trackBytes > minTrack + kStep ? trackBytes - kStep : minTrack;
        else break;
    }
    g_trackBytes = trackBytes < trackAsked ? trackBytes : 0;
    printf("[Uma] memory: car pool %u KB (asked %u KB), track pool %u KB (asked %u KB)\n", unsigned(want >> 10), unsigned(bytes >> 10),
           unsigned(trackBytes >> 10), unsigned(trackAsked >> 10));
    reinterpret_cast<void(__thiscall*)(void*, int)>(kFnCreatePool)(loader, int(want));
}

std::string GameDir() {
    char d[MAX_PATH]; GetModuleFileNameA(nullptr, d, MAX_PATH);
    if (char* s = strrchr(d, '\\')) s[1] = 0;
    return d;
}
uint32_t StrHash(const char* s) { uint32_t h = 0xFFFFFFFFu; while (*s) h = h * 33 + uint8_t(*s++); return h; }
// which DUMMY_SKIN / WHEEL / SPINNER n (1..64) the file has: all three name hashes found (Ug2Online's PickSkinSlots)
std::vector<int> SkinSlotsIn(const std::string& path) {
    std::vector<int> out;
    std::vector<uint8_t> d;
    if (FILE* f = _fsopen(path.c_str(), "rb", _SH_DENYNO)) {
        _fseeki64(f, 0, SEEK_END); const long long n = _ftelli64(f); _fseeki64(f, 0, SEEK_SET);
        if (n > 0 && n < (256ll << 20)) { d.resize(size_t(n)); d.resize(fread(d.data(), 1, d.size(), f)); }
        fclose(f);
    }
    const char* kinds[3] = {"DUMMY_SKIN%d", "DUMMY_WHEEL%d", "DUMMY_SPINNER%d"};
    std::vector<std::pair<uint32_t, int>> want;
    for (int i = 1; i <= 64; ++i)
        for (int k = 0; k < 3; ++k) { char nm[32]; snprintf(nm, sizeof nm, kinds[k], i); want.push_back({StrHash(nm), i * 4 + k}); }
    std::sort(want.begin(), want.end());
    uint8_t found[65] = {};
    for (size_t p = 0; p + 4 <= d.size(); ++p) {
        uint32_t v; memcpy(&v, d.data() + p, 4);
        for (auto it = std::lower_bound(want.begin(), want.end(), std::make_pair(v, 0)); it != want.end() && it->first == v; ++it)
            found[it->second / 4] |= 1 << (it->second % 4);
    }
    for (int i = 1; i <= 64; ++i) if (found[i] == 7) out.push_back(i);
    return out;
}
}  // namespace

int Underground2::SetStudioCarRoom(int cars) {
    if (cars <= 0) return g_room = 0;
    const bool online = GetModuleHandleA("Ug2Online.asi") != nullptr;
    const std::string dir = GameDir();
    std::string file = dir + "CARS\\TEXTURES.BIN";
    if (!online) {
        // 1) loader pool counts
        auto patch8 = [](uintptr_t at, uint8_t was, uint8_t now) {
            const uint8_t* b = (const uint8_t*)at;
            if (b[0] != 0x6A || (b[1] != was && b[1] != now)) return false;
            const uint8_t c[2] = {0x6A, now}; WriteCode(at, c, 2); return true;
        };
        bool skin = false;
        if (*(const uint8_t*)0x0061C72C == 0x68 && *(const uint32_t*)0x0061C72D <= 1536) { uint8_t c[5] = {0x68}; *(uint32_t*)(c + 1) = 1536; WriteCode(0x0061C72C, c, 5); skin = true; }
        const bool tex = patch8(0x0061C709, 44, 127), sol = patch8(0x0061C718, 44, 127), ride = patch8(0x0061C743, 22, 127);
        printf("[Uma] car loader pools: ride infos %s, texture packs %s, solid packs %s, skin layers %s\n",
               ride ? "127" : "NOT patched", tex ? "127" : "NOT patched", sol ? "127" : "NOT patched", skin ? "1536" : "NOT patched");
        // 2) the car memory pool
        int* kb = (int*)kCarPoolKB;
        const int want = std::min(22000 + 7000 * cars, 300000);
        if (kb[0] < want) WriteCode(uintptr_t(&kb[0]), (const uint8_t*)&want, 4);
        if (CallIs(kCallCreatePool, kFnCreatePool)) {
            PatchCall(kCallCreatePool, (const void*)&Hook_CreatePool);
            if (CallIs(kCallTrackPool, kFnTrackPool)) PatchCall(kCallTrackPool, (const void*)&Hook_TrackPool);
        } else printf("[Uma] memory: car pool call not wrapped (bytes differ)\n");
        printf("[Uma] car memory pool: %d KB\n", kb[0]);
        // 3) skin slots: the copy (rebuilt when the original's size / time or the slot count change)
        const int upTo = kFirstStudioSkin - 1 + cars;
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        if (GetFileAttributesExA(file.c_str(), GetFileExInfoStandard, &fa)) {
            const std::string dst = dir + g_skinFile, stampPath = dst + ".src";
            char stamp[96];
            snprintf(stamp, sizeof stamp, "v1 %lu %lu %lu %d", fa.nFileSizeLow, fa.ftLastWriteTime.dwLowDateTime, fa.ftLastWriteTime.dwHighDateTime, upTo);
            char was[96] = "";
            if (FILE* f = _fsopen(stampPath.c_str(), "rb", _SH_DENYNO)) { was[fread(was, 1, sizeof was - 1, f)] = 0; fclose(f); }
            const size_t sl = strlen(stamp);
            bool copy = false;
            if (!strncmp(was, stamp, sl) && was[sl] == ' ') copy = was[sl + 1] == '1' && GetFileAttributesA(dst.c_str()) != INVALID_FILE_ATTRIBUTES;
            else {
                CreateDirectoryA((dir + "UMACACHE").c_str(), nullptr);
                FILE* lf = _fsopen((dir + "UMACACHE\\skinslots.log").c_str(), "w", _SH_DENYNO);
                const DWORD t0 = GetTickCount();
                int added = 0;
                const bool ok = AddSkinSlots(file.c_str(), dst.c_str(), upTo, &added, lf);
                if (lf) fclose(lf);
                printf("[Uma] skin slots: %s, %d texture(s) added up to slot %d (%lu ms)\n", ok ? "built" : "FAILED (UMACACHE\\skinslots.log)", added, upTo, GetTickCount() - t0);
                copy = ok && added > 0;
                if (ok) if (FILE* f = _fsopen(stampPath.c_str(), "wb", _SH_DENYNO)) { fprintf(f, "%s %d", stamp, copy ? 1 : 0); fclose(f); }
            }
            if (copy) {
                uint8_t push[5]; memcpy(push, (const void*)0x0063B1A2, 5);
                if (*(const uintptr_t*)0x007FA9B0 == 0x007A0054 && push[0] == 0x68 && *(const uint32_t*)(push + 1) == 0x007A0054) {
                    const uintptr_t now = uintptr_t(g_skinFile);
                    memcpy(push + 1, &now, 4);
                    WriteCode(0x007FA9B0, (const uint8_t*)&now, 4);
                    WriteCode(0x0063B1A2, push, 5);
                    file = dst;
                    printf("[Uma] skin slots: the game reads %s\n", g_skinFile);
                } else printf("[Uma] skin slots: the game's references to CARS\\TEXTURES.BIN differ - copy NOT used\n");
            }
        }
    } else {  // Ug2Online's copy (it raised the pools for its ghosts)
        const char* name = *(const char* const*)0x007FA9B0;
        if (name && !IsBadStringPtrA(name, MAX_PATH)) file = dir + name;
    }
    // the studio's slots: 21.. (ours), or with Ug2Online the top of its file down (its ghosts start at 15 going up)
    const std::vector<int> have = SkinSlotsIn(file);
    g_studioSkins.clear();
    if (!online) { for (int s : have) if (s >= kFirstStudioSkin && int(g_studioSkins.size()) < cars) g_studioSkins.push_back(s); }
    else for (auto it = have.rbegin(); it != have.rend() && int(g_studioSkins.size()) < cars; ++it) if (*it > 4) g_studioSkins.push_back(*it);
    if (g_studioSkins.empty()) for (int s : have) if (s >= 5 && s <= 6) g_studioSkins.push_back(s);  // vanilla file, copy failed: the old 5 / 6
    g_room = int(g_studioSkins.size());
    printf("[Uma] studio cars: room for %d (%s, skin slots of %s)%s\n", g_room, online ? "Ug2Online's pools" : "pools raised", file.c_str(),
           g_room < cars ? " - fewer skin slots than asked" : "");
    return g_room;
}
// in the world a studio car needs a free traffic car (session 35: past them it only waited): added + free ones, at most
// the room; in the menus (our own menu cars) the room
int FreeTrafficCount() {
    __try {
        const uintptr_t w = *(uintptr_t*)kWorldPtr;
        if (!w) return -1;
        const int n = *(int*)(w + 0x10);
        const uintptr_t* cars = (const uintptr_t*)(w + 0x1C);
        const uintptr_t me = PlayerCar();
        int free = 0;
        for (int i = 0; i < n; ++i) {
            const uintptr_t car = cars[i];
            if (!car || car == me || IsBorrowed(car)) continue;
            const uintptr_t di = *(uintptr_t*)(car + kCarDriverInfo);
            if (di && *(int*)(di + 4) == 3) ++free;
        }
        return free;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
int Underground2::StudioCarRoom() {
    if (*(int*)kGameFlowManager != kFlowRacing) return g_room;
    const int free = FreeTrafficCount();
    if (free < 0) return g_room;
    int waiting = 0;  // added cars without a traffic car yet take free ones first
    for (auto& s : g_spawned) waiting += !s->car && !s->failed;
    return std::min(g_room, int(g_spawned.size()) + std::max(0, free - waiting));
}


}  // namespace game
