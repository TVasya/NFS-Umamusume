#include "SelectionOutline.h"
#include <cstdio>

namespace render {
namespace {
IDirect3DSurface9* g_ds = nullptr;
UINT g_w = 0, g_h = 0; D3DMULTISAMPLE_TYPE g_ms = D3DMULTISAMPLE_NONE; DWORD g_mq = 0;
IDirect3DVertexDeclaration9* g_decl = nullptr;
IDirect3DDevice9* g_dev = nullptr;
bool g_failed = false;

bool EnsureDS(IDirect3DDevice9* d, const D3DSURFACE_DESC& rt) {
    if (g_ds && g_w == rt.Width && g_h == rt.Height && g_ms == rt.MultiSampleType && g_mq == rt.MultiSampleQuality) return true;
    if (g_ds) { g_ds->Release(); g_ds = nullptr; }
    if (FAILED(d->CreateDepthStencilSurface(rt.Width, rt.Height, D3DFMT_D24S8, rt.MultiSampleType, rt.MultiSampleQuality, TRUE, &g_ds, nullptr))) {
        g_ds = nullptr;
        printf("[Uma] selection outline: no depth-stencil %ux%u (ms %d)\n", rt.Width, rt.Height, int(rt.MultiSampleType));
        return false;
    }
    g_w = rt.Width; g_h = rt.Height; g_ms = rt.MultiSampleType; g_mq = rt.MultiSampleQuality;
    return true;
}

const D3DXMATRIX* g_worlds = nullptr;  // per batch (else one world for all, set by the caller)
void DrawAll(IDirect3DDevice9* d, const game::DrawBatch* b, int n) {
    for (int i = 0; i < n; ++i) {
        if (!b[i].vb || !b[i].ib || !b[i].triCount) continue;
        if (g_worlds) d->SetTransform(D3DTS_WORLD, &g_worlds[i]);
        d->SetStreamSource(0, b[i].vb, 0, b[i].stride);
        d->SetIndices(b[i].ib);
        d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, b[i].vertexCount, b[i].indexStart, b[i].triCount);
    }
}
}  // namespace

void ReleaseSelectionOutline() {
    if (g_ds) { g_ds->Release(); g_ds = nullptr; }
    g_w = g_h = 0;
}

