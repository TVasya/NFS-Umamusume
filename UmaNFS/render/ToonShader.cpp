#include "ToonShader.h"
#include <algorithm>
#include <cstdio>

namespace render {
namespace {
const StudioLighting* g_studioLighting = nullptr;

// c0-c3 VP, c4-c7 World, c8.x outline width (0 = main pass, metres at 1 m distance), c9 camPos
const char* kVS = R"(
float4x4 VP : register(c0);
float4x4 World : register(c4);
float4 Outline : register(c8);
float4 Cam : register(c9);
struct VSIn { float4 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; float mask : TEXCOORD1; };
struct VSOut { float4 pos : POSITION; float2 uv : TEXCOORD0; float3 nrm : TEXCOORD1; float3 wpos : TEXCOORD2;
               float depth : TEXCOORD3; };
VSOut main(VSIn i) {
    VSOut o;
    o.wpos = mul(i.pos, World).xyz;
    o.nrm = normalize(mul(i.nrm, (float3x3)World));
    // inverted hull: push out along the normal by Uma's per-vertex mask (vertex colour r, NarsShader), a little
    // wider with distance so it doesn't vanish far away
    float dist = clamp(distance(o.wpos, Cam.xyz), 1.0, 4.0);
    o.wpos += o.nrm * Outline.x * i.mask * dist;
    // and pushed away from the camera (Outline.y metres per metre of distance, Uma's outline Z offset idea): the hull
    // of thin cloth otherwise pokes through its front at the skirt hem (Vasya 2026-11-10); 0 in the main pass
    o.wpos += normalize(o.wpos - Cam.xyz) * Outline.y * dist;
    o.pos = mul(float4(o.wpos, 1), VP);
    o.depth = o.pos.w;  // view depth for fog
    o.uv = i.uv;
    return o;
}
)";

// c0-c9 SH (game light), c10 camPos, c11 flags (x flat, y multiply overlay, z face), c12 world up,
// c13 fog colour (a = on), c14 fog value, c15 specular colour (rgb) and exponent (a)
const char* kPS = R"(
float4 SH[10] : register(c0);
float4 CamPos : register(c10);
float4 Flags : register(c11);
float4 Up : register(c12);
float4 FogColor : register(c13);
float4 FogValue : register(c14);
float4 Spec : register(c15);
float4 KeyDir : register(c16);    // studio key light: toward it (w = on)
float4 KeyColor : register(c17);
float4 RimDir : register(c18);    // studio rim light: toward it (w = on)
float4 RimColor : register(c19);
float4 Amb : register(c20);       // x: the game light's share (studio)
float3 fog(float3 c, float depth) {
    float f = min(max((FogValue.x - depth) * FogValue.y, FogValue.z), 1);
    return FogColor.a > 0.5 ? lerp(FogColor.rgb, c, f) : c;
}
sampler Diff : register(s0); sampler Shad : register(s1); sampler Base : register(s2); sampler Ctrl : register(s3);
float lum(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float3 shEval(float3 n) { return SH[0].rgb + n.x * SH[7].rgb + n.y * SH[8].rgb + n.z * SH[9].rgb; }
float4 shade(float2 uv, float3 nrm, float3 wpos);
float4 main(float2 uv : TEXCOORD0, float3 nrm : TEXCOORD1, float3 wpos : TEXCOORD2, float depth : TEXCOORD3) : COLOR {
    float4 c = shade(uv, nrm, wpos);
    if (Flags.y > 0.5) return c;  // multiplied overlay: fogging it would tint the face
    return float4(fog(c.rgb, depth), c.a);
}
float4 shade(float2 uv, float3 nrm, float3 wpos) {
    float4 diff = tex2D(Diff, uv);
    float3 n = normalize(nrm);
    // dominant light direction from the linear terms; colour of the lit and the shadow side from the SH
    float3 shDir = float3(lum(SH[7].rgb), lum(SH[8].rgb), lum(SH[9].rgb));
    shDir = dot(shDir, shDir) > 1e-6 ? normalize(shDir) : float3(0, 0, 0);
    // Uma lights characters like a studio: keep a floor so the toon contrast survives UG2's night, the game light
    // tints and modulates on top
    // clamped keeping the hue: per-channel saturate turned a strongly tinted light white (Vasya 2026-11-13)
    float3 lightColor = max(0.35 + 0.8 * Amb.x * shEval(shDir), 0);
    lightColor /= max(1, max(lightColor.r, max(lightColor.g, lightColor.b)));
    if (KeyDir.w > 0.5) lightColor *= KeyColor.rgb;  // the studio key's colour and strength
    if (Flags.y > 0.5) return diff;  // multiplied overlay (blush): raw, white = no change
    if (Flags.w > 0.5) {  // eye (UmaViewer Uma/Eye): step 0.35
        // vertex uv here = (u * 0.25, 1 - v) after the atlas scale and the D3D flip. Mesh eye uv: u spans the whole
        // width, v = one eye per half (chara.json, M_Face sub 1), so a highlight texture covers (u, 2v): undo the
        // 0.25 atlas scale only (x16 tiled the highlight 4 times across the eye, Vasya 2026-11-09).
        float2 hiUv = float2(uv.x * 4, 2 * uv.y - 1);
        // Spec.xy on eyes = the big / small highlight on (face info values: PupilA turns both off)
        float3 hi = step(0.35, tex2D(Shad, hiUv).rgb) * Spec.x + step(0.35, tex2D(Ctrl, hiUv).rgb) * Spec.y;
        return float4((diff.rgb + hi) * lightColor, diff.a);
    }
    if (Flags.x > 0.5) return float4(diff.rgb * lightColor, diff.a);
    // steady key light: above, in front, a bit to the side of the camera (Uma's character lighting)
    float3 v0 = normalize(CamPos.xyz - wpos);
    float3 side = normalize(cross(Up.xyz, v0) + 1e-5);
    float3 ldir = normalize(0.35 * v0 + 0.8 * Up.xyz + 0.8 * side);  // upper side-front, as in the game's menus
    if (KeyDir.w > 0.5) ldir = normalize(KeyDir.xyz);  // the studio's key light
    float4 shad = tex2D(Shad, uv);
    float4 base = tex2D(Base, uv);
    float4 ctrl = tex2D(Ctrl, uv);
    bool face = Flags.z > 0.5;
    // base.b is a cutout mask only for Uma/Base; on the face it is black over the eye-white/eyelash/mouth atlas
    // corners, and UmaViewer's Uma/Face does not clip (clipping it showed the iris quad's black border instead)
    if (!face) clip(base.b - 0.5);
    float facing = dot(n, v0);
    float halfLambert = 0.5 * dot(n, ldir) + 0.5;
    // UmaViewer Uma/Face: softer, later step, no specular
    // Uma materials: _ToonStep 0.4, _ToonFeather 0.1 (mtl dumps); base.r scales the lit side per texel (0.5 = neutral).
    // UmaViewer's step (threshold 0.2) only shadows surfaces facing away from the light: far too little shadow.
    float t = base.r * 2 * halfLambert;
    float shadowLerp = face ? smoothstep(0.25, 0.35, t) : smoothstep(0.45, 0.55, t);
    float4 c = lerp(shad, diff, shadowLerp) * float4(lightColor, 1);
    // Uma's ToonHair / Toon (session 15, from the game's own pixel shader): added on top, light colour x
    // _SpecularColor x mask.g x min(pow(N.V, 1 + 10 * _SpecularPower), 1). The old x2 doubled every masked texel
    // facing the camera: light hair turned white (Vasya: too bright on every Uma).
    float3 spec = face ? 0 : lightColor * Spec.rgb * base.g * min(pow(max(facing, 0), Spec.a), 1);
    float rim = (1 - saturate(facing * 8)) * ctrl.b;
    c.rgb += spec;
    c.rgb = lerp(c.rgb, c.rgb * 1.6, rim * 0.5);  // UmaViewer's x10 rim glows white in UG2's dark scenes
    if (RimDir.w > 0.5) {  // studio rim light: the silhouette edge on the side it comes from (behind her)
        float edge = pow(saturate(1 - facing), 3) * saturate(dot(n, normalize(RimDir.xyz)) + 0.3);
        c.rgb += RimColor.rgb * diff.rgb * edge * 1.5;
    }
    return float4(c.rgb, diff.a);
}
)";

// Uma/Base outline: lerp(OutlineColor, diff, 0.2) * lightColor (UmaViewer); c0 = light colour, c1 = outline colour
const char* kOutlinePS = R"(
float4 Light : register(c0);
float4 Color : register(c1);
float4 FogColor : register(c13);
float4 FogValue : register(c14);
sampler Diff : register(s0);
float4 main(float2 uv : TEXCOORD0, float depth : TEXCOORD3) : COLOR {
    float4 diff = tex2D(Diff, uv);
    float3 c = lerp(Color.rgb, diff.rgb, 0.2) * Light.rgb;
    float f = min(max((FogValue.x - depth) * FogValue.y, FogValue.z), 1);
    return float4(FogColor.a > 0.5 ? lerp(FogColor.rgb, c, f) : c, 1);
}
)";

