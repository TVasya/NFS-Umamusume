#include "ToonShader.h"
#include "ToonShaderCode.h"  // bytecode, made by build.ps1 from ToonShaderSource.h
#include <algorithm>
#include <cstdio>

namespace render {
namespace {
const StudioLighting* g_studioLighting = nullptr;

IDirect3DTexture9* Solid(IDirect3DDevice9* dev, D3DCOLOR c) {
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr))) return nullptr;
    D3DLOCKED_RECT r;
    if (SUCCEEDED(t->LockRect(0, &r, nullptr, 0))) { *(D3DCOLOR*)r.pBits = c; t->UnlockRect(0); }
    return t;
}

}  // namespace

bool ToonShader::Init(IDirect3DDevice9* dev) {
    if (Ready()) return true;
    if (FAILED(dev->CreateVertexShader(kToonVS, &vs_)) || FAILED(dev->CreatePixelShader(kToonPS, &ps_)) ||
        FAILED(dev->CreatePixelShader(kToonOutlinePS, &outlinePs_))) {
        printf("[Uma] toon shader: the device refused it\n");
        return false;
    }
    D3DVERTEXELEMENT9 el[] = {{0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
                              {0, 12, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_NORMAL, 0},
                              {0, 28, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0},
                              {0, 56, D3DDECLTYPE_FLOAT1, 0, D3DDECLUSAGE_TEXCOORD, 1},
                              D3DDECL_END()};
    dev->CreateVertexDeclaration(el, &decl_);
    defBase_ = Solid(dev, D3DCOLOR_ARGB(255, 128, 0, 255));  // r 0.5 neutral shadow bias, g 0 no spec, b 1 opaque
    defCtrl_ = Solid(dev, D3DCOLOR_ARGB(255, 0, 0, 0));      // no rim
    printf("[Uma] toon shader ready\n");
    return true;
}

void SetStudioLighting(const StudioLighting* l) { g_studioLighting = l; }

void ToonShader::Draw(IDirect3DDevice9* dev, const game::DrawBatch* batches, int count, const D3DXMATRIX& toWorld,
                      const D3DXMATRIX& viewProj, const D3DXVECTOR3& camPos, const D3DXVECTOR3& up, const ToonLight& light,
                      float outlineWidth, DWORD outlineCull, const ToonFog& fog) {
    if (!Ready()) return;
    IDirect3DVertexShader9* sVS = nullptr; IDirect3DPixelShader9* sPS = nullptr; IDirect3DVertexDeclaration9* sDecl = nullptr;
    dev->GetVertexShader(&sVS); dev->GetPixelShader(&sPS); dev->GetVertexDeclaration(&sDecl);
    DWORD sZE, sZF, sZW, sCull, sAB, sSrc, sDst, sFog, sSrgb, sCw, sBop, sSab, sAt;
    dev->GetRenderState(D3DRS_ZENABLE, &sZE); dev->GetRenderState(D3DRS_ZFUNC, &sZF);
    dev->GetRenderState(D3DRS_ZWRITEENABLE, &sZW); dev->GetRenderState(D3DRS_CULLMODE, &sCull);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &sAB); dev->GetRenderState(D3DRS_SRCBLEND, &sSrc);
    dev->GetRenderState(D3DRS_DESTBLEND, &sDst); dev->GetRenderState(D3DRS_FOGENABLE, &sFog);
    dev->GetRenderState(D3DRS_SRGBWRITEENABLE, &sSrgb);
    dev->GetRenderState(D3DRS_COLORWRITEENABLE, &sCw); dev->GetRenderState(D3DRS_BLENDOP, &sBop);
    dev->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &sSab); dev->GetRenderState(D3DRS_ALPHATESTENABLE, &sAt);
    // Everything else we touch goes back too: D3DX effects re-upload a constant only when its value changed, so the
    // game's next draw with WORLD (front-end BACKDROP, drawn after us) read our registers (Vasya 2026-11-09).
    float sVsc[10][4], sPsc[21][4];
    dev->GetVertexShaderConstantF(0, &sVsc[0][0], 10);
    dev->GetPixelShaderConstantF(0, &sPsc[0][0], 21);
    static const D3DSAMPLERSTATETYPE kSamp[5] = {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER,
                                                 D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV};
    DWORD sSamp[4][5];
    IDirect3DBaseTexture9* sTex[4] = {};
    for (int s = 0; s < 4; ++s) {
        for (int k = 0; k < 5; ++k) dev->GetSamplerState(s, kSamp[k], &sSamp[s][k]);
        dev->GetTexture(s, &sTex[s]);
    }

    D3DXMATRIX vpT, worldT;
    D3DXMatrixTranspose(&vpT, &viewProj); D3DXMatrixTranspose(&worldT, &toWorld);
    dev->SetVertexShader(vs_); dev->SetPixelShader(ps_); dev->SetVertexDeclaration(decl_);
    dev->SetVertexShaderConstantF(0, vpT, 4);
    dev->SetVertexShaderConstantF(4, worldT, 4);
    const float noOutline[4] = {0, 0, 0, 0}, camv[4] = {camPos.x, camPos.y, camPos.z, 1};
    dev->SetVertexShaderConstantF(8, noOutline, 1);
    dev->SetVertexShaderConstantF(9, camv, 1);
    dev->SetPixelShaderConstantF(0, (const float*)light.sh, 10);
    const float cam[4] = {camPos.x, camPos.y, camPos.z, 1};
    dev->SetPixelShaderConstantF(10, cam, 1);
    const float upv[4] = {up.x, up.y, up.z, 0};
    dev->SetPixelShaderConstantF(12, upv, 1);
    {   // studio lights (c16..c20)
        const StudioLighting* sl = g_studioLighting;
        const float kd[4] = {sl ? sl->keyDir[0] : 0, sl ? sl->keyDir[1] : 0, sl ? sl->keyDir[2] : 1, sl && sl->key ? 1.0f : 0.0f};
        const float kc[4] = {sl ? sl->keyColor[0] : 1, sl ? sl->keyColor[1] : 1, sl ? sl->keyColor[2] : 1, 1};
        const float rd[4] = {sl ? sl->rimDir[0] : 0, sl ? sl->rimDir[1] : 0, sl ? sl->rimDir[2] : 1, sl && sl->rim ? 1.0f : 0.0f};
        const float rc[4] = {sl ? sl->rimColor[0] : 0, sl ? sl->rimColor[1] : 0, sl ? sl->rimColor[2] : 0, 1};
        const float am[4] = {sl ? sl->ambient : 1, 0, 0, 0};
        dev->SetPixelShaderConstantF(16, kd, 1); dev->SetPixelShaderConstantF(17, kc, 1);
        dev->SetPixelShaderConstantF(18, rd, 1); dev->SetPixelShaderConstantF(19, rc, 1);
        dev->SetPixelShaderConstantF(20, am, 1);
    }
    const float fogc[4] = {fog.color.x, fog.color.y, fog.color.z, fog.on ? 1.f : 0.f};
    dev->SetPixelShaderConstantF(13, fogc, 1);
    dev->SetPixelShaderConstantF(14, (const float*)&fog.value, 1);
    dev->SetRenderState(D3DRS_ZENABLE, TRUE); dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    // back faces culled like Uma's own shaders (Cull Back): cloth has an inner and an outer layer at the same place,
    // drawn both ways they z-fought at the skirt hem (Vasya 2026-11-10). Back = the opposite of the hull's front cull.
    dev->SetRenderState(D3DRS_CULLMODE, outlineCull == D3DCULL_CCW ? D3DCULL_CW : D3DCULL_CCW);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    // left by other modules: with Ug2Online on, red was masked off and she drew green / cyan (Vasya 2026-11-16)
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF); dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE); dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    for (int s = 0; s < 4; ++s) {
        dev->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR); dev->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP); dev->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    }
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < count; ++i) {
            const game::DrawBatch& b = batches[i];
            if ((b.blendOver || b.alpha) != (pass == 1)) continue;
            dev->SetRenderState(D3DRS_ALPHABLENDENABLE, b.blendOver || b.alpha);
            dev->SetRenderState(D3DRS_ZWRITEENABLE, !b.blendOver && !b.alpha);
            if (b.blendOver) { dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR); dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO); }
            if (b.alpha) { dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA); dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA); }
            // see-through lenses flat too: toon banding + specular on the small curved disc drew a ring inside the frame
            // (Vasya s19; the lens texture itself is a plain disc)
            const bool flat = b.flat || b.blendOver || b.alpha || !b.texShad;
            const bool eyeHi = b.flat && b.texShad;  // eye with highlight textures (shad/ctrl slots)
            const float flags[4] = {flat ? 1.f : 0.f, b.blendOver ? 1.f : 0.f, b.face ? 1.f : 0.f, eyeHi ? 1.f : 0.f};
            dev->SetPixelShaderConstantF(11, flags, 1);
            const float spec[4] = {b.spec[0], b.spec[1], b.spec[2], 1 + 10 * b.spec[3]};
            dev->SetPixelShaderConstantF(15, spec, 1);
            dev->SetTexture(0, b.texture);
            dev->SetTexture(1, b.texShad ? b.texShad : b.texture);
            dev->SetTexture(2, b.texBase ? b.texBase : defBase_);
            dev->SetTexture(3, b.texCtrl ? b.texCtrl : defCtrl_);
            dev->SetStreamSource(0, b.vb, 0, b.stride);
            dev->SetIndices(b.ib);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, b.vertexCount, b.indexStart, b.triCount);
        }
    }
    // outline: inflated back faces in the outline colour (skip eyes and multiplied overlays)
    if (outlineWidth > 0) {
        const float w[4] = {outlineWidth, 0.01f, 0, 0};  // y: 1 cm back per metre of distance
        dev->SetVertexShaderConstantF(8, w, 1);
        dev->SetPixelShader(outlinePs_);
        D3DXVECTOR4 lc = light.sh[0];  // ambient brightness of the game light, with the same floor as the body
        float lr = 0.35f + 0.8f * lc.x, lg = 0.35f + 0.8f * lc.y, lb = 0.35f + 0.8f * lc.z;
        const float top = std::max(1.f, std::max(lr, std::max(lg, lb)));  // hue kept, as in the body
        const float lightc[4] = {lr / top, lg / top, lb / top, 1};
        const float col[4] = {0.125f, 0.047f, 0.0f, 1};  // Uma/Base _OutlineColor
        dev->SetPixelShaderConstantF(0, lightc, 1);
        dev->SetPixelShaderConstantF(1, col, 1);
        dev->SetRenderState(D3DRS_CULLMODE, outlineCull);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        for (int i = 0; i < count; ++i) {
            const game::DrawBatch& b = batches[i];
            if (b.blendOver || b.flat || b.alpha) continue;  // a see-through lens with a hull = a black disc (s19)
            dev->SetTexture(0, b.texture);
            dev->SetStreamSource(0, b.vb, 0, b.stride);
            dev->SetIndices(b.ib);
            dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, b.vertexCount, b.indexStart, b.triCount);
        }
    }
    for (int s = 0; s < 4; ++s) {
        for (int k = 0; k < 5; ++k) dev->SetSamplerState(s, kSamp[k], sSamp[s][k]);
        dev->SetTexture(s, sTex[s]);
        if (sTex[s]) sTex[s]->Release();
    }
    dev->SetVertexShaderConstantF(0, &sVsc[0][0], 10);
    dev->SetPixelShaderConstantF(0, &sPsc[0][0], 21);
    dev->SetVertexShader(sVS); dev->SetPixelShader(sPS); dev->SetVertexDeclaration(sDecl);
    if (sVS) sVS->Release(); if (sPS) sPS->Release(); if (sDecl) sDecl->Release();
    dev->SetRenderState(D3DRS_ZENABLE, sZE); dev->SetRenderState(D3DRS_ZFUNC, sZF);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, sZW); dev->SetRenderState(D3DRS_CULLMODE, sCull);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, sAB); dev->SetRenderState(D3DRS_SRCBLEND, sSrc);
    dev->SetRenderState(D3DRS_DESTBLEND, sDst); dev->SetRenderState(D3DRS_FOGENABLE, sFog);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, sSrgb);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, sCw); dev->SetRenderState(D3DRS_BLENDOP, sBop);
    dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, sSab); dev->SetRenderState(D3DRS_ALPHATESTENABLE, sAt);
}

}  // namespace render