void DrawSelectionOutline(IDirect3DDevice9* d, const game::DrawBatch* batches, int count, const D3DXMATRIX* worlds,
                          const float vp[16], D3DCOLOR colour, float px) {
    if (!worlds || count <= 0) return;
    g_worlds = worlds;
    DrawSelectionOutline(d, batches, count, worlds[0], vp, colour, px);
    g_worlds = nullptr;
}
void DrawSelectionOutline(IDirect3DDevice9* d, const game::DrawBatch* batches, int count, const D3DXMATRIX& world,
                          const float vp[16], D3DCOLOR colour, float px) {
    if (!d || !batches || count <= 0 || g_failed) return;
    if (d != g_dev) { if (g_decl) g_decl->Release(); g_decl = nullptr; ReleaseSelectionOutline(); g_dev = d; }
    IDirect3DSurface9* rt = nullptr;
    if (FAILED(d->GetRenderTarget(0, &rt)) || !rt) return;
    D3DSURFACE_DESC rd; rt->GetDesc(&rd); rt->Release();
    if (!EnsureDS(d, rd)) { g_failed = true; return; }
    if (!g_decl) {
        D3DVERTEXELEMENT9 e[] = {{0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0}, D3DDECL_END()};
        if (FAILED(d->CreateVertexDeclaration(e, &g_decl))) { g_failed = true; return; }
    }
    IDirect3DStateBlock9* sb = nullptr;
    if (FAILED(d->CreateStateBlock(D3DSBT_ALL, &sb)) || !sb) return;
    IDirect3DSurface9* oldDS = nullptr; d->GetDepthStencilSurface(&oldDS);
    D3DMATRIX oldW, oldV, oldP;
    d->GetTransform(D3DTS_WORLD, &oldW); d->GetTransform(D3DTS_VIEW, &oldV); d->GetTransform(D3DTS_PROJECTION, &oldP);
    D3DVIEWPORT9 oldVp; d->GetViewport(&oldVp);
    D3DVIEWPORT9 port = {0, 0, rd.Width, rd.Height, 0.0f, 1.0f};

    d->SetDepthStencilSurface(g_ds);
    d->SetViewport(&port);
    d->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
    d->SetVertexShader(nullptr); d->SetPixelShader(nullptr);
    for (int s = 0; s < 8; ++s) d->SetTexture(s, nullptr);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1); d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1); d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE); d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    const DWORD rs[][2] = {{D3DRS_LIGHTING, FALSE}, {D3DRS_FOGENABLE, FALSE}, {D3DRS_CULLMODE, D3DCULL_NONE},
        {D3DRS_ALPHATESTENABLE, FALSE}, {D3DRS_ALPHABLENDENABLE, FALSE}, {D3DRS_SRGBWRITEENABLE, FALSE}, {D3DRS_CLIPPING, TRUE},
        {D3DRS_CLIPPLANEENABLE, 0}, {D3DRS_SCISSORTESTENABLE, FALSE}, {D3DRS_VERTEXBLEND, D3DVBF_DISABLE},
        {D3DRS_INDEXEDVERTEXBLENDENABLE, FALSE}, {D3DRS_FILLMODE, D3DFILL_SOLID}, {D3DRS_DEPTHBIAS, 0},
        {D3DRS_SLOPESCALEDEPTHBIAS, 0}, {D3DRS_SPECULARENABLE, FALSE}, {D3DRS_TWOSIDEDSTENCILMODE, FALSE},
        {D3DRS_STENCILMASK, 0xFF}, {D3DRS_STENCILWRITEMASK, 0xFF}, {D3DRS_ZENABLE, FALSE}, {D3DRS_ZWRITEENABLE, FALSE},
        {D3DRS_TEXTUREFACTOR, colour}};
    for (const auto& r : rs) d->SetRenderState(D3DRENDERSTATETYPE(r[0]), r[1]);
    d->SetVertexDeclaration(g_decl);
    D3DXMATRIX ident; D3DXMatrixIdentity(&ident);
    d->SetTransform(D3DTS_WORLD, &world);
    d->SetTransform(D3DTS_VIEW, &ident);
    D3DXMATRIX vpm(vp);
    d->SetTransform(D3DTS_PROJECTION, &vpm);

    // her silhouette into the stencil, no colour
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    d->SetRenderState(D3DRS_STENCILENABLE, TRUE);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS); d->SetRenderState(D3DRS_STENCILREF, 1);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE); d->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
    d->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_REPLACE);
    DrawAll(d, batches, count);
    // 8 shifted copies where the stencil is empty: clip.xy += k * clip.w = a constant shift in pixels
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL);
    d->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP); d->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
    const float kx = 2.0f * px / float(rd.Width), ky = 2.0f * px / float(rd.Height);
    static const int dirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
    for (const auto& dv : dirs) {
        D3DXMATRIX sh; D3DXMatrixIdentity(&sh);
        sh._41 = dv[0] * kx * (dv[1] ? 0.7071f : 1.0f);
        sh._42 = dv[1] * ky * (dv[0] ? 0.7071f : 1.0f);
        const D3DXMATRIX pj = vpm * sh;
        d->SetTransform(D3DTS_PROJECTION, &pj);
        DrawAll(d, batches, count);
    }

    d->SetDepthStencilSurface(oldDS);
    if (oldDS) oldDS->Release();
    d->SetViewport(&oldVp);
    d->SetTransform(D3DTS_WORLD, &oldW); d->SetTransform(D3DTS_VIEW, &oldV); d->SetTransform(D3DTS_PROJECTION, &oldP);
    sb->Apply(); sb->Release();
}

}  // namespace render