template <class T> bool Compile(IDirect3DDevice9* dev, const char* src, const char* profile, T** out);
template <> bool Compile(IDirect3DDevice9* dev, const char* src, const char* profile, IDirect3DVertexShader9** out) {
    ID3DXBuffer *code = nullptr, *err = nullptr;
    if (FAILED(D3DXCompileShader(src, (UINT)strlen(src), nullptr, nullptr, "main", profile, 0, &code, &err, nullptr))) {
        printf("[Uma] toon VS compile failed: %s\n", err ? (const char*)err->GetBufferPointer() : "?");
        if (err) err->Release();
        return false;
    }
    bool ok = SUCCEEDED(dev->CreateVertexShader((const DWORD*)code->GetBufferPointer(), out));
    code->Release();
    return ok;
}
template <> bool Compile(IDirect3DDevice9* dev, const char* src, const char* profile, IDirect3DPixelShader9** out) {
    ID3DXBuffer *code = nullptr, *err = nullptr;
    if (FAILED(D3DXCompileShader(src, (UINT)strlen(src), nullptr, nullptr, "main", profile, 0, &code, &err, nullptr))) {
        printf("[Uma] toon PS compile failed: %s\n", err ? (const char*)err->GetBufferPointer() : "?");
        if (err) err->Release();
        return false;
    }
    bool ok = SUCCEEDED(dev->CreatePixelShader((const DWORD*)code->GetBufferPointer(), out));
    code->Release();
    return ok;
}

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
    if (!Compile(dev, kVS, "vs_3_0", &vs_) || !Compile(dev, kPS, "ps_3_0", &ps_) ||
        !Compile(dev, kOutlinePS, "ps_3_0", &outlinePs_)) return false;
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
